#pragma once
#include <stdint.h>
#include <stddef.h>
#define MAP_THEME_COUNT 5
typedef struct {
    const char *name;
    uint16_t background,casing,road,minor,marker,outline;
    uint16_t water,green,building,building_outline;
    uint16_t route,route_outline,rail,light_rail,rail_bridge,tunnel,bridge;
} map_palette;
const map_palette *map_theme_palette(unsigned theme);
void map_theme_grid(uint16_t *pixels,int width,int height,unsigned theme);
/* Bounded colour preview; the exact phone-rendered style replaces it. */
void map_theme_preview(const uint16_t *source,uint16_t *target,unsigned width,unsigned height,
                       unsigned from,unsigned to,size_t first,size_t count);
