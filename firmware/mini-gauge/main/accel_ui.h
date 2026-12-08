#pragma once
#include "lvgl.h"
#include "accel_timer.h"
#include "accel_records.h"
#include <stdbool.h>
#include <stdint.h>

/* 0-100 km/h timer screen: live speed on the arc, the run time in large
 * digits, the outcome, and a list of the ten fastest runs. */
typedef enum { ACCEL_LINK_OFF, ACCEL_LINK_CONNECTING, ACCEL_LINK_NO_SPEED, ACCEL_LINK_LIVE } accel_link;
typedef struct {
    accel_link link;
    accel_state state;
    accel_outcome outcome;  /* for ACCEL_DONE / ACCEL_ABORTED */
    double kmh;             /* latest speed, valid when link is ACCEL_LINK_LIVE */
    uint32_t shown_ms;      /* running or final time */
    unsigned rank;          /* 1..10 after a counted run, 0 otherwise */
    uint16_t rate_x10;      /* readings per second x10 (live rate or the run's) */
    uint32_t best_ms;       /* 0 when there is no record yet */
} accel_ui_model;

/* clear is called after a confirmed second tap on the list's clear key. */
lv_obj_t *accel_ui_create(lv_event_cb_t home, lv_event_cb_t clear);
/* Labels and arc redraw only when their text or value changes. */
void accel_ui_update(const accel_ui_model *model);
/* Rebuild the record list (fastest first, with the local date of each run). */
void accel_ui_records(const accel_records *records);
void accel_ui_show_records(bool show);
bool accel_ui_records_visible(void);
