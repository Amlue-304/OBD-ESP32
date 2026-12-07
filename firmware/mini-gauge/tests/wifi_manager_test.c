/* Exercise the real manager against driver/events/NVS boundaries. No private
 * device configuration is read; all credentials below are synthetic fixtures. */
#include "platform.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static int64_t clock_us;
static unsigned connects, disconnects, commits;
static bool ram_storage, commit_fail, connect_fail;
static wifi_config_t legacy_flash, driver_config;
static unsigned char durable_blob[256], pending_blob[256];
static size_t durable_len, pending_len;
static void (*scan_task)(void *);
static struct { bool held; } fake_lock;
void test_log(const char *tag,const char *fmt,...){(void)tag;(void)fmt;}
void esp_log_level_set(const char *t,int l){(void)t;(void)l;}
esp_err_t esp_netif_init(void){return ESP_OK;}
esp_err_t esp_event_loop_create_default(void){return ESP_OK;}
void *esp_netif_create_default_wifi_sta(void){return &driver_config;}
esp_err_t esp_wifi_init(const wifi_init_config_t *c){(void)c;driver_config=legacy_flash;ram_storage=false;return ESP_OK;}
esp_err_t esp_event_handler_register(esp_event_base_t b,int32_t i,void (*cb)(void *,esp_event_base_t,int32_t,void *),void *a){(void)b;(void)i;(void)cb;(void)a;return ESP_OK;}
esp_err_t esp_wifi_set_mode(int m){assert(m==WIFI_MODE_STA);return ESP_OK;}
esp_err_t esp_wifi_start(void){return ESP_OK;}
esp_err_t esp_wifi_set_storage(int s){assert(s==WIFI_STORAGE_RAM);ram_storage=true;return ESP_OK;}
esp_err_t esp_wifi_set_config(int i,wifi_config_t *c){assert(i==WIFI_IF_STA&&ram_storage);driver_config=*c;return ESP_OK;}
esp_err_t esp_wifi_get_config(int i,wifi_config_t *c){assert(i==WIFI_IF_STA);*c=driver_config;return ESP_OK;}
esp_err_t esp_wifi_connect(void){connects++;return connect_fail?1:ESP_OK;}
esp_err_t esp_wifi_disconnect(void){disconnects++;return ESP_OK;}
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *c,bool blocking){(void)c;assert(blocking);return ESP_OK;}
esp_err_t esp_wifi_scan_get_ap_records(uint16_t *n,wifi_ap_record_t *r){(void)r;*n=0;return ESP_OK;}
SemaphoreHandle_t xSemaphoreCreateMutex(void){return (SemaphoreHandle_t)&fake_lock;}
int xSemaphoreTake(SemaphoreHandle_t m,TickType_t t){(void)t;assert(!m->held);m->held=true;return pdTRUE;}
int xSemaphoreGive(SemaphoreHandle_t m){assert(m->held);m->held=false;return pdTRUE;}
int xTaskCreate(void (*fn)(void *),const char *n,unsigned s,void *a,unsigned p,void *h){(void)n;(void)s;(void)a;(void)p;(void)h;scan_task=fn;return pdPASS;}
void vTaskDelete(void *t){(void)t;}
int64_t esp_timer_get_time(void){return clock_us;}
esp_err_t esp_timer_create(const esp_timer_create_args_t *a,esp_timer_handle_t *t){assert(a->callback);*t=&clock_us;return ESP_OK;}
esp_err_t esp_timer_start_periodic(esp_timer_handle_t t,uint64_t p){assert(t&&p==1000000);return ESP_OK;}
esp_err_t nvs_open(const char *n,int mode,nvs_handle_t *h){assert(!strcmp(n,"mini_wifi"));(void)mode;*h=1;return ESP_OK;}
esp_err_t nvs_get_blob(nvs_handle_t h,const char *k,void *p,size_t *n){assert(h==1&&!strcmp(k,"last_good"));if(!durable_len)return 1;assert(*n>=durable_len);memcpy(p,durable_blob,durable_len);*n=durable_len;return ESP_OK;}
esp_err_t nvs_set_blob(nvs_handle_t h,const char *k,const void *p,size_t n){assert(h==1&&!strcmp(k,"last_good")&&n<=sizeof(pending_blob));memcpy(pending_blob,p,n);pending_len=n;return ESP_OK;}
esp_err_t nvs_commit(nvs_handle_t h){assert(h==1);if(commit_fail)return 1;memcpy(durable_blob,pending_blob,pending_len);durable_len=pending_len;commits++;return ESP_OK;}
void nvs_close(nvs_handle_t h){assert(h==1);}
#include "../main/wifi_manager.c"
static void got_ip(void){event_cb(NULL,IP_EVENT,IP_EVENT_STA_GOT_IP,NULL);assert(wifi_manager_status()==WIFI_ONLINE);}
static void lost(int reason){wifi_event_sta_disconnected_t e={reason};event_cb(NULL,WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,&e);}
static void advance_ms(unsigned ms){clock_us+=(int64_t)ms*1000;recovery_tick(NULL);}
static void stop_link(void){wifi_manager_disconnect();lost(8);assert(wifi_manager_status()==WIFI_IDLE);}
static void reboot(void)
{
    assert(!fake_lock.held);
    started=attempted=false;have_saved=saved_durable=candidate_verified=false;
    reconnect_enabled=user_paused=disconnect_pending=false;
    memset(&saved,0,sizeof(saved));memset(&candidate,0,sizeof(candidate));
    retry_at_us=connect_started_us=disconnect_started_us=0;retries=0;
    atomic_store(&state,WIFI_OFF);atomic_store(&failure_reason,0);
}
int main(void)
{
    strcpy((char *)legacy_flash.sta.ssid,"fixture-hotspot");
    strcpy((char *)legacy_flash.sta.password,"fixture-password");
    assert(wifi_manager_start()&&ram_storage&&connects==0);
    advance_ms(120000);assert(connects==0&&wifi_manager_status()==WIFI_IDLE);
    assert(wifi_manager_connect_saved()&&connects==1);
    assert(wifi_manager_status()==WIFI_CONNECTING&&commits==0);
    got_ip();assert(commits==1&&saved_durable);
    saved_network good=saved;
    /* Recovery works without map/GPS/UI polling and is not a busy loop. */
    lost(205);unsigned before=connects;assert(wifi_manager_status()==WIFI_FAILED);
    advance_ms(1999);assert(connects==before);advance_ms(1);assert(connects==before+1);got_ip();assert(commits==1);
    /* The user can disconnect even while a retry is waiting. */
    lost(204);wifi_manager_disconnect();
    before=connects;advance_ms(120000);assert(connects==before);
    assert(wifi_manager_connect_saved());got_ip();
    stop_link();before=connects;advance_ms(120000);assert(connects==before);
    assert(wifi_manager_connect("fixture-wrong","wrong-password"));
    assert(same_network(&saved,&good)&&commits==1);
    lost(202);advance_ms(2000);lost(202);advance_ms(5000);lost(202);advance_ms(15000);lost(202);
    before=connects;advance_ms(120000);assert(connects==before&&!reconnect_enabled);
    assert(same_network(&saved,&good)&&commits==1);
    /* A failed attempt never replaces the saved network, including reboot. */
    reboot();assert(wifi_manager_start());assert(wifi_manager_connect_saved());assert(!memcmp(driver_config.sta.ssid,good.ssid,32));got_ip();assert(commits==1);
    /* Known-good hotspot can be absent for a while; backoff caps at 60 s. */
    for(unsigned i=0;i<8;i++){
        lost(201);int64_t delay=retry_at_us-clock_us;assert(delay>0&&delay<=60000000);
        before=connects;advance_ms((unsigned)(delay/1000));assert(connects==before+1);
    }
    got_ip();assert(retries==0);
    stop_link();assert(wifi_manager_connect("fixture-new","fixture-new-password"));assert(commits==1);
    got_ip();assert(commits==2&&!strcmp((char *)saved.ssid,"fixture-new"));
    reboot();assert(wifi_manager_start());assert(wifi_manager_connect_saved());assert(!strcmp((char *)driver_config.sta.ssid,"fixture-new"));
    /* Timeout cancels once and waits for disconnect before a new attempt. */
    before=disconnects;advance_ms(30000);assert(disconnects==before+1&&disconnect_pending&&wifi_manager_failure_reason()==-1);
    unsigned attempts=connects;advance_ms(1000);assert(connects==attempts);
    lost(8);advance_ms(1000);assert(connects==attempts+1);got_ip();
    /* Scanning deliberately pauses recovery; SAVED is the explicit resume. */
    lost(205);assert(wifi_manager_scan()&&scan_task);scan_task(NULL);
    before=connects;advance_ms(120000);assert(connects==before&&wifi_manager_status()==WIFI_IDLE);
    assert(wifi_manager_connect_saved());got_ip();
    /* Do not overlap explicit connect/scan with an outstanding disconnect. */
    wifi_manager_disconnect();assert(!wifi_manager_connect_saved()&&!wifi_manager_scan());lost(8);
    commit_fail=true;assert(wifi_manager_connect("fixture-unsaved","fixture-password"));got_ip();
    assert(!saved_durable&&commits==2);commit_fail=false;
    reboot();assert(wifi_manager_start());assert(wifi_manager_connect_saved());assert(!strcmp((char *)driver_config.sta.ssid,"fixture-new"));got_ip();
    /* BLE-only map pause stops attempts without changing remembered Wi-Fi or
     * overriding a user's explicit disconnect when returning to HOME. */
    saved_network retained=saved;unsigned saved_commits=commits;
    before=connects;wifi_manager_phone_map(true);lost(8);advance_ms(120000);
    assert(connects==before&&same_network(&retained,&saved)&&commits==saved_commits);
    wifi_manager_phone_map(false);advance_ms(2000);assert(connects==before+1);got_ip();
    stop_link();before=connects;wifi_manager_phone_map(true);wifi_manager_phone_map(false);advance_ms(120000);assert(connects==before);
    assert(wifi_manager_connect_saved());got_ip();
    stop_link();memset(&legacy_flash,0,sizeof(legacy_flash));durable_len=0;reboot();
    before=connects;assert(wifi_manager_start());advance_ms(120000);assert(connects==before&&!wifi_manager_connect_saved());
    /* Synchronous driver failure also follows the bounded candidate budget. */
    connect_fail=true;assert(!wifi_manager_connect("fixture-unreachable","fixture-password"));
    for(unsigned i=0;i<4;i++)advance_ms(60000);
    before=connects;advance_ms(120000);assert(connects==before);
    puts("Wi-Fi migration, success-only persistence/reboot, independent backoff, timeout, manual pause/scan, bounded candidate retries and save failure checks passed");
}
