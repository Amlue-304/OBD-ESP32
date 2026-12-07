#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    bool valid, battery_present, usb, charging;
    int percent; /* -1 means unavailable, including when no battery is fitted. */
} device_power;
device_power device_power_decode(uint8_t status1, uint8_t status2, int percent);
typedef struct { bool raw, stable, armed; int64_t changed_ms; } device_key;
/* Debounced release: holding BOOT at startup must not toggle the screen. */
bool device_key_update(device_key *key, bool pressed, int64_t now_ms);
typedef struct { bool enabled; uint8_t delay_minutes; } car_usb_config;
#define CAR_USB_DEFAULT_DELAY 3
typedef struct { int64_t deadline_ms; unsigned attempts; } car_usb_power;
bool car_usb_delay_valid(uint8_t minutes);
bool car_usb_power_update(car_usb_power *state, car_usb_config config,
                          device_power power, bool keep_awake, int64_t now_ms);
typedef struct { int64_t deadline_ms; unsigned attempts; } idle_return_state;
bool idle_return_delay_valid(uint8_t minutes);
bool idle_return_update(idle_return_state *state, uint8_t minutes,
                          bool idle, int64_t now_ms);
