#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MAP_VECTOR_ZOOM 14
#define MAP_VECTOR_WORLD 16384
/* The flags byte uses the old struct's alignment padding (still 10 bytes). */
enum { MAP_ROAD_ONEWAY=1, MAP_ROAD_REVERSE=2,
       MAP_LINE_RAIL=4, MAP_LINE_LIGHT_RAIL=8, MAP_LINE_SUBWAY=12, MAP_LINE_TRAM=16,
       MAP_LINE_KIND_MASK=28, MAP_ROAD_BRIDGE=32, MAP_ROAD_TUNNEL=64, MAP_ROAD_MOTORWAY=128 };
typedef struct { int16_t x1,y1,x2,y2; uint8_t level,flags; } map_segment;
/* Importance occupies two low bits; signed OSM layer occupies six high bits.
 * Metadata still fits the existing 10-byte segment. */
static inline unsigned map_segment_rank(const map_segment *s){return s->level&3;}
static inline int map_segment_layer(const map_segment *s){unsigned n=s->level>>2;return n>=32?(int)n-64:(int)n;}
static inline bool map_segment_is_road(const map_segment *s){return !(s->flags&MAP_LINE_KIND_MASK)&&map_segment_rank(s)!=0;}
typedef enum { MAP_VECTOR_OK, MAP_VECTOR_LIMIT, MAP_VECTOR_INVALID } map_vector_result;
/* Decodes only OpenMapTiles transportation lines. No allocation or text retention. */
map_vector_result map_vector_decode(const uint8_t *data,size_t length,map_segment *out,size_t capacity,size_t *count,unsigned *extent);
bool map_vector_world(int32_t latitude_e7,int32_t longitude_e7,double *x,double *y);
/* Inverse of map_vector_world; x wraps around the world. */
bool map_vector_unworld(double x,double y,int32_t *latitude_e7,int32_t *longitude_e7);
double map_vector_delta_x(double x,double center);
typedef struct {int16_t x,y;} map_vertex;
typedef enum {MAP_AREA_WATER=1,MAP_AREA_GREEN=2,MAP_AREA_BUILDING=3} map_area_kind;
typedef struct {
    uint32_t first_vertex;
    uint16_t first_ring,ring_count,extent;
    uint8_t kind;
    int16_t min_x,min_y,max_x,max_y;
} map_polygon;
typedef struct {
    map_polygon *polygons;
    map_vertex *vertices;
    uint16_t *rings;
    size_t polygon_count,vertex_count,ring_count;
    size_t polygon_capacity,vertex_capacity,ring_capacity;
    bool natural_limited;
} map_area_mesh;
/* Retains complete outer rings and their holes; partial polygons are omitted.
 * Scratch bounds the size of a single ring and polygon. No allocations. */
map_vector_result map_vector_decode_areas(const uint8_t *data,size_t length,map_area_mesh *mesh,
                                          map_vertex *scratch,size_t scratch_capacity);
