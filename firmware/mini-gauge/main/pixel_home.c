#include "pixel_home.h"
#include "cx_ble.h"
#include "obd_transport.h"
#include "pixel_backgrounds.h"
#include "pixel_mini_car.h"
#include "telemetry.h"
#include <stdlib.h>

static lv_obj_t *page, *front_light, *rear_light, *car, *exhaust, *backdrop;
static unsigned background;
static void (*background_changed)(unsigned);
static lv_point_t press_point;
static double travel;                  /* scenery travel in ms at cruising pace */
static int64_t last_scroll_ms = -1;
static lv_obj_t *wheels[2];
static bool moving;
static unsigned wheel_frame;
static int bob;
static double speed_kmh, shown_kmh;   /* OBD speed, and the eased speed the scene shows */
static int64_t last_animate_ms = -1;
static int64_t last_sample_ms = -1000, last_frame_ms, exhaust_ms;

/* The home is the car on the road. Lamps stay lit and the exhaust idles; the
 * wheels, the body's bounce and the scenery follow the real OBD speed, eased so
 * the pace changes smoothly. Without speed data the car is parked. The car sits a little left of centre so the smoke stays on screen. */
#define S(v) ((v) * PIXEL_MINI_SCALE_PERCENT / 100)   /* sizes measured on the 138 px car */
enum {
    CAR_X = -14, CAR_Y = 4,
    BOB_PIXELS = 3,
    BOB_PERIOD_MS = 420, BOB_UP_MS = 120,
    WHEEL_FRAME_MS = 45, WHEEL_FRAME_MIN_MS = 25,
    /* Puff area around the tail pipe, relative to the car's top-left corner. The JCW's
     * pipes sit in the middle of the rear bumper, so in side view the smoke comes from
     * under the back of the bumper, behind the body. */
    PIPE_X = 3, PIPE_Y = 40,
    EXHAUST_X = S(312) - PIPE_X, EXHAUST_Y = S(119) - PIPE_Y, EXHAUST_W = 84, EXHAUST_H = 45,
    PUFFS = 5, PUFF_LIFE_MS = 1000, PUFF_BLOCK = 3,
    SCROLL_FRAME_MS = 40,              /* scenery moves at 25 fps */
    TAP_SLOP = 16,                     /* a press that moves further is a swipe */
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

static void draw_exhaust(lv_event_t *event)
{
    lv_area_t bounds;
    lv_obj_get_coords(exhaust, &bounds);
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_draw_rect_dsc_t draw;
    lv_draw_rect_dsc_init(&draw);
    draw.bg_color = lv_color_hex(0xd4dde6);
    for (int i = 0; i < PUFFS; i++) {
        int age = (int)((exhaust_ms + i * PUFF_LIFE_MS / PUFFS) % PUFF_LIFE_MS);
        int t = age * 100 / PUFF_LIFE_MS;                       /* 0..99 */
        int r = 1 + t * 4 / 100;                                /* radius in blocks */
        int cx = bounds.x1 + PIPE_X + t * (EXHAUST_W - 24) / 100 + (i & 1) * PUFF_BLOCK;
        int cy = bounds.y1 + PIPE_Y - t * 22 / 100 - (i % 3) * PUFF_BLOCK;
        draw.bg_opa = (lv_opa_t)(230 - t * 200 / 100);       /* fades over any background */
        for (int by = -r; by <= r; by++) for (int bx = -r; bx <= r; bx++) {
            if (bx * bx + by * by > r * r) continue;
            int x = cx + bx * PUFF_BLOCK, y = cy + by * PUFF_BLOCK;
            lv_area_t area = {x, y, x + PUFF_BLOCK - 1, y + PUFF_BLOCK - 1};
            lv_draw_rect(layer, &draw, &area);
        }
    }
}

static void place_body(void)
{
    lv_obj_align(car, LV_ALIGN_CENTER, CAR_X, CAR_Y - bob);
    lv_obj_align_to(front_light, car, LV_ALIGN_TOP_LEFT, PIXEL_MINI_HEADLAMP_X, PIXEL_MINI_HEADLAMP_Y);
    lv_obj_align_to(rear_light, car, LV_ALIGN_TOP_LEFT, PIXEL_MINI_TAILLAMP_X, PIXEL_MINI_TAILLAMP_Y);
    lv_obj_align_to(exhaust, car, LV_ALIGN_TOP_LEFT, EXHAUST_X, EXHAUST_Y);
}

/* Background: sky gradient as a style, scenery layers as images that scroll at
 * their own speed behind the car (parallax). The car faces left, so the
 * scenery runs to the right. A tiled layer shifts its image
 * offset; a layer with a period is a row of small copies that move, so only the
 * copies redraw. */
enum { MAX_SCENERY = 16 };
static lv_obj_t *scenery[MAX_SCENERY];
static uint8_t scenery_layer[MAX_SCENERY], scenery_copy[MAX_SCENERY];
static unsigned scenery_count;

static void scroll_scenery(void)
{
    const pixel_background_t *bg = &pixel_backgrounds[background];
    for (unsigned i = 0; i < scenery_count; i++) {
        const pixel_background_layer_t *l = &bg->layers[scenery_layer[i]];
        if (!l->speed) continue;
        int64_t moved = (int64_t)(travel * l->speed / 1000);
        if (!l->period) {
            int32_t offset = (int32_t)(moved % (int32_t)l->image.header.w);
            if (lv_image_get_offset_x(scenery[i]) != offset) lv_image_set_offset_x(scenery[i], offset);
        } else {
            int32_t x = (int32_t)((scenery_copy[i] - 1) * l->period) + (int32_t)(moved % l->period);
            if (lv_obj_get_x(scenery[i]) != x) lv_obj_set_x(scenery[i], x);
        }
    }
}

static void show_background(void)
{
    const pixel_background_t *bg = &pixel_backgrounds[background];
    lv_obj_set_style_bg_color(page, lv_color_hex(bg->sky_top), 0);
    lv_obj_set_style_bg_grad_color(page, lv_color_hex(bg->sky_bottom), 0);
    lv_obj_set_style_bg_grad_dir(page, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_stop(page, 0, 0);
    lv_obj_set_style_bg_grad_stop(page, PIXEL_BACKGROUND_ROAD_TOP * 255 / 466, 0);
    lv_obj_clean(backdrop);
    scenery_count = 0;
    for (unsigned n = 0; n < bg->layer_count; n++) {
        const pixel_background_layer_t *l = &bg->layers[n];
        unsigned copies = l->period && l->speed ? 466 / l->period + 2 : 1;
        for (unsigned c = 0; c < copies && scenery_count < MAX_SCENERY; c++) {
            lv_obj_t *o = lv_image_create(backdrop);
            lv_image_set_src(o, &l->image);
            lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
            if (!l->period) {                        /* tiles across the whole screen */
                lv_image_set_inner_align(o, LV_IMAGE_ALIGN_TILE);
                lv_obj_set_size(o, 466, (int32_t)l->image.header.h);
                lv_obj_set_pos(o, 0, l->y);
            } else if (!l->speed) {                  /* a fixed object such as the sun */
                lv_obj_align(o, LV_ALIGN_TOP_MID, 0, l->y);
            } else {
                lv_obj_set_pos(o, (int32_t)(c * l->period), l->y);
            }
            scenery[scenery_count] = o;
            scenery_layer[scenery_count] = (uint8_t)n;
            scenery_copy[scenery_count++] = (uint8_t)c;
        }
    }
    scroll_scenery();
}

static void background_press(lv_event_t *event)
{
    lv_indev_t *input = lv_indev_active();
    if (!input) return;
    lv_point_t point;
    lv_indev_get_point(input, &point);
    if (lv_event_get_code(event) == LV_EVENT_PRESSED) { press_point = point; return; }
    if (abs(point.x - press_point.x) > TAP_SLOP || abs(point.y - press_point.y) > TAP_SLOP) return;
    pixel_home_set_background((background + 1) % PIXEL_BACKGROUND_COUNT);
    if (background_changed) background_changed(background);
}

void pixel_home_set_background(unsigned index)
{
    background = index < PIXEL_BACKGROUND_COUNT ? index : 0;
    if (backdrop) show_background();
}

unsigned pixel_home_background(void) { return background; }

void pixel_home_on_background_change(void (*changed)(unsigned)) { background_changed = changed; }

void pixel_home_create(lv_obj_t *parent)
{
    page = parent;
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
    /* A tap on the scene switches the background; swipes still change pages. */
    lv_obj_add_flag(parent, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(parent, background_press, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(parent, background_press, LV_EVENT_SHORT_CLICKED, NULL);
    backdrop = plain(parent, 466, 466, 0, 0);
    exhaust = plain(parent, EXHAUST_W, EXHAUST_H, 0, 0);
    lv_obj_add_event_cb(exhaust, draw_exhaust, LV_EVENT_DRAW_MAIN_END, NULL);
    car = lv_image_create(parent);
    lv_image_set_src(car, &pixel_mini_car);
    lv_obj_align(car, LV_ALIGN_CENTER, CAR_X, CAR_Y);
    lv_obj_remove_flag(car, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    for(int i=0;i<2;i++) {
        wheels[i]=lv_image_create(parent);
        lv_image_set_src(wheels[i],&pixel_mini_wheels[i][0]);
        lv_obj_align_to(wheels[i],car,LV_ALIGN_TOP_LEFT,
                        i?PIXEL_MINI_REAR_WHEEL_X:PIXEL_MINI_FRONT_WHEEL_X,
                        i?PIXEL_MINI_REAR_WHEEL_Y:PIXEL_MINI_FRONT_WHEEL_Y);
        lv_obj_remove_flag(wheels[i],LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    }
    /* Lit lamps with a soft pixel glow and a headlight beam; the tail lamp is
     * brake-bright while stopped and a running light while moving. */
    front_light = lv_image_create(parent);
    lv_image_set_src(front_light, &pixel_mini_headlamp);
    rear_light = lv_image_create(parent);
    lv_image_set_src(rear_light, &pixel_mini_taillamp[1]);
    lv_obj_remove_flag(front_light, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(rear_light, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    place_body();
    show_background();
}

void pixel_home_animate(int64_t now_ms)
{
    if(!page || lv_screen_active() != lv_obj_get_screen(page) ||
       lv_obj_has_flag(page, LV_OBJ_FLAG_HIDDEN)) return;
    int64_t dt = last_animate_ms < 0 ? 0 : now_ms - last_animate_ms;
    if (dt < 0 || dt > 1000) dt = 0;
    last_animate_ms = now_ms;
    /* Ease towards the sampled speed (about half a second) so the scene speeds up
     * and slows down like the car rather than jumping once a second. */
    shown_kmh += (speed_kmh - shown_kmh) * (dt > 500 ? 1.0 : (double)dt / 500.0);
    if (shown_kmh < 0.5 && speed_kmh < 0.5) shown_kmh = 0;
    if (shown_kmh >= 0.5) {
        /* One wheel frame every 45 ms at 60 km/h, proportionally slower below. */
        int frame_ms = (int)(WHEEL_FRAME_MS * 60.0 / shown_kmh);
        if (frame_ms < WHEEL_FRAME_MIN_MS) frame_ms = WHEEL_FRAME_MIN_MS;
        if (now_ms - last_frame_ms >= frame_ms) {
            last_frame_ms = now_ms;
            /* Driving left: the wheels turn anticlockwise, so the frames run backwards. */
            wheel_frame = (wheel_frame + PIXEL_MINI_WHEEL_FRAME_COUNT - 1) % PIXEL_MINI_WHEEL_FRAME_COUNT;
            for (int i = 0; i < 2; i++) lv_image_set_src(wheels[i], &pixel_mini_wheels[i][wheel_frame]);
        }
    }
    /* The body rides the road only while moving; parked, it sits still. */
    int up = shown_kmh >= 3.0 && (now_ms % BOB_PERIOD_MS) < BOB_UP_MS ? BOB_PIXELS : 0;
    if (up != bob) { bob = up; place_body(); }
    exhaust_ms = now_ms;
    lv_obj_invalidate(exhaust);
    if (last_scroll_ms < 0) last_scroll_ms = now_ms;
    if (now_ms - last_scroll_ms >= SCROLL_FRAME_MS) {
        /* Layer speeds are set for 60 km/h; the scenery moves in proportion. */
        travel += (double)(now_ms - last_scroll_ms) * shown_kmh / 60.0;
        last_scroll_ms = now_ms;
        scroll_scenery();
    }
}

void pixel_home_tick(int64_t now_ms)
{
    if(!page || lv_screen_active() != lv_obj_get_screen(page) ||
       lv_obj_has_flag(page, LV_OBJ_FLAG_HIDDEN)) return;
    if(now_ms-last_sample_ms >= 1000) {
        last_sample_ms=now_ms;
        telemetry sample;
        double speed=0;
        bool linked=cx_ble_is_enabled() && cx_ble_status()==CX_STREAMING &&
                    obd_transport_snapshot(&sample);
        bool speed_fresh=linked && telemetry_get(&sample,METRIC_SPEED,now_ms,5000,&speed);
        bool was_moving=moving;
        moving=speed_fresh && speed>1.0;
        speed_kmh=moving?speed:0;
        /* Tail lamp dims to a running light while the car moves, brake-bright when it stops. */
        if(moving!=was_moving)
            lv_image_set_src(rear_light,&pixel_mini_taillamp[moving?0:1]);
    }
}
