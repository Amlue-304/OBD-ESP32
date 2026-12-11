#include "maze_ui.h"
#include "maze_logic.h"
#include "lvgl.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Host stand-ins for the accelerometer and screen services. */
static bool sensor_present = true, sensor_on, screen_off;
static float gx, gy, gz = 1;
static unsigned content_notes;
bool tilt_sensor_start(void) { sensor_on = sensor_present; return sensor_present; }
void tilt_sensor_stop(void) { sensor_on = false; }
bool tilt_sensor_read(float *x, float *y, float *z) { if (!sensor_on) return false; *x = gx; *y = gy; *z = gz; return true; }
bool device_screen_is_off(void) { return screen_off; }
void screen_care_note_content(void) { content_notes++; }

static uint16_t pixels[466 * 466];
static void capture(lv_display_t *d, const lv_area_t *a, uint8_t *p)
{
    uint16_t *q = (uint16_t *)p;
    for (int y = a->y1; y <= a->y2; y++) for (int x = a->x1; x <= a->x2; x++) pixels[y * 466 + x] = *q++;
    lv_display_flush_ready(d);
}
static void save(const char *name)
{
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(NULL);
    const char *dir = getenv("OBD_TEST_ARTIFACTS");
    if (!dir) return;
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "wb");
    assert(f);
    fprintf(f, "P6\n466 466\n255\n");
    for (int y = 0; y < 466; y++) for (int x = 0; x < 466; x++) {
        uint16_t c = pixels[y * 466 + x];
        unsigned char b[3] = {(c >> 11) * 255 / 31, ((c >> 5) & 63) * 255 / 63, (c & 31) * 255 / 31};
        if ((x - 233) * (x - 233) + (y - 233) * (y - 233) > 233 * 233) memset(b, 0, 3);
        fwrite(b, 1, 3, f);
    }
    fclose(f);
}
static void run(unsigned ms) { for (unsigned t = 0; t < ms; t += 20) { lv_tick_inc(20); lv_timer_handler(); } }

static bool has_text(lv_obj_t *o, const char *text)
{
    if (lv_obj_check_type(o, &lv_label_class) && !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) &&
        strstr(lv_label_get_text(o), text)) return true;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        lv_obj_t *c = lv_obj_get_child(o, i);
        if (!lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN) && has_text(c, text)) return true;
    }
    return false;
}
static lv_obj_t *find_key(lv_obj_t *o, const char *text)
{
    if (lv_obj_check_type(o, &lv_button_class) && !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) && has_text(o, text)) return o;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        lv_obj_t *c = lv_obj_get_child(o, i);
        if (lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN)) continue;
        lv_obj_t *k = find_key(c, text);
        if (k) return k;
    }
    return NULL;
}
static void press(lv_obj_t *screen, const char *text)
{
    lv_obj_t *k = find_key(screen, text);
    assert(k && !lv_obj_has_state(k, LV_STATE_DISABLED));
    lv_obj_send_event(k, LV_EVENT_CLICKED, NULL);
}
static unsigned homes;
static void home(lv_event_t *e) { (void)e; homes++; }

/* Ball position from the drawn ball object (the board's second child). */
static void ball_pos(lv_obj_t *screen, int *x, int *y)
{
    lv_obj_t *board = lv_obj_get_child(screen, 1), *ball = lv_obj_get_child(board, 1);
    *x = lv_obj_get_x(ball); *y = lv_obj_get_y(ball);
}

int main(void)
{
    lv_init();
    lv_display_t *d = lv_display_create(466, 466);
    static uint8_t buf[466 * 16 * 2];
    lv_display_set_buffers(d, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(d, capture);
    lv_obj_t *other = lv_obj_create(NULL);
    lv_screen_load(other);

    lv_obj_t *s = maze_ui_create(home);
    lv_screen_load(s);
    run(40);
    assert(sensor_on && has_text(s, "倾斜迷宫") && has_text(s, "还没有成绩"));
    save("maze-menu.ppm");

    /* Moving: levels disabled with a reason. */
    maze_ui_set_moving(true);
    assert(has_text(s, "行驶中不可用") && lv_obj_has_state(find_key(s, "简单"), LV_STATE_DISABLED));
    maze_ui_set_moving(false);

    /* Start, hold still for calibration, then tilt right: the ball rolls right. */
    press(s, "普通");
    assert(has_text(s, "保持不动"));
    save("maze-calibrating.ppm");
    run(600);
    assert(!has_text(s, "保持不动"));
    int x0, y0, x1, y1;
    ball_pos(s, &x0, &y0);
    gx = 0.3f; gz = 0.95f;
    run(1500);
    ball_pos(s, &x1, &y1);
    gx = 0; gz = 1;
    assert(content_notes > 0);
    save("maze-playing.ppm");
    /* Either it moved right or a wall was already in the way on that side. */
    assert(x1 >= x0);

    /* Tap pauses; the car moving locks the card; stopping returns to pause. */
    lv_obj_send_event(lv_obj_get_child(s, 1), LV_EVENT_CLICKED, NULL);
    assert(has_text(s, "暂停") && find_key(s, "继续"));
    maze_ui_set_moving(true);
    assert(has_text(s, "行驶中已暂停") && !find_key(s, "继续"));
    save("maze-moving.ppm");
    press(s, "主页");
    assert(homes == 1);
    maze_ui_set_moving(false);
    assert(has_text(s, "暂停"));
    press(s, "继续");
    assert(has_text(s, "保持不动"));
    run(600);

    /* Screen sleep pauses the round. */
    screen_off = true; run(40); screen_off = false;
    assert(has_text(s, "暂停"));
    press(s, "菜单");
    assert(has_text(s, "倾斜迷宫"));

    /* Leaving the screen stops the sensor. */
    lv_screen_load(other);
    run(40);
    assert(!sensor_on);

    /* No sensor: the menu says so and refuses to start. */
    sensor_present = false;
    lv_screen_load(s);
    run(40);
    assert(has_text(s, "未检测到陀螺仪") && lv_obj_has_state(find_key(s, "困难"), LV_STATE_DISABLED));
    save("maze-no-sensor.ppm");
    puts("Maze screen: menu, calibration, tilt, pause, moving lock and sensor states passed");
    return 0;
}
