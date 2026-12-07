#pragma once
/* Heading-up basemap rows sampled directly from the tile ring into a full
 * 466x466 RGB565 frame. Adapted from MotoNav rasterRows; see
 * third_party/MOTONAV_LICENSE. Row ranges are independent, so two cores can
 * each render half of the circle. No allocation, RTOS or LVGL. */
#include "map_ring.h"
#include <stdbool.h>
#include <stdint.h>

#define MAP_FRAME_SIZE 466
#define MAP_FRAME_TABLE 9   /* tiles around the centre tile, +/-4 */

typedef struct {
    const map_ring *ring;
    map_grid_key profile;     /* reference latitude, width, theme, source; x/y ignored */
    double center_x, center_y;/* grid pixels: map_vector_world() * map_grid_scale() */
    float heading_deg;        /* camera heading, clockwise from north; 0 = north up */
    float zoom;               /* screen pixels per tile pixel, 0.25..4 */
    float anchor_x, anchor_y; /* screen point that shows center_x/center_y */
    unsigned radius;          /* rows/columns outside this circle are not written */
    uint16_t outside;         /* colour for missing tiles, in output byte order */
} map_frame_params;

typedef struct {
    map_frame_params p;
    const map_ring_tile *tiles[MAP_FRAME_TABLE][MAP_FRAME_TABLE];
    int32_t u0, v0;           /* table position of screen pixel (0,0) centre, 16.16 */
    int32_t du_dx, dv_dx, du_dy, dv_dy;
    unsigned missing;         /* table cells inside the circle without a tile */
    bool ready;
} map_frame_job;

/* Resolves tiles once per frame. False for invalid parameters. */
bool map_frame_prepare(map_frame_job *job, const map_frame_params *params);
/* Renders rows [y0,y1) of the circle into frame (MAP_FRAME_SIZE square). */
void map_frame_rows(const map_frame_job *job, uint16_t *frame, int y0, int y1);
/* Screen position of a grid pixel under the same camera (for route/marker). */
void map_frame_project(const map_frame_job *job, double grid_x, double grid_y, float *sx, float *sy);
