#include "screen_care.h"
#ifdef ESP_PLATFORM
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_log.h"
#include "nvs.h"
#endif
#include <string.h>

#define SHIFT_INTERVAL_MS 60000
static screen_care_config config={3,true,true};
static screen_care_io panel;
static lv_display_t *display;
static lv_indev_t *touch;
static lv_indev_read_cb_t original_read;
static lv_obj_t *active,*driving_screens[2];
static lv_timer_t *timer;
static int64_t last_input,last_content,last_shift,last_poll,retry_after;
static int offset_x,offset_y;
static bool initialized,asleep,touch_down,consume_touch;
static uint32_t random_state=UINT32_C(0x6931ab7);
static int64_t now_ms(void)
{
#ifdef ESP_PLATFORM
    return esp_timer_get_time()/1000;
#else
    return lv_tick_get();
#endif
}
static void note_input(void){last_input=now_ms();retry_after=0;}
void screen_care_note_content(void){if(initialized&&!asleep)last_content=now_ms();}
bool screen_care_is_asleep(void){return asleep;}
screen_care_config screen_care_get_config(void){return config;}
static void position_screen(lv_obj_t *screen,int x,int y)
{
    if(screen&&lv_obj_is_valid(screen)&&!lv_obj_get_parent(screen)){
        lv_obj_set_pos(screen,x,y);lv_obj_update_layout(screen);
    }
}
static void apply_shift(int x,int y)
{
    position_screen(active,x,y);
    position_screen(lv_display_get_layer_top(display),x,y);
    /* Repaint exposed borders in black and invalidate native/custom drawing.
     * Object positions also move native hit boxes; no coordinate guessing. */
    lv_obj_invalidate(lv_display_get_layer_bottom(display));
    if(active)lv_obj_invalidate(active);
    offset_x=x;offset_y=y;
}
/* A screen takes the current offset as it loads, so its first frame is
 * already in place: adopting it later in the poll moved a freshly opened
 * page by two pixels and repainted it mid-animation. */
static void screen_loading(lv_event_t *event)
{
    lv_obj_t *screen=lv_event_get_param(event);
    if(!screen||screen==active)return;
    position_screen(active,0,0);
    active=screen;
    position_screen(active,offset_x,offset_y);
    last_input=last_content=now_ms();
}
static void load_config(void)
{
#ifdef ESP_PLATFORM
    nvs_handle_t store;uint8_t value;
    if(nvs_open("screen_care",NVS_READONLY,&store)!=ESP_OK)return;
    if(nvs_get_u8(store,"timeout",&value)==ESP_OK&&(value==0||value==1||value==3||value==5))config.timeout_minutes=value;
    if(nvs_get_u8(store,"shift",&value)==ESP_OK&&value<=1)config.pixel_shift=value;
    if(nvs_get_u8(store,"drive",&value)==ESP_OK&&value<=1)config.driving_always_on=value;
    nvs_close(store);
#endif
}
bool screen_care_wake(void)
{
    if(!initialized)return true;
    note_input();last_content=last_input;
    if(!asleep)return true;
    if(!panel.set_awake||!panel.set_awake(true,panel.context))return false;
    asleep=false;
    if(active)lv_obj_invalidate(active);
#ifdef ESP_PLATFORM
    ESP_LOGI("screen_care","Display awake; first touch consumed");
#endif
    return true;
}
bool screen_care_set_config(screen_care_config value)
{
    if(value.timeout_minutes!=0&&value.timeout_minutes!=1&&value.timeout_minutes!=3&&value.timeout_minutes!=5)return false;
    config=value;screen_care_wake();
    if(initialized&&!config.pixel_shift&&(offset_x||offset_y))apply_shift(0,0);
#ifdef ESP_PLATFORM
    nvs_handle_t store;
    if(nvs_open("screen_care",NVS_READWRITE,&store)!=ESP_OK)return false;
    esp_err_t rc=nvs_set_u8(store,"timeout",config.timeout_minutes);
    if(rc==ESP_OK)rc=nvs_set_u8(store,"shift",config.pixel_shift);
    if(rc==ESP_OK)rc=nvs_set_u8(store,"drive",config.driving_always_on);
    if(rc==ESP_OK)rc=nvs_commit(store);
    nvs_close(store);return rc==ESP_OK;
#else
    return true;
#endif
}
void screen_care_register_driving(lv_obj_t *screen)
{
    if(!screen)return;
    for(unsigned i=0;i<2;i++)if(driving_screens[i]==screen)return;
    for(unsigned i=0;i<2;i++)if(!driving_screens[i]){driving_screens[i]=screen;return;}
}
bool screen_care_is_driving(void)
{
    lv_obj_t *screen = display ? lv_display_get_screen_active(display) : NULL;
    return screen && (screen == driving_screens[0] || screen == driving_screens[1]);
}
static void read_touch(lv_indev_t *input,lv_indev_data_t *data)
{
    if(original_read)original_read(input,data);
    if(data->state==LV_INDEV_STATE_PRESSED){
        bool first=!touch_down;touch_down=true;note_input();
        if(asleep||consume_touch){
            consume_touch=true;
            if(first&&asleep)screen_care_wake();
            data->state=LV_INDEV_STATE_RELEASED;data->continue_reading=false;
        }
    }else{
        if(touch_down)note_input();
        touch_down=false;consume_touch=false;
    }
}
static void poll(lv_timer_t *unused)
{
    (void)unused;
    int64_t now=now_ms();
    if(now<last_poll){last_input=last_content=last_shift=now;retry_after=0;}
    last_poll=now;
    lv_obj_t *screen=lv_display_get_screen_active(display);
    if(screen!=active){
        position_screen(active,0,0);active=screen;
        last_input=last_content=now;
        apply_shift(offset_x,offset_y);
    }
    if(asleep)return;
    bool driving=screen_care_is_driving();
    int64_t newest=last_input>last_content?last_input:last_content;
    if(config.timeout_minutes&&(!driving||!config.driving_always_on)&&!touch_down&&
       now-newest>=(int64_t)config.timeout_minutes*60000&&now>=retry_after){
        if(panel.set_awake&&panel.set_awake(false,panel.context)){
            asleep=true;
#ifdef ESP_PLATFORM
            ESP_LOGI("screen_care","Static display timeout; panel off, communications retained");
#endif
            return;
        }
        retry_after=now+5000;
#ifdef ESP_PLATFORM
        ESP_LOGW("screen_care","Panel sleep failed; display remains usable");
#endif
    }
    if(config.pixel_shift&&!touch_down&&now-last_shift>=SHIFT_INTERVAL_MS){
#ifdef ESP_PLATFORM
        random_state^=esp_random();
#endif
        int x,y;
        do{
            random_state=random_state*UINT32_C(1664525)+UINT32_C(1013904223);
            unsigned cell=(random_state>>8)%9;x=((int)(cell%3)-1)*2;y=((int)(cell/3)-1)*2;
        }while(x==offset_x&&y==offset_y);
        apply_shift(x,y);last_shift=now;
#ifdef ESP_PLATFORM
        ESP_LOGI("screen_care","Pixel shift applied: x=%d y=%d",x,y);
#endif
    }
}
void screen_care_init(lv_display_t *d,lv_indev_t *input,screen_care_io io)
{
    panel=io;
    if(!initialized){
        display=d;load_config();initialized=true;
        last_input=last_content=last_shift=last_poll=now_ms();
        lv_obj_set_style_bg_color(lv_display_get_layer_bottom(d),lv_color_black(),0);
        lv_obj_set_style_bg_opa(lv_display_get_layer_bottom(d),LV_OPA_COVER,0);
        active=lv_display_get_screen_active(d);
        timer=lv_timer_create(poll,500,NULL);
        lv_display_add_event_cb(d,screen_loading,LV_EVENT_SCREEN_LOAD_START,NULL);
    }
    if(input&&touch!=input){
        touch=input;original_read=lv_indev_get_read_cb(input);
        lv_indev_set_read_cb(input,read_touch);
    }
    (void)timer;
}
