/* Render the actual native UI with the existing mocked board boundaries. */
#define main device_regression_main
#include "device_services_test.c"
#undef main
#include "../main/clock_sync.c"
#include "dashboard_ui.h"
#include "pixel_home.h"
#include "pixel_mini_car.h"
#include "pixel_backgrounds.h"
#include "accel_ui.h"
#include <stdlib.h>
static unsigned clicks,swipe_page_index,swipes;
static void swiped(lv_event_t *e){int step=dashboard_swipe_step(e);if(step){swipe_page_index=(swipe_page_index+7+step)%7;swipes++;}}
static lv_indev_data_t pointer;
static void read_pointer(lv_indev_t*i,lv_indev_data_t*d){(void)i;*d=pointer;}
static void drag(lv_indev_t*i,int x,int y,int dx,int dy){
 pointer=(lv_indev_data_t){.point={x,y},.state=LV_INDEV_STATE_PRESSED};lv_indev_read(i);
 for(int n=1;n<=6;n++){pointer.point=(lv_point_t){x+dx*n/6,y+dy*n/6};lv_tick_inc(20);lv_indev_read(i);}
 pointer.state=LV_INDEV_STATE_RELEASED;lv_indev_read(i);
}
static void clicked(lv_event_t *e){(void)e;clicks++;}
enum { BOB_PERIOD_TEST = 420, BOB_UP_TEST = 120 };  /* pixel_home.c body bounce */
static unsigned last_background=99;
static void report_background(unsigned i){last_background=i;}
static uint16_t pixels[466*466];
static unsigned rendered_stripes;
static uint64_t rendered_pixels;
static void capture(lv_display_t*d,const lv_area_t*a,uint8_t*p){rendered_stripes++;rendered_pixels+=(uint64_t)lv_area_get_width(a)*lv_area_get_height(a);uint16_t*q=(uint16_t*)p;for(int y=a->y1;y<=a->y2;y++)for(int x=a->x1;x<=a->x2;x++)pixels[y*466+x]=*q++;lv_display_flush_ready(d);}
static void save_ui(const char *path){lv_obj_invalidate(lv_screen_active());lv_refr_now(NULL);const char *dir=getenv("OBD_TEST_ARTIFACTS");if(!dir)return;char output[1024];const char *name=strrchr(path,'/');snprintf(output,sizeof(output),"%s/%s",dir,name?name+1:path);FILE*f=fopen(output,"wb");assert(f);fprintf(f,"P6\n466 466\n255\n");for(int y=0;y<466;y++)for(int x=0;x<466;x++){uint16_t c=pixels[y*466+x];unsigned char b[3]={(c>>11)*255/31,((c>>5)&63)*255/63,(c&31)*255/31};if((x-233)*(x-233)+(y-233)*(y-233)>233*233)memset(b,0,3);fwrite(b,1,3,f);}fclose(f);}
static void check_buttons(lv_obj_t*s){lv_obj_update_layout(s);for(unsigned i=0;i<lv_obj_get_child_count(s);i++){lv_obj_t*o=lv_obj_get_child(s,i);if(!lv_obj_check_type(o,&lv_button_class))continue;lv_area_t a;lv_obj_get_coords(o,&a);for(int x=a.x1;x<=a.x2;x+=a.x2-a.x1)for(int y=a.y1;y<=a.y2;y+=a.y2-a.y1)assert((x-233)*(x-233)+(y-233)*(y-233)<233*233);lv_obj_send_event(o,LV_EVENT_CLICKED,NULL);}}
static void frames(unsigned count){for(unsigned i=0;i<count;i++){lv_tick_inc(30);lv_timer_handler();}}
static dashboard_arc_motion *active_motion;
static int32_t settle_frames(lv_obj_t *arc, int32_t *peak)
{
    int32_t frames_used = 0;
    *peak = lv_arc_get_value(arc);
    while (!lv_timer_get_paused(active_motion->timer) && frames_used < 200) {
        lv_tick_inc(20);lv_timer_handler();frames_used++;
        if (lv_arc_get_value(arc) > *peak) *peak = lv_arc_get_value(arc);
    }
    return frames_used;
}
static void check_arc_motion(lv_obj_t *arc, lv_obj_t *band)
{
    dashboard_arc_motion motion;
    dashboard_arc_init(&motion, arc, band);active_motion = &motion;
    assert(motion.timer && lv_arc_get_max_value(arc) == DASHBOARD_ARC_RANGE);
    /* Readings map by proportion onto one fine scale. */
    dashboard_arc_update(&motion, 7000, 3500, true);
    int32_t peak, previous = lv_arc_get_value(arc);
    for (int frame = 0; frame < 6; frame++) {
        lv_tick_inc(20);lv_timer_handler();
        int32_t v = lv_arc_get_value(arc);
        assert(v >= previous && lv_arc_get_value(band) == v);
        previous = v;
    }
    assert(previous > 0 && previous < 1350);
    int32_t used = settle_frames(arc, &peak);
    assert(lv_arc_get_value(arc) == 1350 && peak <= 1350 && used < 40 && lv_timer_get_paused(motion.timer));
    /* A new reading mid-motion keeps moving without stopping (no stop-start). */
    dashboard_arc_update(&motion, 7000, 7000, true);
    for (int i = 0; i < 4; i++) { lv_tick_inc(20);lv_timer_handler(); }
    int32_t before = lv_arc_get_value(arc);
    dashboard_arc_update(&motion, 7000, 6000, true);
    lv_tick_inc(20);lv_timer_handler();
    assert(lv_arc_get_value(arc) > before);
    settle_frames(arc, &peak);
    assert(abs(lv_arc_get_value(arc) - 6000 * 2700 / 7000) <= 1 && peak <= 2700);
    /* Fractional units (voltage) move smoothly instead of by whole volts. */
    dashboard_arc_update(&motion, 16, 12.6, true);settle_frames(arc, &peak);
    assert(abs(lv_arc_get_value(arc) - 2126) <= 1);
    dashboard_arc_update(&motion, 16, 12.9, true);settle_frames(arc, &peak);
    assert(abs(lv_arc_get_value(arc) - 2177) <= 1);
    /* Lost data glides to zero. */
    dashboard_arc_update(&motion, 16, 0, false);
    lv_tick_inc(20);lv_timer_handler();assert(lv_arc_get_value(arc) > 0);
    settle_frames(arc, &peak);assert(lv_arc_get_value(arc) == 0);
    /* Opening sweep: rises to full scale, holds, then lands on the latest reading. */
    dashboard_arc_sweep(&motion);
    assert(lv_arc_get_value(arc) == 0);
    int32_t last = 0; bool rose = true;
    for (unsigned t = 20; t < 620; t += 20) { lv_tick_inc(20);lv_timer_handler(); rose = rose && lv_arc_get_value(arc) >= last; last = lv_arc_get_value(arc); }
    assert(rose && last > 2500);
    lv_tick_inc(60);lv_timer_handler();assert(lv_arc_get_value(arc) == 2700);
    dashboard_arc_update(&motion, 7000, 1400, true);
    assert(lv_arc_get_value(arc) == 2700); /* Readings wait for the sweep. */
    for (int i = 0; i < 40; i++) { lv_tick_inc(20);lv_timer_handler(); }
    assert(lv_arc_get_value(arc) == 540 && lv_timer_get_paused(motion.timer) && !motion.sweeping);
    lv_timer_delete(motion.timer);
}
static void check_pages(dashboard_view *v)
{
    lv_obj_update_layout(v->screen);
    assert(lv_obj_get_width(v->dots[0]) > lv_obj_get_width(v->dots[1]));
    dashboard_show_page(v, 1, 7, 1);
    assert(lv_obj_get_style_translate_x(v->content, 0) > 0 && lv_obj_get_style_text_opa(v->content, 0) == 0);
    frames(12);lv_obj_update_layout(v->screen);
    assert(lv_obj_get_style_translate_x(v->content, 0) == 0 && lv_obj_get_style_text_opa(v->content, 0) == LV_OPA_COVER);
    assert(lv_obj_get_width(v->dots[1]) > lv_obj_get_width(v->dots[0]));
    lv_area_t first, last;lv_obj_get_coords(v->dots[0], &first);lv_obj_get_coords(v->dots[6], &last);
    lv_area_t screen;lv_obj_get_coords(v->screen, &screen);
    assert(abs((first.x1 - screen.x1) + (last.x2 - screen.x1) - 465) <= 1); /* Centred row. */
    dashboard_show_page(v, 0, 7, -1);
    assert(lv_obj_get_style_translate_x(v->content, 0) < 0);
    frames(12);
    dashboard_peak_marker(v, 7000, 7000, true);lv_obj_update_layout(v->screen);
    lv_area_t dot;lv_obj_get_coords(v->peak_dot, &dot);
    int cx = (dot.x1 + dot.x2) / 2, cy = (dot.y1 + dot.y2) / 2;
    assert(cx > 233 + 130 && cy > 233 + 130); /* Arc end, lower right. */
    dashboard_peak_marker(v, 7000, 0, false);assert(lv_obj_has_flag(v->peak_dot, LV_OBJ_FLAG_HIDDEN));
}
static lv_obj_t *label_with(lv_obj_t *parent,const char *wanted)
{
    for(unsigned i=0;i<lv_obj_get_child_count(parent);i++){
        lv_obj_t *o=lv_obj_get_child(parent,i);
        if(lv_obj_check_type(o,&lv_label_class)&&!lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN)&&!strcmp(lv_label_get_text(o),wanted))return o;
    }
    return NULL;
}
static void check_accel(void)
{
    unsigned base=clicks;
    lv_obj_t *a=accel_ui_create(clicked,clicked);lv_screen_load(a);lv_obj_update_layout(a);
    lv_obj_t *panel=NULL;
    for(unsigned i=0;i<lv_obj_get_child_count(a);i++){lv_obj_t*o=lv_obj_get_child(a,i);if(lv_obj_get_width(o)==466)panel=o;}
    assert(panel&&lv_obj_has_flag(panel,LV_OBJ_FLAG_HIDDEN)&&!accel_ui_records_visible());
    accel_ui_model m={.link=ACCEL_LINK_CONNECTING};
    accel_ui_update(&m);assert(label_with(a,"正在连接 OBD")&&label_with(a,"--.--")&&label_with(a,"-- km/h"));
    m=(accel_ui_model){.link=ACCEL_LINK_LIVE,.state=ACCEL_READY,.rate_x10=145,.best_ms=6820};
    accel_ui_update(&m);frames(30);
    assert(label_with(a,"准备就绪  起步即计时")&&label_with(a,"0.00")&&label_with(a,"最佳 6.82 s    14.5 Hz"));
    save_ui("/tmp/mini-accel-ready.ppm");
    m.state=ACCEL_RUNNING;m.kmh=63;m.shown_ms=3418;accel_ui_update(&m);frames(30);
    assert(label_with(a,"计时中")&&label_with(a,"3.41")&&label_with(a,"63 km/h"));
    save_ui("/tmp/mini-accel-running.ppm");
    m.state=ACCEL_DONE;m.outcome=ACCEL_OK;m.kmh=104;m.shown_ms=6541;m.rank=1;m.best_ms=6541;
    accel_ui_update(&m);frames(30);assert(label_with(a,"新纪录")&&label_with(a,"6.54"));
    save_ui("/tmp/mini-accel-record.ppm");
    m.rank=4;accel_ui_update(&m);assert(label_with(a,"第 4 名"));
    m.rank=0;accel_ui_update(&m);assert(label_with(a,"未进前十"));
    m.outcome=ACCEL_COARSE;accel_ui_update(&m);assert(label_with(a,"采样间隔过大  不计成绩")&&label_with(a,"--.--"));
    m.state=ACCEL_ABORTED;m.outcome=ACCEL_LIFTED;m.kmh=58;accel_ui_update(&m);
    assert(label_with(a,"中途松油门  已作废")&&label_with(a,"--.--"));
    save_ui("/tmp/mini-accel-lifted.ppm");
    /* Unchanged readings redraw nothing. */
    lv_refr_now(NULL);{unsigned b=rendered_stripes;accel_ui_update(&m);lv_refr_now(NULL);assert(rendered_stripes==b);}
    /* Keys: list first, Home second; both inside the round edge. */
    check_buttons(a);assert(clicks==base+1&&accel_ui_records_visible());
    accel_records r={0};
    accel_record runs[]={{7120,1765190000,132,110},{6541,1765197000,145,95},{0,0,0,0},{8030,0,88,160}};
    runs[2]=(accel_record){6890,1765193600,140,120};
    for(unsigned i=0;i<4;i++)accel_records_insert(&r,runs[i]);
    accel_ui_records(&r);
    assert(label_with(panel,"6.54 s")&&label_with(panel,"8.03 s")&&label_with(panel,"4")&&!label_with(panel,"5"));
    assert(label_with(panel,"12-08 12:30")&&label_with(panel,"--"));
    save_ui("/tmp/mini-accel-records.ppm");
    lv_obj_t *clear=NULL,*back=NULL;
    for(unsigned i=0;i<lv_obj_get_child_count(panel);i++){lv_obj_t*o=lv_obj_get_child(panel,i);
        if(!lv_obj_check_type(o,&lv_button_class))continue;if(!clear)clear=o;else back=o;}
    assert(clear&&back);
    /* Clearing takes a second tap; the prompt lapses after three seconds. */
    lv_obj_send_event(clear,LV_EVENT_CLICKED,NULL);assert(clicks==base+1&&label_with(clear,"确认"));
    for(int i=0;i<35;i++){lv_tick_inc(100);lv_timer_handler();}
    assert(label_with(clear,"清空"));
    lv_obj_send_event(clear,LV_EVENT_CLICKED,NULL);lv_obj_send_event(clear,LV_EVENT_CLICKED,NULL);
    assert(clicks==base+2&&label_with(clear,"清空"));
    accel_ui_records(&(accel_records){0});assert(label_with(panel,"还没有成绩\n停车后全油门起步即可自动计时"));
    save_ui("/tmp/mini-accel-empty.ppm");
    check_buttons(panel);assert(!accel_ui_records_visible());
    puts("0-100 timer screen: states, record list and two-tap clear passed");
}
int main(void){assert(device_regression_main()==0);power_notice_hide(NULL);lv_display_set_flush_cb(lv_display_get_default(),capture);
 lv_obj_t *boot=lv_obj_create(NULL);boot_ui_create(boot);lv_screen_load(boot);save_ui("/tmp/mini-boot-native.ppm");
 unsigned black=0;for(unsigned i=0;i<466*466;i++)if(pixels[i]==0)black++;
 assert(black>466*466*95/100);assert(pixels[100*466+233]==0);
 cs=CX_SCANNING;ms=MAP_OFF;ws=WIFI_OFF;saved[0]=35;saved[1]=0;
 lv_indev_t *input=lv_indev_create();lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(input,read_pointer);lv_indev_set_display(input,lv_display_get_default());lv_indev_set_mode(input,LV_INDEV_MODE_EVENT);
 lv_obj_t*h=home_ui_create(clicked,clicked,clicked,clicked);device_services_init(h);
 device_services_home_page_changed(home_ui_pixel_visible());
 lv_screen_load(h);update_home();lv_obj_update_layout(h);
 lv_obj_t *menu=lv_obj_get_child(h,1);
 assert(!home_ui_pixel_visible()&&!lv_obj_has_flag(menu,LV_OBJ_FLAG_HIDDEN));
 assert(!lv_obj_has_flag(power_label,LV_OBJ_FLAG_HIDDEN));
 drag(input,310,200,-160,0);assert(home_ui_pixel_visible()&&clicks==0);
 uint8_t time_packet[CLOCK_SYNC_PACKET_BYTES]={82,CLOCK_SYNC_COMMAND,1,0,0,0,0,0x1c,0x02,0};
 uint32_t epoch=1577836800U;for(int i=0;i<4;i++)time_packet[3+i]=(uint8_t)(epoch>>(8*i));
 for(int i=0;i<9;i++)time_packet[9]^=time_packet[i];
 assert(clock_sync_receive_at(time_packet,sizeof time_packet,fake_ms));
 pixel_home_tick(fake_ms);
 int64_t anim_start=fake_ms;
 assert(home_ui_pixel_visible());
 assert(lv_obj_has_flag(power_label,LV_OBJ_FLAG_HIDDEN)&&
        lv_obj_has_flag(wifi_label,LV_OBJ_FLAG_HIDDEN)&&
        lv_obj_has_flag(bt_label,LV_OBJ_FLAG_HIDDEN));
 save_ui("/tmp/mini-home-pixel.ppm");
 lv_obj_t *pixel=lv_obj_get_child(h,0);
 lv_obj_t *backdrop=lv_obj_get_child(pixel,0);  /* Scenery behind everything. */
 lv_obj_t *exhaust=lv_obj_get_child(pixel,1),*car=lv_obj_get_child(pixel,2); /* Smoke behind the body. */
 lv_obj_t *front_wheel=lv_obj_get_child(pixel,3),*rear_wheel=lv_obj_get_child(pixel,4);
 lv_obj_t *headlamp=lv_obj_get_child(pixel,5),*taillamp=lv_obj_get_child(pixel,6);
 assert(lv_obj_get_child_count(pixel)==7); /* Scenery and the car: no clock, no READY. */
 assert(pixel_home_background()==0&&lv_obj_get_child_count(backdrop)>=4);
 {lv_area_t b;lv_obj_get_coords(car,&b);
  assert(lv_area_get_width(&b)>=340&&abs((b.y1+b.y2)/2-233)<=12);
  const int32_t cx[]={b.x1,b.x2,b.x1,b.x2},cy[]={b.y1,b.y1,b.y2,b.y2};
  for(int i=0;i<4;i++)assert((cx[i]-233)*(cx[i]-233)+(cy[i]-233)*(cy[i]-233)<233*233);}
 puts("Pixel Home: car alone, large and inside the round screen");
 /* Lamps lit and exhaust idling at all times; wheels, body and scenery follow the speed. */
 assert(!lv_obj_has_flag(front_wheel,LV_OBJ_FLAG_HIDDEN)&&!lv_obj_has_flag(rear_wheel,LV_OBJ_FLAG_HIDDEN));
 assert(!lv_obj_has_flag(headlamp,LV_OBJ_FLAG_HIDDEN)&&!lv_obj_has_flag(taillamp,LV_OBJ_FLAG_HIDDEN));
 assert(!lv_obj_has_flag(exhaust,LV_OBJ_FLAG_HIDDEN));
 {lv_area_t pipe,car_box;lv_obj_get_coords(exhaust,&pipe);lv_obj_get_coords(car,&car_box);
  assert(pipe.x1>car_box.x2-20&&pipe.y1+40>car_box.y2-30);} /* Puffs leave the bottom of the rear bumper. */
 lv_obj_t *lane=lv_obj_get_child(backdrop,(int32_t)lv_obj_get_child_count(backdrop)-1);
 {const void *src=lv_image_get_src(front_wheel);int32_t car_y=lv_obj_get_y(car),lane_x=lv_image_get_offset_x(lane);
  for(int t=0;t<600;t+=20)pixel_home_animate(anim_start+t);
  assert(lv_image_get_src(front_wheel)==src&&lv_obj_get_y(car)==car_y&&lv_image_get_offset_x(lane)==lane_x);}
 puts("Pixel Home: parked without speed, wheels and scenery hold still");
 cs=CX_STREAMING;test_cx_enabled=test_obd_snapshot=true;test_speed=60;test_rpm=2000;
 pixel_home_tick(anim_start+1000);
 assert(lv_image_get_src(taillamp)==&pixel_mini_taillamp[0]); /* Running light while moving. */
 {const void *src=lv_image_get_src(front_wheel);int32_t car_y=lv_obj_get_y(car),lane_x=lv_image_get_offset_x(lane);
  bool bobbed=false;lv_refr_now(NULL);uint64_t before=rendered_pixels;
  for(int t=1000;t<2500;t+=20){pixel_home_animate(anim_start+t);
   if(lv_obj_get_y(car)!=car_y)bobbed=true;}
  lv_obj_update_layout(pixel);lv_refr_now(NULL);
  assert(lv_image_get_src(front_wheel)!=src&&bobbed&&rendered_pixels>before);
  assert(lv_image_get_offset_x(lane)!=lane_x);
  /* A frame between two body bounces: wheels, puffs and the moving scenery only. */
  int64_t f0=anim_start+2520-(anim_start+2520)%BOB_PERIOD_TEST+BOB_UP_TEST+20;
  pixel_home_animate(f0);lv_refr_now(NULL);before=rendered_pixels;
  pixel_home_animate(f0+40);lv_refr_now(NULL);
  assert(rendered_pixels>before&&rendered_pixels-before<466U*466/3);} /* Not the whole screen. */
 puts("Pixel Home: driving at 60 km/h turns the wheels and scrolls the road");
 save_ui("/tmp/mini-home-moving.ppm");
 for(unsigned i=0;i<lv_obj_get_child_count(pixel);i++)
  assert(!lv_obj_check_type(lv_obj_get_child(pixel,i),&lv_label_class));
 test_obd_snapshot=false;pixel_home_tick(anim_start+4000);
 assert(!lv_obj_has_flag(headlamp,LV_OBJ_FLAG_HIDDEN));
 test_obd_snapshot=true;test_speed=test_rpm=0;pixel_home_tick(anim_start+5000);
 assert(!lv_obj_has_flag(front_wheel,LV_OBJ_FLAG_HIDDEN));
 assert(lv_image_get_src(taillamp)==&pixel_mini_taillamp[1]);  /* Brake-bright when stopped. */
 assert(lv_image_get_src(headlamp)==&pixel_mini_headlamp);
 test_obd_snapshot=false;pixel_home_tick(anim_start+6000);
 assert(!lv_obj_has_flag(headlamp,LV_OBJ_FLAG_HIDDEN));
 /* A tap on the scene cycles the backgrounds and reports the choice; a swipe does not. */
 {
  pixel_home_on_background_change(report_background);
  for(unsigned n=1;n<=PIXEL_BACKGROUND_COUNT;n++){
   drag(input,233,120,0,0);
   assert(pixel_home_background()==n%PIXEL_BACKGROUND_COUNT&&last_background==n%PIXEL_BACKGROUND_COUNT);
   assert(home_ui_pixel_visible()&&clicks==0&&lv_obj_get_child_count(backdrop)>=2);
   lv_obj_update_layout(pixel);
   if(n<PIXEL_BACKGROUND_COUNT){char path[64];snprintf(path,sizeof path,"/tmp/mini-home-background-%u.ppm",n);save_ui(path);}
  }
  }
 /* OBD_TEST_GIF=1 records the animated home, every background, into the artifacts for a preview GIF. */
 {const char *gif=getenv("OBD_TEST_GIF");
  int64_t t=anim_start+10000;
  if(gif){test_obd_snapshot=true;test_speed=60;test_rpm=2000;pixel_home_tick(t);}
  if(gif)for(unsigned b=0;b<PIXEL_BACKGROUND_COUNT;b++){
   pixel_home_set_background(b);
   for(int f=0;f<100;f++){pixel_home_animate(t+=40);lv_obj_update_layout(pixel);
    char path[64];snprintf(path,sizeof path,"/tmp/frame-%u-%03d.ppm",b,f);save_ui(path);}}
  if(gif){test_obd_snapshot=false;pixel_home_tick(t+1000);}
  pixel_home_set_background(0);}
 drag(input,150,200,160,0);assert(!home_ui_pixel_visible()&&clicks==0);
 assert(!lv_obj_has_flag(power_label,LV_OBJ_FLAG_HIDDEN));
 unsigned home_buttons=0;
 for(unsigned i=0;i<lv_obj_get_child_count(menu);i++){lv_obj_t*o=lv_obj_get_child(menu,i);if(lv_obj_check_type(o,&lv_button_class)){home_buttons++;assert(lv_obj_get_height(o)>=100);}}
 assert(home_buttons==4);
 {lv_area_t icon,key;lv_obj_get_coords(shutdown_icon,&icon);
  for(unsigned i=0;i<lv_obj_get_child_count(menu);i++){lv_obj_t*o=lv_obj_get_child(menu,i);
   if(!lv_obj_check_type(o,&lv_button_class))continue;lv_obj_get_coords(o,&key);
   assert(icon.x2<key.x1||icon.x1>key.x2||icon.y2<key.y1||icon.y1>key.y2);} /* Countdown never covers a key. */
  int cx=(icon.x1+icon.x2)/2-233,cy=(icon.y1+icon.y2)/2-233;assert(cx*cx+cy*cy<200*200);}
 home_ui_vehicle("已关闭",false,0.9);save_ui("/tmp/mini-home-native.ppm");
 home_ui_vehicle("42 km/h",true,0.38);save_ui("/tmp/mini-home-live.ppm");
 home_ui_vehicle("42 km/h",true,0.38);lv_refr_now(NULL);{unsigned b=rendered_stripes;home_ui_vehicle("42 km/h",true,0.38);lv_refr_now(NULL);assert(rendered_stripes==b);}
 home_ui_vehicle("未连接",false,0);check_buttons(menu);assert(clicks==4);clicks=2; /* Count the gauge checks from two as before. */
 drag(input,310,200,-160,0);assert(home_ui_pixel_visible()&&clicks==2);
 assert(lv_obj_has_flag(power_label,LV_OBJ_FLAG_HIDDEN));
 drag(input,310,200,-160,0);assert(!home_ui_pixel_visible()&&clicks==2);
 drag(input,150,200,160,0);assert(home_ui_pixel_visible()&&clicks==2);
 update_home();lv_refr_now(NULL);unsigned before=rendered_stripes;for(int i=0;i<20;i++){update_home();lv_refr_now(NULL);}assert(rendered_stripes==before);
 dashboard_view v=dashboard_ui_create(lv_obj_create(NULL),clicked,clicked,clicked,swiped);lv_screen_load(v.screen);
 assert(!strcmp(lv_label_get_text(v.title),"发动机转速"));assert(!strcmp(lv_label_get_text(v.unit),"rpm"));
 for(unsigned i=0;i<lv_obj_get_child_count(v.screen);i++){lv_obj_t*o=lv_obj_get_child(v.screen,i);if(lv_obj_check_type(o,&lv_label_class)){const char*s=lv_label_get_text(o);assert(!strstr(s,"MINI")&&!strstr(s,"第 "));}}
 assert(lv_obj_has_flag(v.controls,LV_OBJ_FLAG_HIDDEN));dashboard_controls_show(&v,true);
 check_buttons(v.controls);assert(clicks==5);save_ui("/tmp/mini-obd-empty.ppm");
 assert(!lv_obj_has_flag(v.controls,LV_OBJ_FLAG_HIDDEN)&&v.controls_timer&&!lv_timer_get_paused(v.controls_timer));
 drag(input,233,120,0,0);assert(lv_obj_has_flag(v.controls,LV_OBJ_FLAG_HIDDEN)&&clicks==5&&swipes==0); /* Backdrop tap hides. */
 drag(input,310,220,-160,0);assert(swipes==1&&swipe_page_index==1&&lv_obj_has_flag(v.controls,LV_OBJ_FLAG_HIDDEN));
 drag(input,233,220,0,0);assert(!lv_obj_has_flag(v.controls,LV_OBJ_FLAG_HIDDEN)&&clicks==5); /* Tap shows. */
 drag(input,150,140,160,0);assert(swipes==2&&swipe_page_index==0); /* Swipes on the backdrop turn pages. */
 drag(input,150,140,160,0);assert(swipes==3&&swipe_page_index==6);
 drag(input,310,140,-160,0);assert(swipes==4&&swipe_page_index==0);
 drag(input,233,140,0,110);assert(swipes==4&&clicks==5);
 dashboard_controls_show(&v,true);
 drag(input,143,241,120,0);assert(swipes==4&&clicks==5); /* A swipe starting on a key is not a page turn. */
 drag(input,233,383,-120,0);assert(swipes==4&&clicks==5);
 /* Five seconds without a press hides the keys; a press restarts the wait. */
 for(int i=0;i<40;i++){lv_tick_inc(100);lv_timer_handler();}
 assert(!lv_obj_has_flag(v.controls,LV_OBJ_FLAG_HIDDEN));
 drag(input,323,241,0,0);assert(clicks==6&&!lv_obj_has_flag(v.controls,LV_OBJ_FLAG_HIDDEN));
 for(int i=0;i<40;i++){lv_tick_inc(100);lv_timer_handler();}
 assert(!lv_obj_has_flag(v.controls,LV_OBJ_FLAG_HIDDEN));
 for(int i=0;i<12;i++){lv_tick_inc(100);lv_timer_handler();}
 assert(lv_obj_has_flag(v.controls,LV_OBJ_FLAG_HIDDEN));
 dashboard_controls_show(&v,true);
 drag(input,233,383,0,0);assert(clicks==7); /* Retry tap still works. */
 check_arc_motion(v.arc,v.band);check_pages(&v);
 lv_label_set_text(v.title,"增压压力");lv_label_set_text(v.value,"1.2");lv_label_set_text(v.unit,"bar");lv_label_set_text(v.detail,"大气压力  102 kPa");lv_obj_add_flag(v.mode,LV_OBJ_FLAG_HIDDEN);lv_obj_add_flag(v.status,LV_OBJ_FLAG_HIDDEN);lv_arc_set_range(v.arc,0,200);lv_arc_set_value(v.arc,120);lv_arc_set_range(v.band,0,200);lv_arc_set_value(v.band,120);
 lv_label_set_text(v.peak,LV_SYMBOL_UP " 1.4 bar");dashboard_peak_marker(&v,200,140,true);dashboard_show_page(&v,3,7,0);
 lv_obj_add_flag(v.controls,LV_OBJ_FLAG_HIDDEN);save_ui("/tmp/mini-obd-fixture.ppm");
 lv_label_set_text(v.title,"发动机转速");lv_label_set_text(v.value,"3250");lv_label_set_text(v.unit,"rpm");lv_label_set_text(v.detail,"");
 lv_label_set_text(v.peak,LV_SYMBOL_UP " 6120 rpm");lv_arc_set_range(v.arc,0,7000);lv_arc_set_value(v.arc,3250);lv_arc_set_range(v.band,0,7000);lv_arc_set_value(v.band,3250);
 dashboard_peak_marker(&v,7000,6120,true);dashboard_show_page(&v,0,7,0);save_ui("/tmp/mini-obd-rpm.ppm");
 check_accel();
 puts("Native Home/OBD render, circular button bounds and callbacks passed");return 0;}
