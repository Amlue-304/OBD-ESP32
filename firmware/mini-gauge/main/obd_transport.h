#pragma once
#include "obd_session.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
bool obd_transport_init(void);
void obd_transport_set_polling(bool enabled);
bool obd_transport_polling_enabled(void);
/* Background modes send one PID request per second in total. The latest
 * telemetry remains available to Home/Map through snapshot + telemetry_get. */
void obd_transport_set_mode(obd_poll_mode mode);
obd_poll_mode obd_transport_mode(void);
void obd_transport_connected(uint16_t handle, uint16_t write_handle);
void obd_transport_disconnected(uint16_t handle);
void obd_transport_notify(uint16_t handle, const uint8_t *data, size_t len);
void obd_transport_ack(uint16_t handle, int status);
bool obd_transport_snapshot(telemetry *out);
/* Every vehicle speed reading in arrival order, for timed runs. t_ms is the
 * midpoint between sending the request and completing the reply, the best
 * estimate of when the ECU sampled it. */
typedef struct { double kmh; int64_t t_ms; uint32_t seq; } obd_speed_sample;
enum { OBD_SPEED_HISTORY = 32 };
/* Copies samples newer than *cursor (oldest first) and advances it; returns
 * the count. *lost is set when older samples were overwritten before reading. */
unsigned obd_transport_speed_samples(uint32_t *cursor, obd_speed_sample *out, unsigned max, bool *lost);
/* Cursor positioned after the newest stored reading. */
uint32_t obd_transport_speed_cursor(void);
/* Metrics shown on the gauge page (OBD_FOCUS bits); 0 restores the even rotation. */
void obd_transport_set_focus(uint32_t metrics);
/* Start new peak/low records without dropping the latest readings. */
void obd_transport_clear_extremes(void);
