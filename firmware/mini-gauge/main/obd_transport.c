#include "obd_transport.h"
#include "obd_session.h"
#include "obd.h"
#include "cx_ble.h"
#include "fuel_tracker.h"
#include "fuel_calibration.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define NOTIFY_MAX 512
#define EVENT_QUEUE_LENGTH 12
#define KLINE_REQUEST_INTERVAL_MS 200
typedef enum { EV_CONNECT, EV_DISCONNECT, EV_NOTIFY, EV_ACK } event_kind;
typedef struct { event_kind kind; uint16_t conn, write; int status; size_t len; uint8_t data[NOTIFY_MAX]; } event;
static QueueHandle_t queue;
static SemaphoreHandle_t value_lock;
static telemetry latest;
static atomic_bool overrun;
static atomic_int poll_mode;
static _Atomic uint32_t focus_metrics;
/* Guarded by value_lock. speed_seq counts every reading ever stored. */
static obd_speed_sample speed_history[OBD_SPEED_HISTORY];
static uint32_t speed_seq;
/* Report only fixed response categories, never response payloads. */
static const char *response_kind(const char *text)
{
    static const char *const known[]={"NO DATA","UNABLE TO CONNECT","CAN ERROR","BUS ERROR","BUS INIT","STOPPED","ERROR","?","OK"};
    for(unsigned i=0;i<sizeof(known)/sizeof(known[0]);i++)if(strstr(text,known[i]))return known[i];
    const char *p=text;while(*p=='\r'||*p=='\n'||*p==' ')p++;
    if((*p=='A'&&p[1]=='0')||*p=='0')return "PROTOCOL UNSELECTED";
    if((*p=='A'&&p[1]=='6')||*p=='6')return "CAN 11/500";
    return "OTHER";
}
void obd_transport_set_mode(obd_poll_mode mode) { atomic_store(&poll_mode, mode); }
obd_poll_mode obd_transport_mode(void) { return atomic_load(&poll_mode); }
void obd_transport_set_polling(bool enabled) { obd_transport_set_mode(enabled ? OBD_POLL_FULL : OBD_POLL_OFF); }
bool obd_transport_polling_enabled(void) { return obd_transport_mode() != OBD_POLL_OFF; }
static void enqueue(const event *e)
{
    if (!queue || xQueueSend(queue, e, 0) != pdTRUE) atomic_store(&overrun, true);
}
void obd_transport_connected(uint16_t handle, uint16_t write_handle) { event e={.kind=EV_CONNECT,.conn=handle,.write=write_handle}; enqueue(&e); }
void obd_transport_disconnected(uint16_t handle) { event e={.kind=EV_DISCONNECT,.conn=handle}; enqueue(&e); }
void obd_transport_ack(uint16_t handle, int status) { event e={.kind=EV_ACK,.conn=handle,.status=status}; enqueue(&e); }
void obd_transport_notify(uint16_t handle, const uint8_t *data, size_t len)
{
    if (!data || len > NOTIFY_MAX) { atomic_store(&overrun, true); return; }
    event e={.kind=EV_NOTIFY,.conn=handle,.len=len}; memcpy(e.data,data,len); enqueue(&e);
}
bool obd_transport_snapshot(telemetry *out)
{
    if (!out || !value_lock || xSemaphoreTake(value_lock, pdMS_TO_TICKS(10)) != pdTRUE) return false;
    *out = latest; xSemaphoreGive(value_lock); return true;
}
unsigned obd_transport_speed_samples(uint32_t *cursor, obd_speed_sample *out, unsigned max, bool *lost)
{
    if (lost) *lost = false;
    if (!cursor || !out || !value_lock || xSemaphoreTake(value_lock, pdMS_TO_TICKS(10)) != pdTRUE) return 0;
    uint32_t first = *cursor;
    if (speed_seq - first > OBD_SPEED_HISTORY) {
        if (lost) *lost = true;
        first = speed_seq - OBD_SPEED_HISTORY;
    }
    unsigned n = 0;
    for (uint32_t seq = first; seq != speed_seq && n < max; seq++, n++) out[n] = speed_history[seq % OBD_SPEED_HISTORY];
    *cursor = first + n;
    xSemaphoreGive(value_lock);
    return n;
}
uint32_t obd_transport_speed_cursor(void)
{
    uint32_t seq = 0;
    if (value_lock && xSemaphoreTake(value_lock, pdMS_TO_TICKS(10)) == pdTRUE) { seq = speed_seq; xSemaphoreGive(value_lock); }
    return seq;
}
void obd_transport_set_focus(uint32_t metrics) { atomic_store(&focus_metrics, metrics); }
void obd_transport_clear_extremes(void)
{
    if (value_lock && xSemaphoreTake(value_lock, pdMS_TO_TICKS(10)) == pdTRUE) {
        telemetry_clear_extremes(&latest); xSemaphoreGive(value_lock);
    }
}
static void clear_values(void)
{
    /* Peak/low records outlive adapter reconnects; only the user resets them. */
    if (xSemaphoreTake(value_lock, portMAX_DELAY) == pdTRUE) {
        metric_extremes kept[METRIC_COUNT];
        memcpy(kept, latest.extremes, sizeof(kept));
        telemetry_clear(&latest);
        memcpy(latest.extremes, kept, sizeof(kept));
        fuel_calibration_set_session(false);
        xSemaphoreGive(value_lock);
    }
    /* Losing the adapter or the session ends the current engine run. */
    fuel_tracker_link_lost(esp_timer_get_time()/1000);
}
static void worker(void *arg)
{
    (void)arg;
    const uint16_t none = UINT16_MAX;
    uint16_t current=none, write_handle=0;
    bool pending=false, acked=false, completed=false, session_started=false;
    int64_t deadline=0, settle_until=0, sent_at=0;
    int64_t next_kline_request=0;
    int64_t last_background_request=0;
    bool background_sent=false;
    obd_poll_mode active_mode=OBD_POLL_OFF;
    obd_session session;
    obd_response response;
    event e;
    char command[12]={0};
    for (;;) {
        TickType_t wait=portMAX_DELAY;
        if (current!=none) {
            wait=pdMS_TO_TICKS(100);
            int64_t remaining=next_kline_request-esp_timer_get_time()/1000;
            if (!pending && active_mode==OBD_POLL_FULL && remaining>0 && remaining<100)
                wait=pdMS_TO_TICKS(remaining);
        }
        if (xQueueReceive(queue, &e, wait) == pdTRUE) {
            if (e.kind == EV_CONNECT) {
                current=e.conn; write_handle=e.write; pending=acked=completed=session_started=false;
                next_kline_request=0;
                clear_values(); atomic_store(&overrun,false);
            } else if (e.kind == EV_DISCONNECT && e.conn == current) {
                current=none; pending=false; clear_values();
            } else if (current != none && e.conn == current && e.kind == EV_ACK) {
                if (!pending || e.status) { ESP_LOGW("obd_transport", "Write acknowledgement failed"); cx_ble_abort(current); current=none; clear_values(); }
                else acked=true;
            } else if (current != none && e.conn == current && e.kind == EV_NOTIFY) {
                bool valid_trailer = true;
                if (completed) for (size_t i=0; i<e.len; i++)
                    if (e.data[i] != ' ' && e.data[i] != '\r' && e.data[i] != '\n') valid_trailer=false;
                bool settling = !session_started || esp_timer_get_time()/1000 < settle_until;
                if (!pending && settling) {
                    /* Ignore any initial prompt before our first command. */
                } else if (!pending || (completed && !valid_trailer) || (!completed && obd_response_append(&response,e.data,e.len) < 0)) {
                    ESP_LOGW("obd_transport", "Unexpected or oversized response"); cx_ble_abort(current); current=none; clear_values();
                } else if (response.done) completed=true;
            }
        }
        if (current == none) continue;
        if (atomic_exchange(&overrun,false)) { ESP_LOGW("obd_transport", "Event queue overflow"); cx_ble_abort(current); current=none; clear_values(); continue; }
        obd_poll_mode mode=obd_transport_mode();
        if(mode!=active_mode){active_mode=mode;session.cursor=0;background_sent=false;}
        if (mode==OBD_POLL_OFF) {
            if (pending) { cx_ble_abort(current); current=none; clear_values(); }
            else if (session_started) clear_values();
            session_started=false;
            continue;
        }
        if (mode==OBD_POLL_PAUSED && !pending) continue;
        int64_t now = esp_timer_get_time()/1000;
        if (!session_started) {
            obd_session_start(&session); clear_values(); session_started=true; settle_until=now+300;
            next_kline_request=0;
        }
        if (now < settle_until) continue;
        if (pending && now >= deadline) {
            ESP_LOGW("obd_transport", "Response timeout: command=%s", command);
            cx_ble_abort(current); current=none; clear_values(); continue;
        }
        if (pending && acked && completed) {
            bool ok;
            static telemetry observed;
            if (xSemaphoreTake(value_lock, portMAX_DELAY) == pdTRUE) {
                /* Readings are stamped midway through the request round trip. */
                int64_t stamp=obd_session_active(&session) ? (sent_at+now)/2 : now;
                int64_t before=latest.samples[METRIC_SPEED].timestamp_ms;
                ok=obd_session_reply(&session,response.bytes,&latest,stamp);
                const metric_sample *speed=&latest.samples[METRIC_SPEED];
                if(ok && speed->valid && speed->timestamp_ms!=before){
                    speed_history[speed_seq%OBD_SPEED_HISTORY]=(obd_speed_sample){speed->value,speed->timestamp_ms,speed_seq};
                    speed_seq++;
                }
                observed=latest;
                xSemaphoreGive(value_lock);
            } else ok=false;
            /* Outside the value lock: a log write must not stall the UI snapshot. */
            if (ok && obd_session_active(&session)) fuel_tracker_observe(&observed,now);
            pending=acked=completed=false;
            if (!ok) {
                const char *kind=response_kind(response.bytes);
                (void)kind;
                ESP_LOGW("obd_transport", "Response rejected: command=%s kind=%s search=%u",command,kind,session.search_attempts);
                cx_ble_abort(current); current=none; clear_values(); continue;
            }
            if (!strcmp(command,"ATDPN"))
                ESP_LOGI("obd_transport","CX reported vehicle protocol %d",(int)session.protocol);
            unsigned delay=obd_session_delay_ms(&session,now);
            if(delay){
                ESP_LOGW("obd_transport","Vehicle search %u/3 deferred by %u ms",session.search_attempts,delay);
                settle_until=now+delay;continue;
            }
            if (obd_session_active(&session)) {
                fuel_calibration_set_session(true);
                cx_ble_mark_streaming(current);
            }
        }
        if (!pending) {
            /* Finish any response already in flight, then keep the BLE and OBD session idle. */
            if (mode==OBD_POLL_PAUSED || now<next_kline_request) continue;
            bool active=obd_session_active(&session);
            if(active && mode!=OBD_POLL_FULL && background_sent &&
               now-last_background_request<1000)continue;
            obd_session_set_focus(&session,atomic_load(&focus_metrics));
            const char *cmd=obd_session_next_for_mode(&session,mode);
            if (!cmd) {
                if (session.failed) {
                    ESP_LOGW("obd_transport", "No supported telemetry");
                    cx_ble_abort(current); current=none; clear_values();
                }
                continue;
            }
            active=obd_session_active(&session);
            char wire[12]; int n=snprintf(wire,sizeof(wire),"%s\r",cmd);
            snprintf(command,sizeof(command),"%s",cmd);
            obd_response_reset(&response); pending=true; acked=completed=false;
            deadline=now+(active ? 5000 : 30000);
            sent_at=now;
            if (active && obd_protocol_is_kline(session.protocol))
                next_kline_request=now+KLINE_REQUEST_INTERVAL_MS;
            if(active && mode!=OBD_POLL_FULL){last_background_request=now;background_sent=true;}
            if (n<=0 || (size_t)n>=sizeof(wire) || !cx_ble_write_command(current,write_handle,(const uint8_t *)wire,(size_t)n)) {
                ESP_LOGW("obd_transport", "Unable to send request"); cx_ble_abort(current); current=none; clear_values();
            }
        }
    }
}
bool obd_transport_init(void)
{
    queue=xQueueCreate(EVENT_QUEUE_LENGTH,sizeof(event)); value_lock=xSemaphoreCreateMutex();
    if (!queue || !value_lock || xTaskCreate(worker,"obd_transport",6144,NULL,5,NULL)!=pdPASS) {
        ESP_LOGE("obd_transport", "Unable to initialize telemetry task"); atomic_store(&overrun,true); return false;
    }
    return true;
}
