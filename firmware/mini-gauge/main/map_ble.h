#pragma once
/* Phone link (iPhone app <-> display): fuel calibration and clock sync.
 * The name and the "OBD MAP" advertisement are kept for app compatibility;
 * map and navigation traffic was retired (tag archive/map-navigation). */
#include <stdbool.h>
typedef enum { MAP_OFF, MAP_ADVERTISING, MAP_CONNECTED, MAP_FAILED } map_ble_state;
bool map_ble_init(void);
bool map_ble_pair(void);
void map_ble_stop(void);
void map_ble_reset(void);
map_ble_state map_ble_status(void);
