#include "map_frame.h"
#include "map_ring.h"
#include "map_vector.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define REF 356812360
#define OUTSIDE 0xdead
#define UNTOUCHED 0x5a5a
static unsigned allocations;
static void *counting_alloc(size_t n) { allocations++; return malloc(n); }

/* Tile pixel value encodes its tile and in-tile position. */
static uint8_t index_at(unsigned x, unsigned y) { return (uint8_t)((x / 16) + (y / 16) * 16); }
static uint16_t tile_color(int32_t tx, int32_t ty, uint8_t index)
{ return (uint16_t)((((unsigned)tx & 7) << 13) | (((unsigned)ty & 7) << 10) | (index & 255)); }

static uint8_t *payload_for(int32_t tx, int32_t ty, unsigned colors, size_t *length, uint32_t *crc, int corrupt)
{
    uint8_t *raw = malloc(MAP_RING_TILE_BYTES);
    for (unsigned y = 0; y < 256; y++) for (unsigned x = 0; x < 256; x++) raw[y * 256 + x] = index_at(x, y) % colors;
    if (corrupt == 1) raw[1000] = (uint8_t)colors;   /* index out of palette */
    size_t header = 4 + colors * 2;
    uLongf bytes = compressBound(MAP_RING_TILE_BYTES);
    uint8_t *out = malloc(header + bytes);
    out[0] = 'I'; out[1] = 'P'; out[2] = 1; out[3] = (uint8_t)(colors - 1);
    for (unsigned i = 0; i < colors; i++) {
        uint16_t c = tile_color(tx, ty, (uint8_t)i);
        out[4 + i * 2] = (uint8_t)c; out[5 + i * 2] = (uint8_t)(c >> 8);
    }
    size_t raw_length = corrupt == 2 ? MAP_RING_TILE_BYTES - 256 : MAP_RING_TILE_BYTES;
    assert(compress2(out + header, &bytes, raw, raw_length, 6) == Z_OK);
    free(raw);
    *length = header + bytes;
    *crc = (uint32_t)crc32(0, out, (uInt)*length);
    return out;
}
static map_grid_key key_at(int32_t x, int32_t y, unsigned width)
{ return (map_grid_key){.x = x, .y = y, .reference_latitude = REF, .source = 7, .width = (uint16_t)width, .theme = 1}; }

static void ring_store(void)
{
    map_ring ring; map_ring_init(&ring, counting_alloc, false);
    uint32_t n = map_grid_count(REF, 150);
    assert(n > 1000);
    map_grid_key k = key_at(100, 200, 150);
    size_t len; uint32_t crc;
    uint8_t *p = payload_for(100, 200, 256, &len, &crc, 0);
    assert(map_ring_store(&ring, &k, p, len, crc ^ 1) == MAP_RING_INVALID);
    assert(map_ring_store(&ring, &k, p, len, crc) == MAP_RING_STORED);
    assert(map_ring_store(&ring, &k, p, len, crc) == MAP_RING_DUPLICATE);
    const map_ring_tile *t = map_ring_find(&ring, &k);
    assert(t && t->valid);
    for (unsigned y = 0; y < 256; y += 7) for (unsigned x = 0; x < 256; x += 5)
        assert(t->palette[t->indices[map_ring_block_offset(x, y)]] == tile_color(100, 200, index_at(x, y)));
    /* A different key in the same slot replaces it; the old key is gone. */
    map_grid_key k2 = key_at(106, 206, 150);
    size_t len2; uint32_t crc2;
    uint8_t *p2 = payload_for(106, 206, 16, &len2, &crc2, 0);
    assert(map_ring_slot_index(k.x, k.y) == map_ring_slot_index(k2.x, k2.y));
    assert(map_ring_store(&ring, &k2, p2, len2, crc2) == MAP_RING_STORED);
    assert(!map_ring_find(&ring, &k) && map_ring_find(&ring, &k2));
    /* Failed decodes keep the resident tile. */
    size_t bad_len; uint32_t bad_crc;
    for (int corrupt = 1; corrupt <= 2; corrupt++) {
        uint8_t *bad = payload_for(106, 206, 16, &bad_len, &bad_crc, corrupt);
        assert(map_ring_store(&ring, &k, bad, bad_len, bad_crc) == MAP_RING_INVALID);
        free(bad);
    }
    assert(map_ring_find(&ring, &k2));
    t = map_ring_find(&ring, &k2);
    assert(t->palette[t->indices[map_ring_block_offset(40, 70)]] == tile_color(106, 206, index_at(40, 70) % 16));
    /* Raw RGB565 fallback and invalid keys. */
    uint8_t rgb[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    assert(map_ring_store(&ring, &k, rgb, sizeof rgb, (uint32_t)crc32(0, rgb, sizeof rgb)) == MAP_RING_UNSUPPORTED);
    map_grid_key outside = key_at((int32_t)n, 0, 150);
    assert(map_ring_store(&ring, &outside, p, len, crc) == MAP_RING_INVALID);
    /* Byte-swapped palette for direct panel DMA. */
    map_ring swapped; map_ring_init(&swapped, counting_alloc, true);
    assert(map_ring_store(&swapped, &k, p, len, crc) == MAP_RING_STORED);
    t = map_ring_find(&swapped, &k);
    uint16_t c = tile_color(100, 200, 3);
    assert(t->palette[3] == (uint16_t)((c >> 8) | (c << 8)));
    map_ring_clear(&ring);
    assert(!map_ring_find(&ring, &k2));
    free(p); free(p2);
}

/* Fill a 6x6 neighbourhood and compare frames with a double-precision reference. */
static void frame_reference(void)
{
    map_ring ring; map_ring_init(&ring, malloc, false);
    const int32_t bx = 5000, by = 3000;
    for (int j = 0; j < 6; j++) for (int i = 0; i < 6; i++) {
        if (i == 4 && j == 3) continue;   /* deliberately missing, visible tile */
        map_grid_key k = key_at(bx + i - 3, by + j - 3, 150);
        size_t len; uint32_t crc;
        uint8_t *p = payload_for(k.x, k.y, 256, &len, &crc, 0);
        assert(map_ring_store(&ring, &k, p, len, crc) == MAP_RING_STORED);
        free(p);
    }
    uint16_t *frame = malloc(MAP_FRAME_SIZE * MAP_FRAME_SIZE * 2);
    const float headings[] = {0, 1, 33.3f, 90, 135, 180, 222.2f, 270, 359.5f};
    const float zooms[] = {1, .5f, 1.7f};
    unsigned checked = 0, boundary = 0;
    for (unsigned z = 0; z < 3; z++) for (unsigned h = 0; h < 9; h++) {
        map_frame_params params = {.ring = &ring, .profile = key_at(0, 0, 150),
            .center_x = bx * 256.0 + 37.25, .center_y = by * 256.0 + 101.75, .heading_deg = headings[h],
            .zoom = zooms[z], .anchor_x = 233, .anchor_y = 280, .radius = 233, .outside = OUTSIDE};
        map_frame_job job;
        assert(map_frame_prepare(&job, &params));
        assert(job.missing >= 1);
        for (size_t i = 0; i < MAP_FRAME_SIZE * MAP_FRAME_SIZE; i++) frame[i] = UNTOUCHED;
        map_frame_rows(&job, frame, 0, 233);
        map_frame_rows(&job, frame, 233, MAP_FRAME_SIZE);   /* two "cores" */
        double a = headings[h] * 3.14159265358979323846 / 180, inv = 1.0 / zooms[z];
        for (int y = 0; y < MAP_FRAME_SIZE; y++) for (int x = 0; x < MAP_FRAME_SIZE; x++) {
            uint16_t got = frame[y * MAP_FRAME_SIZE + x];
            double ry = y + .5 - 233, rx = x + .5 - 233;
            bool inside = rx * rx + ry * ry < 233.0 * 233.0;
            if (!inside) { if (fabs(sqrt(rx * rx + ry * ry) - 233) > 1) assert(got == UNTOUCHED); continue; }
            if (got == UNTOUCHED) { assert(fabs(sqrt(rx * rx + ry * ry) - 233) <= 1); continue; }
            double dx = x + .5 - params.anchor_x, dy = y + .5 - params.anchor_y;
            double u = params.center_x + (dx * cos(a) - dy * sin(a)) * inv;
            double v = params.center_y + (dx * sin(a) + dy * cos(a)) * inv;
            double fu = u - floor(u), fv = v - floor(v);
            if (fu < 1e-2 || fu > 1 - 1e-2 || fv < 1e-2 || fv > 1 - 1e-2) { boundary++; continue; }
            int64_t px = (int64_t)floor(u), py = (int64_t)floor(v);
            int64_t tx = px >> 8, ty = py >> 8;
            uint16_t want = OUTSIDE;
            if (labs((long)(tx - bx)) <= 4 && labs((long)(ty - by)) <= 4 && !(tx == bx + 1 && ty == by) &&
                tx >= bx - 3 && tx < bx + 3 && ty >= by - 3 && ty < by + 3)
                want = tile_color((int32_t)tx, (int32_t)ty, index_at(px & 255, py & 255));
            assert(got == want);
            checked++;
        }
        /* Projection agrees with sampling: the centre lands on the anchor. */
        float sx, sy;
        map_frame_project(&job, params.center_x, params.center_y, &sx, &sy);
        assert(fabsf(sx - 233) < 1e-3f && fabsf(sy - 280) < 1e-3f);
        double ahead_u = params.center_x + sin(a) * 50, ahead_v = params.center_y - cos(a) * 50;
        map_frame_project(&job, ahead_u, ahead_v, &sx, &sy);
        assert(fabsf(sx - 233) < 1e-2f && fabsf(sy - (280 - 50 * zooms[z])) < 1e-2f);
    }
    assert(checked > 1000000 && boundary < checked / 20);
    /* Invalid parameters. */
    map_frame_params bad = {.ring = &ring, .profile = key_at(0, 0, 150), .zoom = 8, .radius = 233};
    map_frame_job job;
    assert(!map_frame_prepare(&job, &bad));
    bad.zoom = 1; bad.radius = 300;
    assert(!map_frame_prepare(&job, &bad));
    bad.radius = 233; bad.profile.width = 123;
    assert(!map_frame_prepare(&job, &bad));
    free(frame);
}

/* Across the antimeridian the table wraps grid x; keys stay in range. */
static void frame_wraps(void)
{
    map_ring ring; map_ring_init(&ring, malloc, false);
    uint32_t n = map_grid_count(REF, 1000);
    map_grid_key east = key_at((int32_t)n - 1, 100, 1000), west = key_at(0, 100, 1000);
    size_t len; uint32_t crc;
    uint8_t *p = payload_for(east.x, east.y, 256, &len, &crc, 0);
    assert(map_ring_store(&ring, &east, p, len, crc) == MAP_RING_STORED); free(p);
    p = payload_for(west.x, west.y, 256, &len, &crc, 0);
    assert(map_ring_store(&ring, &west, p, len, crc) == MAP_RING_STORED); free(p);
    uint16_t *frame = calloc(MAP_FRAME_SIZE * MAP_FRAME_SIZE, 2);
    map_frame_params params = {.ring = &ring, .profile = key_at(0, 0, 1000), .center_x = 4.0,
        .center_y = 100 * 256.0 + 128, .zoom = 1, .anchor_x = 233, .anchor_y = 233, .radius = 233, .outside = OUTSIDE};
    map_frame_job job;
    assert(map_frame_prepare(&job, &params));
    map_frame_rows(&job, frame, 0, MAP_FRAME_SIZE);
    assert(frame[233 * MAP_FRAME_SIZE + 233] == tile_color(0, 100, index_at(4, 128)));
    assert(frame[233 * MAP_FRAME_SIZE + 223] == tile_color((int32_t)n - 1, 100, index_at(250, 128)));
    free(frame);
}

int main(void)
{
    ring_store();
    frame_reference();
    frame_wraps();
    printf("map_ring/map_frame tests passed (%u allocations)\n", allocations);
    return 0;
}
