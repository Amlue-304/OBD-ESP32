#include "ui_fonts.h"
#include "dashboard_ui.h"
#include "pixel_home.h"
#include "device_services.h"

enum { ARC_FRAME_MS = 30, ARC_SETTLE_MS = 240 };

static void advance_arc(lv_timer_t *timer)
{
    dashboard_arc_motion *motion = lv_timer_get_user_data(timer);
    if (lv_obj_get_screen(motion->arc) != lv_screen_active() || device_screen_is_off()) {
        motion->has_reading = false;
        lv_timer_pause(timer);
        return;
    }
    uint32_t elapsed = lv_tick_elaps(motion->started_at);
    if (elapsed >= ARC_SETTLE_MS) {
        lv_arc_set_value(motion->arc, motion->target_value);
        lv_timer_pause(timer);
        return;
    }

    /* Ease out from the last visible value using elapsed time, even if a frame was delayed. */
    int32_t remaining = ARC_SETTLE_MS - (int32_t)elapsed;
    int64_t delta = (int64_t)motion->target_value - motion->start_value;
    int32_t value = motion->target_value -
        (int32_t)(delta * remaining * remaining / (ARC_SETTLE_MS * ARC_SETTLE_MS));
    lv_arc_set_value(motion->arc, value);
}

void dashboard_arc_init(dashboard_arc_motion *motion, lv_obj_t *arc)
{
    *motion = (dashboard_arc_motion){.arc = arc};
    motion->timer = lv_timer_create(advance_arc, ARC_FRAME_MS, motion);
    if (motion->timer) lv_timer_pause(motion->timer);
}

void dashboard_arc_update(dashboard_arc_motion *motion, int32_t max, int32_t value, bool valid)
{
    bool range_changed = lv_arc_get_max_value(motion->arc) != max;
    if (range_changed) lv_arc_set_range(motion->arc, 0, max);
    value = valid ? LV_CLAMP(0, value, max) : 0;
    if (range_changed || !motion->has_reading || !valid || !motion->timer) {
        if (motion->timer) lv_timer_pause(motion->timer);
        motion->has_reading = valid;
        motion->target_value = value;
        lv_arc_set_value(motion->arc, value);
        return;
    }
    if (motion->target_value == value) return;

    motion->start_value = lv_arc_get_value(motion->arc);
    motion->target_value = value;
    motion->started_at = lv_tick_get();
    if (lv_timer_get_paused(motion->timer)) {
        lv_timer_reset(motion->timer);
        lv_timer_resume(motion->timer);
    }
}

/* Native LVGL layout with no image buffers. */
static lv_obj_t *text(lv_obj_t *parent, const char *s, const lv_font_t *font,
                      uint32_t color, int x, int y)
{
    lv_obj_t *o=lv_label_create(parent);lv_label_set_text(o,s);
    lv_obj_set_style_text_font(o,ui_font(font),0);lv_obj_set_style_text_color(o,lv_color_hex(color),0);
    lv_obj_align(o,LV_ALIGN_CENTER,x,y);return o;
}
static void base(lv_obj_t *screen)
{
    lv_obj_remove_flag(screen,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen,lv_color_hex(0x080b0e),0);
    lv_obj_set_style_text_color(screen,lv_color_hex(0xf4f2ed),0);
}
void boot_ui_create(lv_obj_t *screen)
{
    base(screen);lv_obj_set_style_bg_color(screen,lv_color_black(),0);
}
static void consume_gesture(lv_event_t *event)
{
    lv_indev_t *input=lv_event_get_param(event);
    if(input)lv_indev_wait_release(input);
}
int dashboard_swipe_step(lv_event_t *event)
{
    lv_indev_t *input=lv_event_get_param(event);
    if(!input)return 0;
    lv_dir_t dir=lv_indev_get_gesture_dir(input);
    if(dir!=LV_DIR_LEFT&&dir!=LV_DIR_RIGHT)return 0;
    lv_indev_wait_release(input);
    return dir==LV_DIR_LEFT?1:-1;
}
static lv_obj_t *key(lv_obj_t *parent,int w,int h,int x,int y,uint32_t color,lv_event_cb_t cb,bool home)
{
    lv_obj_t *o=lv_button_create(parent);lv_obj_set_size(o,w,h);lv_obj_align(o,LV_ALIGN_CENTER,x,y);
    lv_obj_set_style_radius(o,18,0);lv_obj_set_style_bg_color(o,lv_color_hex(color),0);
    lv_obj_set_style_shadow_width(o,0,0);lv_obj_set_style_border_width(o,1,0);
    lv_obj_set_style_border_color(o,lv_color_hex(0x30363d),0);
    lv_obj_set_style_pad_all(o,0,0);lv_obj_remove_flag(o,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(o,cb,LV_EVENT_CLICKED,NULL);
    if(home)lv_obj_add_flag(o,LV_OBJ_FLAG_GESTURE_BUBBLE);
    else {lv_obj_remove_flag(o,LV_OBJ_FLAG_GESTURE_BUBBLE);
          lv_obj_add_event_cb(o,consume_gesture,LV_EVENT_GESTURE,NULL);}
    return o;
}
static void caption(lv_obj_t *o,const char *s){text(o,s,&lv_font_montserrat_16,0xd6dce1,0,0);}
static void toggle_controls(lv_event_t *event)
{
    if(lv_event_get_target(event)!=lv_event_get_current_target(event))return;
    lv_obj_t *controls=lv_event_get_user_data(event);
    if(lv_obj_has_flag(controls,LV_OBJ_FLAG_HIDDEN))lv_obj_remove_flag(controls,LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(controls,LV_OBJ_FLAG_HIDDEN);
}
dashboard_view dashboard_ui_create(lv_obj_t *screen,lv_event_cb_t home,lv_event_cb_t retry,lv_event_cb_t next,lv_event_cb_t swipe)
{
    base(screen);dashboard_view v={.screen=screen};
    lv_obj_remove_flag(screen,LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(screen,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen,swipe,LV_EVENT_GESTURE,NULL);
    v.arc=lv_arc_create(screen);lv_obj_set_size(v.arc,408,408);lv_obj_center(v.arc);
    lv_arc_set_rotation(v.arc,135);lv_arc_set_bg_angles(v.arc,0,270);lv_arc_set_range(v.arc,0,240);
    lv_arc_set_value(v.arc,0);lv_obj_remove_style(v.arc,NULL,LV_PART_KNOB);
    lv_obj_remove_flag(v.arc,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(v.arc,5,LV_PART_MAIN);lv_obj_set_style_arc_color(v.arc,lv_color_hex(0x242b32),LV_PART_MAIN);
    lv_obj_set_style_arc_width(v.arc,7,LV_PART_INDICATOR);lv_obj_set_style_arc_color(v.arc,lv_color_hex(0xef674e),LV_PART_INDICATOR);
    v.title=text(screen,"发动机转速",&lv_font_montserrat_26,0xf4f2ed,0,-132);
    v.mode=text(screen,"等待车辆数据",&lv_font_montserrat_16,0xef947a,0,-95);
    v.value=text(screen,"--",&lv_font_montserrat_48,0xffffff,0,-32);
    v.unit=text(screen,"rpm",&lv_font_montserrat_20,0xadb9c2,0,22);
    lv_obj_t *divider=lv_obj_create(screen);lv_obj_remove_style_all(divider);lv_obj_set_size(divider,180,1);
    lv_obj_remove_flag(divider,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(divider,LV_ALIGN_CENTER,0,52);lv_obj_set_style_bg_color(divider,lv_color_hex(0x30363d),0);lv_obj_set_style_bg_opa(divider,LV_OPA_COVER,0);
    v.detail=text(screen,"",&lv_font_montserrat_20,0xd6dce1,0,76);
    v.status=text(screen,"蓝牙启动中",&lv_font_montserrat_16,0x96a4af,0,111);
    lv_obj_set_width(v.status,310);lv_label_set_long_mode(v.status,LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(v.status,LV_TEXT_ALIGN_CENTER,0);
    v.controls=lv_obj_create(screen);lv_obj_remove_style_all(v.controls);
    lv_obj_set_size(v.controls,466,466);lv_obj_center(v.controls);
    lv_obj_remove_flag(v.controls,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    caption(key(v.controls,92,48,-98,150,0x161d24,home,false),LV_SYMBOL_HOME " 首页");
    caption(key(v.controls,92,48,0,150,0x29201c,retry,false),"重连");
    caption(key(v.controls,92,48,98,150,0x161d24,next,false),"下一页 " LV_SYMBOL_RIGHT);
    lv_obj_add_event_cb(screen,toggle_controls,LV_EVENT_CLICKED,v.controls);
    return v;
}
static lv_obj_t *home_pixel, *home_menu;
static void home_swipe(lv_event_t *event)
{
    int step=dashboard_swipe_step(event);
    if(!step)return;
    if(!lv_obj_has_flag(home_pixel,LV_OBJ_FLAG_HIDDEN)){
        lv_obj_add_flag(home_pixel,LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(home_menu,LV_OBJ_FLAG_HIDDEN);
        device_services_home_page_changed(false);
    } else {
        lv_obj_add_flag(home_menu,LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(home_pixel,LV_OBJ_FLAG_HIDDEN);
        device_services_home_page_changed(true);
    }
}
bool home_ui_pixel_visible(void)
{return home_pixel && !lv_obj_has_flag(home_pixel,LV_OBJ_FLAG_HIDDEN);}
lv_obj_t *home_ui_create(lv_event_cb_t dashboard,lv_event_cb_t map,lv_event_cb_t settings)
{
    lv_obj_t *screen=lv_obj_create(NULL);base(screen);
    lv_obj_add_flag(screen,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen,home_swipe,LV_EVENT_GESTURE,NULL);
    home_pixel=lv_obj_create(screen);lv_obj_remove_style_all(home_pixel);
    lv_obj_set_size(home_pixel,466,466);lv_obj_center(home_pixel);
    lv_obj_remove_flag(home_pixel,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(home_pixel,LV_OBJ_FLAG_HIDDEN);
    pixel_home_create(home_pixel);
    home_menu=lv_obj_create(screen);lv_obj_remove_style_all(home_menu);
    lv_obj_set_size(home_menu,466,466);lv_obj_center(home_menu);
    lv_obj_remove_flag(home_menu,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(home_menu,lv_color_hex(0x080b0e),0);
    lv_obj_set_style_bg_opa(home_menu,LV_OPA_COVER,0);
    lv_obj_t *o=key(home_menu,306,104,0,-56,0x29201c,dashboard,true);
    text(o,LV_SYMBOL_CHARGE,&lv_font_montserrat_26,0xef947a,-113,0);
    text(o,"OBD 实时仪表",&lv_font_montserrat_20,0xf4f2ed,5,-12);
    text(o,"车辆数据",&lv_font_montserrat_12,0xc7a99b,5,16);
    text(o,LV_SYMBOL_RIGHT,&lv_font_montserrat_16,0xef947a,128,0);
    o=key(home_menu,154,100,-81,64,0x162630,map,true);
    text(o,LV_SYMBOL_GPS,&lv_font_montserrat_24,0x8fc5dc,0,-21);
    text(o,"地图",&lv_font_montserrat_18,0xe3edf1,0,21);
    o=key(home_menu,154,100,81,64,0x171f26,settings,true);
    text(o,LV_SYMBOL_SETTINGS,&lv_font_montserrat_24,0xa8b3bd,0,-21);
    text(o,"设置",&lv_font_montserrat_18,0xe3edf1,0,21);
    return screen;
}
