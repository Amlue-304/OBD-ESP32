#pragma once

#include "lvgl.h"
#include <stdbool.h>

/* Plays the supplied animation once, then invokes done on the LVGL task. */
bool boot_animation_start(lv_obj_t *screen, void (*done)(void *), void *context);
