/* Render the actual native UI with the existing mocked board boundaries. */
#define main device_regression_main
#include "device_services_test.c"
#undef main
#include "../main/clock_sync.c"
#include "dashboard_ui.h"
#include "pixel_home.h"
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
static uint16_t pixels[466*466];
static unsigned rendered_stripes;
static uint64_t rendered_pixels;
static void capture(lv_display_t*d,const lv_area_t*a,uint8_t*p){rendered_stripes++;rendered_pixels+=(uint64_t)lv_area_get_width(a)*lv_area_get_height(a);uint16_t*q=(uint16_t*)p;for(int y=a->y1;y<=a->y2;y++)for(int x=a->x1;x<=a->x2;x++)pixels[y*466+x]=*q++;lv_display_flush_ready(d);}
static void save_ui(const char *path){lv_obj_invalidate(lv_screen_active());lv_refr_now(NULL);const char *dir=getenv("OBD_TEST_ARTIFACTS");if(!dir)return;char output[1024];const char *name=strrchr(path,'/');snprintf(output,sizeof(output),"%s/%s",dir,name?name+1:path);FILE*f=fopen(output,"wb");assert(f);fprintf(f,"P6\n466 466\n255\n");for(int y=0;y<466;y++)for(int x=0;x<466;x++){uint16_t c=pixels[y*466+x];unsigned char b[3]={(c>>11)*255/31,((c>>5)&63)*255/63,(c&31)*255/31};if((x-233)*(x-233)+(y-233)*(y-233)>233*233)memset(b,0,3);fwrite(b,1,3,f);}fclose(f);}
static void check_buttons(lv_obj_t*s){lv_obj_update_layout(s);for(unsigned i=0;i<lv_obj_get_child_count(s);i++){lv_obj_t*o=lv_obj_get_child(s,i);if(!lv_obj_check_type(o,&lv_button_class))continue;lv_area_t a;lv_obj_get_coords(o,&a);for(int x=a.x1;x<=a.x2;x+=a.x2-a.x1)for(int y=a.y1;y<=a.y2;y+=a.y2-a.y1)assert((x-233)*(x-233)+(y-233)*(y-233)<233*233);lv_obj_send_event(o,LV_EVENT_CLICKED,NULL);}}
static void frames(unsigned count){for(unsigned i=0;i<count;i++){lv_tick_inc(30);lv_timer_handler();}}
static void check_arc_motion(lv_obj_t *arc, lv_obj_t *band)
{
    dashboard_arc_motion motion;
    dashboard_arc_init(&motion, arc, band);
    assert(motion.timer);
    dashboard_arc_update(&motion, 7000, 800, true);
    dashboard_arc_update(&motion, 7000, 2800, true);
    assert(lv_arc_get_value(arc) == 800 && lv_arc_get_value(band) == 800);
    for (int frame = 1; frame <= 8; frame++) {
        int32_t previous = lv_arc_get_value(arc);
        lv_tick_inc(30);
        lv_timer_handler();
        int32_t current = lv_arc_get_value(arc);
        assert(current > previous && current <= 2800 && lv_arc_get_value(band) == current);
        dashboard_arc_update(&motion, 7000, 2800, true);
    }
    assert(lv_arc_get_value(arc) == 2800 && lv_timer_get_paused(motion.timer));
    dashboard_arc_update(&motion, 7000, 1800, true);
    lv_tick_inc(30);
    lv_timer_handler();
    int32_t intermediate = lv_arc_get_value(arc);
    assert(intermediate < 2800 && intermediate > 1800);
    dashboard_arc_update(&motion, 7000, 3200, true);
    assert(lv_arc_get_value(arc) == intermediate);
    frames(10);assert(lv_arc_get_value(arc) == 3200);
    /* A page change keeps the needle's proportion, then eases to the new reading. */
    dashboard_arc_update(&motion, 240, 53, true);
    assert(lv_arc_get_max_value(arc) == 240 && lv_arc_get_max_value(band) == 240);
    assert(lv_arc_get_value(arc) == 3200 * 240 / 7000 && !lv_timer_get_paused(motion.timer));
    frames(10);assert(lv_arc_get_value(arc) == 53 && lv_timer_get_paused(motion.timer));
    dashboard_arc_update(&motion, 240, 70, true);
    dashboard_arc_update(&motion, 240, 0, false);
    assert(lv_arc_get_value(arc) == 0 && lv_timer_get_paused(motion.timer));
    /* Opening sweep: rises to full scale, holds, then lands on the latest reading. */
    dashboard_arc_sweep(&motion, 7000);
    assert(lv_arc_get_value(arc) == 0 && lv_arc_get_max_value(arc) == 7000);
    int32_t last = 0; bool rose = true;
    for (unsigned t = 30; t < 620; t += 30) { frames(1); rose = rose && lv_arc_get_value(arc) >= last; last = lv_arc_get_value(arc); }
    assert(rose && last > 6500);
    frames(3);assert(lv_arc_get_value(arc) == 7000);
    dashboard_arc_update(&motion, 7000, 900, true);
    assert(lv_arc_get_value(arc) == 7000); /* Readings wait for the sweep. */
    frames(30);assert(lv_arc_get_value(arc) == 900 && lv_timer_get_paused(motion.timer) && !motion.sweeping);
    dashboard_arc_update(&motion, 7000, 1500, true);
    frames(10);assert(lv_arc_get_value(arc) == 1500);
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
int main(void){assert(device_regression_main()==0);power_notice_hide(NULL);lv_display_set_flush_cb(lv_display_get_default(),capture);
 lv_obj_t *boot=lv_obj_create(NULL);boot_ui_create(boot);lv_screen_load(boot);save_ui("/tmp/mini-boot-native.ppm");
 unsigned black=0;for(unsigned i=0;i<466*466;i++)if(pixels[i]==0)black++;
 assert(black>466*466*95/100);assert(pixels[100*466+233]==0);
 cs=CX_SCANNING;ms=MAP_OFF;ws=WIFI_OFF;saved[0]=35;saved[1]=0;
 lv_indev_t *input=lv_indev_create();lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(input,read_pointer);lv_indev_set_display(input,lv_display_get_default());lv_indev_set_mode(input,LV_INDEV_MODE_EVENT);
 lv_obj_t*h=home_ui_create(clicked,clicked);device_services_init(h);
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
 lv_area_t clock_bounds,car_bounds;
 lv_obj_get_coords(lv_obj_get_child(pixel,0),&clock_bounds);
 lv_obj_get_coords(lv_obj_get_child(pixel,1),&car_bounds);
 int left=466,right=-1,top=466,bottom=-1;
 for(int y=0;y<car_bounds.y1;y++)for(int x=0;x<466;x++){
  if(pixels[y*466+x]!=lv_color_to_u16(lv_color_hex(0xeaf2f7)))continue;
  if(x<left)left=x;
  if(x>right)right=x;
  if(y<top)top=y;
  if(y>bottom)bottom=y;
  assert((x-233)*(x-233)+(y-233)*(y-233)<233*233);
 }
 assert(right-left+1>=220&&bottom-top+1>=60&&abs(left+right-465)<=1);
 assert(top==clock_bounds.y1&&bottom==clock_bounds.y2&&car_bounds.y1-bottom>=5);
 puts("Pixel Home clock: large centered time, clear of the round edge and car");
 lv_obj_t *front_wheel=lv_obj_get_child(pixel,2),*rear_wheel=lv_obj_get_child(pixel,3);
 lv_obj_t *headlamp=lv_obj_get_child(pixel,4),*taillamp=lv_obj_get_child(pixel,5);
 lv_obj_t *ready=lv_obj_get_child(pixel,6);
 assert(!lv_obj_has_flag(ready,LV_OBJ_FLAG_HIDDEN));
 for(unsigned i=0;i<lv_obj_get_child_count(pixel);i++)
  assert(!lv_obj_check_type(lv_obj_get_child(pixel,i),&lv_label_class));
 cs=CX_STREAMING;test_cx_enabled=test_obd_snapshot=true;test_speed=test_rpm=0;
 pixel_home_tick(anim_start+1000);
 assert(!lv_obj_has_flag(ready,LV_OBJ_FLAG_HIDDEN));
 assert(!lv_obj_has_flag(headlamp,LV_OBJ_FLAG_HIDDEN)&&!lv_obj_has_flag(taillamp,LV_OBJ_FLAG_HIDDEN));
 assert(lv_obj_has_flag(front_wheel,LV_OBJ_FLAG_HIDDEN)&&lv_obj_has_flag(rear_wheel,LV_OBJ_FLAG_HIDDEN));
 test_rpm=850;pixel_home_tick(anim_start+2000);
 assert(lv_obj_has_flag(ready,LV_OBJ_FLAG_HIDDEN)&&lv_obj_has_flag(front_wheel,LV_OBJ_FLAG_HIDDEN));
 test_speed=42;pixel_home_tick(anim_start+3000);
 assert(!lv_obj_has_flag(front_wheel,LV_OBJ_FLAG_HIDDEN)&&!lv_obj_has_flag(rear_wheel,LV_OBJ_FLAG_HIDDEN));
 save_ui("/tmp/mini-home-moving.ppm");
 lv_refr_now(NULL);uint64_t painted=rendered_pixels;
 pixel_home_tick(anim_start+3250);lv_refr_now(NULL);
 assert(rendered_pixels>painted&&rendered_pixels-painted<466U*466/4); /* Only wheel patches. */
 test_obd_snapshot=false;pixel_home_tick(anim_start+4000);
 assert(lv_obj_has_flag(ready,LV_OBJ_FLAG_HIDDEN)&&
        lv_obj_has_flag(front_wheel,LV_OBJ_FLAG_HIDDEN)&&
        lv_obj_has_flag(headlamp,LV_OBJ_FLAG_HIDDEN));
 test_obd_snapshot=true;test_speed=test_rpm=0;pixel_home_tick(anim_start+5000);
 assert(!lv_obj_has_flag(ready,LV_OBJ_FLAG_HIDDEN)&&lv_obj_has_flag(front_wheel,LV_OBJ_FLAG_HIDDEN));
 assert(lv_color_eq(lv_obj_get_style_bg_color(taillamp,0),lv_color_hex(0xff4650)));
 lv_refr_now(NULL);painted=rendered_pixels;
 pixel_home_tick(anim_start+5250);lv_refr_now(NULL);assert(rendered_pixels==painted);
 test_obd_snapshot=false;pixel_home_tick(anim_start+6000);
 assert(!lv_obj_has_flag(ready,LV_OBJ_FLAG_HIDDEN)&&lv_obj_has_flag(headlamp,LV_OBJ_FLAG_HIDDEN));
 drag(input,150,200,160,0);assert(!home_ui_pixel_visible()&&clicks==0);
 assert(!lv_obj_has_flag(power_label,LV_OBJ_FLAG_HIDDEN));
 unsigned home_buttons=0;
 for(unsigned i=0;i<lv_obj_get_child_count(menu);i++){lv_obj_t*o=lv_obj_get_child(menu,i);if(lv_obj_check_type(o,&lv_button_class)){home_buttons++;assert(lv_obj_get_height(o)>=100);}}
 assert(home_buttons==2);save_ui("/tmp/mini-home-native.ppm");check_buttons(menu);assert(clicks==2);
 drag(input,310,200,-160,0);assert(home_ui_pixel_visible()&&clicks==2);
 assert(lv_obj_has_flag(power_label,LV_OBJ_FLAG_HIDDEN));
 drag(input,310,200,-160,0);assert(!home_ui_pixel_visible()&&clicks==2);
 drag(input,150,200,160,0);assert(home_ui_pixel_visible()&&clicks==2);
 update_home();lv_refr_now(NULL);unsigned before=rendered_stripes;for(int i=0;i<20;i++){update_home();lv_refr_now(NULL);}assert(rendered_stripes==before);
 dashboard_view v=dashboard_ui_create(lv_obj_create(NULL),clicked,clicked,clicked,swiped);lv_screen_load(v.screen);
 assert(!strcmp(lv_label_get_text(v.title),"发动机转速"));assert(!strcmp(lv_label_get_text(v.unit),"rpm"));
 for(unsigned i=0;i<lv_obj_get_child_count(v.screen);i++){lv_obj_t*o=lv_obj_get_child(v.screen,i);if(lv_obj_check_type(o,&lv_label_class)){const char*s=lv_label_get_text(o);assert(!strstr(s,"MINI")&&!strstr(s,"第 "));}}
 check_buttons(v.controls);assert(clicks==5);save_ui("/tmp/mini-obd-empty.ppm");
 drag(input,233,220,0,0);assert(lv_obj_has_flag(v.controls,LV_OBJ_FLAG_HIDDEN)&&clicks==5&&swipes==0);
 drag(input,310,220,-160,0);assert(swipes==1&&swipe_page_index==1&&lv_obj_has_flag(v.controls,LV_OBJ_FLAG_HIDDEN));
 drag(input,233,220,0,0);assert(!lv_obj_has_flag(v.controls,LV_OBJ_FLAG_HIDDEN)&&clicks==5);
 drag(input,150,260,160,0);assert(swipes==2&&swipe_page_index==0);
 drag(input,150,220,160,0);assert(swipes==3&&swipe_page_index==6);
 drag(input,310,220,-160,0);assert(swipes==4&&swipe_page_index==0);
 drag(input,233,170,0,110);assert(swipes==4&&clicks==5);
 drag(input,233,220,10,0);assert(swipes==4&&clicks==5);
 drag(input,233,383,-120,0);assert(swipes==4&&clicks==5);
 drag(input,233,383,0,0);assert(clicks==6); /* Retry tap still works. */
 check_arc_motion(v.arc,v.band);check_pages(&v);
 lv_label_set_text(v.title,"增压压力");lv_label_set_text(v.value,"1.2");lv_label_set_text(v.unit,"bar");lv_label_set_text(v.detail,"大气压力  102 kPa");lv_obj_add_flag(v.mode,LV_OBJ_FLAG_HIDDEN);lv_obj_add_flag(v.status,LV_OBJ_FLAG_HIDDEN);lv_arc_set_range(v.arc,0,200);lv_arc_set_value(v.arc,120);lv_arc_set_range(v.band,0,200);lv_arc_set_value(v.band,120);
 lv_label_set_text(v.peak,LV_SYMBOL_UP " 1.4 bar");dashboard_peak_marker(&v,200,140,true);dashboard_show_page(&v,3,7,0);
 lv_obj_add_flag(v.controls,LV_OBJ_FLAG_HIDDEN);save_ui("/tmp/mini-obd-fixture.ppm");
 lv_label_set_text(v.title,"发动机转速");lv_label_set_text(v.value,"3250");lv_label_set_text(v.unit,"rpm");lv_label_set_text(v.detail,"");
 lv_label_set_text(v.peak,LV_SYMBOL_UP " 6120 rpm");lv_arc_set_range(v.arc,0,7000);lv_arc_set_value(v.arc,3250);lv_arc_set_range(v.band,0,7000);lv_arc_set_value(v.band,3250);
 dashboard_peak_marker(&v,7000,6120,true);dashboard_show_page(&v,0,7,0);save_ui("/tmp/mini-obd-rpm.ppm");
 puts("Native Home/OBD render, circular button bounds and callbacks passed");return 0;}
