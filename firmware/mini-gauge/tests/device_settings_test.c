#include "lvgl.h"
#include "wifi_manager.h"
#include "cx_ble.h"
#include <stdio.h>
#include <stdlib.h>
void cx_ble_failure_text(char *text,size_t capacity){snprintf(text,capacity,"CONNECT FAILED E13 / RETRY LIVE");}
void cx_ble_adapter_name(char *text,size_t capacity){snprintf(text,capacity,"OBD ADAPTER");}
#include "nvs.h"
#include <assert.h>
#include <string.h>
#include <stdint.h>
static uint16_t fb[466*466];
static void flush(lv_display_t *d,const lv_area_t *a,uint8_t *p){ uint16_t *q=(uint16_t*)p; for(int y=a->y1;y<=a->y2;y++)for(int x=a->x1;x<=a->x2;x++)fb[y*466+x]=*q++;lv_display_flush_ready(d); }
static void draw(void){for(int i=0;i<20;i++){lv_tick_inc(10); lv_timer_handler();}}
static void save(const char *path){const char *dir=getenv("OBD_TEST_ARTIFACTS");if(!dir)return;char output[1024];const char *name=strrchr(path,'/');snprintf(output,sizeof(output),"%s/%s",dir,name?name+1:path);FILE *f=fopen(output,"wb");assert(f);fprintf(f,"P6\n466 466\n255\n");for(int i=0;i<466*466;i++){uint16_t c=fb[i];unsigned char b[3]={(unsigned char)(((c>>11)&31)*255/31),(unsigned char)(((c>>5)&63)*255/63),(unsigned char)((c&31)*255/31)};fwrite(b,1,3,f);}fclose(f);}
int bsp_display_brightness_set(int x){return x;}
int nvs_open(const char*a,int b,nvs_handle_t*c){(void)a;(void)b;(void)c;return 1;} int nvs_set_u8(nvs_handle_t a,const char*b,uint8_t c){(void)a;(void)b;(void)c;return 0;} int nvs_get_u8(nvs_handle_t a,const char*b,uint8_t*c){(void)a;(void)b;(void)c;return 0;} int nvs_commit(nvs_handle_t a){return a;} void nvs_close(nvs_handle_t a){(void)a;}
static wifi_status st=WIFI_OFF;
bool wifi_manager_scan(void){st=WIFI_SCANNING;return true;} int wifi_manager_results(wifi_network*out,int n){if(n<3)return 0;strcpy(out[0].ssid,"HOME-WIFI-2G");strcpy(out[1].ssid,"家のWiFi");strcpy(out[2].ssid,"GUEST-NETWORK");return 3;} bool wifi_manager_connect(const char*a,const char*b){(void)a;(void)b;return true;} bool wifi_manager_connect_saved(void){return false;} void wifi_manager_disconnect(void){} wifi_status wifi_manager_status(void){return st;} int wifi_manager_failure_reason(void){return 202;}
void cx_ble_start(void){} void cx_ble_set_enabled(bool a){(void)a;} bool cx_ble_is_enabled(void){return false;} cx_status cx_ble_status(void){return CX_SCANNING;}
void obd_runtime_user_enable(bool enabled){(void)enabled;}
#include "device_services.h"
#include "obd_transport.h"
#include "map_ble.h"
static map_ble_state test_phone=MAP_OFF;
static int test_pairs, test_stops;
map_ble_state map_ble_status(void){return test_phone;}
bool map_ble_pair(void){test_pairs++;test_phone=MAP_ADVERTISING;return true;}
void map_ble_stop(void){test_stops++;test_phone=MAP_OFF;}
bool obd_transport_polling_enabled(void){return false;}
static int test_volume=35, test_brightness, test_tones, test_saves;
static bool test_mute, test_off;
static car_usb_config test_car_usb = {false, 3};
static bool test_usb = true;
static uint8_t test_charge_limit, test_idle_minutes = 10;
void device_brightness_set(int v){test_brightness=v;}
int device_volume(void){return test_volume;}
bool device_muted(void){return test_mute;}
void device_audio_set(int v,bool m){test_volume=v<0?0:v>100?100:v;test_mute=m;}
bool device_audio_save(void){test_saves++;return true;}
bool device_audio_test(void){test_tones++;return true;}
const char *device_audio_status(void){return "就绪 / 点击试听";}
bool device_screen_is_off(void){return false;}
bool device_power_off(void){test_off=true;return true;}
device_power device_power_snapshot(void){return (device_power){.valid=true,.battery_present=true,.usb=test_usb,.percent=78};}
car_usb_config device_car_usb_power_get_config(void){return test_car_usb;}
bool device_car_usb_power_set_config(car_usb_config config){test_car_usb=config;return true;}
unsigned device_car_usb_remaining_seconds(void){return 300;}
uint8_t device_idle_return_minutes(void){return test_idle_minutes;}
bool device_idle_return_set(uint8_t minutes){test_idle_minutes=minutes;return true;}
uint8_t device_battery_charge_limit(void){return test_charge_limit;}
bool device_battery_protection_pending(void){return false;}
bool device_battery_charge_limit_set(uint8_t percent){test_charge_limit=percent;return true;}
#include "../main/settings_ui.c"
static lv_obj_t *find_button_in(lv_obj_t *parent,const char *text){
 for(uint32_t i=0;i<lv_obj_get_child_count(parent);i++){
  lv_obj_t *o=lv_obj_get_child(parent,i);
  if(lv_obj_check_type(o,&lv_button_class)&&lv_obj_get_child_count(o)&&!strcmp(lv_label_get_text(lv_obj_get_child(o,0)),text))return o;
  /* Option rows show "name" and "value" as two labels; match "name：value". */
  if(lv_obj_check_type(o,&lv_button_class)&&lv_obj_get_child_count(o)>=2&&
     lv_obj_check_type(lv_obj_get_child(o,0),&lv_label_class)&&lv_obj_check_type(lv_obj_get_child(o,1),&lv_label_class)){
   char joined[96];snprintf(joined,sizeof(joined),"%s：%s",lv_label_get_text(lv_obj_get_child(o,0)),lv_label_get_text(lv_obj_get_child(o,1)));
   if(!strcmp(joined,text))return o;}
  lv_obj_t *nested=find_button_in(o,text);if(nested)return nested;
 }return NULL;
}
static lv_obj_t *find_button(const char *text){return find_button_in(screen,text);}
/* Every key on a settings page sits inside the round panel, at least 52 px tall,
 * with labels of 18 px or more. */
static void check_page_keys(void){
 lv_obj_update_layout(screen);
 for(unsigned i=0;i<lv_obj_get_child_count(screen);i++){lv_obj_t*o=lv_obj_get_child(screen,i);
  if(!lv_obj_check_type(o,&lv_button_class)||lv_obj_has_flag(o,LV_OBJ_FLAG_HIDDEN))continue;
  lv_area_t a;lv_obj_get_coords(o,&a);assert(lv_area_get_height(&a)>=52);
  for(int x=a.x1;x<=a.x2;x+=a.x2-a.x1)for(int y=a.y1;y<=a.y2;y+=a.y2-a.y1)assert((x-233)*(x-233)+(y-233)*(y-233)<233*233);
  for(unsigned k=0;k<lv_obj_get_child_count(o);k++){lv_obj_t*l=lv_obj_get_child(o,k);
   if(lv_obj_check_type(l,&lv_label_class))assert(lv_font_get_line_height(lv_obj_get_style_text_font(l,0))>=lv_font_get_line_height(&lv_font_montserrat_18));}}
}
int main(void){lv_init();lv_display_t*d=lv_display_create(466,466);static uint8_t buf[466*16*2];lv_display_set_buffers(d,buf,NULL,sizeof buf,LV_DISPLAY_RENDER_MODE_PARTIAL);lv_display_set_flush_cb(d,flush);settings_ui_init(lv_screen_active());settings_ui_open();show_page(SETTINGS_WIFI);draw();st=WIFI_IDLE;draw();lv_obj_update_layout(screen);for(int i=0;i<3;i++){assert(!lv_obj_has_flag(wifi_rows[i], LV_OBJ_FLAG_HIDDEN));assert(lv_obj_get_width(wifi_rows[i])==330);}char out[65]; format_ssid("Hello",out,sizeof(out));assert(!strcmp(out,"Hello")); char invalid[]={ (char)0xff, 'A', 0 };format_ssid(invalid,out,sizeof(out));assert(!strcmp(out,"?A"));save("/tmp/mini-device-wifi.ppm");check_page_keys();lv_obj_send_event(wifi_rows[0],LV_EVENT_CLICKED,NULL);draw();assert(lv_screen_active()!=screen);save("/tmp/mini-device-keypad.ppm");lv_obj_t *keyscreen=lv_screen_active();lv_obj_send_event(lv_obj_get_child(keyscreen, 5), LV_EVENT_CLICKED, NULL);lv_obj_t *field=lv_obj_get_child(keyscreen,1);assert(!strcmp(lv_label_get_text(field),"a"));keypad_close();assert(lv_screen_active()==screen);st=WIFI_FAILED;lv_obj_send_event(wifi_rows[0],LV_EVENT_CLICKED,NULL);assert(lv_screen_active()!=screen);keypad_close();st=WIFI_SCANNING;lv_obj_send_event(wifi_rows[0],LV_EVENT_CLICKED,NULL);assert(lv_screen_active()==screen);show_page(SETTINGS_MENU);draw();assert(find_button("音量")&&find_button("关机"));
 lv_obj_send_event(find_button("关机"),LV_EVENT_CLICKED,NULL);assert(test_off);
 lv_obj_send_event(find_button("音量"),LV_EVENT_CLICKED,NULL);draw();assert(current==SETTINGS_AUDIO);
 lv_obj_send_event(find_button("+ 10%"),LV_EVENT_CLICKED,NULL);assert(test_volume==45 && test_saves==1);
 for(int i=0;i<10;i++)lv_obj_send_event(find_button("+ 10%"),LV_EVENT_CLICKED,NULL);assert(test_volume==100);
 lv_obj_send_event(find_button("静音"),LV_EVENT_CLICKED,NULL);assert(test_mute&&find_button("取消静音"));
 lv_obj_send_event(find_button("试听"),LV_EVENT_CLICKED,NULL);assert(test_tones==1);
 lv_slider_set_value(volume_slider,12,LV_ANIM_OFF);lv_obj_send_event(volume_slider,LV_EVENT_VALUE_CHANGED,NULL);assert(test_volume==12);
 draw();save("/tmp/mini-device-volume.ppm");check_page_keys();
 show_page(SETTINGS_MENU);draw();
 assert(lv_obj_has_flag(menu_panel,LV_OBJ_FLAG_SCROLLABLE));
 assert(lv_obj_get_width(find_button("无线网络"))==284&&lv_obj_get_height(find_button("无线网络"))==60);
 assert(lv_obj_get_scroll_bottom(menu_panel)>0);
 lv_obj_scroll_to_view(find_button("关机"),LV_ANIM_OFF);lv_obj_update_layout(screen);
 lv_area_t power_bounds,panel_bounds;lv_obj_get_coords(find_button("关机"),&power_bounds);lv_obj_get_coords(menu_panel,&panel_bounds);
 assert(power_bounds.y1>=panel_bounds.y1&&power_bounds.y2<=panel_bounds.y2);
 save("/tmp/mini-device-settings.ppm");
 show_page(SETTINGS_BRIGHTNESS);lv_obj_send_event(find_button("- 10%"),LV_EVENT_CLICKED,NULL);assert(test_brightness==60);
 show_page(SETTINGS_MENU);assert(!find_button("定位模式")&&find_button("电源设置"));
 lv_obj_send_event(find_button("电源设置"),LV_EVENT_CLICKED,NULL);assert(current==SETTINGS_CAR_USB);
 assert(!strcmp(lv_label_get_text(status_text),"USB 已连接 / 不自动关机"));
 lv_obj_send_event(find_button("电池关机：关闭"),LV_EVENT_CLICKED,NULL);
 assert(test_car_usb.enabled&&find_button("电池关机：开启"));
 lv_obj_send_event(find_button("首页延时：3 分钟"),LV_EVENT_CLICKED,NULL);
 assert(test_car_usb.delay_minutes==5&&find_button("首页延时：5 分钟"));
 settings_poll(NULL);
 assert(!strcmp(lv_label_get_text(status_text),"USB 已连接 / 不自动关机"));
 test_usb=false;settings_poll(NULL);
 assert(!strcmp(lv_label_get_text(status_text),"USB 未连接"));
 lv_obj_send_event(find_button("闲置返回：10 分钟"),LV_EVENT_CLICKED,NULL);
 assert(test_idle_minutes==30&&find_button("闲置返回：30 分钟"));
 lv_obj_send_event(find_button("闲置返回：30 分钟"),LV_EVENT_CLICKED,NULL);
 assert(test_idle_minutes==0&&find_button("闲置返回：无上限"));
 lv_obj_send_event(find_button("闲置返回：无上限"),LV_EVENT_CLICKED,NULL);
 assert(test_idle_minutes==5&&find_button("闲置返回：5 分钟"));
 lv_obj_send_event(find_button("电池上限：关闭"),LV_EVENT_CLICKED,NULL);
 assert(test_charge_limit==80&&find_button("电池上限：80%"));
 draw();save("/tmp/mini-device-usb-power.ppm");check_page_keys();
 lv_obj_send_event(find_button("电池上限：80%"),LV_EVENT_CLICKED,NULL);
 assert(test_charge_limit==90&&find_button("电池上限：90%"));
 lv_obj_send_event(find_button("电池上限：90%"),LV_EVENT_CLICKED,NULL);
 assert(test_charge_limit==0&&find_button("电池上限：关闭"));
 lv_obj_send_event(find_button("电池关机：开启"),LV_EVENT_CLICKED,NULL);
 assert(!test_car_usb.enabled&&find_button("电池关机：关闭"));
 show_page(SETTINGS_MENU);
 show_page(SETTINGS_BLE);draw();assert(find_button("连接"));lv_obj_send_event(lv_obj_get_parent(phone_btn_label),LV_EVENT_CLICKED,NULL);settings_poll(NULL);assert(test_pairs==1&&!strcmp(lv_label_get_text(phone_btn_label),"取消")&&!strcmp(lv_label_get_text(phone_text),"等待手机连接"));test_phone=MAP_CONNECTED;settings_poll(NULL);draw();assert(!strcmp(lv_label_get_text(phone_btn_label),"断开")&&!strcmp(lv_label_get_text(phone_text),"已连接"));save("/tmp/mini-device-bluetooth.ppm");check_page_keys();lv_obj_send_event(lv_obj_get_parent(phone_btn_label),LV_EVENT_CLICKED,NULL);settings_poll(NULL);assert(test_stops==1&&!strcmp(lv_label_get_text(phone_btn_label),"连接"));
 show_page(SETTINGS_BRIGHTNESS);assert(find_button("屏幕保护"));
 lv_obj_send_event(find_button("屏幕保护"),LV_EVENT_CLICKED,NULL);assert(current==SETTINGS_CARE);
 assert(find_button("自动熄屏：3 分钟")&&find_button("行驶时：保持常亮")&&find_button("像素偏移：开启"));
 lv_obj_send_event(find_button("自动熄屏：3 分钟"),LV_EVENT_CLICKED,NULL);assert(find_button("自动熄屏：5 分钟"));
 lv_obj_send_event(find_button("自动熄屏：5 分钟"),LV_EVENT_CLICKED,NULL);assert(find_button("自动熄屏：关闭"));
 lv_obj_send_event(find_button("自动熄屏：关闭"),LV_EVENT_CLICKED,NULL);assert(find_button("自动熄屏：1 分钟"));
 lv_obj_send_event(find_button("自动熄屏：1 分钟"),LV_EVENT_CLICKED,NULL);assert(find_button("自动熄屏：3 分钟"));
 lv_obj_send_event(find_button("行驶时：保持常亮"),LV_EVENT_CLICKED,NULL);assert(find_button("行驶时：自动熄屏"));
 lv_obj_send_event(find_button("行驶时：自动熄屏"),LV_EVENT_CLICKED,NULL);assert(find_button("行驶时：保持常亮"));
 lv_obj_send_event(find_button("像素偏移：开启"),LV_EVENT_CLICKED,NULL);assert(find_button("像素偏移：关闭"));
 lv_obj_send_event(find_button("像素偏移：关闭"),LV_EVENT_CLICKED,NULL);assert(find_button("像素偏移：开启"));
 draw();save("/tmp/mini-device-screen-care.ppm");check_page_keys();show_page(SETTINGS_BRIGHTNESS);draw();save("/tmp/mini-device-brightness.ppm");check_page_keys();
 puts("Wi-Fi/keypad regression, volume, mute, power, brightness and phone-link UI checks passed");return 0;}
