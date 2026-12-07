#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "map_grid.h"
#define MAP_PHONE_MAGIC 0x52
#define MAP_PHONE_LIMIT (256*1024)
#define MAP_PHONE_STATUS_BYTES 32
#define MAP_PHONE_CAP_STYLE_CONTROL 32u
#define MAP_PHONE_CAP_EXTENDED_STYLES 64u
#define MAP_PHONE_EMPTY_INVENTORY 128u
#define MAP_PHONE_CAP_ROAD_MATCH 256u
#define MAP_PHONE_SURFACE_ONLY 512u
#define MAP_PHONE_CAP_DEMO_CONTROL 1024u
#define MAP_PHONE_DEMO_ACTIVE 2048u
#define MAP_PHONE_DEMO_PAUSED 4096u
#define MAP_PHONE_MAP_PAGE_CLOSED 8192u
typedef struct { uint32_t id; int32_t latitude_e7,longitude_e7; unsigned width_m,theme,kind; double span; } map_phone_frame;
bool map_phone_init(void);
bool map_phone_active(void);
bool map_phone_uses_tiles(void);
/* Explicit local-radar capability: no basemap payload is needed. */
void map_phone_local_radar(bool active);
void map_phone_surface_only(bool active);
/* UI owns demand and output pixels. Radio callbacks only fill a bounded packet. */
void map_phone_demand(unsigned width_m,unsigned theme,int32_t latitude_e7,int32_t longitude_e7);
bool map_phone_receive(const uint8_t *data,size_t size,int64_t now_ms);
/* Radio queues the latest selection; only the UI applies/persists it. */
bool map_phone_take_theme(unsigned *theme);
/* Radio queues a phone demo command; the LVGL task applies it. */
bool map_phone_take_demo(unsigned *mode);
void map_phone_set_demo_state(bool active,bool paused);
void map_phone_status(uint8_t out[MAP_PHONE_STATUS_BYTES],int64_t now_ms);
void map_phone_disconnect(void);
/* At most 8192 output bytes per call; true publishes a complete checked image. */
bool map_phone_step(uint16_t *output,size_t pixel_count,map_phone_frame *frame,int64_t now_ms);

/* Tile cache is retained across HOME / temporary radio loss, bounded in PSRAM. */
void map_phone_set_page_open(bool open);
void map_phone_suspend(void);
void map_phone_resume_cached(void);
bool map_phone_mosaic(uint16_t *output,map_phone_frame *frame,int ahead_x,int ahead_y);
bool map_phone_composing(void);
void map_phone_use_front(const uint16_t *pixels,const map_phone_frame *frame);

typedef enum {MAP_PHONE_TILES_NONE,MAP_PHONE_TILES_READY,MAP_PHONE_TILES_RELEASE} map_phone_tiles_result;
/* UI-only. Release the old view before switching back to mosaic mode. */
void map_phone_set_direct_tiles(bool enabled);
map_phone_tiles_result map_phone_take_tiles(map_grid_view *view,map_phone_frame *frame);
void map_phone_release_tiles(void);

/* One output lease, serviced by the existing map worker. No extra task/stack.
 * The UI must not write its back canvas while work_active() is true. */
typedef enum {MAP_PHONE_WORK_FALLBACK,MAP_PHONE_WORK_WAIT,MAP_PHONE_WORK_QUEUED,MAP_PHONE_WORK_READY} map_phone_work_result;
void map_phone_worker_available(bool available);
map_phone_work_result map_phone_work_poll(uint16_t *output,map_phone_frame *frame,int64_t now_ms);
bool map_phone_work_run(void);
void map_phone_work_cancel(void);
bool map_phone_work_active(void);

void map_phone_read(uint8_t out[MAP_PHONE_STATUS_BYTES],int64_t now_ms);
/* Heading-up engine tile source: newest received tile parameters for this
 * width/theme, and a copy of one raw received tile (out NULL: CRC only). */
bool map_phone_tile_profile(unsigned width,unsigned theme,map_grid_key *out);
bool map_phone_copy_tile(const map_grid_key *key,uint8_t *out,size_t capacity,size_t *length,uint32_t *crc);
