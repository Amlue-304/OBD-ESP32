#include "pixel_home.h"
#include "cx_ble.h"
#include "obd_transport.h"
#include "pixel_mini_car.h"
#include "telemetry.h"

static lv_obj_t *page, *front_light, *rear_light, *car, *exhaust;
static lv_obj_t *wheels[2];
static bool moving;
static unsigned wheel_frame;
static int bob;
static double speed_kmh;
static int64_t last_sample_ms = -1000, last_frame_ms, exhaust_ms;

/* The home is just the car, always driving: wheels turn, lamps are lit, the body
 * rides on its springs and exhaust puffs leave the tail pipe. Real speed only makes
 * the wheels faster. The car sits a little left of centre so the smoke stays on screen. */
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
    /* Lamp patches: size and centre offset from the car's centre. */
    HEADLAMP_W = S(10), HEADLAMP_H = S(6), HEADLAMP_DX = S(-130), HEADLAMP_DY = S(3),
    TAILLAMP_W = S(6), TAILLAMP_H = S(17), TAILLAMP_DX = S(145), TAILLAMP_DY = S(5),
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
    lv_obj_align(car, LV_ALIGN_CENTER, CAR_X, CAR_Y - bob);
    lv_obj_align_to(front_light, car, LV_ALIGN_CENTER, HEADLAMP_DX, HEADLAMP_DY);
    lv_obj_align_to(rear_light, car, LV_ALIGN_CENTER, TAILLAMP_DX, TAILLAMP_DY);
    lv_obj_align_to(exhaust, car, LV_ALIGN_TOP_LEFT, EXHAUST_X, EXHAUST_Y);
}

void pixel_home_create(lv_obj_t *parent)
{
    page = parent;
    lv_obj_set_style_bg_color(parent, lv_color_hex(0x07111c), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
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
    front_light = plain(parent, HEADLAMP_W, HEADLAMP_H, 0, 0);
    rear_light = plain(parent, TAILLAMP_W, TAILLAMP_H, 0, 0);
    lv_obj_set_style_bg_opa(front_light, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(rear_light, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(front_light, lv_color_hex(0xffedb3), 0);
    lv_obj_set_style_bg_color(rear_light, lv_color_hex(0xff4650), 0);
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
            lv_obj_set_style_bg_color(rear_light,lv_color_hex(moving?0xa62b35:0xff4650),0);
    }
}
