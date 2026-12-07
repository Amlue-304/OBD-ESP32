#pragma once
#include "esp_gap_ble_api.h"
#include <stdbool.h>
#include <stdint.h>

/* All radio state is serialized across UI, timer and Bluetooth callbacks.
 * GAP is shared by the CX central and phone peripheral. Never dispatch an
 * event to the other connection based solely on a GATT connection id. */
void mini_ble_lock(void);
void mini_ble_unlock(void);
bool mini_ble_cx_peer(const uint8_t *address);
bool map_ble_phone_peer(const uint8_t *address);
void map_ble_gap_event(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param);
