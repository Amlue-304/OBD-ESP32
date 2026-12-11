#include "fuel_calibration.h"
#include <stdatomic.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "nvs.h"
#endif

/* R9 v1: [82, 9, 1, enabled, count, raw-byte/percent pairs]. */
typedef struct { uint8_t count, raw[4], percent[4]; } fuel_setting;
static fuel_setting setting;
static bool session_active, curve_bound;
static uint32_t session_generation;
static uint8_t last_raw;
static int64_t last_sample_ms = -1;
static atomic_flag setting_lock = ATOMIC_FLAG_INIT;
static void lock(void) { while (atomic_flag_test_and_set_explicit(&setting_lock, memory_order_acquire)) {} }
static void unlock(void) { atomic_flag_clear_explicit(&setting_lock, memory_order_release); }

static bool valid(const fuel_setting *value)
{
    if (value->count > 4) return false;
    if (value->count == 0) return true;
    unsigned raw = 0, percent = 0;
    for (unsigned i = 0; i < value->count; i++) {
        if (value->raw[i] <= raw || value->percent[i] <= percent || value->percent[i] > 100) return false;
        raw = value->raw[i]; percent = value->percent[i];
    }
    return percent == 100;
}

void fuel_calibration_init(void)
{
    fuel_setting loaded = {0};
#ifdef ESP_PLATFORM
    nvs_handle_t handle;
    if (nvs_open("fuel_cal", NVS_READONLY, &handle) == ESP_OK) {
        size_t size = sizeof loaded;
        if (nvs_get_blob(handle, "anchors", &loaded, &size) != ESP_OK || size != sizeof loaded || !valid(&loaded))
            memset(&loaded, 0, sizeof loaded);
        nvs_close(handle);
    }
#endif
    lock(); setting = loaded; curve_bound = false; unlock();
}

void fuel_calibration_set_session(bool active)
{
    lock();
    if (session_active != active) {
        session_active = active;
        session_generation++;
        curve_bound = false;
        last_sample_ms = -1;
        last_raw = 0;
    }
    unlock();
}

bool fuel_calibration_receive(const uint8_t *packet, size_t length)
{
    if (!packet || length < 5 || packet[0] != 82 || packet[1] != 9 || packet[2] != 1 || packet[3] > 1) return false;
    unsigned count = packet[4];
    if (count > 4 || length != 5 + 2 * count || (packet[3] == 0) != (count == 0)) return false;
    fuel_setting next = { .count = count };
    for (unsigned i = 0; i < count; i++) {
        next.raw[i] = packet[5 + 2 * i];
        next.percent[i] = packet[6 + 2 * i];
    }
    if (!valid(&next)) return false;
    lock();
    uint32_t generation = session_generation;
    unlock();
#ifdef ESP_PLATFORM
    nvs_handle_t handle;
    if (nvs_open("fuel_cal", NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t rc = nvs_set_blob(handle, "anchors", &next, sizeof next);
    if (rc == ESP_OK) rc = nvs_commit(handle);
    nvs_close(handle);
    if (rc != ESP_OK) return false;
#endif
    lock();
    setting = next;
    curve_bound = session_active && generation == session_generation;
    unlock();
    return true;
}

bool fuel_calibration_active(void)
{
    lock(); bool active = curve_bound && setting.count > 0; unlock(); return active;
}

void fuel_calibration_note_sample(double standard_pid_percent, int64_t sampled_ms)
{
    if (standard_pid_percent < 0 || standard_pid_percent > 100 || sampled_ms < 0) return;
    unsigned raw = (unsigned)(standard_pid_percent * 255.0 / 100.0 + 0.5);
    lock();
    if (session_active && sampled_ms > last_sample_ms) { last_raw = raw; last_sample_ms = sampled_ms; }
    unlock();
}

void fuel_calibration_clear_sample(void)
{
    lock(); last_sample_ms = -1; last_raw = 0; unlock();
}

void fuel_calibration_sample_packet(uint8_t out[7], int64_t now_ms)
{
    lock(); uint8_t raw = last_raw; int64_t sample_ms = last_sample_ms; unlock();
    int64_t age_ms = now_ms - sample_ms;
    bool fresh = sample_ms >= 0 && age_ms >= 0 && age_ms <= 300000;
    unsigned age_seconds = fresh ? (unsigned)(age_ms / 1000) : 0;
    out[0] = 82; out[1] = 10; out[2] = 1; out[3] = fresh;
    out[4] = fresh ? raw : 0;
    out[5] = age_seconds & 255; out[6] = age_seconds >> 8;
}

double fuel_calibration_display(double standard_pid_percent)
{
    lock(); fuel_setting value = setting; bool bound = curve_bound; unlock();
    if (!bound || !value.count) return standard_pid_percent;
    double raw = standard_pid_percent * 255.0 / 100.0;
    double start_raw = 0, start_percent = 0;
    for (unsigned i = 0; i < value.count; i++) {
        double end_raw = value.raw[i], end_percent = value.percent[i];
        if (raw <= end_raw) {
            double result = start_percent + (raw - start_raw) * (end_percent - start_percent) / (end_raw - start_raw);
            return result < 0 ? 0 : result > 100 ? 100 : result;
        }
        start_raw = end_raw; start_percent = end_percent;
    }
    return 100;
}
