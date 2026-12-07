#pragma once
#include "map_navigation.h"

typedef enum {
    NAV_VOICE_NONE,
    NAV_VOICE_KM_LEFT, NAV_VOICE_KM_RIGHT,
    NAV_VOICE_M500, NAV_VOICE_M200, NAV_VOICE_M100,
    NAV_VOICE_M50, NAV_VOICE_M10,
    NAV_VOICE_LEFT, NAV_VOICE_RIGHT
} nav_voice_cue;
typedef struct {
    uint32_t revision;
    uint32_t closest_m;
    uint16_t route_id, maneuver_id;
    uint8_t direction, fired_mask;
    bool demo, have_distance;
} nav_voice_state;

nav_voice_cue nav_voice_update(nav_voice_state *state, map_navigation_info nav,
                               bool gps_fresh, bool connected, bool demo);
