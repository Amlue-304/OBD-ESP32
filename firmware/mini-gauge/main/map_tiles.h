#pragma once
#include "map_vector.h"
typedef enum { MAP_TILES_WAIT_GPS,MAP_TILES_WAIT_WIFI,MAP_TILES_LOADING,MAP_TILES_READY,MAP_TILES_PARTIAL,MAP_TILES_ERROR } map_tiles_state;
typedef struct {map_tiles_state state;unsigned loaded,total;} map_tiles_info;
bool map_tiles_init(void);
void map_tiles_set_active(bool active);
void map_tiles_wake_background(void);
unsigned map_tiles_width_m(void);
double map_tiles_span(int32_t latitude_e7);
void map_tiles_cycle_zoom(void);
map_tiles_info map_tiles_status(void);
/* Changes only when downloaded geometry is committed to the cache. */
uint32_t map_tiles_revision(void);
typedef void (*map_tile_visitor)(int x,int y,unsigned extent,const map_segment *segments,size_t count,void *context);
/* Visitor runs under a cache mutex. It must not call another map_tiles API. */
void map_tiles_visit(map_tile_visitor visitor,void *context);
typedef void (*map_area_visitor)(int x,int y,const map_area_mesh *mesh,void *context);
void map_tiles_visit_areas(map_area_visitor visitor,void *context);
/* Read leases keep geometry immutable while a sliced render job is running.
 * A worker may only evict an unleased slot. Release on commit/cancel/HOME. */
typedef struct {
    int x,y;
    unsigned extent,slot,generation;
    const map_segment *segments;
    size_t count;
    map_area_mesh areas;
} map_tile_view;
typedef struct {map_tile_view tiles[4];unsigned count;uint32_t revision;} map_tile_snapshot;
bool map_tiles_acquire(map_tile_snapshot *snapshot);
void map_tiles_release(map_tile_snapshot *snapshot);
