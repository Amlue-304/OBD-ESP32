#include "wifi_manager.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_timer.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <stdatomic.h>
#include <string.h>

static atomic_int state = WIFI_OFF;
static atomic_int failure_reason;
static SemaphoreHandle_t lock;
static esp_timer_handle_t recovery_timer;
static wifi_network networks[WIFI_RESULT_LIMIT];
static int network_count;
static bool started, attempted;
/* Credentials remain private: RAM for attempts, NVS only after GOT_IP. */
typedef struct { uint8_t version, ssid[32], password[64]; } saved_network;
static saved_network saved, candidate;
static bool have_saved, saved_durable, candidate_verified;
static bool reconnect_enabled, user_paused, disconnect_pending;
static unsigned retries;
static atomic_bool phone_map_paused;
static int64_t connect_started_us, retry_at_us, disconnect_started_us;

static bool same_network(const saved_network *a, const saved_network *b)
{
    return memcmp(a, b, sizeof(*a)) == 0;
}
static void load_saved(void)
{
    nvs_handle_t store;
    size_t length = sizeof(saved);
    if (nvs_open("mini_wifi", NVS_READONLY, &store) == ESP_OK) {
        esp_err_t err = nvs_get_blob(store, "last_good", &saved, &length);
        nvs_close(store);
        have_saved = err == ESP_OK && length == sizeof(saved) && saved.version == 1 &&
                     saved.ssid[0] && memchr(saved.password, 0, sizeof(saved.password));
        saved_durable = have_saved;
    }
    if (!have_saved) {
        memset(&saved, 0, sizeof(saved));
        /* Migrate the original IDF flash configuration without erasing it. */
        wifi_config_t cfg = {0};
        if (esp_wifi_get_config(WIFI_IF_STA, &cfg) == ESP_OK && cfg.sta.ssid[0]) {
            saved.version = 1;
            memcpy(saved.ssid, cfg.sta.ssid, sizeof(saved.ssid));
            memcpy(saved.password, cfg.sta.password, sizeof(saved.password));
            have_saved = memchr(saved.password, 0, sizeof(saved.password)) != NULL;
        }
        memset(&cfg, 0, sizeof(cfg));
    }
}
static void remember_success(void)
{
    if (have_saved && saved_durable && same_network(&saved, &candidate)) return;
    saved = candidate;
    have_saved = true;
    saved_durable = false;
    nvs_handle_t store;
    if (nvs_open("mini_wifi", NVS_READWRITE, &store) == ESP_OK) {
        esp_err_t err = nvs_set_blob(store, "last_good", &saved, sizeof(saved));
        if (err == ESP_OK) err = nvs_commit(store);
        nvs_close(store);
        saved_durable = err == ESP_OK;
    }
    if (!saved_durable) ESP_LOGW("gauge_wifi", "Connected, but saved-network write failed");
}
static void schedule_retry(void)
{
    retry_at_us = 0;
    if (!reconnect_enabled || user_paused || atomic_load(&phone_map_paused)) return;
    /* Unknown credentials get three supplemental tries; known-good networks
     * keep a capped backoff so a temporarily absent hotspot can return later. */
    if (!candidate_verified && retries >= 3) { reconnect_enabled = false; return; }
    unsigned seconds = retries == 0 ? 2 : retries == 1 ? 5 : retries == 2 ? 15 : retries == 3 ? 30 : 60;
    if (retries < 5) retries++;
    retry_at_us = esp_timer_get_time() + (int64_t)seconds * 1000000;
    ESP_LOGI("gauge_wifi", "Automatic reconnect in %u s", seconds);
}
static bool begin_attempt(void)
{
    retry_at_us = 0;
    atomic_store(&failure_reason, 0);
    connect_started_us = esp_timer_get_time();
    atomic_store(&state, WIFI_CONNECTING);
    if (esp_wifi_connect() == ESP_OK) return true;
    atomic_store(&state, WIFI_FAILED);
    schedule_retry();
    return false;
}
static bool select_network(const saved_network *network)
{
    wifi_config_t cfg = {0};
    memcpy(cfg.sta.ssid, network->ssid, sizeof(network->ssid));
    memcpy(cfg.sta.password, network->password, sizeof(network->password));
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
    memset(&cfg, 0, sizeof(cfg));
    if (err != ESP_OK) return false;
    candidate = *network;
    candidate_verified = have_saved && same_network(&candidate, &saved);
    reconnect_enabled = true;
    user_paused = false;
    retries = 0;
    return begin_attempt();
}
static void event_cb(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    xSemaphoreTake(lock, portMAX_DELAY);
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        if (!disconnect_pending && !user_paused && !atomic_load(&phone_map_paused) && atomic_load(&state) == WIFI_CONNECTING) {
            atomic_store(&state, WIFI_ONLINE);
            atomic_store(&failure_reason, 0);
            candidate_verified = true;
            reconnect_enabled = true;
            retries = 0;
            retry_at_us = 0;
            remember_success();
            ESP_LOGI("gauge_wifi", "Wi-Fi online");
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        bool expected = disconnect_pending;
        disconnect_pending = false;
        if (user_paused || atomic_load(&phone_map_paused)) atomic_store(&state, WIFI_IDLE);
        else if (expected || atomic_load(&state) == WIFI_CONNECTING || atomic_load(&state) == WIFI_ONLINE) {
            int reason = data ? ((wifi_event_sta_disconnected_t *)data)->reason : 0;
            if (!expected) atomic_store(&failure_reason, reason);
            ESP_LOGW("gauge_wifi", "Connection ended; reason=%d", reason);
            atomic_store(&state, WIFI_FAILED);
            if (!retry_at_us) schedule_retry();
        }
    }
    xSemaphoreGive(lock);
}
/* Runs independently of the active LVGL page, GPS availability and tile cache.
 * The timer only starts asynchronous driver work; no NVS writes occur here. */
static void recovery_tick(void *arg)
{
    (void)arg;
    if (xSemaphoreTake(lock, 0) != pdTRUE) return;
    if (atomic_load(&phone_map_paused)) { xSemaphoreGive(lock);return; }
    int64_t now = esp_timer_get_time();
    if (disconnect_pending && now - disconnect_started_us >= 5000000) disconnect_pending = false;
    if (!disconnect_pending && atomic_load(&state) == WIFI_CONNECTING && now - connect_started_us >= 30000000) {
        atomic_store(&failure_reason, -1);
        atomic_store(&state, WIFI_FAILED);
        disconnect_pending = true;
        disconnect_started_us = now;
        if (esp_wifi_disconnect() != ESP_OK) disconnect_pending = false;
        schedule_retry();
    } else if (!disconnect_pending && reconnect_enabled && !user_paused && retry_at_us && now >= retry_at_us &&
               (atomic_load(&state) == WIFI_FAILED || atomic_load(&state) == WIFI_IDLE)) {
        begin_attempt();
    }
    xSemaphoreGive(lock);
}
static bool wifi_manager_start(void)
{
    if (started) return true;
    if (attempted) return false;
    attempted = true;
    atomic_store(&state, WIFI_STARTING);
    esp_log_level_set("wifi", ESP_LOG_WARN);
    esp_err_t err = esp_netif_init();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) goto fail;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) goto fail;
    if (!esp_netif_create_default_wifi_sta()) goto fail;
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&config) != ESP_OK) goto fail;
    lock = xSemaphoreCreateMutex();
    if (!lock) goto fail;
    load_saved();
    if (esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK ||
        esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, event_cb, NULL) != ESP_OK ||
        esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, event_cb, NULL) != ESP_OK ||
        esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK || esp_wifi_start() != ESP_OK) goto fail;
    esp_timer_create_args_t timer = {.callback = recovery_tick, .name = "wifi_recover"};
    if (esp_timer_create(&timer, &recovery_timer) != ESP_OK ||
        esp_timer_start_periodic(recovery_timer, 1000000) != ESP_OK) goto fail;
    started = true;
    atomic_store(&state, WIFI_IDLE);
    return true;
fail:
    atomic_store(&state, WIFI_FAILED);
    return false;
}
static void scan_worker(void *arg)
{
    (void)arg;
    wifi_scan_config_t cfg = {0};
    wifi_ap_record_t aps[WIFI_RESULT_LIMIT];
    uint16_t n = WIFI_RESULT_LIMIT;
    esp_err_t err = esp_wifi_scan_start(&cfg, true);
    if (err == ESP_OK) err = esp_wifi_scan_get_ap_records(&n, aps);
    xSemaphoreTake(lock, portMAX_DELAY);
    network_count = 0;
    if (err == ESP_OK) for (int i=0; i<n; i++) {
        if (!aps[i].ssid[0]) continue;
        bool duplicate = false;
        for (int j=0; j<network_count; j++) if (strncmp(networks[j].ssid, (const char *)aps[i].ssid, 32) == 0) duplicate = true;
        if (duplicate) continue;
        wifi_network *item = &networks[network_count++];
        memcpy(item->ssid, aps[i].ssid, 32); item->ssid[32] = 0;
        item->rssi = aps[i].rssi; item->open = aps[i].authmode == WIFI_AUTH_OPEN;
    }
    atomic_store(&state, err == ESP_OK ? WIFI_IDLE : WIFI_FAILED);
    xSemaphoreGive(lock);
    ESP_LOGI("gauge_wifi", "Scan %s; %d networks", err == ESP_OK ? "complete" : "failed", network_count);
    vTaskDelete(NULL);
}
bool wifi_manager_scan(void)
{
    if (!wifi_manager_start()) return false;
    xSemaphoreTake(lock, portMAX_DELAY);
    wifi_status s = atomic_load(&state);
    bool ok = false;
    if (s != WIFI_SCANNING && s != WIFI_CONNECTING && s != WIFI_ONLINE && !disconnect_pending) {
        reconnect_enabled = false; user_paused = true; retry_at_us = 0;
        atomic_store(&state, WIFI_SCANNING);
        ok = xTaskCreate(scan_worker, "wifi_scan", 4096, NULL, 4, NULL) == pdPASS;
        if (!ok) atomic_store(&state, WIFI_FAILED);
    }
    xSemaphoreGive(lock);
    return ok;
}
int wifi_manager_results(wifi_network *out, int capacity)
{
    if (!lock || !out || capacity <= 0) return 0;
    int n = 0;
    if (xSemaphoreTake(lock, pdMS_TO_TICKS(50)) == pdTRUE) {
        n = network_count < capacity ? network_count : capacity;
        memcpy(out, networks, (size_t)n * sizeof(*out));
        xSemaphoreGive(lock);
    }
    return n;
}
bool wifi_manager_connect(const char *ssid, const char *password)
{
    if (!started || !ssid || !password || !ssid[0] || strlen(ssid)>32 || strlen(password)>63) return false;
    xSemaphoreTake(lock, portMAX_DELAY);
    wifi_status s = atomic_load(&state);
    bool ok = false;
    if (s != WIFI_ONLINE && s != WIFI_SCANNING && s != WIFI_CONNECTING && !disconnect_pending) {
        saved_network network = {.version = 1};
        memcpy(network.ssid, ssid, strlen(ssid));
        memcpy(network.password, password, strlen(password));
        ok = select_network(&network);
        memset(&network, 0, sizeof(network));
    }
    xSemaphoreGive(lock);
    return ok;
}
bool wifi_manager_connect_saved(void)
{
    if (!wifi_manager_start()) return false;
    xSemaphoreTake(lock, portMAX_DELAY);
    wifi_status s = atomic_load(&state);
    bool ok = false;
    if (have_saved && s != WIFI_ONLINE && s != WIFI_SCANNING && s != WIFI_CONNECTING && !disconnect_pending)
        ok = select_network(&saved);
    xSemaphoreGive(lock);
    return ok;
}
void wifi_manager_phone_map(bool paused)
{
    if(atomic_exchange(&phone_map_paused,paused)==paused||!started)return;
    xSemaphoreTake(lock,portMAX_DELAY);
    if(paused){
        retry_at_us=0;
        wifi_status s=atomic_load(&state);
        if(s==WIFI_ONLINE||s==WIFI_CONNECTING){
            disconnect_pending=true;disconnect_started_us=esp_timer_get_time();
            if(esp_wifi_disconnect()!=ESP_OK)disconnect_pending=false;
        }
        if(s!=WIFI_SCANNING)atomic_store(&state,WIFI_IDLE);
        ESP_LOGI("gauge_wifi","Phone map: automatic Wi-Fi connection paused; saved network retained");
    }else if(reconnect_enabled&&!user_paused){retry_at_us=esp_timer_get_time()+2000000;}
    xSemaphoreGive(lock);
}
void wifi_manager_disconnect(void)
{
    if (!started) return;
    xSemaphoreTake(lock, portMAX_DELAY);
    reconnect_enabled = false; user_paused = true; retry_at_us = 0;
    wifi_status s = atomic_load(&state);
    if (s == WIFI_ONLINE || s == WIFI_CONNECTING) {
        disconnect_pending = true;
        disconnect_started_us = esp_timer_get_time();
        if (esp_wifi_disconnect() != ESP_OK) disconnect_pending = false;
    }
    if (s != WIFI_SCANNING) atomic_store(&state, WIFI_IDLE);
    xSemaphoreGive(lock);
}
wifi_status wifi_manager_status(void) { return atomic_load(&state); }
int wifi_manager_failure_reason(void) { return atomic_load(&failure_reason); }
