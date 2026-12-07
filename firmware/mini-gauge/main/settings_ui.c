#include "ui_fonts.h"
#include "ui_updates.h"
#include "settings_ui.h"
#include "wifi_manager.h"
#include "cx_ble.h"
#include "keypad.h"
#include "obd_transport.h"
#include "obd_runtime.h"
#include "device_services.h"
#include "nav_ui.h"
#include "screen_care.h"
#include "bsp/display.h"
#include "nvs.h"
#include <stdio.h>
#include <string.h>

typedef enum { SETTINGS_MENU, SETTINGS_WIFI, SETTINGS_BLE, SETTINGS_BRIGHTNESS, SETTINGS_AUDIO, SETTINGS_MAP, SETTINGS_CARE, SETTINGS_CAR_USB } settings_page;
static settings_page current;
static lv_obj_t *screen, *home_screen, *menu_panel, *status_text, *ble_btn_label;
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

static lv_obj_t *text_at(const char *text, int y, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *label = lv_label_create(screen); ui_label_text(label, text);
    lv_obj_set_style_text_font(label, ui_font(font), 0); lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, y); return label;
}
static lv_obj_t *button_at(const char *text, int x, int y, int width, int height, lv_event_cb_t cb, void *data)
{
    lv_obj_t *b = lv_button_create(screen); lv_obj_set_size(b, width, height);
    lv_obj_align(b, LV_ALIGN_CENTER, x, y); lv_obj_set_style_radius(b, 14, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x24313c), 0); lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, data);
    lv_obj_t *label = lv_label_create(b); ui_label_text(label, text);
    lv_obj_set_style_text_font(label, ui_font(&lv_font_montserrat_16), 0); lv_obj_center(label);
    return label;
}
static void menu_button(const char *title, int row, lv_event_cb_t cb, uint32_t color)
{
    lv_obj_t *button = lv_button_create(menu_panel);
    lv_obj_set_size(button, 270, 62);
    lv_obj_align(button, LV_ALIGN_TOP_MID, 0, 8 + row * 74);
    lv_obj_set_style_radius(button, 18, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(color), 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_border_color(button, lv_color_hex(0x34424c), 0);
    lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *label = lv_label_create(button);
    ui_label_text(label, title);
    lv_obj_set_style_text_font(label, ui_font(&lv_font_montserrat_18), 0);
    lv_obj_center(label);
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
static void map_cb(lv_event_t *e) { (void)e; show_page(SETTINGS_MAP); }
static void map_mode_cb(lv_event_t *e)
{
    bool saved=nav_ui_set_position_mode((map_position_mode)(intptr_t)lv_event_get_user_data(e));
    show_page(SETTINGS_MAP);
    if(!saved)ui_label_text(status_text,"保存失败 / 请重试");
}
static void map_engine_cb(lv_event_t *e)
{
    (void)e;
    bool saved=nav_ui_set_map_engine(!nav_ui_map_engine());
    show_page(SETTINGS_MAP);
    if(!saved)ui_label_text(status_text,"保存失败 / 请重试");
}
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
    current = p; menu_panel = status_text = ble_btn_label = NULL;
    lv_obj_clean(screen);
    if (p == SETTINGS_MENU) {
        text_at("设置", -178, &lv_font_montserrat_24, 0xffffff);
        menu_panel = lv_obj_create(screen);
        lv_obj_remove_style_all(menu_panel);
        lv_obj_set_size(menu_panel, 302, 296);
        lv_obj_align(menu_panel, LV_ALIGN_CENTER, 0, 17);
        lv_obj_add_flag(menu_panel, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(menu_panel, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(menu_panel, LV_SCROLLBAR_MODE_ON);
        lv_obj_set_style_pad_bottom(menu_panel, 8, 0);
        menu_button("首页", 0, home_cb, 0x18252d);
        menu_button("无线网络", 1, wifi_cb, 0x24313c);
        menu_button("蓝牙", 2, ble_cb, 0x24313c);
        menu_button("亮度", 3, brightness_cb, 0x24313c);
        menu_button("音量", 4, audio_cb, 0x24313c);
        menu_button("定位模式", 5, map_cb, 0x24313c);
        menu_button("电源设置", 6, car_usb_cb, 0x24313c);
        menu_button("关机", 7, power_off_cb, 0x342321);
    } else if (p == SETTINGS_MAP) {
        text_at("定位模式", -166, &lv_font_montserrat_24, 0xffffff);
        text_at("日本 / 靠左行驶", -128, &lv_font_montserrat_12, 0xa3afb8);
        const char *names[]={"驾车 / 日本", "自动 / 按速度判断", "自由定位"};
        map_position_mode selected=nav_ui_position_mode();
        for(unsigned i=0;i<3;i++){
            lv_obj_t *label=button_at(names[i],0,-65+(int)i*60,260,48,map_mode_cb,(void *)(intptr_t)i);
            if(i==(unsigned)selected)lv_obj_set_style_bg_color(lv_obj_get_parent(label),lv_color_hex(0x176c61),0);
        }
        lv_obj_t *engine_label=button_at(nav_ui_map_engine()?"地图引擎：新 / 车头朝上":"地图引擎：旧",0,104,260,40,map_engine_cb,NULL);
        if(nav_ui_map_engine())lv_obj_set_style_bg_color(lv_obj_get_parent(engine_label),lv_color_hex(0x176c61),0);
        status_text=text_at(selected==MAP_POSITION_CAR?"停车时保持道路锁定":
            selected==MAP_POSITION_AUTO?"按速度估计，无法识别出行方式":"仅用卫星定位，不匹配道路",-102,&lv_font_montserrat_12,0xa3afb8);
        button_at("返回",0,151,150,42,menu_cb,NULL);
    } else if (p == SETTINGS_WIFI) {
        text_at("无线网络", -165, &lv_font_montserrat_24, 0xffffff);
        status_text = text_at("就绪", -130, &lv_font_montserrat_12, 0xa3afb8);
        for (int slot = 0; slot < 3; slot++) {
            lv_obj_t *b = lv_button_create(screen);
            lv_obj_set_size(b, 300, 50); lv_obj_align(b, LV_ALIGN_CENTER, 0, -75 + slot * 56);
            lv_obj_set_style_bg_color(b, lv_color_hex(0x24313c), 0); lv_obj_set_style_shadow_width(b, 0, 0);
            lv_obj_add_event_cb(b, pick_network, LV_EVENT_CLICKED, (void *)(intptr_t)slot);
            lv_obj_t *name = lv_label_create(b); lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
            lv_obj_set_width(name, 270); lv_obj_set_style_text_color(name, lv_color_hex(0xffffff), 0);
            lv_obj_set_style_text_font(name, &ssid_font, 0); lv_obj_center(name);
            wifi_rows[slot] = b; wifi_names[slot] = name;
            lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
        }
        button_at("扫描", -95, 91, 88, 36, wifi_scan_cb, NULL);
        button_at("下一页", 0, 91, 88, 36, wifi_next_cb, NULL);
        button_at("已存网络", 95, 91, 88, 36, wifi_saved_cb, NULL);
        button_at("断开", -70, 136, 128, 36, wifi_disconnect_cb, NULL);
        button_at("返回", 70, 136, 128, 36, menu_cb, NULL);
        previous_wifi = (wifi_status)-1;
    } else if (p == SETTINGS_BLE) {
        text_at("蓝牙", -130, &lv_font_montserrat_24, 0xffffff);
        text_at("OBDLink CX", -82, &lv_font_montserrat_18, 0xa3afb8);
        status_text = text_at("正在启动", -42, &lv_font_montserrat_16, 0xffffff);
        ble_btn_label = button_at("连接", 0, 23, 220, 48, ble_toggle_cb, NULL);
        button_at("返回", 0, 105, 150, 40, menu_cb, NULL);
    } else if (p == SETTINGS_AUDIO) {
        audio_save_failed = false;
        text_at("音量", -153, &lv_font_montserrat_24, 0xffffff);
        status_text = text_at("", -104, &lv_font_montserrat_26, 0xffffff);
        volume_slider = lv_slider_create(screen); lv_obj_set_size(volume_slider, 240, 22);
        lv_slider_set_range(volume_slider, 0, 100);
        lv_slider_set_value(volume_slider, device_volume(), LV_ANIM_OFF);
        lv_obj_align(volume_slider, LV_ALIGN_CENTER, 0, -55);
        lv_obj_add_event_cb(volume_slider, volume_cb, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_add_event_cb(volume_slider, audio_save_cb, LV_EVENT_RELEASED, NULL);
        button_at("- 10%", -68, -2, 120, 42, volume_step_cb, (void *)(intptr_t)-10);
        button_at("+ 10%", 68, -2, 120, 42, volume_step_cb, (void *)(intptr_t)10);
        mute_btn_label = button_at("静音", -68, 51, 120, 42, mute_cb, NULL);
        button_at("试听", 68, 51, 120, 42, audio_test_cb, NULL);
        audio_result = text_at("", 99, &lv_font_montserrat_16, 0xa3afb8);
        button_at("返回", 0, 147, 150, 40, menu_cb, NULL);
        audio_refresh();
    } else if (p == SETTINGS_CAR_USB) {
        car_usb_config config = device_car_usb_power_get_config();
        char delay[32], idle[32];
        snprintf(delay, sizeof(delay), "首页延时：%u 分钟", (unsigned)config.delay_minutes);
        uint8_t minutes = device_idle_return_minutes();
        if (minutes) snprintf(idle, sizeof(idle), "闲置返回：%u 分钟", (unsigned)minutes);
        else snprintf(idle, sizeof(idle), "闲置返回：无上限");
        text_at("电源设置", -160, &lv_font_montserrat_24, 0xffffff);
        status_text = text_at("", -115, &lv_font_montserrat_16, 0xa3afb8);
        car_usb_refresh();
        button_at(config.enabled ? "电池关机：开启" : "电池关机：关闭",
                  0, -69, 290, 46, car_usb_change_cb, NULL);
        button_at(delay, 0, -12, 290, 46, car_usb_change_cb, (void *)1);
        button_at(idle, 0, 45, 290, 46, idle_shutdown_cb, NULL);
        uint8_t limit = device_battery_charge_limit();
        const char *protection = device_battery_protection_pending() ? "电池上限：请重试" :
            limit == 80 ? "电池上限：80%" : limit == 90 ? "电池上限：90%" : "电池上限：关闭";
        button_at(protection, 0, 102, 290, 46, battery_protection_cb, NULL);
        button_at("返回", 0, 151, 150, 42, menu_cb, NULL);
    } else if (p == SETTINGS_CARE) {
        screen_care_config cfg=screen_care_get_config();
        text_at("屏幕保护",-166,&lv_font_montserrat_24,0xffffff);
        button_at(cfg.pixel_shift?"像素偏移：开启":"像素偏移：关闭",0,-85,280,48,care_change_cb,(void *)0);
        char timeout[32];
        if(cfg.timeout_minutes)snprintf(timeout,sizeof(timeout),"自动熄屏：%u 分钟",cfg.timeout_minutes);
        else snprintf(timeout,sizeof(timeout),"自动熄屏：关闭");
        button_at(timeout,0,-25,280,48,care_change_cb,(void *)1);
        button_at(cfg.driving_always_on?"行驶时：保持常亮":"行驶时：自动熄屏",0,35,280,48,care_change_cb,(void *)2);
        status_text=text_at("画面静止后熄屏，触摸唤醒",99,&lv_font_montserrat_12,0xa3afb8);
        button_at("返回",0,151,150,42,brightness_cb,NULL);
    } else {
        text_at("亮度", -125, &lv_font_montserrat_24, 0xffffff);
        status_text = text_at("", -65, &lv_font_montserrat_24, 0xffffff);
        brightness_slider = lv_slider_create(screen); lv_obj_set_size(brightness_slider, 240, 22);
        lv_slider_set_range(brightness_slider, 10, 100); lv_slider_set_value(brightness_slider, brightness, LV_ANIM_OFF);
        lv_obj_align(brightness_slider, LV_ALIGN_CENTER, 0, -5);
        lv_obj_add_event_cb(brightness_slider, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_add_event_cb(brightness_slider, slider_save_cb, LV_EVENT_RELEASED, NULL);
        button_at("- 10%", -68, 50, 120, 42, brightness_step_cb, (void *)(intptr_t)-10);
        button_at("+ 10%", 68, 50, 120, 42, brightness_step_cb, (void *)(intptr_t)10);
        char buf[32]; snprintf(buf, sizeof(buf), "%d%%", brightness); ui_label_text(status_text, buf);
        button_at("屏幕保护", 0, 109, 210, 42, care_cb, NULL);
        button_at("返回", 0, 164, 150, 40, menu_cb, NULL);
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
        const char *name = !cx_ble_is_enabled() ? "CX 未启用连接" : s == CX_STREAMING ? "已连接 / 读取中" : s == CX_READY ? (obd_transport_polling_enabled() ? "正在初始化 OBD" : "已连接 / 待机") : s == CX_PAIRING ? "正在配对" : s == CX_CONNECTING ? "正在连接" :
            s == CX_DISCOVERING ? "正在检查 CX 服务" : s == CX_FAILED ? "失败 / 请重试" : s == CX_CANDIDATE ? "发现候选设备" : "正在搜索";
        char failure[64];if(cx_ble_is_enabled()&&(s==CX_FAILED||s==CX_RETRY_WAIT)){cx_ble_failure_text(failure,sizeof(failure));name=failure;}
        ui_label_text(status_text, name);
        ui_label_text(ble_btn_label, cx_ble_is_enabled() ? "断开" : "连接");
    }
}
void settings_ui_init(lv_obj_t *home)
{
    ssid_font = lv_font_montserrat_20;
    ssid_font.fallback = &lv_font_source_han_sans_sc_16_cjk;
    home_screen = home; screen = lv_obj_create(NULL);
    lv_obj_set_style_text_font(screen,ui_font(&lv_font_montserrat_14),0);
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x080c12), 0);
    lv_obj_set_style_text_color(screen, lv_color_hex(0xf3f5f5), 0);
    lv_timer_create(settings_poll, 300, NULL);
}
void settings_ui_open(void) { show_page(SETTINGS_MENU); lv_screen_load(screen); }
