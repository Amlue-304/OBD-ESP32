#pragma once
/* Automatic fuel log, phase P0: collection only, no calibration.
 *
 * Every engine run becomes one record: integrated distance, an uncalibrated
 * speed-density fuel estimate, engine time and the filtered tank level at the
 * start and end. A run whose first steady level sits well above the level left
 * by the previous run is flagged as a refuel. The phone reads records over the
 * phone link and learns the sensor curve and model scale from them (P1/P2).
 *
 * Phone link (encrypted fuel characteristic):
 *   write [82, 11, 1, seq u32 LE]  select the oldest stored record with seq >= this
 *   read  [82, 11, 1, present, next_seq u32 LE, stored, run_open, record (30 bytes)]
 *         (the record bytes are zero when present is 0: the phone is caught up)
 * Record: seq u32, start_unix u32 (local, 0 = clock not synced), distance_m u32,
 *         model_ml u32, run_s u32, model_s u32, level_start, level_end,
 *         level_min, level_max, prior_level (raw PID 2F bytes), flags. */
#include "telemetry.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FUEL_LOG_CAPACITY 32
#define FUEL_LOG_RECORD_BYTES 30
#define FUEL_LOG_PACKET_BYTES (10 + FUEL_LOG_RECORD_BYTES)
#define FUEL_LOG_COMMAND 11

enum {
    FUEL_RUN_HAS_START = 1,   /* level_start holds a steady level */
    FUEL_RUN_HAS_END = 2,     /* level_end holds a steady level */
    FUEL_RUN_HAS_PRIOR = 4,   /* prior_level is the last steady level before this run */
    FUEL_RUN_REFUEL = 8,      /* level_start rose by at least FUEL_REFUEL_RISE over prior_level */
    FUEL_RUN_RISE = 16,       /* level rose by at least FUEL_REFUEL_RISE during the run */
    FUEL_RUN_RECOVERED = 32,  /* closed from a checkpoint after a restart */
};
/* About 7.8 % of the sensor range: well above slosh after filtering. */
#define FUEL_REFUEL_RISE 20

typedef struct {
    uint32_t seq, start_unix, distance_m, model_ml, run_s, model_s;
    uint8_t level_start, level_end, level_min, level_max, prior_level, flags;
} fuel_run_record;

void fuel_tracker_init(void);
/* Feed the latest telemetry after each OBD reply; only new samples count. */
void fuel_tracker_observe(const telemetry *values, int64_t now_ms);
/* Same, with a wall-clock time (local Unix seconds, or <= 0 when unknown). */
void fuel_tracker_observe_at(const telemetry *values, int64_t now_ms, int64_t wall_seconds);
/* The adapter link or OBD session ended: close any open run. */
void fuel_tracker_link_lost(int64_t now_ms);

bool fuel_tracker_select(const uint8_t *packet, size_t length);
void fuel_tracker_packet(uint8_t out[FUEL_LOG_PACKET_BYTES]);

/* Inspection for tests and diagnostics. */
unsigned fuel_tracker_count(void);
bool fuel_tracker_record(unsigned index_from_oldest, fuel_run_record *out);
bool fuel_tracker_run_open(void);
