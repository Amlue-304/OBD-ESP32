#pragma once
#include "map_tiles.h"
#include "map_raster.h"
#include "map_scale.h"
#include "map_navigation.h"
#define MAP_RENDER_POINTS 8192
#define MAP_RENDER_LINES 4096
#define MAP_RENDER_BUDGET_US 6000

typedef struct {
    int32_t latitude_e7,longitude_e7;
    unsigned width_m,theme;
    bool has_fix,surface_only;
} map_render_scene;
typedef struct {
    unsigned water,green,buildings,building_omitted,rail_lines,bridge_lines;
    unsigned slices,steps,max_slice_us;
    uint64_t cpu_us,stage_us[5];
    unsigned transform_updates;
    bool geometry_limited;
} map_render_stats;
typedef struct {
    float ox,oy,scale;
    unsigned extent;
    bool areas_near;
} map_render_transform;
typedef struct {
    map_render_scene scene;
    const map_tile_snapshot *source;
    const map_nav_point *route;
    size_t route_count;
    uint16_t *pixels;
    map_segment *lines;
    map_pointf *points;
    float *crossings;
    size_t line_count,tile,index,poly_points,projected_points,outline_ring,outline_edge,outline_offset;
    const map_area_mesh *mesh;
    const map_polygon *poly;
    const uint16_t *rings;
    double cx,cy,span;
    map_render_transform transforms[4];
    uint32_t occupied_layers[4];
    float ox,oy,scale;
    map_polygon_job fill;
    unsigned phase,kind,zone,row,poly_phase,pass,project_pass;
    int layer_key,min_layer,max_layer;
    bool active,done;
    bool world_grid;
    int32_t grid_x,grid_y;
    map_render_stats stats;
} map_render;
bool map_render_begin(map_render *job,const map_render_scene *scene,const map_tile_snapshot *source,
                      uint16_t *pixels,map_segment *lines,map_pointf *points,float *crossings);
/* A soft time budget: returns between bounded primitives/one polygon scanline.
 * Front image and raw geometry are never modified. No allocation or LVGL. */
bool map_render_step(map_render *job,unsigned budget_us,uint64_t (*clock_us)(void));
