#pragma once
#include "lvgl.h"
typedef struct { uint8_t timeout_minutes; bool pixel_shift,driving_always_on; } screen_care_config;
typedef struct { bool (*set_awake)(bool awake,void *context); void *context; } screen_care_io;
/* All calls belong to the LVGL thread / display lock. Automatic panel sleep
 * leaves communications, touch and AXP2101 power-off policy running. */
void screen_care_init(lv_display_t *display,lv_indev_t *touch,screen_care_io io);
void screen_care_register_driving(lv_obj_t *screen);
bool screen_care_is_driving(void);
void screen_care_note_content(void);
bool screen_care_is_asleep(void);
bool screen_care_wake(void);
screen_care_config screen_care_get_config(void);
bool screen_care_set_config(screen_care_config config);
