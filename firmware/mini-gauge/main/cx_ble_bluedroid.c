#include "cx_ble.h"
#include "obd_adapter.h"
#include "cx_retry.h"
#include "obd_transport.h"
#include "map_ble.h"
#include "ble_shared_bluedroid.h"
#include "esp_bt.h"
#include "esp_bt_main.h"
#include "esp_gattc_api.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define NO_CONN UINT16_MAX
static const char *TAG="cx_ble";
static SemaphoreHandle_t radio_mutex;
static atomic_int status=CX_STARTING;
static atomic_bool enabled;
static atomic_uint_fast64_t last_failure;
static atomic_uint retry_number;
static esp_gatt_if_t client=ESP_GATT_IF_NONE;
static esp_timer_handle_t timer;
static esp_bd_addr_t peer;
static esp_ble_addr_type_t peer_type;
static uint16_t connection=NO_CONN,notify_handle,write_handle,cccd_handle;
static bool peer_valid,scan_ready,scanning,scan_pending,open_pending,closing;
static bool encrypted,notify_registered,cccd_pending,failed_link;
static int64_t phase_deadline,seen_at,scan_started_at;
/* Any ELM327-style BLE adapter. OBDLink CX keeps its encrypted path; other
 * adapters connect in the clear and pair only if the adapter asks for it. */
#define MAX_SERVICES 16
#define MAX_CHARS 16
typedef struct { uint16_t start,end; obd_uuid uuid; } found_service;
static found_service services[MAX_SERVICES];
static unsigned service_count;
static bool need_encryption,encryption_requested,write_response,notify_indicate;
static char adapter_name[OBD_ADAPTER_NAME_MAX+1];
static char shown_name[OBD_ADAPTER_NAME_MAX+1]="OBD";
typedef struct { esp_bd_addr_t addr; esp_ble_addr_type_t type; obd_adapter_rank rank; bool cx; int rssi; char name[OBD_ADAPTER_NAME_MAX+1]; } candidate;
static candidate best;
typedef struct { uint8_t addr[6]; uint8_t type; uint8_t secure; char name[OBD_ADAPTER_NAME_MAX+1]; } remembered_adapter;
static remembered_adapter remembered;
static bool remembered_valid,save_pending;
static cx_retry retry;
enum { ERR_NONE,ERR_CONNECT,ERR_SCAN,ERR_PAIR,ERR_GATT,ERR_NOTIFY,ERR_OBD,ERR_DISCONNECT,ERR_INIT };
static esp_ble_scan_params_t scan_params={
    .scan_type=BLE_SCAN_TYPE_ACTIVE,.own_addr_type=BLE_ADDR_TYPE_PUBLIC,
    .scan_filter_policy=BLE_SCAN_FILTER_ALLOW_ALL,.scan_interval=0x50,.scan_window=0x30,
    .scan_duplicate=BLE_SCAN_DUPLICATE_DISABLE
};
static int64_t now_ms(void){return esp_timer_get_time()/1000;}
void mini_ble_lock(void){if(radio_mutex)xSemaphoreTakeRecursive(radio_mutex,portMAX_DELAY);}
void mini_ble_unlock(void){if(radio_mutex)xSemaphoreGiveRecursive(radio_mutex);}
bool mini_ble_cx_peer(const uint8_t *address)
{return peer_valid&&address&&memcmp(peer,address,sizeof(peer))==0;}
static void record_failure(unsigned stage,int error)
{atomic_store(&last_failure,((uint64_t)stage<<32)|(uint32_t)error);}
void cx_ble_failure_text(char *text,size_t capacity)
{
    static const char *const names[]={"OBD","连接","扫描","配对","服务","通知","OBD","连接中断","初始化"};
    uint64_t packed=atomic_load(&last_failure);unsigned stage=packed>>32;
    const char *name=names[stage<sizeof(names)/sizeof(names[0])?stage:0];
    if(atomic_load(&status)==CX_RETRY_WAIT)
        snprintf(text,capacity,"重试 %u/3 / %s E%d",atomic_load(&retry_number),name,(int32_t)packed);
    else snprintf(text,capacity,"%s失败 E%d / 请重连",name,(int32_t)packed);
}
static void schedule_retry(void)
{
    phase_deadline=0;
    if(!atomic_load(&enabled))return;
    if(cx_retry_schedule(&retry,now_ms())){
        atomic_store(&retry_number,retry.attempts);atomic_store(&status,CX_RETRY_WAIT);
        ESP_LOGW(TAG,"Bluedroid bounded retry %u/3 queued",retry.attempts);
    }else{
        atomic_store(&status,CX_FAILED);ESP_LOGW(TAG,"Bluedroid retry budget exhausted");
    }
}
static void release_link(void)
{
    phase_deadline=0;cccd_pending=false;
    if(connection!=NO_CONN){
        obd_transport_disconnected(connection);
        if(!closing){closing=true;esp_ble_gap_disconnect(peer);}
    }else if(open_pending){
        /* A late OPEN is closed in its callback. Do not start a second open. */
        esp_ble_gap_disconnect(peer);
    }
}
static void fail(unsigned stage,int error)
{
    if(failed_link&&connection!=NO_CONN)return;
    ESP_LOGW(TAG,"Bluedroid failure stage=%u code=%d",stage,error);
    record_failure(stage,error);failed_link=true;atomic_store(&status,CX_FAILED);
    release_link();
    if(connection==NO_CONN&&!open_pending)schedule_retry();
}
static void scan_start(void)
{
    if(!atomic_load(&enabled))return;
    if(!scan_ready||client==ESP_GATT_IF_NONE||scanning||scan_pending||open_pending||connection!=NO_CONN)return;
    if(atomic_load(&enabled)&&atomic_load(&status)==CX_FAILED)return;
    peer_valid=false;failed_link=false;memset(&best,0,sizeof(best));
    atomic_store(&status,CX_SCANNING);
    esp_err_t rc=esp_ble_gap_start_scanning(15);
    if(rc!=ESP_OK)fail(ERR_SCAN,rc);else scan_pending=true;
}
static bool link_secure(void){return encrypted||!need_encryption;}
static void request_encryption(void)
{
    encryption_requested=true;atomic_store(&status,CX_PAIRING);phase_deadline=now_ms()+35000;
    esp_err_t rc=esp_ble_set_encryption(peer,ESP_BLE_SEC_ENCRYPT_NO_MITM);if(rc!=ESP_OK)fail(ERR_PAIR,rc);
}
static void subscribe_if_ready(void)
{
    if(!atomic_load(&enabled)||closing||failed_link||connection==NO_CONN||!link_secure()||!notify_registered||cccd_pending)return;
    uint8_t value[]={notify_indicate?2:1,0};cccd_pending=true;
    atomic_store(&status,CX_DISCOVERING);phase_deadline=now_ms()+15000;
    esp_err_t rc=esp_ble_gattc_write_char_descr(client,connection,cccd_handle,sizeof(value),value,ESP_GATT_WRITE_TYPE_RSP,ESP_GATT_AUTH_REQ_NONE);
    if(rc!=ESP_OK)fail(ERR_NOTIFY,rc);
}
static obd_uuid to_obd_uuid(const esp_bt_uuid_t *u)
{
    obd_uuid out={0};
    if(u->len==ESP_UUID_LEN_16){out.len=2;out.uuid16=u->uuid.uuid16;}
    else if(u->len==ESP_UUID_LEN_128){out.len=16;memcpy(out.uuid128,u->uuid.uuid128,16);}
    else out.len=4;
    return out;
}
static bool try_service(const found_service *service)
{
    esp_gattc_char_elem_t found[MAX_CHARS];uint16_t count=MAX_CHARS;
    esp_gatt_status_t rc=esp_ble_gattc_get_all_char(client,connection,service->start,service->end,found,&count,0);
    if(rc!=ESP_GATT_OK||!count)return false;
    obd_gatt_char chars[MAX_CHARS];
    for(unsigned i=0;i<count;i++)chars[i]=(obd_gatt_char){found[i].char_handle,found[i].properties,to_obd_uuid(&found[i].uuid)};
    obd_gatt_choice choice;
    if(!obd_adapter_choose(&service->uuid,chars,count,&choice))return false;
    esp_gattc_descr_elem_t descriptors[2];uint16_t descriptor_count=2;
    esp_bt_uuid_t cccd={.len=ESP_UUID_LEN_16,.uuid={.uuid16=0x2902}};
    rc=esp_ble_gattc_get_descr_by_char_handle(client,connection,chars[choice.notify].handle,cccd,descriptors,&descriptor_count);
    if(rc!=ESP_GATT_OK||descriptor_count<1)return false;
    notify_handle=chars[choice.notify].handle;write_handle=chars[choice.write].handle;cccd_handle=descriptors[0].handle;
    write_response=choice.write_response;notify_indicate=choice.indicate;
    if(service->uuid.len==2)
        ESP_LOGI(TAG,"OBD serial service %04X: notify=0x%04x write=0x%04x %s",service->uuid.uuid16,notify_handle,write_handle,write_response?"with response":"without response");
    else ESP_LOGI(TAG,"OBD serial service (%u-byte UUID): notify=0x%04x write=0x%04x %s",service->uuid.len,notify_handle,write_handle,write_response?"with response":"without response");
    return true;
}
static void discover_characteristics(void)
{
    /* Try the common serial services first (FFF0, FFE0/vLinker, 18F0, UART), then any vendor service. */
    bool chosen=false;
    for(int priority=1;priority<=9&&!chosen;priority++)
        for(unsigned i=0;i<service_count&&!chosen;i++)
            if(obd_adapter_service_priority(&services[i].uuid)==priority)chosen=try_service(&services[i]);
    if(!chosen){fail(ERR_GATT,ESP_GATT_NOT_FOUND);return;}
    esp_err_t result=esp_ble_gattc_register_for_notify(client,peer,notify_handle);
    if(result!=ESP_OK)fail(ERR_NOTIFY,result);
}
static void select_candidate(void)
{
    memcpy(peer,best.addr,sizeof(peer));peer_type=best.type;peer_valid=true;
    need_encryption=best.cx;encryption_requested=false;
    memcpy(adapter_name,best.name,sizeof(adapter_name));
    atomic_store(&status,CX_CONNECTING);phase_deadline=now_ms()+25000;
    ESP_LOGI(TAG,"Selected OBD adapter \"%s\": rank=%d peer_type=%d rssi=%d encrypted=%d",
             best.name,best.rank,peer_type,best.rssi,need_encryption);
    esp_err_t rc=esp_ble_gap_stop_scanning();if(rc!=ESP_OK)fail(ERR_SCAN,rc);
}
/* CX and the remembered adapter connect at once. A name match waits briefly so
 * the remembered adapter can win; a service-only match waits longer. */
static void maybe_select(void)
{
    if(!scanning||!atomic_load(&enabled)||atomic_load(&status)!=CX_SCANNING||best.rank==OBD_ADAPTER_NONE)return;
    int64_t waited=now_ms()-scan_started_at;
    if(best.rank>=OBD_ADAPTER_CX||(best.rank==OBD_ADAPTER_NAME&&waited>=1500)||(best.rank==OBD_ADAPTER_SERVICE&&waited>=4000))
        select_candidate();
}
static void consider_advert(const esp_ble_gap_cb_param_t *p)
{
    obd_adapter_adv adv;
    obd_adapter_parse_adv(p->scan_rst.ble_adv,p->scan_rst.adv_data_len+p->scan_rst.scan_rsp_len,&adv);
    if(remembered_valid&&!memcmp(remembered.addr,p->scan_rst.bda,6)){
        adv.rank=OBD_ADAPTER_REMEMBERED;adv.cx=adv.cx||remembered.secure;
        if(!adv.name[0])memcpy(adv.name,remembered.name,sizeof(adv.name));
    }
    if(adv.rank==OBD_ADAPTER_NONE)return;
    seen_at=now_ms();
    if(!atomic_load(&enabled)){if(adv.rank>=OBD_ADAPTER_NAME)atomic_store(&status,CX_CANDIDATE);return;}
    bool same=!memcmp(best.addr,p->scan_rst.bda,6);
    if(adv.rank>best.rank||(adv.rank==best.rank&&(same||p->scan_rst.rssi>best.rssi))){
        bool keep_name=same&&!adv.name[0];
        memcpy(best.addr,p->scan_rst.bda,6);best.type=p->scan_rst.ble_addr_type;
        best.rank=adv.rank;best.cx=best.cx&&same?true:adv.cx;best.rssi=p->scan_rst.rssi;
        if(!keep_name)memcpy(best.name,adv.name[0]?adv.name:"OBD",sizeof(best.name));
    }
    maybe_select();
}
static void load_remembered(void)
{
    nvs_handle_t nvs;size_t size=sizeof(remembered);
    if(nvs_open("obd_adapter",NVS_READONLY,&nvs)!=ESP_OK)return;
    remembered_valid=nvs_get_blob(nvs,"peer",&remembered,&size)==ESP_OK&&size==sizeof(remembered);
    remembered.name[OBD_ADAPTER_NAME_MAX]=0;nvs_close(nvs);
    if(remembered_valid)memcpy(shown_name,remembered.name[0]?remembered.name:"OBD",sizeof(shown_name));
}
static void save_remembered(void)
{
    nvs_handle_t nvs;
    if(nvs_open("obd_adapter",NVS_READWRITE,&nvs)!=ESP_OK)return;
    if(nvs_set_blob(nvs,"peer",&remembered,sizeof(remembered))==ESP_OK)nvs_commit(nvs);
    nvs_close(nvs);
}
static void remember_peer(void)
{
    remembered_adapter next={0};memcpy(next.addr,peer,6);next.type=peer_type;next.secure=need_encryption;
    memcpy(next.name,adapter_name,sizeof(next.name));
    memcpy(shown_name,adapter_name[0]?adapter_name:"OBD",sizeof(shown_name));
    if(remembered_valid&&!memcmp(&next,&remembered,sizeof(next)))return;
    remembered=next;remembered_valid=true;save_pending=true;
}
static void gap_callback(esp_gap_ble_cb_event_t event,esp_ble_gap_cb_param_t *p)
{
    mini_ble_lock();
    switch(event){
    case ESP_GAP_BLE_SCAN_PARAM_SET_COMPLETE_EVT:
        scan_ready=p->scan_param_cmpl.status==ESP_BT_STATUS_SUCCESS;
        if(scan_ready)scan_start();else fail(ERR_INIT,p->scan_param_cmpl.status);
        break;
    case ESP_GAP_BLE_SCAN_START_COMPLETE_EVT:
        scan_pending=false;scanning=p->scan_start_cmpl.status==ESP_BT_STATUS_SUCCESS;scan_started_at=now_ms();
        if(!scanning){if(atomic_load(&enabled))fail(ERR_SCAN,p->scan_start_cmpl.status);}
        else if(!atomic_load(&enabled))esp_ble_gap_stop_scanning();
        break;
    case ESP_GAP_BLE_SCAN_RESULT_EVT:
        if(p->scan_rst.search_evt==ESP_GAP_SEARCH_INQ_CMPL_EVT){
            scanning=false;scan_pending=false;
            if(atomic_load(&enabled)&&atomic_load(&status)==CX_SCANNING)fail(ERR_SCAN,ESP_ERR_TIMEOUT);
            else if(!atomic_load(&enabled))scan_start();
        }else if(p->scan_rst.search_evt==ESP_GAP_SEARCH_INQ_RES_EVT&&scanning)consider_advert(p);
        break;
    case ESP_GAP_BLE_SCAN_STOP_COMPLETE_EVT:
        scanning=false;scan_pending=false;
        if(atomic_load(&enabled)&&peer_valid&&atomic_load(&status)==CX_CONNECTING&&!open_pending&&connection==NO_CONN){
            if(p->scan_stop_cmpl.status!=ESP_BT_STATUS_SUCCESS){fail(ERR_SCAN,p->scan_stop_cmpl.status);break;}
            open_pending=true;
            esp_err_t rc=esp_ble_gattc_open(client,peer,peer_type,true);
            if(rc!=ESP_OK){open_pending=false;fail(ERR_CONNECT,rc);}
        }else if(atomic_load(&enabled))scan_start();
        break;
    case ESP_GAP_BLE_SEC_REQ_EVT:{
        uint8_t *address=p->ble_security.ble_req.bd_addr;
        bool known=(connection!=NO_CONN&&mini_ble_cx_peer(address)&&atomic_load(&enabled))||map_ble_phone_peer(address);
        esp_ble_gap_security_rsp(address,known);break;
    }
    case ESP_GAP_BLE_AUTH_CMPL_EVT:
        if(connection!=NO_CONN&&mini_ble_cx_peer(p->ble_security.auth_cmpl.bd_addr)&&!closing&&atomic_load(&enabled)){
            ESP_LOGI(TAG,"Bluedroid CX encryption success=%d reason=%u",p->ble_security.auth_cmpl.success,p->ble_security.auth_cmpl.fail_reason);
            if(p->ble_security.auth_cmpl.success){encrypted=true;subscribe_if_ready();}
            else if(need_encryption||encryption_requested)fail(ERR_PAIR,p->ble_security.auth_cmpl.fail_reason);
            /* An adapter that offered pairing but works in the clear keeps going. */
        }
        break;
    case ESP_GAP_BLE_PASSKEY_REQ_EVT:
        esp_ble_passkey_reply(p->ble_security.ble_req.bd_addr,false,0);
        if(mini_ble_cx_peer(p->ble_security.ble_req.bd_addr))fail(ERR_PAIR,ESP_AUTH_SMP_PASSKEY_FAIL);
        break;
    case ESP_GAP_BLE_NC_REQ_EVT:
        esp_ble_confirm_reply(p->ble_security.key_notif.bd_addr,false);
        if(mini_ble_cx_peer(p->ble_security.key_notif.bd_addr))fail(ERR_PAIR,ESP_AUTH_SMP_NUM_COMP_FAIL);
        break;
    default:break;
    }
    map_ble_gap_event(event,p);mini_ble_unlock();
}
static void gatt_callback(esp_gattc_cb_event_t event,esp_gatt_if_t iface,esp_ble_gattc_cb_param_t *p)
{
    mini_ble_lock();
    if(event==ESP_GATTC_REG_EVT){
        if(p->reg.status==ESP_GATT_OK){client=iface;esp_err_t rc=esp_ble_gap_set_scan_params(&scan_params);if(rc!=ESP_OK)fail(ERR_INIT,rc);}
        else fail(ERR_INIT,p->reg.status);
        mini_ble_unlock();return;
    }
    if(iface!=client&&iface!=ESP_GATT_IF_NONE){mini_ble_unlock();return;}
    if(event==ESP_GATTC_CONNECT_EVT&&p->connect.link_role==0&&mini_ble_cx_peer(p->connect.remote_bda)){
        connection=p->connect.conn_id;encrypted=notify_registered=cccd_pending=false;closing=false;
        service_count=0;notify_handle=write_handle=cccd_handle=0;encryption_requested=false;
        ESP_LOGI(TAG,"Bluedroid OBD link established conn=%u",connection);
        if(!atomic_load(&enabled)||failed_link)release_link();
        else{atomic_store(&status,CX_DISCOVERING);phase_deadline=now_ms()+35000;}
    }else if(event==ESP_GATTC_OPEN_EVT&&mini_ble_cx_peer(p->open.remote_bda)){
        open_pending=false;
        if(p->open.status!=ESP_GATT_OK){
            ESP_LOGW(TAG,"Bluedroid CX open result=%d",p->open.status);
            if(atomic_load(&enabled))fail(ERR_CONNECT,p->open.status);
            else scan_start();
        }else if(!atomic_load(&enabled)||failed_link)release_link();
    }else if(event==ESP_GATTC_DISCONNECT_EVT&&mini_ble_cx_peer(p->disconnect.remote_bda)){
        ESP_LOGI(TAG,"Bluedroid CX disconnected reason=%d",p->disconnect.reason);
        bool intentional=closing;
        if(connection!=NO_CONN)obd_transport_disconnected(connection);
        connection=NO_CONN;open_pending=closing=encrypted=notify_registered=cccd_pending=false;phase_deadline=0;
        if(atomic_load(&enabled)){
            if(intentional){peer_valid=false;failed_link=false;atomic_store(&status,CX_SCANNING);scan_start();}
            else {if(!failed_link)record_failure(ERR_DISCONNECT,p->disconnect.reason);schedule_retry();}
        }else{peer_valid=false;scan_start();}
    }else if(connection!=NO_CONN&&atomic_load(&enabled)&&!closing&&!failed_link){
        switch(event){
        case ESP_GATTC_DIS_SRVC_CMPL_EVT:
            if(p->dis_srvc_cmpl.conn_id==connection){
                if(p->dis_srvc_cmpl.status!=ESP_GATT_OK)fail(ERR_GATT,p->dis_srvc_cmpl.status);
                else{esp_err_t rc=esp_ble_gattc_search_service(client,connection,NULL);if(rc!=ESP_OK)fail(ERR_GATT,rc);}
            }break;
        case ESP_GATTC_SEARCH_RES_EVT:
            if(p->search_res.conn_id==connection&&service_count<MAX_SERVICES&&p->search_res.end_handle>=p->search_res.start_handle){
                services[service_count++]=(found_service){p->search_res.start_handle,p->search_res.end_handle,to_obd_uuid(&p->search_res.srvc_id.uuid)};
            }break;
        case ESP_GATTC_SEARCH_CMPL_EVT:
            if(p->search_cmpl.conn_id==connection){if(p->search_cmpl.status!=ESP_GATT_OK)fail(ERR_GATT,p->search_cmpl.status);else discover_characteristics();}break;
        case ESP_GATTC_REG_FOR_NOTIFY_EVT:
            if(p->reg_for_notify.handle==notify_handle){
                if(p->reg_for_notify.status!=ESP_GATT_OK){fail(ERR_NOTIFY,p->reg_for_notify.status);break;}
                notify_registered=true;
                if(link_secure())subscribe_if_ready();
                else request_encryption();
            }break;
        case ESP_GATTC_WRITE_DESCR_EVT:
            if(p->write.conn_id==connection&&p->write.handle==cccd_handle&&cccd_pending){
                bool needs_pairing=p->write.status==ESP_GATT_INSUF_AUTHENTICATION||p->write.status==ESP_GATT_INSUF_ENCRYPTION||
                                   p->write.status==ESP_GATT_INSUF_KEY_SIZE;
                if(needs_pairing&&!encrypted&&!encryption_requested){
                    /* The adapter wants a paired link after all: pair, then subscribe again. */
                    ESP_LOGI(TAG,"OBD adapter requires encryption (status=%d)",p->write.status);
                    cccd_pending=false;need_encryption=true;request_encryption();
                }else if(p->write.status!=ESP_GATT_OK)fail(ERR_NOTIFY,p->write.status);
                else{phase_deadline=0;atomic_store(&status,CX_READY);remember_peer();
                    ESP_LOGI(TAG,"OBD adapter READY: %s, notifications subscribed",encrypted?"encrypted":"unencrypted");
                    obd_transport_connected(connection,write_handle);}
            }break;
        case ESP_GATTC_WRITE_CHAR_EVT:
            if(write_response&&p->write.conn_id==connection&&p->write.handle==write_handle)obd_transport_ack(connection,p->write.status);
            break;
        case ESP_GATTC_NOTIFY_EVT:
            if(p->notify.conn_id==connection&&p->notify.handle==notify_handle&&link_secure()){
                if(p->notify.value_len<=512)obd_transport_notify(connection,p->notify.value,p->notify.value_len);
                else fail(ERR_NOTIFY,ESP_GATT_INVALID_ATTR_LEN);
            }break;
        default:break;
        }
    }
    mini_ble_unlock();
}
static void control_tick(void *arg)
{
    (void)arg;mini_ble_lock();int64_t now=now_ms();bool want=atomic_load(&enabled);
    if(want&&phase_deadline&&now>=phase_deadline){
        unsigned stage=atomic_load(&status)==CX_PAIRING?ERR_PAIR:atomic_load(&status)==CX_CONNECTING?ERR_CONNECT:ERR_GATT;
        fail(stage,ESP_ERR_TIMEOUT);
    }
    if(want&&connection==NO_CONN&&!open_pending&&cx_retry_take(&retry,now)){
        failed_link=false;atomic_store(&status,CX_SCANNING);scan_start();
    }
    if(!want&&atomic_load(&status)==CX_CANDIDATE&&now-seen_at>20000)atomic_store(&status,CX_SCANNING);
    if(want&&atomic_load(&status)==CX_SCANNING){maybe_select();scan_start();}
    bool save=save_pending;save_pending=false;
    mini_ble_unlock();
    if(save)save_remembered();
}
bool cx_ble_write_command(uint16_t handle,uint16_t target,const uint8_t *data,size_t length)
{
    static const char *const allow[]={"ATD\r","ATE0\r","ATL0\r","ATS1\r","ATH1\r","ATSP0\r","0100\r","ATDPN\r","0120\r","0140\r","010C\r","010D\r","0105\r","015C\r","010F\r","010B\r","0133\r","0142\r","012F\r","0146\r","0110\r","0104\r","0111\r","010E\r"};
    bool valid=false;if(!data)return false;
    for(unsigned i=0;i<sizeof(allow)/sizeof(allow[0]);i++)if(strlen(allow[i])==length&&!memcmp(data,allow[i],length))valid=true;
    if(!valid||!atomic_load(&enabled)||!obd_transport_polling_enabled())return false;
    mini_ble_lock();bool ok=connection==handle&&target==write_handle&&link_secure()&&!closing&&!failed_link&&
        (atomic_load(&status)==CX_READY||atomic_load(&status)==CX_STREAMING);
    if(ok)ok=esp_ble_gattc_write_char(client,connection,target,length,(uint8_t *)data,
                                      write_response?ESP_GATT_WRITE_TYPE_RSP:ESP_GATT_WRITE_TYPE_NO_RSP,ESP_GATT_AUTH_REQ_NONE)==ESP_OK;
    /* Write-without-response has no acknowledgement; the reply itself paces the next command. */
    if(ok&&!write_response)obd_transport_ack(connection,0);
    mini_ble_unlock();return ok;
}
void cx_ble_abort(uint16_t handle)
{mini_ble_lock();if(handle==connection&&atomic_load(&enabled))fail(ERR_OBD,0);mini_ble_unlock();}
void cx_ble_mark_streaming(uint16_t handle)
{
    mini_ble_lock();if(handle==connection&&atomic_load(&enabled)&&!closing&&!failed_link){
        if(atomic_load(&status)!=CX_STREAMING)ESP_LOGI(TAG,"OBD adapter STREAMING: validated OBD session active");
        atomic_store(&status,CX_STREAMING);
    }mini_ble_unlock();
}
void cx_ble_set_enabled(bool on)
{
    mini_ble_lock();
    if(atomic_exchange(&enabled,on)!=on){
        cx_retry_clear(&retry);atomic_store(&retry_number,0);failed_link=false;record_failure(ERR_NONE,0);
        ESP_LOGI(TAG,"Bluedroid CX requested: %s",on?"ON":"OFF");
        if(!on){
            atomic_store(&status,CX_STOPPING);release_link();
            if(scanning)esp_ble_gap_stop_scanning();
            if(connection==NO_CONN&&!open_pending){peer_valid=false;atomic_store(&status,CX_SCANNING);}
        }else if(connection==NO_CONN&&!open_pending){
            atomic_store(&status,CX_SCANNING);phase_deadline=0;scan_start();
        }else if(open_pending){atomic_store(&status,CX_CONNECTING);phase_deadline=now_ms()+25000;}
    }
    mini_ble_unlock();
}
bool cx_ble_is_enabled(void){return atomic_load(&enabled);}
void cx_ble_adapter_name(char *text,size_t capacity)
{
    if(!text||!capacity)return;
    mini_ble_lock();
    bool linked=connection!=NO_CONN||open_pending;
    snprintf(text,capacity,"%s",linked&&adapter_name[0]?adapter_name:shown_name);
    mini_ble_unlock();
}
cx_status cx_ble_status(void){return atomic_load(&status);}
void cx_ble_set_unavailable(void){record_failure(ERR_INIT,ESP_FAIL);atomic_store(&status,CX_FAILED);}
void cx_ble_start(void)
{
    radio_mutex=xSemaphoreCreateRecursiveMutex();if(!radio_mutex){cx_ble_set_unavailable();return;}
    esp_err_t rc=nvs_flash_init();
    /* Never erase NVS to fix initialization: it contains user settings/bonds. */
    if(rc==ESP_OK)load_remembered();
    if(rc==ESP_OK){esp_bt_controller_config_t config=BT_CONTROLLER_INIT_CONFIG_DEFAULT();rc=esp_bt_controller_init(&config);}
    if(rc==ESP_OK)rc=esp_bt_controller_enable(ESP_BT_MODE_BLE);
    if(rc==ESP_OK)rc=esp_bluedroid_init();
    if(rc==ESP_OK)rc=esp_bluedroid_enable();
    if(rc==ESP_OK)rc=esp_ble_gap_register_callback(gap_callback);
    if(rc==ESP_OK)rc=esp_ble_gattc_register_callback(gatt_callback);
    uint8_t auth=ESP_LE_AUTH_REQ_SC_BOND,io=ESP_IO_CAP_NONE,key_size=16,keys=ESP_BLE_ENC_KEY_MASK|ESP_BLE_ID_KEY_MASK;
    if(rc==ESP_OK)rc=esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE,&auth,sizeof(auth));
    if(rc==ESP_OK)rc=esp_ble_gap_set_security_param(ESP_BLE_SM_IOCAP_MODE,&io,sizeof(io));
    if(rc==ESP_OK)rc=esp_ble_gap_set_security_param(ESP_BLE_SM_MAX_KEY_SIZE,&key_size,sizeof(key_size));
    if(rc==ESP_OK)rc=esp_ble_gap_set_security_param(ESP_BLE_SM_SET_INIT_KEY,&keys,sizeof(keys));
    if(rc==ESP_OK)rc=esp_ble_gap_set_security_param(ESP_BLE_SM_SET_RSP_KEY,&keys,sizeof(keys));
    if(rc==ESP_OK&&!map_ble_init())ESP_LOGE(TAG,"Phone map BLE service unavailable");
    esp_timer_create_args_t args={.callback=control_tick,.name="cx_control"};
    if(rc==ESP_OK)rc=esp_timer_create(&args,&timer);
    if(rc==ESP_OK)rc=esp_timer_start_periodic(timer,200000);
    if(rc==ESP_OK)rc=esp_ble_gattc_app_register(0);
    if(rc!=ESP_OK){record_failure(ERR_INIT,rc);atomic_store(&status,CX_FAILED);ESP_LOGE(TAG,"Bluedroid initialization failed=%d",rc);}
    else ESP_LOGI(TAG,"Bluedroid full application initialized; CX central + encrypted phone peripheral");
}
