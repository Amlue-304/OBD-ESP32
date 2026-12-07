/* Link with the host simulator LVGL; platform.h models board register/I/O boundaries. */
#include "platform.h"
#include "lvgl.h"
#include "wifi_manager.h"
#include "cx_ble.h"
#include "map_ble.h"
#include "map_navigation.h"
#include "obd_transport.h"
#include <assert.h>
#include <stdio.h>
lv_indev_t *gauge_display_touch(void){return NULL;}
static wifi_status ws;
static cx_status cs=CX_SCANNING;
static map_ble_state ms;
static bool test_cx_enabled, test_obd_snapshot, test_navigation_active, test_guidance_stale;
static bool test_fix_available, test_demo_active, test_demo_paused;
static map_fix test_fix;
static double test_rpm, test_speed;
wifi_status wifi_manager_status(void){return ws;}
cx_status cx_ble_status(void){return cs;}
bool cx_ble_is_enabled(void){return test_cx_enabled;}
map_ble_state map_ble_status(void){return ms;}
bool map_demo_active(void){return test_demo_active;}
bool map_demo_paused(void){return test_demo_paused;}
bool map_demo_fix(map_fix *out){if(!test_demo_active)return false;*out=test_fix;out->received_ms=fake_ms;return true;}
map_navigation_info map_demo_navigation(int64_t now){(void)now;return (map_navigation_info){.active=test_demo_active,.guidance_fresh=test_demo_active};}
map_navigation_info map_navigation_status(int64_t now){(void)now;return (map_navigation_info){.active=test_navigation_active,.guidance_fresh=test_navigation_active&&!test_guidance_stale};}
bool map_ble_snapshot(map_fix *out){if(!test_fix_available)return false;*out=test_fix;out->received_ms=fake_ms;return true;}
bool obd_transport_snapshot(telemetry *out){(void)out;return test_obd_snapshot;}
bool telemetry_get(const telemetry *data,metric_id id,int64_t now,int64_t age,double *out)
{(void)data;(void)now;(void)age;if(!test_obd_snapshot)return false;
 if(id==METRIC_RPM){*out=test_rpm;return true;}
 if(id==METRIC_SPEED){*out=test_speed;return true;}
 return false;}
#include "../main/device_services.c"
static int obd_returns, map_returns;
static void return_obd_home(lv_event_t *e){(void)e;obd_returns++;lv_screen_load(home_screen);}
static void return_map_home(lv_event_t *e){(void)e;map_returns++;lv_screen_load(home_screen);}
static void flush(lv_display_t*d,const lv_area_t*a,uint8_t*p){(void)a;(void)p;lv_display_flush_ready(d);}
static void poll_power_at(int64_t ms)
{
    fake_ms = ms;
    for (int i = 0; i < 20; i++) poll(NULL);
}
static void audio_run(void){notices=0;if(setjmp(audio_exit)==0)audio_worker(NULL);}
int main(void)
{
    lv_init();lv_display_t*d=lv_display_create(466,466);static uint8_t buf[466*16*2];
    lv_display_set_buffers(d,buf,NULL,sizeof buf,LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);
    registers[3]=0x4a;registers[0]=0x28;registers[1]=0x20;registers[0xa4]=78;
    registers[0x22]=0x05;registers[0x27]=0x3b;registers[0x64]=0xa3;registers[0x18]=2;
    saved[0]=35; saved[1]=1;
    device_services_init(lv_screen_active());update_home();
    assert(registers[0x22]==0x06); /* Preserve thermal protection; select shutdown. */
    assert(registers[0x27]==0x37); /* Six seconds, preserving both other timings. */
    assert(power_state.valid && power_state.percent==78 && power_state.charging);
    assert(lv_obj_has_flag(shutdown_icon, LV_OBJ_FLAG_HIDDEN));
    assert(device_car_usb_remaining_seconds() == 0);
    assert(strstr(lv_label_get_text(power_label),"78%"));assert(device_volume()==35 && device_muted());
    ws=WIFI_ONLINE;test_cx_enabled=true;cs=CX_STREAMING;ms=MAP_CONNECTED;update_home();
    assert(strstr(lv_label_get_text(wifi_label),"已连接"));assert(strstr(lv_label_get_text(bt_label),"OBD已连+手机"));
    ms=MAP_OFF;update_home();assert(strstr(lv_label_get_text(bt_label),"OBD已连"));
    cs=CX_READY;update_home();assert(strstr(lv_label_get_text(bt_label),"CX已连"));
    cs=CX_SCANNING;update_home();assert(strstr(lv_label_get_text(bt_label),"扫描"));
    device_brightness_set(40);assert(hw_brightness==40);
    registers[0x10]=0x24;
    pmu_fail=true;assert(!device_power_off());assert(panel_on&&!device_screen_is_off());pmu_fail=false;
    assert(!lv_obj_has_flag(power_notice,LV_OBJ_FLAG_HIDDEN));
    assert(device_power_off()&&registers[0x10]==0x25&&device_screen_is_off());
    assert(panel_on); /* No fake black screen when hardware has not cut power. */
    fake_ms+=1500;poll(NULL);assert(!device_screen_is_off());
    lv_obj_send_event(power_notice,LV_EVENT_CLICKED,NULL);assert(lv_obj_has_flag(power_notice,LV_OBJ_FLAG_HIDDEN));
    device_brightness_set(80);assert(hw_brightness==80);
    registers[0x10]=0x24;registers[0x49]=8;poll(NULL);
    assert(device_screen_is_off()&&registers[0x10]==0x25&&registers[0x49]==0);
    fake_ms+=1500;poll(NULL);assert(!device_screen_is_off());
    i2c_master_dev_handle_t saved_pmu=pmu;pmu=NULL;assert(!device_power_off()&&panel_on);pmu=saved_pmu;
    power_notice_hide(NULL);
    device_audio_set(200,false);assert(device_volume()==100);assert(device_audio_save());
    assert(saved[0]==100 && saved[1]==0);storage_fail=true;assert(!device_audio_save());storage_fail=false;
    device_audio_set(-1,false);assert(device_volume()==0);assert(device_audio_test());audio_run();assert(writes==0 && atomic_load(&audio_state)==5);
    device_audio_set(35,false);assert(device_audio_test());assert(!device_audio_test());audio_run();
    assert(writes>0 && pcm_bytes>9702 && codec_volume==35 && codec_mute && atomic_load(&audio_state)==3);
    for (nav_voice_cue cue=NAV_VOICE_KM_LEFT; cue<=NAV_VOICE_RIGHT; cue++) {
        int before_voice=pcm_bytes;
        device_audio_navigation_play(cue);audio_run();
        assert(pcm_bytes>before_voice && codec_mute && atomic_load(&audio_state)==7);
    }
    device_audio_navigation_play(NAV_VOICE_LEFT);device_audio_navigation_cancel();audio_run();
    assert(atomic_load(&audio_state)==7);
    codec_fail=true;assert(device_audio_test());audio_run();assert(atomic_load(&audio_state)==4);
    uint8_t power_register=registers[0x10];
    assert(screen_care_set_config((screen_care_config){1,false,true}));
    lv_tick_inc(60000);lv_timer_handler();
    assert(screen_care_is_asleep()&&device_screen_is_off()&&!panel_on&&!screen_off);
    assert(registers[0x10]==power_register); /* Auto sleep never requests PMU shutdown. */
    int previous_brightness=hw_brightness;device_brightness_set(65);assert(hw_brightness==previous_brightness);
    assert(screen_care_wake()&&panel_on&&!device_screen_is_off()&&hw_brightness==65);
    lv_tick_inc(60000);lv_timer_handler();assert(screen_care_is_asleep());
    pmu_fail=true;assert(!device_power_off()&&panel_on&&!device_screen_is_off());pmu_fail=false;
    assert(screen_care_set_config((screen_care_config){3,true,true}));
    assert(device_car_usb_power_get_config().enabled);
    assert(device_car_usb_power_get_config().delay_minutes == 3);
    saved[2] = 0;
    load_car_usb_settings(1);
    assert(!device_car_usb_power_get_config().enabled); /* Honor a saved legacy choice. */
    registers[0] = 0x08; registers[1] = 0x40; registers[0x10] = 0x24;
    poll_power_at(500000);
    storage_fail = true;
    assert(!device_car_usb_power_set_config((car_usb_config){true, 3}));
    assert(!device_car_usb_power_get_config().enabled);
    storage_fail = false;
    assert(!device_car_usb_power_set_config((car_usb_config){true, 0}));
    assert(device_car_usb_power_set_config((car_usb_config){true, 3}));
    assert(saved[3] == 0x83);
    poll_power_at(501000);
    assert(device_car_usb_remaining_seconds() == 180);
    assert(!lv_obj_has_flag(shutdown_icon, LV_OBJ_FLAG_HIDDEN));
    assert(shutdown_icon_minutes == 3 && shutdown_icon_total == 3);
    lv_refr_now(d);
    poll_power_at(502000);
    assert(shutdown_icon_seconds == 179 && shutdown_icon_minutes == 3);
    poll_power_at(560999);
    assert(shutdown_icon_minutes == 3);
    poll_power_at(561000);
    assert(shutdown_icon_minutes == 2);
    poll_power_at(680999);
    assert(shutdown_icon_minutes == 1);
    assert(registers[0x10] == 0x24 && device_car_usb_remaining_seconds() == 1);

    lv_obj_t *dashboard = lv_obj_create(NULL), *map = lv_obj_create(NULL);
    screen_care_register_driving(dashboard);
    screen_care_register_driving(map);
    lv_screen_load(dashboard);
    registers[0] = 0x28; registers[1] = 0x20;
    poll_power_at(681000);
    assert(registers[0x10] == 0x24 && device_car_usb_remaining_seconds() == 0);
    lv_screen_load(map);
    poll_power_at(900000);
    assert(registers[0x10] == 0x24 && device_car_usb_remaining_seconds() == 0);
    registers[0x49] = 8;
    poll(NULL);
    assert(registers[0x10] == 0x25 && screen_off); /* PWR still works on the map. */
    fake_ms += 1500;
    poll(NULL);

    registers[0x10] = 0x24;
    lv_screen_load(home_screen);
    poll_power_at(902000);
    assert(device_car_usb_remaining_seconds() == 0);
    assert(lv_obj_has_flag(shutdown_icon, LV_OBJ_FLAG_HIDDEN));
    registers[0] = 0x08; registers[1] = 0x40;
    poll_power_at(962000);
    assert(device_car_usb_remaining_seconds() == 180);
    registers[0] = 0x28; registers[1] = 0x20;
    poll_power_at(1022000);
    assert(device_car_usb_remaining_seconds() == 0);
    poll_power_at(1142000);
    assert(registers[0x10] == 0x24); /* USB cancels the entire battery countdown. */
    registers[0] = 0x08; registers[1] = 0x40;
    poll_power_at(1143000);assert(device_car_usb_remaining_seconds() == 180);
    poll_power_at(1322999);assert(registers[0x10] == 0x24);
    poll_power_at(1323000);assert(registers[0x10] == 0x25);
    registers[0] = 0x28; registers[1] = 0x20;
    registers[0x10] = 0x24;
    poll_power_at(1324500);assert(!screen_off);
    assert(device_car_usb_power_set_config((car_usb_config){false, 5}));
    assert(saved[3] == 5);
    car_usb = (car_usb_config){true, CAR_USB_DEFAULT_DELAY};
    load_car_usb_settings(1);
    assert(!car_usb.enabled && car_usb.delay_minutes == 5);

    assert(device_battery_charge_limit() == 0 && !device_battery_protection_pending());
    assert(registers[0x64] == 0xa3 && saved[4] == UINT8_MAX);
    assert(registers[0x18] == 0x0a);
    storage_fail = true;
    assert(!device_battery_charge_limit_set(80) && saved[4] == UINT8_MAX);
    storage_fail = false;
    assert(device_battery_charge_limit_set(80) && saved[4] == 80);
    assert(registers[0x18] == 0x0a && registers[0x64] == 0xa3);
    registers[0xa4] = 80; poll_power_at(1400000);
    assert(registers[0x18] == 0x08 && !device_battery_protection_pending());
    registers[0xa4] = 77; poll_power_at(1401000);
    assert(registers[0x18] == 0x08); /* Hysteresis prevents toggling. */
    registers[0xa4] = 75; poll_power_at(1402000);
    assert(registers[0x18] == 0x0a);
    assert(device_battery_charge_limit_set(90) && saved[4] == 90);
    registers[0xa4] = 90; poll_power_at(1403000);
    assert(registers[0x18] == 0x08);
    registers[0xa4] = 85; poll_power_at(1404000);
    assert(registers[0x18] == 0x0a);
    ignore_charge_write = true;
    registers[0xa4] = 90; poll_power_at(1405000);
    assert(device_battery_protection_pending() && registers[0x18] == 0x0a);
    ignore_charge_write = false; poll_power_at(1406000);
    assert(!device_battery_protection_pending() && registers[0x18] == 0x08);
    assert(device_battery_charge_limit_set(0) && saved[4] == 100 && registers[0x18] == 0x0a);

    battery_charge_target = 0; battery_charge_applied = false;
    saved[4] = 2; registers[0x64] = 0xa2;
    load_battery_charge_target(1); /* Migrate the old 4.1 V protection setting. */
    assert(device_battery_charge_limit() == 80 && registers[0x64] == 0xa3);
    assert(apply_battery_charge_target((device_power){.valid=true,.battery_present=true,.percent=90}));
    assert(registers[0x18] == 0x08);
    assert(device_battery_charge_limit_set(0) && saved[4] == 100 && registers[0x18] == 0x0a);
    assert(device_idle_return_set(5) && saved[5] == 5);
    assert(!device_idle_return_set(7) && saved[5] == 5);
    registers[0x10] = 0x24; /* Simulated rail stayed on after the earlier shutdown test. */
    assert(device_car_usb_power_set_config((car_usb_config){true, 3}));
    lv_obj_t *obd = lv_obj_create(NULL), *map_idle_screen = lv_obj_create(NULL);
    device_idle_register_obd_screen(obd, return_obd_home);
    device_idle_register_map_screen(map_idle_screen, return_map_home);
    cs = CX_STREAMING; test_cx_enabled = test_obd_snapshot = true;
    test_rpm = 800;
    lv_screen_load(obd); poll_power_at(2000000);
    assert(obd_idle.deadline_ms == 0);
    test_rpm = 0; poll_power_at(2001000);
    assert(obd_idle.deadline_ms == 2301000);
    test_rpm = 850; poll_power_at(2200000);
    assert(obd_idle.deadline_ms == 0);
    test_rpm = 0; poll_power_at(2201000);
    poll_power_at(2500999); assert(!screen_off);
    poll_power_at(2501000);
    assert(!screen_off && registers[0x10] == 0x24 && obd_returns == 1);
    assert(lv_screen_active() == home_screen && car_power_state.deadline_ms == 0);
    test_fix_available = true;
    test_fix = (map_fix){.valid=true,.version=2,.latitude_e7=356812360,
        .longitude_e7=1397671250,.speed_cm_s=200,.accuracy_cm=500};
    test_navigation_active = true;
    lv_screen_load(map_idle_screen); poll_power_at(2600000);
    assert(map_idle.deadline_ms == 0 && obd_idle.deadline_ms == 0 && map_returns == 0);
    test_navigation_active = false; poll_power_at(2601000);
    assert(map_idle.deadline_ms == 2901000);
    test_navigation_active = true; poll_power_at(2700000);
    assert(map_idle.deadline_ms == 0);
    assert(device_car_usb_power_set_config((car_usb_config){false, 3}));
    test_navigation_active = false; poll_power_at(2701000);
    poll_power_at(3000999); assert(!screen_off);
    poll_power_at(3001000);
    assert(!screen_off && registers[0x10] == 0x24 && map_returns == 1);
    assert(lv_screen_active() == home_screen && car_power_state.deadline_ms == 0);
    poll_power_at(3002000); /* Clear Map's timer after its screen is left. */
    assert(device_idle_return_set(0));
    lv_screen_load(map_idle_screen);
    test_navigation_active = true;test_fix.speed_cm_s = 0;
    poll_power_at(3100000);
    assert(map_idle.deadline_ms == 0 && map_stationary.timer.deadline_ms == 0);
    test_guidance_stale = true;
    poll_power_at(3400000);
    poll_power_at(3500000);
    assert(map_returns == 1 && lv_screen_active() == map_idle_screen && !screen_off);
    test_guidance_stale = false;test_navigation_active = false;
    poll_power_at(3501000);
    assert(map_stationary.timer.deadline_ms == 3801000);
    poll_power_at(3801000);assert(map_returns == 2 && lv_screen_active() == home_screen);
    poll_power_at(3802000);
    test_demo_active = true;test_fix.speed_cm_s = 1500;
    lv_screen_load(map_idle_screen);poll_power_at(3900000);
    poll_power_at(4000000);assert(map_returns == 2);
    test_fix.speed_cm_s = 0;test_demo_paused = true;
    poll_power_at(4001000);assert(map_stationary.timer.deadline_ms == 4301000);
    poll_power_at(4301000);assert(map_returns == 3); /* Paused replay returns Home. */
    test_demo_active = false;
    puts("Battery-only countdown, USB insertion/removal, active navigation protection and parked/paused return passed");
    puts("80/90 percent charge cutoff, resume hysteresis, retry and legacy migration passed");
    puts("Panel-only auto sleep, retained PMU state, brightness restoration and shutdown-failure wake passed");
    puts("Home status, PMU key, power-off/failure/brightness, NVS and audio-worker checks passed");
    return 0;
}
