/* Temporary Bluedroid link-only control. No subscription or OBD command. */
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gap_ble_api.h"
#include "esp_gattc_api.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
static const char *TAG="cx_probe";
static esp_gatt_if_t client=ESP_GATT_IF_NONE;
static esp_bd_addr_t peer;
static esp_ble_addr_type_t peer_type;
static bool selected,finished,linked;
static uint16_t conn_id;
static unsigned services;
static esp_timer_handle_t timer;
static esp_ble_scan_params_t scan={
    .scan_type=BLE_SCAN_TYPE_ACTIVE,.own_addr_type=BLE_ADDR_TYPE_PUBLIC,
    .scan_filter_policy=BLE_SCAN_FILTER_ALLOW_ALL,.scan_interval=0x50,
    .scan_window=0x30,.scan_duplicate=BLE_SCAN_DUPLICATE_DISABLE
};
static void timed_out(void *arg)
{
    (void)arg;if(finished)return;finished=true;
    ESP_LOGW(TAG,"BLUEDROID_DONE: deadline reached linked=%d selected=%d",linked,selected);
    esp_ble_gap_stop_scanning();
    if(linked)esp_ble_gattc_close(client,conn_id);
    else if(selected)esp_ble_gap_disconnect(peer);
}
static void gap(esp_gap_ble_cb_event_t event,esp_ble_gap_cb_param_t *p)
{
    if(finished)return;
    if(event==ESP_GAP_BLE_SCAN_PARAM_SET_COMPLETE_EVT){
        ESP_LOGI(TAG,"Bluedroid scan setup status=%d",p->scan_param_cmpl.status);
        ESP_ERROR_CHECK(esp_ble_gap_start_scanning(30));
    } else if(event==ESP_GAP_BLE_SCAN_RESULT_EVT&&p->scan_rst.search_evt==ESP_GAP_SEARCH_INQ_RES_EVT&&!selected){
        uint8_t n=0;uint8_t *name=esp_ble_resolve_adv_data_by_type(p->scan_rst.ble_adv,
            p->scan_rst.adv_data_len+p->scan_rst.scan_rsp_len,ESP_BLE_AD_TYPE_NAME_CMPL,&n);
        const char expect[]="OBDLINK CX";
        if(!name||n<sizeof(expect)-1)return;
        for(unsigned i=0;i<sizeof(expect)-1;i++){char c=name[i];if(c>='a'&&c<='z')c-=32;if(c!=expect[i])return;}
        selected=true;memcpy(peer,p->scan_rst.bda,sizeof(peer));peer_type=p->scan_rst.ble_addr_type;
        ESP_LOGI(TAG,"Bluedroid selected CX: peer_type=%d rssi=%d",peer_type,p->scan_rst.rssi);
        ESP_ERROR_CHECK(esp_ble_gap_stop_scanning());
    } else if(event==ESP_GAP_BLE_SCAN_STOP_COMPLETE_EVT&&selected&&!linked){
        ESP_LOGI(TAG,"Bluedroid scan stopped status=%d; initiating link",p->scan_stop_cmpl.status);
        esp_err_t rc=esp_ble_gattc_open(client,peer,peer_type,true);
        ESP_LOGI(TAG,"Bluedroid open request result=%d",rc);
    }
}
static void gatt(esp_gattc_cb_event_t event,esp_gatt_if_t iface,esp_ble_gattc_cb_param_t *p)
{
    if(event==ESP_GATTC_REG_EVT){
        client=iface;ESP_LOGI(TAG,"Bluedroid GATT registered status=%d",p->reg.status);
        ESP_ERROR_CHECK(esp_ble_gap_set_scan_params(&scan));
    } else if(event==ESP_GATTC_CONNECT_EVT){
        linked=true;conn_id=p->connect.conn_id;
        ESP_LOGI(TAG,"BLUEDROID_LINK_CONNECTED: conn=%u",conn_id);
        if(finished)esp_ble_gattc_close(iface,conn_id);
    } else if(event==ESP_GATTC_OPEN_EVT){
        ESP_LOGI(TAG,"Bluedroid open result=%d",p->open.status);
        if(p->open.status!=ESP_GATT_OK){finished=true;esp_timer_stop(timer);}
    } else if(event==ESP_GATTC_DIS_SRVC_CMPL_EVT&&!finished){
        esp_bt_uuid_t uuid={.len=ESP_UUID_LEN_16,.uuid={.uuid16=0xfff0}};
        ESP_LOGI(TAG,"Bluedroid service discovery status=%d",p->dis_srvc_cmpl.status);
        esp_ble_gattc_search_service(iface,conn_id,&uuid);
    } else if(event==ESP_GATTC_SEARCH_RES_EVT){
        if(p->search_res.srvc_id.uuid.len==ESP_UUID_LEN_16&&p->search_res.srvc_id.uuid.uuid.uuid16==0xfff0){services++;ESP_LOGI(TAG,"Bluedroid FFF0 found");}
    } else if(event==ESP_GATTC_SEARCH_CMPL_EVT){
        ESP_LOGI(TAG,"BLUEDROID_DONE: linked=%d services=%u status=%d; releasing link, no OBD command sent",linked,services,p->search_cmpl.status);
        finished=true;esp_timer_stop(timer);esp_ble_gattc_close(iface,conn_id);
    } else if(event==ESP_GATTC_DISCONNECT_EVT){
        ESP_LOGI(TAG,"Bluedroid disconnected reason=%d",p->disconnect.reason);linked=false;
    }
}
void app_main(void)
{
    vTaskDelay(pdMS_TO_TICKS(4000));
    ESP_LOGI(TAG,"BLUEDROID_START: no Wi-Fi/display/phone service/OBD commands");
    ESP_ERROR_CHECK(nvs_flash_init());
    esp_bt_controller_config_t cfg=BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_bt_controller_init(&cfg));
    ESP_ERROR_CHECK(esp_bt_controller_enable(ESP_BT_MODE_BLE));
    ESP_ERROR_CHECK(esp_bluedroid_init());ESP_ERROR_CHECK(esp_bluedroid_enable());
    ESP_LOGI(TAG,"Bluedroid RF power: default=%d scan=%d",esp_ble_tx_power_get(ESP_BLE_PWR_TYPE_DEFAULT),esp_ble_tx_power_get(ESP_BLE_PWR_TYPE_SCAN));
    ESP_ERROR_CHECK(esp_ble_gap_register_callback(gap));
    ESP_ERROR_CHECK(esp_ble_gattc_register_callback(gatt));
    esp_timer_create_args_t args={.callback=timed_out,.name="cx_probe_end"};
    ESP_ERROR_CHECK(esp_timer_create(&args,&timer));ESP_ERROR_CHECK(esp_timer_start_once(timer,45000000));
    ESP_ERROR_CHECK(esp_ble_gattc_app_register(0));
}
