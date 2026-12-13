#include "ui_fonts.h"
#include "ui_updates.h"
#include "settings_ui.h"
#include "wifi_manager.h"
#include "cx_ble.h"
#include "keypad.h"
#include "obd_transport.h"
#include "obd_runtime.h"
#include "device_services.h"
#include "map_ble.h"
#include "screen_care.h"
#include "bsp/display.h"
#include "nvs.h"
#include <stdio.h>
#include <string.h>

typedef enum { SETTINGS_MENU, SETTINGS_WIFI, SETTINGS_BLE, SETTINGS_BRIGHTNESS, SETTINGS_AUDIO, SETTINGS_CARE, SETTINGS_CAR_USB } settings_page;
static settings_page current;
static lv_obj_t *adapter_text;
static lv_obj_t *screen, *home_screen, *menu_panel, *status_text, *ble_btn_label, *phone_text, *phone_btn_label;
static lv_obj_t *wifi_rows[3], *wifi_names[3];
static lv_obj_t *brightness_slider;
static lv_obj_t *volume_slider, *mute_btn_label, *audio_result;
static bool audio_save_failed, car_usb_save_failed;
static lv_font_t ssid_font;
static wifi_network networks[WIFI_RESULT_LIMIT];
static int network_count, network_offset;
static wifi_status previous_wifi;
static char selected_ssid[33];
static bool selected_open;
static int brightness = 70;
static void show_page(settings_page p);

/* SSIDs are byte strings, not necessarily valid UTF-8. Preserve the original
 * for connection and render unsupported or malformed characters as '?'. */
static void format_ssid(const char *input, char *output, size_t capacity)
{
    const unsigned char *p = (const unsigned char *)input;
    size_t used = 0;
    while (*p && used + 1 < capacity) {
        uint32_t cp = 0; size_t length = 0;
        if (*p < 0x80) { cp = *p; length = 1; }
        else if (*p >= 0xc2 && *p <= 0xdf && p[1] && (p[1] & 0xc0) == 0x80) {
            cp = ((*p & 0x1f) << 6) | (p[1] & 0x3f); length = 2;
        } else if (*p >= 0xe0 && *p <= 0xef && p[1] && p[2] &&
                   (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80 &&
                   !(*p == 0xe0 && p[1] < 0xa0) && !(*p == 0xed && p[1] >= 0xa0)) {
            cp = ((*p & 0x0f) << 12) | ((p[1] & 0x3f) << 6) | (p[2] & 0x3f); length = 3;
        } else if (*p >= 0xf0 && *p <= 0xf4 && p[1] && p[2] && p[3] &&
                   (p[1] & 0xc0) == 0x80 && (p[2] & 0xc0) == 0x80 && (p[3] & 0xc0) == 0x80 &&
                   !(*p == 0xf0 && p[1] < 0x90) && !(*p == 0xf4 && p[1] >= 0x90)) {
            cp = ((*p & 7) << 18) | ((p[1] & 0x3f) << 12) | ((p[2] & 0x3f) << 6) | (p[3] & 0x3f); length = 4;
        }
        lv_font_glyph_dsc_t descriptor;
        if (!length || cp < 0x20 || cp == 0x7f || !lv_font_get_glyph_dsc(&ssid_font, &descriptor, cp, 0)) {
            output[used++] = '?'; p += length ? length : 1; continue;
        }
        if (used + length >= capacity) break;
        memcpy(output + used, p, length); used += length; p += length;
    }
    output[used] = '\0';
}

/* Shared look with the gauge and Home: dark cards, pill keys, orange accent. */
#define UI_BG 0x080b0e
#define UI_CARD 0x141a20
#define UI_CARD_PRESSED 0x222b33
#define UI_BORDER 0x232b33
#define UI_ACCENT 0xef674e
#define UI_MUTED 0x8f9ba5
static lv_obj_t *text_at(const char *text, int y, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *label = lv_label_create(screen); ui_label_text(label, text);
    lv_obj_set_style_text_font(label, ui_font(font), 0); lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, y); return label;
}
/* Page title with a short accent bar beneath it. */
static void title_at(const char *text, int y)
{
    text_at(text, y, &lv_font_montserrat_24, 0xf4f2ed);
    lv_obj_t *bar = lv_obj_create(screen); lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, 22, 3); lv_obj_set_style_radius(bar, 2, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(UI_ACCENT), 0); lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_align(bar, LV_ALIGN_CENTER, 0, y + 22);
}
static lv_obj_t *card(lv_obj_t *parent, int width, int height, uint32_t color, lv_event_cb_t cb, void *data)
{
    lv_obj_t *b = lv_button_create(parent); lv_obj_set_size(b, width, height);
    lv_obj_set_style_radius(b, height <= 64 ? LV_RADIUS_CIRCLE : 20, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(UI_CARD_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_border_width(b, 1, 0); lv_obj_set_style_border_color(b, lv_color_hex(UI_BORDER), 0);
    lv_obj_set_style_border_color(b, lv_color_hex(UI_ACCENT), LV_STATE_PRESSED);
    lv_obj_set_style_pad_hor(b, 20, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);
    return b;
}
static lv_obj_t *label_in(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color, lv_align_t align, int x)
{
    lv_obj_t *label = lv_label_create(parent); ui_label_text(label, text);
    lv_obj_set_style_text_font(label, ui_font(font), 0); lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_align(label, align, x, 0); return label;
}
static lv_obj_t *button_at(const char *text, int x, int y, int width, int height, lv_event_cb_t cb, void *data)
{
    lv_obj_t *b = card(screen, width, height, UI_CARD, cb, data);
    lv_obj_align(b, LV_ALIGN_CENTER, x, y); lv_obj_set_style_pad_hor(b, 0, 0);
    return label_in(b, text, &lv_font_montserrat_20, 0xf4f2ed, LV_ALIGN_CENTER, 0);
}
/* Back key: same pill, with a left arrow after the label (label stays first). */
static void back_at(int y, lv_event_cb_t cb)
{
    lv_obj_t *label = button_at("返回", 0, y, 172, 56, cb, NULL);
    lv_obj_t *b = lv_obj_get_parent(label);
    lv_obj_align(label, LV_ALIGN_CENTER, 12, 0);
    label_in(b, LV_SYMBOL_LEFT, &lv_font_montserrat_20, UI_ACCENT, LV_ALIGN_CENTER, -30);
}
/* Setting with its current value: name on the left, value in accent on the right. */
static void option_at(const char *name, const char *value, int y, lv_event_cb_t cb, void *data)
{
    lv_obj_t *b = card(screen, 324, 60, UI_CARD, cb, data);
    lv_obj_align(b, LV_ALIGN_CENTER, 0, y);
    lv_obj_set_style_pad_hor(b, 24, 0);
    label_in(b, name, &lv_font_montserrat_20, 0xf4f2ed, LV_ALIGN_LEFT_MID, 0);
    label_in(b, value, &lv_font_montserrat_20, UI_ACCENT, LV_ALIGN_RIGHT_MID, 0);
}
static void style_slider(lv_obj_t *slider)
{
    lv_obj_set_size(slider, 300, 14);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0x1c242b), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_hex(UI_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0xf4f2ed), LV_PART_KNOB);
    lv_obj_set_style_pad_all(slider, 12, LV_PART_KNOB);
    lv_obj_set_style_border_width(slider, 3, LV_PART_KNOB);
    lv_obj_set_style_border_color(slider, lv_color_hex(UI_ACCENT), LV_PART_KNOB);
    lv_obj_set_style_shadow_width(slider, 0, LV_PART_KNOB);
    lv_obj_set_ext_click_area(slider, 18);
}
/* Menu row: title first (for lookups), then icon, then value or chevron. */
static void menu_button(const char *title, const char *icon, uint32_t icon_color, const char *value, int row,
                        lv_event_cb_t cb, bool danger)
{
    lv_obj_t *button = card(menu_panel, 284, 60, danger ? 0x24161a : UI_CARD, cb, NULL);
    lv_obj_align(button, LV_ALIGN_TOP_MID, 0, 6 + row * 70);
    lv_obj_set_style_pad_hor(button, 16, 0);
    label_in(button, title, &lv_font_montserrat_20, danger ? 0xff9b86 : 0xf4f2ed, LV_ALIGN_LEFT_MID, 46);
    lv_obj_t *badge = lv_obj_create(button); lv_obj_remove_style_all(badge);
    lv_obj_set_size(badge, 34, 34); lv_obj_set_style_radius(badge, 11, 0);
    lv_obj_set_style_bg_color(badge, lv_color_hex(icon_color), 0); lv_obj_set_style_bg_opa(badge, LV_OPA_20, 0);
    lv_obj_remove_flag(badge, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(badge, LV_ALIGN_LEFT_MID, 0, 0);
    label_in(badge, icon, &lv_font_montserrat_18, icon_color, LV_ALIGN_CENTER, 0);
    if (value) label_in(button, value, &lv_font_montserrat_16, UI_MUTED, LV_ALIGN_RIGHT_MID, 0);
    else label_in(button, LV_SYMBOL_RIGHT, &lv_font_montserrat_16, 0x56616b, LV_ALIGN_RIGHT_MID, 0);
}
static void menu_cb(lv_event_t *e) { (void)e; show_page(SETTINGS_MENU); }
static void home_cb(lv_event_t *e) { (void)e; lv_screen_load(home_screen); }
static void wifi_cb(lv_event_t *e) { (void)e; show_page(SETTINGS_WIFI); }
static void ble_cb(lv_event_t *e) { (void)e; show_page(SETTINGS_BLE); }
static void brightness_cb(lv_event_t *e) { (void)e; show_page(SETTINGS_BRIGHTNESS); }
static void care_cb(lv_event_t *e) { (void)e; show_page(SETTINGS_CARE); }
static void car_usb_refresh(void)
{
    device_power power = device_power_snapshot();
    if (car_usb_save_failed) ui_label_text(status_text, "设置失败 / 请重试");
    else if (!power.valid) ui_label_text(status_text, "电源状态未知");
    else {
        const char *source = power.usb ? "USB 已连接 / 不自动关机" :
            power.battery_present ? "USB 未连接" : "无电池";
        ui_label_text(status_text, source);
    }
}
static void car_usb_cb(lv_event_t *e)
{
    (void)e;
    car_usb_save_failed = false;
    show_page(SETTINGS_CAR_USB);
}
static void car_usb_change_cb(lv_event_t *e)
{
    car_usb_config config = device_car_usb_power_get_config();
    if (lv_event_get_user_data(e)) {
        switch (config.delay_minutes) {
        case 1: config.delay_minutes = 3; break;
        case 3: config.delay_minutes = 5; break;
        case 5: config.delay_minutes = 10; break;
        default: config.delay_minutes = 1; break;
        }
    } else config.enabled = !config.enabled;
    car_usb_save_failed = !device_car_usb_power_set_config(config);
    show_page(SETTINGS_CAR_USB);
}
static void battery_protection_cb(lv_event_t *e)
{
    (void)e;
    uint8_t limit = device_battery_charge_limit();
    if (!device_battery_protection_pending()) limit = limit == 0 ? 80 : limit == 80 ? 90 : 0;
    car_usb_save_failed = !device_battery_charge_limit_set(limit);
    show_page(SETTINGS_CAR_USB);
}
static void idle_shutdown_cb(lv_event_t *e)
{
    (void)e;
    uint8_t minutes = device_idle_return_minutes();
    minutes = minutes == 5 ? 10 : minutes == 10 ? 30 : minutes == 30 ? 0 : 5;
    car_usb_save_failed = !device_idle_return_set(minutes);
    show_page(SETTINGS_CAR_USB);
}
static void care_change_cb(lv_event_t *e)
{
    screen_care_config cfg=screen_care_get_config();
    intptr_t item=(intptr_t)lv_event_get_user_data(e);
    if(item==0)cfg.pixel_shift=!cfg.pixel_shift;
    else if(item==1)cfg.timeout_minutes=cfg.timeout_minutes==1?3:cfg.timeout_minutes==3?5:cfg.timeout_minutes==5?0:1;
    else cfg.driving_always_on=!cfg.driving_always_on;
    bool ok=screen_care_set_config(cfg);show_page(SETTINGS_CARE);
    if(!ok)ui_label_text(status_text,"保存失败 / 请重试");
}
static void audio_cb(lv_event_t *e) { (void)e; show_page(SETTINGS_AUDIO); }
static void power_off_cb(lv_event_t *e) { (void)e; device_power_off(); }
static void audio_refresh(void)
{
    char text[32]; snprintf(text, sizeof(text), "%d%%", device_volume());
    ui_label_text(status_text, text);
    ui_label_text(mute_btn_label, device_muted() ? "取消静音" : "静音");
    ui_label_text(audio_result, audio_save_failed ? "保存失败 / 请重试" : device_audio_status());
}
static void audio_save_cb(lv_event_t *e)
{
    (void)e; audio_save_failed = !device_audio_save(); audio_refresh();
}
static void volume_cb(lv_event_t *e)
{
    device_audio_set(lv_slider_get_value(lv_event_get_target(e)), device_muted()); audio_refresh();
}
static void volume_step_cb(lv_event_t *e)
{
    device_audio_set(device_volume() + (int)(intptr_t)lv_event_get_user_data(e), device_muted());
    lv_slider_set_value(volume_slider, device_volume(), LV_ANIM_OFF); audio_save_cb(e);
}
static void mute_cb(lv_event_t *e)
{
    device_audio_set(device_volume(), !device_muted()); audio_save_cb(e);
}
static void audio_test_cb(lv_event_t *e) { (void)e; device_audio_test(); audio_refresh(); }
static void wifi_scan_cb(lv_event_t *e)
{
    (void)e;
    if (!wifi_manager_scan()) ui_label_text(status_text, "请先断开无线网络再扫描");
    else {
        network_count = 0; network_offset = 0;
        for (int i = 0; i < 3; i++) lv_obj_add_flag(wifi_rows[i], LV_OBJ_FLAG_HIDDEN);
    }
}
static void wifi_saved_cb(lv_event_t *e)
{
    (void)e;
    if (!wifi_manager_connect_saved()) ui_label_text(status_text, "无已存网络或设备忙");
}
static void wifi_disconnect_cb(lv_event_t *e) { (void)e; wifi_manager_disconnect(); }
static void password_done(const char *pass)
{
    if (pass && !wifi_manager_connect(selected_ssid, pass)) ui_label_text(status_text, "无法启动连接");
    memset(selected_ssid, 0, sizeof(selected_ssid));
}
static void pick_network(lv_event_t *e)
{
    int index = network_offset + (int)(intptr_t)lv_event_get_user_data(e);
    wifi_status state = wifi_manager_status();
    if (index < 0 || index >= network_count || (state != WIFI_IDLE && state != WIFI_FAILED)) return;
    memcpy(selected_ssid, networks[index].ssid, sizeof(selected_ssid));
    selected_open = networks[index].open;
    if (selected_open) password_done("");
    else keypad_open("无线网络密码", NULL, password_done);
}
static void update_wifi_list(void)
{
    for (int slot=0; slot<3; slot++) {
        int index = network_offset + slot;
        if (index >= network_count) {
            lv_obj_add_flag(wifi_rows[slot], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        char display_name[65]; format_ssid(networks[index].ssid, display_name, sizeof(display_name));
        ui_label_text(wifi_names[slot], display_name);
        lv_obj_remove_flag(wifi_rows[slot], LV_OBJ_FLAG_HIDDEN);
    }
    char summary[48];
    if (network_count) {
        int last = network_offset + 3 < network_count ? network_offset + 3 : network_count;
        snprintf(summary, sizeof(summary), "网络 %d-%d / 共 %d 个", network_offset + 1, last, network_count);
    } else snprintf(summary, sizeof(summary), "未发现网络");
    ui_label_text(status_text, summary);
}
static void wifi_next_cb(lv_event_t *e)
{
    (void)e;
    if (network_count > 0) { network_offset = network_offset + 3 >= network_count ? 0 : network_offset + 3; update_wifi_list(); }
}
static void ble_toggle_cb(lv_event_t *e) { (void)e; obd_runtime_user_enable(!cx_ble_is_enabled()); }
/* The iPhone app link carries fuel calibration and clock sync. */
static void phone_toggle_cb(lv_event_t *e)
{
    (void)e;
    map_ble_state s = map_ble_status();
    if (s == MAP_CONNECTED || s == MAP_ADVERTISING) map_ble_stop(); else map_ble_pair();
}
static void slider_cb(lv_event_t *e)
{
    lv_obj_t *slider = lv_event_get_target(e);
    brightness = (int)lv_slider_get_value(slider);
    device_brightness_set(brightness);
    char buf[32]; snprintf(buf, sizeof(buf), "%d%%", brightness); ui_label_text(status_text, buf);
}
static void slider_save_cb(lv_event_t *e)
{
    (void)e;
    nvs_handle_t handle;
    esp_err_t err = nvs_open("gauge_ui", NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        err = nvs_set_u8(handle, "brightness", (uint8_t)brightness);
        if (err == ESP_OK) err = nvs_commit(handle);
        nvs_close(handle);
    }
    if (err != ESP_OK) ui_label_text(status_text, "保存失败");
}
static void brightness_step_cb(lv_event_t *e)
{
    int change = (int)(intptr_t)lv_event_get_user_data(e);
    int value = brightness + change;
    if (value < 10) value = 10;
    if (value > 100) value = 100;
    brightness = value;
    lv_slider_set_value(brightness_slider, value, LV_ANIM_OFF);
    device_brightness_set(value);
    char buf[32]; snprintf(buf, sizeof(buf), "%d%%", value); ui_label_text(status_text, buf);
    slider_save_cb(e);
}
void settings_brightness_restore(void)
{
    nvs_handle_t handle; uint8_t value;
    if (nvs_open("gauge_ui", NVS_READONLY, &handle) == ESP_OK) {
        if (nvs_get_u8(handle, "brightness", &value) == ESP_OK && value >= 10 && value <= 100) brightness = value;
        nvs_close(handle);
    }
    device_brightness_set(brightness);
}
static void show_page(settings_page p)
{
    current = p; menu_panel = status_text = ble_btn_label = phone_text = phone_btn_label = NULL;
    lv_obj_clean(screen);
    if (p == SETTINGS_MENU) {
        title_at("设置", -180);
        menu_panel = lv_obj_create(screen);
        lv_obj_remove_style_all(menu_panel);
        lv_obj_set_size(menu_panel, 302, 300);
        lv_obj_align(menu_panel, LV_ALIGN_CENTER, 0, 19);
        lv_obj_add_flag(menu_panel, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(menu_panel, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(menu_panel, LV_SCROLLBAR_MODE_ACTIVE);
        lv_obj_set_style_pad_bottom(menu_panel, 8, 0);
        wifi_status ws = wifi_manager_status();
        cx_status cs = cx_ble_status();
        char bright[8], volume[8];
        snprintf(bright, sizeof(bright), "%d%%", brightness);
        if (device_muted()) snprintf(volume, sizeof(volume), "静音");
        else snprintf(volume, sizeof(volume), "%d%%", device_volume());
        menu_button("首页", LV_SYMBOL_HOME, 0xa8b3bd, NULL, 0, home_cb, false);
        menu_button("无线网络", LV_SYMBOL_WIFI, 0x75d8ac, ws == WIFI_ONLINE ? "已连接" : ws == WIFI_OFF ? "已关闭" : "未连接", 1, wifi_cb, false);
        menu_button("蓝牙", LV_SYMBOL_BLUETOOTH, 0x6fb3ff, !cx_ble_is_enabled() ? "已关闭" :
                    cs == CX_STREAMING || cs == CX_READY ? "已连接" : "未连接", 2, ble_cb, false);
        menu_button("亮度", LV_SYMBOL_IMAGE, 0xf1c35a, bright, 3, brightness_cb, false);
        menu_button("音量", LV_SYMBOL_VOLUME_MAX, 0xc49bff, volume, 4, audio_cb, false);
        menu_button("电源设置", LV_SYMBOL_CHARGE, 0xef947a, NULL, 5, car_usb_cb, false);
        menu_button("关机", LV_SYMBOL_POWER, 0xff7b66, NULL, 6, power_off_cb, true);
    } else if (p == SETTINGS_WIFI) {
        title_at("无线网络", -180);
        status_text = text_at("就绪", -137, &lv_font_montserrat_16, 0xa3afb8);
        for (int slot = 0; slot < 3; slot++) {
            lv_obj_t *b = card(screen, 330, 54, UI_CARD, pick_network, (void *)(intptr_t)slot);
            lv_obj_align(b, LV_ALIGN_CENTER, 0, -92 + slot * 60);
            lv_obj_t *name = lv_label_create(b); lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
            lv_obj_set_width(name, 228); lv_obj_set_style_text_color(name, lv_color_hex(0xf4f2ed), 0);
            lv_obj_set_style_text_font(name, &ssid_font, 0); lv_obj_align(name, LV_ALIGN_LEFT_MID, 0, 0);
            label_in(b, LV_SYMBOL_WIFI, &lv_font_montserrat_20, 0x75d8ac, LV_ALIGN_RIGHT_MID, 0);
            wifi_rows[slot] = b; wifi_names[slot] = name;
            lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
        }
        button_at("扫描", -108, 100, 102, 54, wifi_scan_cb, NULL);
        button_at("下一页", 0, 100, 102, 54, wifi_next_cb, NULL);
        button_at("已存", 108, 100, 102, 54, wifi_saved_cb, NULL);
        button_at("断开", -70, 160, 132, 52, wifi_disconnect_cb, NULL);
        button_at(LV_SYMBOL_LEFT " 返回", 70, 160, 132, 52, menu_cb, NULL);
        previous_wifi = (wifi_status)-1;
    } else if (p == SETTINGS_BLE) {
        title_at("蓝牙", -180);
        adapter_text = text_at("OBD", -132, &lv_font_montserrat_18, UI_MUTED);
        lv_obj_set_width(adapter_text, 300); lv_label_set_long_mode(adapter_text, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(adapter_text, LV_TEXT_ALIGN_CENTER, 0);
        status_text = text_at("正在启动", -102, &lv_font_montserrat_20, 0xffffff);
        lv_obj_set_width(status_text, 320); lv_label_set_long_mode(status_text, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(status_text, LV_TEXT_ALIGN_CENTER, 0);
        ble_btn_label = button_at("连接", 0, -50, 240, 58, ble_toggle_cb, NULL);
        text_at("手机 App", 12, &lv_font_montserrat_18, UI_MUTED);
        phone_text = text_at("未连接", 42, &lv_font_montserrat_20, 0xffffff);
        phone_btn_label = button_at("连接", 0, 94, 240, 58, phone_toggle_cb, NULL);
        back_at(170, menu_cb);
    } else if (p == SETTINGS_AUDIO) {
        audio_save_failed = false;
        title_at("音量", -180);
        status_text = text_at("", -122, &lv_font_montserrat_48, 0xffffff);
        volume_slider = lv_slider_create(screen); style_slider(volume_slider);
        lv_slider_set_range(volume_slider, 0, 100);
        lv_slider_set_value(volume_slider, device_volume(), LV_ANIM_OFF);
        lv_obj_align(volume_slider, LV_ALIGN_CENTER, 0, -66);
        lv_obj_add_event_cb(volume_slider, volume_cb, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_add_event_cb(volume_slider, audio_save_cb, LV_EVENT_RELEASED, NULL);
        button_at("- 10%", -76, -6, 142, 58, volume_step_cb, (void *)(intptr_t)-10);
        button_at("+ 10%", 76, -6, 142, 58, volume_step_cb, (void *)(intptr_t)10);
        mute_btn_label = button_at("静音", -76, 60, 142, 58, mute_cb, NULL);
        button_at("试听", 76, 60, 142, 58, audio_test_cb, NULL);
        audio_result = text_at("", 115, &lv_font_montserrat_16, 0xa3afb8);
        back_at(170, menu_cb);
        audio_refresh();
    } else if (p == SETTINGS_CAR_USB) {
        car_usb_config config = device_car_usb_power_get_config();
        char delay[32], idle[32];
        snprintf(delay, sizeof(delay), "%u 分钟", (unsigned)config.delay_minutes);
        uint8_t minutes = device_idle_return_minutes();
        if (minutes) snprintf(idle, sizeof(idle), "%u 分钟", (unsigned)minutes);
        else snprintf(idle, sizeof(idle), "无上限");
        title_at("电源设置", -182);
        status_text = text_at("", -142, &lv_font_montserrat_18, 0xa3afb8);
        car_usb_refresh();
        option_at("电池关机", config.enabled ? "开启" : "关闭", -94, car_usb_change_cb, NULL);
        option_at("首页延时", delay, -28, car_usb_change_cb, (void *)1);
        option_at("闲置返回", idle, 38, idle_shutdown_cb, NULL);
        uint8_t limit = device_battery_charge_limit();
        const char *protection = device_battery_protection_pending() ? "请重试" :
            limit == 80 ? "80%" : limit == 90 ? "90%" : "关闭";
        option_at("电池上限", protection, 104, battery_protection_cb, NULL);
        back_at(172, menu_cb);
    } else if (p == SETTINGS_CARE) {
        screen_care_config cfg=screen_care_get_config();
        title_at("屏幕保护",-176);
        option_at("像素偏移",cfg.pixel_shift?"开启":"关闭",-96,care_change_cb,(void *)0);
        char timeout[32];
        if(cfg.timeout_minutes)snprintf(timeout,sizeof(timeout),"%u 分钟",cfg.timeout_minutes);
        else snprintf(timeout,sizeof(timeout),"关闭");
        option_at("自动熄屏",timeout,-28,care_change_cb,(void *)1);
        option_at("行驶时",cfg.driving_always_on?"保持常亮":"自动熄屏",40,care_change_cb,(void *)2);
        status_text=text_at("画面静止后熄屏，触摸唤醒",106,&lv_font_montserrat_16,0xa3afb8);
        back_at(170, brightness_cb);
    } else {
        title_at("亮度", -176);
        status_text = text_at("", -118, &lv_font_montserrat_48, 0xffffff);
        brightness_slider = lv_slider_create(screen); style_slider(brightness_slider);
        lv_slider_set_range(brightness_slider, 10, 100); lv_slider_set_value(brightness_slider, brightness, LV_ANIM_OFF);
        lv_obj_align(brightness_slider, LV_ALIGN_CENTER, 0, -62);
        lv_obj_add_event_cb(brightness_slider, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_add_event_cb(brightness_slider, slider_save_cb, LV_EVENT_RELEASED, NULL);
        button_at("- 10%", -76, -2, 142, 58, brightness_step_cb, (void *)(intptr_t)-10);
        button_at("+ 10%", 76, -2, 142, 58, brightness_step_cb, (void *)(intptr_t)10);
        char buf[32]; snprintf(buf, sizeof(buf), "%d%%", brightness); ui_label_text(status_text, buf);
        option_at("屏幕保护", LV_SYMBOL_RIGHT, 82, care_cb, NULL);
        back_at(170, menu_cb);
    }
}
static void settings_poll(lv_timer_t *t)
{
    (void)t;
    if (lv_screen_active() != screen || !status_text || device_screen_is_off()) return;
    if (current == SETTINGS_WIFI) {
        wifi_status s = wifi_manager_status();
        if (s == previous_wifi) return;
        previous_wifi = s;
        const char *name = s == WIFI_SCANNING ? "正在扫描附近网络" : s == WIFI_CONNECTING ? "正在连接" :
            s == WIFI_ONLINE ? "已连接" : s == WIFI_FAILED ? "连接失败 / 点击网络重试" :
            s == WIFI_STARTING ? "正在启动无线网络" : "扫描 / 已存网络";
        if (s == WIFI_FAILED && wifi_manager_failure_reason() != 0) {
            char failure[48];
            snprintf(failure, sizeof(failure), "失败 %d / 点击重试", wifi_manager_failure_reason());
            ui_label_text(status_text, failure);
        } else ui_label_text(status_text, name);
        if (s == WIFI_IDLE) { network_count = wifi_manager_results(networks, WIFI_RESULT_LIMIT); network_offset = 0; update_wifi_list(); }
    } else if (current == SETTINGS_CAR_USB) {
        car_usb_refresh();
    } else if (current == SETTINGS_AUDIO) {
        audio_refresh();
    } else if (current == SETTINGS_BLE) {
        cx_status s = cx_ble_status();
        const char *name = !cx_ble_is_enabled() ? "OBD 未启用连接" : s == CX_STREAMING ? "已连接 / 读取中" : s == CX_READY ? (obd_transport_polling_enabled() ? "正在初始化 OBD" : "已连接 / 待机") : s == CX_PAIRING ? "正在配对" : s == CX_CONNECTING ? "正在连接" :
            s == CX_DISCOVERING ? "正在检查 OBD 服务" : s == CX_FAILED ? "失败 / 请重试" : s == CX_CANDIDATE ? "发现候选设备" : "正在搜索";
        char failure[64];if(cx_ble_is_enabled()&&(s==CX_FAILED||s==CX_RETRY_WAIT)){cx_ble_failure_text(failure,sizeof(failure));name=failure;}
        ui_label_text(status_text, name);
        char adapter[32]; cx_ble_adapter_name(adapter, sizeof(adapter)); ui_label_text(adapter_text, adapter);
        ui_label_text(ble_btn_label, cx_ble_is_enabled() ? "断开" : "连接");
        map_ble_state phone = map_ble_status();
        ui_label_text(phone_text, phone == MAP_CONNECTED ? "已连接" : phone == MAP_ADVERTISING ? "等待手机连接" :
            phone == MAP_FAILED ? "失败 / 请重试" : "未连接");
        ui_label_text(phone_btn_label, phone == MAP_CONNECTED ? "断开" : phone == MAP_ADVERTISING ? "取消" : "连接");
    }
}
void settings_ui_init(lv_obj_t *home)
{
    ssid_font = lv_font_montserrat_20;
    ssid_font.fallback = &lv_font_source_han_sans_sc_16_cjk;
    home_screen = home; screen = lv_obj_create(NULL);
    lv_obj_set_style_text_font(screen,ui_font(&lv_font_montserrat_14),0);
    lv_obj_set_style_bg_color(screen, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(0xf3f5f5), 0);
    lv_timer_create(settings_poll, 300, NULL);
}
void settings_ui_open(void) { show_page(SETTINGS_MENU); lv_screen_load(screen); }
