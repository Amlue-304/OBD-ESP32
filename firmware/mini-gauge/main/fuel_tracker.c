#include "fuel_tracker.h"
#include <stdatomic.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "clock_sync.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#endif

/* Engine-running threshold and the gaps that still count as continuous. */
#define RUNNING_RPM 300.0
#define MAX_SPEED_GAP_MS 10000
#define MAX_RPM_GAP_MS 15000
#define MAX_MAP_AGE_MS 20000
#define MAX_IAT_AGE_MS 120000
/* Start-stop pauses at lights stay inside one run. */
#define ENGINE_OFF_CLOSE_MS 180000
#define RPM_SILENCE_CLOSE_MS 1800000
/* The sender and the ECU's own damping settle after start. */
#define LEVEL_SETTLE_MS 120000
#define LEVEL_SPACING_MS 10000
#define LEVEL_WINDOW 7
#define LEVEL_MIN_SPAN_MS 60000
#define LEVEL_MAX_SPREAD 6
#define MIN_RUN_MS 60000
#define CHECKPOINT_MS 120000
#define LOG_VERSION 1

/* Nominal speed-density model: 2.0 L, 85 % volumetric efficiency,
 * stoichiometric petrol. The phone learns the real scale (k) per vehicle. */
#define NOMINAL_DISPLACEMENT_M3 0.002
#define NOMINAL_VE 0.85
#define AIR_GAS_CONSTANT 287.05
#define STOICHIOMETRIC_AFR 14.7
#define FUEL_DENSITY_KG_PER_L 0.745

typedef struct {
    uint32_t version, next_seq;
    uint8_t head, count;
    fuel_run_record records[FUEL_LOG_CAPACITY];
} fuel_log;

typedef struct {
    bool open;
    fuel_run_record run;
    double distance_m, model_ml, run_ms, model_ms;
    int64_t last_engine_ms, last_checkpoint_ms;
    int64_t speed_ms, rpm_ms, fuel_ms, accepted_level_ms;
    double speed, rpm;
    bool have_speed, have_rpm;
    uint8_t window[LEVEL_WINDOW];
    int64_t window_ms[LEVEL_WINDOW];
    unsigned window_count, window_next;
} live_run;

static fuel_log history;
static live_run live;
static uint8_t last_level, saved_level;
static bool last_level_valid, saved_level_valid;
static uint32_t selected_seq;
static bool save_log, save_checkpoint, clear_checkpoint;
/* The OBD task and the BLE task share this state; sections are short and never
 * touch flash. On the device a critical section keeps a higher-priority task
 * from spinning against a preempted holder on the same core. */
#ifdef ESP_PLATFORM
static portMUX_TYPE state_lock = portMUX_INITIALIZER_UNLOCKED;
static void lock(void) { taskENTER_CRITICAL(&state_lock); }
static void unlock(void) { taskEXIT_CRITICAL(&state_lock); }
#else
static atomic_flag state_lock = ATOMIC_FLAG_INIT;
static void lock(void) { while (atomic_flag_test_and_set_explicit(&state_lock, memory_order_acquire)) {} }
static void unlock(void) { atomic_flag_clear_explicit(&state_lock, memory_order_release); }
#endif

static uint32_t whole(double value) { return value <= 0 ? 0 : value >= 4294967295.0 ? UINT32_MAX : (uint32_t)(value + 0.5); }
static uint8_t level_byte(double percent)
{
    double raw = percent * 255.0 / 100.0 + 0.5;
    return raw <= 0 ? 0 : raw >= 255 ? 255 : (uint8_t)raw;
}

/* Fuel flow in millilitres per second from the nominal model. */
static double model_ml_per_s(double rpm, double map_kpa, double iat_c)
{
    double air_kg_s = rpm / 120.0 * map_kpa * 1000.0 * NOMINAL_DISPLACEMENT_M3 * NOMINAL_VE /
                      (AIR_GAS_CONSTANT * (iat_c + 273.15));
    return air_kg_s / STOICHIOMETRIC_AFR / FUEL_DENSITY_KG_PER_L * 1000.0;
}

static void fill_totals(fuel_run_record *record)
{
    record->distance_m = whole(live.distance_m);
    record->model_ml = whole(live.model_ml);
    record->run_s = whole(live.run_ms / 1000.0);
    record->model_s = whole(live.model_ms / 1000.0);
}

static void append(fuel_run_record record)
{
    record.seq = history.next_seq++;
    unsigned slot = (history.head + history.count) % FUEL_LOG_CAPACITY;
    history.records[slot] = record;
    if (history.count < FUEL_LOG_CAPACITY) history.count++;
    else history.head = (history.head + 1) % FUEL_LOG_CAPACITY;
    save_log = true;
}

static void open_run(int64_t now_ms, int64_t wall_seconds)
{
    memset(&live.run, 0, sizeof live.run);
    live.open = true;
    live.distance_m = live.model_ml = live.run_ms = live.model_ms = 0;
    live.last_engine_ms = live.last_checkpoint_ms = now_ms;
    live.accepted_level_ms = -1;
    live.window_count = live.window_next = 0;
    live.run.start_unix = wall_seconds > 0 && wall_seconds < 4294967296LL ? (uint32_t)wall_seconds : 0;
    if (last_level_valid) { live.run.prior_level = last_level; live.run.flags |= FUEL_RUN_HAS_PRIOR; }
}

static void close_run(void)
{
    if (!live.open) return;
    live.open = false;
    clear_checkpoint = true;
    if (live.run_ms < MIN_RUN_MS) return;
    fill_totals(&live.run);
    append(live.run);
}

static void steady_level(uint8_t level)
{
    fuel_run_record *run = &live.run;
    if (!(run->flags & FUEL_RUN_HAS_START)) {
        run->level_start = run->level_min = run->level_max = level;
        run->flags |= FUEL_RUN_HAS_START;
        if ((run->flags & FUEL_RUN_HAS_PRIOR) && level >= run->prior_level + FUEL_REFUEL_RISE)
            run->flags |= FUEL_RUN_REFUEL;
    } else {
        if (level < run->level_min) run->level_min = level;
        if (level > run->level_max) run->level_max = level;
        if (level >= run->level_min + FUEL_REFUEL_RISE) run->flags |= FUEL_RUN_RISE;
    }
    run->level_end = level;
    run->flags |= FUEL_RUN_HAS_END;
    last_level = level;
    last_level_valid = true;
}

/* Median of the last readings once they span a minute and agree closely. */
static void add_level(uint8_t level, int64_t sample_ms)
{
    live.window[live.window_next] = level;
    live.window_ms[live.window_next] = sample_ms;
    live.window_next = (live.window_next + 1) % LEVEL_WINDOW;
    if (live.window_count < LEVEL_WINDOW) live.window_count++;
    if (live.window_count < LEVEL_WINDOW) return;
    int64_t oldest = live.window_ms[live.window_next];
    if (sample_ms - oldest < LEVEL_MIN_SPAN_MS) return;
    uint8_t sorted[LEVEL_WINDOW];
    memcpy(sorted, live.window, sizeof sorted);
    for (unsigned i = 1; i < LEVEL_WINDOW; i++)
        for (unsigned j = i; j > 0 && sorted[j - 1] > sorted[j]; j--) {
            uint8_t t = sorted[j]; sorted[j] = sorted[j - 1]; sorted[j - 1] = t;
        }
    if (sorted[LEVEL_WINDOW - 1] - sorted[0] > LEVEL_MAX_SPREAD) return;
    steady_level(sorted[LEVEL_WINDOW / 2]);
}

static void forget_samples(void)
{
    live.have_speed = live.have_rpm = false;
    live.speed_ms = live.rpm_ms = live.fuel_ms = 0;
}

#ifdef ESP_PLATFORM
static fuel_log log_copy;
static void persist(bool runs, bool checkpoint, const fuel_run_record *open_run_copy,
                    bool erase_checkpoint, bool level, uint8_t level_value)
{
    if (!runs && !checkpoint && !erase_checkpoint && !level) return;
    nvs_handle_t handle;
    if (nvs_open("fuel_log", NVS_READWRITE, &handle) != ESP_OK) return;
    esp_err_t rc = ESP_OK;
    if (runs) rc = nvs_set_blob(handle, "runs", &log_copy, sizeof log_copy);
    if (rc == ESP_OK && checkpoint) rc = nvs_set_blob(handle, "open", open_run_copy, sizeof *open_run_copy);
    if (rc == ESP_OK && erase_checkpoint) { esp_err_t e = nvs_erase_key(handle, "open"); if (e != ESP_ERR_NVS_NOT_FOUND) rc = e; }
    if (rc == ESP_OK && level) rc = nvs_set_u8(handle, "level", level_value);
    if (rc == ESP_OK) rc = nvs_commit(handle);
    nvs_close(handle);
    if (rc != ESP_OK) ESP_LOGW("fuel_tracker", "Unable to store fuel log (%d)", (int)rc);
}
#endif

/* Called with the lock held; writes happen after unlocking. */
static void flush(void)
{
    bool runs = save_log, checkpoint = save_checkpoint && live.open, erase = clear_checkpoint && !checkpoint;
    bool level = last_level_valid && (!saved_level_valid ||
        (last_level > saved_level ? last_level - saved_level : saved_level - last_level) >= 2 ||
        (erase && last_level != saved_level));
    fuel_run_record open_copy = live.run;
    uint8_t level_value = last_level;
    save_log = save_checkpoint = clear_checkpoint = false;
    if (level) { saved_level = last_level; saved_level_valid = true; }
#ifdef ESP_PLATFORM
    if (runs) log_copy = history;
    unlock();
    persist(runs, checkpoint, &open_copy, erase, level, level_value);
#else
    (void)runs; (void)checkpoint; (void)erase; (void)open_copy; (void)level_value;
    unlock();
#endif
}

void fuel_tracker_init(void)
{
    bool have_log = false, have_level = false, have_open = false;
    uint8_t level = 0;
    fuel_run_record open_copy = {0};
#ifdef ESP_PLATFORM
    /* Flash reads stay outside the critical section. */
    nvs_handle_t handle;
    if (nvs_open("fuel_log", NVS_READONLY, &handle) == ESP_OK) {
        size_t size = sizeof log_copy;
        have_log = nvs_get_blob(handle, "runs", &log_copy, &size) == ESP_OK && size == sizeof log_copy &&
            log_copy.version == LOG_VERSION && log_copy.count <= FUEL_LOG_CAPACITY &&
            log_copy.head < FUEL_LOG_CAPACITY && log_copy.next_seq > log_copy.count;
        have_level = nvs_get_u8(handle, "level", &level) == ESP_OK;
        size = sizeof open_copy;
        have_open = nvs_get_blob(handle, "open", &open_copy, &size) == ESP_OK && size == sizeof open_copy;
        nvs_close(handle);
    }
#endif
    lock();
    memset(&history, 0, sizeof history);
    memset(&live, 0, sizeof live);
    history.version = LOG_VERSION;
    history.next_seq = 1;
#ifdef ESP_PLATFORM
    if (have_log) history = log_copy;
#else
    (void)have_log;
#endif
    last_level = saved_level = level;
    last_level_valid = saved_level_valid = have_level;
    selected_seq = 0;
    save_log = save_checkpoint = false;
    /* A run interrupted by power loss is closed from its last checkpoint. */
    clear_checkpoint = have_open;
    if (have_open && open_copy.run_s * 1000ULL >= MIN_RUN_MS) {
        open_copy.flags |= FUEL_RUN_RECOVERED;
        append(open_copy);
    }
    flush();
}

void fuel_tracker_observe(const telemetry *values, int64_t now_ms)
{
    int64_t wall = 0;
#ifdef ESP_PLATFORM
    if (!clock_sync_local_seconds(&wall)) wall = 0;
#endif
    fuel_tracker_observe_at(values, now_ms, wall);
}

void fuel_tracker_observe_at(const telemetry *values, int64_t now_ms, int64_t wall_seconds)
{
    if (!values) return;
    lock();
    const metric_sample *speed = &values->samples[METRIC_SPEED];
    const metric_sample *rpm = &values->samples[METRIC_RPM];
    const metric_sample *map = &values->samples[METRIC_MANIFOLD];
    const metric_sample *iat = &values->samples[METRIC_INTAKE_TEMP];
    const metric_sample *fuel = &values->samples[METRIC_FUEL];

    if (rpm->valid && rpm->timestamp_ms > live.rpm_ms) {
        bool running = rpm->value > RUNNING_RPM;
        if (running && !live.open) open_run(rpm->timestamp_ms, wall_seconds);
        int64_t gap = rpm->timestamp_ms - live.rpm_ms;
        if (live.open && live.have_rpm && gap > 0 && gap <= MAX_RPM_GAP_MS && (running || live.rpm > RUNNING_RPM)) {
            live.run_ms += gap;
            if (map->valid && rpm->timestamp_ms - map->timestamp_ms <= MAX_MAP_AGE_MS) {
                double iat_c = iat->valid && rpm->timestamp_ms - iat->timestamp_ms <= MAX_IAT_AGE_MS ? iat->value : 25.0;
                live.model_ml += model_ml_per_s((live.rpm + rpm->value) / 2, map->value, iat_c) * gap / 1000.0;
                live.model_ms += gap;
            }
        }
        live.rpm = rpm->value; live.rpm_ms = rpm->timestamp_ms; live.have_rpm = true;
        if (running) live.last_engine_ms = rpm->timestamp_ms;
    }
    if (speed->valid && speed->timestamp_ms > live.speed_ms) {
        int64_t gap = speed->timestamp_ms - live.speed_ms;
        if (live.open && live.have_speed && gap > 0 && gap <= MAX_SPEED_GAP_MS)
            live.distance_m += (live.speed + speed->value) / 2 / 3.6 * gap / 1000.0;
        live.speed = speed->value; live.speed_ms = speed->timestamp_ms; live.have_speed = true;
    }
    if (fuel->valid && fuel->timestamp_ms > live.fuel_ms) {
        live.fuel_ms = fuel->timestamp_ms;
        if (live.open && live.run_ms >= LEVEL_SETTLE_MS && fuel->value >= 0 && fuel->value <= 100 &&
            (live.accepted_level_ms < 0 || fuel->timestamp_ms - live.accepted_level_ms >= LEVEL_SPACING_MS)) {
            live.accepted_level_ms = fuel->timestamp_ms;
            add_level(level_byte(fuel->value), fuel->timestamp_ms);
        }
    }
    /* Close only when RPM readings say the engine stopped. Pages that poll
     * speed alone (the 0-100 timer) leave RPM silent without ending the run;
     * a lost link closes it, and so does half an hour without any RPM. */
    if (live.open && now_ms - live.last_engine_ms > ENGINE_OFF_CLOSE_MS &&
        (live.rpm_ms > live.last_engine_ms || now_ms - live.rpm_ms > RPM_SILENCE_CLOSE_MS)) close_run();
    if (live.open && now_ms - live.last_checkpoint_ms >= CHECKPOINT_MS) {
        live.last_checkpoint_ms = now_ms;
        fill_totals(&live.run);
        save_checkpoint = true;
    }
    flush();
}

void fuel_tracker_link_lost(int64_t now_ms)
{
    (void)now_ms;
    lock();
    close_run();
    forget_samples();
    flush();
}

bool fuel_tracker_select(const uint8_t *packet, size_t length)
{
    if (!packet || length != 7 || packet[0] != 82 || packet[1] != FUEL_LOG_COMMAND || packet[2] != 1) return false;
    uint32_t seq = packet[3] | (uint32_t)packet[4] << 8 | (uint32_t)packet[5] << 16 | (uint32_t)packet[6] << 24;
    lock(); selected_seq = seq; unlock();
    return true;
}

static uint8_t *put32(uint8_t *p, uint32_t v)
{
    p[0] = v & 255; p[1] = v >> 8 & 255; p[2] = v >> 16 & 255; p[3] = v >> 24; return p + 4;
}

void fuel_tracker_packet(uint8_t out[FUEL_LOG_PACKET_BYTES])
{
    memset(out, 0, FUEL_LOG_PACKET_BYTES);
    lock();
    const fuel_run_record *found = NULL;
    for (unsigned i = 0; i < history.count && !found; i++) {
        const fuel_run_record *r = &history.records[(history.head + i) % FUEL_LOG_CAPACITY];
        if (r->seq >= selected_seq) found = r;
    }
    fuel_run_record record = found ? *found : (fuel_run_record){0};
    uint32_t next_seq = history.next_seq;
    uint8_t stored = history.count, open = live.open;
    unlock();
    out[0] = 82; out[1] = FUEL_LOG_COMMAND; out[2] = 1; out[3] = found != NULL;
    put32(out + 4, next_seq);
    out[8] = stored; out[9] = open;
    if (!found) return;
    uint8_t *p = out + 10;
    p = put32(p, record.seq); p = put32(p, record.start_unix); p = put32(p, record.distance_m);
    p = put32(p, record.model_ml); p = put32(p, record.run_s); p = put32(p, record.model_s);
    *p++ = record.level_start; *p++ = record.level_end; *p++ = record.level_min;
    *p++ = record.level_max; *p++ = record.prior_level; *p++ = record.flags;
}

unsigned fuel_tracker_count(void) { lock(); unsigned n = history.count; unlock(); return n; }
bool fuel_tracker_record(unsigned index, fuel_run_record *out)
{
    lock();
    bool ok = out && index < history.count;
    if (ok) *out = history.records[(history.head + index) % FUEL_LOG_CAPACITY];
    unlock();
    return ok;
}
bool fuel_tracker_run_open(void) { lock(); bool open = live.open; unlock(); return open; }
