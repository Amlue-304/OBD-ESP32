#pragma once
#include "lvgl.h"
#include "device_state.h"
#include "nav_voice.h"
/* UI/power/brightness entry points run on the LVGL task (or under its lock). */
void device_services_init(lv_obj_t *home);
void device_services_home_page_changed(bool pixel_page);
device_power device_power_snapshot(void);
/* Request AXP2101 rail shutdown; failure leaves the UI usable. */
bool device_power_off(void);
car_usb_config device_car_usb_power_get_config(void);
bool device_car_usb_power_set_config(car_usb_config config);
unsigned device_car_usb_remaining_seconds(void);
uint8_t device_idle_return_minutes(void);
bool device_idle_return_set(uint8_t minutes);
void device_idle_register_obd_screen(lv_obj_t *screen, lv_event_cb_t return_home);
void device_idle_register_map_screen(lv_obj_t *screen, lv_event_cb_t return_home);
uint8_t device_battery_charge_limit(void); /* 0, 80 or 90 percent. */
bool device_battery_protection_pending(void);
bool device_battery_charge_limit_set(uint8_t percent);
/* True during automatic display sleep or a pending PMU shutdown request. */
bool device_screen_is_off(void);
void device_brightness_set(int percent);
int device_volume(void);
bool device_muted(void);
void device_audio_set(int volume, bool muted);
bool device_audio_save(void);
bool device_audio_test(void);
void device_audio_navigation_play(nav_voice_cue cue);
void device_audio_navigation_cancel(void);
const char *device_audio_status(void);
