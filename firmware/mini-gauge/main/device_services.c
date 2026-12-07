#include "ui_fonts.h"
#include "ui_updates.h"
#include "device_services.h"
#include "display_setup.h"
#include "screen_care.h"
#include "wifi_manager.h"
#include "cx_ble.h"
#include "map_ble.h"
#include "map_navigation.h"
#include "map_demo.h"
#include "obd_transport.h"
#include "bsp/esp-bsp.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdio.h>
#include <math.h>
#include <string.h>

#ifdef ESP_PLATFORM
#define DECLARE_PCM(name) \
    extern const uint8_t name##_pcm_start[] asm("_binary_" #name "_pcm_start"); \
    extern const uint8_t name##_pcm_end[] asm("_binary_" #name "_pcm_end");
DECLARE_PCM(km_left)
DECLARE_PCM(km_right)
DECLARE_PCM(m500)
DECLARE_PCM(m200)
DECLARE_PCM(m100)
DECLARE_PCM(m50)
DECLARE_PCM(m10)
DECLARE_PCM(left)
DECLARE_PCM(right)
#define PCM_START(name) name##_pcm_start
#define PCM_END(name) name##_pcm_end
#else
static const uint8_t host_pcm[16] = {0};
#define PCM_START(name) host_pcm
#endif

static const uint8_t *const navigation_clips[] = {
    NULL, PCM_START(km_left), PCM_START(km_right), PCM_START(m500),
    PCM_START(m200), PCM_START(m100), PCM_START(m50), PCM_START(m10),
    PCM_START(left), PCM_START(right)
};
#ifdef ESP_PLATFORM
static const uint8_t *const navigation_clip_ends[] = {
    NULL, PCM_END(km_left), PCM_END(km_right), PCM_END(m500),
    PCM_END(m200), PCM_END(m100), PCM_END(m50), PCM_END(m10),
    PCM_END(left), PCM_END(right)
};
#endif
static const char *const navigation_clip_names[] = {
    "none", "1km left", "1km right", "500m", "200m", "100m", "50m", "10m", "left", "right"
};

static const char *TAG = "device";
static i2c_master_dev_handle_t pmu;
static device_power power_state = {.percent = -1};
static car_usb_power car_power_state;
static car_usb_config car_usb = {true, CAR_USB_DEFAULT_DELAY};
static uint8_t idle_minutes = 10;
static idle_return_state obd_idle, map_idle;
static map_stationary_state map_stationary;
static lv_obj_t *obd_screen, *map_screen;
static lv_event_cb_t obd_return_home, map_return_home;
/* REG18[1] enables cell charging; REG64[2:0] selects charge voltage. */
enum { CHARGER_REG = 0x18, CHARGER_ENABLE = 2,
       CHARGE_VOLTAGE_REG = 0x64, CHARGE_VOLTAGE_MASK = 7,
       CHARGE_VOLTAGE_4100 = 2, CHARGE_VOLTAGE_4200 = 3,
       CHARGE_OFF = 100, CHARGE_RESUME_GAP = 5 };
static uint8_t battery_charge_target; /* 0=untouched, 80/90=limit, 100=off. */
static bool legacy_charge_voltage;
static bool battery_charge_applied;
static device_key boot_key;
static bool boot_ready, screen_off;
static int brightness = 70;
static int64_t power_off_requested_ms;
static lv_obj_t *power_notice, *home_screen, *power_label, *wifi_label, *bt_label;
static lv_obj_t *shutdown_icon;
static unsigned shutdown_icon_seconds, shutdown_icon_minutes, shutdown_icon_total;
static bool pixel_status_hidden;
static atomic_int volume = 35, audio_state;
static atomic_bool muted, test_requested, navigation_cancelled;
static atomic_int navigation_pending;
static TaskHandle_t audio_task;
static const char *audio_states[] = {"就绪 / 点击试听", "正在启动音频", "正在播放测试音", "试听完成", "音频不可用", "已静音", "正在播报导航", "播报完成"};

static bool pmu_read(uint8_t reg, uint8_t *data, size_t size)
{
    return pmu && i2c_master_transmit_receive(pmu, &reg, 1, data, size, 15) == ESP_OK;
}
static bool pmu_write(uint8_t reg, uint8_t value)
{
    uint8_t data[] = {reg, value};
    return pmu && i2c_master_transmit(pmu, data, sizeof(data), 15) == ESP_OK;
}
static bool pmu_enable(uint8_t reg, uint8_t bits)
{
    uint8_t value;
    return pmu_read(reg, &value, 1) && pmu_write(reg, value | bits);
}
static bool pmu_configure_power_key(void)
{
    uint8_t timing, control, check;
    /* OFFLEVEL=6 s; leave ONLEVEL and the long-press IRQ timing alone. */
    if (!pmu_read(0x27, &timing, 1) ||
        !pmu_write(0x27, (timing & ~0x0c) | 0x04) ||
        !pmu_read(0x27, &check, 1) || (check & 0x0c) != 0x04) return false;
    /* Enable hardware power-off and select power-off, not restart. Preserve
     * the temperature protection and all unrelated power settings. */
    return pmu_read(0x22, &control, 1) &&
           pmu_write(0x22, (control & ~0x01) | 0x02) &&
           pmu_read(0x22, &check, 1) && (check & 0x03) == 0x02;
}
device_power device_power_snapshot(void) { return power_state; }
bool device_screen_is_off(void) { return screen_off||screen_care_is_asleep(); }
static bool panel_awake(bool awake,void *context)
{
    (void)context;
    if(!gauge_display_power(awake))return false;
    if(awake)gauge_display_brightness_set(brightness);
    return true;
}
void device_brightness_set(int value)
{
    brightness = value < 10 ? 10 : value > 100 ? 100 : value;
    if (!device_screen_is_off()) gauge_display_brightness_set(brightness);
}
static void power_notice_hide(lv_event_t *event)
{
    (void)event;lv_obj_add_flag(power_notice,LV_OBJ_FLAG_HIDDEN);
}
static void power_off_failed(void)
{
    screen_off=false;
    screen_care_wake();
    if(power_notice){lv_obj_remove_flag(power_notice,LV_OBJ_FLAG_HIDDEN);lv_obj_move_foreground(power_notice);}
    ESP_LOGW(TAG,"Power-off failed; hold PWR for 6 seconds");
}
bool device_power_off(void)
{
    if(screen_off)return true;
    /* AXP2101 common config bit 0 requests PMU power-off. Do not blank the
     * panel first: an I2C failure must leave an operable, visible device. */
    ESP_LOGI(TAG,"Requesting AXP2101 power-off / PWR to start");
    if(!pmu_enable(0x10,1)){power_off_failed();return false;}
    screen_off=true;power_off_requested_ms=esp_timer_get_time()/1000;
    return true;
}
static void load_car_usb_settings(nvs_handle_t handle)
{
    uint8_t value;
    if (nvs_get_u8(handle, "usb_shutdown", &value) == ESP_OK && car_usb_delay_valid(value & 0x7f)) {
        car_usb = (car_usb_config){(value & 0x80) != 0, value & 0x7f};
    } else if (nvs_get_u8(handle, "car_usb", &value) == ESP_OK && value <= 1) {
        car_usb = (car_usb_config){value != 0, CAR_USB_DEFAULT_DELAY};
    }
    if (nvs_get_u8(handle, "idle_return", &value) == ESP_OK &&
        idle_return_delay_valid(value)) idle_minutes = value;
}
car_usb_config device_car_usb_power_get_config(void) { return car_usb; }
bool device_car_usb_power_set_config(car_usb_config config)
{
    nvs_handle_t handle;
    if (!car_usb_delay_valid(config.delay_minutes) ||
        nvs_open("gauge_ui", NVS_READWRITE, &handle) != ESP_OK) return false;
    uint8_t value = config.delay_minutes | (config.enabled ? 0x80 : 0);
    esp_err_t err = nvs_set_u8(handle, "usb_shutdown", value);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    if (err != ESP_OK) return false;
    car_usb = config;
    car_power_state = (car_usb_power){0};
    return true;
}
unsigned device_car_usb_remaining_seconds(void)
{
    int64_t left_ms = car_power_state.deadline_ms - esp_timer_get_time() / 1000;
    return left_ms > 0 ? (unsigned)((left_ms + 999) / 1000) : 0;
}
uint8_t device_idle_return_minutes(void) { return idle_minutes; }
bool device_idle_return_set(uint8_t minutes)
{
    nvs_handle_t handle;
    if (!idle_return_delay_valid(minutes) ||
        nvs_open("gauge_ui", NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t err = nvs_set_u8(handle, "idle_return", minutes);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    if (err != ESP_OK) return false;
    idle_minutes = minutes;
    obd_idle = map_idle = (idle_return_state){0};
    return true;
}
void device_idle_register_obd_screen(lv_obj_t *screen, lv_event_cb_t return_home)
{ obd_screen = screen; obd_return_home = return_home; }
void device_idle_register_map_screen(lv_obj_t *screen, lv_event_cb_t return_home)
{ map_screen = screen; map_return_home = return_home; }
static bool restore_legacy_charge_voltage(void)
{
    if (!legacy_charge_voltage) return true;
    uint8_t reg, check;
    if (!pmu_read(CHARGE_VOLTAGE_REG, &reg, 1)) return false;
    if ((reg & CHARGE_VOLTAGE_MASK) == CHARGE_VOLTAGE_4100) {
        if (!pmu_write(CHARGE_VOLTAGE_REG, (reg & ~CHARGE_VOLTAGE_MASK) | CHARGE_VOLTAGE_4200) ||
            !pmu_read(CHARGE_VOLTAGE_REG, &check, 1) ||
            (check & CHARGE_VOLTAGE_MASK) != CHARGE_VOLTAGE_4200) return false;
        ESP_LOGI(TAG, "Migrated old 4.1 V charge profile to 4.2 V");
    }
    legacy_charge_voltage = false;
    return true;
}
static bool apply_battery_charge_target(device_power power)
{
    if (!battery_charge_target) return true;
    if (!restore_legacy_charge_voltage()) return battery_charge_applied = false;
    uint8_t reg, check;
    if (!pmu_read(CHARGER_REG, &reg, 1)) return battery_charge_applied = false;
    bool enable = (reg & CHARGER_ENABLE) != 0;
    if (battery_charge_target != CHARGE_OFF) {
        if (!power.valid || !power.battery_present || power.percent < 0)
            return battery_charge_applied = false;
        if (power.percent >= battery_charge_target) enable = false;
        else if (power.percent <= battery_charge_target - CHARGE_RESUME_GAP) enable = true;
    } else enable = true;
    uint8_t desired = (reg & ~CHARGER_ENABLE) | (enable ? CHARGER_ENABLE : 0);
    bool report = !battery_charge_applied || desired != reg;
    battery_charge_applied = (reg == desired || pmu_write(CHARGER_REG, desired)) &&
        pmu_read(CHARGER_REG, &check, 1) && (check & CHARGER_ENABLE) == (desired & CHARGER_ENABLE);
    if (!battery_charge_applied) ESP_LOGW(TAG, "Battery charger state could not be verified");
    else if (report) ESP_LOGI(TAG, "Battery cap %u%% at gauge %d%%: charger %s (verified)",
                             device_battery_charge_limit(), power.percent, enable ? "on" : "off");
    return battery_charge_applied;
}
static void load_battery_charge_target(nvs_handle_t handle)
{
    uint8_t target;
    if (nvs_get_u8(handle, "charge_target", &target) != ESP_OK) return;
    if (target == CHARGE_VOLTAGE_4100) {
        battery_charge_target = 80;
        legacy_charge_voltage = true;
    } else if (target == CHARGE_VOLTAGE_4200) battery_charge_target = CHARGE_OFF;
    else if (target == 80 || target == 90 || target == CHARGE_OFF) battery_charge_target = target;
    if (battery_charge_target && !restore_legacy_charge_voltage())
        ESP_LOGW(TAG, "Legacy charge voltage could not be restored");
}
uint8_t device_battery_charge_limit(void)
{ return battery_charge_target == CHARGE_OFF ? 0 : battery_charge_target; }
bool device_battery_protection_pending(void) { return battery_charge_target && !battery_charge_applied; }
bool device_battery_charge_limit_set(uint8_t percent)
{
    if (percent != 0 && percent != 80 && percent != 90) return false;
    if (!restore_legacy_charge_voltage()) return false;
    uint8_t target = percent ? percent : CHARGE_OFF;
    if (target != battery_charge_target) {
        nvs_handle_t handle;
        if (nvs_open("gauge_ui", NVS_READWRITE, &handle) != ESP_OK) return false;
        esp_err_t err = nvs_set_u8(handle, "charge_target", target);
        if (err == ESP_OK) err = nvs_commit(handle);
        nvs_close(handle);
        if (err != ESP_OK) return false;
        /* Persist before applying so a reboot can finish an interrupted change. */
        battery_charge_target = target;
    }
    return apply_battery_charge_target(power_state);
}
int device_volume(void) { return atomic_load(&volume); }
bool device_muted(void) { return atomic_load(&muted); }
void device_audio_set(int value, bool mute)
{
    atomic_store(&volume, value < 0 ? 0 : value > 100 ? 100 : value);
    atomic_store(&muted, mute);
    if (audio_task) xTaskNotifyGive(audio_task);
}
bool device_audio_save(void)
{
    nvs_handle_t handle;
    if (nvs_open("gauge_ui", NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t err = nvs_set_u8(handle, "volume", device_volume());
    if (err == ESP_OK) err = nvs_set_u8(handle, "mute", device_muted());
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err == ESP_OK;
}
const char *device_audio_status(void) { return audio_states[atomic_load(&audio_state)]; }
void device_audio_navigation_play(nav_voice_cue cue)
{
    if (cue <= NAV_VOICE_NONE || cue > NAV_VOICE_RIGHT) return;
    if (!audio_task || device_muted() || !device_volume() || atomic_load(&audio_state) == 4) return;
    atomic_store(&navigation_cancelled, false);
    atomic_store(&navigation_pending, cue);
    ESP_LOGI(TAG, "Navigation voice queued: %s", navigation_clip_names[cue]);
    xTaskNotifyGive(audio_task);
}
void device_audio_navigation_cancel(void)
{
    atomic_store(&navigation_pending, NAV_VOICE_NONE);
    atomic_store(&navigation_cancelled, true);
}
static bool play_navigation(esp_codec_dev_handle_t speaker, nav_voice_cue cue, int16_t *samples)
{
    if (cue <= NAV_VOICE_NONE || cue > NAV_VOICE_RIGHT) return false;
    const uint8_t *start = navigation_clips[cue];
#ifdef ESP_PLATFORM
    const uint8_t *end = navigation_clip_ends[cue];
    size_t length = (uintptr_t)end - (uintptr_t)start;
#else
    size_t length = 16;
#endif
    if (!length || (length & 1)) return false;
    int applied_volume = -1;
    for (size_t offset = 0; offset < length; offset += 512) {
        if (atomic_load(&navigation_cancelled) || atomic_load(&navigation_pending) || device_muted() || !device_volume()) return true;
        int volume = device_volume();
        if (volume != applied_volume) {
            if (esp_codec_dev_set_out_vol(speaker, volume) != ESP_OK ||
                esp_codec_dev_set_out_mute(speaker, false) != ESP_OK) return false;
            applied_volume = volume;
        }
        size_t count = length - offset < 512 ? length - offset : 512;
        memcpy(samples, start + offset, count);
        if (esp_codec_dev_write(speaker, samples, count) != ESP_OK) return false;
    }
    return true;
}
static void audio_worker(void *arg)
{
    (void)arg;
    esp_codec_dev_handle_t speaker = NULL;
    bool open = false, failed = false;
    int16_t samples[256];
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        nav_voice_cue cue = atomic_exchange(&navigation_pending, NAV_VOICE_NONE);
        bool play = cue != NAV_VOICE_NONE || atomic_exchange(&test_requested, false);
        if (!play && !open) continue;
        if (play && (device_muted() || !device_volume())) { atomic_store(&audio_state, 5); continue; }
        if (failed) { atomic_store(&audio_state, 4); continue; }
        if (!speaker) speaker = bsp_audio_codec_speaker_init();
        if (!speaker) { failed = true; atomic_store(&audio_state, 4); continue; }
        if (!open) {
            esp_codec_dev_sample_info_t format = {.sample_rate = 22050, .channel = 1, .bits_per_sample = 16};
            open = esp_codec_dev_open(speaker, &format) == ESP_OK;
        }
        if (!open) { failed = true; atomic_store(&audio_state, 4); continue; }
        ESP_LOGI(TAG, "Audio ready; internal heap=%u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
        if (!play) continue; /* Codec is muted between tones; desired settings apply below. */
        atomic_store(&audio_state, cue == NAV_VOICE_NONE ? 2 : 6);
        bool ok = true;
        if (cue != NAV_VOICE_NONE) ok = play_navigation(speaker, cue, samples);
        /* 220 ms, 660 Hz, with short fades. Update mute/volume per chunk. */
        for (int offset = 0; cue == NAV_VOICE_NONE && offset < 4851 && ok; offset += 256) {
            int count = 4851 - offset < 256 ? 4851 - offset : 256;
            int vol = device_volume(); bool mute = device_muted() || vol == 0;
            ok = esp_codec_dev_set_out_vol(speaker, vol) == ESP_OK &&
                 esp_codec_dev_set_out_mute(speaker, mute) == ESP_OK;
            for (int i = 0; i < count; i++) {
                int n = offset + i;
                float envelope = fminf(1, fminf(n / 220.0f, (4850 - n) / 220.0f));
                samples[i] = (int16_t)(5000 * envelope * sinf(2 * 3.14159265f * 660 * n / 22050));
            }
            if (ok) ok = esp_codec_dev_write(speaker, samples, count * sizeof(samples[0])) == ESP_OK;
        }
        /* Flush the DMA tail before muting, so stale samples cannot pop on the next TEST. */
        if (ok) {
            for (int i = 0; i < 256; i++) samples[i] = 0;
            for (int i = 0; i < 8 && ok; i++) ok = esp_codec_dev_write(speaker, samples, sizeof(samples)) == ESP_OK;
        }
        if (esp_codec_dev_set_out_mute(speaker, true) != ESP_OK) ok = false;
        if (esp_codec_dev_close(speaker) != ESP_OK) ok = false;
        open = false;
        atomic_store(&audio_state, ok ? (cue == NAV_VOICE_NONE ? 3 : 7) : 4);
        if (ok && cue == NAV_VOICE_NONE) ESP_LOGI(TAG, "Audio test complete");
        else if (ok) ESP_LOGI(TAG, "Navigation voice complete");
        else ESP_LOGW(TAG, "Audio test failed");
    }
}
bool device_audio_test(void)
{
    if (!audio_task || atomic_load(&audio_state) == 1 || atomic_load(&audio_state) == 2 || atomic_load(&audio_state) == 6) return false;
    atomic_store(&audio_state, 1);
    atomic_store(&test_requested, true);
    xTaskNotifyGive(audio_task);
    return true;
}
static lv_obj_t *status_label(lv_obj_t *parent, int x, int y, int width)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_width(label, width);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(label, ui_font(&lv_font_montserrat_16), 0);
    lv_obj_align(label, LV_ALIGN_CENTER, x, y);
    return label;
}
static void draw_shutdown_icon(lv_event_t *event)
{
    if (!shutdown_icon_total || !shutdown_icon_minutes) return;
    lv_area_t bounds;
    lv_obj_get_coords(shutdown_icon, &bounds);
    lv_draw_arc_dsc_t segment;
    lv_draw_arc_dsc_init(&segment);
    segment.center = (lv_point_t){bounds.x1 + 19, bounds.y1 + 19};
    segment.radius = 18;
    segment.width = 3;
    lv_layer_t *layer = lv_event_get_layer(event);
    unsigned segment_angle = 360 / shutdown_icon_total;
    /* One segment per configured minute, starting at the top. The current
     * minute drains by seconds so the countdown stays visibly in motion. */
    for (unsigned i = 0; i < shutdown_icon_total; i++) {
        segment.start_angle = 270 + i * segment_angle + 4;
        segment.end_angle = segment.start_angle + segment_angle - 8;
        segment.color = lv_color_hex(i < shutdown_icon_minutes - 1 ? 0xf1ae66 : 0x394047);
        lv_draw_arc(layer, &segment);
        if (i == shutdown_icon_minutes - 1) {
            unsigned seconds = shutdown_icon_seconds - i * 60;
            segment.end_angle = segment.start_angle + (segment_angle - 8) * seconds / 60;
            if (segment.end_angle > segment.start_angle) {
                segment.color = lv_color_hex(0xf1ae66);
                lv_draw_arc(layer, &segment);
            }
        }
    }
}
static void update_shutdown_icon(void)
{
    unsigned seconds = car_power_state.attempts ? 0 : device_car_usb_remaining_seconds();
    unsigned minutes = (seconds + 59) / 60;
    if (seconds == shutdown_icon_seconds &&
        (!seconds || shutdown_icon_total == car_usb.delay_minutes)) return;
    shutdown_icon_seconds = seconds;
    shutdown_icon_minutes = minutes;
    shutdown_icon_total = car_usb.delay_minutes;
    if (minutes && !pixel_status_hidden) {
        lv_obj_remove_flag(shutdown_icon, LV_OBJ_FLAG_HIDDEN);
        lv_obj_invalidate(shutdown_icon);
    } else {
        lv_obj_add_flag(shutdown_icon, LV_OBJ_FLAG_HIDDEN);
    }
}
void device_services_home_page_changed(bool pixel_page)
{
    pixel_status_hidden = pixel_page;
    if (!power_label) return;
    lv_obj_t *labels[] = {power_label, wifi_label, bt_label};
    for (unsigned i = 0; i < sizeof(labels) / sizeof(labels[0]); i++) {
        if (pixel_page) lv_obj_add_flag(labels[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(labels[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (pixel_page || !shutdown_icon_minutes) lv_obj_add_flag(shutdown_icon, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(shutdown_icon, LV_OBJ_FLAG_HIDDEN);
}
static void update_home(void)
{
    if (lv_screen_active() != home_screen || device_screen_is_off()) return;
    update_shutdown_icon();
    char text[64];
    if (!power_state.valid) snprintf(text, sizeof(text), LV_SYMBOL_BATTERY_EMPTY " --");
    else if (!power_state.battery_present) snprintf(text, sizeof(text), "%s 无电池", power_state.usb ? LV_SYMBOL_USB : LV_SYMBOL_BATTERY_EMPTY);
    else {
        const char *icon = power_state.percent > 75 ? LV_SYMBOL_BATTERY_FULL : power_state.percent > 40 ? LV_SYMBOL_BATTERY_3 :
            power_state.percent > 15 ? LV_SYMBOL_BATTERY_2 : LV_SYMBOL_BATTERY_EMPTY;
        if (power_state.percent < 0) snprintf(text, sizeof(text), "%s --", icon);
        else snprintf(text, sizeof(text), "%s %d%% %s", icon, power_state.percent, power_state.charging ? LV_SYMBOL_CHARGE : power_state.usb ? LV_SYMBOL_USB : "");
    }
    ui_label_text(power_label, text);
    ui_label_color(power_label, lv_color_hex(power_state.battery_present && power_state.percent >= 0 && power_state.percent <= 15 ? 0xf17a5e : 0xb8c5ce));
    wifi_status ws = wifi_manager_status();
    snprintf(text, sizeof(text), LV_SYMBOL_WIFI " %s", ws == WIFI_ONLINE ? "已连接" : ws == WIFI_CONNECTING ? "连接中" : ws == WIFI_SCANNING ? "扫描" : ws == WIFI_FAILED ? "失败" : ws == WIFI_IDLE ? "空闲" : "关闭");
    ui_label_text(wifi_label, text);
    ui_label_color(wifi_label, lv_color_hex(ws == WIFI_ONLINE ? 0x75d8ac : 0x96a4af));
    cx_status cs = cx_ble_status(); map_ble_state ms = map_ble_status();
    bool cx = cx_ble_is_enabled() && (cs == CX_READY || cs == CX_STREAMING);
    bool obd = cx && cs == CX_STREAMING;
    const char *bt = obd && ms == MAP_CONNECTED ? "OBD已连+手机" : obd ? "OBD已连" :
        cx && ms == MAP_CONNECTED ? "CX已连+手机" : cx ? "CX已连" : ms == MAP_CONNECTED ? "手机已连" :
        ms == MAP_ADVERTISING ? "等待手机" : !cx_ble_is_enabled() ? "空闲" :
        cs == CX_CONNECTING ? "连接中" : cs == CX_PAIRING ? "配对中" :
        cs == CX_FAILED ? "失败" : cs == CX_RETRY_WAIT ? "重试" : "扫描";
    snprintf(text, sizeof(text), LV_SYMBOL_BLUETOOTH " %s", bt); ui_label_text(bt_label, text);
    ui_label_color(bt_label, lv_color_hex(obd ? 0x75d8ac : cx || ms == MAP_CONNECTED ? 0x75b8ff : 0x96a4af));
}
static void poll(lv_timer_t *timer)
{
    (void)timer;
    int64_t now = esp_timer_get_time() / 1000;
    if(screen_off&&now-power_off_requested_ms>=1500)power_off_failed();
    bool manual_off = boot_ready && device_key_update(&boot_key, gpio_get_level(GPIO_NUM_0) == 0, now);
    bool home_active = lv_screen_active() == home_screen;
    if (!home_active) car_power_state = (car_usb_power){0};
    static unsigned step;
    if (pmu) {
        uint8_t irq;
        if (pmu_read(0x49, &irq, 1) && (irq & 8) && pmu_write(0x49, 8)) manual_off = true;
    }
    if (manual_off) device_power_off();
    if (pmu) {
        if (++step % 20 == 1) {
            uint8_t status[2], percent;
            power_state = (device_power){.percent = -1};
            if (pmu_read(0x00, status, 2)) {
                int pct = pmu_read(0xa4, &percent, 1) ? percent : -1;
                power_state = device_power_decode(status[0], status[1], pct);
            }
            if (battery_charge_target) apply_battery_charge_target(power_state);
            if (!manual_off && !screen_off &&
                car_usb_power_update(&car_power_state, car_usb, power_state, !home_active, now)) {
                ESP_LOGI(TAG, "Automatic power-off on home; usb=%d attempt=%u",
                         power_state.usb, car_power_state.attempts);
                device_power_off();
            }
            bool obd_active = lv_screen_active() == obd_screen;
            bool map_active = lv_screen_active() == map_screen;
            bool engine_running = false;
            if (obd_active && cx_ble_is_enabled() && cx_ble_status() == CX_STREAMING) {
                telemetry sample;
                double rpm;
                engine_running = obd_transport_snapshot(&sample) &&
                    telemetry_get(&sample, METRIC_RPM, now, 5000, &rpm) && rpm > 0;
            }
            map_navigation_info route = {0};
            bool replay = map_active && map_demo_active();
            if (map_active) route = replay ? map_demo_navigation(now) : map_navigation_status(now);
            bool navigating = route.active &&
                !(route.flags & (MAP_NAV_ARRIVED | MAP_NAV_PAUSED)) &&
                !(replay && map_demo_paused());
            map_fix fix = {0};
            bool map_idle_eligible = map_active && !navigating && !screen_off;
            bool has_fix = map_idle_eligible && (replay ? map_demo_fix(&fix) : map_ble_snapshot(&fix));
            map_location_sample location = {0};
            if (has_fix && map_fix_fresh(&fix, now)) {
                location = (map_location_sample){.fresh = true,
                    .latitude_e7 = fix.latitude_e7, .longitude_e7 = fix.longitude_e7,
                    .speed_cm_s = fix.speed_cm_s, .accuracy_cm = fix.accuracy_cm};
            }
            bool stationary_due = map_stationary_update(&map_stationary,
                map_idle_eligible, location, now);
            if (!manual_off && !screen_off &&
                idle_return_update(&obd_idle, idle_minutes, obd_active && !engine_running, now)) {
                ESP_LOGI(TAG, "OBD idle: returning Home after %u minutes", idle_minutes);
                if (obd_return_home) obd_return_home(NULL);
            }
            bool navigation_idle_due = idle_return_update(&map_idle,
                idle_minutes, map_idle_eligible, now);
            if (!manual_off && !screen_off && (stationary_due || navigation_idle_due)) {
                ESP_LOGI(TAG, "Map %s: returning Home", stationary_due ? "stationary 5 minutes" : "navigation idle");
                if (map_return_home) map_return_home(NULL);
            }
            if (!home_active && lv_screen_active() == home_screen)
                car_usb_power_update(&car_power_state, car_usb, power_state, false, now);
        }
    }
    if (step % 5 == 0 || !pmu) update_home();
}
void device_services_init(lv_obj_t *home)
{
    pixel_status_hidden = false;
    home_screen = home;
    power_label = status_label(home, 0, -188, 210);
    shutdown_icon = lv_obj_create(home);
    lv_obj_remove_style_all(shutdown_icon);
    lv_obj_remove_flag(shutdown_icon, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(shutdown_icon, 38, 38);
    lv_obj_align(shutdown_icon, LV_ALIGN_BOTTOM_MID, 0, -32);
    lv_obj_add_flag(shutdown_icon, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(shutdown_icon, draw_shutdown_icon, LV_EVENT_DRAW_MAIN_END, NULL);
    lv_obj_t *power_glyph = lv_label_create(shutdown_icon);
    lv_label_set_text_static(power_glyph, LV_SYMBOL_POWER);
    lv_obj_set_style_text_font(power_glyph, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(power_glyph, lv_color_hex(0xf1ae66), 0);
    lv_obj_center(power_glyph);
    wifi_label = status_label(home, -80, -157, 125);
    bt_label = status_label(home, 75, -157, 145);
    power_notice=lv_label_create(lv_layer_top());
    lv_obj_set_style_text_font(power_notice,ui_font(&lv_font_montserrat_16),0);
    ui_label_text(power_notice,"关机失败\n请长按 PWR 键 6 秒\n点击关闭提示");
    lv_obj_set_width(power_notice,290);lv_obj_center(power_notice);
    lv_obj_set_style_bg_color(power_notice,lv_color_hex(0x302018),0);
    lv_obj_set_style_bg_opa(power_notice,LV_OPA_COVER,0);
    lv_obj_set_style_text_color(power_notice,lv_color_hex(0xffffff),0);
    lv_obj_set_style_text_align(power_notice,LV_TEXT_ALIGN_CENTER,0);
    lv_obj_set_style_pad_all(power_notice,16,0);
    lv_obj_add_flag(power_notice,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(power_notice,power_notice_hide,LV_EVENT_CLICKED,NULL);
    gpio_config_t cfg = {.pin_bit_mask = 1ULL << GPIO_NUM_0, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE};
    boot_ready = gpio_config(&cfg) == ESP_OK;
    bool pressed = gpio_get_level(GPIO_NUM_0) == 0;
    boot_key = (device_key){.raw = pressed, .stable = pressed, .armed = !pressed, .changed_ms = esp_timer_get_time() / 1000};
    i2c_device_config_t config = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x34, .scl_speed_hz = 100000};
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    uint8_t chip;
    if (bus && i2c_master_bus_add_device(bus, &config, &pmu) == ESP_OK && pmu_read(3, &chip, 1) && chip == 0x4a) {
        uint8_t cause[2];
        if (pmu_read(0x20, cause, sizeof(cause))) {
            ESP_LOGI(TAG, "AXP2101 start=0x%02x (PWR=%u VBUS=%u) last-off=0x%02x",
                     cause[0], (unsigned)(cause[0] & 1), (unsigned)((cause[0] >> 2) & 1), cause[1]);
        }
        /* Hardware power-key shutdown remains independent of the UI task. */
        bool ok = pmu_enable(0x68, 1) && pmu_enable(0x18, 8) && pmu_write(0x49, 8) && pmu_enable(0x41, 8);
        ESP_LOGI(TAG, "AXP2101 detected; telemetry/key setup %s", ok ? "ready" : "incomplete");
        if (pmu_configure_power_key()) ESP_LOGI(TAG, "PWR hardware shutdown: hold 6 seconds");
        else ESP_LOGW(TAG, "PWR hardware shutdown configuration failed");
    } else {
        if (pmu) i2c_master_bus_rm_device(pmu);
        pmu = NULL; ESP_LOGW(TAG, "Power telemetry unavailable");
    }
    nvs_handle_t handle; uint8_t value;
    if (nvs_open("gauge_ui", NVS_READONLY, &handle) == ESP_OK) {
        if (nvs_get_u8(handle, "volume", &value) == ESP_OK && value <= 100) atomic_store(&volume, value);
        if (nvs_get_u8(handle, "mute", &value) == ESP_OK && value <= 1) atomic_store(&muted, value != 0);
        load_car_usb_settings(handle);
        load_battery_charge_target(handle);
        nvs_close(handle);
    }
    screen_care_init(lv_display_get_default(),gauge_display_touch(),(screen_care_io){panel_awake,NULL});
    if (xTaskCreate(audio_worker, "device_audio", 4096, NULL, 3, &audio_task) != pdPASS) {
        audio_task = NULL; atomic_store(&audio_state, 4);
    }
    poll(NULL);
    lv_timer_create(poll, 50, NULL);
    ESP_LOGI(TAG, "Device controls ready; power valid=%d battery=%d usb=%d percent=%d; internal heap=%u",
             power_state.valid, power_state.battery_present, power_state.usb, power_state.percent,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}
