#pragma once
/* Toroidal working set of phone-rendered 256 px grid tiles for direct
 * per-frame sampling. Each tile keeps 8-bit colour indices in 16x16 blocks
 * (MotoNav raster layout) plus its own palette, so frames never build an
 * intermediate mosaic. Pure C: allocation goes through the supplied hook. */
#include "map_grid.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAP_RING_SIDE 6
#define MAP_RING_SLOTS (MAP_RING_SIDE*MAP_RING_SIDE)
#define MAP_RING_TILE_BYTES (MAP_GRID_PIXELS*MAP_GRID_PIXELS)

typedef struct {
    map_grid_key key;
    uint8_t *indices;        /* MAP_RING_TILE_BYTES, 16x16 block order */
    uint16_t palette[256];   /* RGB565, byte-swapped when the ring asks for it */
    uint32_t crc;
    bool valid;
} map_ring_tile;

typedef struct {
    map_ring_tile slots[MAP_RING_SLOTS];
    void *(*allocate)(size_t);
    uint8_t *scratch;        /* decode target, exchanged with a slot on success */
    uint32_t revision;
    bool swap_bytes;         /* panel byte order for direct DMA frames */
} map_ring;

typedef enum {
    MAP_RING_STORED,
    MAP_RING_DUPLICATE,      /* same key and CRC already resident */
    MAP_RING_INVALID,        /* bad key, header, CRC, size or index */
    MAP_RING_UNSUPPORTED,    /* RGB565 fallback payload: not indexed */
    MAP_RING_NO_MEMORY
} map_ring_result;

static inline uint32_t map_ring_block_offset(unsigned x, unsigned y)
{
    return ((uint32_t)((y >> 4) * (MAP_GRID_PIXELS / 16) + (x >> 4)) << 8) | ((y & 15) << 4) | (x & 15);
}
static inline unsigned map_ring_slot_index(int32_t x, int32_t y)
{
    int32_t sx = x % MAP_RING_SIDE, sy = y % MAP_RING_SIDE;
    if (sx < 0) sx += MAP_RING_SIDE;
    if (sy < 0) sy += MAP_RING_SIDE;
    return (unsigned)(sy * MAP_RING_SIDE + sx);
}

void map_ring_init(map_ring *ring, void *(*allocate)(size_t), bool swap_bytes);
/* Forgets all tiles; buffers stay allocated for reuse. */
void map_ring_clear(map_ring *ring);
/* Decodes an 'IP' palette + zlib tile (the existing R2 tile payload) into the
 * slot addressed by its grid position. The previous tile in that slot is
 * replaced only after the new one decoded completely. Not thread-safe: the
 * caller must not run this while a map_frame job prepared from the ring is
 * still sampling (the replaced buffer becomes the next decode target). */
map_ring_result map_ring_store(map_ring *ring, const map_grid_key *key,
                               const uint8_t *payload, size_t length, uint32_t crc);
const map_ring_tile *map_ring_find(const map_ring *ring, const map_grid_key *key);
