#pragma once
#include "map_fix.h"
#include "map_navigation.h"
#include "map_tiles.h"

/* Temporary, fictional on-device replay. No radio, GPS or vehicle state writes. */
void map_demo_start(int64_t now_ms);
void map_demo_stop(void);
bool map_demo_active(void);
bool map_demo_paused(void);
void map_demo_toggle_pause(void);
void map_demo_step(int64_t now_ms);
bool map_demo_fix(map_fix *out);
map_navigation_info map_demo_navigation(int64_t now_ms);
size_t map_demo_route(map_nav_point *out,size_t capacity,uint32_t *revision);
void map_demo_tiles(map_tile_snapshot *out);
unsigned map_demo_width(void);
void map_demo_zoom(void);
