#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int32_t latitude_e7, longitude_e7;
    uint16_t heading_deg; /* 0..359, or 65535 when unavailable */
    int64_t received_ms;
    bool valid;
    uint8_t version;
    uint16_t heading_cdeg, speed_cm_s, accuracy_cm, source_age_ms, sequence;
    int32_t road_latitude_e7, road_longitude_e7;
    uint16_t road_heading_cdeg;
    bool road_matched;
} map_fix;

/* Version 1: version, flags, signed lat/lon E7 LE, heading LE. */
bool map_fix_decode(map_fix *out, const uint8_t *data, size_t length, int64_t now_ms);
#define MAP_FIX_MATCHED_COMMAND 11
/* Raster command: 82, command, ordinary v2 fix, matched lat/lon/heading. */
bool map_fix_decode_matched(map_fix *out,const uint8_t *data,size_t length,int64_t now_ms);
bool map_fix_fresh(const map_fix *fix, int64_t now_ms);
/* Presentation only: retain a marked last position, never renew GPS/nav age. */
bool map_fix_display_visible(const map_fix *last_good,int64_t now_ms,bool connected);
int64_t map_fix_age_ms(const map_fix *fix, int64_t now_ms);
/* Reject duplicates/out-of-order fixes without renewing their source age. */
bool map_fix_accept(map_fix *latest, const map_fix *incoming);
bool map_fix_tokyo_pixel(const map_fix *fix, int *x, int *y);
