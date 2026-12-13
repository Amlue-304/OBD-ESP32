#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { CX_STARTING, CX_SCANNING, CX_CANDIDATE, CX_CONNECTING, CX_PAIRING,
               CX_DISCOVERING, CX_READY, CX_STREAMING, CX_STOPPING, CX_FAILED, CX_RETRY_WAIT } cx_status;
void cx_ble_start(void);
void cx_ble_set_enabled(bool enabled);
cx_status cx_ble_status(void);
bool cx_ble_is_enabled(void);
bool cx_ble_write_command(uint16_t handle, uint16_t write_handle, const uint8_t *data, size_t len);
void cx_ble_abort(uint16_t handle);
void cx_ble_mark_streaming(uint16_t handle);
void cx_ble_set_unavailable(void);
void cx_ble_failure_text(char *text,size_t capacity);
/* Name of the adapter in use, else the last working one, else "OBD". ASCII only. */
void cx_ble_adapter_name(char *text,size_t capacity);
