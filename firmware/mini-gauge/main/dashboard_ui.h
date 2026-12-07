#pragma once
#include "lvgl.h"
#include <stdbool.h>
void boot_ui_create(lv_obj_t *screen);
enum { DASHBOARD_PAGE_DOTS = 7 };
typedef struct {
    lv_obj_t *screen, *title, *value, *unit, *detail, *mode, *status, *arc, *controls;
    lv_obj_t *band, *scale, *content, *divider, *peak, *peak_dot;
    lv_obj_t *dots[DASHBOARD_PAGE_DOTS];
    unsigned page;
} dashboard_view;
typedef struct {
    lv_obj_t *arc, *band;
    lv_timer_t *timer;
    uint32_t started_at, sweep_started_at;
    int32_t start_value, target_value;
    bool has_reading, sweeping;
} dashboard_arc_motion;
/* band may be NULL; it follows the arc value as a soft inner glow. */
void dashboard_arc_init(dashboard_arc_motion *motion, lv_obj_t *arc, lv_obj_t *band);
/* Changing max keeps the needle's proportion and eases to the new value. */
void dashboard_arc_update(dashboard_arc_motion *motion, int32_t max, int32_t value, bool valid);
/* Opening sweep: 0 -> full scale -> live value (or 0) over DASHBOARD_SWEEP_MS. */
enum { DASHBOARD_SWEEP_MS = 1400 };
void dashboard_arc_sweep(dashboard_arc_motion *motion, int32_t max);
dashboard_view dashboard_ui_create(lv_obj_t *screen, lv_event_cb_t home,
                                   lv_event_cb_t retry, lv_event_cb_t next, lv_event_cb_t swipe);
/* Highlight page index of count; step -1/+1 slides the readings in from that side, 0 = none. */
void dashboard_show_page(dashboard_view *view, unsigned index, unsigned count, int step);
/* Small marker on the arc at a recorded peak/low (value in arc units). */
void dashboard_peak_marker(dashboard_view *view, int32_t max, int32_t value, bool valid);
/* -1 = previous, +1 = next; consumes the rest of a recognized swipe. */
int dashboard_swipe_step(lv_event_t *event);
lv_obj_t *home_ui_create(lv_event_cb_t dashboard, lv_event_cb_t settings);
bool home_ui_pixel_visible(void);
