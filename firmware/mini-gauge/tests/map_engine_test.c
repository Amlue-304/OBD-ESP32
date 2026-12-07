#include "map_engine.h"
#include "map_vector.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define LAT 356812360
#define LON 1397671250
#define REF 356812360
#define OUTSIDE 0xdead

static uint8_t index_at(unsigned x, unsigned y) { return (uint8_t)((x / 16) + (y / 16) * 16); }
static uint16_t tile_color(int32_t tx, int32_t ty, uint8_t index)
{ return (uint16_t)((((unsigned)tx & 7) << 13) | (((unsigned)ty & 7) << 10) | index); }

/* Fake phone bank: every tile within `radius` of (cx,cy) exists, except one. */
static struct { int32_t cx, cy, hole_x, hole_y; int radius; unsigned copies, lookups; } bank;
static bool source(const map_grid_key *key, uint8_t *out, size_t capacity, size_t *length, uint32_t *crc, void *context)
{
    (void)context;
    bank.lookups++;
    if (abs(key->x - bank.cx) > bank.radius || abs(key->y - bank.cy) > bank.radius) return false;
    if (key->x == bank.hole_x && key->y == bank.hole_y) return false;
    uint8_t *raw = malloc(MAP_RING_TILE_BYTES);
    for (unsigned y = 0; y < 256; y++) for (unsigned x = 0; x < 256; x++) raw[y * 256 + x] = index_at(x, y);
    size_t header = 4 + 256 * 2;
    uLongf bytes = (uLongf)(capacity - header);
    out[0] = 'I'; out[1] = 'P'; out[2] = 1; out[3] = 255;
    for (unsigned i = 0; i < 256; i++) {
        uint16_t c = tile_color(key->x, key->y, (uint8_t)i);
        out[4 + i * 2] = (uint8_t)c; out[5 + i * 2] = (uint8_t)(c >> 8);
    }
    assert(compress2(out + header, &bytes, raw, MAP_RING_TILE_BYTES, 1) == Z_OK);
    free(raw);
    *length = header + bytes;
    *crc = (uint32_t)crc32(0, out, (uInt)*length);
    bank.copies++;
    return true;
}

static map_fix fix_at(double north_m, double east_m, double heading, double speed, int64_t received, uint16_t sequence)
{
    double lat = LAT + north_m / 0.011132, lon = LON + east_m / (0.011132 * cos(LAT / 1e7 * M_PI / 180));
    return (map_fix){.latitude_e7 = (int32_t)lround(lat), .longitude_e7 = (int32_t)lround(lon), .valid = true, .version = 2,
        .heading_cdeg = (uint16_t)lround(heading * 100), .heading_deg = (uint16_t)lround(heading),
        .speed_cm_s = (uint16_t)lround(speed * 100), .accuracy_cm = 500, .received_ms = received, .sequence = sequence};
}

static void unworld_roundtrip(void)
{
    const int32_t points[][2] = {{LAT, LON}, {0, 0}, {-337000000, 1512000000}, {600000000, -1799999999}};
    for (unsigned i = 0; i < 4; i++) {
        double x, y; int32_t lat, lon;
        assert(map_vector_world(points[i][0], points[i][1], &x, &y));
        assert(map_vector_unworld(x, y, &lat, &lon));
        long long dlon = llabs((long long)lon - points[i][1]);
        assert(abs(lat - points[i][0]) <= 2 && (dlon <= 2 || llabs(dlon - 3600000000LL) <= 2));
    }
    int32_t lat, lon;
    assert(!map_vector_unworld(0, -100000, &lat, &lon) && !map_vector_unworld(NAN, 0, &lat, &lon));
}

int main(void)
{
    unworld_roundtrip();
    map_engine engine;
    map_engine_init(&engine, malloc, false);
    map_grid_key profile = {.reference_latitude = REF, .source = 7, .width = 150, .theme = 1};
    /* No profile or fix yet: nothing to draw. */
    assert(!map_engine_update(&engine, 1000));
    map_engine_set_profile(&engine, &profile);
    assert(!map_engine_update(&engine, 1000));
    map_engine_set_lead(&engine, 0);
    map_fix f = fix_at(0, 0, 90, 0, 1000, 1);
    assert(map_engine_fix(&engine, &f));
    assert(map_engine_update(&engine, 1000));
    map_grid_key centre;
    assert(map_engine_center_key(&engine, &centre) && centre.width == 150 && centre.source == 7);
    assert(!map_engine_covered(&engine));
    bool changed = true;
    /* The vehicle's tile comes first; the rest of the 6x6 fills over ticks. */
    memset(&bank, 0, sizeof bank);
    bank.cx = centre.x; bank.cy = centre.y; bank.hole_x = centre.x + 1; bank.hole_y = centre.y; bank.radius = 3;
    assert(map_engine_fill(&engine, source, NULL, 1) == 1 && map_engine_covered(&engine));
    unsigned total = 1;
    for (int i = 0; i < 40; i++) total += map_engine_fill(&engine, source, NULL, 1);
    assert(total == 35 && engine.stores == 35 && !engine.store_failures);
    unsigned copies = bank.copies;
    assert(map_engine_fill(&engine, source, NULL, 4) == 0 && bank.copies == copies);   /* resident tiles are not re-copied */

    uint16_t *frame = malloc(MAP_FRAME_SIZE * MAP_FRAME_SIZE * 2);
    for (unsigned h = 0; h < 4; h++) {
        float heading = h * 90.f;
        assert(map_engine_prepare(&engine, heading, OUTSIDE, &changed) && changed);
        map_engine_rows(&engine, frame, 0, MAP_FRAME_SIZE / 2);
        map_engine_rows(&engine, frame, MAP_FRAME_SIZE / 2, MAP_FRAME_SIZE);
        map_engine_presented(&engine);
        /* Screen centre shows the tile pixel under the vehicle. */
        double a = heading * M_PI / 180, u = engine.center_x + .5 * cos(a) - .5 * sin(a), v = engine.center_y + .5 * sin(a) + .5 * cos(a);
        int64_t px = (int64_t)floor(u), py = (int64_t)floor(v);
        assert(frame[233 * MAP_FRAME_SIZE + 233] == tile_color((int32_t)(px >> 8), (int32_t)(py >> 8), index_at(px & 255, py & 255)));
        /* An unchanged pose needs no new frame. */
        assert(map_engine_prepare(&engine, heading, OUTSIDE, &changed) && !changed);
        assert(map_engine_prepare(&engine, heading + 360, OUTSIDE, &changed) && !changed);
    }
    /* The missing neighbour is visible east of the car in a north-up frame. */
    assert(map_engine_prepare(&engine, 0, OUTSIDE, &changed) && changed);
    map_engine_rows(&engine, frame, 0, MAP_FRAME_SIZE);
    map_engine_presented(&engine);
    assert(engine.job.missing >= 1);
    int east = 233 + (int)(256 - fmod(engine.center_x, 256)) + 20;
    if (east < 440) assert(frame[233 * MAP_FRAME_SIZE + east] == OUTSIDE);

    /* Moving keeps drawing from the ring; prediction advances the pose. */
    f = fix_at(0, 0, 90, 20, 2000, 2);
    assert(map_engine_fix(&engine, &f));
    assert(map_engine_update(&engine, 2000));
    double x0 = engine.center_x;
    assert(map_engine_update(&engine, 2500) && engine.center_x > x0);
    assert(map_engine_prepare(&engine, engine.pose.heading_deg, OUTSIDE, &changed) && changed);
    map_engine_presented(&engine);

    /* A new width or theme starts a fresh ring. */
    map_grid_key other = profile; other.theme = 2;
    map_engine_set_profile(&engine, &other);
    assert(map_engine_update(&engine, 2500) && !map_engine_covered(&engine));
    assert(!map_engine_prepare(&engine, NAN, OUTSIDE, &changed));
    map_engine_set_profile(&engine, &other);   /* same profile: kept */
    map_engine_reset(&engine);
    assert(!map_engine_update(&engine, 3000));
    free(frame);
    puts("map_engine: tile pull order, ring coverage, frame centre at 4 headings, redraw skip, prediction and profile reset passed");
    return 0;
}
