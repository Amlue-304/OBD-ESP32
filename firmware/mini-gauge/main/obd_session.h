#pragma once
#include "obd.h"
#include "telemetry.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    unsigned phase, cursor;
    int pending_pid;
    bool awaiting, failed;
    uint32_t supports[3];
    unsigned search_attempts;
    bool initial_can_support_valid;
    struct { int source; uint32_t mask; } initial_iso, initial_kwp;
    obd_protocol protocol;
    int ecu_source;
    int64_t search_ready_ms;
} obd_session;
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
/* Call once per complete prompt-terminated response. */
bool obd_session_reply(obd_session *s, const char *response, telemetry *values, int64_t now_ms);
bool obd_session_active(const obd_session *s);
/* Delay a repeated vehicle search, without blocking the radio task. */
unsigned obd_session_delay_ms(const obd_session *s, int64_t now_ms);
