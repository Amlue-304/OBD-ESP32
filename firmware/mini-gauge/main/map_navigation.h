#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define MAP_NAV_POINTS 2048
#define MAP_NAV_MAGIC 0x4e
typedef struct {int32_t latitude_e7,longitude_e7;} map_nav_point;
enum {MAP_NAV_ACTIVE=1,MAP_NAV_OFF_ROUTE=2,MAP_NAV_ARRIVED=4,MAP_NAV_PAUSED=8,MAP_NAV_APPROACH=16};
typedef struct {
    uint32_t guidance_updates,revision,total_m,total_seconds,remaining_m,remaining_seconds,next_m;
    uint16_t route_id,point_count,sequence,cut_segment,cut_fraction,maneuver_id;
    uint8_t turn,flags;
    bool active,receiving,guidance_fresh,has_cut,surface_only;
    int64_t received_ms;
} map_navigation_info;
bool map_navigation_init(void);
/* N1: probe, begin, ordered point pairs, atomic commit, guidance, clear.
 * N2 adds guidance with the first untraveled segment and its cut fraction.
 * N3 marks approach guidance; next_m is then the distance to the route start.
 * N4 carries a stable maneuver token for per-turn automatic zoom. Op 7 uses
 * flag 32 for a cut and the upper 12 seconds bits for a nonzero maneuver token.
 * Begin byte 18 bit 0 requests a surface-road basemap.
 * All packets are 20 bytes and share the existing encrypted GPS characteristic. */
bool map_navigation_receive(const uint8_t *data,size_t length,int64_t now_ms);
void map_navigation_reset(void);
map_navigation_info map_navigation_status(int64_t now_ms);
size_t map_navigation_copy(map_nav_point *out,size_t capacity,uint32_t *revision);
