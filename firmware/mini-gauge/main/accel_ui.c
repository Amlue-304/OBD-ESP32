#define _POSIX_C_SOURCE 200809L /* gmtime_r */
#include "accel_ui.h"
#include "dashboard_ui.h"
#include "ui_fonts.h"
#include "ui_updates.h"
#include "screen_care.h"

#include <stdio.h>
#include <time.h>

#define ACCENT 0xef674e
#define ACCENT_SOFT 0xef947a
#define GOOD 0x6fd39a
#define TEXT_MAIN 0xf4f2ed
#define TEXT_DIM 0x8f9ba5
enum { RING = 408, ROWS = ACCEL_RECORD_LIMIT, ROW_GAP = 25, ROW_TOP = -116, CONFIRM_MS = 3000 };

static lv_obj_t *screen, *arc, *status, *time_label, *unit, *speed, *info, *panel, *empty, *clear_label;
static lv_obj_t *rows[ROWS][3];
static lv_timer_t *confirm_timer;
static lv_event_cb_t clear_cb;
static dashboard_arc_motion motion;

static lv_obj_t *text(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color, int x, int y)
{
    lv_obj_t *o = lv_label_create(parent);
    lv_label_set_text(o, s);
    lv_obj_set_style_text_font(o, ui_font(font), 0);
    lv_obj_set_style_text_color(o, lv_color_hex(color), 0);
    lv_obj_align(o, LV_ALIGN_CENTER, x, y);
    return o;
}
static lv_obj_t *ring(lv_obj_t *parent, int width, uint32_t color, bool track)
{
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_set_size(a, RING, RING);
    lv_obj_center(a);
    lv_arc_set_rotation(a, 135);
    lv_arc_set_bg_angles(a, 0, 270);
    lv_arc_set_value(a, 0);
    lv_obj_remove_style(a, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(a, 5, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, lv_color_hex(0x242b32), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(a, track ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(a, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(a, lv_color_hex(color), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(a, track, LV_PART_INDICATOR);
    return a;
}
/* Pill keys at the bottom, inside the round edge and at least 60 px tall. */
static lv_obj_t *pill(lv_obj_t *parent, int x, const char *icon, const char *label, bool accent, lv_event_cb_t cb)
{
    lv_obj_t *o = lv_button_create(parent);
    lv_obj_set_size(o, 124, 62);
    lv_obj_align(o, LV_ALIGN_CENTER, x, 158);
    lv_obj_set_style_radius(o, 31, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(accent ? 0x2b1d18 : 0x161d24), 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(accent ? 0x4a2c23 : 0x263039), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(accent ? 0x5a3027 : 0x2c343c), 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, NULL);
    text(o, icon, &lv_font_montserrat_20, accent ? ACCENT_SOFT : 0xa8b3bd, -30, 0);
    lv_obj_t *l = text(o, label, &lv_font_montserrat_20, TEXT_MAIN, 14, 0);
    return l;
}

static void open_list(lv_event_t *e) { (void)e; accel_ui_show_records(true); }
static void close_list(lv_event_t *e) { (void)e; accel_ui_show_records(false); }
static void confirm_expired(lv_timer_t *t)
{
    (void)t;
    lv_timer_pause(confirm_timer);
    ui_label_text(clear_label, "清空");
}
/* Clearing needs a second tap within three seconds. */
static void clear_pressed(lv_event_t *e)
{
    if (!lv_timer_get_paused(confirm_timer)) {
        confirm_expired(NULL);
        if (clear_cb) clear_cb(e);
        return;
    }
    ui_label_text(clear_label, "确认");
    lv_timer_reset(confirm_timer);
    lv_timer_resume(confirm_timer);
}

lv_obj_t *accel_ui_create(lv_event_cb_t home, lv_event_cb_t clear)
{
    clear_cb = clear;
    screen = lv_obj_create(NULL);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x080b0e), 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(TEXT_MAIN), 0);

    /* Tick ring every 10 km/h, a long tick at 0, 50 and 100. */
    lv_obj_t *scale = lv_scale_create(screen);
    lv_obj_set_size(scale, 376, 376);
    lv_obj_center(scale);
    lv_scale_set_mode(scale, LV_SCALE_MODE_ROUND_INNER);
    lv_scale_set_angle_range(scale, 270);
    lv_scale_set_rotation(scale, 135);
    lv_scale_set_total_tick_count(scale, 11);
    lv_scale_set_major_tick_every(scale, 5);
    lv_scale_set_label_show(scale, false);
    lv_obj_remove_flag(scale, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_arc_width(scale, 0, LV_PART_MAIN);
    lv_obj_set_style_length(scale, 6, LV_PART_ITEMS);
    lv_obj_set_style_line_width(scale, 2, LV_PART_ITEMS);
    lv_obj_set_style_line_color(scale, lv_color_hex(0x2c343c), LV_PART_ITEMS);
    lv_obj_set_style_length(scale, 12, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(scale, 3, LV_PART_INDICATOR);
    lv_obj_set_style_line_color(scale, lv_color_hex(0x56616b), LV_PART_INDICATOR);
    arc = ring(screen, 7, ACCENT, true);
    dashboard_arc_init(&motion, arc, NULL);

    text(screen, "0-100 km/h", &lv_font_montserrat_24, TEXT_MAIN, 0, -146);
    status = text(screen, "", &lv_font_montserrat_18, ACCENT_SOFT, 0, -108);
    lv_obj_set_width(status, 300);
    lv_label_set_long_mode(status, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(status, LV_TEXT_ALIGN_CENTER, 0);
    time_label = text(screen, "--.--", &lv_font_montserrat_48, 0xffffff, 0, -46);
    unit = text(screen, "s", &lv_font_montserrat_20, TEXT_DIM, 0, -6);
    speed = text(screen, "-- km/h", &lv_font_montserrat_24, 0xd6dce1, 0, 40);
    info = text(screen, "", &lv_font_montserrat_16, TEXT_DIM, 0, 80);
    lv_obj_t *divider = lv_obj_create(screen);
    lv_obj_remove_style_all(divider);
    lv_obj_set_size(divider, 160, 2);
    lv_obj_align(divider, LV_ALIGN_CENTER, 0, 16);
    lv_obj_set_style_bg_color(divider, lv_color_hex(0x2c343c), 0);
    lv_obj_set_style_bg_opa(divider, LV_OPA_COVER, 0);
    pill(screen, -68, LV_SYMBOL_LIST, "记录", false, open_list);
    pill(screen, 68, LV_SYMBOL_HOME, "首页", false, home);

    /* Ten fastest runs: rank, time, date. */
    panel = lv_obj_create(screen);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, 466, 466);
    lv_obj_center(panel);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x080b0e), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_remove_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    text(panel, "最佳成绩", &lv_font_montserrat_24, TEXT_MAIN, 0, -158);
    for (unsigned i = 0; i < ROWS; i++) {
        int y = ROW_TOP + (int)i * ROW_GAP;
        rows[i][0] = text(panel, "", &lv_font_montserrat_18, TEXT_DIM, -128, y);
        rows[i][1] = text(panel, "", &lv_font_montserrat_20, TEXT_MAIN, -38, y);
        rows[i][2] = text(panel, "", &lv_font_montserrat_16, TEXT_DIM, 92, y);
    }
    empty = text(panel, "还没有成绩\n停车后全油门起步即可自动计时", &lv_font_montserrat_18, TEXT_DIM, 0, -10);
    lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
    clear_label = pill(panel, -68, LV_SYMBOL_TRASH, "清空", true, clear_pressed);
    pill(panel, 68, LV_SYMBOL_LEFT, "返回", false, close_list);
    confirm_timer = lv_timer_create(confirm_expired, CONFIRM_MS, NULL);
    lv_timer_pause(confirm_timer);
    accel_ui_records(&(accel_records){0});
    return screen;
}

static void format_time(char *out, size_t size, uint32_t ms)
{
    snprintf(out, size, "%u.%02u", (unsigned)(ms / 1000), (unsigned)(ms % 1000 / 10));
}
static const char *outcome_text(accel_outcome o)
{
    switch (o) {
    case ACCEL_LIFTED: return "中途松油门  已作废";
    case ACCEL_DATA_LOST: return "车速数据中断  已作废";
    case ACCEL_TOO_SLOW: return "超过 30 秒  已作废";
    case ACCEL_COARSE: return "采样间隔过大  不计成绩";
    case ACCEL_IMPLAUSIBLE: return "数据异常  不计成绩";
    default: return "";
    }
}

void accel_ui_update(const accel_ui_model *m)
{
    if (!screen) return;
    char line[64], number[16];
    bool live = m->link == ACCEL_LINK_LIVE;
    const char *state_text;
    uint32_t color = ACCENT_SOFT;
    if (m->link == ACCEL_LINK_OFF) state_text = "OBD 已关闭";
    else if (m->link == ACCEL_LINK_CONNECTING) state_text = "正在连接 OBD";
    else if (m->link == ACCEL_LINK_NO_SPEED) state_text = "等待车速数据";
    else switch (m->state) {
    case ACCEL_READY: state_text = "准备就绪  起步即计时"; color = GOOD; break;
    case ACCEL_RUNNING: state_text = "计时中"; color = TEXT_MAIN; break;
    case ACCEL_DONE:
        if (m->outcome != ACCEL_OK) state_text = outcome_text(m->outcome);
        else if (m->rank == 1) { state_text = "新纪录"; color = GOOD; }
        else if (m->rank) { snprintf(line, sizeof(line), "第 %u 名", m->rank); state_text = line; color = GOOD; }
        else state_text = "未进前十";
        break;
    case ACCEL_ABORTED: state_text = outcome_text(m->outcome); break;
    default: state_text = "停稳后自动准备"; color = TEXT_DIM; break;
    }
    if (ui_label_text(status, state_text)) screen_care_note_content();
    ui_label_color(status, lv_color_hex(color));

    bool has_time = live && (m->state == ACCEL_RUNNING || (m->state == ACCEL_DONE && m->outcome == ACCEL_OK));
    if (has_time) format_time(number, sizeof(number), m->shown_ms);
    else snprintf(number, sizeof(number), live && m->state == ACCEL_READY ? "0.00" : "--.--");
    ui_label_text(time_label, number);
    bool record_time = m->state == ACCEL_DONE && m->outcome == ACCEL_OK && m->rank == 1 && live;
    ui_label_color(time_label, lv_color_hex(record_time ? GOOD : 0xffffff));

    if (live) snprintf(line, sizeof(line), "%.0f km/h", m->kmh);
    else snprintf(line, sizeof(line), "-- km/h");
    ui_label_text(speed, line);
    double shown = m->state == ACCEL_DONE && m->outcome == ACCEL_OK ? 100 : m->kmh;
    dashboard_arc_update(&motion, 100, shown > 100 ? 100 : shown, live);

    char best[16] = "";
    if (m->best_ms) format_time(best, sizeof(best), m->best_ms);
    if (m->best_ms && live && m->rate_x10)
        snprintf(line, sizeof(line), "最佳 %s s    %u.%u Hz", best, m->rate_x10 / 10, m->rate_x10 % 10);
    else if (m->best_ms) snprintf(line, sizeof(line), "最佳 %s s", best);
    else if (live && m->rate_x10) snprintf(line, sizeof(line), "采样 %u.%u Hz", m->rate_x10 / 10, m->rate_x10 % 10);
    else line[0] = '\0';
    ui_label_text(info, line);
}

void accel_ui_records(const accel_records *records)
{
    if (!screen) return;
    char line[24];
    for (unsigned i = 0; i < ROWS; i++) {
        bool used = i < records->count;
        const accel_record *r = &records->runs[i];
        if (used) snprintf(line, sizeof(line), "%u", i + 1);
        else line[0] = '\0';
        ui_label_text(rows[i][0], line);
        char time_text[16] = "";
        if (used) format_time(time_text, sizeof(time_text), r->elapsed_ms);
        snprintf(line, sizeof(line), used ? "%s s" : "%s", time_text);
        ui_label_text(rows[i][1], line);
        ui_label_color(rows[i][1], lv_color_hex(i == 0 ? GOOD : TEXT_MAIN));
        line[0] = '\0';
        if (used && r->when) {
            time_t t = (time_t)r->when;
            struct tm tm;
            if (gmtime_r(&t, &tm))
                snprintf(line, sizeof(line), "%02d-%02d %02d:%02d", tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
        } else if (used) snprintf(line, sizeof(line), "--");
        ui_label_text(rows[i][2], line);
    }
    if (records->count) lv_obj_add_flag(empty, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(empty, LV_OBJ_FLAG_HIDDEN);
}

void accel_ui_show_records(bool show)
{
    if (!panel) return;
    if (show) lv_obj_remove_flag(panel, LV_OBJ_FLAG_HIDDEN);
    else {
        lv_obj_add_flag(panel, LV_OBJ_FLAG_HIDDEN);
        confirm_expired(NULL);
    }
}
bool accel_ui_records_visible(void) { return panel && !lv_obj_has_flag(panel, LV_OBJ_FLAG_HIDDEN); }
