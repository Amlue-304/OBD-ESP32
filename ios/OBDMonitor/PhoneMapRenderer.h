#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
void *mini_phone_scene_create(int32_t lat,int32_t lon,unsigned width,unsigned theme);
void mini_phone_scene_surface_only(void *scene);
bool mini_phone_scene_add(void *scene,int x,int y,const uint8_t *data,size_t length);
/* Palette + zlib indices (or RGB565 fallback), 640 x 640; no route/position. */
bool mini_phone_scene_encode(void *scene,uint8_t *output,size_t capacity,size_t *length,uint32_t *crc);
void mini_phone_scene_destroy(void *scene);
bool mini_phone_image_validate(const uint8_t *data,size_t length);
uint32_t mini_phone_grid_count(int32_t reference_latitude,unsigned width_m);
void *mini_phone_tile_create(int32_t x,int32_t y,int32_t reference_latitude,unsigned width,unsigned theme);
bool mini_phone_tile_validate(const uint8_t *data,size_t length);

void *mini_phone_preview_create(int32_t lat,int32_t lon,unsigned width,unsigned theme);
void *mini_phone_geometry_create(int x,int y,const uint8_t *data,size_t length);
void mini_phone_geometry_destroy(void *geometry);
bool mini_phone_scene_borrow(void *scene,void *geometry);
uint32_t mini_phone_crc32(const uint8_t *data,size_t length);
/* Schematic previews share the renderer palette: bg/casing/road/minor/water/
 * green/building/outline/route/route-outline/marker/marker-outline. */
uint16_t mini_phone_style_color(unsigned theme,unsigned role);

/* Display pose from a v2 fix and cached geometry, encoded as LE E7/E7/centidegrees. */
void *mini_phone_matcher_create(void);
void mini_phone_matcher_destroy(void *matcher);
bool mini_phone_match_location(void *matcher,const uint8_t *fix,size_t length,int64_t now_ms,
    uint32_t revision,void *const *tiles,size_t count,uint8_t *pose);
