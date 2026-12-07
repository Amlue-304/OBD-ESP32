#pragma once
#include "map_scale.h"
#include "map_vector.h"
#include <math.h>
#include <stdint.h>
#define MAP_GRID_PIXELS 256
#define MAP_GRID_SLOTS 16
typedef struct {
    const uint16_t *pixels[9];
    int x, y; /* First tile's origin relative to the existing map canvas. */
} map_grid_view;
/* Integer world size makes the custom metre-scale grid periodic at the date
 * line. Latitude reference is quantised by the phone, never by GPS noise. */
static inline uint32_t map_grid_count(int32_t reference_latitude,unsigned width_m)
{
    double span=map_scale_span(reference_latitude,width_m);
    if(!span||!(width_m==150||width_m==400||width_m==1000))return 0;
    double n=round(MAP_VECTOR_WORLD*466.0/(span*MAP_GRID_PIXELS));
    return n>=3&&n<=INT32_MAX/MAP_GRID_PIXELS?(uint32_t)n:0;
}
static inline int32_t map_grid_wrap(int64_t x,uint32_t count)
{int64_t v=x%count;return (int32_t)(v<0?v+count:v);}
static inline double map_grid_scale(uint32_t count)
{return (double)count*MAP_GRID_PIXELS/MAP_VECTOR_WORLD;}
typedef struct {
    int32_t x,y,reference_latitude;
    uint32_t source;
    uint16_t width;
    uint8_t theme;
} map_grid_key;
static inline bool map_grid_equal(const map_grid_key *a,const map_grid_key *b)
{return a->x==b->x&&a->y==b->y&&a->reference_latitude==b->reference_latitude&&a->source==b->source&&a->width==b->width&&a->theme==b->theme;}
