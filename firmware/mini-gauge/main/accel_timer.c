#include "accel_timer.h"
#include <string.h>

/* Reported whole km/h -> best estimate of the true speed (see header). */
#define QUANT_OFFSET 0.25

/* Least-squares line v = a + b t through n points (t relative to t0);
 * returns the time where it reaches target, or false when it is flat. */
static bool fit_time(const double *v, const int64_t *t, unsigned n, double target, double *at)
{
    if (n < 2) return false;
    double t0 = (double)t[0], st = 0, sv = 0, stt = 0, stv = 0;
    for (unsigned i = 0; i < n; i++) {
        double x = (double)t[i] - t0, y = v[i] + QUANT_OFFSET;
        st += x; sv += y; stt += x * x; stv += x * y;
    }
    double d = n * stt - st * st;
    if (d <= 0) return false;
    double b = (n * stv - st * sv) / d, a = (sv - b * st) / n;
    if (b <= 1e-9) return false;
    *at = t0 + (target - a) / b;
    return true;
}

void accel_timer_reset(accel_timer *timer)
{
    memset(timer, 0, sizeof(*timer));
    timer->still_since = -1;
}

static accel_event finish(accel_timer *timer, accel_outcome outcome, uint32_t elapsed_ms)
{
    timer->result = (accel_result){
        .elapsed_ms = elapsed_ms, .samples = timer->samples, .max_gap_ms = timer->max_gap, .outcome = outcome,
        .rate_x10 = elapsed_ms ? (uint16_t)((uint32_t)timer->samples * 10000u / elapsed_ms) : 0,
    };
    timer->state = outcome == ACCEL_OK ? ACCEL_DONE : ACCEL_ABORTED;
    timer->still_since = -1;
    return outcome == ACCEL_OK ? ACCEL_EVENT_FINISHED : ACCEL_EVENT_ABORTED;
}

static void rearm(accel_timer *timer, int64_t t)
{
    timer->state = ACCEL_READY;
    timer->still_since = timer->last_still = t;
}

static void remember(accel_timer *timer, double kmh, int64_t t)
{
    timer->recent_v[timer->recent_next] = kmh;
    timer->recent_t[timer->recent_next] = t;
    timer->recent_next = (timer->recent_next + 1) % ACCEL_FIT_POINTS;
    if (timer->recent_count < ACCEL_FIT_POINTS) timer->recent_count++;
    if (timer->start_count < ACCEL_START_POINTS) {
        timer->start_v[timer->start_count] = kmh;
        timer->start_tv[timer->start_count] = t;
        timer->start_count++;
        double start;
        if (fit_time(timer->start_v, timer->start_tv, timer->start_count, 0, &start)) {
            if (start < (double)timer->last_still) start = (double)timer->last_still;
            if (start > (double)timer->first_t) start = (double)timer->first_t;
            timer->start_t = start;
            timer->start_known = true;
        }
    }
}

static accel_event run(accel_timer *timer, double kmh, int64_t t, int64_t gap, bool still)
{
    timer->samples++;
    if (gap > timer->max_gap) timer->max_gap = (uint16_t)(gap > 65535 ? 65535 : gap);
    if (!still) remember(timer, kmh, t);
    if (kmh >= ACCEL_TARGET_KMH) {
        /* Fit the readings from ACCEL_FINISH_FROM_KMH up to this one, oldest first. */
        double v[ACCEL_FIT_POINTS]; int64_t ts[ACCEL_FIT_POINTS]; unsigned n = 0;
        for (unsigned k = 0; k < timer->recent_count; k++) {
            unsigned i = (timer->recent_next + ACCEL_FIT_POINTS - timer->recent_count + k) % ACCEL_FIT_POINTS;
            if (timer->recent_v[i] >= ACCEL_FINISH_FROM_KMH) { v[n] = timer->recent_v[i]; ts[n] = timer->recent_t[i]; n++; }
        }
        double cross;
        if (!fit_time(v, ts, n, ACCEL_TARGET_KMH, &cross))
            cross = (double)timer->last_t +
                (ACCEL_TARGET_KMH - timer->last_kmh) * (double)(t - timer->last_t) / (kmh - timer->last_kmh);
        /* The crossing lies between the last reading below 100 and this one. */
        if (cross < (double)timer->last_t) cross = (double)timer->last_t;
        if (cross > (double)t) cross = (double)t;
        double elapsed = cross - timer->start_t;
        uint32_t ms = elapsed > 0 ? (uint32_t)(elapsed + 0.5) : 0;
        accel_outcome outcome = timer->max_gap > ACCEL_MAX_GAP_MS ? ACCEL_COARSE :
            ms < ACCEL_MIN_MS ? ACCEL_IMPLAUSIBLE : ACCEL_OK;
        return finish(timer, outcome, ms);
    }
    if (still) { rearm(timer, t); return ACCEL_EVENT_ARMED; } /* Rolled and stopped again. */
    if (kmh < timer->best_kmh - ACCEL_LIFT_KMH) return finish(timer, ACCEL_LIFTED, 0);
    if (t - timer->first_t > ACCEL_TIMEOUT_MS) return finish(timer, ACCEL_TOO_SLOW, 0);
    if (timer->best_kmh < ACCEL_CREEP_KMH && kmh < ACCEL_CREEP_KMH && t - timer->first_t > ACCEL_CREEP_MS) {
        timer->state = ACCEL_WAITING; /* Creeping in traffic: not a launch, nothing to report. */
        timer->still_since = -1;
        return ACCEL_EVENT_DISARMED;
    }
    if (kmh > timer->best_kmh) timer->best_kmh = kmh;
    return ACCEL_EVENT_NONE;
}

accel_event accel_timer_feed(accel_timer *timer, double kmh, int64_t t)
{
    if (timer->has_last && t <= timer->last_t) return ACCEL_EVENT_NONE;
    int64_t gap = timer->has_last ? t - timer->last_t : 0;
    bool still = kmh < 0.5;
    accel_event event = ACCEL_EVENT_NONE;
    switch (timer->state) {
    case ACCEL_RUNNING:
        event = run(timer, kmh, t, gap, still);
        break;
    case ACCEL_READY:
        if (gap > ACCEL_STALL_MS) {
            timer->state = ACCEL_WAITING;
            timer->still_since = still ? t : -1;
            event = ACCEL_EVENT_DISARMED;
        } else if (still) {
            timer->last_still = t;
        } else {
            timer->state = ACCEL_RUNNING;
            timer->start_known = false;
            timer->first_kmh = timer->best_kmh = kmh;
            timer->first_t = t;
            timer->start_t = (double)timer->last_still;
            timer->samples = 1;
            timer->max_gap = (uint16_t)(t - timer->last_still);
            timer->start_count = timer->recent_count = timer->recent_next = 0;
            remember(timer, kmh, t);
            event = ACCEL_EVENT_STARTED;
        }
        break;
    default: /* Waiting, or showing the last result: arm after a short stop. */
        if (!still || gap > ACCEL_STALL_MS) timer->still_since = still ? t : -1;
        else if (timer->still_since < 0) timer->still_since = t;
        if (still && t - timer->still_since >= ACCEL_ARM_MS) { rearm(timer, t); event = ACCEL_EVENT_ARMED; }
        break;
    }
    timer->has_last = true;
    timer->last_kmh = kmh;
    timer->last_t = t;
    return event;
}

accel_event accel_timer_tick(accel_timer *timer, int64_t now_ms)
{
    if (!timer->has_last || now_ms - timer->last_t <= ACCEL_STALL_MS) return ACCEL_EVENT_NONE;
    if (timer->state == ACCEL_RUNNING) return finish(timer, ACCEL_DATA_LOST, 0);
    if (timer->state == ACCEL_READY) {
        timer->state = ACCEL_WAITING;
        timer->still_since = -1;
        return ACCEL_EVENT_DISARMED;
    }
    return ACCEL_EVENT_NONE;
}

uint32_t accel_timer_running_ms(const accel_timer *timer, int64_t now_ms)
{
    if (timer->state != ACCEL_RUNNING || (double)now_ms <= timer->start_t) return 0;
    return (uint32_t)((double)now_ms - timer->start_t);
}
