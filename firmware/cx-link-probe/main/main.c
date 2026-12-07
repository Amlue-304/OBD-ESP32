/* Temporary hardware isolation test. No vehicle command, subscription, Wi-Fi,
 * display or phone service is started. Flash only the app; retain existing NVS. */
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_bt.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include <string.h>
static const char *TAG="cx_probe";
static struct ble_npl_callout action;
static ble_addr_t selected;
static bool initiating,finished;
static unsigned attempt,services;
void ble_store_config_init(void);
static int gap(struct ble_gap_event *event,void *arg);
static void start_scan(void);
static void next_attempt(void)
{
    initiating=false;
    if(++attempt>=2){finished=true;ESP_LOGW(TAG,"ISOLATION_DONE: both link attempts failed");return;}
    ble_npl_callout_reset(&action,ble_npl_time_ms_to_ticks32(1000)+1);
}
static int service(uint16_t handle,const struct ble_gatt_error *error,const struct ble_gatt_svc *svc,void *arg)
{
    (void)arg;
    if(!error->status&&svc){services++;ESP_LOGI(TAG,"FFF0 service found");}
    else if(error->status){
        ESP_LOGI(TAG,"ISOLATION_LINK_OK: discovery_status=%d services=%u; releasing link, no OBD command sent",error->status,services);
        finished=true;ble_gap_terminate(handle,BLE_ERR_REM_USER_CONN_TERM);
    }
    return 0;
}
static void act(struct ble_npl_event *event)
{
    (void)event;
    if(finished)return;
    if(!initiating){start_scan();return;}
    uint8_t own_type;
    int rc=ble_hs_id_infer_auto(0,&own_type);
    if(!rc){
        ESP_LOGI(TAG,"Initiating isolated link: own_type=%u peer_type=%u timeout=15000",own_type,selected.type);
        rc=ble_gap_connect(own_type,&selected,15000,NULL,gap,NULL);
    }
    if(rc){ESP_LOGW(TAG,"Initiation failed=%d",rc);next_attempt();}
}
static int gap(struct ble_gap_event *event,void *arg)
{
    (void)arg;
    if(event->type==BLE_GAP_EVENT_DISC&&!initiating&&!finished){
        struct ble_hs_adv_fields f;
        if(ble_hs_adv_parse_fields(&f,event->disc.data,event->disc.length_data))return 0;
        const char expected[]="OBDLINK CX";
        if(!f.name||f.name_len<sizeof(expected)-1)return 0;
        for(unsigned i=0;i<sizeof(expected)-1;i++){
            char c=f.name[i];if(c>='a'&&c<='z')c-=32;
            if(c!=expected[i])return 0;
        }
        if(event->disc.event_type!=BLE_HCI_ADV_RPT_EVTYPE_ADV_IND)return 0;
        selected=event->disc.addr;initiating=true;
        ESP_LOGI(TAG,"Selected CX: attempt=%u adv_type=%u peer_type=%u rssi=%d",attempt+1,event->disc.event_type,selected.type,event->disc.rssi);
        int rc=ble_gap_disc_cancel();
        if(!rc)rc=ble_npl_callout_reset(&action,ble_npl_time_ms_to_ticks32(100)+1);
        if(rc){ESP_LOGW(TAG,"Scan cancellation failed=%d",rc);next_attempt();}
    } else if(event->type==BLE_GAP_EVENT_CONNECT){
        ESP_LOGI(TAG,"Isolated connection result=%d",event->connect.status);
        if(event->connect.status){next_attempt();return 0;}
        ble_uuid16_t uuid=BLE_UUID16_INIT(0xfff0);
        int rc=ble_gattc_disc_svc_by_uuid(event->connect.conn_handle,&uuid.u,service,NULL);
        if(rc){ESP_LOGW(TAG,"Service query start failed=%d",rc);finished=true;ble_gap_terminate(event->connect.conn_handle,BLE_ERR_REM_USER_CONN_TERM);}
    } else if(event->type==BLE_GAP_EVENT_DISCONNECT){
        ESP_LOGI(TAG,"Probe disconnected reason=%d",event->disconnect.reason);
        if(!finished)next_attempt();
    } else if(event->type==BLE_GAP_EVENT_DISC_COMPLETE&&!initiating&&!finished){
        finished=true;ESP_LOGW(TAG,"ISOLATION_DONE: no connectable named CX during scan");
    }
    return 0;
}
static void start_scan(void)
{
    esp_power_level_t level=attempt?ESP_PWR_LVL_P18:esp_ble_tx_power_get(ESP_BLE_PWR_TYPE_DEFAULT);
    esp_err_t power=ESP_OK,scan_power=ESP_OK;
    if(attempt){
        power=esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_DEFAULT,level);
        scan_power=esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_SCAN,level);
    }
    ESP_LOGI(TAG,"Isolated profile=%u: requested_power=%d default_rc=%d scan_rc=%d actual_default=%d actual_scan=%d",
        attempt+1,level,power,scan_power,esp_ble_tx_power_get(ESP_BLE_PWR_TYPE_DEFAULT),esp_ble_tx_power_get(ESP_BLE_PWR_TYPE_SCAN));
    uint8_t own_type;int rc=ble_hs_id_infer_auto(0,&own_type);
    struct ble_gap_disc_params params={.passive=0,.filter_duplicates=0};
    if(!rc)rc=ble_gap_disc(own_type,60000,&params,gap,NULL);
    if(rc){ESP_LOGW(TAG,"Isolated scan failed=%d",rc);finished=true;}
}
static void synced(void)
{
    int rc=ble_hs_util_ensure_addr(0);
    ESP_LOGI(TAG,"Host synced: address_setup=%d",rc);
    if(!rc)start_scan();
}
static void host(void *arg){(void)arg;nimble_port_run();nimble_port_freertos_deinit();}
void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(4000));
    ESP_LOGI(TAG,"ISOLATION_START: no Wi-Fi, display, map, phone link or OBD commands");
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(nimble_port_init());
    ble_svc_gap_init();ble_svc_gatt_init();ble_svc_gap_device_name_set("OBD DRIVE");
    ble_hs_cfg.sync_cb=synced;ble_hs_cfg.sm_bonding=1;
    ble_hs_cfg.sm_io_cap=BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_our_key_dist=BLE_SM_PAIR_KEY_DIST_ENC|BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist=BLE_SM_PAIR_KEY_DIST_ENC|BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();
    ble_npl_callout_init(&action,nimble_port_get_dflt_eventq(),act,NULL);
    nimble_port_freertos_init(host);
}
