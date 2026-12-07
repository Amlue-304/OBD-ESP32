#pragma once
#include "lvgl.h"
lv_display_t *gauge_display_start(void);
lv_indev_t *gauge_display_touch(void);
bool gauge_display_power(bool on);

int gauge_display_brightness_set(int percent);
#ifdef OBD_DESK_BENCH
uint32_t gauge_display_last_flush_us(void);
#endif
