#include "device_state.h"
#include <math.h>
device_power device_power_decode(uint8_t s1, uint8_t s2, int percent)
{
    device_power p = {.valid = true, .battery_present = (s1 & 8) != 0,
        .usb = (s1 & 0x20) && !(s2 & 8), .percent = -1};
    p.charging = p.battery_present && ((s2 >> 5) == 1);
    if (p.battery_present && percent >= 0 && percent <= 100) p.percent = percent;
    return p;
}
bool device_key_update(device_key *k, bool pressed, int64_t now_ms)
{
    if (pressed != k->raw) { k->raw = pressed; k->changed_ms = now_ms; }
    if (now_ms - k->changed_ms < 40 || k->stable == k->raw) return false;
    k->stable = k->raw;
    if (k->stable) return false;
    bool fire = k->armed;
    k->armed = true;
    return fire;
}
bool car_usb_delay_valid(uint8_t minutes)
{
    return minutes == 1 || minutes == 3 || minutes == 5 || minutes == 10;
}
bool car_usb_power_update(car_usb_power *state, car_usb_config config,
                          device_power power, bool keep_awake, int64_t now_ms)
{
    if (!config.enabled || keep_awake || !power.valid || power.usb || !power.battery_present) {
        *state = (car_usb_power){0};
        return false;
    }
    if (state->attempts >= 2) return false;
    if (!state->deadline_ms) {
        state->deadline_ms = now_ms + (int64_t)config.delay_minutes * 60000;
        return false;
    }
    if (now_ms < state->deadline_ms) return false;
    /* Allow one retry if the PMU request fails or its rails remain on. */
    state->deadline_ms = ++state->attempts == 1 ? now_ms + 15000 : 0;
    return true;
}
bool idle_return_delay_valid(uint8_t minutes)
{
    return minutes == 0 || minutes == 5 || minutes == 10 || minutes == 30;
}
bool idle_return_update(idle_return_state *state, uint8_t minutes,
                          bool idle, int64_t now_ms)
{
    if (!idle || !minutes) { *state = (idle_return_state){0}; return false; }
    if (state->attempts >= 2) return false;
    if (!state->deadline_ms) {
        state->deadline_ms = now_ms + (int64_t)minutes * 60000;
        return false;
    }
    if (now_ms < state->deadline_ms) return false;
    state->deadline_ms = ++state->attempts == 1 ? now_ms + 15000 : 0;
    return true;
}
