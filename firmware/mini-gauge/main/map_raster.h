#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
/* Bounded RGB565 software rasterizer. Coordinates may extend outside the image. */
void map_raster_clear(uint16_t *pixels,int width,int height,uint16_t color);
void map_raster_line(uint16_t *pixels,int width,int height,int x1,int y1,int x2,int y2,
                     unsigned thickness,uint16_t color);
typedef struct {float x,y;} map_pointf;
typedef struct {
    const map_pointf *points;
    const uint16_t *rings;
    size_t ring_count;
    int y,last;
    bool active;
} map_polygon_job;
bool map_raster_polygon_begin(map_polygon_job *job,int width,int height,const map_pointf *points,size_t point_count,
                             const uint16_t *rings,size_t ring_count);
bool map_raster_polygon_step(map_polygon_job *job,uint16_t *pixels,int width,int height,float *scratch,uint16_t color,unsigned rows);
/* Even-odd fill supports holes. Scratch must hold at least point_count floats. */
void map_raster_polygon(uint16_t *pixels,int width,int height,const map_pointf *points,size_t point_count,
                        const uint16_t *rings,size_t ring_count,float *scratch,uint16_t color);
