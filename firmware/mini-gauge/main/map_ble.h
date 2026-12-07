#pragma once
#include <stdbool.h>
#include "map_fix.h"
typedef enum { MAP_OFF, MAP_ADVERTISING, MAP_CONNECTED, MAP_FAILED } map_ble_state;
bool map_ble_init(void);
bool map_ble_pair(void);
void map_ble_stop(void);
void map_ble_reset(void);
map_ble_state map_ble_status(void);
bool map_ble_snapshot(map_fix *out);
