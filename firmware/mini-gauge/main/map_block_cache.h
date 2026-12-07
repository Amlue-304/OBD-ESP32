#pragma once
#include "map_grid.h"
#include <stddef.h>
typedef struct {
    map_grid_key key;
    uint16_t *pixels;
    uint32_t crc,stamp;
    bool valid;
} map_block;
typedef struct {
    map_block slots[MAP_GRID_SLOTS];
    uint32_t revision,clock,pinned,display_pins,retired;
    uint32_t compose_revision,front_revision,lookup_scans;
    struct {int32_t latitude,longitude;unsigned width,theme;int ahead_x,ahead_y;uint32_t revision;bool valid;} probe;
    int reserved;
    bool composing,have_front,front_complete,compose_complete;
    struct {const uint16_t *pixels;int32_t latitude,longitude;double span;unsigned width,theme;} fallback;
    int64_t fallback_x,fallback_y,fallback_step;
    unsigned compose_tiles;
    uint16_t fallback_background;
    uint16_t *output;
    unsigned row;
    int32_t center_x,center_y,last_x,last_y;
    map_grid_key profile,last_profile;
    unsigned indices[9];
    uint32_t signature,last_signature;
    void *(*allocate)(size_t);
} map_block_cache;
typedef struct {int32_t latitude,longitude;double span;unsigned width,theme,tiles;} map_block_mosaic;
void map_block_init(map_block_cache *cache,void *(*allocate)(size_t));
void map_block_clear(map_block_cache *cache);
void map_block_cancel_mosaic(map_block_cache *cache);
/* Read-only front lease; no allocation. Caller keeps it immutable until done. */
void map_block_use_front(map_block_cache *cache,const uint16_t *pixels,const map_block_mosaic *frame);
int map_block_find(const map_block_cache *cache,const map_grid_key *key);
/* -2 means temporarily pinned, -1 means memory unavailable. */
int map_block_reserve(map_block_cache *cache,const map_grid_key *key,int32_t latitude,int32_t longitude);
void map_block_commit(map_block_cache *cache,unsigned slot,const map_grid_key *key,uint32_t crc);
bool map_block_begin(map_block_cache *cache,int32_t latitude,int32_t longitude,unsigned width,unsigned theme,int ahead_x,int ahead_y);
/* Eight bounded rows, with geographic fallback for missing detail blocks. */
bool map_block_step(map_block_cache *cache,uint16_t *output,map_block_mosaic *frame);
/* The display owns one immutable view until it replaces or releases it. */
bool map_block_take_view(map_block_cache *cache,map_grid_view *view,map_block_mosaic *frame);
void map_block_release_view(map_block_cache *cache);
