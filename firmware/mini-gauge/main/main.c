#include "ui_updates.h"
#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "cx_ble.h"
#include "telemetry.h"
#include "settings_ui.h"
#include "display_setup.h"
#include "device_services.h"
#include "dashboard_ui.h"
#include "pixel_home.h"
#include "boot_animation.h"
#include "obd_transport.h"
#include "obd_runtime.h"
#include "obd_session.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "screen_care.h"
#include "fuel_calibration.h"
#include "fuel_tracker.h"
#include "accel_ui.h"
#include "maze_ui.h"
#include "clock_sync.h"
#ifdef OBD_DESK_BENCH
#include "obd.h"
#endif
#include <stdio.h>

static const char *TAG = "mini_gauge";
static unsigned page;
static telemetry data;
static lv_obj_t *home_screen, *gauge_screen, *accel_screen, *maze_screen;
static lv_obj_t *title_label, *value_label, *unit_label, *detail_label;
static lv_obj_t *mode_label, *status_label, *peak_label;
static dashboard_view view;
static dashboard_arc_motion arc_motion;
static void update_ui(lv_timer_t *timer);
static bool obd_ready;
static enum { OBD_AUTO, OBD_FORCED_ON, OBD_FORCED_OFF } obd_override;
static void sync_obd(void);
#ifdef OBD_DESK_BENCH
static bool bench_running;
#endif

static void finish_boot_animation(void *context)
{
    lv_obj_t *boot_screen = context;
    lv_screen_load(home_screen);
    sync_obd();
    lv_obj_delete_async(boot_screen);
}

static void sync_obd(void)
{
    if(!obd_ready)return;
    lv_obj_t *active=lv_screen_active();
    bool wanted=obd_override!=OBD_FORCED_OFF;
    obd_poll_mode mode=!wanted ? OBD_POLL_OFF : active==gauge_screen||active==accel_screen ? OBD_POLL_FULL :
        active==home_screen ? OBD_POLL_HOME : OBD_POLL_SPEED;
    if(obd_transport_mode()!=mode)obd_transport_set_mode(mode);
    if(cx_ble_is_enabled()!=wanted)cx_ble_set_enabled(wanted);
}

void obd_runtime_user_enable(bool enabled)
{
    obd_override=enabled ? OBD_FORCED_ON : OBD_FORCED_OFF;
    sync_obd();
}

typedef enum { PEAK_NONE, PEAK_HIGH, PEAK_LOW } peak_kind;
typedef struct { const char *title, *unit; metric_id primary, secondary;
                 const char *secondary_name, *secondary_unit; unsigned arc_max;
                 peak_kind peak; uint32_t focus; } page_config;
/* focus = PIDs polled twice as often as the rest while the page is shown.
 * Boost needs only manifold pressure fast; barometric pressure barely moves. */
static const page_config pages[] = {
    {"发动机转速", "rpm", METRIC_RPM, METRIC_COUNT, NULL, NULL, 7000, PEAK_HIGH, OBD_FOCUS(METRIC_RPM)},
    {"车速", "km/h", METRIC_SPEED, METRIC_COUNT, NULL, NULL, 240, PEAK_HIGH, OBD_FOCUS(METRIC_SPEED)},
    {"冷却液温度", "°C", METRIC_COOLANT, METRIC_OIL, "机油温度", "°C", 150, PEAK_HIGH,
     OBD_FOCUS(METRIC_COOLANT) | OBD_FOCUS(METRIC_OIL)},
    {"增压压力", "bar", METRIC_BOOST, METRIC_BAROMETRIC, "大气压力", "kPa", 200, PEAK_HIGH, OBD_FOCUS(METRIC_MANIFOLD)},
    {"进气温度", "°C", METRIC_INTAKE_TEMP, METRIC_AMBIENT_TEMP, "车外温度", "°C", 120, PEAK_HIGH,
     OBD_FOCUS(METRIC_INTAKE_TEMP)},
    {"ECU 电压", "V", METRIC_VOLTAGE, METRIC_COUNT, NULL, NULL, 16, PEAK_LOW, OBD_FOCUS(METRIC_VOLTAGE)},
    {"燃油余量", "%", METRIC_FUEL, METRIC_COUNT, NULL, NULL, 100, PEAK_NONE, OBD_FOCUS(METRIC_FUEL)},
    /* Ported from obd-dashboard codex/round-obd-engine-data. */
    {"发动机负荷", "%", METRIC_ENGINE_LOAD, METRIC_THROTTLE_POSITION, "节气门开度", "%", 100, PEAK_HIGH,
     OBD_FOCUS(METRIC_ENGINE_LOAD) | OBD_FOCUS(METRIC_THROTTLE_POSITION)},
    /* PID 0E spans -64..63.5 degrees; arc_units() shifts it to 0..128. */
    {"点火提前角", "°", METRIC_IGNITION_ADVANCE, METRIC_COUNT, NULL, NULL, 128, PEAK_NONE,
     OBD_FOCUS(METRIC_IGNITION_ADVANCE)}
};
#define PAGE_COUNT (sizeof(pages) / sizeof(pages[0]))
_Static_assert(PAGE_COUNT <= DASHBOARD_PAGE_DOTS, "one page dot per gauge page");
/* Slow-moving values stay on screen longer while the visible page has priority. */
static int64_t max_age_ms(metric_id metric)
{
    return metric == METRIC_BAROMETRIC || metric == METRIC_AMBIENT_TEMP ? 60000 : 5000;
}
/* Adaptive pages: once the vehicle has answered anything, hide pages whose
 * main reading this ECU never provided. Until then every page is offered.
 * Sample validity lasts for the whole vehicle session (cleared on disconnect). */
static bool any_reading(void)
{
    for (unsigned m = 0; m < METRIC_COUNT; m++) if (data.samples[m].valid) return true;
    return false;
}
static bool page_available(unsigned index)
{
    if (index == 0 || !any_reading()) return true;
    metric_id m = pages[index].primary;
    if (m == METRIC_BOOST) m = METRIC_MANIFOLD;
    return data.samples[m].valid;
}
static unsigned step_page(unsigned from, int step)
{
    unsigned index = from;
    for (unsigned i = 0; i < PAGE_COUNT; i++) {
        index = (index + PAGE_COUNT + step) % PAGE_COUNT;
        if (page_available(index)) return index;
    }
    return from;
}
static void show_page(int step)
{
    unsigned shown = 0, position = 0;
    for (unsigned i = 0; i < PAGE_COUNT; i++) {
        if (!page_available(i)) continue;
        if (i == page) position = shown;
        shown++;
    }
    obd_transport_set_focus(pages[page].focus);
    dashboard_show_page(&view, position, shown, step);
    update_ui(NULL);
}

static void retry_connection(lv_event_t *event)
{
    (void)event;
    telemetry_clear(&data);
    obd_override=OBD_AUTO;
    obd_transport_set_mode(OBD_POLL_OFF);
    cx_ble_set_enabled(false);
    sync_obd();
    update_ui(NULL);
}
static void next_page(lv_event_t *event) { (void)event; page = step_page(page, 1); show_page(1); }
static void swipe_page(lv_event_t *event)
{
    int step=dashboard_swipe_step(event);
    if(!step)return;
    page=step_page(page,step);
    show_page(step);
}
/* Long press on the gauge starts new peak/low records. */
static void reset_peaks(lv_event_t *event)
{
    if(lv_event_get_target(event)!=lv_event_get_current_target(event))return;
    obd_transport_clear_extremes();
    telemetry_clear_extremes(&data);
    update_ui(NULL);
}
static void go_home(lv_event_t *event)
{
    (void)event;
    telemetry_clear(&data);
    lv_screen_load(home_screen);
    sync_obd();
}
static void open_gauge(lv_event_t *event)
{
    (void)event;
    page=0;
    if(obd_override==OBD_FORCED_OFF)obd_override=OBD_AUTO;
    telemetry_clear(&data);
    fuel_calibration_clear_sample();
    lv_screen_load(gauge_screen);
    dashboard_arc_sweep(&arc_motion);
    /* Keys stay hidden until a tap: the dimmed overlay would slow the sweep. */
    dashboard_controls_show(&view, false);
    sync_obd();
    show_page(0);
}
static void open_settings(lv_event_t *event) { (void)event; settings_ui_open(); sync_obd(); }
/* Tilt maze: only vehicle speed is polled (the default for other screens),
 * so the game can pause as soon as the car moves. */
static void open_maze(lv_event_t *event)
{
    (void)event;
    if(obd_override==OBD_FORCED_OFF)obd_override=OBD_AUTO;
    lv_screen_load(maze_screen);
    sync_obd();
}
/* Moving from 5 km/h, stopped at 1 km/h or below; without any OBD link the
 * car is taken as parked, and stale readings keep the last decision. */
static void update_maze_lock(int64_t now_ms)
{
    static bool moving;
    telemetry sample;
    double speed;
    bool streaming=cx_ble_is_enabled()&&cx_ble_status()==CX_STREAMING;
    if(!streaming)moving=false;
    else if(obd_transport_snapshot(&sample)&&telemetry_get(&sample,METRIC_SPEED,now_ms,3000,&speed))
        moving=speed>=5?true:speed<=1?false:moving;
    maze_ui_set_moving(moving);
}

/* 0-100 km/h timer: every speed reading, with its own timestamp, goes to the
 * timer; only vehicle speed is polled while the screen is shown. */
enum { ACCEL_REFRESH_MS = 50, ACCEL_RATE_WINDOW_MS = 2000, ACCEL_LIVE_MS = 2000 };
static accel_timer accel;
static accel_records accel_best;
static uint32_t accel_cursor;
static unsigned accel_rank;
static int64_t accel_rate_start;
static unsigned accel_rate_count;
static uint16_t accel_rate_x10;
static void accel_handle(accel_event event)
{
    if(event==ACCEL_EVENT_ARMED||event==ACCEL_EVENT_STARTED)accel_rank=0;
    if(event==ACCEL_EVENT_STARTED)screen_care_note_content();
    if(event!=ACCEL_EVENT_FINISHED)return;
    accel_rank=0;
    if(accel.result.outcome!=ACCEL_OK)return;
    int64_t local=0;
    accel_record run={.elapsed_ms=accel.result.elapsed_ms,.rate_x10=accel.result.rate_x10,
                      .max_gap_ms=accel.result.max_gap_ms};
    if(clock_sync_local_seconds(&local)&&local>0)run.when=(uint32_t)local;
    accel_rank=accel_records_insert(&accel_best,run);
    if(accel_rank){
        if(!accel_records_save(&accel_best))ESP_LOGW(TAG,"0-100 records not saved");
        accel_ui_records(&accel_best);
    }
    ESP_LOGI(TAG,"0-100 run %u ms rank %u (%u readings, max gap %u ms)",(unsigned)run.elapsed_ms,
             accel_rank,accel.result.samples,accel.result.max_gap_ms);
}
static void accel_refresh(lv_timer_t *timer)
{
    (void)timer;
    if(lv_screen_active()!=accel_screen||device_screen_is_off())return;
    int64_t now=esp_timer_get_time()/1000;
    bool enabled=cx_ble_is_enabled();
    bool streaming=enabled&&cx_ble_status()==CX_STREAMING;
    obd_speed_sample samples[OBD_SPEED_HISTORY];
    bool lost=false;
    unsigned count=streaming?obd_transport_speed_samples(&accel_cursor,samples,OBD_SPEED_HISTORY,&lost):0;
    if(lost)ESP_LOGW(TAG,"0-100: speed readings overwritten before use");
    for(unsigned i=0;i<count;i++){
        accel_handle(accel_timer_feed(&accel,samples[i].kmh,samples[i].t_ms));
        if(accel.state==ACCEL_RUNNING)screen_care_note_content();
    }
    accel_handle(accel_timer_tick(&accel,now));
    accel_rate_count+=count;
    if(now-accel_rate_start>=ACCEL_RATE_WINDOW_MS){
        accel_rate_x10=(uint16_t)(accel_rate_count*10000/(unsigned)(now-accel_rate_start));
        accel_rate_start=now;accel_rate_count=0;
    }
    bool live=streaming&&accel.has_last&&now-accel.last_t<=ACCEL_LIVE_MS;
    accel_ui_model model={
        .link=!enabled?ACCEL_LINK_OFF:!streaming?ACCEL_LINK_CONNECTING:live?ACCEL_LINK_LIVE:ACCEL_LINK_NO_SPEED,
        .state=accel.state,.outcome=accel.result.outcome,.kmh=live?accel.last_kmh:0,
        .shown_ms=accel.state==ACCEL_RUNNING?accel_timer_running_ms(&accel,now):accel.result.elapsed_ms,
        .rank=accel_rank,.best_ms=accel_best.count?accel_best.runs[0].elapsed_ms:0,
        .rate_x10=accel.state==ACCEL_DONE&&accel.result.outcome==ACCEL_OK?accel.result.rate_x10:accel_rate_x10,
    };
    accel_ui_update(&model);
}
static void open_accel(lv_event_t *event)
{
    (void)event;
    if(obd_override==OBD_FORCED_OFF)obd_override=OBD_AUTO;
    accel_timer_reset(&accel);accel_rank=0;
    accel_rate_start=esp_timer_get_time()/1000;accel_rate_count=0;accel_rate_x10=0;
    accel_cursor=obd_transport_speed_cursor();
    obd_transport_set_focus(OBD_FOCUS(METRIC_SPEED)|OBD_FOCUS_ONLY);
    accel_ui_show_records(false);
    lv_screen_load(accel_screen);
    sync_obd();
    accel_refresh(NULL);
}
static void accel_home(lv_event_t *event)
{
    obd_transport_set_focus(0);
    go_home(event);
}
static void accel_clear(lv_event_t *event)
{
    (void)event;
    if(!accel_records_clear(&accel_best))ESP_LOGW(TAG,"0-100 records not cleared from storage");
    accel_rank=0;
    accel_ui_records(&accel_best);
}
static void format_value(char *text, size_t size, metric_id metric, double value)
{
    if (metric == METRIC_VOLTAGE) snprintf(text, size, "%.2f", value);
    else if (metric == METRIC_ENGINE_LOAD || metric == METRIC_THROTTLE_POSITION ||
             metric == METRIC_IGNITION_ADVANCE) snprintf(text, size, "%.1f", value);
    else if (metric == METRIC_BOOST) snprintf(text, size, "%.1f", value > -0.05 && value < 0.05 ? 0.0 : value);
    else snprintf(text, size, "%.0f", value);
}
static double arc_units(metric_id metric, double value)
{
    if (metric == METRIC_IGNITION_ADVANCE) return value + 64.0;
    return metric == METRIC_BOOST ? value * 100 : value;
}
static void render_readings(int64_t now_ms, cx_status state)
{
    char text[64], number[24];
    double raw_fuel;
    if (telemetry_get(&data, METRIC_FUEL, now_ms, 5000, &raw_fuel))
        fuel_calibration_note_sample(raw_fuel, data.samples[METRIC_FUEL].timestamp_ms);
    const page_config *config = &pages[page];
    ui_label_text(title_label, config->title);
    ui_label_text(unit_label, config->unit);
    double primary, secondary;
    bool has_primary = telemetry_get(&data, config->primary, now_ms, max_age_ms(config->primary), &primary);
    bool has_secondary = config->secondary != METRIC_COUNT &&
        telemetry_get(&data, config->secondary, now_ms, max_age_ms(config->secondary), &secondary);
    if (has_primary && config->primary == METRIC_FUEL) primary = fuel_calibration_display(primary);
    if(state==CX_STREAMING && !has_primary && !has_secondary){
        ui_label_text(mode_label,"等待车辆数据");
        lv_obj_remove_flag(mode_label,LV_OBJ_FLAG_HIDDEN);
    }else lv_obj_add_flag(mode_label,LV_OBJ_FLAG_HIDDEN);
    if (has_primary) {
        format_value(text, sizeof(text), config->primary, primary);
        if(ui_label_text(value_label, text))screen_care_note_content();
        dashboard_arc_update(&arc_motion, config->arc_max, arc_units(config->primary, primary), true);
    } else {
        if(ui_label_text(value_label, "--"))screen_care_note_content();
        dashboard_arc_update(&arc_motion, config->arc_max, 0, false);
    }
    if (config->secondary == METRIC_COUNT) text[0] = '\0';
    else if (has_secondary) {
        format_value(number, sizeof(number), config->secondary, secondary);
        snprintf(text, sizeof(text), "%s  %s %s", config->secondary_name, number, config->secondary_unit);
    }
    else snprintf(text, sizeof(text), "%s  -- %s", config->secondary_name, config->secondary_unit);
    if(ui_label_text(detail_label, text))screen_care_note_content();
    double low, high;
    bool has_peak = config->peak != PEAK_NONE && state == CX_STREAMING &&
        telemetry_extremes(&data, config->primary, &low, &high);
    if (has_peak) {
        double peak = config->peak == PEAK_HIGH ? high : low;
        format_value(number, sizeof(number), config->primary, peak);
        snprintf(text, sizeof(text), "%s %s %s", config->peak == PEAK_HIGH ? LV_SYMBOL_UP : LV_SYMBOL_DOWN,
                 number, config->unit);
        ui_label_text(peak_label, text);
        lv_obj_remove_flag(peak_label, LV_OBJ_FLAG_HIDDEN);
        dashboard_peak_marker(&view, config->arc_max, arc_units(config->primary, peak), true);
    } else {
        lv_obj_add_flag(peak_label, LV_OBJ_FLAG_HIDDEN);
        dashboard_peak_marker(&view, config->arc_max, 0, false);
    }
    const char *message = state == CX_CANDIDATE ? "发现 CX / 尚未连接" :
        state == CX_SCANNING ? "正在搜索 OBDLink CX" :
        state == CX_CONNECTING ? "正在连接 CX" :
        state == CX_PAIRING ? "正在配对 / 加密" :
        state == CX_DISCOVERING ? "正在检查 CX 服务" :
        state == CX_READY ? "正在初始化 OBD" :
        state == CX_STREAMING ? "" :
        state == CX_STOPPING ? "正在断开" :
        state == CX_FAILED ? "蓝牙连接失败 / 请重连" : "蓝牙启动中";
    if(state==CX_FAILED||state==CX_RETRY_WAIT){cx_ble_failure_text(text,sizeof(text));message=text;}
    if(state==CX_STREAMING)lv_obj_add_flag(status_label,LV_OBJ_FLAG_HIDDEN);
    else {ui_label_text(status_label, message);lv_obj_remove_flag(status_label,LV_OBJ_FLAG_HIDDEN);}
}
/* Home menu dial: connection state, or live speed and RPM from background polling. */
static void update_home_dial(int64_t now_ms)
{
    static int64_t last_ms;
    if(now_ms-last_ms<500)return;
    last_ms=now_ms;
    cx_status state=cx_ble_status();
    telemetry sample;
    double speed=0,rpm=0;
    bool streaming=cx_ble_is_enabled() && state==CX_STREAMING && obd_transport_snapshot(&sample);
    bool has_speed=streaming && telemetry_get(&sample,METRIC_SPEED,now_ms,5000,&speed);
    bool has_rpm=streaming && telemetry_get(&sample,METRIC_RPM,now_ms,5000,&rpm);
    char text[40];
    if(has_speed||has_rpm){
        /* Speed in words; engine speed shows on the ring. */
        if(has_speed)snprintf(text,sizeof(text),"%.0f km/h",speed);
        else snprintf(text,sizeof(text),"%.0f rpm",rpm);
        home_ui_vehicle(text,true,has_rpm?rpm/pages[0].arc_max:0);
        return;
    }
    const char *status=!cx_ble_is_enabled()?"已关闭":streaming?"等待车辆数据":
        state==CX_FAILED||state==CX_RETRY_WAIT?"请重试":
        state==CX_CONNECTING||state==CX_PAIRING||state==CX_DISCOVERING||state==CX_READY?"正在连接":
        state==CX_SCANNING||state==CX_CANDIDATE?"正在搜索":"未连接";
    home_ui_vehicle(status,false,0);
}
/* The home background the user picked by tapping the scene survives restarts. */
static void save_home_background(unsigned index)
{
    nvs_handle_t handle;
    if(nvs_open("gauge_ui",NVS_READWRITE,&handle)!=ESP_OK) return;
    if(nvs_set_u8(handle,"home_bg",(uint8_t)index)==ESP_OK) nvs_commit(handle);
    nvs_close(handle);
}
static void restore_home_background(void)
{
    nvs_handle_t handle;
    uint8_t index=0;
    if(nvs_open("gauge_ui",NVS_READONLY,&handle)==ESP_OK){
        if(nvs_get_u8(handle,"home_bg",&index)!=ESP_OK) index=0;
        nvs_close(handle);
    }
    pixel_home_set_background(index);
    pixel_home_on_background_change(save_home_background);
}
static void animate_home(lv_timer_t *timer)
{
    (void)timer;
    if(lv_screen_active()==home_screen && !device_screen_is_off() && home_ui_pixel_visible())
        pixel_home_animate(esp_timer_get_time() / 1000);
}
static void update_ui(lv_timer_t *timer)
{
    (void)timer;
    sync_obd();
    int64_t now_ms = esp_timer_get_time() / 1000;
    if(lv_screen_active()==home_screen && !device_screen_is_off()){
        pixel_home_tick(now_ms);
        if(!home_ui_pixel_visible())update_home_dial(now_ms);
    }
    if(lv_screen_active()==maze_screen)update_maze_lock(now_ms);
    if (lv_screen_active() != gauge_screen || device_screen_is_off()) return;
#ifdef OBD_DESK_BENCH
    if (bench_running) return;
#endif
    cx_status state = cx_ble_status();
    if (state == CX_STREAMING && cx_ble_is_enabled()) {
        if (!obd_transport_snapshot(&data)) telemetry_clear(&data);
    } else { telemetry_clear(&data); fuel_calibration_clear_sample(); }
    render_readings(now_ms,state);
}
#ifdef OBD_DESK_BENCH
enum { BENCH_RPM_STEPS = 25 };
static unsigned bench_step, bench_frames, bench_intervals, bench_total_us, bench_min_us, bench_max_us, bench_long;
static uint32_t bench_motion_start, bench_last_us, bench_pending_us, bench_pending_motion;
static lv_value_precise_t bench_last_angle, bench_pending_angle;
static bool bench_pending, bench_waiting_temperature, bench_temp_presented;

static void bench_collect_transfer(void)
{
    uint32_t now=gauge_display_last_flush_us();
    if (!bench_pending || now==bench_pending_us) return;
    bench_pending=false;
    if (bench_waiting_temperature) {
        if (!bench_temp_presented) {
            bench_temp_presented=true;
            ESP_LOGI("obd_bench","Temperature displayed: %s %s | %s",
                     lv_label_get_text(title_label),lv_label_get_text(value_label),
                     lv_label_get_text(detail_label));
        }
        return;
    }
    if (bench_pending_angle==bench_last_angle) return;
    bench_last_angle=bench_pending_angle;
    if (!bench_pending_motion) return;
    if (bench_motion_start==bench_pending_motion) {
        unsigned gap=now-bench_last_us;
        bench_intervals++;
        bench_total_us+=gap;
        if (!bench_min_us || gap<bench_min_us) bench_min_us=gap;
        if (gap>bench_max_us) bench_max_us=gap;
        bench_long+=gap>40000;
    }
    bench_motion_start=bench_pending_motion;
    bench_last_us=now;
    bench_frames++;
}

/* Render cost per refresh (start to ready), independent of how far the arc moved. */
static int64_t bench_render_start_us;
static unsigned bench_renders, bench_render_total_us, bench_render_max_us, bench_render_over_20ms;
static void bench_render_timing(lv_event_t *event)
{
    if (!bench_running || lv_screen_active()!=gauge_screen || bench_step>BENCH_RPM_STEPS) return;
    int64_t now=esp_timer_get_time();
    if (lv_event_get_code(event)==LV_EVENT_REFR_START) { bench_render_start_us=now; return; }
    if (!bench_render_start_us) return;
    unsigned spent=(unsigned)(now-bench_render_start_us);
    bench_render_start_us=0;
    bench_renders++;bench_render_total_us+=spent;
    if (spent>bench_render_max_us) bench_render_max_us=spent;
    bench_render_over_20ms+=spent>20000;
}
static void bench_refresh(lv_event_t *event)
{
    if (!bench_running || lv_screen_active()!=gauge_screen) return;
    bench_collect_transfer();
    /* LVGL has finished waiting for the preceding stripe before this event. */
    lv_display_t *display=lv_event_get_target(event);
    if (!lv_display_flush_is_last(display)) return;
    bench_pending=true;
    bench_pending_us=gauge_display_last_flush_us();
    bench_pending_angle=lv_arc_get_angle_end(arc_motion.arc);
    bench_pending_motion=arc_motion.started_at;
    bench_waiting_temperature=bench_step>BENCH_RPM_STEPS;
}

static void bench_sample(metric_id metric, uint8_t pid, const char *response, int64_t now_ms)
{
    double reading;
    if (obd_parse_metric(response,pid,&reading))
        data.samples[metric]=(metric_sample){reading,now_ms,true};
}

static void bench_tick(lv_timer_t *timer)
{
    static const char *const rpm[]={
        "7E8 04 41 0C 0A F0\r>", "7E8 04 41 0C 24 66\r>",
        "7E8 04 41 0C 19 D4\r>", "7E8 04 41 0C 24 66\r>"
    };
    if (!bench_running) {
        if (lv_screen_active()!=home_screen) return;
        bench_running=true;
        open_gauge(NULL);
        ESP_LOGI("obd_bench","Replaying recorded ECU replies");
    }
    int64_t now_ms=esp_timer_get_time()/1000;
    bench_collect_transfer();
    if (bench_step<BENCH_RPM_STEPS) {
        bench_sample(METRIC_RPM,0x0c,rpm[bench_step % (sizeof(rpm)/sizeof(rpm[0]))],now_ms);
    } else if (bench_step==BENCH_RPM_STEPS) {
        ESP_LOGI("obd_bench","Render refreshes=%u avg_us=%u max_us=%u over_20ms=%u",
                 bench_renders,bench_renders?bench_render_total_us/bench_renders:0,
                 bench_render_max_us,bench_render_over_20ms);
        ESP_LOGI("obd_bench","Animation frames=%u intervals=%u total_us=%u min_us=%u max_us=%u over_40ms=%u",
                 bench_frames,bench_intervals,bench_total_us,bench_min_us,bench_max_us,bench_long);
        page=4;
        bench_sample(METRIC_INTAKE_TEMP,0x0f,"7E8 03 41 0F 4B\r>",now_ms);
        bench_sample(METRIC_AMBIENT_TEMP,0x46,"7E8 03 41 46 3A\r>",now_ms);
        lv_timer_set_period(timer,5000);
    } else {
        bench_running=false;
        go_home(NULL);
        lv_timer_delete(timer);
        return;
    }
    bench_step++;
    render_readings(now_ms,CX_STREAMING);
}
#endif
void app_main(void)
{
    if (!gauge_display_start()) { ESP_LOGE(TAG, "Display init failed"); return; }
    ESP_ERROR_CHECK(bsp_display_lock(-1));
    if (nvs_flash_init() != ESP_OK) ESP_LOGW(TAG, "Settings storage unavailable");
    fuel_calibration_init();
    fuel_tracker_init();
    settings_brightness_restore();
    lv_obj_t *boot_screen=lv_screen_active();
    view=dashboard_ui_create(lv_obj_create(NULL),go_home,retry_connection,next_page,swipe_page);
    gauge_screen=view.screen;title_label=view.title;value_label=view.value;peak_label=view.peak;
    lv_obj_add_event_cb(gauge_screen,reset_peaks,LV_EVENT_LONG_PRESSED,NULL);
    screen_care_register_driving(gauge_screen);
    unit_label=view.unit;detail_label=view.detail;mode_label=view.mode;status_label=view.status;
    dashboard_arc_init(&arc_motion, view.arc, view.band);
    update_ui(NULL);
    /* Readings feed the arc spring ten times a second; labels redraw only on change. */
    lv_timer_create(update_ui,100,NULL);
    lv_timer_create(animate_home,20,NULL);
    accel_records_load(&accel_best);
    accel_screen=accel_ui_create(accel_home,accel_clear);
    accel_ui_records(&accel_best);
    screen_care_register_driving(accel_screen);
    lv_timer_create(accel_refresh,ACCEL_REFRESH_MS,NULL);
    maze_screen=maze_ui_create(go_home);
    home_screen=home_ui_create(open_gauge,open_accel,open_settings,open_maze);
    restore_home_background();
    device_services_init(home_screen);
    device_services_home_page_changed(home_ui_pixel_visible());
    device_idle_register_obd_screen(gauge_screen, go_home);
    settings_ui_init(home_screen);
#ifdef OBD_DESK_BENCH
    lv_display_add_event_cb(lv_display_get_default(),bench_refresh,LV_EVENT_FLUSH_START,NULL);
    lv_display_add_event_cb(lv_display_get_default(),bench_render_timing,LV_EVENT_REFR_START,NULL);
    lv_display_add_event_cb(lv_display_get_default(),bench_render_timing,LV_EVENT_REFR_READY,NULL);
    lv_timer_create(bench_tick,350,NULL);
#endif
    if(!boot_animation_start(boot_screen, finish_boot_animation, boot_screen))
        finish_boot_animation(boot_screen);
    bsp_display_unlock();
    if (obd_transport_init()) {
        cx_ble_start();obd_ready=true;
        ESP_ERROR_CHECK(bsp_display_lock(-1));sync_obd();bsp_display_unlock();
    }
    else { cx_ble_set_unavailable(); ESP_LOGE(TAG, "OBD transport not available"); }
    ESP_LOGI(TAG, "Multi-page gauge started");
}
