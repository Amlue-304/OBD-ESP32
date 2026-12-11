#include "ui_fonts.h"
#include "dashboard_ui.h"
#include "pixel_home.h"
#include "device_services.h"

#include <math.h>
#include <string.h>

enum { ARC_FRAME_MS = 20, SWEEP_RISE_MS = 620, SWEEP_HOLD_MS = 120,
       SLIDE_MS = 260, SLIDE_DISTANCE = 44, DOT_SIZE = 6, DOT_ACTIVE = 20, CONTROLS_HIDE_MS = 5000 };
#define GAUGE_ACCENT 0xef674e
#define GAUGE_BAND 0x3a1f1b /* Accent at ~20% over the background, drawn opaque. */
#define GAUGE_SIZE 408
#define GAUGE_START 135
#define GAUGE_SWEEP 270
/* Spring: omega 16 rad/s settles a step in about 0.3 s without overshoot. */
#define SPRING_OMEGA 16.0f
#define SPRING_STEP_S 0.005f

static void set_arc(dashboard_arc_motion *motion, float value)
{
    int32_t v = (int32_t)lroundf(LV_CLAMP(0.0f, value, (float)DASHBOARD_ARC_RANGE));
    if (lv_arc_get_value(motion->arc) != v) lv_arc_set_value(motion->arc, v);
    if (motion->band && lv_arc_get_value(motion->band) != v) lv_arc_set_value(motion->band, v);
}
/* 0..1 progress -> eased 0..1. */
static float ease_out(float t) { float r = 1.0f - t; return 1.0f - r * r; }
static float ease_in_out(float t) { return t < 0.5f ? 2 * t * t : 1.0f - 2 * (1.0f - t) * (1.0f - t); }

static void settle(dashboard_arc_motion *motion)
{
    motion->position = motion->target;
    motion->velocity = 0;
    motion->sweeping = false;
    set_arc(motion, motion->position);
    if (motion->timer) lv_timer_pause(motion->timer);
}

static void advance_arc(lv_timer_t *timer)
{
    dashboard_arc_motion *motion = lv_timer_get_user_data(timer);
    if (lv_obj_get_screen(motion->arc) != lv_screen_active() || device_screen_is_off()) {
        settle(motion);
        return;
    }
    uint32_t now = lv_tick_get();
    if (motion->sweeping) {
        uint32_t t = lv_tick_diff(now, motion->sweep_started_at);
        float full = DASHBOARD_ARC_RANGE, rest = motion->target;
        if (t < SWEEP_RISE_MS) set_arc(motion, full * ease_out((float)t / SWEEP_RISE_MS));
        else if (t < SWEEP_RISE_MS + SWEEP_HOLD_MS) set_arc(motion, full);
        else if (t < DASHBOARD_SWEEP_MS) {
            float fall = (float)(t - SWEEP_RISE_MS - SWEEP_HOLD_MS) / (DASHBOARD_SWEEP_MS - SWEEP_RISE_MS - SWEEP_HOLD_MS);
            set_arc(motion, full - (full - rest) * ease_in_out(fall));
        } else settle(motion);
        motion->last_frame = now;
        return;
    }
    float dt = lv_tick_diff(now, motion->last_frame) / 1000.0f;
    motion->last_frame = now;
    if (dt > 0.06f) dt = 0.06f;
    /* Critically damped spring, integrated in small fixed steps for stability. */
    while (dt > 0) {
        float h = dt < SPRING_STEP_S ? dt : SPRING_STEP_S;
        float accel = SPRING_OMEGA * SPRING_OMEGA * (motion->target - motion->position) -
                      2.0f * SPRING_OMEGA * motion->velocity;
        motion->velocity += accel * h;
        motion->position += motion->velocity * h;
        dt -= h;
    }
    if (fabsf(motion->target - motion->position) < 1.0f && fabsf(motion->velocity) < 20.0f) settle(motion);
    else set_arc(motion, motion->position);
}

static void run_timer(dashboard_arc_motion *motion)
{
    if (!lv_timer_get_paused(motion->timer)) return;
    motion->started_at = motion->last_frame = lv_tick_get();
    lv_timer_reset(motion->timer);
    lv_timer_resume(motion->timer);
}

void dashboard_arc_init(dashboard_arc_motion *motion, lv_obj_t *arc, lv_obj_t *band)
{
    *motion = (dashboard_arc_motion){.arc = arc, .band = band};
    lv_arc_set_range(arc, 0, DASHBOARD_ARC_RANGE);
    if (band) lv_arc_set_range(band, 0, DASHBOARD_ARC_RANGE);
    set_arc(motion, 0);
    motion->timer = lv_timer_create(advance_arc, ARC_FRAME_MS, motion);
    if (motion->timer) lv_timer_pause(motion->timer);
}

void dashboard_arc_sweep(dashboard_arc_motion *motion)
{
    motion->position = motion->velocity = motion->target = 0;
    motion->has_reading = false;
    set_arc(motion, 0);
    if (!motion->timer) return;
    motion->sweeping = true;
    motion->sweep_started_at = lv_tick_get();
    run_timer(motion);
}

void dashboard_arc_update(dashboard_arc_motion *motion, double max, double value, bool valid)
{
    valid = valid && max > 0;
    float target = valid ? (float)(LV_CLAMP(0.0, value / max, 1.0) * DASHBOARD_ARC_RANGE) : 0.0f;
    motion->has_reading = valid;
    if (motion->target == target && (motion->sweeping || !motion->timer || !lv_timer_get_paused(motion->timer) ||
                                      motion->position == target)) return;
    motion->target = target;
    if (motion->sweeping) return; /* The sweep lands on the latest reading. */
    if (!motion->timer) { settle(motion); return; }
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
/* Large overlay keys: shown by a tap, hidden by a tap on the backdrop or
 * after five seconds without a press. Swipes on the backdrop still turn pages. */
static void show_controls(lv_obj_t *controls,lv_timer_t *timer,bool show)
{
    if(!show){lv_obj_add_flag(controls,LV_OBJ_FLAG_HIDDEN);if(timer)lv_timer_pause(timer);return;}
    lv_obj_remove_flag(controls,LV_OBJ_FLAG_HIDDEN);
    if(timer){lv_timer_reset(timer);lv_timer_resume(timer);}
}
static void controls_timeout(lv_timer_t *timer){show_controls(lv_timer_get_user_data(timer),timer,false);}
static void toggle_controls(lv_event_t *event)
{
    if(lv_event_get_target(event)!=lv_event_get_current_target(event))return;
    lv_obj_t *controls=lv_event_get_user_data(event);
    lv_timer_t *timer=lv_obj_get_user_data(controls);
    show_controls(controls,timer,lv_obj_has_flag(controls,LV_OBJ_FLAG_HIDDEN));
}
static void hide_controls(lv_event_t *event)
{
    if(lv_event_get_target(event)!=lv_event_get_current_target(event))return;
    lv_obj_t *controls=lv_event_get_current_target(event);
    show_controls(controls,lv_obj_get_user_data(controls),false);
}
static void keep_controls(lv_event_t *event)
{
    lv_timer_t *timer=lv_event_get_user_data(event);
    if(timer)lv_timer_reset(timer);
}
static lv_obj_t *tile(lv_obj_t *controls,int w,int h,int x,int y,uint32_t color,uint32_t border,
                      const char *icon,uint32_t icon_color,const char *label,bool row,lv_event_cb_t cb)
{
    lv_obj_t *o=key(controls,w,h,x,y,color,cb,false);
    lv_obj_set_style_radius(o,row?h/2:28,0);lv_obj_set_style_border_color(o,lv_color_hex(border),0);
    lv_obj_set_style_border_width(o,2,0);
    lv_obj_set_style_bg_color(o,lv_color_lighten(lv_color_hex(color),40),LV_STATE_PRESSED);
    lv_obj_add_event_cb(o,keep_controls,LV_EVENT_CLICKED,lv_obj_get_user_data(controls));
    if(row){
        text(o,icon,&lv_font_montserrat_24,icon_color,-34,0);
        text(o,label,&lv_font_montserrat_24,0xf4f2ed,18,0);
    } else {
        text(o,icon,&lv_font_montserrat_32,icon_color,0,-17);
        text(o,label,&lv_font_montserrat_20,0xf4f2ed,0,24);
    }
    return o;
}
void dashboard_controls_show(dashboard_view *view,bool show)
{show_controls(view->controls,view->controls_timer,show);}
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
    v.band=gauge_arc(screen,13,GAUGE_BAND,LV_OPA_COVER,false);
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
    lv_obj_set_style_radius(v.controls,LV_RADIUS_CIRCLE,0);
    lv_obj_set_style_bg_color(v.controls,lv_color_hex(0x080b0e),0);lv_obj_set_style_bg_opa(v.controls,LV_OPA_80,0);
    lv_obj_remove_flag(v.controls,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(v.controls,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_GESTURE_BUBBLE);
    v.controls_timer=lv_timer_create(controls_timeout,CONTROLS_HIDE_MS,v.controls);
    if(v.controls_timer)lv_timer_pause(v.controls_timer);
    lv_obj_set_user_data(v.controls,v.controls_timer);
    lv_obj_add_event_cb(v.controls,hide_controls,LV_EVENT_SHORT_CLICKED,NULL);
    tile(v.controls,160,120,-90,8,0x161d24,0x2c343c,LV_SYMBOL_HOME,0xa8b3bd,"首页",false,home);
    tile(v.controls,160,120,90,8,0x161d24,0x2c343c,LV_SYMBOL_RIGHT,0xef947a,"下一页",false,next);
    tile(v.controls,212,72,0,138,0x2b1d18,0x5a3027,LV_SYMBOL_REFRESH,0xef947a,"重连",true,retry);
    lv_obj_add_event_cb(screen,toggle_controls,LV_EVENT_SHORT_CLICKED,v.controls);
    show_controls(v.controls,v.controls_timer,false);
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
    if(!view)return;
    /* Centre only the dots shown for this vehicle; skipped pages are hidden. */
    unsigned shown=0;
    while(shown<DASHBOARD_PAGE_DOTS&&!lv_obj_has_flag(view->dots[shown],LV_OBJ_FLAG_HIDDEN))shown++;
    place_dots(view,shown);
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
void dashboard_peak_marker(dashboard_view *view,double max,double value,bool valid)
{
    if(!valid||max<=0){lv_obj_add_flag(view->peak_dot,LV_OBJ_FLAG_HIDDEN);return;}
    value=LV_CLAMP(0.0,value,max);
    float angle=(GAUGE_START+(float)(GAUGE_SWEEP*value/max))*3.14159265f/180.0f;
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
static lv_obj_t *home_ring, *home_status;
/* Round watch-style keys: a large gauge dial with a live RPM ring, and a
 * row of two smaller dials below: the 0-100 timer and settings. All stay at least 100 px for gloved taps. */
static lv_obj_t *dial(lv_obj_t *parent,int size,int x,int y,uint32_t color,uint32_t border,lv_event_cb_t cb)
{
    lv_obj_t *o=key(parent,size,size,x,y,color,cb,true);
    lv_obj_set_style_radius(o,LV_RADIUS_CIRCLE,0);
    lv_obj_set_style_border_width(o,2,0);lv_obj_set_style_border_color(o,lv_color_hex(border),0);
    lv_obj_set_style_bg_color(o,lv_color_lighten(lv_color_hex(color),36),LV_STATE_PRESSED);
    lv_obj_set_style_border_color(o,lv_color_hex(GAUGE_ACCENT),LV_STATE_PRESSED);
    return o;
}
void home_ui_vehicle(const char *status,bool live,double rpm_fraction)
{
    if(!home_status)return;
    if(strcmp(lv_label_get_text(home_status),status))lv_label_set_text(home_status,status);
    lv_color_t color=lv_color_hex(live?0xf4f2ed:0x8f9ba5);
    if(!lv_color_eq(lv_obj_get_style_text_color(home_status,0),color))lv_obj_set_style_text_color(home_status,color,0);
    int32_t ring=live?(int32_t)lroundf((float)LV_CLAMP(0.0,rpm_fraction,1.0)*DASHBOARD_ARC_RANGE):0;
    if(lv_arc_get_value(home_ring)!=ring)lv_arc_set_value(home_ring,ring);
}
lv_obj_t *home_ui_create(lv_event_cb_t dashboard,lv_event_cb_t accel,lv_event_cb_t settings,lv_event_cb_t maze)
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
    /* Faint outer ring echoes the gauge face. */
    lv_obj_t *face=lv_arc_create(home_menu);lv_obj_set_size(face,440,440);lv_obj_center(face);
    lv_arc_set_bg_angles(face,0,360);lv_obj_remove_style(face,NULL,LV_PART_KNOB);
    lv_obj_remove_style(face,NULL,LV_PART_INDICATOR);lv_obj_remove_flag(face,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(face,2,LV_PART_MAIN);lv_obj_set_style_arc_color(face,lv_color_hex(0x161c22),LV_PART_MAIN);
    lv_obj_t *o=dial(home_menu,204,0,-14,0x15110f,0x3a2620,dashboard);
    home_ring=lv_arc_create(o);lv_obj_set_size(home_ring,176,176);lv_obj_center(home_ring);
    lv_arc_set_rotation(home_ring,GAUGE_START);lv_arc_set_bg_angles(home_ring,0,GAUGE_SWEEP);
    lv_arc_set_range(home_ring,0,DASHBOARD_ARC_RANGE);lv_arc_set_value(home_ring,0);
    lv_obj_remove_style(home_ring,NULL,LV_PART_KNOB);lv_obj_remove_flag(home_ring,LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(home_ring,LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_set_style_arc_width(home_ring,5,LV_PART_MAIN);lv_obj_set_style_arc_color(home_ring,lv_color_hex(0x2a201c),LV_PART_MAIN);
    lv_obj_set_style_arc_width(home_ring,5,LV_PART_INDICATOR);lv_obj_set_style_arc_color(home_ring,lv_color_hex(GAUGE_ACCENT),LV_PART_INDICATOR);
    text(o,LV_SYMBOL_CHARGE,&lv_font_montserrat_26,0xef947a,0,-44);
    text(o,"OBD 仪表",&lv_font_montserrat_24,0xf4f2ed,0,-4);
    home_status=text(o,"未连接",&lv_font_montserrat_16,0x8f9ba5,0,30);
    lv_obj_set_width(home_status,140);lv_label_set_long_mode(home_status,LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(home_status,LV_TEXT_ALIGN_CENTER,0);
    /* Three keys along the lower rim: 0-100 left, maze in the middle, settings right. */
    o=dial(home_menu,100,-105,112,0x15110f,0x3a2620,accel);
    text(o,"0-100",&lv_font_montserrat_20,0xef947a,0,-12);
    text(o,"加速",&lv_font_montserrat_16,0xd6dce1,0,18);
    o=dial(home_menu,100,105,112,0x141a20,0x2c343c,settings);
    text(o,LV_SYMBOL_SETTINGS,&lv_font_montserrat_24,0xa8b3bd,0,-12);
    text(o,"设置",&lv_font_montserrat_16,0xd6dce1,0,20);
    o=dial(home_menu,100,0,168,0x141a20,0x2c343c,maze);
    text(o,LV_SYMBOL_SHUFFLE,&lv_font_montserrat_24,0xa8b3bd,0,-12);
    text(o,"迷宫",&lv_font_montserrat_16,0xd6dce1,0,20);
    return screen;
}
