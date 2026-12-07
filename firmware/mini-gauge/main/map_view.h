#pragma once
/* Per-frame vehicle pose and heading-up camera, adapted from MotoNav.
 * See third_party/MOTONAV_LICENSE. Pure C: no allocation, RTOS or LVGL. */
#include "map_fix.h"
#include <stdbool.h>
#include <stdint.h>

#define MAP_VIEW_LEAD_DEFAULT_MS 300
#define MAP_VIEW_LEAD_MAX_MS 800

typedef struct {
    double latitude_e7, longitude_e7; /* predicted display centre */
    float heading_deg;                /* smoothed camera heading, clockwise from north */
    float target_heading_deg;         /* predicted vehicle heading the camera chases */
    float turn_rate_dps;
    bool valid, heading_valid;
    bool fresh;                       /* false: frozen last pose, no extrapolation */
} map_view_pose;

typedef struct {
    /* Local east/north metres around an anchor; re-anchored far from it. */
    double anchor_latitude_e7, anchor_longitude_e7, metres_per_e7_x;
    float x, y, heading, speed_mps, turn_rate;
    int64_t sampled_ms;          /* receive time minus phone-side source age */
    map_fix fix;
    float correction_x, correction_y;
    int64_t correction_ms;
    float camera_heading;
    int64_t camera_ms;
    unsigned lead_ms;
    bool anchored, have_fix, have_heading, camera_ready;
} map_view;

void map_view_reset(map_view *view);
void map_view_set_lead(map_view *view, unsigned lead_ms);
/* Accepts one decoded fix. Duplicates, older or invalid samples are ignored;
 * the fix age is never renewed. Returns true when the sample was applied. */
bool map_view_fix(map_view *view, const map_fix *fix);
/* Advances the camera to now_ms. Returns out->valid. */
bool map_view_frame(map_view *view, int64_t now_ms, map_view_pose *out);
