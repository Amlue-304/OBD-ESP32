#pragma once
#include "lvgl.h"
#include <stdbool.h>
void boot_ui_create(lv_obj_t *screen);
typedef struct {
    lv_obj_t *screen, *title, *value, *unit, *detail, *mode, *status, *arc, *controls;
} dashboard_view;
typedef struct {
    lv_obj_t *arc;
    lv_timer_t *timer;
    uint32_t started_at;
    int32_t start_value, target_value;
    bool has_reading;
} dashboard_arc_motion;
void dashboard_arc_init(dashboard_arc_motion *motion, lv_obj_t *arc);
void dashboard_arc_update(dashboard_arc_motion *motion, int32_t max, int32_t value, bool valid);
dashboard_view dashboard_ui_create(lv_obj_t *screen, lv_event_cb_t home,
                                   lv_event_cb_t retry, lv_event_cb_t next, lv_event_cb_t swipe);
/* -1 = previous, +1 = next; consumes the rest of a recognized swipe. */
int dashboard_swipe_step(lv_event_t *event);
lv_obj_t *home_ui_create(lv_event_cb_t dashboard, lv_event_cb_t map,
                         lv_event_cb_t settings);
bool home_ui_pixel_visible(void);
