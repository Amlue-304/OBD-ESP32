#pragma once
#include "map_motion.h"
#include "map_tiles.h"

typedef enum { MAP_POSITION_CAR, MAP_POSITION_AUTO, MAP_POSITION_FREE } map_position_mode;
typedef struct {
    double x1,y1,x2,y2,ux,uy;
    uint64_t key;
    uint8_t level,flags;
    bool valid;
} map_match_road;
typedef struct {
    map_match_road road,pending;
    map_fix last_sample;
    map_pose last_output;
    int64_t evaluated_ms,queried_ms,high_since_ms,last_fast_ms;
    uint32_t revision,queries;
    uint16_t queried_sequence;
    unsigned pending_hits,fast_hits;
    map_position_mode mode;
    bool initialized,tracked,snapped,vehicle,high_pending;
    double correction_m;
} map_match;
typedef void (*map_match_road_source)(void *roads,map_tile_visitor visitor,void *context);
/* Display-only matching. Neither raw fixes, freshness nor download centers are
 * changed. CAR is explicit intent; AUTO is a speed heuristic, not activity ID. */
bool map_match_step(map_match *match,map_position_mode mode,const map_fix *fix,
                    const map_pose *raw,int64_t now_ms,uint32_t revision,
                    map_match_road_source roads,void *roads_context,map_pose *out);
