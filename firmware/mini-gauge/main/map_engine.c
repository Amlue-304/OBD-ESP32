#include "map_engine.h"
#include "map_vector.h"
#include <math.h>
#include <string.h>

void map_engine_init(map_engine *engine, void *(*allocate)(size_t), bool swap_bytes)
{
    memset(engine, 0, sizeof(*engine));
    engine->allocate = allocate;
    map_ring_init(&engine->ring, allocate, swap_bytes);
    map_view_reset(&engine->view);
}

void map_engine_reset(map_engine *engine)
{
    map_ring_clear(&engine->ring);
    map_view_reset(&engine->view);
    engine->have_pose = engine->rendered = false;
}

void map_engine_set_profile(map_engine *engine, const map_grid_key *profile)
{
    map_grid_key next = *profile;
    next.x = next.y = 0;
    if (engine->have_profile && map_grid_equal(&engine->profile, &next)) return;
    uint32_t count = map_grid_count(next.reference_latitude, next.width);
    map_ring_clear(&engine->ring);
    engine->rendered = false;
    engine->profile = next;
    engine->grid_count = count;
    engine->have_profile = count != 0;
}

void map_engine_set_lead(map_engine *engine, unsigned lead_ms) { map_view_set_lead(&engine->view, lead_ms); }

bool map_engine_fix(map_engine *engine, const map_fix *fix) { return map_view_fix(&engine->view, fix); }

bool map_engine_update(map_engine *engine, int64_t now_ms)
{
    engine->have_pose = false;
    if (!engine->have_profile || !map_view_frame(&engine->view, now_ms, &engine->pose) || !engine->pose.valid) return false;
    double x, y;
    if (!map_vector_world((int32_t)llround(engine->pose.latitude_e7), (int32_t)llround(engine->pose.longitude_e7), &x, &y))
        return false;
    double scale = map_grid_scale(engine->grid_count);
    engine->center_x = x * scale;
    engine->center_y = y * scale;
    engine->have_pose = true;
    return true;
}

static bool key_at(const map_engine *engine, int64_t tx, int64_t ty, map_grid_key *key)
{
    if (ty < 0 || ty >= engine->grid_count) return false;
    *key = engine->profile;
    key->x = map_grid_wrap(tx, engine->grid_count);
    key->y = (int32_t)ty;
    return true;
}

bool map_engine_center_key(const map_engine *engine, map_grid_key *out)
{
    if (!engine->have_pose) return false;
    return key_at(engine, (int64_t)floor(engine->center_x / MAP_GRID_PIXELS),
                  (int64_t)floor(engine->center_y / MAP_GRID_PIXELS), out);
}

bool map_engine_covered(const map_engine *engine)
{
    map_grid_key key;
    return map_engine_center_key(engine, &key) && map_ring_find(&engine->ring, &key);
}

unsigned map_engine_fill(map_engine *engine, map_engine_tile_source source, void *context, unsigned budget)
{
    if (!engine->have_pose || !source || !budget) return 0;
    if (!engine->payload && engine->allocate) engine->payload = engine->allocate(MAP_ENGINE_PAYLOAD_LIMIT);
    if (!engine->payload) return 0;
    /* The 6x6 window that keeps the vehicle nearest its middle. */
    double fx = engine->center_x / MAP_GRID_PIXELS, fy = engine->center_y / MAP_GRID_PIXELS;
    int64_t x0 = (int64_t)floor(fx + .5) - MAP_RING_SIDE / 2, y0 = (int64_t)floor(fy + .5) - MAP_RING_SIDE / 2;
    bool tried[MAP_RING_SLOTS] = {0};
    unsigned stored = 0;
    for (unsigned round = 0; round < MAP_RING_SLOTS && stored < budget; round++) {
        int best = -1;
        double best_distance = 0;
        for (unsigned i = 0; i < MAP_RING_SLOTS; i++) {
            if (tried[i]) continue;
            double dx = x0 + (int)(i % MAP_RING_SIDE) + .5 - fx, dy = y0 + (int)(i / MAP_RING_SIDE) + .5 - fy;
            double distance = dx * dx + dy * dy;
            if (best < 0 || distance < best_distance) { best = (int)i; best_distance = distance; }
        }
        tried[best] = true;
        map_grid_key key;
        if (!key_at(engine, x0 + best % MAP_RING_SIDE, y0 + best / MAP_RING_SIDE, &key)) continue;
        if (map_ring_find(&engine->ring, &key)) continue;
        size_t length = 0;
        uint32_t crc = 0;
        if (!source(&key, engine->payload, MAP_ENGINE_PAYLOAD_LIMIT, &length, &crc, context)) continue;
        map_ring_result result = map_ring_store(&engine->ring, &key, engine->payload, length, crc);
        if (result == MAP_RING_STORED || result == MAP_RING_DUPLICATE) { stored++; engine->stores++; }
        else engine->store_failures++;
        if (result == MAP_RING_NO_MEMORY) break;
    }
    return stored;
}

bool map_engine_prepare(map_engine *engine, float heading_deg, uint16_t outside, bool *changed)
{
    if (changed) *changed = false;
    if (!engine->have_pose || !isfinite(heading_deg)) return false;
    heading_deg = fmodf(heading_deg, 360.f);
    if (heading_deg < 0) heading_deg += 360.f;
    bool same = engine->rendered && engine->rendered_revision == engine->ring.revision &&
                fabs(engine->rendered_x - engine->center_x) < .05 && fabs(engine->rendered_y - engine->center_y) < .05 &&
                fabsf(remainderf(engine->rendered_heading - heading_deg, 360.f)) < .05f && engine->rendered_outside == outside;
    if (same) return true;
    map_frame_params params = {
        .ring = &engine->ring, .profile = engine->profile,
        .center_x = engine->center_x, .center_y = engine->center_y, .heading_deg = heading_deg,
        .zoom = 1, .anchor_x = MAP_FRAME_SIZE / 2, .anchor_y = MAP_FRAME_SIZE / 2,
        .radius = MAP_FRAME_SIZE / 2, .outside = outside,
    };
    if (!map_frame_prepare(&engine->job, &params)) return false;
    engine->rendered_revision = engine->ring.revision;
    engine->rendered_x = engine->center_x;
    engine->rendered_y = engine->center_y;
    engine->rendered_heading = heading_deg;
    engine->rendered_outside = outside;
    if (changed) *changed = true;
    return true;
}

void map_engine_rows(const map_engine *engine, uint16_t *frame, int y0, int y1)
{
    map_frame_rows(&engine->job, frame, y0, y1);
}

void map_engine_presented(map_engine *engine) { engine->rendered = true; }
