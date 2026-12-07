#include "map_ring.h"
#include <string.h>
#include <zlib.h>

static uint16_t swap16(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

void map_ring_init(map_ring *ring, void *(*allocate)(size_t), bool swap_bytes)
{
    if (!ring) return;
    memset(ring, 0, sizeof(*ring));
    ring->allocate = allocate;
    ring->swap_bytes = swap_bytes;
}
void map_ring_clear(map_ring *ring)
{
    if (!ring) return;
    for (unsigned i = 0; i < MAP_RING_SLOTS; i++) ring->slots[i].valid = false;
    ring->revision++;
}
const map_ring_tile *map_ring_find(const map_ring *ring, const map_grid_key *key)
{
    if (!ring || !key) return NULL;
    const map_ring_tile *t = &ring->slots[map_ring_slot_index(key->x, key->y)];
    return t->valid && map_grid_equal(&t->key, key) ? t : NULL;
}

map_ring_result map_ring_store(map_ring *ring, const map_grid_key *key,
                               const uint8_t *payload, size_t length, uint32_t crc)
{
    if (!ring || !key || !payload) return MAP_RING_INVALID;
    uint32_t count = map_grid_count(key->reference_latitude, key->width);
    if (!count || key->x < 0 || key->y < 0 || (uint32_t)key->x >= count || (uint32_t)key->y >= count)
        return MAP_RING_INVALID;
    if ((uint32_t)crc32(0, payload, (uInt)length) != crc) return MAP_RING_INVALID;
    map_ring_tile *slot = &ring->slots[map_ring_slot_index(key->x, key->y)];
    if (slot->valid && slot->crc == crc && map_grid_equal(&slot->key, key)) return MAP_RING_DUPLICATE;
    if (length < 4 || payload[0] != 'I' || payload[1] != 'P' || payload[2] != 1)
        return length >= 4 ? MAP_RING_UNSUPPORTED : MAP_RING_INVALID;
    unsigned colors = (unsigned)payload[3] + 1;
    size_t header = 4 + (size_t)colors * 2;
    if (length <= header) return MAP_RING_INVALID;
    if (!ring->allocate) return MAP_RING_NO_MEMORY;
    if (!ring->scratch && !(ring->scratch = ring->allocate(MAP_RING_TILE_BYTES))) return MAP_RING_NO_MEMORY;
    if (!slot->indices && !(slot->indices = ring->allocate(MAP_RING_TILE_BYTES))) return MAP_RING_NO_MEMORY;

    /* Inflate row-major indices in small chunks and scatter into 16x16 blocks. */
    uint8_t chunk[2048];
    z_stream z;
    memset(&z, 0, sizeof(z));
    if (inflateInit(&z) != Z_OK) return MAP_RING_NO_MEMORY;
    z.next_in = (Bytef *)payload + header;
    z.avail_in = (uInt)(length - header);
    uint32_t written = 0;
    bool ok = true;
    int rc = Z_OK;
    while (ok && rc != Z_STREAM_END) {
        z.next_out = chunk;
        z.avail_out = sizeof(chunk);
        rc = inflate(&z, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END) { ok = false; break; }
        uint32_t produced = (uint32_t)(sizeof(chunk) - z.avail_out);
        if (!produced && rc != Z_STREAM_END) { ok = false; break; }
        if (produced > MAP_RING_TILE_BYTES - written) { ok = false; break; }
        for (uint32_t i = 0; i < produced; i++) {
            uint8_t index = chunk[i];
            if (index >= colors) { ok = false; break; }
            uint32_t p = written + i;
            ring->scratch[map_ring_block_offset(p & 255, p >> 8)] = index;
        }
        written += produced;
    }
    ok = ok && rc == Z_STREAM_END && written == MAP_RING_TILE_BYTES && z.avail_in == 0;
    inflateEnd(&z);
    if (!ok) return MAP_RING_INVALID;

    uint8_t *previous = slot->indices;
    slot->indices = ring->scratch;
    ring->scratch = previous;
    for (unsigned i = 0; i < 256; i++) {
        uint16_t c = i < colors ? (uint16_t)(payload[4 + i * 2] | payload[5 + i * 2] << 8) : 0;
        slot->palette[i] = ring->swap_bytes ? swap16(c) : c;
    }
    slot->key = *key;
    slot->crc = crc;
    slot->valid = true;
    ring->revision++;
    return MAP_RING_STORED;
}
