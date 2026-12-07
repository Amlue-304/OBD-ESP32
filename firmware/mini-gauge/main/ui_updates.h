#pragma once
#include "lvgl.h"
#include <string.h>
/* Avoid LVGL text allocation, layout and invalidation for unchanged values. */
static inline bool ui_label_text(lv_obj_t *label,const char *text)
{
    if(!strcmp(lv_label_get_text(label),text))return false;
    lv_label_set_text(label,text);return true;
}
static inline void ui_label_color(lv_obj_t *label,lv_color_t color)
{
    if(!lv_color_eq(lv_obj_get_style_text_color(label,LV_PART_MAIN),color))
        lv_obj_set_style_text_color(label,color,0);
}
