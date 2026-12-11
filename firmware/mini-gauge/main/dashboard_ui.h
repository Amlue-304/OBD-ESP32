#pragma once
#include "lvgl.h"
#include <stdbool.h>
void boot_ui_create(lv_obj_t *screen);
enum { DASHBOARD_PAGE_DOTS = 7 };
typedef struct {
    lv_obj_t *screen, *title, *value, *unit, *detail, *mode, *status, *arc, *controls;
    lv_obj_t *band, *scale, *content, *divider, *peak, *peak_dot;
    lv_obj_t *dots[DASHBOARD_PAGE_DOTS];
    lv_timer_t *controls_timer;
    unsigned page;
} dashboard_view;
/* The arc runs on a fixed 0..DASHBOARD_ARC_RANGE scale (0.1 degree per step);
 * readings are mapped by proportion, so page ranges never jump. A critically
 * damped spring follows the target, so readings arriving several times a
 * second blend into one continuous motion instead of stop-start easing. */
enum { DASHBOARD_ARC_RANGE = 2700, DASHBOARD_SWEEP_MS = 1400 };
typedef struct {
    lv_obj_t *arc, *band;
    lv_timer_t *timer;
    uint32_t started_at, sweep_started_at, last_frame;
    float position, velocity, target;
    bool has_reading, sweeping;
} dashboard_arc_motion;
/* band may be NULL; it follows the arc value as a soft inner glow. */
void dashboard_arc_init(dashboard_arc_motion *motion, lv_obj_t *arc, lv_obj_t *band);
/* value in the page's units, 0..max; invalid readings glide back to zero. */
void dashboard_arc_update(dashboard_arc_motion *motion, double max, double value, bool valid);
/* Opening sweep: 0 -> full scale -> live value (or 0) over DASHBOARD_SWEEP_MS. */
void dashboard_arc_sweep(dashboard_arc_motion *motion);
dashboard_view dashboard_ui_create(lv_obj_t *screen, lv_event_cb_t home,
                                   lv_event_cb_t retry, lv_event_cb_t next, lv_event_cb_t swipe);
/* Show the overlay keys (they hide again after five seconds) or hide them. */
void dashboard_controls_show(dashboard_view *view, bool show);
/* Highlight page index of count; step -1/+1 slides the readings in from that side, 0 = none. */
void dashboard_show_page(dashboard_view *view, unsigned index, unsigned count, int step);
/* Small marker on the arc at a recorded peak/low (value in the page's units). */
void dashboard_peak_marker(dashboard_view *view, double max, double value, bool valid);
/* -1 = previous, +1 = next; consumes the rest of a recognized swipe. */
int dashboard_swipe_step(lv_event_t *event);
lv_obj_t *home_ui_create(lv_event_cb_t dashboard, lv_event_cb_t accel, lv_event_cb_t settings, lv_event_cb_t maze);
bool home_ui_pixel_visible(void);
/* Gauge dial on the Home menu: short status line, and a ring that follows
 * engine speed (0..1 of full scale) while live data is arriving. */
void home_ui_vehicle(const char *status, bool live, double rpm_fraction);
