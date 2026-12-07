#include "ui_fonts.h"
#include "dashboard_ui.h"
#include "pixel_home.h"
#include "device_services.h"

#include <math.h>

enum { ARC_FRAME_MS = 30, ARC_SETTLE_MS = 240, SWEEP_RISE_MS = 620, SWEEP_HOLD_MS = 120,
       SLIDE_MS = 260, SLIDE_DISTANCE = 44, DOT_SIZE = 6, DOT_ACTIVE = 20 };
#define GAUGE_ACCENT 0xef674e
#define GAUGE_SIZE 408
#define GAUGE_START 135
#define GAUGE_SWEEP 270

static void set_arc(dashboard_arc_motion *motion, int32_t value)
{
    lv_arc_set_value(motion->arc, value);
    if (motion->band) lv_arc_set_value(motion->band, value);
}
static void set_range(dashboard_arc_motion *motion, int32_t max)
{
    lv_arc_set_range(motion->arc, 0, max);
    if (motion->band) lv_arc_set_range(motion->band, 0, max);
}
/* 0..1024 progress -> eased 0..1024. */
static int32_t ease_out(int32_t t) { int32_t r = 1024 - t; return 1024 - r * r / 1024; }
static int32_t ease_in_out(int32_t t)
{
    return t < 512 ? 2 * t * t / 1024 : 1024 - 2 * (1024 - t) * (1024 - t) / 1024;
}

static void advance_arc(lv_timer_t *timer)
{
    dashboard_arc_motion *motion = lv_timer_get_user_data(timer);
    if (lv_obj_get_screen(motion->arc) != lv_screen_active() || device_screen_is_off()) {
        motion->has_reading = false;
        motion->sweeping = false;
        lv_timer_pause(timer);
        return;
    }
    int32_t max = lv_arc_get_max_value(motion->arc);
    if (motion->sweeping) {
        uint32_t t = lv_tick_elaps(motion->sweep_started_at);
        int32_t rest = motion->has_reading ? motion->target_value : 0;
        if (t < SWEEP_RISE_MS) set_arc(motion, max * ease_out((int32_t)(t * 1024 / SWEEP_RISE_MS)) / 1024);
        else if (t < SWEEP_RISE_MS + SWEEP_HOLD_MS) set_arc(motion, max);
        else if (t < DASHBOARD_SWEEP_MS) {
            int32_t fall = (int32_t)((t - SWEEP_RISE_MS - SWEEP_HOLD_MS) * 1024 /
                                     (DASHBOARD_SWEEP_MS - SWEEP_RISE_MS - SWEEP_HOLD_MS));
            set_arc(motion, max - (int32_t)((int64_t)(max - rest) * ease_in_out(fall) / 1024));
        } else {
            motion->sweeping = false;
            set_arc(motion, rest);
            lv_timer_pause(timer);
        }
        return;
    }
    uint32_t elapsed = lv_tick_elaps(motion->started_at);
    if (elapsed >= ARC_SETTLE_MS) {
        set_arc(motion, motion->target_value);
        lv_timer_pause(timer);
        return;
    }

    /* Ease out from the last visible value using elapsed time, even if a frame was delayed. */
    int32_t remaining = ARC_SETTLE_MS - (int32_t)elapsed;
    int64_t delta = (int64_t)motion->target_value - motion->start_value;
    int32_t value = motion->target_value -
        (int32_t)(delta * remaining * remaining / (ARC_SETTLE_MS * ARC_SETTLE_MS));
    set_arc(motion, value);
}

static void run_timer(dashboard_arc_motion *motion)
{
    if (lv_timer_get_paused(motion->timer)) {
        lv_timer_reset(motion->timer);
        lv_timer_resume(motion->timer);
    }
}

void dashboard_arc_init(dashboard_arc_motion *motion, lv_obj_t *arc, lv_obj_t *band)
{
    *motion = (dashboard_arc_motion){.arc = arc, .band = band};
    motion->timer = lv_timer_create(advance_arc, ARC_FRAME_MS, motion);
    if (motion->timer) lv_timer_pause(motion->timer);
}

void dashboard_arc_sweep(dashboard_arc_motion *motion, int32_t max)
{
    if (lv_arc_get_max_value(motion->arc) != max) set_range(motion, max);
    set_arc(motion, 0);
    motion->has_reading = false;
    motion->target_value = 0;
    if (!motion->timer) return;
    motion->sweeping = true;
    motion->sweep_started_at = lv_tick_get();
    run_timer(motion);
}

void dashboard_arc_update(dashboard_arc_motion *motion, int32_t max, int32_t value, bool valid)
{
    int32_t old_max = lv_arc_get_max_value(motion->arc);
    bool range_changed = old_max != max;
    value = valid ? LV_CLAMP(0, value, max) : 0;
    if (range_changed) {
        /* Keep the needle where it is visually, then ease to the new reading. */
        int32_t shown = old_max > 0 ? (int32_t)((int64_t)lv_arc_get_value(motion->arc) * max / old_max) : 0;
        bool had_reading = motion->has_reading;
        motion->sweeping = false;
        set_range(motion, max);
        set_arc(motion, shown);
        motion->has_reading = valid;
        motion->target_value = value;
        if (!motion->timer || !had_reading || shown == value) {
            if (motion->timer) lv_timer_pause(motion->timer);
            set_arc(motion, value);
            return;
        }
        motion->start_value = shown;
        motion->started_at = lv_tick_get();
        run_timer(motion);
        return;
    }
    if (motion->sweeping) {
        /* The sweep lands on the latest reading. */
        motion->has_reading = valid;
        motion->target_value = value;
        return;
    }
    if (!motion->has_reading || !valid || !motion->timer) {
        if (motion->timer) lv_timer_pause(motion->timer);
        motion->has_reading = valid;
        motion->target_value = value;
        set_arc(motion, value);
        return;
    }
    if (motion->target_value == value) return;

    motion->start_value = lv_arc_get_value(motion->arc);
    motion->target_value = value;
    motion->started_at = lv_tick_get();
    run_timer(motion);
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
static lv_obj_t *gauge_arc(lv_obj_t *screen,int width,uint32_t color,lv_opa_t opa,bool track)
{
    lv_obj_t *a=lv_arc_create(screen);lv_obj_set_size(a,GAUGE_SIZE,GAUGE_SIZE);lv_obj_center(a);
    lv_arc_set_rotation(a,GAUGE_START);lv_arc_set_bg_angles(a,0,GAUGE_SWEEP);lv_arc_set_range(a,0,240);
    lv_arc_set_value(a,0);lv_obj_remove_style(a,NULL,LV_PART_KNOB);
    lv_obj_remove_flag(a,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(a,5,LV_PART_MAIN);lv_obj_set_style_arc_color(a,lv_color_hex(0x242b32),LV_PART_MAIN);
    lv_obj_set_style_arc_opa(a,track?LV_OPA_COVER:LV_OPA_TRANSP,LV_PART_MAIN);
    lv_obj_set_style_arc_width(a,width,LV_PART_INDICATOR);lv_obj_set_style_arc_color(a,lv_color_hex(color),LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(a,opa,LV_PART_INDICATOR);lv_obj_set_style_arc_rounded(a,track,LV_PART_INDICATOR);
    return a;
}
/* Content is a compact box so a page slide only redraws the readings, not the ring. */
enum { CONTENT_W = 330, CONTENT_H = 292, CONTENT_Y = -18 };
static lv_obj_t *reading(lv_obj_t *content,const char *s,const lv_font_t *font,uint32_t color,int y)
{return text(content,s,font,color,0,y-CONTENT_Y);}
static void slide_exec(void *object,int32_t progress)
{
    lv_obj_t *content=object;
    int32_t step=(int32_t)(intptr_t)lv_obj_get_user_data(content);
    lv_obj_set_style_translate_x(content,step*SLIDE_DISTANCE*(1024-progress)/1024,0);
    lv_obj_set_style_text_opa(content,(lv_opa_t)(progress*255/1024),0);
    lv_obj_t *divider=lv_obj_get_child(content,-1);
    lv_obj_set_style_bg_opa(divider,(lv_opa_t)(progress*255/1024),0);
}
static void dot_width(void *dot,int32_t width){lv_obj_set_width(dot,width);}
dashboard_view dashboard_ui_create(lv_obj_t *screen,lv_event_cb_t home,lv_event_cb_t retry,lv_event_cb_t next,lv_event_cb_t swipe)
{
    base(screen);dashboard_view v={.screen=screen};
    lv_obj_remove_flag(screen,LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_flag(screen,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(screen,swipe,LV_EVENT_GESTURE,NULL);
    /* Static tick ring inside the arc: 27 steps, a major tick every third. */
    v.scale=lv_scale_create(screen);lv_obj_set_size(v.scale,376,376);lv_obj_center(v.scale);
    lv_scale_set_mode(v.scale,LV_SCALE_MODE_ROUND_INNER);
    lv_scale_set_angle_range(v.scale,GAUGE_SWEEP);lv_scale_set_rotation(v.scale,GAUGE_START);
    lv_scale_set_total_tick_count(v.scale,28);lv_scale_set_major_tick_every(v.scale,3);
    lv_scale_set_label_show(v.scale,false);
    lv_obj_remove_flag(v.scale,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_arc_width(v.scale,0,LV_PART_MAIN);
    lv_obj_set_style_length(v.scale,5,LV_PART_ITEMS);lv_obj_set_style_line_width(v.scale,2,LV_PART_ITEMS);
    lv_obj_set_style_line_color(v.scale,lv_color_hex(0x2c343c),LV_PART_ITEMS);
    lv_obj_set_style_length(v.scale,11,LV_PART_INDICATOR);lv_obj_set_style_line_width(v.scale,3,LV_PART_INDICATOR);
    lv_obj_set_style_line_color(v.scale,lv_color_hex(0x56616b),LV_PART_INDICATOR);
    v.band=gauge_arc(screen,22,GAUGE_ACCENT,LV_OPA_20,false);
    v.arc=gauge_arc(screen,7,GAUGE_ACCENT,LV_OPA_COVER,true);
    v.peak_dot=lv_obj_create(screen);lv_obj_remove_style_all(v.peak_dot);lv_obj_set_size(v.peak_dot,12,12);
    lv_obj_set_style_radius(v.peak_dot,LV_RADIUS_CIRCLE,0);lv_obj_set_style_bg_opa(v.peak_dot,LV_OPA_COVER,0);
    lv_obj_set_style_bg_color(v.peak_dot,lv_color_hex(0xffd7c9),0);
    lv_obj_set_style_border_width(v.peak_dot,2,0);lv_obj_set_style_border_color(v.peak_dot,lv_color_hex(0x080b0e),0);
    lv_obj_remove_flag(v.peak_dot,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);lv_obj_add_flag(v.peak_dot,LV_OBJ_FLAG_HIDDEN);
    v.content=lv_obj_create(screen);lv_obj_remove_style_all(v.content);
    lv_obj_set_size(v.content,CONTENT_W,CONTENT_H);lv_obj_align(v.content,LV_ALIGN_CENTER,0,CONTENT_Y);
    lv_obj_remove_flag(v.content,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    v.title=reading(v.content,"发动机转速",&lv_font_montserrat_26,0xf4f2ed,-128);
    v.mode=reading(v.content,"等待车辆数据",&lv_font_montserrat_16,0xef947a,-93);
    v.value=reading(v.content,"--",&lv_font_montserrat_48,0xffffff,-34);
    v.unit=reading(v.content,"rpm",&lv_font_montserrat_20,0x8f9ba5,18);
    v.detail=reading(v.content,"",&lv_font_montserrat_20,0xd6dce1,72);
    v.peak=reading(v.content,"",&lv_font_montserrat_16,0xef947a,104);
    v.divider=lv_obj_create(v.content);lv_obj_remove_style_all(v.divider);lv_obj_set_size(v.divider,160,2);
    lv_obj_remove_flag(v.divider,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(v.divider,LV_ALIGN_CENTER,0,46-CONTENT_Y);lv_obj_set_style_radius(v.divider,1,0);
    lv_obj_set_style_bg_color(v.divider,lv_color_hex(0x2c343c),0);lv_obj_set_style_bg_opa(v.divider,LV_OPA_COVER,0);
    v.status=text(screen,"蓝牙启动中",&lv_font_montserrat_16,0x96a4af,0,111);
    lv_obj_set_width(v.status,310);lv_label_set_long_mode(v.status,LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(v.status,LV_TEXT_ALIGN_CENTER,0);
    /* Page dots sit below the arc ends, clear of the control keys. */
    for(unsigned i=0;i<DASHBOARD_PAGE_DOTS;i++){
        lv_obj_t *d=lv_obj_create(screen);lv_obj_remove_style_all(d);v.dots[i]=d;
        lv_obj_set_size(d,DOT_SIZE,DOT_SIZE);lv_obj_set_style_radius(d,LV_RADIUS_CIRCLE,0);
        lv_obj_set_style_bg_opa(d,LV_OPA_COVER,0);lv_obj_set_style_bg_color(d,lv_color_hex(0x343d46),0);
        lv_obj_remove_flag(d,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    }
    v.controls=lv_obj_create(screen);lv_obj_remove_style_all(v.controls);
    lv_obj_set_size(v.controls,466,466);lv_obj_center(v.controls);
    lv_obj_remove_flag(v.controls,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    caption(key(v.controls,92,48,-98,150,0x161d24,home,false),LV_SYMBOL_HOME " 首页");
    caption(key(v.controls,92,48,0,150,0x29201c,retry,false),"重连");
    caption(key(v.controls,92,48,98,150,0x161d24,next,false),"下一页 " LV_SYMBOL_RIGHT);
    lv_obj_add_event_cb(screen,toggle_controls,LV_EVENT_SHORT_CLICKED,v.controls);
    dashboard_show_page(&v,0,DASHBOARD_PAGE_DOTS,0);
    return v;
}
static void place_dots(dashboard_view *view,unsigned count)
{
    /* Lay out from current widths so the row stays centred while a dot grows. */
    int32_t total=0,gap=8;
    for(unsigned i=0;i<count;i++)total+=lv_obj_get_style_width(view->dots[i],0)+(i?gap:0);
    int32_t x=-total/2;
    for(unsigned i=0;i<count;i++){
        int32_t w=lv_obj_get_style_width(view->dots[i],0);
        lv_obj_align(view->dots[i],LV_ALIGN_CENTER,x+w/2,196);x+=w+gap;
    }
}
static void dot_anim(void *dot,int32_t width)
{
    dot_width(dot,width);
    dashboard_view *view=lv_obj_get_user_data(dot);
    if(view)place_dots(view,DASHBOARD_PAGE_DOTS);
}
void dashboard_show_page(dashboard_view *view,unsigned index,unsigned count,int step)
{
    if(count>DASHBOARD_PAGE_DOTS)count=DASHBOARD_PAGE_DOTS;
    unsigned previous=view->page;view->page=index;
    for(unsigned i=0;i<DASHBOARD_PAGE_DOTS;i++){
        lv_obj_t *d=view->dots[i];
        if(i>=count){lv_obj_add_flag(d,LV_OBJ_FLAG_HIDDEN);continue;}
        lv_obj_remove_flag(d,LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(d,lv_color_hex(i==index?GAUGE_ACCENT:0x343d46),0);
        int32_t target=i==index?DOT_ACTIVE:DOT_SIZE;
        lv_anim_delete(d,dot_anim);
        if(step&&(i==index||i==previous)&&lv_obj_get_style_width(d,0)!=target){
            lv_obj_set_user_data(d,view);
            lv_anim_t a;lv_anim_init(&a);lv_anim_set_var(&a,d);lv_anim_set_exec_cb(&a,dot_anim);
            lv_anim_set_values(&a,lv_obj_get_style_width(d,0),target);lv_anim_set_duration(&a,SLIDE_MS);
            lv_anim_set_path_cb(&a,lv_anim_path_ease_out);lv_anim_start(&a);
        } else lv_obj_set_width(d,target);
    }
    place_dots(view,count);
    lv_anim_delete(view->content,slide_exec);
    if(!step){slide_exec(view->content,1024);return;}
    lv_obj_set_user_data(view->content,(void*)(intptr_t)(step>0?1:-1));
    lv_anim_t a;lv_anim_init(&a);lv_anim_set_var(&a,view->content);lv_anim_set_exec_cb(&a,slide_exec);
    lv_anim_set_values(&a,0,1024);lv_anim_set_duration(&a,SLIDE_MS);lv_anim_set_path_cb(&a,lv_anim_path_ease_out);
    slide_exec(view->content,0);lv_anim_start(&a);
}
void dashboard_peak_marker(dashboard_view *view,int32_t max,int32_t value,bool valid)
{
    if(!valid||max<=0){lv_obj_add_flag(view->peak_dot,LV_OBJ_FLAG_HIDDEN);return;}
    value=LV_CLAMP(0,value,max);
    float angle=(GAUGE_START+(float)GAUGE_SWEEP*value/max)*3.14159265f/180.0f;
    float radius=GAUGE_SIZE/2.0f-3.5f;
    lv_obj_align(view->peak_dot,LV_ALIGN_CENTER,(int32_t)lroundf(cosf(angle)*radius),(int32_t)lroundf(sinf(angle)*radius));
    lv_obj_remove_flag(view->peak_dot,LV_OBJ_FLAG_HIDDEN);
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
lv_obj_t *home_ui_create(lv_event_cb_t dashboard,lv_event_cb_t settings)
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
    o=key(home_menu,306,100,0,64,0x171f26,settings,true);
    text(o,LV_SYMBOL_SETTINGS,&lv_font_montserrat_24,0xa8b3bd,0,-21);
    text(o,"设置",&lv_font_montserrat_18,0xe3edf1,0,21);
    return screen;
}
