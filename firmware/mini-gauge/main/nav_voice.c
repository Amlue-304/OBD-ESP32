#include "nav_voice.h"
#include <string.h>

/* Descending distance lets a single GPS jump select the most urgent cue. */
static const uint16_t thresholds[] = {1000, 500, 200, 100, 50, 10, 5};
static const uint8_t first_sample_window[] = {100, 50, 25, 15, 8, 3, 5};

static uint8_t turn_direction(uint8_t turn)
{
    switch (turn) {
    case 1: case 3: case 5: case 11: return 1;
    case 2: case 4: case 6: case 12: return 2;
    default: return 0;
    }
}

static nav_voice_cue cue_for(unsigned index, uint8_t direction)
{
    static const nav_voice_cue distances[] = {
        NAV_VOICE_NONE, NAV_VOICE_M500, NAV_VOICE_M200,
        NAV_VOICE_M100, NAV_VOICE_M50, NAV_VOICE_M10
    };
    if (index == 0) return direction == 1 ? NAV_VOICE_KM_LEFT : NAV_VOICE_KM_RIGHT;
    if (index == 6) return direction == 1 ? NAV_VOICE_LEFT : NAV_VOICE_RIGHT;
    return distances[index];
}

nav_voice_cue nav_voice_update(nav_voice_state *state, map_navigation_info nav,
                               bool gps_fresh, bool connected, bool demo)
{
    if (!nav.active) {
        memset(state, 0, sizeof(*state));
        return NAV_VOICE_NONE;
    }
    uint8_t direction = turn_direction(nav.turn);
    if (state->revision != nav.revision || state->route_id != nav.route_id ||
        state->maneuver_id != nav.maneuver_id || state->demo != demo ||
        state->direction != direction) {
        *state = (nav_voice_state){.revision = nav.revision, .route_id = nav.route_id,
            .maneuver_id = nav.maneuver_id, .demo = demo, .direction = direction};
    }
    if (!direction || !connected || !gps_fresh || !nav.guidance_fresh || nav.receiving ||
        !nav.maneuver_id || !(nav.flags & MAP_NAV_ACTIVE) ||
        (nav.flags & (MAP_NAV_PAUSED | MAP_NAV_OFF_ROUTE | MAP_NAV_APPROACH | MAP_NAV_ARRIVED)))
        return NAV_VOICE_NONE;

    uint32_t previous = state->closest_m;
    bool first = !state->have_distance;
    if (!first && nav.next_m >= previous) return NAV_VOICE_NONE;
    state->closest_m = nav.next_m;
    state->have_distance = true;

    nav_voice_cue selected = NAV_VOICE_NONE;
    for (unsigned i = 0; i < sizeof(thresholds) / sizeof(thresholds[0]); i++) {
        if (nav.next_m > thresholds[i] || (state->fired_mask & (1u << i))) continue;
        if (first) {
            /* Do not announce a distance already passed before guidance began. */
            state->fired_mask |= 1u << i;
            if (nav.next_m + first_sample_window[i] >= thresholds[i])
                selected = cue_for(i, direction);
        } else if (previous > thresholds[i]) {
            state->fired_mask |= 1u << i;
            selected = cue_for(i, direction);
        }
    }
    return selected;
}
