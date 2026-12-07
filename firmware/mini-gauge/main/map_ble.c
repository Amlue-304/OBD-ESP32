#include "map_ble.h"
#include "map_navigation.h"
#include "clock_sync.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include <stdatomic.h>
#include <string.h>

/* 7d2e0001-18af-4f22-8a91-557521b978d0, characteristic ...0002... */
static const ble_uuid128_t service_uuid = BLE_UUID128_INIT(0xd0,0x78,0xb9,0x21,0x75,0x55,0x91,0x8a,0x22,0x4f,0xaf,0x18,0x01,0x00,0x2e,0x7d);
static const ble_uuid128_t fix_uuid = BLE_UUID128_INIT(0xd0,0x78,0xb9,0x21,0x75,0x55,0x91,0x8a,0x22,0x4f,0xaf,0x18,0x02,0x00,0x2e,0x7d);
static atomic_int phone_handle = BLE_HS_CONN_HANDLE_NONE;
static atomic_int state = MAP_OFF;
static atomic_bool available;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static map_fix latest;
static const char *TAG="map_ble";
static void clear_fix(void) { portENTER_CRITICAL(&mux); memset(&latest,0,sizeof(latest)); portEXIT_CRITICAL(&mux); map_navigation_reset(); }
static int access_fix(uint16_t handle, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    (void)attr; (void)arg;
    if (handle != atomic_load(&phone_handle)) return BLE_ATT_ERR_UNLIKELY;
    if(ctxt->op==BLE_GATT_ACCESS_OP_READ_CHR){
        const uint8_t caps[]={0x4d,0x4d,2,20};
        return os_mbuf_append(ctxt->om,caps,sizeof(caps))?BLE_ATT_ERR_INSUFFICIENT_RES:0;
    }
    if(ctxt->op!=BLE_GATT_ACCESS_OP_WRITE_CHR)return BLE_ATT_ERR_UNLIKELY;
    uint8_t data[20];
    size_t length=OS_MBUF_PKTLEN(ctxt->om);
    if ((length!=CLOCK_SYNC_PACKET_BYTES&&length!=12&&length!=20) ||
        os_mbuf_copydata(ctxt->om, 0, length, data)) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if(length==CLOCK_SYNC_PACKET_BYTES)
        return clock_sync_receive(data,length)?0:BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    if(length==20&&data[0]==MAP_NAV_MAGIC)return map_navigation_receive(data,length,esp_timer_get_time()/1000)?0:BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    map_fix fix;
    if (!map_fix_decode(&fix,data,length,esp_timer_get_time()/1000)) return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    portENTER_CRITICAL(&mux); map_fix_accept(&latest,&fix); portEXIT_CRITICAL(&mux);
    return 0;
}
static const struct ble_gatt_svc_def services[] = {{
    .type=BLE_GATT_SVC_TYPE_PRIMARY, .uuid=&service_uuid.u,
    .characteristics=(struct ble_gatt_chr_def[]){{.uuid=&fix_uuid.u, .access_cb=access_fix, .flags=BLE_GATT_CHR_F_READ | BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_ENC}, {0}}
},{0}};
bool map_ble_init(void)
{
    if(!map_navigation_init())return false;
    ble_svc_gap_init(); ble_svc_gatt_init();
    ble_svc_gap_device_name_set("OBD DRIVE");
    bool ok = ble_gatts_count_cfg(services)==0 && ble_gatts_add_svcs(services)==0;
    atomic_store(&available, ok); return ok;
}
static int phone_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch(event->type) {
    case BLE_GAP_EVENT_CONNECT:
        ESP_LOGI(TAG,"Phone connect result=%d",event->connect.status);
        if(event->connect.status) { atomic_store(&state,MAP_FAILED); }
        else if (atomic_load(&state) != MAP_ADVERTISING) { ble_gap_terminate(event->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM); }
        else {
            atomic_store(&phone_handle,event->connect.conn_handle); atomic_store(&state,MAP_CONNECTED);
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG,"Phone disconnected reason=%d",event->disconnect.reason);
        if(event->disconnect.conn.conn_handle == atomic_load(&phone_handle)) { atomic_store(&phone_handle,BLE_HS_CONN_HANDLE_NONE); clear_fix(); atomic_store(&state,MAP_OFF); }
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG,"Phone encryption result=%d",event->enc_change.status);
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        if(atomic_load(&state)==MAP_ADVERTISING) atomic_store(&state,MAP_OFF);
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if(event->passkey.params.action != BLE_SM_IOACT_NONE) { ble_gap_terminate(event->passkey.conn_handle,BLE_ERR_REM_USER_CONN_TERM); atomic_store(&state,MAP_FAILED); }
        break;
    default: break;
    }
    return 0;
}
bool map_ble_pair(void)
{
    if (!atomic_load(&available) || !ble_hs_synced()) { atomic_store(&state, MAP_FAILED); return false; }
    if (atomic_load(&state)==MAP_CONNECTED) return false;
    if (atomic_load(&state)==MAP_ADVERTISING) return true;
    if (atomic_load(&phone_handle)!=BLE_HS_CONN_HANDLE_NONE)return false;
    uint8_t type;
    struct ble_hs_adv_fields fields={0};
    fields.flags=BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.name=(const uint8_t *)"OBD MAP"; fields.name_len=7; fields.name_is_complete=1;
    fields.uuids128=&service_uuid; fields.num_uuids128=1; fields.uuids128_is_complete=1;
    struct ble_gap_adv_params params={0}; params.conn_mode=BLE_GAP_CONN_MODE_UND; params.disc_mode=BLE_GAP_DISC_MODE_GEN;
    params.itvl_min=0x100;params.itvl_max=0x180;
    int rc=ble_hs_id_infer_auto(0,&type);
    if(!rc) rc=ble_gap_adv_set_fields(&fields);
    if(!rc) { atomic_store(&state,MAP_ADVERTISING); rc=ble_gap_adv_start(type,NULL,BLE_HS_FOREVER,&params,phone_event,NULL); }
    if(rc) { ESP_LOGW(TAG,"Advertising failed=%d",rc);atomic_store(&state,MAP_FAILED); return false; }
    ESP_LOGI(TAG,"Location advertising started");
    return true;
}
void map_ble_stop(void)
{
    if (atomic_load(&available) && ble_hs_synced() && atomic_load(&state)==MAP_ADVERTISING) ble_gap_adv_stop();
    int handle=atomic_load(&phone_handle);
    if(handle != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(handle,BLE_ERR_REM_USER_CONN_TERM);
    clear_fix(); atomic_store(&state,MAP_OFF);
}
void map_ble_reset(void){atomic_store(&phone_handle,BLE_HS_CONN_HANDLE_NONE);clear_fix();atomic_store(&state,MAP_OFF);}
map_ble_state map_ble_status(void){return atomic_load(&state);}
bool map_ble_snapshot(map_fix *out)
{
    if (!out) return false;
    portENTER_CRITICAL(&mux); *out=latest; portEXIT_CRITICAL(&mux);
    return map_fix_fresh(out,esp_timer_get_time()/1000);
}
