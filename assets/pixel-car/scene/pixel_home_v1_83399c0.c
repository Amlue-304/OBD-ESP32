#include "pixel_home.h"
#include "clock_sync.h"
#include "cx_ble.h"
#include "obd_transport.h"
#include "pixel_mini_car.h"
#include "telemetry.h"
#include "ui_fonts.h"
#include "ui_updates.h"
#include <stdio.h>
#include <string.h>

static lv_obj_t *page, *clock_face, *speed_label, *front_light, *rear_light;
static lv_obj_t *front_wheel, *rear_wheel, *road;
static char clock_text[6] = "--:--";
static bool moving;
static unsigned wheel_phase;
static int64_t last_sample_ms = -1000, last_frame_ms;

static lv_obj_t *plain(lv_obj_t *parent, int width, int height, int x, int y)
{
    lv_obj_t *object = lv_obj_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(object, width, height);
    lv_obj_align(object, LV_ALIGN_CENTER, x, y);
    return object;
}

static void block(lv_layer_t *layer, lv_area_t area, uint32_t color, int radius)
{
    lv_draw_rect_dsc_t draw;
    lv_draw_rect_dsc_init(&draw);
    draw.bg_color = lv_color_hex(color);
    draw.bg_opa = LV_OPA_COVER;
    draw.radius = radius;
    lv_draw_rect(layer, &draw, &area);
}

static const uint8_t glyphs[12][7] = {
    {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14},
    {14,17,1,2,4,8,31}, {30,1,1,14,1,1,30},
    {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
    {14,16,16,30,17,17,14}, {31,1,2,4,8,8,8},
    {14,17,17,14,17,17,14}, {14,17,17,15,1,1,14},
    {0,0,4,0,4,0,0}, {0,0,0,31,0,0,0}
};

static void draw_clock(lv_event_t *event)
{
    lv_area_t bounds;
    lv_obj_get_coords(clock_face, &bounds);
    lv_layer_t *layer = lv_event_get_layer(event);
    for(int digit=0; digit<5; digit++) {
        char character = clock_text[digit];
        unsigned index = character >= '0' && character <= '9' ? (unsigned)(character - '0') :
                         character == ':' ? 10 : 11;
        for(int row=0; row<7; row++) for(int col=0; col<5; col++) {
            if(!(glyphs[index][row] & (1U << (4-col)))) continue;
            int x = bounds.x1 + 16 + digit * 30 + col * 5;
            int y = bounds.y1 + 4 + row * 5;
            block(layer, (lv_area_t){x,y,x+4,y+4}, 0xeaf2f7, 0);
        }
    }
}

static void draw_wheel(lv_event_t *event)
{
    lv_obj_t *object = lv_event_get_current_target(event);
    lv_area_t bounds;
    lv_obj_get_coords(object, &bounds);
    int x = bounds.x1 + 16, y = bounds.y1 + 16;
    lv_layer_t *layer = lv_event_get_layer(event);
    block(layer, (lv_area_t){x-13,y-13,x+12,y+12}, 0x16181b, LV_RADIUS_CIRCLE);
    lv_draw_line_dsc_t spoke;
    lv_draw_line_dsc_init(&spoke);
    spoke.color = lv_color_hex(0xc7c9c6);
    spoke.width = 3;
    if(wheel_phase & 1) {
        spoke.p1 = (lv_point_precise_t){x-8,y-8};spoke.p2 = (lv_point_precise_t){x+8,y+8};lv_draw_line(layer,&spoke);
        spoke.p1 = (lv_point_precise_t){x-8,y+8};spoke.p2 = (lv_point_precise_t){x+8,y-8};lv_draw_line(layer,&spoke);
    } else {
        spoke.p1 = (lv_point_precise_t){x-11,y};spoke.p2 = (lv_point_precise_t){x+11,y};lv_draw_line(layer,&spoke);
        spoke.p1 = (lv_point_precise_t){x,y-11};spoke.p2 = (lv_point_precise_t){x,y+11};lv_draw_line(layer,&spoke);
    }
    block(layer, (lv_area_t){x-3,y-3,x+2,y+2}, 0x3c4042, 0);
}

static void draw_road(lv_event_t *event)
{
    lv_area_t bounds;
    lv_obj_get_coords(road, &bounds);
    lv_layer_t *layer = lv_event_get_layer(event);
    block(layer, (lv_area_t){bounds.x1,bounds.y1+7,bounds.x2,bounds.y1+8}, 0x263542, 0);
    if(!moving) return;
    for(int i=0;i<5;i++) {
        int x = bounds.x1 + 16 + i*55 - (int)(wheel_phase%4)*12;
        if(x < bounds.x1 || x+22 > bounds.x2) continue;
        block(layer, (lv_area_t){x,bounds.y1+2,x+22,bounds.y1+4}, 0x688ca7, 0);
    }
}

void pixel_home_create(lv_obj_t *parent)
{
    page = parent;
    lv_obj_set_style_bg_color(parent, lv_color_hex(0x07111c), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
    clock_face = plain(parent, 180, 43, 0, -115);
    lv_obj_add_event_cb(clock_face, draw_clock, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_t *car = lv_image_create(parent);
    lv_image_set_src(car, &pixel_mini_car);
    lv_obj_align(car, LV_ALIGN_CENTER, 0, -7);
    lv_obj_remove_flag(car, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    road = plain(parent, 290, 13, 0, 79);
    lv_obj_add_event_cb(road, draw_road, LV_EVENT_DRAW_MAIN_END, NULL);
    front_wheel = plain(parent, 32, 32, -107, 31);
    rear_wheel = plain(parent, 32, 32, 113, 31);
    lv_obj_add_event_cb(front_wheel, draw_wheel, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_add_event_cb(rear_wheel, draw_wheel, LV_EVENT_DRAW_MAIN_END, NULL);
    front_light = plain(parent, 10, 6, -156, -4);
    rear_light = plain(parent, 6, 17, 159, -2);
    lv_obj_set_style_bg_opa(front_light, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(rear_light, LV_OPA_COVER, 0);
    lv_obj_add_flag(front_light, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(rear_light, LV_OBJ_FLAG_HIDDEN);
    speed_label = lv_label_create(parent);
    lv_obj_set_style_text_font(speed_label, ui_font(&lv_font_montserrat_20), 0);
    lv_obj_set_style_text_color(speed_label, lv_color_hex(0xc8d7e2), 0);
    lv_label_set_text(speed_label, "等待 OBD 车速");
    lv_obj_align(speed_label, LV_ALIGN_CENTER, 0, 112);
    lv_obj_t *hint = lv_label_create(parent);
    lv_obj_set_style_text_font(hint, ui_font(&lv_font_montserrat_14), 0);
    lv_obj_set_style_text_color(hint, lv_color_hex(0x8ea5b7), 0);
    lv_label_set_text(hint, "左看 OBD / 地图 / 设置");
    lv_obj_align(hint, LV_ALIGN_CENTER, 0, 149);
}

void pixel_home_tick(int64_t now_ms)
{
    if(!page || lv_screen_active() != lv_obj_get_screen(page) ||
       lv_obj_has_flag(page, LV_OBJ_FLAG_HIDDEN)) return;
    int64_t local_seconds;
    char time_text[6] = "--:--";
    if(clock_sync_local_seconds(&local_seconds)) {
        unsigned minute = (unsigned)((local_seconds % 86400 + 86400) % 86400 / 60);
        snprintf(time_text, sizeof(time_text), "%02u:%02u", minute / 60, minute % 60);
    }
    if(strcmp(clock_text,time_text)) {
        memcpy(clock_text,time_text,sizeof(clock_text));
        lv_obj_invalidate(clock_face);
    }
    if(now_ms-last_sample_ms >= 1000) {
        last_sample_ms=now_ms;
        telemetry sample;
        double speed;
        bool fresh=cx_ble_is_enabled() && cx_ble_status()==CX_STREAMING &&
                   obd_transport_snapshot(&sample) &&
                   telemetry_get(&sample,METRIC_SPEED,now_ms,5000,&speed);
        bool was_moving=moving;
        moving=fresh && speed>1.0;
        char text[40];
        if(fresh)snprintf(text,sizeof(text),"车速  %.0f km/h",speed);
        else snprintf(text,sizeof(text),"等待 OBD 车速");
        ui_label_text(speed_label,text);
        if(fresh) {
            lv_obj_remove_flag(front_light,LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(rear_light,LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_color(front_light,lv_color_hex(0xffedb3),0);
            lv_obj_set_style_bg_color(rear_light,lv_color_hex(moving?0xa62b35:0xff4650),0);
        } else {
            lv_obj_add_flag(front_light,LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(rear_light,LV_OBJ_FLAG_HIDDEN);
        }
        if(moving!=was_moving)lv_obj_invalidate(road);
    }
    if(moving && now_ms-last_frame_ms >= 250) {
        last_frame_ms=now_ms;
        wheel_phase++;
        lv_obj_invalidate(front_wheel);
        lv_obj_invalidate(rear_wheel);
        lv_obj_invalidate(road);
    }
}
