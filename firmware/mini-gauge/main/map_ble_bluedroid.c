#include "map_ble.h"
#include "map_navigation.h"
#include "map_phone.h"
#include "fuel_calibration.h"
#include "clock_sync.h"
#include "ble_shared_bluedroid.h"
#include "esp_gatts_api.h"
#include "esp_gatt_common_api.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include <stdatomic.h>
#include <string.h>

/* Keep the existing iPhone service and versioned fix format (legacy 12 bytes, V2 20 bytes). */
static uint8_t service_uuid[]={0xd0,0x78,0xb9,0x21,0x75,0x55,0x91,0x8a,0x22,0x4f,0xaf,0x18,0x01,0x00,0x2e,0x7d};
static uint8_t fix_uuid[]={0xd0,0x78,0xb9,0x21,0x75,0x55,0x91,0x8a,0x22,0x4f,0xaf,0x18,0x02,0x00,0x2e,0x7d};
static uint8_t raster_uuid[]={0xd0,0x78,0xb9,0x21,0x75,0x55,0x91,0x8a,0x22,0x4f,0xaf,0x18,0x03,0x00,0x2e,0x7d};
static uint16_t primary_uuid=ESP_GATT_UUID_PRI_SERVICE,decl_uuid=ESP_GATT_UUID_CHAR_DECLARE;
static uint8_t write_property=ESP_GATT_CHAR_PROP_BIT_WRITE|ESP_GATT_CHAR_PROP_BIT_READ;
static uint8_t raster_property=ESP_GATT_CHAR_PROP_BIT_WRITE|ESP_GATT_CHAR_PROP_BIT_WRITE_NR|ESP_GATT_CHAR_PROP_BIT_READ;
static uint8_t initial[20];
static const esp_gatts_attr_db_t attributes[]={
    {{ESP_GATT_AUTO_RSP},{ESP_UUID_LEN_16,(uint8_t *)&primary_uuid,ESP_GATT_PERM_READ,sizeof(service_uuid),sizeof(service_uuid),service_uuid}},
    {{ESP_GATT_AUTO_RSP},{ESP_UUID_LEN_16,(uint8_t *)&decl_uuid,ESP_GATT_PERM_READ,1,1,&write_property}},
    {{ESP_GATT_RSP_BY_APP},{ESP_UUID_LEN_128,fix_uuid,ESP_GATT_PERM_WRITE_ENCRYPTED|ESP_GATT_PERM_READ,sizeof(initial),sizeof(initial),initial}},
    {{ESP_GATT_AUTO_RSP},{ESP_UUID_LEN_16,(uint8_t *)&decl_uuid,ESP_GATT_PERM_READ,1,1,&raster_property}},
    {{ESP_GATT_RSP_BY_APP},{ESP_UUID_LEN_128,raster_uuid,ESP_GATT_PERM_WRITE_ENCRYPTED|ESP_GATT_PERM_READ_ENCRYPTED,512,0,NULL}}
};
static esp_ble_adv_params_t adv_params={.adv_int_min=0x100,.adv_int_max=0x180,
    .adv_type=ADV_TYPE_IND,.own_addr_type=BLE_ADDR_TYPE_PUBLIC,
    .channel_map=ADV_CHNL_ALL,.adv_filter_policy=ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY};
/* 3 bytes flags + 18 bytes UUID + 10 bytes name = 31 bytes. */
static esp_ble_adv_data_t adv_data={.set_scan_rsp=false,.include_name=true,
    .include_txpower=false,.service_uuid_len=sizeof(service_uuid),.p_service_uuid=service_uuid,
    .flag=ESP_BLE_ADV_FLAG_GEN_DISC|ESP_BLE_ADV_FLAG_BREDR_NOT_SPT};
static const char *TAG="map_ble";
static atomic_int state=MAP_OFF;
static esp_gatt_if_t server=ESP_GATT_IF_NONE;
static uint16_t handles[5],phone_connection=UINT16_MAX;
static esp_bd_addr_t phone_peer;
static bool available,phone_valid,encrypted,config_pending,adv_pending,advertising,adv_stopping;
static int64_t last_log_at;
static unsigned fix_count;
static bool fuel_sample_read_pending;
static portMUX_TYPE fix_mux=portMUX_INITIALIZER_UNLOCKED;
static map_fix latest;
static void clear_fix(void)
{portENTER_CRITICAL(&fix_mux);memset(&latest,0,sizeof(latest));portEXIT_CRITICAL(&fix_mux);}
static void receive_fix(const map_fix *fix)
{
    portENTER_CRITICAL(&fix_mux);
    bool accepted=map_fix_accept(&latest,fix);
    portEXIT_CRITICAL(&fix_mux);
    if(!accepted)return;
    fix_count++;
    int64_t now=fix->received_ms;
    if(!last_log_at||now-last_log_at>=10000){
        ESP_LOGI(TAG,"Phone location frames accepted=%u",fix_count);
        last_log_at=now;
    }
}
bool map_ble_phone_peer(const uint8_t *address)
{return phone_valid&&address&&memcmp(phone_peer,address,sizeof(phone_peer))==0;}
static void server_callback(esp_gatts_cb_event_t event,esp_gatt_if_t iface,esp_ble_gatts_cb_param_t *p)
{
    mini_ble_lock();
    switch(event){
    case ESP_GATTS_REG_EVT:
        if(p->reg.status==ESP_GATT_OK){
            server=iface;
            if(esp_ble_gatts_create_attr_tab(attributes,server,5,0)!=ESP_OK)atomic_store(&state,MAP_FAILED);
        }else atomic_store(&state,MAP_FAILED);
        break;
    case ESP_GATTS_CREAT_ATTR_TAB_EVT:
        if(p->add_attr_tab.status==ESP_GATT_OK&&p->add_attr_tab.num_handle==5){
            memcpy(handles,p->add_attr_tab.handles,sizeof(handles));
            if(esp_ble_gatts_start_service(handles[0])!=ESP_OK)atomic_store(&state,MAP_FAILED);
        }else atomic_store(&state,MAP_FAILED);
        break;
    case ESP_GATTS_START_EVT:
        available=p->start.status==ESP_GATT_OK;
        ESP_LOGI(TAG,"Bluedroid encrypted phone location service ready=%d",available);
        if(!available)atomic_store(&state,MAP_FAILED);
        break;
    case ESP_GATTS_CONNECT_EVT:
        /* Both GATT interfaces can see link events. Only the peripheral link
         * opened during phone advertising belongs to this service. */
        if(p->connect.link_role!=1||mini_ble_cx_peer(p->connect.remote_bda))break;
        if(phone_valid||atomic_load(&state)!=MAP_ADVERTISING){esp_ble_gap_disconnect(p->connect.remote_bda);break;}
        memcpy(phone_peer,p->connect.remote_bda,sizeof(phone_peer));phone_valid=true;
        phone_connection=p->connect.conn_id;encrypted=false;adv_pending=advertising=false;
        clear_fix();fix_count=0;last_log_at=0;atomic_store(&state,MAP_CONNECTED);
        ESP_LOGI(TAG,"Bluedroid phone location link connected");
        {
            esp_ble_conn_update_params_t params={.min_int=12,.max_int=24,.latency=0,.timeout=600};
            memcpy(params.bda,phone_peer,sizeof(phone_peer));esp_ble_gap_update_conn_params(&params);
        }
        /* iOS starts security when writing the encrypted characteristic. */
        break;
    case ESP_GATTS_MTU_EVT:
        if(phone_valid&&p->mtu.conn_id==phone_connection)ESP_LOGI(TAG,"Phone map negotiated ATT MTU=%u",p->mtu.mtu);
        break;
    case ESP_GATTS_SEND_SERVICE_CHANGE_EVT:
        ESP_LOGI(TAG,"Phone GATT database change indication status=%u",p->service_change.status);
        break;
    case ESP_GATTS_DISCONNECT_EVT:
        if(map_ble_phone_peer(p->disconnect.remote_bda)){
            bool resume=atomic_load(&state)==MAP_CONNECTED;
            ESP_LOGI(TAG,"Bluedroid phone disconnected reason=%d",p->disconnect.reason);
            phone_valid=encrypted=false;phone_connection=UINT16_MAX;fuel_sample_read_pending=false;clear_fix();map_navigation_reset();map_phone_disconnect();
            if(atomic_load(&state)!=MAP_FAILED)atomic_store(&state,MAP_OFF);
            if(resume)map_ble_pair();
        }break;
    case ESP_GATTS_READ_EVT:{
        esp_gatt_rsp_t reply={0};
        const uint8_t caps[]={0x4d,0x4d,2,20};
        reply.attr_value.handle=p->read.handle;
        esp_gatt_status_t rc=ESP_GATT_OK;
        if(p->read.offset)rc=ESP_GATT_INVALID_OFFSET;
        else if(p->read.handle==handles[2]){reply.attr_value.len=sizeof(caps);memcpy(reply.attr_value.value,caps,sizeof(caps));}
        else if(p->read.handle==handles[4]&&encrypted&&fuel_sample_read_pending){
            reply.attr_value.len=7;fuel_calibration_sample_packet(reply.attr_value.value,esp_timer_get_time()/1000);
            fuel_sample_read_pending=false;
        }
        else if(p->read.handle==handles[4]&&encrypted){reply.attr_value.len=MAP_PHONE_STATUS_BYTES;map_phone_read(reply.attr_value.value,esp_timer_get_time()/1000);}
        else rc=ESP_GATT_INVALID_HANDLE;
        esp_ble_gatts_send_response(iface,p->read.conn_id,p->read.trans_id,rc,&reply);break;
    }
    case ESP_GATTS_WRITE_EVT:{
        esp_gatt_status_t rc=ESP_GATT_OK;map_fix fix;
        bool ours=phone_valid&&p->write.conn_id==phone_connection;
        if(!ours||atomic_load(&state)!=MAP_CONNECTED)rc=ESP_GATT_WRITE_NOT_PERMIT;
        else if(p->write.handle!=handles[2]&&p->write.handle!=handles[4])rc=ESP_GATT_INVALID_HANDLE;
        else if(!encrypted)rc=ESP_GATT_INSUF_ENCRYPTION;
        else if(p->write.is_prep||p->write.offset)rc=ESP_GATT_NOT_LONG;
        else if(p->write.handle==handles[4]){
            bool fuel=p->write.len>=2&&p->write.value[0]==82&&p->write.value[1]==9;
            bool sample=p->write.len==2&&p->write.value[0]==82&&p->write.value[1]==10;
            bool clock=p->write.len==CLOCK_SYNC_PACKET_BYTES&&p->write.value[0]==82&&p->write.value[1]==CLOCK_SYNC_COMMAND;
            if(clock){if(!clock_sync_receive(p->write.value,p->write.len))rc=ESP_GATT_OUT_OF_RANGE;}
            else if(sample)fuel_sample_read_pending=true;
            else if(p->write.len>=2&&p->write.value[0]==82&&p->write.value[1]==MAP_FIX_MATCHED_COMMAND){
                if(!map_fix_decode_matched(&fix,p->write.value,p->write.len,esp_timer_get_time()/1000))rc=ESP_GATT_OUT_OF_RANGE;
                else receive_fix(&fix);
            }
            else if(!(fuel?fuel_calibration_receive(p->write.value,p->write.len):
                           map_phone_receive(p->write.value,p->write.len,esp_timer_get_time()/1000)))rc=ESP_GATT_OUT_OF_RANGE;
        }
        else if(p->write.len!=12&&p->write.len!=20)rc=ESP_GATT_INVALID_ATTR_LEN;
        else if(p->write.len==20&&p->write.value[0]==MAP_NAV_MAGIC){
            if(!map_navigation_receive(p->write.value,p->write.len,esp_timer_get_time()/1000))rc=ESP_GATT_OUT_OF_RANGE;
        }
        else if(!map_fix_decode(&fix,p->write.value,p->write.len,esp_timer_get_time()/1000))rc=ESP_GATT_OUT_OF_RANGE;
        else receive_fix(&fix);
        if(p->write.need_rsp)esp_ble_gatts_send_response(iface,p->write.conn_id,p->write.trans_id,rc,NULL);
        break;
    }
    case ESP_GATTS_EXEC_WRITE_EVT:
        esp_ble_gatts_send_response(iface,p->exec_write.conn_id,p->exec_write.trans_id,ESP_GATT_REQ_NOT_SUPPORTED,NULL);break;
    default:break;
    }
    mini_ble_unlock();
}
bool map_ble_init(void)
{
    if(!map_navigation_init()||!map_phone_init())return false;
    /* Existing GPS/N1 writes stay 20 bytes; only the new bulk characteristic
     * uses the negotiated larger ATT payload. */
    if(esp_ble_gatt_set_local_mtu(517)!=ESP_OK)return false;
    esp_err_t rc=esp_ble_gatts_register_callback(server_callback);
    if(rc==ESP_OK)rc=esp_ble_gatts_app_register(1);
    return rc==ESP_OK;
}
void map_ble_gap_event(esp_gap_ble_cb_event_t event,esp_ble_gap_cb_param_t *p)
{
    if(event==ESP_GAP_BLE_ADV_DATA_SET_COMPLETE_EVT&&config_pending){
        config_pending=false;
        if(p->adv_data_cmpl.status!=ESP_BT_STATUS_SUCCESS){atomic_store(&state,MAP_FAILED);return;}
        if(atomic_load(&state)==MAP_ADVERTISING){
            adv_pending=true;esp_err_t rc=esp_ble_gap_start_advertising(&adv_params);
            if(rc!=ESP_OK){adv_pending=false;atomic_store(&state,MAP_FAILED);}
        }
    }else if(event==ESP_GAP_BLE_ADV_START_COMPLETE_EVT){
        adv_pending=false;
        if(p->adv_start_cmpl.status!=ESP_BT_STATUS_SUCCESS)atomic_store(&state,MAP_FAILED);
        else{
            advertising=true;
            if(atomic_load(&state)!=MAP_ADVERTISING){if(esp_ble_gap_stop_advertising()==ESP_OK)adv_stopping=true;}
            else ESP_LOGI(TAG,"Bluedroid OBD MAP advertising started");
        }
    }else if(event==ESP_GAP_BLE_ADV_STOP_COMPLETE_EVT){
        adv_stopping=false;if(p->adv_stop_cmpl.status==ESP_BT_STATUS_SUCCESS)advertising=false;
    }else if(event==ESP_GAP_BLE_AUTH_CMPL_EVT&&map_ble_phone_peer(p->ble_security.auth_cmpl.bd_addr)){
        encrypted=p->ble_security.auth_cmpl.success;
        ESP_LOGI(TAG,"Bluedroid phone encryption success=%d reason=%u",encrypted,p->ble_security.auth_cmpl.fail_reason);
        if(encrypted){
#if CONFIG_BT_GATTS_SEND_SERVICE_CHANGE_MANUAL
            /* Bonded iPhones may retain the pre-R1 service's old end handle.
             * Publish a database change after security is established so the
             * phone rediscovers the appended bulk characteristic. */
            esp_err_t rc=esp_ble_gatts_send_service_change_indication(server,phone_peer);
            ESP_LOGI(TAG,"Phone GATT database refresh requested=%d",rc);
#endif
        }
        if(!encrypted){atomic_store(&state,MAP_FAILED);clear_fix();esp_ble_gap_disconnect(phone_peer);}
    }
}
bool map_ble_pair(void)
{
    mini_ble_lock();bool ok=false;
    if(atomic_load(&state)==MAP_ADVERTISING)ok=true;
    else if(available&&!phone_valid&&!config_pending&&!adv_pending&&!adv_stopping&&!advertising){
        clear_fix();
        esp_err_t rc=esp_ble_gap_set_device_name("OBD MAP");
        if(rc==ESP_OK){atomic_store(&state,MAP_ADVERTISING);config_pending=true;rc=esp_ble_gap_config_adv_data(&adv_data);}
        if(rc!=ESP_OK){config_pending=false;atomic_store(&state,MAP_FAILED);}else ok=true;
    }
    mini_ble_unlock();return ok;
}
void map_ble_stop(void)
{
    mini_ble_lock();
    /* An explicit disconnect keeps the bounded tile cache for reconnection. */
    map_phone_suspend();
    if(advertising&&!adv_stopping&&esp_ble_gap_stop_advertising()==ESP_OK)adv_stopping=true;
    if(phone_valid)esp_ble_gap_disconnect(phone_peer);
    clear_fix();map_navigation_reset();map_phone_disconnect();atomic_store(&state,MAP_OFF);mini_ble_unlock();
}
void map_ble_reset(void){map_ble_stop();}
map_ble_state map_ble_status(void){return atomic_load(&state);}
bool map_ble_snapshot(map_fix *out)
{
    if(!out)return false;
    portENTER_CRITICAL(&fix_mux);*out=latest;portEXIT_CRITICAL(&fix_mux);
    return map_fix_fresh(out,esp_timer_get_time()/1000);
}
