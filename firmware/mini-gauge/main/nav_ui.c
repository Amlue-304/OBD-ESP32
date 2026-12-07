#include "ui_fonts.h"
#include "ui_updates.h"
#include "nav_ui.h"
#include "map_render.h"
#include "map_navigation.h"
#include "map_demo.h"
#include "map_phone.h"
#include "map_ble.h"
#include "map_tiles.h"
#include "map_raster.h"
#include "map_motion.h"
#include "map_camera.h"
#include "map_radar.h"
#include "map_scale.h"
#include "map_theme.h"
#include "map_engine.h"
#include "wifi_manager.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#ifndef ESP_PLATFORM
#include <time.h>
#endif
#ifdef ESP_PLATFORM
#include "esp_log.h"
#include "map_heading.h"
#include "device_services.h"
#include "screen_care.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#endif

/* LVGL and front presentation belong to UI. Phone decode/copy leases only the
 * back canvas to the existing map worker; cancellation precedes any reuse. */
static lv_obj_t *nav_screen, *home_screen, *marker, *status_label;
static lv_obj_t *navigation_card,*navigation_title,*navigation_distance;
static lv_obj_t *navigation_total,*navigation_total_plate,*navigation_state,*north_badge;
static lv_obj_t *demo_label,*phone_caption;
static unsigned demo_saved_theme;
static bool render_tiles_demo;
static void stop_demo(void);
static bool navigation_compact_center;
#define NAV_MANEUVER_DISTANCE_M 600
#define NAV_CLOSE_ZOOM_DISTANCE_M 100
#define NAV_ZOOM_RESTORE_DELAY_MS 3000
static map_navigation_info displayed_navigation;
static struct {
    uint32_t revision;
    uint16_t route,maneuver,focus;
    unsigned return_width;
    int64_t restore_at;
    bool demo,fired;
} turn_zoom;
static void release_turn_zoom(void);
static bool navigation_arrow_visible,navigation_arrow_held;
static uint8_t navigation_arrow_turn;
static uint32_t navigation_arrow_distance;
#define MAP_GUIDANCE_HOLD_MS 8000
static map_nav_point *route_copy;
static lv_obj_t *map_hud,*map_scale,*home_button,*phone_button,*zoom_button;
#define RADAR_SECTORS 12
#define RADAR_PERIOD_MS 4000
#define RADAR_FRAME_MS 50
static lv_point_precise_t radar_edge[RADAR_SECTORS+1];
static bool radar_sweep_valid;
static lv_image_dsc_t radar_background;
static uint16_t *radar_background_pixels;
static unsigned radar_background_builds,radar_line_tasks;
static bool prepare_radar_background(void);
static map_fix map_center;
static bool map_has_center,surface_only;
static map_motion motion;
static map_match road_match;
static map_position_mode position_mode=MAP_POSITION_CAR;
static map_pose display_pose,last_view_pose;
static bool heading_fused;
#if defined(ESP_PLATFORM) || defined(MAP_UI_TEST)
static map_heading live_heading;
#endif
static int map_offset_x,map_offset_y;
#define STREET_VIEW_MARGIN 20
#define STREET_VIEW_PIXELS (466+2*STREET_VIEW_MARGIN)
#define STREET_HEADING_INTERVAL_MS 120
static bool street_heading_up;
static bool demo_heading_up=true;
static int64_t street_heading_next_ms;
static unsigned camera_heading;
static double camera_cos=1,camera_sin;
static void camera_rotate(double *x,double *y)
{
    if(!camera_heading)return;
    double dx=*x,dy=*y;
    *x=dx*camera_cos-dy*camera_sin;*y=dx*camera_sin+dy*camera_cos;
}
static void camera_set_heading(double degrees)
{
    camera_heading=((int)lround(degrees*10)%3600+3600)%3600;
    double angle=-(double)camera_heading*3.14159265358979323846/1800;
    camera_cos=cos(angle);camera_sin=sin(angle);
}
static void map_frame(lv_timer_t *timer);
static void update_navigation(bool gps_fresh);
static map_segment *screen_roads;
static size_t screen_road_count;
static bool screen_road_limit;
static bool screen_area_limit;
static unsigned visible_areas;
static map_pointf *area_points;
static float *area_crossings;
#define AREA_FRAME_POINTS MAP_RENDER_POINTS
static uint16_t *map_pixels,*back_pixels;
static map_render render_job;
static map_tile_snapshot render_tiles;
static map_fix target_center,render_center;
static uint64_t render_started;
static int marker_offset_x,marker_offset_y;
static bool render_memory_low;
static void render_work(lv_timer_t *timer);
static lv_image_dsc_t map_image;
static unsigned theme_index;
static struct {
    uint16_t *pixels;
    lv_image_dsc_t image;
    const uint16_t *source;
    unsigned heading;
    bool valid;
} demo_rotated;
static unsigned demo_rotation_builds;
#define DEMO_TURN_MS 900
static struct {
    bool active;
    unsigned from,target;
    int64_t elapsed_ms,last_ms;
    unsigned frames,max_build_us;
    uint64_t total_build_us;
} demo_turn;
static struct {
    bool active,after_valid;
    uint32_t revision;
    uint16_t route_id,maneuver;
    unsigned after_heading;
} live_turn;
static struct {
    uint16_t *pixels;
    bool borrowed;
    lv_image_dsc_t image;
    const uint16_t *source;
    unsigned heading;
    int offset_x,offset_y;
    bool valid;
} demo_turn_frame;
static bool allocate_demo_turn_frame(unsigned width)
{
    if(demo_turn_frame.pixels)return true;
    size_t bytes=width*width*sizeof(*demo_turn_frame.pixels);
    if(demo_rotated.pixels){
        demo_turn_frame.pixels=demo_rotated.pixels;
        demo_turn_frame.borrowed=true;
    }else{
#ifdef ESP_PLATFORM
        demo_turn_frame.pixels=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
        demo_turn_frame.pixels=malloc(bytes);
#endif
    }
    if(!demo_turn_frame.pixels)return false;
    demo_turn_frame.image=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
        .w=width,.h=width,.stride=width*2},.data_size=bytes,.data=(const uint8_t *)demo_turn_frame.pixels};
    return true;
}
static void release_demo_turn_frame(void)
{
    if(demo_turn_frame.pixels){
        lv_image_cache_drop(&demo_turn_frame.image);
        if(!demo_turn_frame.borrowed)free(demo_turn_frame.pixels);
    }
    memset(&demo_turn_frame,0,sizeof demo_turn_frame);
}
static bool prepare_demo_turn_frame(void)
{
    if(!demo_turn.active||!demo_turn_frame.pixels||!map_pixels)return false;
    if(demo_turn_frame.valid&&demo_turn_frame.source==map_pixels&&
       demo_turn_frame.heading==camera_heading&&demo_turn_frame.offset_x==map_offset_x&&
       demo_turn_frame.offset_y==map_offset_y)return true;
#ifdef ESP_PLATFORM
    int64_t started=esp_timer_get_time();
#endif
    lv_image_cache_drop(&demo_turn_frame.image);
    if(demo_turn_frame.borrowed&&demo_rotated.valid){
        lv_image_cache_drop(&demo_rotated.image);demo_rotated.valid=false;
    }
    map_camera_render(map_pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,demo_turn_frame.pixels,466,466,
        MAP_CACHE_PIXELS/2+map_offset_x,MAP_CACHE_PIXELS/2+map_offset_y,camera_heading,
        map_theme_palette(theme_index)->background);
    demo_turn_frame.source=map_pixels;demo_turn_frame.heading=camera_heading;
    demo_turn_frame.offset_x=map_offset_x;demo_turn_frame.offset_y=map_offset_y;
    demo_turn_frame.valid=true;
#ifdef ESP_PLATFORM
    unsigned build_us=(unsigned)(esp_timer_get_time()-started);
    demo_turn.frames++;demo_turn.total_build_us+=build_us;
    if(build_us>demo_turn.max_build_us)demo_turn.max_build_us=build_us;
#endif
    return true;
}
static bool allocate_demo_rotated(void)
{
    if(demo_rotated.pixels)return true;
    size_t bytes=MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*sizeof(*demo_rotated.pixels);
#ifdef ESP_PLATFORM
    demo_rotated.pixels=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
    demo_rotated.pixels=malloc(bytes);
#endif
    if(!demo_rotated.pixels)return false;
    demo_rotated.image=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
        .w=MAP_CACHE_PIXELS,.h=MAP_CACHE_PIXELS,.stride=MAP_CACHE_PIXELS*2},
        .data_size=bytes,.data=(const uint8_t *)demo_rotated.pixels};
    return true;
}
static void release_demo_rotated(void)
{
    if(!demo_rotated.pixels)return;
    lv_image_cache_drop(&demo_rotated.image);
    free(demo_rotated.pixels);
    demo_rotated.pixels=NULL;demo_rotated.source=NULL;
    demo_rotated.heading=0;demo_rotated.valid=false;demo_rotated.image=(lv_image_dsc_t){0};
}
static bool prepare_demo_rotated(void)
{
    if(!demo_rotated.pixels||!map_pixels||!camera_heading)return false;
    if(demo_rotated.valid&&demo_rotated.source==map_pixels&&demo_rotated.heading==camera_heading)return true;
#ifdef ESP_PLATFORM
    int64_t started=esp_timer_get_time();
#endif
    lv_image_cache_drop(&demo_rotated.image);
    const unsigned width=MAP_CACHE_PIXELS;
    if(camera_heading%900){
        map_camera_render(map_pixels,width,width,demo_rotated.pixels,width,width,width/2,width/2,
            camera_heading,map_theme_palette(theme_index)->background);
    }else for(unsigned by=0;by<width;by+=16)for(unsigned bx=0;bx<width;bx+=16)
        for(unsigned y=by;y<by+16;y++)for(unsigned x=bx;x<bx+16;x++){
            size_t source;
            if(camera_heading==900)source=x*width+(width-1-y);
            else if(camera_heading==1800)source=(width-1-y)*width+(width-1-x);
            else source=(width-1-x)*width+y; /* 270 degrees. */
            demo_rotated.pixels[y*width+x]=map_pixels[source];
        }
    demo_rotated.source=map_pixels;demo_rotated.heading=camera_heading;demo_rotated.valid=true;
    demo_rotation_builds++;
#ifdef ESP_PLATFORM
    ESP_LOGI("map_ui","Map rotated cache: heading=%u build_us=%u psram_free=%u",
        camera_heading,(unsigned)(esp_timer_get_time()-started),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#endif
    return true;
}
static bool direct_tiles_enabled;
static map_grid_view tile_view;
static lv_image_dsc_t tile_images[9];
static map_phone_frame held_phone_bitmap;
static void release_tile_view(void);
static bool background_valid,background_has_center;
static double background_span;
static uint32_t background_revision;
static unsigned background_theme=MAP_THEME_COUNT,background_width;
static bool auto_phone_link=true;
static uint64_t next_phone_attempt;
static bool phone_mode_seen;
static uint32_t phone_frame_id;
typedef struct {
    int16_t x1,y1,x2,y2;
    uint16_t segment,start,end;
} route_line;
static route_line *route_front,*route_work;
static size_t route_count,route_index,route_build_lines,route_front_lines;
static uint32_t route_revision,route_front_revision;
static int32_t route_lat,route_lon;
static double route_cx,route_cy,route_span;
static double route_front_cx,route_front_cy,route_front_span;
static bool route_projecting;
typedef struct {int16_t x1,y1,x2,y2;} route_screen_line;
typedef struct {
    uint64_t span_bits;
    uint32_t generation;
    int32_t latitude,longitude,offset_x,offset_y;
    uint32_t cut;
} route_screen_key;
static route_screen_line *route_screen;
static route_screen_key route_screen_last;
static size_t route_screen_count;
static bool route_screen_valid;
static unsigned route_screen_heading;
static uint32_t route_front_generation;
static unsigned route_screen_builds,route_line_tasks;
static map_radar_view radar_view;
static uint32_t radar_route_revision=UINT32_MAX;
static size_t radar_route_count;
static void update_radar_overlay(void);
static void invalidate_radar_navigation(const map_radar_view *view);
static void update_route_overlay(void);
static bool phone_style_copy,phone_style_preview;
static bool phone_frame_preview;
static unsigned phone_style_from,phone_style_to;
static size_t phone_style_at;

/* Heading-up engine (phone tiles): a 6x6 ring of palette tiles sampled
 * straight into a full 466 px frame every map tick, rotated continuously.
 * The legacy mosaic path keeps receiving and banking tiles underneath and
 * takes over again whenever the engine cannot draw the vehicle's tile. */
static bool local_radar(void);
static bool ui_phone_map(void);
static unsigned ui_map_width(void);
static uint64_t render_clock(void);
static map_engine engine;
#ifdef MAP_UI_TEST
static bool engine_enabled;
#else
static bool engine_enabled=true;
#endif
static bool engine_ready,engine_active;
static uint16_t *engine_pixels;
static lv_image_dsc_t engine_image;
static float engine_heading;
typedef struct {unsigned frames,renders,max_us;uint64_t total_us;int64_t window_ms;} engine_stats_t;
static engine_stats_t engine_stats;
static int64_t engine_heading_ms;
#ifdef ESP_PLATFORM
static TaskHandle_t engine_task;
static SemaphoreHandle_t engine_go,engine_done;
static void engine_rows_task(void *arg)
{
    (void)arg;
    for(;;){
        xSemaphoreTake(engine_go,portMAX_DELAY);
        map_engine_rows(&engine,engine_pixels,MAP_FRAME_SIZE/2,MAP_FRAME_SIZE);
        xSemaphoreGive(engine_done);
    }
}
#endif
static void *engine_alloc(size_t bytes)
{
#ifdef ESP_PLATFORM
    return heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
    return malloc(bytes);
#endif
}
static bool engine_source(const map_grid_key *key,uint8_t *out,size_t capacity,size_t *length,uint32_t *crc,void *context)
{
    (void)context;return map_phone_copy_tile(key,out,capacity,length,crc);
}
static bool engine_prepare_buffers(void)
{
    if(!engine_ready){map_engine_init(&engine,engine_alloc,false);engine_ready=true;}
    if(!engine_pixels){
        size_t bytes=MAP_FRAME_SIZE*MAP_FRAME_SIZE*sizeof(*engine_pixels);
#ifdef ESP_PLATFORM
        /* Keep headroom for the legacy path that still decodes underneath. */
        if(heap_caps_get_free_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)<bytes+3*1024*1024)return false;
#endif
        engine_pixels=engine_alloc(bytes);
        if(!engine_pixels)return false;
        memset(engine_pixels,0,bytes);
        engine_image=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
            .w=MAP_FRAME_SIZE,.h=MAP_FRAME_SIZE,.stride=MAP_FRAME_SIZE*2},
            .data_size=MAP_FRAME_SIZE*MAP_FRAME_SIZE*2,.data=(const uint8_t *)engine_pixels};
    }
#ifdef ESP_PLATFORM
    if(!engine_task){
        engine_go=xSemaphoreCreateBinary();engine_done=xSemaphoreCreateBinary();
        BaseType_t other=xPortGetCoreID()?0:1;
        if(!engine_go||!engine_done||xTaskCreatePinnedToCore(engine_rows_task,"map_rows",3072,NULL,
            uxTaskPriorityGet(NULL),&engine_task,other)!=pdPASS){
            if(engine_go)vSemaphoreDelete(engine_go);
            if(engine_done)vSemaphoreDelete(engine_done);
            engine_go=engine_done=NULL;engine_task=NULL;
            ESP_LOGW("map_ui","Map engine: second core unavailable; rendering on one core");
        }
    }
#endif
    return true;
}
static void engine_render_rows(void)
{
#ifdef ESP_PLATFORM
    if(engine_task){
        xSemaphoreGive(engine_go);
        map_engine_rows(&engine,engine_pixels,0,MAP_FRAME_SIZE/2);
        xSemaphoreTake(engine_done,portMAX_DELAY);
        return;
    }
#endif
    map_engine_rows(&engine,engine_pixels,0,MAP_FRAME_SIZE);
}
/* Express the engine pose through the globals the route, marker and phone
 * demand already use: a coarse anchor (changes about every 100 m, so the
 * route is reprojected rarely) plus a pixel offset, no marker offset. */
static void engine_apply(void)
{
    if(!engine_active)return;
    const map_view_pose *p=&engine.pose;
    double scale=map_grid_scale(engine.grid_count);
    if(scale<=0)return;
    map_center=(map_fix){0};
    map_center.latitude_e7=(int32_t)(llround(p->latitude_e7/10000.)*10000);
    map_center.longitude_e7=(int32_t)(llround(p->longitude_e7/10000.)*10000);
    background_span=MAP_FRAME_SIZE/scale;
    background_width=engine.profile.width;background_theme=theme_index;
    background_valid=background_has_center=true;
    double ax,ay;map_vector_world(map_center.latitude_e7,map_center.longitude_e7,&ax,&ay);
    map_offset_x=(int)lround(map_vector_delta_x(engine.center_x/scale,ax)*scale);
    map_offset_y=(int)lround((engine.center_y/scale-ay)*scale);
    marker_offset_x=marker_offset_y=0;
    camera_set_heading(engine_heading);
    display_pose.latitude_e7=p->latitude_e7;display_pose.longitude_e7=p->longitude_e7;
    display_pose.valid=true;display_pose.heading_valid=p->heading_valid;
    if(p->heading_valid)display_pose.heading_deg=p->target_heading_deg;
    last_view_pose=display_pose;
    /* Ask the phone for tiles a little ahead of the car (under one tile). */
    target_center=map_center;
    double lead=p->heading_valid?.6*MAP_GRID_PIXELS:0,a=p->target_heading_deg*3.14159265358979323846/180;
    double lx=(engine.center_x+sin(a)*lead)/scale,ly=(engine.center_y-cos(a)*lead)/scale;
    int32_t lat,lon;
    if(map_vector_unworld(lx,ly,&lat,&lon)){target_center.latitude_e7=lat;target_center.longitude_e7=lon;}
    else{target_center.latitude_e7=llround(p->latitude_e7);target_center.longitude_e7=llround(p->longitude_e7);}
    map_has_center=true;
}
static void engine_deactivate(void)
{
    if(!engine_active)return;
    engine_active=false;
    background_valid=false;phone_frame_id=0;
    map_phone_resume_cached(); /* Legacy path recomposes from the banked tiles. */
    camera_set_heading(0);
    if(nav_screen)lv_obj_invalidate(nav_screen);
}
/* One map tick. Returns true when the engine drew this frame. */
static bool engine_frame(int64_t now,const map_fix *fix,bool fresh)
{
    if(!engine_enabled||!ui_phone_map()||local_radar()||map_demo_active()||surface_only||!engine_prepare_buffers()){
        engine_deactivate();return false;
    }
    map_grid_key profile;
    if(!map_phone_tile_profile(ui_map_width(),theme_index,&profile)){engine_deactivate();return false;}
    map_engine_set_profile(&engine,&profile);
    if(fresh&&fix->valid){
        map_fix input=*fix;
        if(position_mode==MAP_POSITION_CAR&&fix->road_matched){
            input.latitude_e7=fix->road_latitude_e7;input.longitude_e7=fix->road_longitude_e7;
            if(fix->road_heading_cdeg<36000){input.heading_cdeg=fix->road_heading_cdeg;input.heading_deg=fix->road_heading_cdeg/100;}
        }
        map_engine_fix(&engine,&input);
    }
    if(!map_engine_update(&engine,now)){engine_deactivate();return false;}
    if(!map_engine_covered(&engine))map_engine_fill(&engine,engine_source,NULL,1);
    if(!map_engine_covered(&engine)){engine_deactivate();return false;}
    bool heading_up=street_heading_up||displayed_navigation.active;
    float target=heading_up&&engine.pose.heading_valid?engine.pose.heading_deg:0;
    /* Ease between north-up and heading-up instead of snapping: same limits
     * as the camera (0.22 s time constant, 70 deg/s, 3.5 deg per frame). */
    if(!engine_active)engine_heading=target;
    else if(now>engine_heading_ms){
        float dt=fminf((now-engine_heading_ms)/1000.f,.1f),delta=remainderf(target-engine_heading,360.f);
        float step=delta*fminf(1.f,dt/.22f),limit=fminf(3.5f,70.f*dt);
        if(fabsf(delta)<.05f)step=delta;
        else if(fabsf(step)>limit)step=copysignf(limit,step);
        engine_heading=fmodf(engine_heading+step+360.f,360.f);
    }
    engine_heading_ms=now;
    bool changed=false;
    if(!map_engine_prepare(&engine,engine_heading,map_theme_palette(theme_index)->background,&changed)){
        engine_deactivate();return false;
    }
    if(changed){
        uint64_t began=render_clock();
        engine_render_rows();
        unsigned us=(unsigned)(render_clock()-began);
        engine_stats.renders++;engine_stats.total_us+=us;if(us>engine_stats.max_us)engine_stats.max_us=us;
        lv_image_cache_drop(&engine_image);
        map_engine_presented(&engine);
    }
    bool was_active=engine_active;
    engine_active=true;
    if(!was_active){
        demo_turn.active=live_turn.active=false;release_demo_turn_frame();release_demo_rotated();
    }
    engine_apply();
    if(changed||!was_active)lv_obj_invalidate(nav_screen);
    engine_stats.frames++;
    if(!engine_stats.window_ms)engine_stats.window_ms=now;
#ifdef ESP_PLATFORM
    if(now-engine_stats.window_ms>=5000){
        ESP_LOGI("map_ui","Map engine: ticks=%u renders=%u avg_us=%u max_us=%u tiles=%u failed=%u missing=%u heading=%.1f lead_fresh=%d cores=%d",
            engine_stats.frames,engine_stats.renders,engine_stats.renders?(unsigned)(engine_stats.total_us/engine_stats.renders):0,
            engine_stats.max_us,engine.stores,engine.store_failures,engine.job.missing,engine_heading,engine.pose.fresh,engine_task?2:1);
        engine_stats=(engine_stats_t){.window_ms=now};
    }
#endif
    return true;
}
bool nav_ui_map_engine(void){return engine_enabled;}
bool nav_ui_set_map_engine(bool enabled)
{
    engine_enabled=enabled;
    if(!enabled){engine_deactivate();if(engine_ready)map_engine_reset(&engine);}
#ifdef ESP_PLATFORM
    nvs_handle_t store;
    if(nvs_open("mini_map",NVS_READWRITE,&store)!=ESP_OK)return false;
    esp_err_t err=nvs_set_u8(store,"engine",enabled);
    if(err==ESP_OK)err=nvs_commit(store);
    nvs_close(store);return err==ESP_OK;
#else
    return true;
#endif
}
static void update_map(lv_timer_t *timer);
static void update_scale_label(unsigned width, bool loading)
{
    char label[32];
    snprintf(label, sizeof(label), loading ? LV_SYMBOL_REFRESH " %u m" : "缩放 %u m", width);
    ui_label_text(map_scale, label);
}
#if defined(ESP_PLATFORM) || defined(MAP_UI_TEST)
static void set_heading_source(bool fused)
{
    if(heading_fused==fused) return;
    heading_fused = fused;
#ifdef ESP_PLATFORM
    ESP_LOGI("map_imu","%s heading source=%s",theme_index==1?"Radar":"Map",fused?"GPS+IMU":"GPS");
#endif
}
static void stop_live_heading(void)
{
    map_imu_stop();
    live_heading = (map_heading){0};
    set_heading_source(false);
}
#endif
/* These selectors keep replay data on the UI side of the live services. */
static bool local_radar(void){return theme_index==1;}
static void visit_match_tiles(void *roads,map_tile_visitor visitor,void *context)
{
    (void)roads;
    map_tiles_visit(visitor,context);
}
static bool ui_phone_map(void){return !map_demo_active()&&map_phone_active();}
static unsigned ui_map_width(void){return map_demo_active()?map_demo_width():map_tiles_width_m();}
static uint32_t ui_tile_revision(void){return map_demo_active()?0xd0000000u:map_tiles_revision();}
static map_ble_state ui_connection(void){return map_demo_active()?MAP_CONNECTED:map_ble_status();}
static bool ui_map_fix(map_fix *out){return map_demo_active()?map_demo_fix(out):map_ble_snapshot(out);}
static map_navigation_info ui_navigation(int64_t now)
{
    if(!map_demo_active())return map_navigation_status(now);
#ifndef ESP_PLATFORM
    now=lv_tick_get();
#endif
    return map_demo_navigation(now);
}
static size_t ui_copy_route(map_nav_point *out,size_t capacity,uint32_t *revision)
{
    return map_demo_active()?map_demo_route(out,capacity,revision):map_navigation_copy(out,capacity,revision);
}
static void release_render_tiles(void)
{
    if(render_tiles_demo)render_tiles=(map_tile_snapshot){0};
    else map_tiles_release(&render_tiles);
    render_tiles_demo=false;
}
static uint64_t render_clock(void)
{
#ifdef ESP_PLATFORM
    return esp_timer_get_time();
#else
    struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;
#endif
}
static void maintain_phone_link(void)
{
    if(!auto_phone_link)return;
    map_ble_state state=map_ble_status();
    uint64_t now=render_clock()/1000;
    if((state==MAP_OFF||state==MAP_FAILED)&&now>=next_phone_attempt){
        next_phone_attempt=now+3000;map_ble_pair();
    }
}
static lv_color_t theme_color(uint16_t color)
{
    uint32_t r=(color>>11)*255/31,g=((color>>5)&63)*255/63,b=(color&31)*255/31;
    return lv_color_hex((r<<16)|(g<<8)|b);
}
static void cancel_render(void)
{
    map_phone_work_cancel();
    release_tile_view();
    if(render_job.active||render_tiles.count)release_render_tiles();
    render_job.active=false;
}
static void scroll_front(void)
{
    marker_offset_x=marker_offset_y=map_offset_x=map_offset_y=0;
    if(!background_valid||!background_has_center||!last_view_pose.valid||background_span<=0)return;
    double x,y,cx,cy;
    map_vector_world(llround(last_view_pose.latitude_e7),llround(last_view_pose.longitude_e7),&x,&y);
    map_vector_world(map_center.latitude_e7,map_center.longitude_e7,&cx,&cy);
    int dx=lround(map_vector_delta_x(x,cx)*466/background_span),dy=lround((y-cy)*466/background_span);
    int margin=(MAP_CACHE_PIXELS-466)/2;
    if(street_heading_up&&!map_demo_active()&&!local_radar()){
        double distance=hypot(dx,dy);
        double scale=distance>margin-1?(margin-1)/distance:1;
        map_offset_x=lround(dx*scale);
        map_offset_y=lround(dy*scale);
    }else{
        map_offset_x=dx< -margin?-margin:dx>margin?margin:dx;
        map_offset_y=dy< -margin?-margin:dy>margin?margin:dy;
    }
    /* If motion outruns the old bitmap margin, the marker temporarily leaves
     * the centre but stays on its correct map point; do not expose blank edges
     * or silently pin it to the wrong road. */
    marker_offset_x=dx-map_offset_x;marker_offset_y=dy-map_offset_y;
}
static void present_phone_background(const map_phone_frame *frame)
{
    /* While the engine owns the view the legacy bitmap is only kept warm. */
    if(engine_active){phone_frame_id=frame->id;return;}
    map_center.latitude_e7=frame->latitude_e7;
    map_center.longitude_e7=frame->longitude_e7;
    background_span=frame->span>0?frame->span:map_scale_span(frame->latitude_e7,frame->width_m);
    background_width=frame->width_m;
    background_theme=frame->theme;
    background_valid=background_has_center=true;
    phone_frame_preview=frame->kind==3;
    phone_frame_id=frame->id;
    scroll_front();
    lv_obj_invalidate(nav_screen);
}
static void release_tile_view(void)
{
    if(!tile_view.pixels[0])return;
    for(unsigned i=0;i<9;i++)lv_image_cache_drop(&tile_images[i]);
    map_phone_release_tiles();
    tile_view=(map_grid_view){0};
    if(held_phone_bitmap.kind)present_phone_background(&held_phone_bitmap);
    else{
        background_valid=background_has_center=false;
        phone_frame_id=0;
        scroll_front();
        lv_obj_invalidate(nav_screen);
    }
    held_phone_bitmap=(map_phone_frame){0};
}
static bool refresh_background(void)
{
    if(local_radar()||ui_phone_map())return false;
    if(map_phone_work_active())return false;
    if(!map_pixels||!screen_roads||!area_points||!area_crossings)return false;
    unsigned width=ui_map_width();
    if(render_job.active){
        bool jump=false;
        if(map_has_center&&render_job.scene.has_fix){
            double x,y;
            map_vector_world(target_center.latitude_e7,target_center.longitude_e7,&x,&y);
            jump=fabs(map_vector_delta_x(x,render_job.cx)*466/render_job.span)>200||fabs((y-render_job.cy)*466/render_job.span)>200;
        }
        if(render_job.scene.theme!=theme_index||render_job.scene.width_m!=width||render_job.scene.has_fix!=map_has_center||jump)cancel_render();
        else return false;
    }
    bool moved=abs(map_offset_x)>=48||abs(map_offset_y)>=48||marker_offset_x||marker_offset_y;
    bool needed=!background_valid||background_theme!=theme_index||background_has_center!=map_has_center||
        background_width!=width||(map_has_center&&moved)||background_revision!=ui_tile_revision();
    if(!needed)return false;
    if(!back_pixels){
        size_t bytes=MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*sizeof(*back_pixels);
#ifdef ESP_PLATFORM
        if(heap_caps_get_free_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)<bytes+1024*1024){render_memory_low=true;return false;}
        back_pixels=heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
        back_pixels=malloc(bytes);
#endif
        if(!back_pixels){render_memory_low=true;return false;}
    }
    render_memory_low=false;
    if(map_has_center){
        render_tiles_demo=map_demo_active();
        if(render_tiles_demo)map_demo_tiles(&render_tiles);
        else if(!map_tiles_acquire(&render_tiles))return false;
    }else render_tiles=(map_tile_snapshot){.revision=ui_tile_revision()};
    render_center=target_center;
    map_render_scene scene={render_center.latitude_e7,render_center.longitude_e7,width,theme_index,map_has_center,surface_only};
    if(!map_render_begin(&render_job,&scene,&render_tiles,back_pixels,screen_roads,area_points,area_crossings)){
        release_render_tiles();return false;
    }
    render_started=render_clock();return false;
}
static void render_work_body(void)
{
    if(!nav_screen||lv_screen_active()!=nav_screen){cancel_render();return;}
#ifdef ESP_PLATFORM
    if(device_screen_is_off()){cancel_render();return;}
#endif
    bool phone_mode=ui_phone_map();
    if(phone_mode!=phone_mode_seen){
        wifi_manager_phone_map(phone_mode||map_demo_active()||local_radar());
        cancel_render();phone_mode_seen=phone_mode;background_valid=false;phone_frame_id=0;phone_style_copy=phone_style_preview=false;
        map_tiles_set_active(!phone_mode&&!map_demo_active()&&!local_radar());lv_obj_invalidate(nav_screen);
    }
    bool next_surface=!map_demo_active()&&displayed_navigation.surface_only;
    if(surface_only!=next_surface){
        surface_only=next_surface;
        release_tile_view();cancel_render();map_phone_surface_only(surface_only);
        background_valid=false;phone_frame_id=0;phone_style_copy=phone_style_preview=false;
        demo_rotated.valid=demo_turn_frame.valid=false;
        lv_obj_invalidate(nav_screen);
    }
    map_phone_demand(ui_map_width(),theme_index,target_center.latitude_e7,target_center.longitude_e7);
    if(local_radar()){cancel_render();if(prepare_radar_background())lv_obj_invalidate(nav_screen);return;}
    if(phone_mode){
        if(!back_pixels){
#ifdef ESP_PLATFORM
            back_pixels=heap_caps_malloc(MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*2,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
            back_pixels=malloc(MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*2);
#endif
        }
        render_memory_low=!back_pixels;
        if(phone_style_copy&&back_pixels){
            if(map_phone_work_active())return;
            uint64_t began=render_clock();
            do{
                size_t count=MAP_CACHE_PIXELS*MAP_CACHE_PIXELS-phone_style_at;if(count>512)count=512;
                map_theme_preview(map_pixels,back_pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,phone_style_from,phone_style_to,phone_style_at,count);phone_style_at+=count;
            }while(phone_style_at<MAP_CACHE_PIXELS*MAP_CACHE_PIXELS&&render_clock()-began<8000);
            if(phone_style_at==MAP_CACHE_PIXELS*MAP_CACHE_PIXELS){
                lv_image_cache_drop(&map_image);uint16_t *old=map_pixels;map_pixels=back_pixels;back_pixels=old;map_image.data=(const uint8_t *)map_pixels;demo_rotated.valid=demo_turn_frame.valid=false;
                background_theme=phone_style_to;phone_style_copy=false;phone_style_preview=true;lv_obj_invalidate(nav_screen);
#ifdef ESP_PLATFORM
                ESP_LOGI("map_phone","Local theme preview ready theme=%u",background_theme);
#endif
            }
            return;
        }
        map_phone_frame frame;uint64_t started=render_clock();bool ready=false;
        if(tile_view.pixels[0]&&(background_width!=ui_map_width()||background_theme!=theme_index||
           marker_offset_x||marker_offset_y||!map_phone_uses_tiles()))release_tile_view();
        map_phone_frame front={.id=phone_frame_id,.latitude_e7=map_center.latitude_e7,.longitude_e7=map_center.longitude_e7,
            .width_m=background_width,.theme=background_theme,.span=background_span,
            .kind=background_valid&&background_has_center?(phone_frame_preview?3:2):0};
        if(tile_view.pixels[0])front=held_phone_bitmap;
        bool valid_front=!engine_active&&front.kind&&front.theme==theme_index&&front.width_m==ui_map_width();
        map_phone_use_front(valid_front?map_pixels:NULL,valid_front?&front:NULL);
        if(direct_tiles_enabled&&!street_heading_up){
            map_grid_view next;
            map_phone_tiles_result tiles=map_phone_take_tiles(&next,&frame);
            if(tiles==MAP_PHONE_TILES_RELEASE)release_tile_view();
            if(tiles==MAP_PHONE_TILES_READY){
                if(!tile_view.pixels[0])held_phone_bitmap=front;
                tile_view=next;
                for(unsigned i=0;i<9;i++){
                    lv_image_cache_drop(&tile_images[i]);
                    tile_images[i]=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
                        .w=MAP_GRID_PIXELS,.h=MAP_GRID_PIXELS,.stride=MAP_GRID_PIXELS*2},
                        .data_size=MAP_GRID_PIXELS*MAP_GRID_PIXELS*2,.data=(const uint8_t *)tile_view.pixels[i]};
                }
                phone_style_preview=false;
                present_phone_background(&frame);
#ifdef ESP_PLATFORM
                screen_care_note_content();
                ESP_LOGI("map_phone","Presentation phase=detail path=tiles id=%u width=%u",(unsigned)frame.id,frame.width_m);
#endif
                update_route_overlay();
                return;
            }
        }
        map_phone_work_result work=map_phone_work_poll(back_pixels,&frame,started/1000);
        if(work==MAP_PHONE_WORK_QUEUED)map_tiles_wake_background();
        if(work==MAP_PHONE_WORK_WAIT||work==MAP_PHONE_WORK_QUEUED){update_route_overlay();return;}
        ready=work==MAP_PHONE_WORK_READY;
        if(work==MAP_PHONE_WORK_FALLBACK)do{
            ready=map_phone_step(back_pixels,MAP_CACHE_PIXELS*MAP_CACHE_PIXELS,&frame,render_clock()/1000);
            uint8_t s[32];map_phone_status(s,render_clock()/1000);
            if(s[7]!=3)break;
        }while(!ready&&render_clock()-started<3000&&back_pixels);
        if(work==MAP_PHONE_WORK_FALLBACK&&!ready&&back_pixels){
            uint64_t began=render_clock();
            do{ready=map_phone_mosaic(back_pixels,&frame,0,0);}while(!ready&&map_phone_composing()&&render_clock()-began<3000);
        }
        if(ready){
            release_tile_view();
            phone_style_preview=false;
            lv_image_cache_drop(&map_image);uint16_t *old=map_pixels;map_pixels=back_pixels;back_pixels=old;map_image.data=(const uint8_t *)map_pixels;demo_rotated.valid=demo_turn_frame.valid=false;
            present_phone_background(&frame);
#ifdef ESP_PLATFORM
            screen_care_note_content();
            ESP_LOGI("map_phone","Presentation phase=%s id=%u width=%u path=mosaic",frame.kind==3?"preview":"detail",(unsigned)frame.id,frame.width_m);
            ESP_LOGI("map_phone","Bitmap committed id=%u width=%u theme=%u; internal=%u psram=%u",(unsigned)frame.id,frame.width_m,frame.theme,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),(unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#endif
        }
        update_route_overlay();return;
    }
    update_route_overlay();
    refresh_background();
    if(!render_job.active)return;
    if(!map_render_step(&render_job,MAP_RENDER_BUDGET_US,render_clock))return;
    lv_image_cache_drop(&map_image);
    uint16_t *old=map_pixels;map_pixels=back_pixels;back_pixels=old;map_image.data=(const uint8_t *)map_pixels;demo_rotated.valid=demo_turn_frame.valid=false;
    map_center=render_center;background_valid=true;background_has_center=render_job.scene.has_fix;
    background_span=render_job.span;background_theme=render_job.scene.theme;background_width=render_job.scene.width_m;background_revision=render_tiles.revision;
    screen_road_count=render_job.line_count;visible_areas=render_job.stats.water+render_job.stats.green+render_job.stats.buildings;
    screen_road_limit=screen_area_limit=render_job.stats.geometry_limited;
    release_render_tiles();scroll_front();lv_obj_invalidate(nav_screen);
    if(background_has_center)update_scale_label(background_width,false);
#ifdef ESP_PLATFORM
    screen_care_note_content();
    map_render_stats *v=&render_job.stats;
    ESP_LOGI("map_ui","Render ready: wall=%u ms cpu=%u ms slices=%u max_slice=%u us; water=%u green=%u buildings=%u omitted=%u rail=%u bridges=%u width=%u sample=%u",
        (unsigned)((render_clock()-render_started)/1000),(unsigned)(v->cpu_us/1000),v->slices,v->max_slice_us,
        v->water,v->green,v->buildings,v->building_omitted,v->rail_lines,v->bridge_lines,background_width,!background_has_center);
    ESP_LOGI("map_ui","Render stages: clear=%u area=%u project=%u lines=%u route=%u us transforms=%u",
        (unsigned)v->stage_us[0],(unsigned)v->stage_us[1],(unsigned)v->stage_us[2],
        (unsigned)v->stage_us[3],(unsigned)v->stage_us[4],v->transform_updates);
    ESP_LOGI("map_ui","Memory free: internal=%u largest=%u psram=%u",
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    ESP_LOGI("map_ui","Memory minima: internal=%u psram=%u",
        (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
        (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
#endif
}
static void render_work(lv_timer_t *timer)
{
    (void)timer;
    render_work_body();
    /* The legacy path may have re-presented its own mosaic; the engine owns
     * the view while active, and tops up one ring tile per tick. */
    if(engine_active&&nav_screen&&lv_screen_active()==nav_screen){
        map_engine_fill(&engine,engine_source,NULL,1);
        engine_apply();
    }
}
static void draw_position(lv_layer_t *layer,const map_pose *fix,int ox,int oy,bool last)
{
    const map_palette *palette=map_theme_palette(theme_index);
    if(!fix->heading_valid){
        lv_draw_rect_dsc_t dot;lv_draw_rect_dsc_init(&dot);dot.radius=LV_RADIUS_CIRCLE;
        dot.bg_color=last?lv_color_hex(0xc6d0d8):theme_color(palette->marker);dot.border_color=last?lv_color_hex(0x343b40):theme_color(palette->outline);dot.border_width=3;
        lv_area_t area={222+ox,222+oy,244+ox,244+oy};lv_draw_rect(layer,&dot,&area);return;
    }
    double angle=local_radar()?0:(fix->heading_deg-camera_heading/10.)*3.14159265358979323846/180;
    double c=cos(angle),s=sin(angle);
    const int pts[3][2]={{0,-17},{-11,12},{11,12}};
    lv_draw_triangle_dsc_t triangle;lv_draw_triangle_dsc_init(&triangle);
    for(int i=0;i<3;i++)triangle.p[i]=(lv_point_precise_t){233+ox+lround(pts[i][0]*c-pts[i][1]*s),233+oy+lround(pts[i][0]*s+pts[i][1]*c)};
    triangle.color=last?lv_color_hex(0xc6d0d8):theme_color(palette->marker);triangle.opa=LV_OPA_COVER;lv_draw_triangle(layer,&triangle);
    lv_draw_line_dsc_t line;lv_draw_line_dsc_init(&line);line.color=last?lv_color_hex(0x343b40):theme_color(palette->outline);line.width=3;line.round_start=1;line.round_end=1;
    for(int i=0;i<3;i++){line.p1=triangle.p[i];line.p2=triangle.p[(i+1)%3];lv_draw_line(layer,&line);}
}
static void radar_frame(lv_timer_t *timer)
{
    (void)timer;
    if(lv_screen_active()!=nav_screen||theme_index!=1)return;
    if(phone_mode_seen&&!local_radar()){
        uint8_t state[32];map_phone_status(state,render_clock()/1000);
        /* Keep the last sweep briefly so redraws cannot starve decoding. */
        if(phone_style_copy||state[7]==2||state[7]==3||map_phone_composing())return;
    }
#ifdef ESP_PLATFORM
    if(device_screen_is_off())return;
#endif
    /* Geometry changes only once per frame, not once per LCD stripe. The
     * background bitmap, projected roads and downloaded tiles stay untouched. */
    lv_area_t old={233,233,233,233};
    if(radar_sweep_valid)for(unsigned i=0;i<=RADAR_SECTORS;i++){
        if(radar_edge[i].x<old.x1)old.x1=radar_edge[i].x;
        if(radar_edge[i].x>old.x2)old.x2=radar_edge[i].x;
        if(radar_edge[i].y<old.y1)old.y1=radar_edge[i].y;
        if(radar_edge[i].y>old.y2)old.y2=radar_edge[i].y;
    }
    float angle=(lv_tick_get()%RADAR_PERIOD_MS)*(2.0f*3.14159265358979323846f/RADAR_PERIOD_MS)-1.57079632679f;
    lv_area_t next={233,233,233,233},canvas;lv_obj_get_coords(nav_screen,&canvas);
    for(unsigned i=0;i<=RADAR_SECTORS;i++){
        float a=angle-(RADAR_SECTORS-i)*(3.14159265358979323846f/30.0f);
        radar_edge[i]=(lv_point_precise_t){233+lroundf(232*cosf(a)),233+lroundf(232*sinf(a))};
        if(radar_edge[i].x<next.x1)next.x1=radar_edge[i].x;
        if(radar_edge[i].x>next.x2)next.x2=radar_edge[i].x;
        if(radar_edge[i].y<next.y1)next.y1=radar_edge[i].y;
        if(radar_edge[i].y>next.y2)next.y2=radar_edge[i].y;
    }
    if(radar_sweep_valid){old.x1+=canvas.x1-5;old.x2+=canvas.x1+5;old.y1+=canvas.y1-5;old.y2+=canvas.y1+5;lv_obj_invalidate_area(nav_screen,&old);}
    next.x1+=canvas.x1-5;next.x2+=canvas.x1+5;next.y1+=canvas.y1-5;next.y2+=canvas.y1+5;
    lv_obj_invalidate_area(nav_screen,&next);radar_sweep_valid=true;
}
#ifdef ESP_PLATFORM
static void map_refresh_stats(lv_event_t *event)
{
    static int64_t started,total,window;
    static unsigned frames,slowest;
    static bool from_tiles;
    static uint32_t presented_id;
    int64_t now=esp_timer_get_time();
    if(lv_event_get_code(event)==LV_EVENT_REFR_START){
        started=lv_screen_active()==nav_screen?now:0;
        if(!started){window=total=0;frames=slowest=0;presented_id=0;}
        else if(!window||from_tiles!=(tile_view.pixels[0]!=NULL)){
            window=started;total=0;frames=slowest=0;
            from_tiles=tile_view.pixels[0]!=NULL;
        }
    }else if(started&&lv_event_get_code(event)==LV_EVENT_REFR_READY){
        unsigned us=(unsigned)(now-started);started=0;total+=us;
        if(!phone_mode_seen||!background_valid)presented_id=0;
        else if(phone_frame_id!=presented_id){
            presented_id=phone_frame_id;
            ESP_LOGI("map_phone","Refresh completed id=%u phase=%s path=%s us=%u",
                (unsigned)presented_id,phone_frame_preview?"preview":"detail",from_tiles?"tiles":"mosaic",us);
        }
        if(us>slowest)slowest=us;
        if(++frames>=100||now-window>=5000000){
            /* Counts completed LVGL refreshes over wall time, including gaps.
             * Stationary views intentionally redraw less; this is not panel Hz. */
            int64_t elapsed=now-window;
            ESP_LOGI("map_ui","Map refresh: frames=%u window_ms=%u fps_x10=%u avg_us=%u max_us=%u heading=%u internal=%u largest=%u path=%s",
                frames,(unsigned)(elapsed/1000),elapsed>0?(unsigned)((uint64_t)frames*10000000/elapsed):0,
                (unsigned)(total/frames),slowest,camera_heading,
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT),
                from_tiles?"tiles":phone_mode_seen?"mosaic":"local");
            ESP_LOGI("map_ui","Route overlay: builds=%u line_tasks=%u; orientation=%s",
                route_screen_builds,route_line_tasks,local_radar()?"radar":map_demo_active()?"demo-turn":
                street_heading_up?"heading-up":camera_heading?"live-turn":"north-up");
            route_screen_builds=route_line_tasks=0;
            if(local_radar())ESP_LOGI("map_ui","Radar paint: background_builds=%u line_tasks=%u",radar_background_builds,radar_line_tasks);
            radar_line_tasks=0;
            frames=slowest=0;total=window=0;
        }
    }
}
#endif
static bool visible_line(const lv_layer_t *layer,lv_point_precise_t a,lv_point_precise_t b,int pad)
{
    const lv_area_t *c=&layer->_clip_area;
    return fmin(a.x,b.x)-pad<=c->x2&&fmax(a.x,b.x)+pad>=c->x1&&
        fmin(a.y,b.y)-pad<=c->y2&&fmax(a.y,b.y)+pad>=c->y1;
}
static uint16_t radar_rgb(unsigned rgb){return ((rgb>>19)&31)<<11|((rgb>>10)&63)<<5|((rgb>>3)&31);}
static bool prepare_radar_background(void)
{
    /* The unused back canvas already exists in map mode. Keep the Coast Neon
     * front intact, and never allocate another full-screen buffer for radar. */
    if(map_phone_work_active())return false;
    uint16_t *pixels=back_pixels?back_pixels:!background_valid?map_pixels:NULL;
    if(!pixels||radar_background_pixels==pixels)return false;
    lv_image_cache_drop(&radar_background);
    map_raster_clear(pixels,466,466,radar_rgb(0x32cf4c));
    for(int step=-5;step<=5;step++){
        int at=233+step*44;uint16_t colour=radar_rgb(step?0x209e39:0x126b2b);
        for(int i=0;i<466;i++){
            pixels[i*466+at]=pixels[at*466+i]=colour;
            if(!step)pixels[i*466+at-1]=pixels[(at-1)*466+i]=colour;
        }
    }
    for(int radius=76;radius<=228;radius+=76){
        int x=radius,y=0,error=1-radius;
        while(x>=y){
            const int dx[]={x,y,-y,-x,-x,-y,y,x},dy[]={y,x,x,y,-y,-x,-x,-y};
            for(unsigned i=0;i<8;i++)pixels[(233+dy[i])*466+233+dx[i]]=radar_rgb(0x167c2d);
            y++;if(error<0)error+=2*y+1;else{x--;error+=2*(y-x)+1;}
        }
    }
    radar_background=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
        .w=466,.h=466,.stride=466*2},.data_size=466*466*2,.data=(const uint8_t*)pixels};
    radar_background_pixels=pixels;radar_background_builds++;return true;
}
static void draw_radar_grid(lv_layer_t *layer,int ox,int oy)
{
    lv_draw_line_dsc_t line;lv_draw_line_dsc_init(&line);line.width=1;
    for(int step=-5;step<=5;step++){
        line.color=lv_color_hex(step?0x209e39:0x126b2b);
        line.width=step?1:2;int at=233+step*44;
        line.p1=(lv_point_precise_t){ox+at,oy};line.p2=(lv_point_precise_t){ox+at,oy+465};if(visible_line(layer,line.p1,line.p2,2)){lv_draw_line(layer,&line);radar_line_tasks++;}
        line.p1=(lv_point_precise_t){ox,oy+at};line.p2=(lv_point_precise_t){ox+465,oy+at};if(visible_line(layer,line.p1,line.p2,2)){lv_draw_line(layer,&line);radar_line_tasks++;}
    }
}
static void draw_radar_navigation(lv_layer_t *layer,int ox,int oy)
{
    bool held=!display_pose.valid;
    /* A translucent outer halo and bright core make the active route read as
     * fluorescent yellow against the green radar face. Keep stale fixes dim. */
    static const uint32_t route_colors[]={0xe5ff20,0x114b23,0xdfff00,0xf7ff38};
    static const uint8_t route_widths[]={16,11,7,4};
    static const uint8_t route_opacities[]={72,255,220,255};
    for(unsigned pass=0;pass<(held?2u:4u);pass++){
        lv_draw_line_dsc_t line;lv_draw_line_dsc_init(&line);
        line.color=lv_color_hex(held?0x789a7e:route_colors[pass]);
        line.width=held?(pass?4:8):route_widths[pass];
        line.opa=held?LV_OPA_COVER:route_opacities[pass];
        line.round_start=line.round_end=true;
        for(unsigned i=0;i<radar_view.count;i++){
            map_radar_line v=radar_view.lines[i];
            line.p1=(lv_point_precise_t){233+ox+lroundf(v.x1),233+oy+lroundf(v.y1)};
            line.p2=(lv_point_precise_t){233+ox+lroundf(v.x2),233+oy+lroundf(v.y2)};
            if(visible_line(layer,line.p1,line.p2,line.width+2)){lv_draw_line(layer,&line);radar_line_tasks++;}
        }
    }
    if(!radar_view.target_valid)return;
    double x=radar_view.target_x,y=radar_view.target_y,r=hypot(x,y);
    double radius=navigation_arrow_visible?116:172;
    if(r>radius){x*=radius/r;y*=radius/r;}
    int cx=233+ox+lround(x),cy=233+oy+lround(y);
    lv_area_t bounds={cx-17,cy-17,cx+17,cy+17};
    const lv_area_t *clip=&layer->_clip_area;
    if(bounds.x2<clip->x1||bounds.x1>clip->x2||bounds.y2<clip->y1||bounds.y1>clip->y2)return;
    lv_draw_rect_dsc_t ball;lv_draw_rect_dsc_init(&ball);ball.radius=LV_RADIUS_CIRCLE;
    ball.bg_color=lv_color_hex(held?0xb4a36b:0xffc851);ball.border_width=3;ball.border_color=lv_color_hex(0x163c20);
    lv_draw_rect(layer,&ball,&bounds);
    /* Four small five-point stars, generated locally without image assets. */
    static const int8_t star_points[10][2]={{0,-4},{1,-1},{4,-1},{2,1},{2,4},{0,2},{-2,4},{-2,1},{-4,-1},{-1,-1}};
    for(unsigned star=0;star<4;star++){
        int sx=cx+(star&1?6:-6),sy=cy+(star&2?6:-6);
        for(unsigned point=0;point<10;point++){
            unsigned next=(point+1)%10;
            lv_draw_triangle_dsc_t t;lv_draw_triangle_dsc_init(&t);t.color=lv_color_hex(0xb43a26);t.opa=LV_OPA_COVER;
            t.p[0]=(lv_point_precise_t){sx,sy};
            t.p[1]=(lv_point_precise_t){sx+star_points[point][0],sy+star_points[point][1]};
            t.p[2]=(lv_point_precise_t){sx+star_points[next][0],sy+star_points[next][1]};
            lv_draw_triangle(layer,&t);
        }
    }
}
static void draw_radar(lv_layer_t *layer,int ox,int oy)
{
    if(theme_index!=1)return;
    lv_draw_arc_dsc_t ring;lv_draw_arc_dsc_init(&ring);
    ring.center=(lv_point_t){233+ox,233+oy};ring.start_angle=0;ring.end_angle=360;
    ring.width=1;ring.color=lv_color_hex(0x167c2d);ring.opa=LV_OPA_COVER;
    if(!radar_background_pixels)for(unsigned radius=76;radius<=228;radius+=76){ring.radius=radius;lv_draw_arc(layer,&ring);}
    /* Narrow fading rays keep the sweep without repainting a large stack of
     * translucent triangles in every 16-row LCD stripe. */
    lv_draw_line_dsc_t beam;lv_draw_line_dsc_init(&beam);beam.p1=(lv_point_precise_t){233+ox,233+oy};
    beam.color=lv_color_hex(0xbaff72);beam.width=1;
    for(unsigned i=0;i<RADAR_SECTORS;i+=2){
        beam.p2=(lv_point_precise_t){radar_edge[i].x+ox,radar_edge[i].y+oy};beam.opa=12+i*5;
        if(visible_line(layer,beam.p1,beam.p2,3)){lv_draw_line(layer,&beam);radar_line_tasks++;}
    }
    beam.p2=(lv_point_precise_t){radar_edge[RADAR_SECTORS].x+ox,radar_edge[RADAR_SECTORS].y+oy};beam.width=5;beam.opa=25;
    if(visible_line(layer,beam.p1,beam.p2,5)){lv_draw_line(layer,&beam);radar_line_tasks++;}beam.width=2;
    beam.color=lv_color_hex(0xd4ffa1);beam.opa=220;
    if(visible_line(layer,beam.p1,beam.p2,3)){lv_draw_line(layer,&beam);radar_line_tasks++;}
}
/* The last known fix is a separate, explicitly stale visual state. */
static int64_t last_fix_age(void)
{
#ifdef ESP_PLATFORM
    int64_t now=esp_timer_get_time()/1000;
#else
    int64_t now=lv_tick_get();
#endif
    return motion.initialized?map_fix_age_ms(&motion.source,now):INT64_MAX;
}
static bool show_last_fix(void)
{
    int64_t now=render_clock()/1000;
#ifndef ESP_PLATFORM
    now=lv_tick_get();
#endif
    return map_has_center&&!display_pose.valid&&motion.initialized&&map_fix_display_visible(&motion.source,now,ui_connection()==MAP_CONNECTED);
}
static bool clip_route_bounds(float *x1,float *y1,float *x2,float *y2,float low,float high)
{
    for(unsigned i=0;i<8;i++){
        unsigned a=(*x1< low?1:*x1>high?2:0)|(*y1< low?4:*y1>high?8:0);
        unsigned b=(*x2< low?1:*x2>high?2:0)|(*y2< low?4:*y2>high?8:0);
        if(!(a|b))return true;
        if(a&b)return false;
        unsigned c=a?a:b;float x,y;
        if(c&12){if(*y1==*y2)return false;y=c&4?low:high;x=*x1+(*x2-*x1)*(y-*y1)/(*y2-*y1);}
        else{if(*x1==*x2)return false;x=c&1?low:high;y=*y1+(*y2-*y1)*(x-*x1)/(*x2-*x1);}
        if(c==a){*x1=x;*y1=y;}else{*x2=x;*y2=y;}
    }return false;
}
static bool clip_route_line(float *x1,float *y1,float *x2,float *y2)
{
    return clip_route_bounds(x1,y1,x2,y2,-48,688);
}
static void *route_alloc(size_t bytes)
{
#ifdef ESP_PLATFORM
    return heap_caps_malloc(bytes,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
    return malloc(bytes);
#endif
}
static bool route_after_turn_heading(map_navigation_info nav,unsigned *heading)
{
    if(!nav.active||!nav.has_cut||!nav.maneuver_id||nav.next_m>500||!heading)return false;
    if(!route_copy)route_copy=route_alloc(MAP_NAV_POINTS*sizeof(*route_copy));
    if(!route_copy)return false;
    size_t count=ui_copy_route(route_copy,MAP_NAV_POINTS,NULL);
    if(count<2||nav.cut_segment>=count-1)return false;
    double remaining=(double)nav.next_m+25;
    for(size_t i=nav.cut_segment;i+1<count;i++){
        const map_nav_point a=route_copy[i],b=route_copy[i+1];
        double latitude=(a.latitude_e7+b.latitude_e7)*.5e-7*3.14159265358979323846/180;
        double dy=(b.latitude_e7-a.latitude_e7)*.0111195;
        double longitude=(double)b.longitude_e7-a.longitude_e7;
        if(longitude>1800000000.)longitude-=3600000000.;
        if(longitude< -1800000000.)longitude+=3600000000.;
        double dx=longitude*.0111195*cos(latitude);
        double length=hypot(dx,dy);
        if(length<.1)continue;
        double available=length*(i==nav.cut_segment?1-(double)nav.cut_fraction/4095:1);
        if(remaining<=available||i+2==count){
            *heading=((int)lround(atan2(dx,dy)*1800/3.14159265358979323846)%3600+3600)%3600;
            return true;
        }
        remaining-=available;
    }
    return false;
}
static void begin_map_turn(unsigned target,int64_t now)
{
    if(camera_heading==target||!map_pixels||!allocate_demo_turn_frame(466)){
        camera_set_heading(target/10.);return;
    }
    demo_turn.active=true;demo_turn.from=camera_heading;demo_turn.target=target;
    demo_turn.elapsed_ms=0;demo_turn.last_ms=now;
    demo_turn.frames=demo_turn.max_build_us=0;demo_turn.total_build_us=0;
}
static bool begin_live_turn(unsigned heading,int64_t now)
{
    /* Five-degree buckets ignore GPS/IMU fractions that do not change the
     * road presentation but would otherwise rebuild an 819 KB bitmap. */
    unsigned target=((heading+25)/50*50)%3600;
    if((target||camera_heading)&&!allocate_demo_rotated())return false;
    begin_map_turn(target,now);
    return true;
}
static void step_map_turn(int64_t now,bool paused)
{
    if(!demo_turn.active)return;
    int64_t step=now-demo_turn.last_ms;
    demo_turn.last_ms=now;
    if(!paused&&step>0)demo_turn.elapsed_ms+=step;
    if(demo_turn.elapsed_ms>=DEMO_TURN_MS){
#ifdef ESP_PLATFORM
        ESP_LOGI("map_ui","Map turn complete: frames=%u duration_ms=%lld avg_build_us=%u max_build_us=%u",
            demo_turn.frames,(long long)demo_turn.elapsed_ms,
            demo_turn.frames?(unsigned)(demo_turn.total_build_us/demo_turn.frames):0,demo_turn.max_build_us);
#endif
        unsigned target=demo_turn.target;
        demo_turn.active=false;release_demo_turn_frame();camera_set_heading(target/10.);
    }else{
        double u=(double)demo_turn.elapsed_ms/DEMO_TURN_MS;
        double eased=u*u*(3-2*u);
        int delta=(int)demo_turn.target-(int)demo_turn.from;
        if(delta>1800)delta-=3600;
        if(delta< -1800)delta+=3600;
        camera_set_heading((demo_turn.from+delta*eased)/10.);
    }
}
static void update_radar_overlay(void)
{
    map_navigation_info nav=displayed_navigation;
    if(nav.active&&!nav.receiving&&(radar_route_revision!=nav.revision||!radar_route_count)){
        if(!route_copy)route_copy=route_alloc(MAP_NAV_POINTS*sizeof(*route_copy));
        if(route_copy)radar_route_count=ui_copy_route(route_copy,MAP_NAV_POINTS,&radar_route_revision);
    }else if(!nav.active){radar_route_count=0;radar_route_revision=UINT32_MAX;}
    map_radar_view next={0};
    if(map_has_center&&(display_pose.valid||show_last_fix())){
        const map_pose *pose=display_pose.valid?&display_pose:&last_view_pose;
        map_radar_build(route_copy,radar_route_count,&nav,pose,ui_map_width(),&next);
    }
    if(memcmp(&radar_view,&next,sizeof next)){
        invalidate_radar_navigation(&radar_view);radar_view=next;invalidate_radar_navigation(&radar_view);
    }
}
static void invalidate_radar_navigation(const map_radar_view *view)
{
    float x1=-26,y1=-26,x2=26,y2=26;
    for(unsigned i=0;i<view->count;i++){
        map_radar_line l=view->lines[i];
        x1=fminf(x1,fminf(l.x1,l.x2)-10);x2=fmaxf(x2,fmaxf(l.x1,l.x2)+10);
        y1=fminf(y1,fminf(l.y1,l.y2)-10);y2=fmaxf(y2,fmaxf(l.y1,l.y2)+10);
    }
    if(view->target_valid){
        float x=view->target_x,y=view->target_y,r=hypotf(x,y);
        if(r>172){x*=172/r;y*=172/r;}
        x1=fminf(x1,x-20);x2=fmaxf(x2,x+20);y1=fminf(y1,y-20);y2=fmaxf(y2,y+20);
    }
    lv_area_t canvas;lv_obj_get_coords(nav_screen,&canvas);
    lv_area_t area={canvas.x1+233+floorf(x1),canvas.y1+233+floorf(y1),canvas.x1+233+ceilf(x2),canvas.y1+233+ceilf(y2)};
    lv_obj_invalidate_area(nav_screen,&area);
}
static void begin_route_projection(void)
{
    if(!route_copy)route_copy=route_alloc(MAP_NAV_POINTS*sizeof(*route_copy));
    if(!route_front)route_front=route_alloc((MAP_NAV_POINTS-1)*sizeof(*route_front));
    if(!route_work)route_work=route_alloc((MAP_NAV_POINTS-1)*sizeof(*route_work));
    if(!route_copy||!route_front||!route_work)return;

    route_count=ui_copy_route(route_copy,MAP_NAV_POINTS,&route_revision);
    route_lat=map_center.latitude_e7;route_lon=map_center.longitude_e7;route_span=background_span;
    map_vector_world(route_lat,route_lon,&route_cx,&route_cy);
    route_index=1;route_build_lines=0;route_projecting=route_count>=2;
}
static void project_route_batch(void)
{
    if(!route_projecting)return;
    uint64_t started=render_clock();
    double scale=466/route_span;
    for(unsigned steps=0;route_index<route_count&&steps<128;steps++){
        size_t i=route_index++;
        double ax,ay,bx,by;
        if(!map_vector_world(route_copy[i-1].latitude_e7,route_copy[i-1].longitude_e7,&ax,&ay)||
           !map_vector_world(route_copy[i].latitude_e7,route_copy[i].longitude_e7,&bx,&by))continue;
        float x=320+map_vector_delta_x(ax,route_cx)*scale,y=320+(ay-route_cy)*scale;
        float dx=map_vector_delta_x(bx,ax)*scale,dy=(by-ay)*scale;
        float x1=x,y1=y,x2=x+dx,y2=y+dy;
        if((dx||dy)&&clip_route_line(&x1,&y1,&x2,&y2)){
            float t1,t2;
            if(fabsf(dx)>fabsf(dy)){t1=(x1-x)/dx;t2=(x2-x)/dx;}
            else {t1=(y1-y)/dy;t2=(y2-y)/dy;}
            route_work[route_build_lines++]=(route_line){
                lroundf(x1),lroundf(y1),lroundf(x2),lroundf(y2),i-1,
                lroundf(fminf(1,fmaxf(0,t1))*4095),lroundf(fminf(1,fmaxf(0,t2))*4095)};
        }
        if(render_clock()-started>=2000)break;
    }
    if(route_index==route_count){
        route_line *old=route_front;route_front=route_work;route_work=old;
        route_front_lines=route_build_lines;route_front_revision=route_revision;
        route_front_cx=route_cx;route_front_cy=route_cy;route_front_span=route_span;
        route_front_generation++;route_screen_valid=false;
        route_projecting=false;lv_obj_invalidate(nav_screen);
    }
}
static void update_route_overlay(void)
{
    map_navigation_info nav=ui_navigation(render_clock()/1000);
    if(!nav.active){
        route_projecting=false;
        if(route_front_lines){route_front_lines=0;lv_obj_invalidate(nav_screen);}
        return;
    }
    if(!background_valid||!background_has_center||background_span<=0)return;
    if(nav.revision!=route_revision||map_center.latitude_e7!=route_lat||
       map_center.longitude_e7!=route_lon||background_span!=route_span)begin_route_projection();
    project_route_batch();
}
static bool route_visible(map_navigation_info nav)
{
    return nav.active&&!nav.receiving&&nav.guidance_fresh&&!(nav.flags&(MAP_NAV_OFF_ROUTE|MAP_NAV_ARRIVED));
}
static bool trim_route_line(const route_line *line,map_navigation_info nav,double *x,double *y)
{
    *x=line->x1;*y=line->y1;
    if(!nav.has_cut||line->segment>nav.cut_segment)return true;
    if(line->segment<nav.cut_segment||nav.cut_fraction>=line->end)return false;
    if(nav.cut_fraction>line->start){
        double t=(double)(nav.cut_fraction-line->start)/(line->end-line->start);
        *x+=(line->x2-line->x1)*t;*y+=(line->y2-line->y1)*t;
    }
    return true;
}
static void release_route_screen(void)
{
    free(route_screen);route_screen=NULL;route_screen_count=0;route_screen_valid=false;
}
static void rotate_route_line(float *ax,float *ay,float *bx,float *by)
{
    if(!camera_heading)return;
    double x=*ax-233,y=*ay-233,end_x=*bx-233,end_y=*by-233;
    camera_rotate(&x,&y);camera_rotate(&end_x,&end_y);
    *ax=x+233;*ay=y+233;*bx=end_x+233;*by=end_y+233;
}
static bool prepare_route_screen(map_navigation_info nav)
{
    route_screen_key key={.generation=route_front_generation,.latitude=map_center.latitude_e7,
        .longitude=map_center.longitude_e7,.offset_x=map_offset_x,.offset_y=map_offset_y,
        .cut=nav.has_cut?0x80000000u|((uint32_t)nav.cut_segment<<12)|nav.cut_fraction:0};
    memcpy(&key.span_bits,&background_span,sizeof key.span_bits);
    if(route_screen_valid&&route_screen_heading==camera_heading&&
       !memcmp(&key,&route_screen_last,sizeof key))return true;
    if(!route_screen)route_screen=route_alloc((MAP_NAV_POINTS-1)*sizeof(*route_screen));
    if(!route_screen)return false;
    double cx,cy;map_vector_world(map_center.latitude_e7,map_center.longitude_e7,&cx,&cy);
    double scale=466/background_span,ratio=route_front_span/background_span;
    double tx=233+map_vector_delta_x(route_front_cx,cx)*scale-320*ratio-map_offset_x;
    double ty=233+(route_front_cy-cy)*scale-320*ratio-map_offset_y;
    route_screen_count=0;
    for(size_t i=0;i<route_front_lines;i++){
        const route_line *line=&route_front[i];double x,y;
        if(!trim_route_line(line,nav,&x,&y))continue;
        float ax=x*ratio+tx,ay=y*ratio+ty,bx=line->x2*ratio+tx,by=line->y2*ratio+ty;
        rotate_route_line(&ax,&ay,&bx,&by);
        if(!clip_route_bounds(&ax,&ay,&bx,&by,-16,481))continue;
        route_screen[route_screen_count++]=(route_screen_line){lroundf(ax),lroundf(ay),lroundf(bx),lroundf(by)};
    }
    route_screen_last=key;route_screen_heading=camera_heading;
    route_screen_valid=true;route_screen_builds++;return true;
}
static void submit_route_line(lv_layer_t *layer,lv_draw_line_dsc_t *line,double x,double y,double bx,double by,int ox,int oy)
{
    /* Only submit geometry that can touch this partial-buffer stripe, with
     * enough padding for the outer stroke and rounded end caps. */
    const lv_area_t *clip=&layer->_clip_area;int margin=(line->width+1)/2+2;
    if(fmax(x,bx)+ox<clip->x1-margin||fmin(x,bx)+ox>clip->x2+margin||
       fmax(y,by)+oy<clip->y1-margin||fmin(y,by)+oy>clip->y2+margin)return;
    line->p1=(lv_point_precise_t){ox+lround(x),oy+lround(y)};
    line->p2=(lv_point_precise_t){ox+lround(bx),oy+lround(by)};
    route_line_tasks++;lv_draw_line(layer,line);
}
static void draw_route(lv_layer_t *layer,int ox,int oy)
{
    map_navigation_info nav=displayed_navigation;
    if(!background_valid||!background_has_center||background_theme!=theme_index||background_span<=0||
       !route_front_lines||route_front_revision!=nav.revision||!route_visible(nav))return;
    bool cached=prepare_route_screen(nav);
    /* Allocation failure keeps the old bounded projection as a fallback. */
    double tx=0,ty=0,ratio=0;
    if(!cached){
        double cx,cy;map_vector_world(map_center.latitude_e7,map_center.longitude_e7,&cx,&cy);
        double scale=466/background_span;ratio=route_front_span/background_span;
        tx=233+map_vector_delta_x(route_front_cx,cx)*scale-320*ratio-map_offset_x;
        ty=233+(route_front_cy-cy)*scale-320*ratio-map_offset_y;
    }
    for(unsigned pass=0;pass<2;pass++){
        lv_draw_line_dsc_t line;lv_draw_line_dsc_init(&line);line.round_start=line.round_end=true;
        line.width=(background_width<=150?9:background_width<=400?7:5)+(pass?0:4);
        const map_palette *palette=map_theme_palette(theme_index);
        line.color=theme_color(pass?palette->route:palette->route_outline);
        if(cached){
            for(size_t i=0;i<route_screen_count;i++){
                const route_screen_line *v=&route_screen[i];submit_route_line(layer,&line,v->x1,v->y1,v->x2,v->y2,ox,oy);
            }
        }else for(size_t i=0;i<route_front_lines;i++){
            const route_line *v=&route_front[i];double x,y;if(!trim_route_line(v,nav,&x,&y))continue;
            float ax=x*ratio+tx,ay=y*ratio+ty,bx=v->x2*ratio+tx,by=v->y2*ratio+ty;
            rotate_route_line(&ax,&ay,&bx,&by);
            if(clip_route_bounds(&ax,&ay,&bx,&by,-16,481))submit_route_line(layer,&line,ax,ay,bx,by,ox,oy);
        }
    }
}
static void refresh_compass(void)
{
    bool available=!local_radar();
    bool heading_up=map_demo_active()?demo_heading_up:street_heading_up;
    if(available)lv_obj_add_flag(north_badge,LV_OBJ_FLAG_CLICKABLE);
    else lv_obj_remove_flag(north_badge,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(north_badge,lv_color_hex(available&&heading_up?0x315064:0x101112),0);
}
static void draw_street_heading(lv_layer_t *layer,int ox,int oy)
{
    double dx=map_offset_x-demo_turn_frame.offset_x,dy=map_offset_y-demo_turn_frame.offset_y;
    camera_rotate(&dx,&dy);
    int x=lround(dx),y=lround(dy);
    if(!demo_turn_frame.valid||demo_turn_frame.source!=map_pixels||demo_turn_frame.heading!=camera_heading||
       abs(x)>STREET_VIEW_MARGIN||abs(y)>STREET_VIEW_MARGIN){
        lv_image_cache_drop(&demo_turn_frame.image);
        map_camera_render(map_pixels,MAP_CACHE_PIXELS,MAP_CACHE_PIXELS,demo_turn_frame.pixels,
            STREET_VIEW_PIXELS,STREET_VIEW_PIXELS,MAP_CACHE_PIXELS/2+map_offset_x,
            MAP_CACHE_PIXELS/2+map_offset_y,camera_heading,map_theme_palette(theme_index)->background);
        demo_turn_frame.source=map_pixels;
        demo_turn_frame.heading=camera_heading;
        demo_turn_frame.offset_x=map_offset_x;
        demo_turn_frame.offset_y=map_offset_y;
        demo_turn_frame.valid=true;
        x=y=0;
    }
    lv_draw_image_dsc_t image;lv_draw_image_dsc_init(&image);
    image.src=&demo_turn_frame.image;
    int left=ox-STREET_VIEW_MARGIN-x,top=oy-STREET_VIEW_MARGIN-y;
    lv_area_t area={left,top,left+STREET_VIEW_PIXELS-1,top+STREET_VIEW_PIXELS-1};
    lv_draw_image(layer,&image,&area);
}
static void apply_map_style(void)
{
    bool radar=local_radar();
    radar_sweep_valid=false;
    map_phone_local_radar(radar);
    if(radar){cancel_render();release_route_screen();release_demo_turn_frame();release_demo_rotated();demo_turn.active=live_turn.active=false;phone_style_copy=phone_style_preview=false;prepare_radar_background();}
    else {camera_set_heading(0);lv_image_cache_drop(&radar_background);radar_background_pixels=NULL;}
    bool visible=lv_screen_active()==nav_screen;
    wifi_manager_phone_map(visible&&(radar||ui_phone_map()||map_demo_active()));
    map_tiles_set_active(visible&&!radar&&!ui_phone_map()&&!map_demo_active());
    lv_obj_set_style_bg_color(nav_screen,lv_color_hex(radar?0x32cf4c:0x373b3d),0);
    refresh_compass();
    lv_obj_invalidate(nav_screen);
}
static void draw_map(lv_event_t *event)
{
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t canvas;lv_obj_get_coords(nav_screen,&canvas);
    int ox=canvas.x1,oy=canvas.y1;
    if(local_radar()){
        if(radar_background_pixels){
            lv_draw_image_dsc_t image;lv_draw_image_dsc_init(&image);image.src=&radar_background;
            lv_area_t area={ox,oy,ox+465,oy+465};lv_draw_image(layer,&image,&area);
        }else draw_radar_grid(layer,ox,oy);
        draw_radar(layer,ox,oy);draw_radar_navigation(layer,ox,oy);
        if(map_has_center&&display_pose.valid)draw_position(layer,&display_pose,ox,oy,false);
        else if(show_last_fix())draw_position(layer,&last_view_pose,ox,oy,true);
        return;
    }
    if(engine_active&&engine_pixels&&engine.rendered){
        lv_draw_image_dsc_t image;lv_draw_image_dsc_init(&image);image.src=&engine_image;
        lv_area_t area={ox,oy,ox+MAP_FRAME_SIZE-1,oy+MAP_FRAME_SIZE-1};
        lv_draw_image(layer,&image,&area);
    }else if(map_pixels&&background_valid&&(!map_has_center||background_has_center)){
        lv_draw_image_dsc_t image;lv_draw_image_dsc_init(&image);
        if(street_heading_up&&!map_demo_active()&&camera_heading&&demo_turn_frame.pixels){
            draw_street_heading(layer,ox,oy);
        }else if((map_demo_active()||live_turn.active)&&demo_turn.active&&camera_heading!=demo_turn.from&&
           prepare_demo_turn_frame()){
            image.src=&demo_turn_frame.image;
            lv_area_t area={ox,oy,ox+465,oy+465};
            lv_draw_image(layer,&image,&area);
        }else if((map_demo_active()||live_turn.active)&&camera_heading&&prepare_demo_rotated()){
            double rx=map_offset_x,ry=map_offset_y;camera_rotate(&rx,&ry);
            int x=233+ox-MAP_CACHE_PIXELS/2-lround(rx)+(camera_heading>=1800?1:0);
            int y=233+oy-MAP_CACHE_PIXELS/2-lround(ry)+(camera_heading<=1800?1:0);
            image.src=&demo_rotated.image;
            lv_area_t area={x,y,x+MAP_CACHE_PIXELS-1,y+MAP_CACHE_PIXELS-1};
            lv_draw_image(layer,&image,&area);
        }else if(tile_view.pixels[0]){
            int x=233+ox-MAP_CACHE_PIXELS/2-map_offset_x,y=233+oy-MAP_CACHE_PIXELS/2-map_offset_y;
            for(unsigned i=0;i<9;i++){
                int left=x+tile_view.x+(int)(i%3)*MAP_GRID_PIXELS;
                int top=y+tile_view.y+(int)(i/3)*MAP_GRID_PIXELS;
                lv_area_t area={left,top,left+MAP_GRID_PIXELS-1,top+MAP_GRID_PIXELS-1};
                const lv_area_t *clip=&layer->_clip_area;
                if(area.x2<clip->x1||area.x1>clip->x2||area.y2<clip->y1||area.y1>clip->y2)continue;
                image.src=&tile_images[i];
                lv_draw_image(layer,&image,&area);
            }
        }else{
            int x=233+ox-MAP_CACHE_PIXELS/2-map_offset_x,y=233+oy-MAP_CACHE_PIXELS/2-map_offset_y;
            image.src=&map_image;
            lv_area_t area={x,y,x+MAP_CACHE_PIXELS-1,y+MAP_CACHE_PIXELS-1};
            lv_draw_image(layer,&image,&area);
        }
    }
    draw_route(layer,ox,oy);
    draw_radar(layer,ox,oy);
    if(map_has_center){
        double mx=marker_offset_x,my=marker_offset_y;camera_rotate(&mx,&my);
        if(display_pose.valid&&hypot(mx,my)<216)draw_position(layer,&display_pose,ox+lround(mx),oy+lround(my),false);
        else if(show_last_fix()&&hypot(mx,my)<216){
            draw_position(layer,&last_view_pose,ox+lround(mx),oy+lround(my),true);
        }
    }
}
static lv_obj_t *text(lv_obj_t *parent, const char *value, const lv_font_t *font, uint32_t color, int x, int y)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_label_set_text(obj, value);
    lv_obj_set_style_text_font(obj, ui_font(font), 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_obj_align(obj, LV_ALIGN_CENTER, x, y);
    return obj;
}
static lv_obj_t *map_pill(lv_obj_t *parent, const char *title, const lv_font_t *font, int y)
{
    lv_obj_t *label=text(parent,title,font,0xffffff,0,y);
    lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_style_bg_color(label,lv_color_hex(0x101112),0);
    lv_obj_set_style_bg_opa(label,LV_OPA_90,0);
    lv_obj_set_style_pad_hor(label,8,0);
    lv_obj_set_style_pad_ver(label,4,0);
    lv_obj_set_style_radius(label,8,0);
    return label;
}
static lv_obj_t *map_toolbar_button(const char *title,int x,uint32_t color,lv_event_cb_t action,lv_obj_t **caption)
{
    lv_obj_t *button=lv_button_create(map_hud);
    lv_obj_set_size(button,102,56);
    lv_obj_align(button,LV_ALIGN_CENTER,x,144);
    lv_obj_set_style_radius(button,12,0);
    lv_obj_set_style_pad_all(button,0,0);
    lv_obj_set_style_bg_color(button,lv_color_hex(color),0);
    lv_obj_set_style_bg_opa(button,LV_OPA_90,0);
    lv_obj_set_style_shadow_width(button,0,0);
    lv_obj_remove_flag(button,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(button,action,LV_EVENT_CLICKED,NULL);
    lv_obj_t *label=text(button,title,&lv_font_montserrat_16,0xffffff,0,0);
    if(caption)*caption=label;
    return button;
}
static void back(lv_event_t *event) { (void)event; release_turn_zoom();stop_demo();cancel_render();release_route_screen();release_demo_turn_frame();release_demo_rotated();demo_turn.active=live_turn.active=false;camera_set_heading(0);map_tiles_set_active(false);map_phone_set_page_open(false);wifi_manager_phone_map(false);memset(&road_match,0,sizeof(road_match));
#ifdef ESP_PLATFORM
    device_audio_navigation_cancel();
#endif
    lv_screen_load(home_screen);
#ifdef ESP_PLATFORM
    ESP_LOGI("map_ui","Returned home");
#endif
}
static void pair(lv_event_t *event)
{
    (void)event;
    if(map_demo_active()){
        map_demo_toggle_pause();
#ifdef ESP_PLATFORM
        if(map_demo_paused())device_audio_navigation_cancel();
#endif
        ui_label_text(phone_caption,map_demo_paused()?"播放":"暂停");
        ui_label_text(demo_label,map_demo_paused()?"模拟暂停":"模拟");
        map_phone_set_demo_state(true,map_demo_paused());
    }else if(ui_connection()==MAP_CONNECTED||ui_connection()==MAP_ADVERTISING){auto_phone_link=false;map_ble_stop();}
    else {auto_phone_link=true;next_phone_attempt=0;maintain_phone_link();}
}
static void zoom_map(lv_event_t *event){(void)event;
    turn_zoom.return_width=0;turn_zoom.restore_at=0;turn_zoom.focus=0;
    if(map_demo_active())map_demo_zoom();else map_tiles_cycle_zoom();
    update_map(NULL);
#ifdef ESP_PLATFORM
    ESP_LOGI("map_ui","Zoom applied: %u m",ui_map_width());
#endif
}
static void reset_map_view(void)
{
    release_turn_zoom();
    cancel_render();
    background_valid=map_has_center=false;
    motion=(map_motion){0};display_pose=last_view_pose=(map_pose){0};
    road_match=(map_match){0};
    phone_frame_id=0;phone_mode_seen=false;phone_style_copy=phone_style_preview=false;
    route_revision=UINT32_MAX;route_front_lines=0;route_projecting=false;
    map_offset_x=map_offset_y=marker_offset_x=marker_offset_y=0;
    camera_set_heading(0);release_demo_turn_frame();release_demo_rotated();demo_turn.active=live_turn.active=false;route_screen_valid=false;
    radar_view=(map_radar_view){0};radar_route_count=0;radar_route_revision=UINT32_MAX;
    lv_obj_invalidate(nav_screen);
}
static void stop_demo(void)
{
    if(!map_demo_active())return;
    reset_map_view();map_demo_stop();theme_index=demo_saved_theme;apply_map_style();
    map_phone_set_demo_state(false,false);
    lv_obj_add_flag(demo_label,LV_OBJ_FLAG_HIDDEN);
}
static void apply_requested_demo(void)
{
    unsigned mode;
    if(!map_phone_take_demo(&mode))return;
#ifdef ESP_PLATFORM
    device_audio_navigation_cancel();
#endif
    if(mode==0){
        stop_demo();
        auto_phone_link=true;next_phone_attempt=0;maintain_phone_link();
        wifi_manager_phone_map(ui_phone_map()||local_radar());
        map_tiles_set_active(!ui_phone_map()&&!local_radar());
    }else if(!map_demo_active()){
        if(mode!=1||map_ble_status()!=MAP_CONNECTED)return;
        reset_map_view();
        map_tiles_set_active(false);wifi_manager_phone_map(true);
        demo_saved_theme=theme_index;
        map_demo_start(render_clock()/1000);
        demo_heading_up=true;
        refresh_compass();
        ui_label_text(phone_caption,"暂停");
        ui_label_text(demo_label,"模拟");
        lv_obj_remove_flag(demo_label,LV_OBJ_FLAG_HIDDEN);
        map_phone_set_demo_state(true,false);
    }else if((mode==1&&map_demo_paused())||(mode==2&&!map_demo_paused())){
        map_demo_toggle_pause();
        ui_label_text(phone_caption,map_demo_paused()?"播放":"暂停");
        ui_label_text(demo_label,map_demo_paused()?"模拟暂停":"模拟");
        map_phone_set_demo_state(true,map_demo_paused());
    }
}
static void toggle_hud(lv_event_t *event)
{
    if(lv_event_get_target(event)!=nav_screen)return;
    if(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN))lv_obj_remove_flag(map_hud,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(map_hud,LV_OBJ_FLAG_HIDDEN);
#ifdef ESP_PLATFORM
    ESP_LOGI("map_ui","Map controls: %s",lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN)?"hidden":"visible");
#endif
}
static void set_map_theme(unsigned value)
{
    if(value>=MAP_THEME_COUNT||value==theme_index)return;
    theme_index=value;
    apply_map_style();
    map_phone_demand(ui_map_width(),theme_index,target_center.latitude_e7,target_center.longitude_e7);
    if(!local_radar()&&ui_phone_map()&&background_valid){
        phone_style_copy=!map_phone_uses_tiles()&&background_theme!=theme_index;
        phone_style_from=background_theme;
        phone_style_to=theme_index;
        phone_style_at=0;
    }
#ifdef ESP_PLATFORM
    nvs_handle_t store;
    if(!map_demo_active()&&nvs_open("mini_map",NVS_READWRITE,&store)==ESP_OK){nvs_set_u8(store,"skin",theme_index);nvs_commit(store);nvs_close(store);}
    ESP_LOGI("map_ui","Theme applied: %u",theme_index);
#endif
}
static void apply_requested_theme(void)
{
    unsigned value;
    if(map_phone_take_theme(&value))set_map_theme(value);
}
static void map_frame(lv_timer_t *timer)
{
    (void)timer;
    if(!nav_screen||lv_screen_active()!=nav_screen){
#if defined(ESP_PLATFORM) || defined(MAP_UI_TEST)
        stop_live_heading();
#endif
        return;
    }
    if(map_demo_active()&&map_ble_status()!=MAP_CONNECTED){
        stop_demo();auto_phone_link=true;next_phone_attempt=0;
    }
    apply_requested_demo();
    apply_requested_theme();
#ifdef ESP_PLATFORM
    if(device_screen_is_off()){stop_live_heading();return;}
#endif
#ifdef ESP_PLATFORM
    int64_t now=esp_timer_get_time()/1000;
#else
    int64_t now=lv_tick_get();
#endif
    map_demo_step(now);
    map_fix fix={0};bool fresh=ui_map_fix(&fix);
#ifdef ESP_PLATFORM
    static bool gps_was_fresh;
    if(fresh!=gps_was_fresh){
        screen_care_note_content();
        ESP_LOGI("map_ui","GPS %s: protocol=%u sample_valid=%d sample_age_ms=%lld",
                 fresh?"fresh":"stale",fix.version,fix.valid,(long long)map_fix_age_ms(&fix,now));
        gps_was_fresh=fresh;
    }
#endif
    map_pose previous=display_pose;
    unsigned previous_heading=camera_heading;
    int previous_x=map_offset_x,previous_y=map_offset_y;
    int previous_marker_x=marker_offset_x,previous_marker_y=marker_offset_y;
    if(!fresh)fix.valid=false;
    map_pose raw;
    map_motion_step(&motion,&fix,now,&raw);
#ifdef ESP_PLATFORM
    unsigned before_queries=road_match.queries;
    bool was_snapped=road_match.snapped;
    int64_t match_started=esp_timer_get_time();
#endif
    if(local_radar()||map_demo_active()){display_pose=raw;memset(&road_match,0,sizeof(road_match));}
    else map_match_step(&road_match,position_mode,&fix,&raw,now,ui_tile_revision(),
                        ui_phone_map()?NULL:visit_match_tiles,NULL,&display_pose);
    if(map_demo_active()&&display_pose.valid&&fix.heading_deg!=UINT16_MAX){
        display_pose.heading_deg=fix.heading_cdeg/100.;display_pose.heading_valid=true;
    }
    double camera_course=display_pose.heading_deg;
#if defined(ESP_PLATFORM) || defined(MAP_UI_TEST)
    if(!map_demo_active()&&ui_connection()==MAP_CONNECTED){
        map_imu_sample sample;
        bool imu_ok=map_imu_read(now,&sample);
        double heading;
        bool fused=map_heading_step(&live_heading,&fix,imu_ok?&sample:NULL,now,&heading);
        /* Road snapping owns position; fusion only controls the displayed bearing. */
        if(fused&&display_pose.valid){
            camera_course=heading;
            if(!road_match.snapped)display_pose.heading_deg=heading;
            display_pose.heading_valid=true;
        }
        set_heading_source(fused);
    }else stop_live_heading();
#endif
#ifdef ESP_PLATFORM
    static int64_t match_logged_at;
    static unsigned max_query_us;
    if(road_match.queries!=before_queries){
        unsigned elapsed=esp_timer_get_time()-match_started;if(elapsed>max_query_us)max_query_us=elapsed;
    }
    if(was_snapped!=road_match.snapped||(!match_logged_at&&road_match.queries)||now-match_logged_at>=10000){
        ESP_LOGI("map_ui","Road matching: mode=%u locked=%d vehicle=%d queries=%u max_query_us=%u",
            position_mode,road_match.snapped,road_match.vehicle,road_match.queries,max_query_us);
        match_logged_at=now;max_query_us=0;
    }
#endif
    update_navigation(fresh);
    if(engine_frame(now,&fix,fresh)){
        if(previous_heading!=camera_heading)lv_obj_invalidate(north_badge);
        return;
    }
    if(!display_pose.valid){
        if(demo_turn.active)demo_turn.last_ms=now;
        if(local_radar())update_radar_overlay();
        if(previous.valid)lv_obj_invalidate(nav_screen);
        return;
    }
    last_view_pose=display_pose;
    if(local_radar()&&display_pose.heading_valid)camera_set_heading(camera_course);
    else if(map_demo_active()&&!demo_heading_up){
        demo_turn.active=false;release_demo_turn_frame();release_demo_rotated();camera_set_heading(0);
    }else if(map_demo_active()&&display_pose.heading_valid){
        unsigned quadrant=((unsigned)lround(display_pose.heading_deg/90.)%4)*900;
        bool cached=!quadrant||allocate_demo_rotated();
        if(demo_turn.active&&demo_turn.target!=quadrant){
            demo_turn.active=false;release_demo_turn_frame();
        }
        if(!demo_turn.active&&camera_heading!=quadrant&&ui_map_width()==150&&cached&&map_pixels)
            begin_map_turn(quadrant,now);
        if(demo_turn.active)step_map_turn(now,map_demo_paused());
        else camera_set_heading(cached?quadrant/10.:0);
    }else if(street_heading_up){
        /* A little hysteresis beyond the five-degree bucket midpoint keeps
         * small course fluctuations from rebuilding alternating frames. */
        if(display_pose.heading_valid&&background_valid&&background_has_center&&!tile_view.pixels[0]&&
           now>=street_heading_next_ms&&fabs(remainder(camera_course-camera_heading/10.,360.))>=3.5){
            unsigned target=((unsigned)lround(camera_course/5.)%72)*5;
            if(!target||allocate_demo_turn_frame(STREET_VIEW_PIXELS)){
                camera_set_heading(target);
                street_heading_next_ms=now+STREET_HEADING_INTERVAL_MS;
            }else street_heading_next_ms=now+1000;
        }
    }else if(ui_phone_map()){
        map_navigation_info nav=ui_navigation(render_clock()/1000);
        bool focus=nav.active&&!nav.receiving&&nav.guidance_fresh&&nav.maneuver_id&&
            !(nav.flags&(MAP_NAV_OFF_ROUTE|MAP_NAV_ARRIVED|MAP_NAV_PAUSED|MAP_NAV_APPROACH))&&
            display_pose.heading_valid&&ui_map_width()==150&&background_valid&&background_width==150&&
            !tile_view.pixels[0];
        if(focus){
            bool ready=true;
            if(!live_turn.active||live_turn.revision!=nav.revision||live_turn.route_id!=nav.route_id){
                demo_turn.active=false;release_demo_turn_frame();
                live_turn.active=true;live_turn.revision=nav.revision;live_turn.route_id=nav.route_id;
                live_turn.maneuver=nav.maneuver_id;
                live_turn.after_valid=route_after_turn_heading(nav,&live_turn.after_heading);
                unsigned heading=((int)lround(camera_course*10)%3600+3600)%3600;
                ready=begin_live_turn(heading,now);
            }else if(nav.maneuver_id!=live_turn.maneuver){
                unsigned target=live_turn.after_valid?live_turn.after_heading:
                    ((int)lround(camera_course*10)%3600+3600)%3600;
                demo_turn.active=false;release_demo_turn_frame();
                ready=begin_live_turn(target,now);
                live_turn.maneuver=nav.maneuver_id;
                live_turn.after_valid=route_after_turn_heading(nav,&live_turn.after_heading);
            }
            if(ready){
                step_map_turn(now,false);
                if(!demo_turn.active&&!camera_heading)release_demo_rotated();
            }else{
                demo_turn.active=live_turn.active=false;release_demo_turn_frame();
                release_demo_rotated();camera_set_heading(0);
            }
        }else if(live_turn.active&&ui_map_width()==150&&nav.active&&!nav.receiving&&!tile_view.pixels[0]&&
                 !(nav.flags&MAP_NAV_ARRIVED)){
            step_map_turn(now,true); /* Hold bearing while guidance is unusable. */
        }else{
            demo_turn.active=live_turn.active=false;release_demo_turn_frame();
            release_demo_rotated();camera_set_heading(0);
        }
    }else {demo_turn.active=live_turn.active=false;release_demo_turn_frame();release_demo_rotated();camera_set_heading(0);}
    target_center=fix;target_center.latitude_e7=llround(display_pose.latitude_e7);
    target_center.longitude_e7=llround(display_pose.longitude_e7);map_has_center=true;
    if(local_radar()){
        update_radar_overlay();
        if(!previous.valid)invalidate_radar_navigation(&radar_view);
        if(previous_heading!=camera_heading)lv_obj_invalidate(north_badge);
        return;
    }
    scroll_front();refresh_background();
    if(previous_heading!=camera_heading)lv_obj_invalidate(north_badge);
    if(!previous.valid||previous_x!=map_offset_x||previous_y!=map_offset_y||previous_heading!=camera_heading)
        lv_obj_invalidate(nav_screen);
    else if(previous_marker_x!=marker_offset_x||previous_marker_y!=marker_offset_y||
            previous.heading_valid!=display_pose.heading_valid||
            (display_pose.heading_valid&&fabs(previous.heading_deg-display_pose.heading_deg)>.2)){
        /* When the old map has reached its pan margin, only the marker may
         * move. Repaint its old/new bounds instead of starving render_work
         * with a full screen refresh, including while completely stationary. */
        bool before_visible=hypot(previous_marker_x,previous_marker_y)<216;
        bool after_visible=hypot(marker_offset_x,marker_offset_y)<216;
        if(before_visible||after_visible){
            double ax=before_visible?previous_marker_x:marker_offset_x,ay=before_visible?previous_marker_y:marker_offset_y;
            double bx=after_visible?marker_offset_x:previous_marker_x,by=after_visible?marker_offset_y:previous_marker_y;
            camera_rotate(&ax,&ay);camera_rotate(&bx,&by);
            lv_area_t canvas;lv_obj_get_coords(nav_screen,&canvas);
            lv_area_t changed={.x1=canvas.x1+233+(ax<bx?ax:bx)-25,.y1=canvas.y1+233+(ay<by?ay:by)-25,
                .x2=canvas.x1+233+(ax>bx?ax:bx)+25,.y2=canvas.y1+233+(ay>by?ay:by)+25};
            lv_obj_invalidate_area(nav_screen,&changed);
        }
    }
}
static void draw_edge_plate(lv_event_t *event)
{
    lv_obj_t *obj=lv_event_get_target(event);
    if(obj==navigation_card&&!navigation_compact_center)return;
    lv_draw_rect_dsc_t box;lv_draw_rect_dsc_init(&box);
    box.bg_color=lv_color_hex(0x080c10);box.bg_opa=LV_OPA_90;
    /* The panel's circular glass clips the outer edge. The inner edge stays
     * straight all the way to the rim; no concave arc can cut into the text. */
    box.radius=obj==navigation_card&&navigation_compact_center?12:0;
    lv_area_t bounds;lv_obj_get_coords(obj,&bounds);
    lv_draw_rect(lv_event_get_layer(event),&box,&bounds);
}
static void toggle_street_heading(lv_event_t *event)
{
    (void)event;
    if(local_radar())return;
    if(map_demo_active()){
        demo_heading_up=!demo_heading_up;
        demo_turn.active=false;release_demo_turn_frame();release_demo_rotated();camera_set_heading(0);
        if(demo_heading_up&&map_demo_paused()&&display_pose.heading_valid){
            unsigned quadrant=((unsigned)lround(display_pose.heading_deg/90.)%4)*900;
            if(!quadrant||allocate_demo_rotated())camera_set_heading(quadrant/10.);
        }
        refresh_compass();map_frame(NULL);lv_obj_invalidate(nav_screen);
        return;
    }
    street_heading_up=!street_heading_up;
    street_heading_next_ms=0;
    demo_turn.active=live_turn.active=false;
    release_demo_turn_frame();
    release_demo_rotated();
    camera_set_heading(0);
    if(street_heading_up)release_tile_view();
    if(direct_tiles_enabled)map_phone_set_direct_tiles(!street_heading_up);
    refresh_compass();
    map_frame(NULL);
    scroll_front();
    lv_obj_invalidate(nav_screen);
}
static void draw_north(lv_event_t *event)
{
    lv_area_t bounds;lv_obj_get_coords(north_badge,&bounds);
    int cx=(bounds.x1+bounds.x2)/2,cy=bounds.y1+30;
    const double points[3][2]={{0,-8},{-5,6},{5,6}};
    lv_draw_triangle_dsc_t triangle;lv_draw_triangle_dsc_init(&triangle);
    triangle.color=lv_color_hex(0x82e7ff);triangle.opa=LV_OPA_COVER;
    for(unsigned i=0;i<3;i++){
        double x=points[i][0],y=points[i][1];camera_rotate(&x,&y);
        triangle.p[i]=(lv_point_precise_t){cx+lround(x),cy+lround(y)};
    }
    lv_draw_triangle(lv_event_get_layer(event),&triangle);
}
static void draw_navigation_text_shadow(lv_event_t *event)
{
    lv_obj_t *obj=lv_event_get_target(event);lv_area_t area;lv_obj_get_coords(obj,&area);
    area.x1++;area.x2++;area.y1++;area.y2++;
    lv_draw_label_dsc_t label;lv_draw_label_dsc_init(&label);
    label.font=lv_obj_get_style_text_font(obj,LV_PART_MAIN);
    label.text=lv_label_get_text(obj);label.color=lv_color_hex(0x101820);label.opa=LV_OPA_COVER;
    lv_draw_label(lv_event_get_layer(event),&label,&area);
}
static void draw_navigation_arrow(lv_event_t *event)
{
    if(!navigation_arrow_visible)return;
    // Each path ends at the arrowhead. Right turns mirror the left shapes.
    static const lv_point_precise_t straight[]={{0,19},{0,-17}};
    static const lv_point_precise_t corner[]={{13,19},{13,-5},{-17,-5}};
    static const lv_point_precise_t slight[]={{8,19},{8,4},{-15,-17}};
    static const lv_point_precise_t sharp[]={{14,19},{14,-15},{-13,8}};
    static const lv_point_precise_t uturn[]={{14,19},{14,-9},{8,-17},{-8,-17},{-14,-9},{-14,12}};
    static const lv_point_precise_t circle[]={{0,20},{0,10},{-12,4},{-14,-8},{-6,-17},{6,-17},{14,-8},{12,3},{4,7}};
    const lv_point_precise_t *shape=straight;
    unsigned count=sizeof straight/sizeof *straight,turn=navigation_arrow_turn;
    int mirror=1;
    switch(turn){
    case 2:mirror=-1; /* fall through */
    case 1:shape=corner;count=sizeof corner/sizeof *corner;break;
    case 4:case 12:mirror=-1; /* fall through */
    case 3:case 10:case 11:shape=slight;count=sizeof slight/sizeof *slight;break;
    case 6:mirror=-1; /* fall through */
    case 5:shape=sharp;count=sizeof sharp/sizeof *sharp;break;
    case 7:mirror=-1;shape=uturn;count=sizeof uturn/sizeof *uturn;break;
    case 8:shape=circle;count=sizeof circle/sizeof *circle;break;
    }
    lv_area_t area;lv_obj_get_coords(navigation_card,&area);
    int cx=navigation_compact_center?area.x1+32:(area.x1+area.x2)/2;
    int cy=navigation_compact_center?area.y1+30:area.y1+52;
    lv_layer_t *layer=lv_event_get_layer(event);
    lv_draw_line_dsc_t line;lv_draw_line_dsc_init(&line);
    for(unsigned foreground=0;foreground<2;foreground++){
    line.color=lv_color_hex(!foreground?0x101820:navigation_arrow_held?0xaab5bf:navigation_arrow_distance<=80?0xffc76a:0x82e7ff);
    line.width=foreground?7:11;line.round_start=line.round_end=true;
    for(unsigned i=1;i<count;i++){
        line.p1=(lv_point_precise_t){cx+shape[i-1].x*mirror,cy+shape[i-1].y};
        line.p2=(lv_point_precise_t){cx+shape[i].x*mirror,cy+shape[i].y};
        lv_draw_line(layer,&line);
    }
    if(turn==9){
            line.p1=line.p2;line.p2.x+=18;line.p2.y+=6;lv_draw_line(layer,&line);
        line.p1=line.p2;line.p2.x-=18;line.p2.y+=6;lv_draw_line(layer,&line);
        continue;
    }
    lv_point_precise_t tip=line.p2;
    double dx=tip.x-line.p1.x,dy=tip.y-line.p1.y,span=hypot(dx,dy);
    dx/=span;dy/=span;
    for(int sign=-1;sign<=1;sign+=2){
        line.p1=tip;
        line.p2=(lv_point_precise_t){lround(tip.x-11*dx+sign*9*dy),lround(tip.y-11*dy-sign*9*dx)};
        lv_draw_line(layer,&line);
    }
    }
}
static int navigation_side(uint8_t turn)
{
    switch(turn){
    case 1:case 3:case 5:case 11:return -1;
    case 2:case 4:case 6:case 7:case 12:return 1;
    default:return 0;
    }
}
static void format_navigation_meters(char *out,size_t capacity,uint32_t meters)
{
    if(meters>=100000)snprintf(out,capacity,"%u km",(meters+500)/1000);
    else if(meters>=1000)snprintf(out,capacity,"%.1f km",meters/1000.0);
    else snprintf(out,capacity,"%u m",meters);
}
static void layout_navigation_card(uint8_t turn)
{
    int side=navigation_side(turn);
    navigation_compact_center=side==0;
    lv_obj_set_size(navigation_card,side?96:160,side?154:78);
    lv_obj_align(navigation_card,LV_ALIGN_CENTER,side*185,side?0:66);
    lv_obj_align(navigation_distance,LV_ALIGN_CENTER,side?0:28,side?18:-7);
    lv_obj_align(navigation_title,LV_ALIGN_CENTER,0,side?46:23);
}
static void select_turn_zoom_width(unsigned width)
{
    if(width!=150&&width!=400&&width!=1000)return;
    for(unsigned i=0;i<3&&ui_map_width()!=width;i++){
        if(map_demo_active())map_demo_zoom();else map_tiles_cycle_zoom();
    }
    map_phone_demand(ui_map_width(),theme_index,target_center.latitude_e7,target_center.longitude_e7);
    update_scale_label(ui_map_width(),false);
    lv_obj_invalidate(nav_screen);
}
static void release_turn_zoom(void)
{
    unsigned width=turn_zoom.return_width;
    bool restore=width&&turn_zoom.demo==map_demo_active()&&ui_map_width()==150;
    memset(&turn_zoom,0,sizeof(turn_zoom));
    if(restore)select_turn_zoom_width(width);
}
static void update_turn_zoom(const map_navigation_info *nav,bool gps_fresh,int64_t now)
{
    if(!nav->active){release_turn_zoom();return;}
    bool demo=map_demo_active();
    if(turn_zoom.revision!=nav->revision||turn_zoom.route!=nav->route_id||turn_zoom.demo!=demo){
        release_turn_zoom();
        turn_zoom.revision=nav->revision;turn_zoom.route=nav->route_id;turn_zoom.demo=demo;
    }
    /* Only current, usable guidance may change scale. A numbered maneuver
     * fires once, including when already at 150m, so manual zoom is respected. */
    if(!gps_fresh||ui_connection()!=MAP_CONNECTED||!nav->guidance_fresh||nav->receiving||!nav->maneuver_id||
       !(nav->flags&MAP_NAV_ACTIVE)||(nav->flags&(MAP_NAV_PAUSED|MAP_NAV_OFF_ROUTE|MAP_NAV_APPROACH))){turn_zoom.restore_at=0;return;}
    if(turn_zoom.maneuver!=nav->maneuver_id){turn_zoom.maneuver=nav->maneuver_id;turn_zoom.fired=false;}
    bool turning=nav->turn>=1&&nav->turn<=8;
    turning|=nav->turn==11||nav->turn==12;
    bool close=turning&&nav->next_m<=NAV_CLOSE_ZOOM_DISTANCE_M&&!(nav->flags&MAP_NAV_ARRIVED);
    if(close){
        if(turn_zoom.fired)return;
        turn_zoom.fired=true;
        /* Consecutive close turns share the original wider view; do not
         * replace it with 150m or briefly restore between intersections. */
        if(turn_zoom.return_width){turn_zoom.focus=nav->maneuver_id;turn_zoom.restore_at=0;}
        if(ui_map_width()==150)return;
        if(!turn_zoom.return_width)turn_zoom.return_width=ui_map_width();
        turn_zoom.focus=nav->maneuver_id;turn_zoom.restore_at=0;
        select_turn_zoom_width(150);
#ifdef ESP_PLATFORM
        ESP_LOGI("map_ui","Turn zoom: maneuver=%u distance=%u m return=%u m",nav->maneuver_id,(unsigned)nav->next_m,turn_zoom.return_width);
#endif
        return;
    }
    /* A larger distance alone may be GPS jitter. Only a fresh next maneuver
     * confirms completion; unusable guidance above restarts the 3s wait. */
    if(!turn_zoom.return_width||turn_zoom.focus==nav->maneuver_id){turn_zoom.restore_at=0;return;}
    if(!turn_zoom.restore_at)turn_zoom.restore_at=now+NAV_ZOOM_RESTORE_DELAY_MS;
    if(now<turn_zoom.restore_at)return;
    unsigned width=turn_zoom.return_width;
    turn_zoom.return_width=0;turn_zoom.restore_at=0;turn_zoom.focus=0;
    select_turn_zoom_width(width);
#ifdef ESP_PLATFORM
    ESP_LOGI("map_ui","Turn zoom restored: %u m",width);
#endif
}
static void update_navigation(bool gps_fresh)
{
    int64_t now=render_clock()/1000;
    map_navigation_info nav=ui_navigation(now);
    update_turn_zoom(&nav,gps_fresh,now);
#ifdef ESP_PLATFORM
    static nav_voice_state voice;
    bool voice_ready=gps_fresh&&!map_demo_paused();
    nav_voice_cue cue=nav_voice_update(&voice,nav,voice_ready,ui_connection()==MAP_CONNECTED,map_demo_active());
    if(cue!=NAV_VOICE_NONE)device_audio_navigation_play(cue);
    if(!nav.active||!voice_ready||!nav.guidance_fresh||nav.receiving||
       (nav.flags&(MAP_NAV_PAUSED|MAP_NAV_OFF_ROUTE|MAP_NAV_APPROACH|MAP_NAV_ARRIVED))||
       ui_connection()!=MAP_CONNECTED)device_audio_navigation_cancel();
    static int64_t logged;static uint16_t route;static unsigned flags;static bool was_active,was_fresh;
    if((nav.active||nav.receiving||was_active)&&
       (!logged||now-logged>=10000||route!=nav.route_id||flags!=nav.flags||was_active!=nav.active||was_fresh!=nav.guidance_fresh)){
        ESP_LOGI("map_nav","Guidance: route=%u messages=%u age_ms=%lld fresh=%d gps=%d flags=%u active=%d",
            nav.route_id,(unsigned)nav.guidance_updates,(long long)(nav.guidance_updates?now-nav.received_ms:-1),
            nav.guidance_fresh,gps_fresh,nav.flags,nav.active);
        logged=now;route=nav.route_id;flags=nav.flags;was_active=nav.active;was_fresh=nav.guidance_fresh;
    }
#endif
    map_navigation_info previous=displayed_navigation;
    displayed_navigation=nav;
    if(!gps_fresh)displayed_navigation.guidance_fresh=false;
    if(route_visible(displayed_navigation)!=route_visible(previous)||nav.revision!=previous.revision||
       nav.has_cut!=previous.has_cut||nav.cut_segment!=previous.cut_segment||nav.cut_fraction!=previous.cut_fraction)
        lv_obj_invalidate(nav_screen);
    static map_navigation_info last_instruction;
    const bool approach=nav.guidance_fresh&&(nav.flags&MAP_NAV_APPROACH);
    const bool route_state=nav.receiving||(nav.flags&(MAP_NAV_OFF_ROUTE|MAP_NAV_ARRIVED|MAP_NAV_APPROACH));
    if(!nav.active||route_state||nav.revision!=last_instruction.revision)
        last_instruction=(map_navigation_info){0};
    bool active=nav.active||nav.receiving;
    static bool layout_active;
    if(active!=layout_active){
        if(active)lv_obj_add_flag(status_label,LV_OBJ_FLAG_HIDDEN);
        else if(lv_label_get_text(status_label)[0])lv_obj_remove_flag(status_label,LV_OBJ_FLAG_HIDDEN);
        layout_active=active;
    }
    if(!active){
        lv_obj_add_flag(navigation_card,LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(navigation_total_plate,LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(navigation_state,LV_OBJ_FLAG_HIDDEN);
        navigation_arrow_visible=false;
        return;
    }
    lv_obj_remove_flag(navigation_total_plate,LV_OBJ_FLAG_HIDDEN);
    const bool waiting_for_fix=nav.active&&!nav.receiving&&!gps_fresh&&!(nav.flags&MAP_NAV_ARRIVED);
    if(waiting_for_fix) ui_label_text(navigation_total,"定位过期 / 指引暂停");
    else{
        uint32_t remaining=nav.guidance_updates?nav.remaining_m:nav.total_m;
        char remaining_text[32],total[48];
        format_navigation_meters(remaining_text,sizeof(remaining_text),remaining);
        snprintf(total,sizeof(total),"剩余 %s",remaining_text);
        ui_label_text(navigation_total,total);
    }
    const char *turns[]={"直行","左转","右转","靠左行驶","靠右行驶","向左急转","向右急转","掉头","环岛","到达终点","汇入车流","左侧出口","右侧出口"};
    const bool live=gps_fresh&&nav.guidance_fresh&&!route_state&&!(nav.flags&MAP_NAV_PAUSED);
    if(live)last_instruction=nav;
    int64_t fix_age=last_fix_age();
    const bool held=!live&&last_instruction.guidance_fresh&&ui_connection()==MAP_CONNECTED&&
        fix_age<MAP_GUIDANCE_HOLD_MS&&now-last_instruction.received_ms<MAP_GUIDANCE_HOLD_MS&&
        (!gps_fresh||!nav.guidance_fresh||fix_age>=2500);
    const bool show_arrow=(live||held)&&last_instruction.next_m<=NAV_MANEUVER_DISTANCE_M;

    char state[80]="";
    if (waiting_for_fix) {
        if(show_last_fix())snprintf(state,sizeof(state),"上次位置 %u 秒前",(unsigned)(fix_age/1000));
    } else if (!show_arrow && !live) {
        if (nav.receiving) snprintf(state,sizeof(state),"正在加载路线");
        else if (approach&&gps_fresh) snprintf(state,sizeof(state),"等待驶入路线  %u m",nav.next_m);
        else if (nav.guidance_fresh&&(nav.flags&MAP_NAV_ARRIVED)) snprintf(state,sizeof(state),"已到达");
        else if (nav.guidance_fresh&&(nav.flags&MAP_NAV_OFF_ROUTE)&&!(nav.flags&MAP_NAV_PAUSED))
            snprintf(state,sizeof(state),"正在更新路线");
        else snprintf(state,sizeof(state),"%s",gps_fresh?"等待导航更新":"等待定位");
    }
    ui_label_text(navigation_state,state);
    if(state[0])lv_obj_remove_flag(navigation_state,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(navigation_state,LV_OBJ_FLAG_HIDDEN);

    if(show_arrow){
        char distance[24];
        format_navigation_meters(distance,sizeof(distance),last_instruction.next_m);
        ui_label_text(navigation_title,held?"上次指引":turns[last_instruction.turn]);
        ui_label_text(navigation_distance,distance);
        lv_obj_remove_flag(navigation_card,LV_OBJ_FLAG_HIDDEN);
    }else lv_obj_add_flag(navigation_card,LV_OBJ_FLAG_HIDDEN);

    bool redraw=show_arrow!=navigation_arrow_visible||held!=navigation_arrow_held||
        last_instruction.turn!=navigation_arrow_turn||
        (last_instruction.next_m<=80)!=(navigation_arrow_distance<=80);
    if(show_arrow&&(last_instruction.turn!=navigation_arrow_turn||!navigation_arrow_visible))
        layout_navigation_card(last_instruction.turn);
    if(held!=navigation_arrow_held)
        lv_obj_set_style_text_color(navigation_distance,lv_color_hex(held?0xaab5bf:0xffffff),0);
    navigation_arrow_visible=show_arrow;
    navigation_arrow_held=held;
    navigation_arrow_turn=last_instruction.turn;
    navigation_arrow_distance=last_instruction.next_m;
    if(redraw)lv_obj_invalidate(navigation_card);
}
static const char *map_status_text(map_ble_state connection, bool live, char *detail, size_t capacity)
{
    if (map_demo_active() || (live && local_radar())) return "";
    if (!live) {
        if (show_last_fix()) {
            snprintf(detail,capacity,connection==MAP_CONNECTED?"上次位置 %u 秒前":"手机断开 / 上次位置 %u 秒前",
                     (unsigned)(last_fix_age()/1000));
            return detail;
        }
        if(!local_radar()&&(!map_pixels||!screen_roads))return "地图内存不足";
        if(connection==MAP_ADVERTISING)return "等待手机连接";
        if(connection==MAP_FAILED)return "手机连接失败";
        if(map_has_center)return connection==MAP_CONNECTED?"定位过期":"手机已断开";
        return connection==MAP_CONNECTED?"等待定位":"请连接手机";
    }
    if(render_memory_low)return "地图内存不足";
    if(ui_phone_map()){
        if(phone_style_copy||phone_style_preview||phone_frame_preview)return "正在更新地图";
        if(phone_frame_id&&background_theme==theme_index&&background_width==ui_map_width())
            return road_match.snapped?"道路锁定":"";
        return "加载手机地图";
    }
    if(!map_pixels||!screen_roads)return "地图内存不足";
    if(render_job.active)return "正在更新地图";
    map_tiles_info info=map_tiles_status();
    switch(info.state){
    case MAP_TILES_READY:return screen_road_limit||screen_area_limit?"地图详情受限":road_match.snapped?"道路锁定":"";
    case MAP_TILES_PARTIAL:return "地图详情受限";
    case MAP_TILES_WAIT_WIFI:return wifi_manager_status()==WIFI_CONNECTING?"正在连接无线网络":"使用手机地图";
    case MAP_TILES_ERROR:return "地图重试中";
    default:
        snprintf(detail,capacity,"加载地图 %u/%u",info.loaded,info.total);
        return detail;
    }
}
static void update_map(lv_timer_t *timer)
{
    (void)timer;
    maintain_phone_link();
#ifdef ESP_PLATFORM
    if(device_screen_is_off())return;
#endif
    if (lv_screen_active() != nav_screen) return;
    map_frame(NULL);
    map_ble_state connection = ui_connection();
    if(!map_demo_active())ui_label_text(phone_caption,connection==MAP_CONNECTED?"断开":connection==MAP_ADVERTISING?"取消":"连接");
    if(refresh_background()){
#ifdef ESP_PLATFORM
        screen_care_note_content();
#endif
        lv_obj_invalidate(nav_screen);
    }
    map_fix fix;
    bool live=connection==MAP_CONNECTED&&ui_map_fix(&fix);
    if(!live&&!map_demo_active())lv_obj_add_flag(marker,LV_OBJ_FLAG_HIDDEN);
    char detail[64];
    const char *status=map_status_text(connection,live,detail,sizeof(detail));
    ui_label_text(status_label,status);
    if(status[0]&&!displayed_navigation.active&&!displayed_navigation.receiving)
        lv_obj_remove_flag(status_label,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(status_label,LV_OBJ_FLAG_HIDDEN);
    if(map_has_center)update_scale_label(ui_map_width(),render_job.active&&background_width!=ui_map_width());
    else if(!live)ui_label_text(map_scale,"缩放");
    static bool last_fix_visible;
    bool visible=show_last_fix();
    if(visible!=last_fix_visible)lv_obj_invalidate(nav_screen);
    last_fix_visible=visible;
}
map_position_mode nav_ui_position_mode(void){return position_mode;}
bool nav_ui_set_position_mode(map_position_mode mode)
{
    if((unsigned)mode>MAP_POSITION_FREE)return false;
    position_mode=mode;memset(&road_match,0,sizeof(road_match));
#ifdef ESP_PLATFORM
    nvs_handle_t store;
    if(nvs_open("mini_map",NVS_READWRITE,&store)!=ESP_OK)return false;
    esp_err_t err=nvs_set_u8(store,"position",mode);
    if(err==ESP_OK)err=nvs_commit(store);
    nvs_close(store);return err==ESP_OK;
#else
    return true;
#endif
}
void nav_ui_init(lv_obj_t *home)
{
    home_screen = home;map_navigation_init();map_phone_init();
    map_phone_set_page_open(false);
#ifdef OBD_DIRECT_MAP_TILES
    direct_tiles_enabled=true;
    map_phone_set_direct_tiles(true);
#endif
#ifdef ESP_PLATFORM
    nvs_handle_t store;uint8_t saved;
    if(nvs_open("mini_map",NVS_READONLY,&store)==ESP_OK){
        if(nvs_get_u8(store,"skin",&saved)==ESP_OK&&saved<MAP_THEME_COUNT)theme_index=saved;
        else if(nvs_get_u8(store,"theme",&saved)==ESP_OK)theme_index=saved==2?1:0;
        if(nvs_get_u8(store,"position",&saved)==ESP_OK&&saved<=MAP_POSITION_FREE)position_mode=saved;
        if(nvs_get_u8(store,"engine",&saved)==ESP_OK)engine_enabled=saved!=0;
        nvs_close(store);
    }
    screen_roads=heap_caps_malloc(4096*sizeof(*screen_roads),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    map_pixels=heap_caps_malloc(MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*sizeof(*map_pixels),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    area_points=heap_caps_malloc(AREA_FRAME_POINTS*sizeof(*area_points),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    area_crossings=heap_caps_malloc(AREA_FRAME_POINTS*sizeof(*area_crossings),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
#else
    screen_roads=malloc(4096*sizeof(*screen_roads));
    map_pixels=malloc(MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*sizeof(*map_pixels));
    area_points=malloc(AREA_FRAME_POINTS*sizeof(*area_points));
    area_crossings=malloc(AREA_FRAME_POINTS*sizeof(*area_crossings));
#endif
    map_image=(lv_image_dsc_t){.header={.magic=LV_IMAGE_HEADER_MAGIC,.cf=LV_COLOR_FORMAT_RGB565,
        .w=MAP_CACHE_PIXELS,.h=MAP_CACHE_PIXELS,.stride=MAP_CACHE_PIXELS*2},.data_size=MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*2,.data=(const uint8_t *)map_pixels};
    map_tiles_init();
    nav_screen = lv_obj_create(NULL);
#ifdef ESP_PLATFORM
    screen_care_register_driving(nav_screen);
    device_idle_register_map_screen(nav_screen, back);
#endif
    lv_obj_set_style_bg_color(nav_screen, lv_color_hex(0x373b3d), 0);
    lv_obj_remove_flag(nav_screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(nav_screen, draw_map, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_flag(nav_screen,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(nav_screen,toggle_hud,LV_EVENT_CLICKED,NULL);
    marker = lv_obj_create(nav_screen);
    lv_obj_set_size(marker, 14, 14); lv_obj_set_style_radius(marker, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(marker, lv_color_hex(0x90dfff), 0);
    lv_obj_set_style_border_color(marker, lv_color_hex(0xffffff), 0); lv_obj_set_style_border_width(marker, 2, 0);
    lv_obj_remove_flag(marker, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE); lv_obj_add_flag(marker, LV_OBJ_FLAG_HIDDEN);
    map_hud=lv_obj_create(nav_screen);
    lv_obj_remove_style_all(map_hud);lv_obj_set_size(map_hud,466,466);lv_obj_set_pos(map_hud,0,0);
    lv_obj_remove_flag(map_hud,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    demo_label=text(nav_screen,"模拟",&lv_font_montserrat_12,0xffd18e,0,-211);
    lv_obj_set_style_bg_color(demo_label,lv_color_hex(0x35210e),0);
    lv_obj_set_style_bg_opa(demo_label,LV_OPA_COVER,0);lv_obj_set_style_pad_hor(demo_label,4,0);
    lv_obj_set_style_radius(demo_label,5,0);lv_obj_add_flag(demo_label,LV_OBJ_FLAG_HIDDEN);
    navigation_total_plate=lv_obj_create(nav_screen);
    lv_obj_remove_style_all(navigation_total_plate);
    lv_obj_set_size(navigation_total_plate,466,60);lv_obj_align(navigation_total_plate,LV_ALIGN_BOTTOM_MID,0,0);
    lv_obj_remove_flag(navigation_total_plate,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(navigation_total_plate,draw_edge_plate,LV_EVENT_DRAW_MAIN_END,NULL);
    navigation_total=text(navigation_total_plate,"",&lv_font_montserrat_24,0xffffff,0,-2);
    lv_obj_add_flag(navigation_total_plate,LV_OBJ_FLAG_HIDDEN);
    navigation_state=text(nav_screen,"",&lv_font_montserrat_16,0xd5e1e8,0,-68);
    lv_obj_set_style_bg_color(navigation_state,lv_color_hex(0x0c1116),0);
    lv_obj_set_style_bg_opa(navigation_state,LV_OPA_70,0);lv_obj_set_style_pad_all(navigation_state,4,0);
    lv_obj_set_style_radius(navigation_state,8,0);lv_obj_add_flag(navigation_state,LV_OBJ_FLAG_HIDDEN);
    navigation_card=lv_obj_create(nav_screen);lv_obj_set_size(navigation_card,108,116);
    lv_obj_align(navigation_card,LV_ALIGN_CENTER,140,0);lv_obj_set_style_bg_color(navigation_card,lv_color_hex(0x101112),0);
    lv_obj_set_style_bg_opa(navigation_card,LV_OPA_TRANSP,0);lv_obj_set_style_radius(navigation_card,12,0);
    lv_obj_set_style_border_width(navigation_card,0,0);lv_obj_set_style_pad_all(navigation_card,0,0);
    lv_obj_remove_flag(navigation_card,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);lv_obj_add_flag(navigation_card,LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(navigation_card,draw_edge_plate,LV_EVENT_DRAW_MAIN_END,NULL);
    lv_obj_add_event_cb(navigation_card,draw_navigation_arrow,LV_EVENT_DRAW_MAIN_END,NULL);
    navigation_distance=text(navigation_card,"",&lv_font_montserrat_24,0xffffff,0,18);
    navigation_title=text(navigation_card,"",&lv_font_montserrat_12,0xc7d4dd,0,46);
    lv_obj_add_event_cb(navigation_distance,draw_navigation_text_shadow,LV_EVENT_DRAW_MAIN_BEGIN,NULL);
    lv_obj_add_event_cb(navigation_title,draw_navigation_text_shadow,LV_EVENT_DRAW_MAIN_BEGIN,NULL);
    north_badge=lv_obj_create(nav_screen);lv_obj_remove_style_all(north_badge);
    lv_obj_set_size(north_badge,32,44);lv_obj_align(north_badge,LV_ALIGN_CENTER,164,-107);
    lv_obj_remove_flag(north_badge,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_ext_click_area(north_badge,8);
    lv_obj_add_event_cb(north_badge,toggle_street_heading,LV_EVENT_CLICKED,NULL);
    lv_obj_set_style_bg_color(north_badge,lv_color_hex(0x101112),0);
    lv_obj_set_style_bg_opa(north_badge,LV_OPA_90,0);lv_obj_set_style_radius(north_badge,6,0);
    text(north_badge,"N",&lv_font_montserrat_14,0xffffff,0,-11);
    lv_obj_add_event_cb(north_badge,draw_north,LV_EVENT_DRAW_MAIN_END,NULL);
    status_label=map_pill(map_hud,"",&lv_font_montserrat_14,96);
    lv_obj_add_flag(status_label,LV_OBJ_FLAG_HIDDEN);
    home_button=map_toolbar_button("首页",-106,0x151719,back,NULL);
    phone_button=map_toolbar_button("连接",0,0x315064,pair,&phone_caption);
    zoom_button=map_toolbar_button("缩放",106,0x74429a,zoom_map,&map_scale);
    apply_map_style();
    lv_timer_create(update_map, 500, NULL);
    lv_timer_create(map_frame, 50, NULL);
    lv_timer_create(render_work,12,NULL);
    lv_timer_create(radar_frame,RADAR_FRAME_MS,NULL);
#ifdef ESP_PLATFORM
    lv_display_add_event_cb(lv_display_get_default(),map_refresh_stats,LV_EVENT_REFR_START,NULL);
    lv_display_add_event_cb(lv_display_get_default(),map_refresh_stats,LV_EVENT_REFR_READY,NULL);
#endif
}
bool nav_ui_is_open(void){return nav_screen&&lv_screen_active()==nav_screen;}
void nav_ui_open(void)
{
    if(nav_screen){
        map_phone_set_page_open(true);
        map_phone_resume_cached();
        lv_screen_load(nav_screen);apply_map_style();
        auto_phone_link=true;next_phone_attempt=0;maintain_phone_link();
        lv_obj_remove_flag(map_hud,LV_OBJ_FLAG_HIDDEN);
        radar_frame(NULL);
    }
}
