#pragma once
#include "obd.h"
#include "telemetry.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct { uint32_t address, supports[3]; } obd_ecu;
typedef struct { obd_reply replies[OBD_MAX_ECUS]; unsigned count; } obd_discovery;
typedef struct { unsigned char ecu, misses; } obd_metric_route;

typedef struct {
    unsigned phase, cursor;
    int pending_pid;
    bool awaiting, failed;
    obd_ecu ecus[OBD_MAX_ECUS];
    unsigned ecu_count;
    obd_metric_route routes[METRIC_COUNT];
    unsigned search_attempts;
    obd_discovery initial[4];
    obd_protocol protocol;
    int64_t search_ready_ms;
    /* Metrics on the visible gauge page (bit = metric_id). Full polling asks
     * for them in two of every three requests and rotates the rest. */
    uint32_t focus;
    unsigned focus_cursor, slot;
} obd_session;
#define OBD_FOCUS(metric) (UINT32_C(1) << (metric))
/* With this bit, full polling asks only for the focused metrics (timed runs). */
#define OBD_FOCUS_ONLY (UINT32_C(1) << 31)
typedef enum {
    OBD_POLL_OFF,
    OBD_POLL_PAUSED,
    OBD_POLL_SPEED,
    OBD_POLL_HOME,
    OBD_POLL_FULL
} obd_poll_mode;
void obd_session_start(obd_session *s);
/* Returns the next fixed, read-only command (without CR); NULL when waiting or failed. */
const char *obd_session_next(obd_session *s);
const char *obd_session_next_for_mode(obd_session *s, obd_poll_mode mode);
/* Cleared by obd_session_start; takes effect from the next request. */
void obd_session_set_focus(obd_session *s, uint32_t metrics);
/* Call once per complete prompt-terminated response. */
bool obd_session_reply(obd_session *s, const char *response, telemetry *values, int64_t now_ms);
bool obd_session_active(const obd_session *s);
/* Delay a repeated vehicle search, without blocking the radio task. */
unsigned obd_session_delay_ms(const obd_session *s, int64_t now_ms);
