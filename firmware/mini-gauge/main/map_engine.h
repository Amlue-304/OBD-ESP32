#pragma once
/* Heading-up map engine: ties the 6x6 tile ring, MotoNav-style pose
 * prediction and the rotated row sampler into one per-frame pipeline.
 * Tiles are pulled from a caller-supplied source (the phone tile bank), so
 * the BLE protocol is unchanged. Pure C: no RTOS or LVGL; the caller decides
 * which core renders which rows. */
#include "map_frame.h"
#include "map_ring.h"
#include "map_view.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAP_ENGINE_PAYLOAD_LIMIT (256 * 1024)   /* same as MAP_PHONE_LIMIT */

/* Copies the raw 'IP' tile payload for key into out (capacity bytes) and
 * reports its length and CRC. With out == NULL only the CRC is reported.
 * Returns false when the source does not hold that tile. */
typedef bool (*map_engine_tile_source)(const map_grid_key *key, uint8_t *out, size_t capacity,
                                       size_t *length, uint32_t *crc, void *context);

typedef struct {
    map_ring ring;
    map_view view;
    map_view_pose pose;
    map_grid_key profile;           /* reference latitude, width, theme, source */
    uint32_t grid_count;
    double center_x, center_y;      /* pose in grid pixels */
    uint8_t *payload;
    void *(*allocate)(size_t);
    map_frame_job job;
    uint32_t rendered_revision;
    double rendered_x, rendered_y;
    float rendered_heading;
    uint16_t rendered_outside;
    bool have_profile, have_pose, rendered;
    unsigned stores, store_failures;
} map_engine;

void map_engine_init(map_engine *engine, void *(*allocate)(size_t), bool swap_bytes);
/* Forgets tiles and pose (page change, disconnect). Buffers are kept. */
void map_engine_reset(map_engine *engine);
/* A different width, theme, source or reference latitude clears the ring. */
void map_engine_set_profile(map_engine *engine, const map_grid_key *profile);
void map_engine_set_lead(map_engine *engine, unsigned lead_ms);
/* Feeds one decoded fix; duplicates and older samples are ignored. */
bool map_engine_fix(map_engine *engine, const map_fix *fix);
/* Advances pose and camera to now_ms. False until there is a usable pose. */
bool map_engine_update(map_engine *engine, int64_t now_ms);
/* Stores at most budget missing tiles around the pose, nearest first.
 * Returns the number stored. */
unsigned map_engine_fill(map_engine *engine, map_engine_tile_source source, void *context, unsigned budget);
/* True when the tile under the vehicle is resident. */
bool map_engine_covered(const map_engine *engine);
/* Tile key that contains the vehicle (x/y filled in). */
bool map_engine_center_key(const map_engine *engine, map_grid_key *out);
/* Prepares a frame for heading_deg (0 = north up). Returns false when the
 * engine cannot draw; *changed is false when the previous frame is still exact. */
bool map_engine_prepare(map_engine *engine, float heading_deg, uint16_t outside, bool *changed);
/* Renders rows [y0,y1) of the prepared frame (call from one or two cores). */
void map_engine_rows(const map_engine *engine, uint16_t *frame, int y0, int y1);
/* Marks the prepared frame as presented. */
void map_engine_presented(map_engine *engine);
