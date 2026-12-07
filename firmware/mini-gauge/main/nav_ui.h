#pragma once
#include "map_match.h"
#include "lvgl.h"
void nav_ui_init(lv_obj_t *home);
void nav_ui_open(void);
bool nav_ui_is_open(void);
map_position_mode nav_ui_position_mode(void);
bool nav_ui_set_position_mode(map_position_mode mode);
/* Heading-up map engine (phone tiles). Saved; the legacy path remains the fallback. */
bool nav_ui_map_engine(void);
bool nav_ui_set_map_engine(bool enabled);
