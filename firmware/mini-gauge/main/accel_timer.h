#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Standing-start 0-100 km/h timing from OBD vehicle speed (PID 0x0D).
 *
 * Arms by itself once the car has been stopped for half a second, starts on
 * the first movement and stops at 100 km/h, without any key press.
 *
 * Accuracy: OBD speed is whole km/h, sampled a few to ~15 times a second.
 * - Start: a least-squares line through the first three moving readings,
 *   extrapolated back to 0 km/h and bounded by the last stationary reading.
 * - Finish: a least-squares line through the readings from 80 km/h up to the
 *   first one at or above 100, solved for 100 km/h. Fitting several readings
 *   averages out timing jitter and whole-km/h steps.
 * - Readings are taken as 0.25 km/h above the reported whole number, halfway
 *   between ECUs that truncate (true speed ~0.5 above) and ones that round.
 * - Sample times are the midpoint of each request's round trip.
 * A run counts only if no gap between samples exceeded ACCEL_MAX_GAP_MS.
 * No rollout is subtracted; this is a true standing-start time. */
enum {
    ACCEL_TARGET_KMH = 100,
    ACCEL_ARM_MS = 500,          /* stationary this long before arming */
    ACCEL_MAX_GAP_MS = 500,      /* largest sample gap a counted run may have */
    ACCEL_STALL_MS = 1500,       /* no samples this long: data lost */
    ACCEL_TIMEOUT_MS = 30000,    /* slower than this is not a 0-100 run */
    ACCEL_CREEP_MS = 4000,       /* still under ACCEL_CREEP_KMH after this: creeping, not a launch */
    ACCEL_CREEP_KMH = 15,
    ACCEL_LIFT_KMH = 3,          /* this far below the run's best speed: driver lifted */
    ACCEL_MIN_MS = 1500,         /* physically implausible below this */
    ACCEL_FIT_POINTS = 8,        /* readings kept for the finish fit */
    ACCEL_START_POINTS = 3,      /* moving readings used for the start fit */
    ACCEL_FINISH_FROM_KMH = 80,  /* finish fit uses readings from here up */
};

typedef enum { ACCEL_WAITING, ACCEL_READY, ACCEL_RUNNING, ACCEL_DONE, ACCEL_ABORTED } accel_state;
typedef enum { ACCEL_OK, ACCEL_LIFTED, ACCEL_DATA_LOST, ACCEL_TOO_SLOW, ACCEL_COARSE, ACCEL_IMPLAUSIBLE } accel_outcome;
typedef enum { ACCEL_EVENT_NONE, ACCEL_EVENT_ARMED, ACCEL_EVENT_STARTED, ACCEL_EVENT_FINISHED,
               ACCEL_EVENT_ABORTED, ACCEL_EVENT_DISARMED } accel_event;

typedef struct {
    uint32_t elapsed_ms;    /* 0-100 time */
    uint16_t samples;       /* readings during the run */
    uint16_t max_gap_ms;    /* largest gap between readings during the run */
    uint16_t rate_x10;      /* average readings per second x10 */
    accel_outcome outcome;
} accel_result;

typedef struct {
    accel_state state;
    bool has_last;
    double last_kmh;
    int64_t last_t;
    int64_t still_since;    /* first of the current run of zero readings */
    int64_t last_still;     /* newest zero reading */
    /* Run in progress. */
    bool start_known;
    double first_kmh;
    int64_t first_t;
    double start_t;         /* estimated moment of leaving 0 km/h, ms */
    double best_kmh;
    uint16_t samples, max_gap;
    uint8_t start_count, recent_count, recent_next;
    double start_v[ACCEL_START_POINTS];
    int64_t start_tv[ACCEL_START_POINTS];
    double recent_v[ACCEL_FIT_POINTS];
    int64_t recent_t[ACCEL_FIT_POINTS];
    accel_result result;
} accel_timer;

void accel_timer_reset(accel_timer *timer);
/* One speed reading; returns what changed. Readings must arrive in time order. */
accel_event accel_timer_feed(accel_timer *timer, double kmh, int64_t t_ms);
/* Call regularly without readings: notices lost data. */
accel_event accel_timer_tick(accel_timer *timer, int64_t now_ms);
/* While running: time since the estimated start (0 before it is known). */
uint32_t accel_timer_running_ms(const accel_timer *timer, int64_t now_ms);
