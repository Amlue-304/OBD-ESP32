#pragma once
#include "map_motion.h"
#include "map_navigation.h"
#define MAP_RADAR_LINES 64
typedef struct { float x1,y1,x2,y2; } map_radar_line;
typedef struct {
    map_radar_line lines[MAP_RADAR_LINES];
    unsigned count;
    float target_x,target_y;
    bool target_valid,target_outside;
} map_radar_view;
/* Relative screen pixels, heading-up, with bounded nearby forward geometry.
 * Full route data stays in its existing service; no map tiles are accessed. */
void map_radar_build(const map_nav_point *route,size_t count,const map_navigation_info *nav,
    const map_pose *pose,unsigned width_m,map_radar_view *view);
