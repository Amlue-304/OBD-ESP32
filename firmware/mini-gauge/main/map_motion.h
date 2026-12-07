#pragma once
#include "map_fix.h"
typedef struct {
    double latitude_e7,longitude_e7,heading_deg;
    bool valid,heading_valid;
} map_pose;
typedef struct {
    map_pose pose;
    map_fix source;
    int64_t evaluated_ms;
    bool initialized;
} map_motion;
/* A stale/invalid source freezes the last pose; it never renews its age. */
bool map_motion_step(map_motion *motion,const map_fix *fix,int64_t now_ms,map_pose *out);
