#pragma once

#include "lvgl.h"
#include <stdint.h>

void pixel_home_create(lv_obj_t *parent);
void pixel_home_tick(int64_t now_ms);
/* Advance the car animation; call about every 20 ms while the home screen is on. */
void pixel_home_animate(int64_t now_ms);
