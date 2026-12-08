#pragma once
#include "lvgl.h"
#include <stdbool.h>

/* Tilt maze screen: level menu with best times, the round maze, and a pause
 * card. The accelerometer and game timer run only while the screen is
 * loaded. home is called by the menu's back key and the "moving" card. */
lv_obj_t *maze_ui_create(lv_event_cb_t home);
/* While the car moves the game pauses behind a card and new rounds are
 * refused; called on the LVGL task with fresh speed readings. */
void maze_ui_set_moving(bool moving);
