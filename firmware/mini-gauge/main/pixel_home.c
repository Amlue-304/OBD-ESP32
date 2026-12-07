#include "pixel_home.h"
#include "clock_sync.h"
#include "cx_ble.h"
#include "obd_transport.h"
#include "pixel_mini_car.h"
#include "telemetry.h"
#include <stdio.h>
#include <string.h>

static lv_obj_t *page, *clock_face, *ready_face, *front_light, *rear_light;
static lv_obj_t *wheels[2];
static char clock_text[6] = "--:--";
static bool moving, vehicle_active;
static unsigned wheel_frame;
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

enum {
    CLOCK_DOT = 9,
    CLOCK_DIGIT_COLUMNS = 5,
    CLOCK_ROWS = 7,
    CLOCK_WIDTH = (4 * CLOCK_DIGIT_COLUMNS + 1 + 4) * CLOCK_DOT,
    CLOCK_HEIGHT = CLOCK_ROWS * CLOCK_DOT
};

static const uint8_t glyphs[12][CLOCK_ROWS] = {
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
    int glyph_x = bounds.x1;
    for (int digit = 0; digit < 5; digit++) {
        char character = clock_text[digit];
        bool colon = character == ':';
        unsigned index = character >= '0' && character <= '9' ? (unsigned)(character - '0') :
                         colon ? 10 : 11;
        int columns = colon ? 1 : CLOCK_DIGIT_COLUMNS;
        int first_col = colon ? CLOCK_DIGIT_COLUMNS / 2 : 0;
        for (int row = 0; row < CLOCK_ROWS; row++) {
            for (int col = 0; col < columns; col++) {
                if (!(glyphs[index][row] & (1U << (CLOCK_DIGIT_COLUMNS - 1 - first_col - col)))) continue;
                int x = glyph_x + col * CLOCK_DOT;
                int y = bounds.y1 + row * CLOCK_DOT;
                block(layer, (lv_area_t){x, y, x + CLOCK_DOT - 1, y + CLOCK_DOT - 1}, 0xeaf2f7, 0);
            }
        }
        glyph_x += (columns + 1) * CLOCK_DOT;
    }
}

static const uint8_t ready_glyphs[5][7] = {
    {30,17,17,30,20,18,17}, /* R */
    {31,16,16,30,16,16,31}, /* E */
    {14,17,17,31,17,17,17}, /* A */
    {30,17,17,17,17,17,30}, /* D */
    {17,17,10,4,4,4,4},     /* Y */
};

static void draw_ready(lv_event_t *event)
{
    lv_area_t bounds;
    lv_obj_get_coords(ready_face, &bounds);
    lv_layer_t *layer = lv_event_get_layer(event);
    for(int glyph=0;glyph<5;glyph++) for(int row=0;row<7;row++) for(int col=0;col<5;col++) {
        if(!(ready_glyphs[glyph][row] & (1U << (4-col))))continue;
        int x=bounds.x1+2+glyph*24+col*4;
        int y=bounds.y1+4+row*4;
        block(layer,(lv_area_t){x,y,x+3,y+3},0xb49b42,0);
    }
}

void pixel_home_create(lv_obj_t *parent)
{
    page = parent;
    lv_obj_set_style_bg_color(parent, lv_color_hex(0x07111c), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
    clock_face = plain(parent, CLOCK_WIDTH, CLOCK_HEIGHT, 0, -112);
    lv_obj_add_event_cb(clock_face, draw_clock, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_t *car = lv_image_create(parent);
    lv_image_set_src(car, &pixel_mini_car);
    lv_obj_align(car, LV_ALIGN_CENTER, 0, -7);
    lv_obj_remove_flag(car, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    for(int i=0;i<2;i++) {
        wheels[i]=lv_image_create(parent);
        lv_image_set_src(wheels[i],&pixel_mini_wheels[i][0]);
        lv_obj_align(wheels[i],LV_ALIGN_CENTER,i?102:-92,33);
        lv_obj_remove_flag(wheels[i],LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(wheels[i],LV_OBJ_FLAG_HIDDEN);
    }
    front_light = plain(parent, 10, 6, -130, -4);
    rear_light = plain(parent, 6, 17, 145, -2);
    lv_obj_set_style_bg_opa(front_light, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(rear_light, LV_OPA_COVER, 0);
    lv_obj_add_flag(front_light, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(rear_light, LV_OBJ_FLAG_HIDDEN);
    ready_face=plain(parent,120,36,0,115);
    lv_obj_add_event_cb(ready_face,draw_ready,LV_EVENT_DRAW_MAIN_END,NULL);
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
        double speed=0,rpm=0;
        bool linked=cx_ble_is_enabled() && cx_ble_status()==CX_STREAMING &&
                    obd_transport_snapshot(&sample);
        bool speed_fresh=linked && telemetry_get(&sample,METRIC_SPEED,now_ms,5000,&speed);
        bool rpm_fresh=linked && telemetry_get(&sample,METRIC_RPM,now_ms,5000,&rpm);
        bool was_moving=moving;
        moving=speed_fresh && speed>1.0;
        if(moving || (rpm_fresh && rpm>100.0))vehicle_active=true;
        else if(speed_fresh && rpm_fresh)vehicle_active=false;
        if(vehicle_active)lv_obj_add_flag(ready_face,LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(ready_face,LV_OBJ_FLAG_HIDDEN);
        if(moving!=was_moving)for(int i=0;i<2;i++) {
            if(moving)lv_obj_remove_flag(wheels[i],LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(wheels[i],LV_OBJ_FLAG_HIDDEN);
        }
        if(speed_fresh || rpm_fresh) {
            lv_obj_remove_flag(front_light,LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(rear_light,LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_color(front_light,lv_color_hex(0xffedb3),0);
            lv_obj_set_style_bg_color(rear_light,lv_color_hex(moving?0xa62b35:0xff4650),0);
        } else {
            lv_obj_add_flag(front_light,LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(rear_light,LV_OBJ_FLAG_HIDDEN);
        }
    }
    if(moving && now_ms-last_frame_ms >= 250) {
        last_frame_ms=now_ms;
        wheel_frame=(wheel_frame+1)%PIXEL_MINI_WHEEL_FRAME_COUNT;
        for(int i=0;i<2;i++)lv_image_set_src(wheels[i],&pixel_mini_wheels[i][wheel_frame]);
    }
}
