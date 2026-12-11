#include "pixel_home.h"
#include "clock_sync.h"
#include "cx_ble.h"
#include "obd_transport.h"
#include "pixel_mini_car.h"
#include "telemetry.h"
#include <stdio.h>
#include <string.h>

static lv_obj_t *page, *clock_face, *ready_face, *front_light, *rear_light, *car, *exhaust;
static lv_obj_t *wheels[2];
static char clock_text[6] = "--:--";
static bool moving, vehicle_active;
static unsigned wheel_frame;
static int bob;
static double speed_kmh;
static int64_t last_sample_ms = -1000, last_frame_ms, exhaust_ms;

/* The scene is always driving: wheels turn, lamps are lit, the body rides on its
 * springs and exhaust puffs leave the tail pipe. Real speed only makes the wheels faster. */
enum {
    CAR_Y = -7,
    BOB_PIXELS = 3,                  /* one art pixel */
    BOB_PERIOD_MS = 420, BOB_UP_MS = 120,
    WHEEL_FRAME_MS = 45, WHEEL_FRAME_MIN_MS = 25,
    /* Tail pipe and the puff area, relative to the car's top-left corner. */
    EXHAUST_X = 303, EXHAUST_Y = 74, EXHAUST_W = 84, EXHAUST_H = 45,
    /* Lamp patches: size and centre offset from the car's centre. */
    HEADLAMP_W = 10, HEADLAMP_H = 6, HEADLAMP_DX = -130, HEADLAMP_DY = 3,
    TAILLAMP_W = 6, TAILLAMP_H = 17, TAILLAMP_DX = 145, TAILLAMP_DY = 5,
    PIPE_X = 3, PIPE_Y = 40,
    PUFFS = 5, PUFF_LIFE_MS = 1000, PUFF_BLOCK = 3,
};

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

static void draw_exhaust(lv_event_t *event)
{
    lv_area_t bounds;
    lv_obj_get_coords(exhaust, &bounds);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_color_t smoke = lv_color_hex(0xd4dde6), sky = lv_color_hex(0x07111c);
    for (int i = 0; i < PUFFS; i++) {
        int age = (int)((exhaust_ms + i * PUFF_LIFE_MS / PUFFS) % PUFF_LIFE_MS);
        int t = age * 100 / PUFF_LIFE_MS;                       /* 0..99 */
        int r = 1 + t * 4 / 100;                                /* radius in blocks */
        int cx = bounds.x1 + PIPE_X + t * (EXHAUST_W - 24) / 100 + (i & 1) * PUFF_BLOCK;
        int cy = bounds.y1 + PIPE_Y - t * 22 / 100 - (i % 3) * PUFF_BLOCK;
        uint32_t c = lv_color_to_u32(lv_color_mix(sky, smoke, (uint8_t)(t * 230 / 100))) & 0xffffff;
        for (int by = -r; by <= r; by++) for (int bx = -r; bx <= r; bx++) {
            if (bx * bx + by * by > r * r) continue;
            int x = cx + bx * PUFF_BLOCK, y = cy + by * PUFF_BLOCK;
            block(layer, (lv_area_t){x, y, x + PUFF_BLOCK - 1, y + PUFF_BLOCK - 1}, c, 0);
        }
    }
}

static void place_body(void)
{
    lv_obj_align(car, LV_ALIGN_CENTER, 0, CAR_Y - bob);
    lv_obj_align_to(front_light, car, LV_ALIGN_CENTER, HEADLAMP_DX, HEADLAMP_DY);
    lv_obj_align_to(rear_light, car, LV_ALIGN_CENTER, TAILLAMP_DX, TAILLAMP_DY);
    lv_obj_align_to(exhaust, car, LV_ALIGN_TOP_LEFT, EXHAUST_X, EXHAUST_Y);
}

void pixel_home_create(lv_obj_t *parent)
{
    page = parent;
    lv_obj_set_style_bg_color(parent, lv_color_hex(0x07111c), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
    clock_face = plain(parent, CLOCK_WIDTH, CLOCK_HEIGHT, 0, -112);
    lv_obj_add_event_cb(clock_face, draw_clock, LV_EVENT_DRAW_MAIN_END, NULL);
    car = lv_image_create(parent);
    lv_image_set_src(car, &pixel_mini_car);
    lv_obj_align(car, LV_ALIGN_CENTER, 0, CAR_Y);
    lv_obj_remove_flag(car, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    for(int i=0;i<2;i++) {
        wheels[i]=lv_image_create(parent);
        lv_image_set_src(wheels[i],&pixel_mini_wheels[i][0]);
        lv_obj_align_to(wheels[i],car,LV_ALIGN_TOP_LEFT,
                        i?PIXEL_MINI_REAR_WHEEL_X:PIXEL_MINI_FRONT_WHEEL_X,
                        i?PIXEL_MINI_REAR_WHEEL_Y:PIXEL_MINI_FRONT_WHEEL_Y);
        lv_obj_remove_flag(wheels[i],LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    }
    front_light = plain(parent, HEADLAMP_W, HEADLAMP_H, 0, 0);
    rear_light = plain(parent, TAILLAMP_W, TAILLAMP_H, 0, 0);
    lv_obj_set_style_bg_opa(front_light, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(rear_light, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(front_light, lv_color_hex(0xffedb3), 0);
    lv_obj_set_style_bg_color(rear_light, lv_color_hex(0xff4650), 0);
    ready_face=plain(parent,120,36,0,115);
    lv_obj_add_event_cb(ready_face,draw_ready,LV_EVENT_DRAW_MAIN_END,NULL);
    exhaust = plain(parent, EXHAUST_W, EXHAUST_H, 0, 0);
    lv_obj_add_event_cb(exhaust, draw_exhaust, LV_EVENT_DRAW_MAIN_END, NULL);
    place_body();
}

void pixel_home_animate(int64_t now_ms)
{
    if(!page || lv_screen_active() != lv_obj_get_screen(page) ||
       lv_obj_has_flag(page, LV_OBJ_FLAG_HIDDEN)) return;
    /* Faster than walking pace at any speed; quicker still above 60 km/h. */
    int frame_ms = speed_kmh > 60.0 ? (int)(WHEEL_FRAME_MS * 60.0 / speed_kmh) : WHEEL_FRAME_MS;
    if(frame_ms < WHEEL_FRAME_MIN_MS) frame_ms = WHEEL_FRAME_MIN_MS;
    if(now_ms-last_frame_ms >= frame_ms) {
        last_frame_ms=now_ms;
        wheel_frame=(wheel_frame+1)%PIXEL_MINI_WHEEL_FRAME_COUNT;
        for(int i=0;i<2;i++)lv_image_set_src(wheels[i],&pixel_mini_wheels[i][wheel_frame]);
    }
    int up = (now_ms % BOB_PERIOD_MS) < BOB_UP_MS ? BOB_PIXELS : 0;
    if(up != bob) { bob = up; place_body(); }
    exhaust_ms = now_ms;
    lv_obj_invalidate(exhaust);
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
        speed_kmh=moving?speed:0;
        /* Tail lamp dims to a running light while the car moves, brake-bright when it stops. */
        if(moving!=was_moving)
            lv_obj_set_style_bg_color(rear_light,lv_color_hex(moving?0xa62b35:0xff4650),0);
    }
}
