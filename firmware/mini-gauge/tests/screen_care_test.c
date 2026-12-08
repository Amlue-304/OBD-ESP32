#include "lvgl.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "nvs.h"
static uint8_t durable_config[]={255,255,255},pending_config[3];
static bool commit_failure;
int64_t esp_timer_get_time(void){return (int64_t)lv_tick_get()*1000;}
uint32_t esp_random(void){return UINT32_C(0xa39276b);}
void screen_care_test_log(const char *tag,const char *fmt,...){(void)tag;(void)fmt;}
static unsigned config_key(const char *k){if(!strcmp(k,"timeout"))return 0;if(!strcmp(k,"shift"))return 1;assert(!strcmp(k,"drive"));return 2;}
int nvs_open(const char *n,int mode,nvs_handle_t *h){assert(!strcmp(n,"screen_care"));(void)mode;*h=1;memcpy(pending_config,durable_config,3);return 0;}
int nvs_get_u8(nvs_handle_t h,const char *k,uint8_t *v){assert(h==1);*v=durable_config[config_key(k)];return *v==255?1:0;}
int nvs_set_u8(nvs_handle_t h,const char *k,uint8_t v){assert(h==1);pending_config[config_key(k)]=v;return 0;}
int nvs_commit(nvs_handle_t h){assert(h==1);if(commit_failure)return 1;memcpy(durable_config,pending_config,3);return 0;}
void nvs_close(nvs_handle_t h){assert(h==1);}
#endif
#include "../main/screen_care.c"
static bool panel_awake=true,fail_sleep,fail_wake;
static unsigned sleeps,wakes,clicks;
static lv_indev_data_t pointer;
static bool control(bool awake,void *context)
{
    (void)context;
    if(awake){wakes++;if(fail_wake)return false;}
    else{sleeps++;if(fail_sleep)return false;}
    panel_awake=awake;return true;
}
static void source(lv_indev_t *input,lv_indev_data_t *data){(void)input;*data=pointer;}
static void click(lv_event_t *e){(void)e;clicks++;}
static uint16_t pixels[466*466];
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *p)
{
    uint16_t *in=(uint16_t *)p;
    assert(a->x1>=0&&a->y1>=0&&a->x2<466&&a->y2<466);
    for(int y=a->y1;y<=a->y2;y++)for(int x=a->x1;x<=a->x2;x++)pixels[y*466+x]=*in++;
    lv_display_flush_ready(d);
}
static void tick(unsigned ms){lv_tick_inc(ms);poll(NULL);lv_refr_now(NULL);}
static void send(lv_indev_t *input,lv_obj_t *button,bool pressed)
{
    lv_obj_update_layout(lv_screen_active());lv_area_t a;lv_obj_get_coords(button,&a);
    pointer=(lv_indev_data_t){.point={(a.x1+a.x2)/2,(a.y1+a.y2)/2},.state=pressed?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED};
    lv_indev_read(input);
}
int main(void)
{
    lv_init();lv_display_t *d=lv_display_create(466,466);static uint16_t buffer[466*16];
    lv_display_set_buffers(d,buffer,NULL,sizeof buffer,LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
    lv_obj_t *home=lv_screen_active();lv_obj_set_style_bg_color(home,lv_color_hex(0x444444),0);
    lv_obj_t *button=lv_button_create(home);lv_obj_set_size(button,80,60);lv_obj_set_pos(button,70,90);
    lv_obj_add_event_cb(button,click,LV_EVENT_CLICKED,NULL);lv_obj_update_layout(home);
    lv_area_t initial;lv_obj_get_coords(button,&initial);
    lv_indev_t *input=lv_indev_create();lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);lv_indev_set_read_cb(input,source);
    lv_indev_set_display(input,d);lv_indev_set_mode(input,LV_INDEV_MODE_EVENT);
    screen_care_init(d,input,(screen_care_io){control,NULL});
    assert(config.timeout_minutes==3&&config.pixel_shift&&config.driving_always_on);
    tick(59999);assert(!asleep&&offset_x==0&&offset_y==0);
    tick(1);assert(offset_x||offset_y);assert(abs(offset_x)<=2&&abs(offset_y)<=2&&offset_x%2==0&&offset_y%2==0);
    lv_area_t shifted;lv_obj_get_coords(button,&shifted);
    assert(shifted.x1==initial.x1+offset_x&&shifted.y1==initial.y1+offset_y);
    if(offset_x>0)assert(pixels[233*466]==0);
    if(offset_x<0)assert(pixels[233*466+465]==0);
    if(offset_y>0)assert(pixels[233]==0);
    if(offset_y<0)assert(pixels[465*466+233]==0);
    tick(119999);assert(!asleep);tick(1);assert(asleep&&!panel_awake&&sleeps==1);
    unsigned slept=sleeps;int sx=offset_x,sy=offset_y;tick(60000);
    assert(asleep&&sleeps==slept&&offset_x==sx&&offset_y==sy);
    send(input,button,true);assert(!asleep&&panel_awake&&clicks==0);
    send(input,button,false);assert(clicks==0);
    send(input,button,true);send(input,button,false);assert(clicks==1);
    /* Real content renews inactivity; decorative pixel moves do not. */
    tick(120000);screen_care_note_content();tick(179999);assert(!asleep);tick(1);assert(asleep);
    assert(screen_care_wake());
    lv_obj_t *car=lv_obj_create(NULL);screen_care_register_driving(car);
    /* A page takes the current shift as it loads, before its first frame. */
    if(!offset_x&&!offset_y)apply_shift(2,0);
    lv_screen_load(car);assert(active==car&&lv_obj_get_x(car)==offset_x&&lv_obj_get_y(car)==offset_y);
    assert(lv_obj_get_x(home)==0&&lv_obj_get_y(home)==0);
    int lx=offset_x,ly=offset_y;poll(NULL);assert(offset_x==lx&&offset_y==ly&&lv_obj_get_x(car)==lx);
    tick(300000);assert(!asleep&&panel_awake);
    screen_care_config cfg=config;cfg.driving_always_on=false;assert(screen_care_set_config(cfg));
    tick(179999);assert(!asleep);tick(1);assert(asleep);
    cfg.timeout_minutes=0;assert(screen_care_set_config(cfg));tick(3600000);assert(!asleep&&panel_awake);
    cfg.timeout_minutes=3;cfg.pixel_shift=false;assert(screen_care_set_config(cfg));assert(!offset_x&&!offset_y);
    /* A held touch postpones both sleep and shifts, and wake never clicks. */
    lv_screen_load(home);poll(NULL);send(input,button,true);tick(180000);assert(!asleep);
    send(input,button,false);tick(179999);assert(!asleep);tick(1);assert(asleep);
    fail_wake=true;unsigned before=wakes;send(input,button,true);send(input,button,true);
    assert(asleep&&wakes==before+1);send(input,button,false);
    fail_wake=false;before=clicks;send(input,button,true);send(input,button,false);assert(!asleep&&clicks==before);
    /* Failed panel commands preserve an operable UI; retries are bounded. */
    fail_sleep=true;before=sleeps;tick(180000);assert(!asleep&&sleeps==before+1);
    tick(1000);assert(sleeps==before+1);tick(4000);assert(sleeps==before+2);
    fail_sleep=false;tick(5000);assert(asleep);assert(screen_care_wake());
    /* Changing pages resets the deadline even without a new physical touch. */
    tick(179999);lv_screen_load(car);poll(NULL);tick(179999);assert(!asleep);
    cfg=config;cfg.timeout_minutes=2;assert(!screen_care_set_config(cfg));
#ifdef ESP_PLATFORM
    cfg=(screen_care_config){5,true,true};assert(screen_care_set_config(cfg));
    config=(screen_care_config){3,false,false};load_config();
    assert(config.timeout_minutes==5&&config.pixel_shift&&config.driving_always_on);
    commit_failure=true;assert(!screen_care_set_config((screen_care_config){1,false,false}));
    config=(screen_care_config){3,false,false};load_config();assert(config.timeout_minutes==5&&config.pixel_shift&&config.driving_always_on);
    commit_failure=false;durable_config[0]=2;durable_config[1]=9;durable_config[2]=9;
    config=(screen_care_config){3,true,true};load_config();assert(config.timeout_minutes==3&&config.pixel_shift&&config.driving_always_on);
    puts("Screen-care NVS: reload, commit failure and invalid-value fallback passed");
#endif
    printf("Screen care: exact 3-minute timeout, even bounded shifts/native hit boxes, wake consumption, content activity, driving exemption/override, OFF, held touch, page changes and driver failure passed\n");
}
