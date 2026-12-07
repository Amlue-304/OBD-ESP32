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
static void map_stationary_anchor(map_stationary_state *state, map_location_sample sample)
{
    state->anchor_valid = true;
    state->anchor_latitude_e7 = sample.latitude_e7;
    state->anchor_longitude_e7 = sample.longitude_e7;
    state->anchor_accuracy_cm = sample.accuracy_cm;
}
bool map_stationary_update(map_stationary_state *state, bool map_active,
                           map_location_sample sample, int64_t now_ms)
{
    if (!map_active) {
        *state = (map_stationary_state){0};
        return false;
    }
    if (sample.fresh) {
        bool usable_position = sample.accuracy_cm == UINT16_MAX || sample.accuracy_cm <= 2500;
        bool moving = sample.speed_cm_s != UINT16_MAX && sample.speed_cm_s >= 100;
        if (usable_position) {
            if (!state->anchor_valid) map_stationary_anchor(state, sample);
            else {
                double latitude_m = ((double)sample.latitude_e7 - state->anchor_latitude_e7) * 0.011132;
                int64_t longitude_e7 = (int64_t)sample.longitude_e7 - state->anchor_longitude_e7;
                if (longitude_e7 > 1800000000LL) longitude_e7 -= 3600000000LL;
                else if (longitude_e7 < -1800000000LL) longitude_e7 += 3600000000LL;
                double longitude_m = longitude_e7 * 0.011132 *
                    cos(state->anchor_latitude_e7 * (3.14159265358979323846 / 1800000000.0));
                uint16_t accuracy = sample.accuracy_cm > state->anchor_accuracy_cm &&
                                    sample.accuracy_cm != UINT16_MAX ? sample.accuracy_cm :
                                    state->anchor_accuracy_cm;
                double threshold_m = accuracy == UINT16_MAX ? 25.0 :
                    fmax(25.0, accuracy * 0.02);
                if (hypot(latitude_m, longitude_m) >= threshold_m) moving = true;
            }
            if (moving) map_stationary_anchor(state, sample);
        }
        if (moving) state->timer = (idle_return_state){0};
    }
    return idle_return_update(&state->timer, MAP_STATIONARY_RETURN_MINUTES, true, now_ms);
}
