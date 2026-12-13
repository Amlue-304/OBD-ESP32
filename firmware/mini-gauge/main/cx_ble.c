#include "cx_ble.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_sm.h"
#include "host/util/util.h"
#include "obd_transport.h"
#include "map_ble.h"
#include "cx_retry.h"
#include <stdio.h>
#include <stdatomic.h>
#include <string.h>

static const char *TAG = "cx_ble";
static atomic_int status = CX_STARTING;
static atomic_bool enabled;
static atomic_int conn = BLE_HS_CONN_HANDLE_NONE;
static atomic_uint_fast16_t ready_write_handle;
static atomic_llong seen_at;
static struct ble_npl_callout retry_callout;
static struct ble_npl_callout connect_callout;
static ble_addr_t selected_peer;
static struct ble_npl_event control_event;
static atomic_bool controls_ready;
static cx_retry retry;
static atomic_uint retry_number;
static atomic_uint_fast64_t last_failure;
enum { ERR_NONE,ERR_CONNECT,ERR_SCAN,ERR_PAIR,ERR_GATT,ERR_NOTIFY,ERR_OBD,ERR_DISCONNECT,ERR_INIT };
/* The fields below are only read or changed by the NimBLE host task. */
static uint16_t service_start, service_end, notify_handle, notify_end, write_handle, cccd_handle;
static unsigned service_count, notify_count, write_count, cccd_count;
void ble_store_config_init(void);
static void scan_start(void);
static void schedule_retry(void);
static int gap_event(struct ble_gap_event *event,void *arg);
static void connect_selected(struct ble_npl_event *event);
static void record_failure(unsigned stage,int error)
{
    atomic_store(&last_failure,((uint64_t)stage<<32)|(uint32_t)error);
}
void cx_ble_failure_text(char *text,size_t capacity)
{
    static const char *const names[]={"CX","连接","扫描","配对","服务","通知","OBD","连接中断","初始化"};
    uint64_t packed=atomic_load(&last_failure);unsigned stage=packed>>32;
    const char *name=names[stage<sizeof(names)/sizeof(names[0])?stage:0];
    if(atomic_load(&status)==CX_RETRY_WAIT)
        snprintf(text,capacity,"重试 %u/3 / %s E%d",atomic_load(&retry_number),name,(int32_t)packed);
    else snprintf(text,capacity,"%s失败 E%d / 请重连",name,(int32_t)packed);
}
static bool is_uuid16(const ble_uuid_t *uuid, uint16_t short_uuid)
{
    if (uuid->type == BLE_UUID_TYPE_16) return ble_uuid_u16(uuid) == short_uuid;
    if (uuid->type != BLE_UUID_TYPE_128) return false;
    uint8_t expanded[16] = {0xfb,0x34,0x9b,0x5f,0x80,0x00,0x00,0x80,0x00,0x10,0x00,0x00,0,0,0,0};
    expanded[12] = (uint8_t)short_uuid;
    expanded[13] = (uint8_t)(short_uuid >> 8);
    return memcmp(BLE_UUID128(uuid)->value, expanded, sizeof(expanded)) == 0;
}

static void fail_connection(uint16_t handle, const char *where, int error)
{
    ESP_LOGW(TAG, "%s failed (%d)", where, error);
    unsigned stage=strstr(where,"connect")?ERR_CONNECT:strstr(where,"scan")?ERR_SCAN:
        strstr(where,"security")||strstr(where,"encryption")||strstr(where,"pairing")?ERR_PAIR:
        strstr(where,"subscription")||strstr(where,"notification")?ERR_NOTIFY:
        strstr(where,"OBD")?ERR_OBD:ERR_GATT;
    record_failure(stage,error);
    atomic_store(&status, CX_FAILED);
    if (handle != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM);
    else schedule_retry();
}
static int command_written(uint16_t handle, const struct ble_gatt_error *error,
                           struct ble_gatt_attr *attr, void *arg)
{
    (void)attr; (void)arg;
    obd_transport_ack(handle, error->status);
    return 0;
}
bool cx_ble_write_command(uint16_t handle, uint16_t target, const uint8_t *data, size_t len)
{
    static const char *const allow[] = {"ATD\r","ATE0\r","ATL0\r","ATS1\r","ATH1\r","ATSP0\r","0100\r","ATDPN\r",
        "0120\r","0140\r","010C\r","010D\r","0105\r","015C\r","010F\r","010B\r","0133\r","0142\r","012F\r","0146\r","0110\r","0104\r","0111\r","010E\r"};
    if (!data) return false;
    bool valid = false;
    for (size_t i=0; i<sizeof(allow)/sizeof(allow[0]); i++)
        if (strlen(allow[i]) == len && !memcmp(allow[i], data, len)) valid = true;
    if (!valid || !obd_transport_polling_enabled() || handle != atomic_load(&conn) || target != atomic_load(&ready_write_handle) || !atomic_load(&enabled)) return false;
    return ble_gattc_write_flat(handle, target, data, len, command_written, NULL) == 0;
}
void cx_ble_abort(uint16_t handle)
{
    if (handle == atomic_load(&conn)&&atomic_load(&enabled)) fail_connection(handle, "OBD session", 0);
}
void cx_ble_mark_streaming(uint16_t handle)
{
    if (handle == atomic_load(&conn) && atomic_load(&enabled)) atomic_store(&status, CX_STREAMING);
}
static int subscribe_done(uint16_t handle, const struct ble_gatt_error *error,
                          struct ble_gatt_attr *attr, void *arg)
{
    (void)attr; (void)arg;
    if (handle != atomic_load(&conn) || !atomic_load(&enabled)) return 0;
    if (error->status) fail_connection(handle, "notification subscription", error->status);
    else { atomic_store(&ready_write_handle, write_handle); atomic_store(&status, CX_READY); obd_transport_connected(handle, write_handle); }
    return 0;
}
static int descriptors_cb(uint16_t handle, const struct ble_gatt_error *error, uint16_t chr_value,
                          const struct ble_gatt_dsc *dsc, void *arg)
{
    (void)chr_value; (void)arg;
    if (handle != atomic_load(&conn) || !atomic_load(&enabled)) return 0;
    if (error->status == 0 && dsc && is_uuid16(&dsc->uuid.u, 0x2902)) {
        cccd_count++; cccd_handle = dsc->handle;
    } else if (error->status == BLE_HS_EDONE) {
        if (cccd_count != 1 || !cccd_handle) { fail_connection(handle, "notification descriptor", error->status); return 0; }
        const uint8_t subscribe[] = {1,0};
        int rc = ble_gattc_write_flat(handle, cccd_handle, subscribe, sizeof(subscribe), subscribe_done, NULL);
        if (rc) fail_connection(handle, "subscription start", rc);
    } else if (error->status != 0) fail_connection(handle, "descriptor discovery", error->status);
    return 0;
}
static int chars_cb(uint16_t handle, const struct ble_gatt_error *error,
                    const struct ble_gatt_chr *chr, void *arg)
{
    (void)arg;
    if (handle != atomic_load(&conn) || !atomic_load(&enabled)) return 0;
    if (error->status == 0 && chr) {
        if (notify_handle && chr->def_handle > notify_handle && chr->def_handle - 1 < notify_end) notify_end = chr->def_handle - 1;
        if (is_uuid16(&chr->uuid.u, 0xfff1) && (chr->properties & BLE_GATT_CHR_F_NOTIFY)) { notify_handle = chr->val_handle; notify_count++; }
        if (is_uuid16(&chr->uuid.u, 0xfff2) && (chr->properties & BLE_GATT_CHR_F_WRITE)) { write_handle = chr->val_handle; write_count++; }
    } else if (error->status == BLE_HS_EDONE) {
        if (notify_count == 1 && write_count == 1 && notify_handle && write_handle) {
            if (notify_end > service_end) notify_end = service_end;
            if (notify_end <= notify_handle) { fail_connection(handle, "descriptor range", 0); return 0; }
            int rc = ble_gattc_disc_all_dscs(handle, notify_handle, notify_end, descriptors_cb, NULL);
            if (rc) fail_connection(handle, "descriptor discovery start", rc);
        } else fail_connection(handle, "characteristics", error->status);
    } else if (error->status != 0) fail_connection(handle, "characteristic discovery", error->status);
    return 0;
}
static int service_cb(uint16_t handle, const struct ble_gatt_error *error,
                      const struct ble_gatt_svc *service, void *arg)
{
    (void)arg;
    if (handle != atomic_load(&conn) || !atomic_load(&enabled)) return 0;
    if (error->status == 0 && service && is_uuid16(&service->uuid.u, 0xfff0)) {
        service_count++; service_start = service->start_handle; service_end = service->end_handle;
    } else if (error->status == BLE_HS_EDONE) {
        if (service_count != 1 || !service_start || service_end <= service_start) {
            fail_connection(handle, "CX service", error->status); return 0;
        }
        int rc = ble_gattc_disc_all_chrs(handle, service_start, service_end, chars_cb, NULL);
        if (rc) fail_connection(handle, "characteristic discovery start", rc);
    } else if (error->status != 0) fail_connection(handle, "service discovery", error->status);
    return 0;
}
static void start_discovery(uint16_t handle)
{
    service_start = service_end = notify_handle = write_handle = cccd_handle = 0;
    notify_end = UINT16_MAX;
    service_count = notify_count = write_count = cccd_count = 0;
    atomic_store(&status, CX_DISCOVERING);
    int rc = ble_gattc_disc_all_svcs(handle, service_cb, NULL);
    if (rc) fail_connection(handle, "service discovery start", rc);
}
static bool cx_name(const struct ble_hs_adv_fields *fields)
{
    const char expected[] = "OBDLINK CX";
    if (!fields->name || fields->name_len < sizeof(expected) - 1) return false;
    for (size_t i = 0; i < sizeof(expected) - 1; i++) {
        char c = fields->name[i];
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (c != expected[i]) return false;
    }
    return true;
}
static int gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_DISC: {
        struct ble_hs_adv_fields fields;
        if (ble_hs_adv_parse_fields(&fields, event->disc.data, event->disc.length_data)) break;
        bool named = cx_name(&fields), candidate = named;
        for (int i = 0; i < fields.num_uuids16; i++) if (ble_uuid_u16(&fields.uuids16[i].u) == 0xfff0) candidate = true;
        if (candidate) {
            atomic_store(&seen_at, esp_timer_get_time());
            if (!atomic_load(&enabled)) { atomic_store(&status, CX_CANDIDATE); break; }
        }
        /* Connect only to a named CX; service-only matches remain candidates. */
        if (named && atomic_load(&enabled) && atomic_load(&status) == CX_SCANNING) {
            selected_peer = event->disc.addr;
            ESP_LOGI(TAG,"CX selected: adv_type=%u peer_type=%u rssi=%d scan_response=%d",
                event->disc.event_type,selected_peer.type,event->disc.rssi,
                event->disc.event_type==BLE_HCI_ADV_RPT_EVTYPE_SCAN_RSP);
            atomic_store(&status,CX_CONNECTING);
            int rc = ble_gap_disc_cancel();
            /* Leave the scan-result callback and settle scan cancellation
             * before asking the controller to initiate a new link. */
            if (!rc) rc=ble_npl_callout_reset(&connect_callout,ble_npl_time_ms_to_ticks32(100)+1);
            if (rc) fail_connection(BLE_HS_CONN_HANDLE_NONE, "connect start", rc);
        }
        break;
    }
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status) {
            if (atomic_load(&enabled)) fail_connection(BLE_HS_CONN_HANDLE_NONE, "connection", event->connect.status);
            else scan_start();
        } else {
            uint16_t handle = event->connect.conn_handle;
            ESP_LOGI(TAG,"BLE link established; starting encryption");
            atomic_store(&conn, handle);
            if (!atomic_load(&enabled)) { ble_gap_terminate(handle, BLE_ERR_REM_USER_CONN_TERM); break; }
            atomic_store(&status, CX_PAIRING);
            int rc = ble_gap_security_initiate(handle);
            if (rc) fail_connection(handle, "security initiation", rc);
        }
        break;
    case BLE_GAP_EVENT_ENC_CHANGE: {
        uint16_t handle = event->enc_change.conn_handle;
        if (handle != atomic_load(&conn) || !atomic_load(&enabled)) break;
        struct ble_gap_conn_desc desc;
        if (event->enc_change.status || ble_gap_conn_find(handle, &desc) || !desc.sec_state.encrypted) {
            fail_connection(handle, "encryption", event->enc_change.status); break;
        }
        ESP_LOGI(TAG, "Encrypted link established (bonded=%d)", desc.sec_state.bonded);
        start_discovery(handle);
        break;
    }
    case BLE_GAP_EVENT_PASSKEY_ACTION:
        /* The device has no passkey entry UI. Never silently accept a PIN. */
        fail_connection(event->passkey.conn_handle, "pairing requires input", event->passkey.params.action);
        break;
    case BLE_GAP_EVENT_NOTIFY_RX:
        if (event->notify_rx.conn_handle == atomic_load(&conn) && event->notify_rx.attr_handle == notify_handle && !event->notify_rx.indication) {
            uint8_t buffer[512];
            size_t length = OS_MBUF_PKTLEN(event->notify_rx.om);
            if (length > sizeof(buffer) || os_mbuf_copydata(event->notify_rx.om, 0, length, buffer) != 0) {
                fail_connection(event->notify_rx.conn_handle, "notification length", 0);
            } else obd_transport_notify(event->notify_rx.conn_handle, buffer, length);
        }
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        if(event->disconnect.conn.conn_handle!=atomic_load(&conn))break;
        bool intentional = atomic_load(&status) == CX_STOPPING;
        atomic_store(&ready_write_handle, 0);
        obd_transport_disconnected(event->disconnect.conn.conn_handle);
        atomic_store(&conn, BLE_HS_CONN_HANDLE_NONE);
        ESP_LOGI(TAG, "Disconnected (%d)", event->disconnect.reason);
        if (atomic_load(&enabled)) {
            if(intentional)scan_start();
            else {if(atomic_load(&status)!=CX_FAILED)record_failure(ERR_DISCONNECT,event->disconnect.reason);
                atomic_store(&status,CX_FAILED);schedule_retry();}
        }
        else scan_start();
        break;
    case BLE_GAP_EVENT_DISC_COMPLETE:
        if (atomic_load(&status) == CX_SCANNING || atomic_load(&status) == CX_CANDIDATE) scan_start();
        break;
    default: break;
    }
    return 0;
}
static void scan_start(void)
{
    if (!atomic_load(&enabled)) return;
    uint8_t type;
    struct ble_gap_disc_params params = {0};
    params.passive = 0; params.filter_duplicates = 0;
    int rc = ble_hs_id_infer_auto(0, &type);
    if (!rc) rc = ble_gap_disc(type, BLE_HS_FOREVER, &params, gap_event, NULL);
    if (rc && rc != BLE_HS_EALREADY) fail_connection(BLE_HS_CONN_HANDLE_NONE,"scan",rc);
    else atomic_store(&status, CX_SCANNING);
}
static void on_sync(void) { if (ble_hs_util_ensure_addr(0)) atomic_store(&status, CX_FAILED); else scan_start(); }
static void on_reset(int reason)
{
    ESP_LOGW(TAG, "BLE reset (%d)", reason);
    ble_npl_callout_stop(&retry_callout);ble_npl_callout_stop(&connect_callout);retry.pending=false;
    map_ble_reset();
    int old = atomic_exchange(&conn, BLE_HS_CONN_HANDLE_NONE);
    atomic_store(&ready_write_handle, 0);
    if (old != BLE_HS_CONN_HANDLE_NONE) obd_transport_disconnected(old);
    atomic_store(&status, CX_STARTING);
}
static void connect_selected(struct ble_npl_event *event)
{
    (void)event;
    if(!atomic_load(&enabled)||atomic_load(&status)!=CX_CONNECTING||
       atomic_load(&conn)!=BLE_HS_CONN_HANDLE_NONE||!ble_hs_synced())return;
    const struct ble_gap_conn_params params={
        .scan_itvl=0x30,.scan_window=0x30,
        .itvl_min=12,.itvl_max=24,.latency=0,.supervision_timeout=600,
        .min_ce_len=0,.max_ce_len=0
    };
    /* Compare public identity and RPA-backed use of the same identity. This
     * preserves bond storage and encryption; no peer keys are deleted. */
    bool privacy=(atomic_load(&retry_number)%2)!=0;
    uint8_t own_type=UINT8_MAX;int rc=ble_hs_id_infer_auto(privacy,&own_type);
    if(!rc){
        ESP_LOGI(TAG,"Initiating link: own_type=%u privacy=%d peer_type=%u timeout_ms=20000 scan_active=%d interval=15-30ms",
            own_type,privacy,selected_peer.type,ble_gap_disc_active());
        rc=ble_gap_connect(own_type,&selected_peer,20000,&params,gap_event,NULL);
    }
    if(rc)fail_connection(BLE_HS_CONN_HANDLE_NONE,"connect start",rc);
}
static void retry_due(struct ble_npl_event *event)
{
    (void)event;
    if(!atomic_load(&enabled)||!ble_hs_synced()||atomic_load(&conn)!=BLE_HS_CONN_HANDLE_NONE||
       atomic_load(&status)!=CX_RETRY_WAIT)return;
    if(cx_retry_take(&retry,esp_timer_get_time()/1000))scan_start();
}
static void schedule_retry(void)
{
    if(!atomic_load(&enabled)||!atomic_load(&controls_ready))return;
    if(!cx_retry_schedule(&retry,esp_timer_get_time()/1000)){
        ESP_LOGW(TAG,"Automatic reconnect budget exhausted; toggle LIVE to retry");return;
    }
    atomic_store(&retry_number,retry.attempts);atomic_store(&status,CX_RETRY_WAIT);
    int64_t delay=retry.due_ms-esp_timer_get_time()/1000;
    int rc=ble_npl_callout_reset(&retry_callout,ble_npl_time_ms_to_ticks32(delay>0?(uint32_t)delay:1)+1);
    if(rc){retry.pending=false;record_failure(ERR_INIT,rc);atomic_store(&status,CX_FAILED);return;}
    ESP_LOGI(TAG,"Reconnect scheduled %u/3",retry.attempts);
}
static void apply_control(struct ble_npl_event *event)
{
    (void)event;
    ESP_LOGI(TAG,"CX requested: %s",atomic_load(&enabled)?"ON":"OFF");
    ble_npl_callout_stop(&retry_callout);
    /* A scan result can already be queued when LIVE is requested. Preserve
     * its pending initiation; disabling CX cancels it. */
    if(!atomic_load(&enabled))ble_npl_callout_stop(&connect_callout);
    cx_retry_clear(&retry);atomic_store(&retry_number,0);
    if(!ble_hs_synced())return;
    if(!atomic_load(&enabled)){
        if(ble_gap_disc_active())ble_gap_disc_cancel();
        int handle=atomic_load(&conn);
        if(handle!=BLE_HS_CONN_HANDLE_NONE){
            atomic_store(&status,CX_STOPPING);obd_transport_disconnected(handle);
            ble_gap_terminate(handle,BLE_ERR_REM_USER_CONN_TERM);
        } else if(atomic_load(&status)==CX_CONNECTING){
            int rc=ble_gap_conn_cancel();if(rc==BLE_HS_EALREADY)scan_start();
        }
        else scan_start();
    } else if(atomic_load(&conn)==BLE_HS_CONN_HANDLE_NONE&&atomic_load(&status)!=CX_CONNECTING){
        record_failure(ERR_NONE,0);scan_start();
    }
}
static void host_task(void *arg) { (void)arg; nimble_port_run(); nimble_port_freertos_deinit(); }
void cx_ble_start(void)
{
    esp_err_t err = nvs_flash_init();
    if (err != ESP_OK) { ESP_LOGE(TAG, "NVS: %s", esp_err_to_name(err));record_failure(ERR_INIT,err); atomic_store(&status, CX_FAILED); return; }
    err = nimble_port_init();
    if (err != ESP_OK) { ESP_LOGE(TAG, "NimBLE: %s", esp_err_to_name(err));record_failure(ERR_INIT,err); atomic_store(&status, CX_FAILED); return; }
    if (!map_ble_init()) ESP_LOGE(TAG, "Map BLE service unavailable");
    ble_hs_cfg.sync_cb = on_sync; ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();
    ble_npl_callout_init(&retry_callout,nimble_port_get_dflt_eventq(),retry_due,NULL);
    ble_npl_callout_init(&connect_callout,nimble_port_get_dflt_eventq(),connect_selected,NULL);
    ble_npl_event_init(&control_event,apply_control,NULL);atomic_store(&controls_ready,true);
    nimble_port_freertos_init(host_task);
}
void cx_ble_set_enabled(bool value)
{
    atomic_store(&enabled, value);
    if(atomic_load(&controls_ready))ble_npl_eventq_put(nimble_port_get_dflt_eventq(),&control_event);
}
cx_status cx_ble_status(void)
{
    int current = atomic_load(&status);
    if (current == CX_CANDIDATE && esp_timer_get_time() - atomic_load(&seen_at) > 12000000) {
        int expected = CX_CANDIDATE;
        atomic_compare_exchange_strong(&status, &expected, CX_SCANNING);
        return atomic_load(&status);
    }
    return current;
}
bool cx_ble_is_enabled(void) { return atomic_load(&enabled); }
void cx_ble_adapter_name(char *text,size_t capacity) { if(text&&capacity)snprintf(text,capacity,"OBDLink CX"); }
void cx_ble_set_unavailable(void) { atomic_store(&status, CX_FAILED); }
