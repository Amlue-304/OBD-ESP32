/* Host LVGL test; compile with the simulator's LVGL library and lv_conf.h. */
#include "lvgl.h"
#include "map_ble.h"
#include "map_tiles.h"
#include "map_scale.h"
#include "map_heading.h"
#include "map_phone.h"
#include "wifi_manager.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>
#include "map_navigation_fixture.h"
static map_ble_state fake_state;
static map_fix fake_fix;
static bool have_fix;
static int stopped;
static bool fake_map_active;
static unsigned fake_revision,visits;
static bool stress_map;
static bool match_scene;
static map_segment match_scene_road={-1024,0,4096,0,2,0};
static bool show_areas;
static map_vertex area_vertices[]={{0,0},{100,0},{100,100},{0,100}};
static uint16_t area_rings[]={4};
static map_polygon area_shapes[]={{.extent=4096,.kind=MAP_AREA_WATER,.ring_count=1,.max_x=100,.max_y=100}};
static map_area_mesh area_mesh={.polygons=area_shapes,.vertices=area_vertices,.rings=area_rings,.polygon_count=1,.vertex_count=4,.ring_count=1};
static map_segment stress_segments[4200];
wifi_status wifi_manager_status(void){return WIFI_ONLINE;}
bool wifi_manager_connect_saved(void){return true;}
void wifi_manager_phone_map(bool active){(void)active;}
static unsigned fake_zoom;
static double stress_span;
bool map_tiles_init(void){return true;}
void map_tiles_set_active(bool value){fake_map_active=value;}
void map_tiles_wake_background(void){map_phone_work_run();}
unsigned map_tiles_width_m(void){return map_scale_width(fake_zoom);}
double map_tiles_span(int32_t latitude_e7){return stress_span?stress_span:map_scale_span(latitude_e7,map_tiles_width_m());}
void map_tiles_cycle_zoom(void){fake_zoom++;if(stress_span)stress_span=stress_span==.25?.5:stress_span==.5?1:.25;}
map_tiles_info map_tiles_status(void){return (map_tiles_info){MAP_TILES_READY,4,4};}
uint32_t map_tiles_revision(void){return fake_revision;}
void map_tiles_visit(map_tile_visitor visitor,void *context){visits++;if(match_scene)visitor(8192,8192,4096,&match_scene_road,1,context);else if(stress_map)visitor(8192,8192,4096,stress_segments,4200,context);}
void map_tiles_visit_areas(map_area_visitor visitor,void *context){if(show_areas)visitor(8192,8192,&area_mesh,context);}
bool map_ble_init(void) { return true; }
bool map_ble_pair(void) { fake_state = MAP_ADVERTISING; return true; }
void map_ble_stop(void) { stopped++; fake_state = MAP_OFF; have_fix = false;map_phone_suspend(); }
void map_ble_reset(void) { fake_state = MAP_OFF; have_fix = false; }
map_ble_state map_ble_status(void) { return fake_state; }
bool map_ble_snapshot(map_fix *out) { *out = fake_fix; if(!out->version)out->received_ms=lv_tick_get(); return have_fix; }
static unsigned active_leases,acquisitions,releases;
bool map_tiles_acquire(map_tile_snapshot *snapshot)
{
    visits++;acquisitions++;active_leases++;
    *snapshot=(map_tile_snapshot){.count=1,.revision=fake_revision,.tiles={{.x=8192,.y=8192,.extent=4096}}};
    if(match_scene){snapshot->tiles[0].segments=&match_scene_road;snapshot->tiles[0].count=1;}
    else if(stress_map){snapshot->tiles[0].segments=stress_segments;snapshot->tiles[0].count=4200;}
    if(show_areas)snapshot->tiles[0].areas=area_mesh;
    return true;
}
void map_tiles_release(map_tile_snapshot *snapshot)
{
    if(snapshot->count){assert(active_leases);active_leases--;releases++;}
    *snapshot=(map_tile_snapshot){0};
}
static bool fake_imu_available;
bool map_imu_read(int64_t now,map_imu_sample *out)
{
    (void)now;
    if(!fake_imu_available)return false;
    *out=(map_imu_sample){.accel_g={0,0,1},.gyro_dps={0,0,-90}};
    return true;
}
void map_imu_stop(void){}
#define MAP_UI_TEST
#include "../main/nav_ui.c"
static void settle_render(void)
{
    for(unsigned i=0;i<10000;i++){render_work(NULL);if(!render_job.active)return;}
    assert(!"render did not finish");
}
static void test_update_map(void){update_map(NULL);settle_render();update_map(NULL);}
static void test_zoom(void){zoom_map(NULL);settle_render();update_map(NULL);}
static void numbered_guide(uint16_t sequence,uint16_t maneuver,uint8_t turn,unsigned meters,int64_t now)
{
    uint16_t route=map_navigation_status(now).route_id;
    uint8_t p[20]={MAP_NAV_MAGIC,7,route&255,route>>8,sequence&255,sequence>>8,MAP_NAV_ACTIVE,turn};
    uint32_t values[]={meters,333,60|((uint32_t)maneuver<<20)};
    for(unsigned i=0;i<3;i++)for(unsigned b=0;b<4;b++)p[8+i*4+b]=values[i]>>(b*8);
    assert(map_navigation_receive(p,sizeof p,now));
}
static void request_theme_value(unsigned value){
    uint8_t probe[]={82,7},command[]={82,8,value};
    assert(map_phone_receive(probe,sizeof probe,lv_tick_get()));
    assert(map_phone_receive(command,sizeof command,lv_tick_get()));
    apply_requested_theme();
}
static void request_theme(void){request_theme_value(theme_index==1?0:1);}
static void test_theme(void){request_theme();settle_render();update_map(NULL);}
static void request_demo(unsigned mode){
    const uint8_t probe[]={82,7};uint8_t command[]={82,12,mode};
    assert(map_phone_receive(probe,sizeof probe,lv_tick_get()));
    assert(map_phone_receive(command,sizeof command,lv_tick_get()));
    map_frame(NULL);
}
static uint16_t frame[466*466];
static void save_map_ui(const char *name)
{
    const char *dir=getenv("OBD_TEST_ARTIFACTS");if(!dir)return;
    char path[1024];snprintf(path,sizeof path,"%s/%s",dir,name);FILE *f=fopen(path,"wb");assert(f);
    fprintf(f,"P6\n466 466\n255\n");
    for(unsigned i=0;i<466*466;i++){uint16_t p=frame[i];unsigned char rgb[]={(p>>11)*255/31,((p>>5)&63)*255/63,(p&31)*255/31};fwrite(rgb,1,3,f);}
    fclose(f);
}
static unsigned flushes;
static uint64_t flushed_pixels;
static lv_indev_data_t touch;
static void read_touch(lv_indev_t *indev,lv_indev_data_t *data){(void)indev;*data=touch;}
static void tap(lv_indev_t *indev,int x,int y)
{
    lv_obj_update_layout(nav_screen);
    touch.point=(lv_point_t){x,y};touch.state=LV_INDEV_STATE_PRESSED;lv_indev_read(indev);
    touch.state=LV_INDEV_STATE_RELEASED;lv_indev_read(indev);
}
static void flush(lv_display_t *d,const lv_area_t *area,uint8_t *pixels)
{
    flushes++;flushed_pixels+=(uint64_t)lv_area_get_width(area)*lv_area_get_height(area);uint16_t *source=(uint16_t *)pixels;
    for(int y=area->y1;y<=area->y2;y++)for(int x=area->x1;x<=area->x2;x++)frame[y*466+x]=*source++;
    lv_display_flush_ready(d);
}
static uint64_t hash_pixels(const uint16_t *pixels)
{
    uint64_t hash=1469598103934665603ULL;
    for(unsigned i=0;i<(pixels==map_pixels?MAP_CACHE_PIXELS*MAP_CACHE_PIXELS:466*466);i++){hash^=pixels[i];hash*=1099511628211ULL;}
    return hash;
}
static void check_button(lv_obj_t *button)
{
    lv_area_t bounds;lv_obj_get_coords(button,&bounds);
    assert(lv_area_get_width(&bounds)>=102&&lv_area_get_height(&bounds)>=56);
    for(unsigned corner=0;corner<4;corner++){
        int dx=(corner&1?bounds.x1:bounds.x2)-233,dy=(corner&2?bounds.y1:bounds.y2)-233;
        assert(dx*dx+dy*dy<=233*233);
    }
}
static bool replay_map_image(FILE *wire, uint32_t *grid)
{
    int64_t now=render_clock()/1000;
    for(;;){
        int low=fgetc(wire);
        if(low==EOF)return false;
        int high=fgetc(wire);
        assert(high!=EOF);
        unsigned length=low+(high<<8);
        uint8_t packet[512];
        assert(length>=2&&length<=sizeof packet&&fread(packet,1,length,wire)==length);
        if(packet[1]==1){
            uint8_t state[32];
            map_phone_status(state,now);
            memcpy(packet+28,state+28,4);
            if(length==40&&grid){
                int32_t ref;
                memcpy(&ref,packet+32,4);
                *grid=map_grid_count(ref,150);
            }
        }
        assert(map_phone_receive(packet,length,now));
        if(packet[1]==3)return true;
    }
}
static void flush_phone_frame(lv_display_t *display, unsigned id)
{
    for(unsigned tick=0;tick<500&&phone_frame_id!=id;tick++)render_work(NULL);
    assert(phone_frame_id==id&&background_valid);
    unsigned before=flushes;
    lv_refr_now(display);
    assert(flushes>before);
}
static int compare_us(const void *a,const void *b)
{
    uint64_t x=*(const uint64_t *)a,y=*(const uint64_t *)b;
    return (x>y)-(x<y);
}
static map_nav_point grid_point(double x,double y,uint32_t grid)
{
    const double pi=3.14159265358979323846;
    return (map_nav_point){lround(atan(sinh(pi*(1-2*y/grid)))*180/pi*1e7),
        lround((x/grid*360-180)*1e7)};
}
static void replay_cached_route(int gx,int gy,uint32_t grid)
{
    map_nav_point points[]={grid_point(gx+.20,gy+.20,grid),grid_point(gx+.80,gy+.20,grid),
        grid_point(gx+.80,gy+.80,grid)};
    uint8_t begin[20]={MAP_NAV_MAGIC,1,1,0,3,0,100,0,0,0,10};
    uint8_t pairs[2][20]={{MAP_NAV_MAGIC,2},{MAP_NAV_MAGIC,2,2}};
    uint8_t end[20]={MAP_NAV_MAGIC,3,1};
    memcpy(pairs[0]+4,points,16);
    memcpy(pairs[1]+4,points+2,8);
    uint32_t checksum=2166136261u;
    for(unsigned i=0;i<24;i++)checksum=(checksum^pairs[i/16][4+i%16])*16777619u;
    for(unsigned i=0;i<4;i++)begin[14+i]=checksum>>(8*i);
    int64_t now=render_clock()/1000;
    assert(map_navigation_receive(begin,20,now));
    assert(map_navigation_receive(pairs[0],20,now));
    assert(map_navigation_receive(pairs[1],20,now));
    assert(map_navigation_receive(end,20,now));
}
static void benchmark_phone_route(lv_display_t *display,const char *tiles_path,const char *preview_path,bool direct)
{
    FILE *tiles=fopen(tiles_path,"rb"),*preview=fopen(preview_path,"rb");
    assert(tiles&&preview);
    direct_tiles_enabled=direct;
    map_phone_set_direct_tiles(direct);
    map_phone_worker_available(true);
    fake_zoom=0;theme_index=0;have_fix=true;fake_state=MAP_CONNECTED;
    fake_fix=(map_fix){.latitude_e7=356812360,.longitude_e7=1397671250,.valid=true,.heading_deg=90};
    reset_map_view();
    map_frame(NULL);
    uint8_t on[]={82,0,1,2},off[]={82,0,0};
    assert(map_phone_receive(on,sizeof on,render_clock()/1000));
    render_work(NULL);
    lv_refr_now(display);
    unsigned network_acquisitions=acquisitions;
    uint64_t start=render_clock();
    assert(replay_map_image(preview,NULL));
    flush_phone_frame(display,150);
    uint64_t preview_us=render_clock()-start,first_detail_us=0,last_packet=0;
    uint32_t grid=0;
    for(unsigned tile=1;tile<=9;tile++){
        assert(replay_map_image(tiles,&grid));
        uint16_t *previous_canvas=map_pixels;
        last_packet=render_clock();
        flush_phone_frame(display,tile);
        if(tile==1)first_detail_us=render_clock()-start;
        if(tile==9)assert((map_pixels==previous_canvas)==direct);
    }
    uint64_t complete=render_clock();
    uint64_t hash=hash_pixels(frame);
    assert(grid&&!!tile_view.pixels[0]==direct);
    assert(!replay_map_image(tiles,NULL)&&!replay_map_image(preview,NULL));
    fclose(tiles);fclose(preview);
    /* Follow the same L-shaped route inside the cached Tokyo grid. Both
     * renderers receive the same pose at each step and flush the full view. */
    double x,y;
    assert(map_vector_world(fake_fix.latitude_e7,fake_fix.longitude_e7,&x,&y));
    int gx=(int)floor(x*grid/MAP_VECTOR_WORLD),gy=(int)floor(y*grid/MAP_VECTOR_WORLD);
    replay_cached_route(gx,gy,grid);
    enum {leg=80,frames=2*leg};
    uint64_t times[frames],total=0;
    motion=(map_motion){0};
    for(unsigned i=0;i<frames;i++){
        double tx=gx+.20+(i<leg?i:leg)*.60/leg;
        double ty=gy+.20+(i<leg?0:i-leg)*.60/leg;
        map_nav_point point=grid_point(tx,ty,grid);
        fake_fix.longitude_e7=point.longitude_e7;
        fake_fix.latitude_e7=point.latitude_e7;
        fake_fix.heading_deg=i<leg?90:180;
        numbered_guide(i+1,i<leg?1:2,i<leg?2:9,1+(leg-i%leg)*50/leg,render_clock()/1000);
        lv_tick_inc(50);
        uint64_t began=render_clock();
        map_frame(NULL);
        render_work(NULL);render_work(NULL);
        assert(background_valid&&!!tile_view.pixels[0]==direct);
        lv_obj_invalidate(nav_screen);
        lv_refr_now(display);
        times[i]=render_clock()-began;
        total+=times[i];
        hash=(hash^hash_pixels(frame))*1099511628211ULL;
    }
    assert(route_front_lines==2&&route_line_tasks);
    assert(acquisitions==network_acquisitions&&!fake_map_active);
    qsort(times,frames,sizeof *times,compare_us);
    printf("TILE_AB {\"path\":\"%s\",\"preview_us\":%llu,\"first_detail_us\":%llu,\"complete_us\":%llu,"
           "\"last_packet_to_full_us\":%llu,\"frames\":%u,\"warm_us\":%llu,\"warm_p95_us\":%llu,\"pixel_hash\":\"%016llx\"}\n",
           direct?"tiles":"mosaic",(unsigned long long)preview_us,(unsigned long long)first_detail_us,
           (unsigned long long)(complete-start),(unsigned long long)(complete-last_packet),frames,
           (unsigned long long)total,(unsigned long long)times[(frames*95+99)/100-1],(unsigned long long)hash);
    back(NULL);
    assert(lv_screen_active()==home_screen&&!tile_view.pixels[0]);
    nav_ui_open();
    fake_state=MAP_CONNECTED;have_fix=true;
    map_frame(NULL);
    for(unsigned tick=0;tick<20;tick++)render_work(NULL);
    assert(background_valid&&phone_frame_id==9&&!!tile_view.pixels[0]==direct);
    assert(acquisitions==network_acquisitions&&!fake_map_active);
    /* Clear from the receive side, then render once before the UI observes
     * the mode transition. The displayed tile pointers remain valid. */
    assert(map_phone_receive(off,sizeof off,render_clock()/1000));
    lv_obj_invalidate(nav_screen);lv_refr_now(display);
    render_work(NULL);
    assert(!tile_view.pixels[0]);
    back(NULL);
    assert(lv_screen_active()==home_screen);
}
int main(int argc,char **argv)
{
    lv_init(); lv_display_t *display=lv_display_create(466,466); static uint8_t buf[466*16*2];
    lv_display_set_buffers(display,buf,NULL,sizeof buf,LV_DISPLAY_RENDER_MODE_PARTIAL); lv_display_set_flush_cb(display,flush);
    lv_indev_t *indev=lv_indev_create();lv_indev_set_type(indev,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(indev,read_touch);
    lv_indev_set_display(indev,display);lv_indev_set_mode(indev,LV_INDEV_MODE_EVENT);
    lv_obj_t *home=lv_screen_active(); nav_ui_init(home);
    update_map(NULL);
    assert(lv_screen_active()==home&&fake_state==MAP_ADVERTISING&&!fake_map_active&&!map_phone_active());
    uint8_t boot_probe[]={82,7},phone_status[32];
    assert(map_phone_receive(boot_probe,sizeof boot_probe,0));
    map_phone_status(phone_status,0);
    assert(phone_status[17]&(MAP_PHONE_MAP_PAGE_CLOSED>>8));
    nav_ui_open(); test_update_map();
    map_phone_status(phone_status,0);
    assert(!(phone_status[17]&(MAP_PHONE_MAP_PAGE_CLOSED>>8)));
    if(argc==4){
        assert(!strcmp(argv[3],"tiles")||!strcmp(argv[3],"mosaic"));
        benchmark_phone_route(display,argv[1],argv[2],!strcmp(argv[3],"tiles"));
        return 0;
    }
    assert(fake_map_active&&lv_obj_has_flag(marker,LV_OBJ_FLAG_HIDDEN)); assert(fake_state==MAP_ADVERTISING);
    assert(!strcmp(lv_label_get_text(status_label),"等待手机连接"));
    lv_refr_now(display);save_map_ui("map-waiting-phone.ppm");unsigned idle_flushes=flushes;
    for(int i=0;i<20;i++){test_update_map();lv_refr_now(display);}
    assert(flushes==idle_flushes); /* Unchanged Coast Neon view submits no drawing. */
    pair(NULL);test_update_map();assert(fake_state==MAP_OFF&&!auto_phone_link);
    next_phone_attempt=0;maintain_phone_link();assert(fake_state==MAP_OFF);
    pair(NULL);test_update_map();assert(fake_state==MAP_ADVERTISING&&auto_phone_link);
    fake_state=MAP_CONNECTED; test_update_map(); assert(!strcmp(lv_label_get_text(status_label),"等待定位"));
    fake_fix=(map_fix){.latitude_e7=356812360,.longitude_e7=1397671250,.heading_deg=UINT16_MAX,.valid=true}; have_fix=true; test_update_map();
    assert(map_has_center&&map_center.latitude_e7==fake_fix.latitude_e7); assert(lv_obj_has_flag(status_label,LV_OBJ_FLAG_HIDDEN));
    assert(!strcmp(lv_label_get_text(map_scale),"缩放 150 m"));
    lv_refr_now(display);save_map_ui("map-live-idle.ppm");
    test_zoom();assert(!strcmp(lv_label_get_text(map_scale),"缩放 400 m"));
    test_zoom();assert(!strcmp(lv_label_get_text(map_scale),"缩放 1000 m"));
    test_zoom();assert(!strcmp(lv_label_get_text(map_scale),"缩放 150 m"));
    lv_obj_update_layout(nav_screen);check_button(home_button);check_button(phone_button);check_button(zoom_button);
    tap(indev,233,233);assert(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN));
    unsigned zoom_before=fake_zoom;
    tap(indev,339,377);assert(!lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN)&&fake_zoom==zoom_before);
    tap(indev,339,377);assert(fake_zoom==zoom_before+1&&!lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN));
    test_zoom();test_zoom(); /* return to the initial range */
    tap(indev,233,64);assert(theme_index==0); /* Round badge is no longer a style button. */
    if(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN))tap(indev,233,233);
    test_theme();assert(theme_index==1&&!lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN));
    tap(indev,233,233);assert(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN));
    unsigned radar_visits=visits;uint64_t bitmap_hash=hash_pixels(map_pixels);
    radar_frame(NULL);lv_refr_now(display);save_map_ui("radar-live-idle.ppm");uint64_t first_frame=hash_pixels(frame);
    lv_point_precise_t first_edge=radar_edge[RADAR_SECTORS];
    lv_mem_monitor_t radar_before,radar_after;lv_mem_monitor(&radar_before);
    unsigned cached_background_builds=radar_background_builds;uint64_t sweep_pixels=0;
    assert(radar_background_pixels==back_pixels);
    for(unsigned i=0;i<150;i++){
        uint64_t before=flushed_pixels;lv_tick_inc(RADAR_FRAME_MS);radar_frame(NULL);lv_refr_now(display);
        sweep_pixels+=flushed_pixels-before;
        if(i%10==0){
            uint64_t partial=hash_pixels(frame);lv_obj_invalidate(nav_screen);lv_refr_now(display);
            assert(hash_pixels(frame)==partial); /* Erase old rays without trails. */
        }
    }
    assert(radar_background_builds==cached_background_builds&&sweep_pixels<150ULL*466*466*3/4);
    printf("Radar sweep: %u average dirty pixels, one retained static background, partial/full pixels identical\n",(unsigned)(sweep_pixels/150));
    lv_tick_inc(1000);radar_frame(NULL);lv_refr_now(display);
    assert(visits==radar_visits&&hash_pixels(map_pixels)==bitmap_hash);
    assert(hash_pixels(frame)!=first_frame);
    assert(radar_edge[RADAR_SECTORS].x!=first_edge.x||radar_edge[RADAR_SECTORS].y!=first_edge.y);
    assert(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN));
    lv_mem_monitor(&radar_after);assert(radar_after.free_size+512>=radar_before.free_size);
    tap(indev,233,233);assert(!lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN));
    test_theme();assert(theme_index==0&&!lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN));
    first_edge=radar_edge[RADAR_SECTORS];lv_tick_inc(1000);radar_frame(NULL);
    assert(!memcmp(&first_edge,&radar_edge[RADAR_SECTORS],sizeof(first_edge)));
    puts("radar: 150 partial-buffer frames, cached bitmap unchanged, touch hide/show and larger targets passed");
    uint16_t *same_pixels=map_pixels,*other_pixels=back_pixels;
    for(unsigned i=0;i<6;i++){
        test_theme();
        assert(theme_index==(i+1)%2&&(local_radar()||background_theme==theme_index)&&(map_pixels==same_pixels||map_pixels==other_pixels));
    }
    unsigned saved_visits=visits;test_update_map();assert(visits==saved_visits);
    for(unsigned skin=0;skin<MAP_THEME_COUNT;skin++){
        request_theme_value(skin);settle_render();update_map(NULL);
        assert(theme_index==skin);
    }
    request_theme_value(0);settle_render();update_map(NULL);saved_visits=visits;
    fake_revision++;test_update_map();assert(visits==saved_visits+1);
    fake_fix.latitude_e7=0; fake_fix.longitude_e7=0; test_update_map();
    assert(map_center.latitude_e7==0&&map_center.longitude_e7==0);assert(lv_obj_has_flag(status_label,LV_OBJ_FLAG_HIDDEN));
    show_areas=true;fake_revision++;test_update_map();
    assert(visible_areas==1&&map_pixels[(MAP_CACHE_PIXELS/2+67)*MAP_CACHE_PIXELS+MAP_CACHE_PIXELS/2+67]==map_theme_palette(0)->water);
    uint64_t vice_water=hash_pixels(map_pixels);unsigned area_visits=visits;
    test_theme();assert(local_radar()&&!render_job.active&&!fake_map_active&&!route_screen);
    assert(visits==area_visits&&hash_pixels(map_pixels)==vice_water);
    test_theme();assert(visible_areas==1);
    have_fix=false; test_update_map(); assert(lv_obj_has_flag(marker,LV_OBJ_FLAG_HIDDEN)&&map_center.latitude_e7==0);
    test_zoom();assert(map_tiles_width_m()==400);
    assert(!strcmp(lv_label_get_text(map_scale),"缩放 400 m"));
    /* Exercise real partial-buffer drawing of a dense map through all three
     * zoom levels. The former path emitted thousands of LVGL line tasks per
     * 16-row stripe; this single-threaded host cannot reproduce device stalls. */
    for(unsigned i=0;i<4200;i++){
        int x=(int)(i%70)-35,y=(int)(i/70)-30;
        stress_segments[i]=(map_segment){x,y,x+4,y+2,(uint8_t)(1+i%3),0};
    }
    stress_map=true;fake_revision++;fake_fix=(map_fix){.heading_deg=90,.valid=true};have_fix=true;
    stress_span=.25;test_update_map();assert(screen_road_count>1000&&screen_road_limit);
    lv_refr_now(display);lv_mem_monitor_t before,after;lv_mem_monitor(&before);
    for(unsigned i=0;i<30;i++){test_zoom();test_theme();lv_refr_now(display);}
    lv_mem_monitor(&after);assert(after.free_size+1024>=before.free_size);
    printf("dense-map 30 zoom/theme redraws passed with a fixed buffer pair; LVGL free=%zu bytes\n",(size_t)after.free_size);
    /* Replay 1 Hz real fixes through the 20 Hz display path. Intermediate
     * frames must move without rerasterizing the map on every frame. */
    fake_zoom=0;stress_span=0;have_fix=true;fake_state=MAP_CONNECTED;
    nav_ui_set_position_mode(MAP_POSITION_FREE); /* Isolate the baseline GPS filter. */
    motion=(map_motion){0};map_has_center=false;
    int64_t began=lv_tick_get();
    fake_fix=(map_fix){.latitude_e7=0,.longitude_e7=0,.heading_deg=90,.received_ms=began,
        .valid=true,.version=2,.heading_cdeg=9000,.speed_cm_s=1000,.accuracy_cm=500,.sequence=10};
    map_frame(NULL);settle_render();unsigned initial_visits=visits,moving_frames=0;
    uint16_t *original_bitmap=map_pixels,*second_bitmap=back_pixels;
    for(unsigned i=1;i<=200;i++){
        lv_tick_inc(50);
        if(i%20==0){fake_fix.longitude_e7=(int32_t)lround(i/20.*10/.011132);
            fake_fix.received_ms=lv_tick_get();fake_fix.sequence++;}
        int old_offset=map_offset_x;map_frame(NULL);settle_render();
        if(old_offset!=map_offset_x)moving_frames++;
        assert(abs(map_offset_x)<=(MAP_CACHE_PIXELS-466)/2);
        assert(abs(map_offset_y)<=(MAP_CACHE_PIXELS-466)/2);
        assert((map_pixels==original_bitmap||map_pixels==second_bitmap)&&display_pose.valid);
        lv_refr_now(display);
    }
    assert(moving_frames>100&&visits-initial_visits<40);
    have_fix=false;double held=display_pose.longitude_e7;map_frame(NULL);
    lv_tick_inc(5000);map_frame(NULL);assert(!display_pose.valid&&display_pose.longitude_e7==held);
    assert(show_last_fix());test_update_map();lv_refr_now(display);
    assert(frame[233*466+233]==0xc69b); /* Last position stays grey, not live. */
    assert(strstr(lv_label_get_text(status_label),"上次位置"));
    lv_tick_inc(30000);map_frame(NULL);assert(show_last_fix()&&display_pose.longitude_e7==held);
    lv_tick_inc(30000);map_frame(NULL);assert(!show_last_fix()&&display_pose.longitude_e7==held);
    fake_fix.received_ms=lv_tick_get();fake_fix.sequence++;have_fix=true;test_update_map();
    assert(display_pose.valid&&!show_last_fix()&&!strstr(lv_label_get_text(status_label),"上次位置"));
    printf("motion: 200 replay frames, %u moving frames, %u map rebuilds; buffer pair reused, no uncovered edges or stale movement\n",moving_frames,visits-initial_visits);
    /* A coherent road with noisy fixes must keep its lateral position and
     * heading without losing inexpensive scrolling or allocating a bitmap. */
    stress_map=false;show_areas=false;match_scene=true;
    nav_ui_set_position_mode(MAP_POSITION_CAR);motion=(map_motion){0};map_has_center=false;
    fake_fix=(map_fix){.latitude_e7=lround(5/.011132),.longitude_e7=0,.heading_deg=90,.received_ms=lv_tick_get(),
        .valid=true,.version=2,.heading_cdeg=9000,.speed_cm_s=1000,.accuracy_cm=500,.sequence=400};
    map_frame(NULL);settle_render();initial_visits=visits;
    unsigned initial_queries=road_match.queries;
    for(unsigned i=1;i<=200;i++){
        lv_tick_inc(50);
        if(i%20==0){
            fake_fix.longitude_e7=lround(i/20.*10/.011132);
            fake_fix.latitude_e7=lround((5+2*sin(i/20.))/.011132);
            fake_fix.received_ms=lv_tick_get();fake_fix.sequence++;
        }
        map_frame(NULL);settle_render();
        if(i>=20){assert(road_match.snapped);assert(fabs(display_pose.latitude_e7*.011132-1.5)<.1);assert(fabs(display_pose.heading_deg-90)<.1);}
        assert((map_pixels==original_bitmap||map_pixels==second_bitmap)&&abs(map_offset_x)<=(MAP_CACHE_PIXELS-466)/2);
        lv_refr_now(display);
    }
    assert(visits-initial_visits<30); /* Includes both match scans and geometry projection. */
    assert(road_match.queries-initial_queries<=11);
    printf("road-lock UI: 200 noisy-GPS replay frames, %u road queries; fixed left offset/tangent and original bitmap passed\n",road_match.queries-initial_queries);
    /* All street skins use the same heading as radar, without rotating
     * their base map or changing the road-snapped position. */
    fake_imu_available=true;
    map_frame(NULL);
    assert(heading_fused&&road_match.snapped&&camera_heading==0);
    lv_tick_inc(100);
    map_frame(NULL);
    assert(fabs(display_pose.heading_deg-90)<.1&&camera_heading==0);
    assert(fabs(display_pose.latitude_e7*.011132-1.5)<.1);
    for(unsigned skin=0;skin<MAP_THEME_COUNT;skin++){
        set_map_theme(skin);
        map_frame(NULL);
        assert(heading_fused&&fabs(display_pose.heading_deg-(road_match.snapped?90:99))<.1);
        assert(camera_heading==(skin==1?990:0));
    }
    set_map_theme(0);
    have_fix=false;
    map_frame(NULL);
    assert(!heading_fused&&!display_pose.valid&&show_last_fix());
    assert(fabs(last_view_pose.heading_deg-99)<.1);
    fake_imu_available=false;
    have_fix=true;
    test_update_map();
    assert(!heading_fused&&display_pose.valid&&fabs(display_pose.heading_deg-90)<.1);
    puts("Shared heading: all live skins, north-up street maps, road lock and stale/GPS fallback passed");

    /* Protection shifts the screen, so custom map/radar/marker drawing must
     * follow exactly the same origin as native labels and touch objects. */
    static uint16_t unshifted[466*466];
    for(unsigned skin=0;skin<2;skin++){
        theme_index=skin;test_update_map();radar_frame(NULL);lv_refr_now(display);memcpy(unshifted,frame,sizeof frame);
        int dx=skin? -2:2,dy=-dx;
        lv_obj_set_pos(nav_screen,dx,dy);lv_obj_update_layout(nav_screen);lv_obj_invalidate(nav_screen);lv_refr_now(display);
        for(int y=30;y<430;y++)for(int x=30;x<430;x++)assert(frame[(y+dy)*466+x+dx]==unshifted[y*466+x]);
        assert((map_pixels==original_bitmap||map_pixels==second_bitmap));
        lv_obj_set_pos(nav_screen,0,0);lv_obj_update_layout(nav_screen);lv_obj_invalidate(nav_screen);lv_refr_now(display);
    }
    puts("pixel shift: native HUD, cached map, radar and position marker move together; original bitmap retained");
    theme_index=0;apply_map_style();test_update_map();
    fake_revision++;update_map(NULL);assert(render_job.active&&active_leases==1);
    uint64_t front_hash=hash_pixels(map_pixels);const uint8_t *front_image=map_image.data;
    map_render_step(&render_job,0,render_clock);assert(map_image.data==front_image&&hash_pixels(map_pixels)==front_hash);
    zoom_map(NULL);assert(render_job.active&&active_leases==1&&map_image.data==front_image);
    assert(hash_pixels(map_pixels)==front_hash); /* Rapid zoom cancels the old job without presenting it. */
    tap(indev,127,377);assert(!fake_map_active&&stopped==1&&fake_state==MAP_CONNECTED&&lv_screen_active()==home);assert(!active_leases&&acquisitions==releases);
    map_phone_status(phone_status,0);assert(phone_status[17]&(MAP_PHONE_MAP_PAGE_CLOSED>>8));
    update_map(NULL);assert(fake_state==MAP_CONNECTED&&!map_phone_active());
    fake_state=MAP_OFF;next_phone_attempt=0;update_map(NULL);
    assert(fake_state==MAP_ADVERTISING&&lv_screen_active()==home);
    puts("Phone link advertises on Home, survives leaving the map, and recovers on Home");
    first_edge=radar_edge[RADAR_SECTORS];lv_tick_inc(1000);radar_frame(NULL);
    assert(!memcmp(&first_edge,&radar_edge[RADAR_SECTORS],sizeof(first_edge)));
    lv_obj_add_flag(map_hud,LV_OBJ_FLAG_HIDDEN);nav_ui_open();assert(!lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN));settle_render();assert(background_width==map_tiles_width_m()&&!active_leases);
    /* Replay actual Swift wire packets through the receiver and native HUD. */
    {
        int64_t now=render_clock()/1000;
        for(size_t i=0;i<sizeof(navigation_fixture);i+=20)assert(map_navigation_receive(navigation_fixture+i,20,now));
        fake_state=MAP_CONNECTED;have_fix=true;theme_index=0;fake_zoom=1;stress_span=0;
        motion=(map_motion){0};map_has_center=false;
        fake_fix=(map_fix){.latitude_e7=350010000,.longitude_e7=1390004500,.heading_deg=UINT16_MAX,.valid=true};
        test_update_map();
        for(unsigned tick=0;tick<20;tick++)render_work(NULL);
        assert(route_front_lines==3);
        route_screen_valid=false;route_screen_builds=route_line_tasks=0;
        lv_obj_invalidate(nav_screen);lv_refr_now(display);
        unsigned submitted=route_line_tasks,naive=(unsigned)(route_front_lines*2*((466+15)/16));
        assert(route_screen_builds==1&&submitted>0&&submitted<naive);
        static uint16_t cached_route_frame[466*466];memcpy(cached_route_frame,frame,sizeof frame);
        lv_obj_invalidate(nav_screen);lv_refr_now(display);
        assert(route_screen_builds==1&&!memcmp(cached_route_frame,frame,sizeof frame));
        printf("Route overlay: one cached projection across stripes, %u line tasks vs %u unfiltered tasks; identical repeat frame passed\n",submitted,naive);
        assert(!lv_obj_has_flag(navigation_card,LV_OBJ_FLAG_HIDDEN));
        assert(!strcmp(lv_label_get_text(navigation_title),"右转")&&navigation_arrow_visible);
        assert(!strcmp(lv_label_get_text(navigation_distance),"99 m"));
        tap(indev,233,233);
        lv_tick_inc(6000);
        update_navigation(false);
        assert(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN)&&!lv_obj_has_flag(navigation_card,LV_OBJ_FLAG_HIDDEN));
        assert(navigation_arrow_visible&&navigation_arrow_held);
        assert(!strcmp(lv_label_get_text(navigation_title),"上次指引"));
        assert(!strcmp(lv_label_get_text(navigation_distance),"99 m"));
        assert(!strcmp(lv_label_get_text(navigation_total),"定位过期 / 指引暂停"));
        assert(!route_visible(displayed_navigation));
        lv_tick_inc(2500);
        update_navigation(false);
        assert(!navigation_arrow_visible&&lv_obj_has_flag(navigation_card,LV_OBJ_FLAG_HIDDEN));
        assert(lv_obj_has_flag(navigation_state,LV_OBJ_FLAG_HIDDEN));
        assert(!lv_obj_has_flag(navigation_total_plate,LV_OBJ_FLAG_HIDDEN));
        have_fix=false;
        lv_tick_inc((uint32_t)(motion.source.received_ms+49000-lv_tick_get()));
        map_frame(NULL);
        assert(show_last_fix()&&!display_pose.valid&&!route_visible(displayed_navigation));
        assert(!strcmp(lv_label_get_text(navigation_state),"上次位置 49 秒前"));
        assert(!strcmp(lv_label_get_text(navigation_total),"定位过期 / 指引暂停"));
        have_fix=true;
        map_frame(NULL);
        assert(display_pose.valid&&route_visible(displayed_navigation));
        assert(!strncmp(lv_label_get_text(navigation_total),"剩余 ",strlen("剩余 ")));
        uint8_t guide[20];memcpy(guide,navigation_fixture+100,sizeof guide);
        guide[1]=6;guide[4]=guide[5]=0;guide[11]=0x80;guide[14]=0x10; /* segment 1, half way */
        test_update_map();lv_refr_now(display);
        assert(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN)&&!lv_obj_has_flag(navigation_card,LV_OBJ_FLAG_HIDDEN));
        const route_line *past=&route_front[0],*future=&route_front[2];
        int past_x=(past->x1+past->x2)/2-87-map_offset_x,past_y=(past->y1+past->y2)/2-87-map_offset_y;
        /* Sample below the navigation card. */
        int future_x=(3*future->x1+future->x2)/4-87-map_offset_x,future_y=(3*future->y1+future->y2)/4-87-map_offset_y;
        double px=past_x-233,py=past_y-233,fx=future_x-233,fy=future_y-233;
        camera_rotate(&px,&py);camera_rotate(&fx,&fy);
        past_x=233+lround(px);past_y=233+lround(py);future_x=233+lround(fx);future_y=233+lround(fy);
        assert(past_x>=0&&past_x<466&&past_y>=0&&past_y<466&&future_x>=0&&future_x<466&&future_y>=0&&future_y<466);
        uint16_t purple=frame[past_y*466+past_x];
        assert(purple==frame[future_y*466+future_x]);
        uint64_t basemap=hash_pixels(map_pixels);
        assert(map_navigation_receive(guide,sizeof guide,now));
        test_update_map();lv_refr_now(display);
        assert(hash_pixels(map_pixels)==basemap);
        assert(frame[past_y*466+past_x]!=purple&&frame[future_y*466+future_x]==purple);
        assert(navigation_arrow_visible&&displayed_navigation.has_cut&&displayed_navigation.cut_segment==1);
        route_line line={0,0,80,80,0,0,4095};double x,y;
        assert(!trim_route_line(&line,displayed_navigation,&x,&y));
        line.segment=1;assert(trim_route_line(&line,displayed_navigation,&x,&y)&&fabs(x-40)<.1&&fabs(y-40)<.1);
        line.end=2047;assert(!trim_route_line(&line,displayed_navigation,&x,&y));
        line.segment=2;assert(trim_route_line(&line,displayed_navigation,&x,&y)&&x==0&&y==0);
        uint8_t approach[20];memcpy(approach,navigation_fixture+100,sizeof approach);
        approach[4]=1;approach[5]=0;approach[6]=MAP_NAV_ACTIVE|MAP_NAV_PAUSED|MAP_NAV_APPROACH;approach[8]=82;
        assert(map_navigation_receive(approach,sizeof approach,now));test_update_map();
        assert(!navigation_arrow_visible&&lv_obj_has_flag(navigation_card,LV_OBJ_FLAG_HIDDEN));
        assert(!strcmp(lv_label_get_text(navigation_state),"等待驶入路线  82 m"));
        lv_tick_inc(6000);update_navigation(false);
        assert(lv_obj_has_flag(navigation_state,LV_OBJ_FLAG_HIDDEN));
        assert(!strcmp(lv_label_get_text(navigation_total),"定位过期 / 指引暂停"));
        guide[4]=2;guide[6]=MAP_NAV_ACTIVE|MAP_NAV_OFF_ROUTE;
        assert(map_navigation_receive(guide,sizeof guide,now));test_update_map();
        assert(!route_visible(displayed_navigation)&&!navigation_arrow_visible);
        assert(!strcmp(lv_label_get_text(navigation_state),"正在更新路线"));
        lv_obj_remove_flag(map_hud,LV_OBJ_FLAG_HIDDEN);
        map_navigation_reset();test_update_map();assert(lv_obj_has_flag(navigation_card,LV_OBJ_FLAG_HIDDEN));
        puts("Navigation UI: independent HUD, GPS-loss status, route trimming and reroute state passed");
    }
    /* Maneuver presentation is independent of controls and bounded to the
     * round display. 600 m is inclusive; 601 m has no turn card. */
    {
        int64_t now=render_clock()/1000;
        for(size_t i=0;i<sizeof(navigation_fixture);i+=20)assert(map_navigation_receive(navigation_fixture+i,20,now));
        have_fix=true;fake_state=MAP_CONNECTED;
        uint8_t guide[20];memcpy(guide,navigation_fixture+100,sizeof guide);
        guide[4]=guide[5]=0;guide[8]=601&255;guide[9]=601>>8;
        assert(map_navigation_receive(guide,sizeof guide,now));test_update_map();
        assert(lv_obj_has_flag(navigation_card,LV_OBJ_FLAG_HIDDEN));
        assert(!lv_obj_has_flag(navigation_total_plate,LV_OBJ_FLAG_HIDDEN));
        assert(!strcmp(lv_label_get_text(navigation_total),"剩余 333 m"));
        lv_obj_update_layout(nav_screen);
        lv_area_t total_bounds;lv_obj_get_coords(navigation_total,&total_bounds);
        lv_area_t controls;lv_obj_get_coords(phone_button,&controls);
        assert(controls.y2<total_bounds.y1);
        assert(total_bounds.y1>410&&total_bounds.y2<466);
        for(unsigned corner=0;corner<4;corner++){
            int dx=(corner&1?total_bounds.x1:total_bounds.x2)-233;
            int dy=(corner&2?total_bounds.y1:total_bounds.y2)-233;
            assert(dx*dx+dy*dy<233*233);
        }
        tap(indev,233,233);
        assert(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN));
        assert(!lv_obj_has_flag(navigation_total_plate,LV_OBJ_FLAG_HIDDEN));
        guide[4]=1;guide[8]=600&255;guide[9]=600>>8;
        assert(map_navigation_receive(guide,sizeof guide,now));test_update_map();
        lv_obj_update_layout(nav_screen);
        assert(navigation_arrow_visible&&!lv_obj_has_flag(navigation_card,LV_OBJ_FLAG_HIDDEN));
        assert(!strcmp(lv_label_get_text(navigation_distance),"600 m"));
        lv_area_t card;lv_obj_get_coords(navigation_card,&card);
        assert((card.x1+card.x2)/2>233&&lv_area_get_width(&card)==96);
        guide[4]=2;guide[7]=1;
        assert(map_navigation_receive(guide,sizeof guide,now));test_update_map();
        lv_obj_update_layout(nav_screen);lv_obj_get_coords(navigation_card,&card);
        assert((card.x1+card.x2)/2<233);
        for(uint8_t turn=0;turn<=12;turn++){
            guide[4]=turn+3;guide[7]=turn;
            assert(map_navigation_receive(guide,sizeof guide,now));test_update_map();
            lv_obj_update_layout(nav_screen);lv_obj_get_coords(navigation_card,&card);
            int side=navigation_side(turn);
            int center=(card.x1+card.x2)/2;
            assert(side<0?center<233:side>0?center>233:abs(center-233)<=1);
            /* Side prompts stay at the rim without an opaque backing plate. */
            assert(side<0?card.x1==0:side>0?card.x2==465:true);
            lv_obj_t *labels[]={navigation_distance,navigation_title};
            for(unsigned label=0;label<2;label++){
                lv_area_t bounds;lv_obj_get_coords(labels[label],&bounds);
                for(unsigned corner=0;corner<4;corner++){
                    int dx=(corner&1?bounds.x1:bounds.x2)-233;
                    int dy=(corner&2?bounds.y1:bounds.y2)-233;
                    assert(dx*dx+dy*dy<233*233);
                    assert(bounds.x1>=card.x1&&bounds.x2<=card.x2&&bounds.y1>=card.y1&&bounds.y2<=card.y2);
                    if(side)assert(bounds.x1>=card.x1+6&&bounds.x2<=card.x2-6);
                }
            }
            lv_refr_now(display);
            if(side){
                int x=side<0?card.x2-2:card.x1+2,y=card.y1+2;
                uint16_t visible=frame[y*466+x];
                lv_obj_add_flag(navigation_card,LV_OBJ_FLAG_HIDDEN);lv_refr_now(display);
                assert(frame[y*466+x]==visible);
                lv_obj_remove_flag(navigation_card,LV_OBJ_FLAG_HIDDEN);lv_refr_now(display);
            }
            if(turn==2)save_map_ui("navigation-turn-transparent.ppm");
            if(turn==7){
                assert(side==1);
                int cx=(card.x1+card.x2)/2,cy=card.y1+52;
                assert(frame[(cy+19)*466+cx-14]==0x873f); /* Right-hand U-turn stem is on the left. */
                save_map_ui("navigation-uturn-right.ppm");
            }
            static uint16_t hud_partial[466*466];memcpy(hud_partial,frame,sizeof frame);
            lv_obj_invalidate(nav_screen);lv_refr_now(display);
            assert(!memcmp(hud_partial,frame,sizeof frame));
        }
        guide[4]=16;guide[8]=601&255;guide[9]=601>>8;
        assert(map_navigation_receive(guide,sizeof guide,now));test_update_map();
        assert(lv_obj_has_flag(navigation_card,LV_OBJ_FLAG_HIDDEN));
        assert(!lv_obj_has_flag(navigation_total_plate,LV_OBJ_FLAG_HIDDEN));
        tap(indev,233,233);
        map_navigation_reset();test_update_map();
        assert(lv_obj_has_flag(navigation_total_plate,LV_OBJ_FLAG_HIDDEN));
        assert(lv_obj_has_flag(status_label,LV_OBJ_FLAG_HIDDEN));
        puts("Navigation layout: 600m threshold, left/right/center, circular bounds and independent controls passed");
    }
    /* Stable maneuver IDs make 100m inclusive and one-shot. Consecutive
     * same-direction turns within 100m must each fire, while manual zoom wins
     * after the current maneuver has fired. Hidden controls are irrelevant. */
    {
        int64_t now=render_clock()/1000;
        for(size_t i=0;i<sizeof(navigation_fixture);i+=20)assert(map_navigation_receive(navigation_fixture+i,20,now));
        fake_state=MAP_CONNECTED;have_fix=true;fake_zoom=1;theme_index=0;
        numbered_guide(0,1,1,101,now);test_update_map();assert(ui_map_width()==400);
        lv_obj_add_flag(map_hud,LV_OBJ_FLAG_HIDDEN);
        numbered_guide(1,1,1,100,now);test_update_map();assert(ui_map_width()==150);
        assert(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN)&&navigation_arrow_visible);
        uint8_t status[32];map_phone_status(status,now);assert(status[4]==150&&status[5]==0);
        test_zoom();assert(ui_map_width()==400);
        numbered_guide(2,1,1,101,now);test_update_map();
        numbered_guide(3,1,1,99,now);test_update_map();assert(ui_map_width()==400);
        test_zoom();assert(ui_map_width()==1000);
        numbered_guide(4,2,1,80,now);test_update_map();assert(ui_map_width()==150);
        test_zoom();assert(ui_map_width()==400);
        numbered_guide(5,3,7,100,now);test_update_map();assert(ui_map_width()==150);
        test_zoom();assert(ui_map_width()==400);
        numbered_guide(6,4,0,50,now);test_update_map();assert(ui_map_width()==400);
        numbered_guide(7,5,10,50,now);test_update_map();assert(ui_map_width()==400);
        numbered_guide(8,6,9,50,now);test_update_map();assert(ui_map_width()==400);
        map_navigation_info nav=map_navigation_status(now);nav.maneuver_id=7;nav.turn=2;nav.next_m=100;
        uint8_t blocked[]={MAP_NAV_PAUSED,MAP_NAV_OFF_ROUTE,MAP_NAV_ARRIVED,MAP_NAV_PAUSED|MAP_NAV_APPROACH};
        for(unsigned i=0;i<sizeof blocked;i++){nav.flags=MAP_NAV_ACTIVE|blocked[i];update_turn_zoom(&nav,true,now);assert(ui_map_width()==400);}
        nav.flags=MAP_NAV_ACTIVE;nav.receiving=true;update_turn_zoom(&nav,true,now);assert(ui_map_width()==400);
        nav.receiving=false;nav.guidance_fresh=false;update_turn_zoom(&nav,true,now);assert(ui_map_width()==400);
        nav.guidance_fresh=true;update_turn_zoom(&nav,false,now);assert(ui_map_width()==400);
        fake_state=MAP_ADVERTISING;update_turn_zoom(&nav,true,now);assert(ui_map_width()==400);
        fake_state=MAP_CONNECTED;update_turn_zoom(&nav,true,now);assert(ui_map_width()==150);
        test_zoom();assert(ui_map_width()==400);
        nav.next_m=180;update_turn_zoom(&nav,true,now);assert(ui_map_width()==400); /* Manual choice cancels restoration. */
        nav.maneuver_id++;nav.next_m=100;fake_zoom=0;update_turn_zoom(&nav,true,now);
        assert(ui_map_width()==150);fake_zoom=1;update_turn_zoom(&nav,true,now);assert(ui_map_width()==400); /* Already-150 is still one shot. */
        nav.route_id++;nav.revision++;nav.next_m=80;update_turn_zoom(&nav,true,now);assert(ui_map_width()==150);
        test_zoom();assert(ui_map_width()==400);
        nav.maneuver_id=0;update_turn_zoom(&nav,true,now);assert(ui_map_width()==400); /* Old guidance stays compatible. */
        unsigned live_width=map_tiles_width_m();
        map_demo_start(0);map_demo_zoom();map_demo_zoom();assert(ui_map_width()==1000);
        map_navigation_info demo=map_demo_navigation(0);demo.next_m=100;demo.turn=1;
        update_turn_zoom(&demo,true,now);assert(ui_map_width()==150&&map_tiles_width_m()==live_width);
        map_demo_stop();
        lv_obj_remove_flag(map_hud,LV_OBJ_FLAG_HIDDEN);map_navigation_reset();test_update_map();
        puts("Turn auto zoom: 101/100m, per-turn IDs, consecutive left turns, right U-turn, manual override, hidden controls, GPS/state guards, reroute and isolated replay passed");
    }
    /* Three seconds after a confirmed passed maneuver, restore the wider
     * view. Use an explicit monotonic clock, with no test sleeps or fake GPS. */
    {
        fake_state=MAP_CONNECTED;release_turn_zoom();fake_zoom=1;
        map_navigation_info nav={.revision=900,.route_id=80,.maneuver_id=1,.active=true,
            .guidance_fresh=true,.flags=MAP_NAV_ACTIVE,.turn=1,.next_m=100};
        lv_obj_add_flag(map_hud,LV_OBJ_FLAG_HIDDEN);
        update_turn_zoom(&nav,true,1000);assert(ui_map_width()==150);
        nav.next_m=180;update_turn_zoom(&nav,true,6000);assert(ui_map_width()==150); /* Same turn is not completion. */
        nav.maneuver_id=2;nav.turn=0;nav.next_m=500;
        update_turn_zoom(&nav,true,6100);update_turn_zoom(&nav,true,9099);assert(ui_map_width()==150);
        update_turn_zoom(&nav,true,9100);assert(ui_map_width()==400&&lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN));
        uint8_t status[32];map_phone_status(status,9100);assert((status[4]|status[5]<<8)==400);
        update_turn_zoom(&nav,true,12000);assert(ui_map_width()==400);
        /* Closely spaced turns retain the original 1000m choice, including a
         * next turn that becomes close during the delayed return window. */
        fake_zoom=2;nav.route_id++;nav.revision++;nav.maneuver_id=10;nav.turn=2;nav.next_m=100;
        update_turn_zoom(&nav,true,20000);assert(ui_map_width()==150);
        nav.maneuver_id=11;nav.next_m=80;update_turn_zoom(&nav,true,20100);assert(ui_map_width()==150);
        nav.maneuver_id=12;nav.next_m=300;update_turn_zoom(&nav,true,21000);
        update_turn_zoom(&nav,true,23998);assert(ui_map_width()==150);
        nav.next_m=80;update_turn_zoom(&nav,true,23999);assert(ui_map_width()==150);
        nav.maneuver_id=13;nav.turn=0;update_turn_zoom(&nav,true,24000);
        update_turn_zoom(&nav,true,26999);assert(ui_map_width()==150);
        update_turn_zoom(&nav,true,27000);assert(ui_map_width()==1000);
        /* GPS loss pauses the return decision rather than allowing a stale
         * deadline to immediately change scale when a fresh fix resumes. */
        fake_zoom=1;nav.route_id++;nav.revision++;nav.maneuver_id=1;nav.turn=7;nav.next_m=100;
        update_turn_zoom(&nav,true,30000);assert(ui_map_width()==150);
        nav.maneuver_id=2;nav.turn=0;nav.next_m=500;update_turn_zoom(&nav,true,31000);
        update_turn_zoom(&nav,false,33999);update_turn_zoom(&nav,false,40000);assert(ui_map_width()==150);
        update_turn_zoom(&nav,true,41000);update_turn_zoom(&nav,true,43999);assert(ui_map_width()==150);
        update_turn_zoom(&nav,true,44000);assert(ui_map_width()==400);
        /* Ending navigation releases only an automatically owned close view. */
        nav.route_id++;nav.revision++;nav.maneuver_id=1;nav.turn=1;nav.next_m=80;
        update_turn_zoom(&nav,true,45000);assert(ui_map_width()==150);
        nav.active=false;update_turn_zoom(&nav,false,45001);assert(ui_map_width()==400);
        /* Exercise the actual manual button during the return delay, with
         * real receiver state so its update callback sees the same maneuver. */
        int64_t now=render_clock()/1000;
        for(size_t i=0;i<sizeof(navigation_fixture);i+=20)assert(map_navigation_receive(navigation_fixture+i,20,now));
        fake_zoom=2;have_fix=true;fake_state=MAP_CONNECTED;
        numbered_guide(0,1,1,100,now);test_update_map();assert(ui_map_width()==150);
        numbered_guide(1,2,0,500,now);test_update_map();assert(turn_zoom.restore_at);
        test_zoom();assert(ui_map_width()==400&&!turn_zoom.return_width&&!turn_zoom.restore_at);
        nav=map_navigation_status(now);update_turn_zoom(&nav,true,now+10000);assert(ui_map_width()==400);
        numbered_guide(2,3,2,80,now);test_update_map();assert(ui_map_width()==150);
        back(NULL);assert(lv_screen_active()==home&&ui_map_width()==400&&!turn_zoom.return_width);
        nav_ui_open();map_navigation_reset();lv_obj_remove_flag(map_hud,LV_OBJ_FLAG_HIDDEN);test_update_map();
        puts("Turn zoom restore: 2999/3000ms, 400/1000m, same-turn jitter, close-turn chain, mid-delay turn, stale GPS recovery, manual cancel, navigation end and HOME passed");
    }
    /* Regression for a retained map at its pan edge: a stationary marker
     * must not force full-screen repaint while the next map is being built. */
    nav_ui_set_position_mode(MAP_POSITION_FREE);fake_zoom=1;stress_map=match_scene=show_areas=false;
    theme_index=0;motion=(map_motion){0};map_has_center=false;
    fake_fix=(map_fix){.latitude_e7=0,.longitude_e7=0,.heading_deg=90,.received_ms=lv_tick_get(),
        .valid=true,.version=2,.heading_cdeg=9000,.speed_cm_s=0,.accuracy_cm=500,.sequence=10000};
    have_fix=true;fake_state=MAP_CONNECTED;test_update_map();
    double wx,wy;map_vector_world(map_center.latitude_e7,map_center.longitude_e7,&wx,&wy);
    wx+=((MAP_CACHE_PIXELS-466)/2+30)*background_span/466;
    fake_fix.longitude_e7=llround((wx/MAP_VECTOR_WORLD*360-180)*1e7);
    fake_fix.sequence++;fake_fix.received_ms=lv_tick_get();motion=(map_motion){0};
    map_frame(NULL);assert(map_offset_x==(MAP_CACHE_PIXELS-466)/2&&marker_offset_x>=29&&marker_offset_x<=31);
    assert(render_job.active);lv_refr_now(display);unsigned edge_flushes=flushes;
    map_frame(NULL);lv_refr_now(display);assert(flushes==edge_flushes);
    fake_fix.longitude_e7+=800;fake_fix.sequence++;fake_fix.received_ms=lv_tick_get();
    map_frame(NULL);lv_tick_inc(200);map_frame(NULL);uint64_t pixels_before=flushed_pixels;
    lv_refr_now(display);uint64_t partial_pixels=flushed_pixels-pixels_before;
    assert(partial_pixels>0&&partial_pixels<466*466/4);
    static uint16_t partial_result[466*466];memcpy(partial_result,frame,sizeof frame);
    lv_obj_invalidate(nav_screen);lv_refr_now(display);assert(!memcmp(partial_result,frame,sizeof frame));
    lv_obj_set_pos(nav_screen,2,-2);lv_obj_update_layout(nav_screen);lv_obj_invalidate(nav_screen);lv_refr_now(display);
    fake_fix.longitude_e7+=800;fake_fix.sequence++;fake_fix.received_ms=lv_tick_get();
    map_frame(NULL);lv_refr_now(display);memcpy(partial_result,frame,sizeof frame);
    lv_obj_invalidate(nav_screen);lv_refr_now(display);assert(!memcmp(partial_result,frame,sizeof frame));
    lv_obj_set_pos(nav_screen,0,0);lv_obj_update_layout(nav_screen);
    cancel_render();assert(!active_leases&&acquisitions==releases);
    printf("Pan-edge regression: unchanged marker submits zero drawing; moving marker updates %u pixels and matches full refresh exactly\n",(unsigned)partial_pixels);
    const uint8_t phone_mode_on[]={MAP_PHONE_MAGIC,0,1},phone_mode_off[]={MAP_PHONE_MAGIC,0,0};
    assert(map_phone_receive(phone_mode_on,sizeof(phone_mode_on),render_clock()/1000));
    update_map(NULL);assert(!strcmp(lv_label_get_text(status_label),"加载手机地图"));
    map_fix previous_fix=fake_fix;
    map_motion previous_motion=motion;
    nav_ui_set_position_mode(MAP_POSITION_CAR);
    motion=(map_motion){0};
    fake_fix=(map_fix){.latitude_e7=350000050,.longitude_e7=1390000050,.heading_deg=80,
        .heading_cdeg=8000,.speed_cm_s=700,.accuracy_cm=800,.received_ms=lv_tick_get(),
        .valid=true,.version=2,.sequence=2500,.road_matched=true,.road_latitude_e7=350000000,
        .road_longitude_e7=1390000050,.road_heading_cdeg=9000};
    unsigned road_visits=visits;
    map_frame(NULL);
    assert(road_match.snapped&&fabs(display_pose.latitude_e7-350000000)<1);
    assert(display_pose.heading_deg==90&&motion.source.latitude_e7==350000050);
    assert(visits==road_visits);
    nav_ui_set_position_mode(MAP_POSITION_FREE);map_frame(NULL);
    assert(!road_match.snapped&&display_pose.latitude_e7>350000040&&display_pose.heading_deg==80);
    nav_ui_set_position_mode(MAP_POSITION_CAR);
    fake_fix.road_matched=false;fake_fix.sequence++;
    map_frame(NULL);
    assert(!road_match.snapped&&display_pose.heading_deg==80);
    fake_fix=previous_fix;motion=previous_motion;
    assert(map_phone_receive(phone_mode_off,sizeof(phone_mode_off),render_clock()/1000));
    /* Phone-prepared bitmap mode must bypass all vector acquisitions, keep
     * pan/route/radar controls working, and restore legacy mode on disable. */
    {
        uint8_t on[]={82,0,1},off[]={82,0,0},s[32];int64_t now=render_clock()/1000;
        assert(map_phone_receive(on,sizeof on,now));render_work(NULL);assert(!fake_map_active&&!render_job.active);
        unsigned leases_before=acquisitions;
        uint16_t *raw=malloc(MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*2);assert(raw);
        for(unsigned i=0;i<MAP_CACHE_PIXELS*MAP_CACHE_PIXELS;i++)raw[i]=(i/640%20<10)?0xe6d9:0x3187;
        uint8_t packed[65536];uLongf n=sizeof packed;assert(compress2(packed,&n,(Bytef *)raw,MAP_CACHE_PIXELS*MAP_CACHE_PIXELS*2,3)==Z_OK);free(raw);
        map_phone_status(s,now);uint8_t p[512]={82,1};
        p[4]=42;memcpy(p+8,&target_center.latitude_e7,4);memcpy(p+12,&target_center.longitude_e7,4);
        p[16]=s[4];p[17]=s[5];p[18]=s[6];memcpy(p+20,&n,4);uint32_t crc=crc32(0,packed,n);memcpy(p+24,&crc,4);memcpy(p+28,s+28,4);
        assert(map_phone_receive(p,32,now));
        for(uint32_t at=0;at<n;){size_t size=n-at;if(size>502)size=502;memset(p,0,10);p[0]=82;p[1]=2;p[2]=42;memcpy(p+6,&at,4);memcpy(p+10,packed+at,size);assert(map_phone_receive(p,size+10,now));at+=size;}
        memset(p,0,6);p[0]=82;p[1]=3;p[2]=42;assert(map_phone_receive(p,6,now));
        for(unsigned i=0;i<200&&!phone_frame_id;i++)render_work(NULL);
        assert(phone_frame_id==42&&background_valid&&acquisitions==leases_before);
        uint64_t before=hash_pixels(map_pixels);lv_refr_now(display);map_frame(NULL);render_work(NULL);
        assert(hash_pixels(map_pixels)==before&&!render_job.active&&acquisitions==leases_before);
        unsigned original_theme=theme_index;uint16_t *retained=map_pixels;uint64_t retained_hash=hash_pixels(map_pixels);
        request_theme();assert(local_radar()&&!phone_style_copy&&map_pixels==retained&&!route_screen);
        for(unsigned tick=0;tick<50;tick++)render_work(NULL);
        assert(hash_pixels(map_pixels)==retained_hash&&!render_job.active&&acquisitions==leases_before);
        request_theme();settle_render();
        assert(theme_index==original_theme&&acquisitions==leases_before&&map_pixels==retained&&hash_pixels(map_pixels)==retained_hash);
        /* A maximum-size route is projected in bounded batches, with no
         * partial polyline exposed between UI timer ticks. */
        begin_route_projection();
        assert(route_copy&&route_work);for(unsigned i=0;i<MAP_NAV_POINTS;i++)route_copy[i]=(map_nav_point){map_center.latitude_e7,map_center.longitude_e7+(int32_t)(i%200)*3};
        route_count=MAP_NAV_POINTS;route_index=1;route_build_lines=route_front_lines=0;route_projecting=true;
        unsigned batches=0;
        while(route_projecting){size_t at=route_index;project_route_batch();assert(route_index-at<=128);if(route_projecting)assert(!route_front_lines);assert(++batches<200);}
        assert(batches>=16&&route_front_lines);
        assert(map_phone_receive(off,sizeof off,now));render_work(NULL);assert(fake_map_active&&!phone_mode_seen);
        cancel_render();puts("Phone bitmap UI: atomic swap, no vector render, pan and legacy fallback passed");
    }
    /* A real phone-map maneuver uses the route beyond the junction as its
     * target bearing; only the 150 m focused view animates. */
    {
        map_navigation_reset();int64_t now=render_clock()/1000;
        for(size_t i=0;i<sizeof(navigation_fixture);i+=20)
            assert(map_navigation_receive(navigation_fixture+i,20,now));
        map_navigation_info before={.active=true,.has_cut=true,.cut_segment=0,.cut_fraction=0,
            .next_m=100,.maneuver_id=1};
        unsigned after=0;assert(route_after_turn_heading(before,&after)&&after>800&&after<1000);
        uint8_t on[]={82,0,1},off[]={82,0,0};
        assert(map_phone_receive(on,sizeof on,now));nav_ui_open();render_work(NULL);
        fake_zoom=0;theme_index=0;fake_state=MAP_CONNECTED;have_fix=true;
        fake_fix=(map_fix){.latitude_e7=350009000,.longitude_e7=1390000000,.heading_deg=0,
            .heading_cdeg=10,.version=2,.speed_cm_s=1200,.accuracy_cm=500,
            .received_ms=lv_tick_get(),.valid=true,.sequence=50100};
        motion=(map_motion){0};map_center=target_center=fake_fix;
        background_valid=background_has_center=true;background_width=150;background_theme=0;
        uint8_t guide[20]={MAP_NAV_MAGIC,7,42,0,1,0,MAP_NAV_ACTIVE|32,2};
        uint32_t values[]={100,333,60|(1u<<20)};
        for(unsigned i=0;i<3;i++)for(unsigned b=0;b<4;b++)guide[8+i*4+b]=values[i]>>(b*8);
        assert(map_navigation_receive(guide,sizeof guide,now));
        map_frame(NULL);assert(live_turn.active&&live_turn.after_valid&&live_turn.after_heading==after);
        assert(camera_heading==0&&!demo_rotated.pixels); /* Fractional GPS drift stays north-up. */
        guide[4]=2;guide[7]=1;values[0]=200;values[1]=333|(1u<<20);values[2]=60|(2u<<20);
        for(unsigned i=0;i<3;i++)for(unsigned b=0;b<4;b++)guide[8+i*4+b]=values[i]>>(b*8);
        assert(map_navigation_receive(guide,sizeof guide,now));
        fake_fix.heading_deg=90;fake_fix.heading_cdeg=9000;fake_fix.sequence++;
        map_frame(NULL);assert(demo_turn.active&&demo_turn.target==after);
        assert(demo_turn_frame.borrowed&&demo_turn_frame.pixels==demo_rotated.pixels);
        bool saw_middle=false;
        for(unsigned i=0;i<18;i++){
            lv_tick_inc(50);fake_fix.received_ms=lv_tick_get();fake_fix.sequence++;
            map_frame(NULL);lv_obj_invalidate(nav_screen);lv_refr_now(display);
            if(camera_heading>0&&camera_heading<after)saw_middle=true;
        }
        assert(saw_middle&&!demo_turn.active&&camera_heading==after&&demo_rotated.valid);
        live_turn.after_heading=450;live_turn.after_valid=true;
        guide[4]=3;values[2]=60|(3u<<20);
        for(unsigned i=0;i<3;i++)for(unsigned b=0;b<4;b++)guide[8+i*4+b]=values[i]>>(b*8);
        assert(map_navigation_receive(guide,sizeof guide,render_clock()/1000));
        map_frame(NULL);assert(demo_turn.active&&demo_turn.target==450);
        for(unsigned i=0;i<18;i++){
            lv_tick_inc(50);fake_fix.received_ms=lv_tick_get();fake_fix.sequence++;
            map_frame(NULL);lv_obj_invalidate(nav_screen);lv_refr_now(display);
        }
        assert(!demo_turn.active&&camera_heading==450&&demo_rotated.valid&&demo_rotated.heading==450);
        assert(map_phone_receive(off,sizeof off,now));render_work(NULL);map_frame(NULL);
        assert(!live_turn.active&&!demo_rotated.pixels&&camera_heading==0);
        map_navigation_reset();puts("Live phone map: route-derived post-turn bearing, animated 150m view and cleanup passed");
    }
    if(argc>=2){
        /* Public Swift-generated tiles through the real UI decode/pan path. */
        map_phone_worker_available(true);
        fake_zoom=0;theme_index=0;
        target_center=(map_fix){.latitude_e7=356812360,.longitude_e7=1397671250,.valid=true};
        fake_fix=target_center;fake_fix.heading_deg=UINT16_MAX;fake_fix.version=2;fake_fix.accuracy_cm=500;fake_fix.received_ms=lv_tick_get();
        have_fix=true;fake_state=MAP_CONNECTED;motion=(map_motion){0};
        uint8_t probe[]={82,7},on[]={82,0,1,2},state[32];
        assert(map_phone_receive(probe,2,0));assert(map_phone_receive(on,4,0));
        render_work(NULL);unsigned before=acquisitions;
        if(argc==3){
            /* Present a real Swift preview first, then require the first detail
             * tile to become visible using this front's own geographic centre. */
            FILE *preview=fopen(argv[2],"rb");assert(preview);
            for(;;){
                int low=fgetc(preview);if(low==EOF)break;int high=fgetc(preview);assert(high!=EOF);
                unsigned length=low+(high<<8);uint8_t packet[512];assert(length<=512&&fread(packet,1,length,preview)==length);
                if(packet[1]==1){map_phone_status(state,0);memcpy(packet+28,state+28,4);}
                assert(map_phone_receive(packet,length,0));
            }
            fclose(preview);
            for(unsigned tick=0;tick<500&&phone_frame_id!=150;tick++)render_work(NULL);
            assert(phone_frame_id==150&&phone_frame_preview&&background_valid);
            assert(abs(map_center.latitude_e7-target_center.latitude_e7)<10000&&abs(map_center.longitude_e7-target_center.longitude_e7)<10000);
        }
        FILE *wire=fopen(argv[1],"rb");assert(wire);
        unsigned committed_tiles=0;
        for(;;){
            int low=fgetc(wire);if(low==EOF)break;int high=fgetc(wire);assert(high!=EOF);
            unsigned length=low+(high<<8);uint8_t packet[512];assert(length<=512&&fread(packet,1,length,wire)==length);
            if(packet[1]==1){map_phone_status(state,0);memcpy(packet+28,state+28,4);}
            assert(map_phone_receive(packet,length,0));
            if(packet[1]==3){
                unsigned ticks=0;
                do{render_work(NULL);map_phone_status(state,0);assert(++ticks<500);}while(state[7]!=0);
                committed_tiles++;
                if(argc==3&&committed_tiles==1){
                    for(unsigned tick=0;tick<500&&phone_frame_id==150;tick++)render_work(NULL);
                    assert(phone_frame_id==1&&!phone_frame_preview&&background_valid);
                    assert(!(state[16]&4)); /* A partial mosaic is not full coverage. */
                }
            }
        }
        fclose(wire);assert(committed_tiles==9);
        for(unsigned tick=0;tick<200&&(phone_frame_id!=9||map_phone_composing());tick++)render_work(NULL);
        assert(phone_frame_id==9&&background_valid&&background_width==150&&background_theme==0&&acquisitions==before);

        /* Tap N on a received phone mosaic, and keep panning while GPS turns. */
        fake_fix.speed_cm_s=500;
        fake_fix.heading_deg=90;fake_fix.heading_cdeg=9000;
        fake_fix.received_ms=lv_tick_get();fake_fix.sequence++;
        map_frame(NULL);
        if(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN))tap(indev,233,233);
        tap(indev,397,126);
        lv_refr_now(display);
        assert(street_heading_up&&camera_heading==900&&demo_turn_frame.valid);
        int previous_offset=map_offset_x;
        for(unsigned tick=0;tick<30;tick++){
            lv_tick_inc(50);
            fake_fix.heading_deg=180;fake_fix.heading_cdeg=18000;
            fake_fix.longitude_e7+=12;fake_fix.received_ms=lv_tick_get();fake_fix.sequence++;
            map_frame(NULL);render_work(NULL);
        }
        lv_refr_now(display);
        assert(camera_heading==1800&&map_offset_x!=previous_offset&&demo_turn_frame.valid);
        assert(phone_frame_id==9&&acquisitions==before);
        tap(indev,397,126);
        assert(!street_heading_up&&camera_heading==0);

        uint16_t *first=map_pixels,*second=back_pixels;
        uint64_t retained_map=hash_pixels(map_pixels);
        request_theme();for(unsigned tick=0;tick<50;tick++)render_work(NULL);
        assert(local_radar()&&!phone_style_copy&&!render_job.active&&!route_screen&&hash_pixels(map_pixels)==retained_map);
        request_theme();for(unsigned tick=0;tick<500&&(phone_style_copy||phone_style_preview);tick++)render_work(NULL);
        assert(background_theme==0&&!phone_style_preview&&acquisitions==before);
        back(NULL);assert(lv_screen_active()==home&&!map_phone_active());
        nav_ui_open();assert(map_phone_active());
        for(unsigned tick=0;tick<200;tick++)render_work(NULL);
        assert(background_valid&&background_width==150&&acquisitions==before);
        assert((map_pixels==first&&back_pixels==second)||(map_pixels==second&&back_pixels==first));
        puts("R2 UI: progressive preview/tiles, N heading-up with live pan, theme return, HOME resume and zero Wi-Fi fetches passed");

        /* Heading-up engine on the same banked phone tiles. */
        assert(nav_ui_set_map_engine(true));
        fake_fix.latitude_e7=356812360;fake_fix.longitude_e7=1397671250;
        fake_fix.speed_cm_s=800;fake_fix.heading_deg=90;fake_fix.heading_cdeg=9000;
        fake_fix.received_ms=lv_tick_get();fake_fix.sequence++;
        map_frame(NULL);
        assert(engine_active&&engine.rendered&&map_engine_covered(&engine));
        assert(display_pose.valid&&!marker_offset_x&&!marker_offset_y&&background_valid&&background_width==150);
        assert(!street_heading_up&&camera_heading==0); /* North-up until N or guidance. */
        unsigned colours=0;uint16_t seen[8];
        for(unsigned i=0;i<MAP_FRAME_SIZE*MAP_FRAME_SIZE&&colours<8;i+=97){
            bool known=false;for(unsigned k=0;k<colours;k++)known|=seen[k]==engine_pixels[i];
            if(!known)seen[colours++]=engine_pixels[i];
        }
        assert(colours>=3); /* Real map content, not a flat fill. */
        unsigned before_flush=flushes;lv_refr_now(display);assert(flushes>before_flush);
        for(unsigned tick=0;tick<20;tick++)render_work(NULL);
        assert(engine.stores>=9&&!engine.store_failures); /* Every banked tile in the 6x6 window. */
        map_frame(NULL); /* New tiles bumped the ring revision: one redraw. */
        unsigned renders=engine_stats.renders;
        map_frame(NULL);assert(engine_stats.renders==renders); /* Same pose and tiles: no redraw. */
        if(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN))tap(indev,233,233);
        tap(indev,397,126);assert(street_heading_up);
        float last=0;
        for(unsigned tick=0;tick<40;tick++){
            lv_tick_inc(50);map_frame(NULL);
            assert(engine_active&&engine_heading>=last-.01f&&engine_heading-last<=3.6f);
            last=engine_heading;
        }
        assert(fabsf(engine_heading-90)<1&&abs((int)camera_heading-900)<=10);
        lv_refr_now(display);
        tap(indev,397,126);assert(!street_heading_up);
        assert(nav_ui_set_map_engine(false));
        map_frame(NULL);
        assert(!engine_active&&camera_heading==0);
        for(unsigned tick=0;tick<300&&!background_valid;tick++)render_work(NULL);
        assert(background_valid&&background_width==150); /* Legacy mosaic takes over again. */
        puts("Map engine UI: banked tiles, real frame, no-op redraw skip, smooth N heading-up and legacy fallback passed");
        map_phone_work_cancel();map_phone_worker_available(false);
    }
    /* Complete fictional replay never writes into the live GPS/route services. */
    {
        map_demo_start(0);
        bool saw_left=false,saw_right=false,saw_far=false,saw_near=false,saw_arrival=false;
        uint32_t first_revision=map_demo_navigation(0).revision;
        for(int64_t now=0;now<=90000;now+=100){
            map_demo_step(now);
            map_navigation_info nav=map_demo_navigation(now);map_fix fix;
            assert(map_demo_fix(&fix)&&map_fix_fresh(&fix,now)&&nav.guidance_fresh);
            assert(nav.cut_segment<4&&nav.cut_fraction<=4095);
            saw_left|=nav.turn==1;saw_right|=nav.turn==2;
            saw_far|=nav.next_m>600;saw_near|=nav.next_m<=600;
            saw_arrival|=(nav.flags&MAP_NAV_ARRIVED)!=0;
        }
        assert(saw_left&&saw_right&&saw_far&&saw_near&&saw_arrival);
        assert(map_demo_navigation(90000).revision>first_revision);
        map_demo_stop();
        map_navigation_reset();back(NULL);nav_ui_open();fake_state=MAP_CONNECTED;test_update_map();
        unsigned live_leases=acquisitions;unsigned original_zoom=ui_map_width(),original_theme=theme_index;
        lv_obj_update_layout(nav_screen);
        tap(indev,73,126);assert(!map_demo_active()); /* Former display button is gone. */
        if(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN))tap(indev,233,233);
        request_demo(1);test_update_map();
        assert(map_demo_active()&&!fake_map_active&&display_pose.valid);
        assert(fake_state==MAP_CONNECTED); /* Phone stays linked to stop playback. */
        assert(!lv_obj_has_flag(demo_label,LV_OBJ_FLAG_HIDDEN));
        for(unsigned i=0;i<200;i++){lv_tick_inc(50);map_frame(NULL);settle_render();}
        assert(acquisitions==live_leases&&!active_leases);
        assert(!map_navigation_status(render_clock()/1000).active);
        assert(navigation_arrow_visible&&navigation_side(navigation_arrow_turn)==-1);
        for(unsigned i=0;i<1200&&map_demo_navigation(lv_tick_get()).maneuver_id==1;i++){
            lv_tick_inc(50);map_frame(NULL);
        }
        assert(map_demo_navigation(lv_tick_get()).maneuver_id==2);
        assert(ui_map_width()==150&&demo_turn.active&&demo_turn_frame.pixels);
        assert(demo_turn_frame.borrowed&&demo_turn_frame.pixels==demo_rotated.pixels);
        bool intermediate=false;
        for(unsigned i=0;i<5;i++){
            lv_tick_inc(50);map_frame(NULL);settle_render();
            if(camera_heading>2700&&camera_heading<3600)intermediate=true;
        }
        unsigned held_heading=camera_heading;
        map_demo_toggle_pause();
        for(unsigned i=0;i<3;i++){lv_tick_inc(50);map_frame(NULL);settle_render();assert(camera_heading==held_heading);}
        map_demo_toggle_pause();
        for(unsigned i=0;i<13;i++){lv_tick_inc(50);map_frame(NULL);settle_render();}
        assert(intermediate&&!demo_turn.active&&!demo_turn_frame.pixels);
        lv_obj_invalidate(nav_screen);lv_refr_now(display);
        assert(camera_heading==2700&&demo_rotated.valid&&demo_rotated.source==map_pixels);
        assert(demo_rotated.pixels[100*MAP_CACHE_PIXELS+100]==
               map_pixels[(MAP_CACHE_PIXELS-1-100)*MAP_CACHE_PIXELS+100]);
        unsigned turns_built=demo_rotation_builds;
        for(unsigned i=0;i<8;i++){lv_obj_invalidate(nav_screen);lv_refr_now(display);}
        assert(demo_rotation_builds==turns_built); /* Scrolling reuses the quarter-turn cache. */
        assert(lv_obj_has_flag(north_badge,LV_OBJ_FLAG_CLICKABLE)&&demo_heading_up);
        tap(indev,397,126);assert(!demo_heading_up&&camera_heading==0&&!demo_rotated.pixels);
        for(unsigned i=0;i<4;i++){lv_tick_inc(50);map_frame(NULL);settle_render();assert(camera_heading==0);}
        tap(indev,397,126);assert(demo_heading_up);
        for(unsigned i=0;i<3;i++){lv_tick_inc(50);map_frame(NULL);settle_render();}
        assert(camera_heading>0);
        tap(indev,233,377);assert(map_demo_paused());
        tap(indev,397,126);assert(!demo_heading_up&&camera_heading==0);
        unsigned paused_quadrant=((unsigned)lround(display_pose.heading_deg/90.)%4)*900;
        tap(indev,397,126);assert(demo_heading_up&&camera_heading==paused_quadrant);
        lv_tick_inc(50);map_frame(NULL);settle_render();
        double lat=display_pose.latitude_e7,lon=display_pose.longitude_e7;
        for(unsigned i=0;i<20;i++){lv_tick_inc(50);map_frame(NULL);settle_render();}
        assert(fabs(display_pose.latitude_e7-lat)<1&&fabs(display_pose.longitude_e7-lon)<1);
        tap(indev,233,377);assert(!map_demo_paused());
        tap(indev,233,233);
        assert(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN)&&!lv_obj_has_flag(demo_label,LV_OBJ_FLAG_HIDDEN));
        assert(!lv_obj_has_flag(navigation_total_plate,LV_OBJ_FLAG_HIDDEN));
        tap(indev,233,233);test_zoom();test_theme();
        assert(acquisitions==live_leases&&map_demo_active());
        request_demo(0);test_update_map();
        assert(!map_demo_active()&&ui_map_width()==original_zoom&&theme_index==original_theme);
        assert(!demo_rotated.pixels&&!demo_turn_frame.pixels&&camera_heading==0);
        assert(lv_obj_has_flag(demo_label,LV_OBJ_FLAG_HIDDEN));
        request_demo(1);test_update_map();back(NULL);
        assert(!map_demo_active()&&lv_screen_active()==home&&!active_leases);
        puts("On-device replay: full cycle, arrival, 600m threshold, offline rendering, pause, hide, zoom, skin and HOME cleanup passed");
    }
    /* Local radar keeps GPS/guidance and a nearby forward fragment but never
     * acquires, recolours, rotates, decodes or downloads basemap pixels. */
    {
        map_navigation_reset();theme_index=0;apply_map_style();nav_ui_open();test_update_map();
        fake_state=MAP_CONNECTED;request_demo(1);test_update_map();
        request_theme();assert(local_radar()&&map_demo_active());
        unsigned leases=acquisitions,queries=visits;
        uint64_t unchanged=hash_pixels(map_pixels);
        for(unsigned i=0;i<200;i++){
            lv_tick_inc(50);map_frame(NULL);radar_frame(NULL);render_work(NULL);lv_refr_now(display);
            if(i%20==0){uint64_t partial=hash_pixels(frame);lv_obj_invalidate(nav_screen);lv_refr_now(display);assert(hash_pixels(frame)==partial);}
            assert(!render_job.active&&!route_screen&&!fake_map_active);
            assert(acquisitions==leases&&visits==queries);
            assert(radar_view.count<=MAP_RADAR_LINES);
            for(unsigned k=0;k<radar_view.count;k++){
                map_radar_line l=radar_view.lines[k];
                assert(hypot(l.x1,l.y1)<=196.1&&hypot(l.x2,l.y2)<=196.1);
            }
        }
        assert(hash_pixels(map_pixels)==unchanged&&radar_view.target_valid&&radar_view.count>0);
        assert(navigation_arrow_visible&&navigation_side(navigation_arrow_turn)==-1);
        tap(indev,233,233);assert(lv_obj_has_flag(map_hud,LV_OBJ_FLAG_HIDDEN));
        assert(!lv_obj_has_flag(navigation_card,LV_OBJ_FLAG_HIDDEN));
        request_theme();settle_render();assert(!local_radar()&&background_valid&&background_theme==0);
        back(NULL);assert(!map_demo_active()&&!route_screen);
        puts("Local radar: 200 replay/sweep frames, nearby route, turn HUD, skin return, zero map work/transport and HOME cleanup passed");
    }
    /* Coast Neon deliberately stays north-up. A changing course rotates only
     * the small car marker; the map pixels and source/cache work stay fixed. */
    {
        map_navigation_reset();const uint8_t stop_phone_map[]={82,0,0};
        assert(map_phone_receive(stop_phone_map,sizeof stop_phone_map,render_clock()/1000));
        theme_index=0;nav_ui_open();apply_map_style();
        nav_ui_set_position_mode(MAP_POSITION_FREE);motion=(map_motion){0};
        fake_state=MAP_CONNECTED;have_fix=true;fake_zoom=1;stress_span=0;
        stress_map=match_scene=show_areas=false;
        fake_fix=(map_fix){.latitude_e7=0,.longitude_e7=0,.heading_deg=0,.heading_cdeg=0,
            .received_ms=lv_tick_get(),.valid=true,.version=2,.speed_cm_s=UINT16_MAX,.accuracy_cm=500,.sequence=40000};
        test_update_map();lv_obj_add_flag(map_hud,LV_OBJ_FLAG_HIDDEN);
        for(unsigned i=0;i<MAP_CACHE_PIXELS*MAP_CACHE_PIXELS;i++)map_pixels[i]=0x3186;
        for(int y=308;y<=332;y++)for(int x=368;x<=392;x++)map_pixels[y*MAP_CACHE_PIXELS+x]=0x07ff;
        for(int y=248;y<=272;y++)for(int x=308;x<=332;x++)map_pixels[y*MAP_CACHE_PIXELS+x]=0xfbe0;
        lv_obj_invalidate(nav_screen);lv_refr_now(display);
        uint64_t original=hash_pixels(map_pixels);uint16_t *first=map_pixels,*second=back_pixels;
        unsigned leases=acquisitions;uint64_t maximum_dirty=0;
        for(unsigned angle=0;angle<360;angle+=90){
            for(unsigned tick=0;tick<20;tick++){
                lv_tick_inc(50);fake_fix.heading_deg=angle;fake_fix.heading_cdeg=angle*100;
                fake_fix.sequence++;fake_fix.received_ms=lv_tick_get();
                uint64_t before=flushed_pixels;map_frame(NULL);lv_refr_now(display);
                uint64_t dirty=flushed_pixels-before;if(dirty>maximum_dirty)maximum_dirty=dirty;
                assert(camera_heading==0&&map_pixels==first&&back_pixels==second);
                assert(hash_pixels(map_pixels)==original&&acquisitions==leases&&!render_job.active);
                assert(frame[233*466+293]==0x07ff&&frame[173*466+233]==0xfbe0);
                assert(dirty<466*466/10); /* Heading-only updates cannot repaint the whole map. */
            }
            if(angle==90)assert(frame[233*466+246]!=0x3186&&frame[219*466+233]==0x3186);
        }
        assert(maximum_dirty>0);
        printf("North-up Coast Neon: 80 heading frames, rotating marker and dirty area <= %u px passed\n",(unsigned)maximum_dirty);

        /* Reproduce street browsing at 400 m, with no active route. */
        for(unsigned tick=0;tick<30;tick++){
            lv_tick_inc(50);
            fake_fix.heading_deg=90;fake_fix.heading_cdeg=9000;
            fake_fix.sequence++;fake_fix.received_ms=lv_tick_get();
            map_frame(NULL);
        }
        assert(ui_map_width()==400&&!displayed_navigation.active);
        lv_obj_update_layout(nav_screen);
        tap(indev,397,126);lv_refr_now(display);
        assert(street_heading_up&&camera_heading==900&&demo_turn_frame.valid&&!live_turn.active);
        assert(frame[173*466+233]==0x07ff&&frame[233*466+173]==0xfbe0);
        float ax=293,ay=233,bx=233,by=173;
        rotate_route_line(&ax,&ay,&bx,&by);
        assert(fabsf(ax-233)<.01f&&fabsf(ay-173)<.01f&&fabsf(bx-173)<.01f&&fabsf(by-233)<.01f);

        int cached_x=demo_turn_frame.offset_x;
        map_offset_x+=10;
        lv_obj_invalidate(nav_screen);lv_refr_now(display);
        assert(demo_turn_frame.offset_x==cached_x&&frame[183*466+233]==0x07ff);
        for(unsigned tick=0;tick<30;tick++){
            lv_tick_inc(50);
            fake_fix.heading_deg=180;fake_fix.heading_cdeg=18000;
            fake_fix.sequence++;fake_fix.received_ms=lv_tick_get();
            map_frame(NULL);
        }
        assert(camera_heading==1800);
        have_fix=false;map_frame(NULL);
        assert(!display_pose.valid&&camera_heading==1800);
        tap(indev,397,126);lv_refr_now(display);
        assert(!street_heading_up&&!demo_turn_frame.pixels&&camera_heading==0);
        assert(frame[233*466+293]==0x07ff&&frame[173*466+233]==0xfbe0);
        assert(hash_pixels(map_pixels)==original);
        back(NULL);assert(!route_screen);
        puts("Street heading-up: N touch, 400 m without a route, pan reuse and stale GPS hold passed");
    }
    puts("map UI state checks passed");
}
