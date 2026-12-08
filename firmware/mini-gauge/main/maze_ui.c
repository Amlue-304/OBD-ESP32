#include "maze_ui.h"
#include "maze_logic.h"
#include "tilt_sensor.h"
#include "device_services.h"
#include "screen_care.h"
#include "ui_fonts.h"
#include "ui_updates.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "nvs.h"
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BOARD 466
#define TICK_MS 20
#define CALIBRATE_SAMPLES 25   /* half a second held still */
#define MAX_WALLS 320          /* merged rectangles; the hardest level uses about 160 */
#define ACCENT_SOFT 0xef947a
#define GOOD 0x6fd39a
#define TEXT_MAIN 0xf4f2ed
#define TEXT_DIM 0x8f9ba5
#define FLOOR 0x11171c
#define WALL 0xb87458

typedef enum { MENU, CALIBRATING, PLAYING, PAUSED, WON } game_state;
typedef enum { ACT_MENU, ACT_RESUME, ACT_AGAIN, ACT_HOME } card_action;
static const char *const LEVEL_NAMES[MAZE_LEVELS] = {"简单", "普通", "困难"};

static struct {
    lv_obj_t *screen, *menu, *subtitle, *level_keys[MAZE_LEVELS], *level_best[MAZE_LEVELS];
    lv_obj_t *board, *ball, *hole, *hint;
    lv_obj_t *card, *card_title, *card_detail, *card_keys[2], *card_labels[2];
    card_action card_actions[2];
    lv_event_cb_t home;
    lv_timer_t *timer;
    maze_state *maze;
    lv_area_t *walls;
    unsigned wall_count;
    maze_tilt tilt;
    maze_vec3 sum;
    unsigned samples;
    game_state state;
    maze_level level;
    uint32_t elapsed_ms, last_tick, best_ms[MAZE_LEVELS];
    bool sensor, moving, locked, new_record;
} g;

/* ---- storage ---- */
static void load_best(void)
{
#ifdef ESP_PLATFORM
    nvs_handle_t store;
    uint32_t stored[MAZE_LEVELS];
    size_t size = sizeof stored;
    if (nvs_open("maze", NVS_READONLY, &store) != ESP_OK) return;
    if (nvs_get_blob(store, "best", stored, &size) == ESP_OK && size == sizeof stored)
        memcpy(g.best_ms, stored, sizeof stored);
    nvs_close(store);
#endif
}
static void save_best(void)
{
#ifdef ESP_PLATFORM
    nvs_handle_t store;
    if (nvs_open("maze", NVS_READWRITE, &store) != ESP_OK) return;
    esp_err_t rc = nvs_set_blob(store, "best", g.best_ms, sizeof g.best_ms);
    if (rc == ESP_OK) rc = nvs_commit(store);
    nvs_close(store);
    if (rc != ESP_OK) ESP_LOGW("maze", "Best times not saved");
#endif
}
static void *alloc_zeroed(size_t size)
{
#ifdef ESP_PLATFORM
    void *p = heap_caps_calloc(1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p) return p;
#endif
    return calloc(1, size);
}
static uint32_t random_seed(void)
{
#ifdef ESP_PLATFORM
    return esp_random();
#else
    return 20261208u;
#endif
}

/* ---- widgets ---- */
static lv_obj_t *text(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color, int x, int y)
{
    lv_obj_t *o = lv_label_create(parent);
    lv_label_set_text(o, s);
    lv_obj_set_style_text_font(o, ui_font(font), 0);
    lv_obj_set_style_text_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(o, LV_ALIGN_CENTER, x, y);
    return o;
}
static lv_obj_t *key(lv_obj_t *parent, int w, int h, int x, int y, bool accent, lv_event_cb_t cb, void *data)
{
    lv_obj_t *o = lv_button_create(parent);
    lv_obj_set_size(o, w, h);
    lv_obj_align(o, LV_ALIGN_CENTER, x, y);
    lv_obj_set_style_radius(o, h / 2, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(accent ? 0x2b1d18 : 0x161d24), 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(accent ? 0x4a2c23 : 0x263039), LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(o, lv_color_hex(0x101418), LV_STATE_DISABLED);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(accent ? 0x5a3027 : 0x2c343c), 0);
    lv_obj_set_style_opa(o, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, data);
    return o;
}
static void format_time(char *out, size_t size, uint32_t ms)
{
    snprintf(out, size, "%u.%u 秒", (unsigned)(ms / 1000), (unsigned)(ms / 100 % 10));
}

/* ---- the round board ---- */
static void draw_walls(lv_event_t *e)
{
    if (!g.wall_count) return;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t origin, clip = layer->_clip_area;
    lv_obj_get_coords(g.board, &origin);
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = lv_color_hex(WALL);
    dsc.radius = 2;
    for (unsigned i = 0; i < g.wall_count; i++) {
        lv_area_t a = g.walls[i];
        a.x1 += origin.x1; a.x2 += origin.x1; a.y1 += origin.y1; a.y2 += origin.y1;
        if (a.x2 < clip.x1 || a.x1 > clip.x2 || a.y2 < clip.y1 || a.y1 > clip.y2) continue;
        lv_draw_rect(layer, &dsc, &a);
    }
}
static void place_ball(void)
{
    int x = (int)lroundf(g.maze->ball_x - g.maze->ball_r), y = (int)lroundf(g.maze->ball_y - g.maze->ball_r);
    if (lv_obj_get_x(g.ball) != x || lv_obj_get_y(g.ball) != y) lv_obj_set_pos(g.ball, x, y);
}
static bool layout_board(void)
{
    maze_state *m = g.maze;
    maze_rect *rects = alloc_zeroed(sizeof *rects * MAX_WALLS);
    if (!rects) return false;
    g.wall_count = maze_wall_rects(m, rects, MAX_WALLS);
    for (unsigned i = 0; i < g.wall_count; i++)
        g.walls[i] = (lv_area_t){(int32_t)lroundf(rects[i].x0), (int32_t)lroundf(rects[i].y0),
                                 (int32_t)lroundf(rects[i].x1) - 1, (int32_t)lroundf(rects[i].y1) - 1};
    free(rects);
    int hole = (int)lroundf(m->hole_r * 2), ball = (int)lroundf(m->ball_r * 2);
    lv_obj_set_size(g.hole, hole, hole);
    lv_obj_set_pos(g.hole, (int)lroundf((m->goal_col + 0.5f) * m->cell - m->hole_r),
                   (int)lroundf((m->goal_row + 0.5f) * m->cell - m->hole_r));
    lv_obj_set_size(g.ball, ball, ball);
    place_ball();
    lv_obj_invalidate(g.board);
    return true;
}

/* ---- cards ---- */
static void card_pressed(lv_event_t *e);
static void show_card(const char *title, const char *detail, const char *k0, card_action a0,
                      const char *k1, card_action a1)
{
    ui_label_text(g.card_title, title);
    ui_label_text(g.card_detail, detail);
    const char *labels[2] = {k0, k1};
    card_action actions[2] = {a0, a1};
    for (int i = 0; i < 2; i++) {
        g.card_actions[i] = actions[i];
        if (labels[i]) ui_label_text(g.card_labels[i], labels[i]);
        if (labels[i]) lv_obj_remove_flag(g.card_keys[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g.card_keys[i], LV_OBJ_FLAG_HIDDEN);
    }
    /* One key sits in the middle; two share the row. */
    lv_obj_align(g.card_keys[0], LV_ALIGN_CENTER, k1 ? -72 : 0, 60);
    lv_obj_remove_flag(g.card, LV_OBJ_FLAG_HIDDEN);
}
static void hide_card(void) { lv_obj_add_flag(g.card, LV_OBJ_FLAG_HIDDEN); }
static void show_lock_card(void)
{
    show_card("行驶中已暂停", "停车后再继续", "主页", ACT_HOME, NULL, ACT_HOME);
}

/* ---- states ---- */
static void update_menu(void)
{
    char best[32];
    for (int i = 0; i < MAZE_LEVELS; i++) {
        if (g.best_ms[i]) {
            char t[20];
            format_time(t, sizeof t, g.best_ms[i]);
            snprintf(best, sizeof best, "最佳 %s", t);
        } else snprintf(best, sizeof best, "还没有成绩");
        ui_label_text(g.level_best[i], best);
        if (g.sensor && !g.moving) lv_obj_remove_state(g.level_keys[i], LV_STATE_DISABLED);
        else lv_obj_add_state(g.level_keys[i], LV_STATE_DISABLED);
    }
    ui_label_text(g.subtitle, !g.sensor ? "未检测到陀螺仪" : g.moving ? "行驶中不可用，请先停车"
                                                                         : "倾斜屏幕，把小球滚进洞里");
}
static void show_menu(void)
{
    g.state = MENU;
    g.locked = false;
    hide_card();
    lv_obj_add_flag(g.board, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g.menu, LV_OBJ_FLAG_HIDDEN);
    update_menu();
}
static void calibrate(void)
{
    g.state = CALIBRATING;
    g.samples = 0;
    g.sum = (maze_vec3){0, 0, 0};
    hide_card();
    lv_obj_remove_flag(g.hint, LV_OBJ_FLAG_HIDDEN);
}
static void start_level(maze_level level)
{
    if (!g.maze || !g.sensor || g.moving) return;
    g.level = level;
    if (!maze_generate(g.maze, level, BOARD, random_seed()) || !layout_board()) { show_menu(); return; }
    g.elapsed_ms = 0;
    g.new_record = false;
    lv_obj_add_flag(g.menu, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g.board, LV_OBJ_FLAG_HIDDEN);
    calibrate();
}
static void pause_game(void)
{
    char t[20], detail[40];
    g.state = PAUSED;
    lv_obj_add_flag(g.hint, LV_OBJ_FLAG_HIDDEN);
    format_time(t, sizeof t, g.elapsed_ms);
    snprintf(detail, sizeof detail, "已用 %s", t);
    show_card("暂停", detail, "菜单", ACT_MENU, "继续", ACT_RESUME);
}
static void win(void)
{
    char t[20], detail[48];
    g.state = WON;
    uint32_t *best = &g.best_ms[g.level];
    g.new_record = !*best || g.elapsed_ms < *best;
    if (g.new_record) { *best = g.elapsed_ms; save_best(); }
    format_time(t, sizeof t, g.elapsed_ms);
    snprintf(detail, sizeof detail, g.new_record ? "用时 %s\n新纪录" : "用时 %s", t);
    show_card("完成！", detail, "菜单", ACT_MENU, "再来", ACT_AGAIN);
}

static void tick(lv_timer_t *timer)
{
    (void)timer;
    uint32_t now = lv_tick_get(), dt = now - g.last_tick;
    g.last_tick = now;
    if (g.state != CALIBRATING && g.state != PLAYING) return;
    if (device_screen_is_off()) { if (g.state == PLAYING) pause_game(); return; }
    maze_vec3 gravity;
    if (!tilt_sensor_read(&gravity.x, &gravity.y, &gravity.z)) return;
    if (g.state == CALIBRATING) {
        g.sum.x += gravity.x; g.sum.y += gravity.y; g.sum.z += gravity.z;
        if (++g.samples < CALIBRATE_SAMPLES) return;
        float n = (float)g.samples;
        if (!maze_tilt_calibrate(&g.tilt, (maze_vec3){g.sum.x / n, g.sum.y / n, g.sum.z / n})) {
            calibrate();
            return;
        }
        g.state = PLAYING;
        lv_obj_add_flag(g.hint, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (dt > 100) dt = TICK_MS;
    g.elapsed_ms += dt;
    float ax, ay;
    maze_tilt_apply(&g.tilt, gravity, &ax, &ay);
    /* Tilting counts as use, so the screen does not time out mid-game. */
    if (ax != 0 || ay != 0) screen_care_note_content();
    maze_step(g.maze, ax, ay, (float)dt / 1000.0f);
    place_ball();
    if (maze_won(g.maze)) win();
}

/* ---- events ---- */
static void level_pressed(lv_event_t *e) { start_level((maze_level)(intptr_t)lv_event_get_user_data(e)); }
static void home_pressed(lv_event_t *e) { if (g.home) g.home(e); }
static void board_pressed(lv_event_t *e)
{
    (void)e;
    if (g.state == PLAYING || g.state == CALIBRATING) pause_game();
}
static void card_pressed(lv_event_t *e)
{
    switch (g.card_actions[(intptr_t)lv_event_get_user_data(e)]) {
    case ACT_MENU: show_menu(); break;
    case ACT_RESUME: calibrate(); break;
    case ACT_AGAIN: start_level(g.level); break;
    case ACT_HOME: home_pressed(e); break;
    }
}
static void screen_loaded(lv_event_t *e)
{
    (void)e;
    g.sensor = tilt_sensor_start();
    if (!g.maze) g.maze = alloc_zeroed(sizeof *g.maze);
    if (!g.walls) g.walls = alloc_zeroed(sizeof *g.walls * MAX_WALLS);
    if (!g.maze || !g.walls) g.sensor = false;
    g.last_tick = lv_tick_get();
    if (!g.timer) g.timer = lv_timer_create(tick, TICK_MS, NULL);
    show_menu();
}
static void screen_unloaded(lv_event_t *e)
{
    (void)e;
    if (g.timer) { lv_timer_delete(g.timer); g.timer = NULL; }
    tilt_sensor_stop();
    g.state = MENU;
    g.wall_count = 0;
    free(g.maze); g.maze = NULL;
    free(g.walls); g.walls = NULL;
}

void maze_ui_set_moving(bool moving)
{
    if (moving == g.moving) return;
    g.moving = moving;
    if (g.state == MENU) { update_menu(); return; }
    if (moving) {
        if (g.state == CALIBRATING || g.state == PLAYING) {
            g.state = PAUSED;
            lv_obj_add_flag(g.hint, LV_OBJ_FLAG_HIDDEN);
        }
        g.locked = true;
        show_lock_card();
    } else if (g.locked) {
        g.locked = false;
        if (g.state == PAUSED) pause_game();
        else show_menu();
    }
}

lv_obj_t *maze_ui_create(lv_event_cb_t home)
{
    memset(&g, 0, sizeof g);
    g.home = home;
    load_best();
    lv_obj_t *s = g.screen = lv_obj_create(NULL);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(s, lv_color_hex(0x080b0e), 0);
    lv_obj_add_event_cb(s, screen_loaded, LV_EVENT_SCREEN_LOADED, NULL);
    lv_obj_add_event_cb(s, screen_unloaded, LV_EVENT_SCREEN_UNLOADED, NULL);

    g.menu = lv_obj_create(s);
    lv_obj_remove_style_all(g.menu);
    lv_obj_set_size(g.menu, BOARD, BOARD);
    lv_obj_center(g.menu);
    lv_obj_remove_flag(g.menu, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    text(g.menu, "倾斜迷宫", &lv_font_montserrat_26, TEXT_MAIN, 0, -150);
    g.subtitle = text(g.menu, "", &lv_font_montserrat_14, TEXT_DIM, 0, -114);
    for (int i = 0; i < MAZE_LEVELS; i++) {
        lv_obj_t *k = g.level_keys[i] = key(g.menu, 250, 60, 0, -58 + 70 * i, i == MAZE_NORMAL,
                                            level_pressed, (void *)(intptr_t)i);
        text(k, LEVEL_NAMES[i], &lv_font_montserrat_20, TEXT_MAIN, -72, 0);
        g.level_best[i] = text(k, "", &lv_font_montserrat_14, TEXT_DIM, 46, 0);
    }
    lv_obj_t *back = key(g.menu, 124, 62, 0, 158, false, home_pressed, NULL);
    text(back, LV_SYMBOL_HOME, &lv_font_montserrat_20, 0xa8b3bd, -30, 0);
    text(back, "主页", &lv_font_montserrat_20, TEXT_MAIN, 14, 0);

    g.board = lv_obj_create(s);
    lv_obj_remove_style_all(g.board);
    lv_obj_set_size(g.board, BOARD, BOARD);
    lv_obj_center(g.board);
    lv_obj_set_style_radius(g.board, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g.board, lv_color_hex(FLOOR), 0);
    lv_obj_set_style_bg_opa(g.board, LV_OPA_COVER, 0);
    lv_obj_remove_flag(g.board, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g.board, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(g.board, draw_walls, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(g.board, board_pressed, LV_EVENT_CLICKED, NULL);
    g.hole = lv_obj_create(g.board);
    lv_obj_remove_style_all(g.hole);
    lv_obj_set_style_radius(g.hole, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g.hole, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g.hole, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g.hole, 2, 0);
    lv_obj_set_style_border_color(g.hole, lv_color_hex(GOOD), 0);
    lv_obj_remove_flag(g.hole, LV_OBJ_FLAG_CLICKABLE);
    g.ball = lv_obj_create(g.board);
    lv_obj_remove_style_all(g.ball);
    lv_obj_set_style_radius(g.ball, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g.ball, lv_color_hex(ACCENT_SOFT), 0);
    lv_obj_set_style_bg_opa(g.ball, LV_OPA_COVER, 0);
    lv_obj_remove_flag(g.ball, LV_OBJ_FLAG_CLICKABLE);
    g.hint = text(g.board, "保持不动", &lv_font_montserrat_18, TEXT_MAIN, 0, 0);
    lv_obj_set_style_bg_color(g.hint, lv_color_hex(0x080b0e), 0);
    lv_obj_set_style_bg_opa(g.hint, LV_OPA_80, 0);
    lv_obj_set_style_pad_hor(g.hint, 16, 0);
    lv_obj_set_style_pad_ver(g.hint, 8, 0);
    lv_obj_set_style_radius(g.hint, 18, 0);

    g.card = lv_obj_create(s);
    lv_obj_set_size(g.card, 320, 230);
    lv_obj_center(g.card);
    lv_obj_set_style_radius(g.card, 30, 0);
    lv_obj_set_style_bg_color(g.card, lv_color_hex(0x15110f), 0);
    lv_obj_set_style_bg_opa(g.card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g.card, 2, 0);
    lv_obj_set_style_border_color(g.card, lv_color_hex(0x3a2620), 0);
    lv_obj_set_style_pad_all(g.card, 0, 0);
    lv_obj_remove_flag(g.card, LV_OBJ_FLAG_SCROLLABLE);
    g.card_title = text(g.card, "", &lv_font_montserrat_24, TEXT_MAIN, 0, -68);
    g.card_detail = text(g.card, "", &lv_font_montserrat_16, TEXT_DIM, 0, -16);
    for (int i = 0; i < 2; i++) {
        g.card_keys[i] = key(g.card, 128, 56, i ? 72 : -72, 60, i == 1, card_pressed, (void *)(intptr_t)i);
        g.card_labels[i] = text(g.card_keys[i], "", &lv_font_montserrat_20, TEXT_MAIN, 0, 0);
    }
    lv_obj_add_flag(g.card, LV_OBJ_FLAG_HIDDEN);
    return s;
}
