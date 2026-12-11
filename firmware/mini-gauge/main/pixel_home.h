#pragma once

#include "lvgl.h"
#include <stdint.h>

void pixel_home_create(lv_obj_t *parent);
void pixel_home_tick(int64_t now_ms);
/* Advance the car animation; call about every 20 ms while the home screen is on. */
void pixel_home_animate(int64_t now_ms);
/* Background scene (index into pixel_backgrounds); a tap on the home cycles it and
 * reports the new index so the caller can store it. */
void pixel_home_set_background(unsigned index);
unsigned pixel_home_background(void);
void pixel_home_on_background_change(void (*changed)(unsigned));
