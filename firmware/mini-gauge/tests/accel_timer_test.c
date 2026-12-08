#include "accel_timer.h"
#include "accel_records.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* Simulated launch: stopped until launch_ms, then speed follows a smooth
 * curve (strong pull that fades, like a real car) reaching 100 km/h at
 * launch_ms + true_ms. Readings come every period_ms +- jitter_ms, as whole
 * km/h (truncated or rounded, as ECUs differ). */
static double curve_kmh(double since_ms, double true_ms)
{
    if (since_ms <= 0) return 0;
    /* v = V(1 - e^(-t/tau)), tau chosen so v(true_ms) = 100 with V = 180. */
    double tau = -true_ms / log(1 - 100.0 / 180.0);
    return 180 * (1 - exp(-since_ms / tau));
}
static int64_t simulate(accel_timer *t, int64_t from, int64_t launch, double true_ms, unsigned period,
                        unsigned jitter, bool truncate, accel_event *last, unsigned stop_after_ms)
{
    int64_t now = from;
    srand(7);
    while (now < launch + (int64_t)stop_after_ms) {
        double v = curve_kmh((double)(now - launch), true_ms);
        double reported = truncate ? floor(v) : floor(v + 0.5);
        accel_event e = accel_timer_feed(t, reported, now);
        if (e != ACCEL_EVENT_NONE) *last = e;
        if (e == ACCEL_EVENT_FINISHED || e == ACCEL_EVENT_ABORTED) return now;
        now += period + (jitter ? (int64_t)(rand() % (2 * jitter + 1)) - (int64_t)jitter : 0);
    }
    return now;
}
static void check_accuracy(unsigned period, unsigned jitter, bool truncate, double true_ms, double tolerance_ms)
{
    accel_timer t; accel_timer_reset(&t);
    accel_event last = ACCEL_EVENT_NONE;
    /* Launch falls between two readings, at an arbitrary offset. */
    simulate(&t, 1000, 3037, true_ms, period, jitter, truncate, &last, (unsigned)true_ms + 3000);
    assert(last == ACCEL_EVENT_FINISHED && t.state == ACCEL_DONE && t.result.outcome == ACCEL_OK);
    double error = (double)t.result.elapsed_ms - true_ms;
    printf("  %3u ms readings (+-%u, %s): %.3f s for %.3f s, error %+.0f ms, %.1f Hz\n", period, jitter,
           truncate ? "truncated" : "rounded", t.result.elapsed_ms / 1000.0, true_ms / 1000.0, error,
           t.result.rate_x10 / 10.0);
    assert(fabs(error) <= tolerance_ms);
}
int main(void)
{
    /* Accuracy across adapter speeds; CAN adapters give 70-120 ms per reading. */
    check_accuracy(70, 15, true, 6800, 60);
    check_accuracy(70, 15, false, 6800, 60);
    check_accuracy(100, 25, true, 4200, 70);
    /* A slow car gains only ~7 km/h per second near 100, so the unknown
     * rounding (+-0.25 km/h) alone is worth ~+-37 ms at each end. */
    check_accuracy(120, 30, false, 9500, 120);
    check_accuracy(200, 0, true, 6800, 120);  /* K-line pace */

    accel_timer t; accel_event e;
    /* Arms only after half a second stopped. */
    accel_timer_reset(&t);
    assert(accel_timer_feed(&t, 0, 0) == ACCEL_EVENT_NONE && t.state == ACCEL_WAITING);
    assert(accel_timer_feed(&t, 0, 400) == ACCEL_EVENT_NONE);
    assert(accel_timer_feed(&t, 0, 500) == ACCEL_EVENT_ARMED && t.state == ACCEL_READY);
    assert(accel_timer_feed(&t, 2, 600) == ACCEL_EVENT_STARTED && t.state == ACCEL_RUNNING);
    assert(accel_timer_running_ms(&t, 700) > 0);
    /* Stopping again re-arms without a result. */
    assert(accel_timer_feed(&t, 0, 700) == ACCEL_EVENT_ARMED && t.state == ACCEL_READY);
    /* Lifting off before 100 cancels the run. */
    accel_timer_feed(&t, 10, 800);accel_timer_feed(&t, 40, 1800);accel_timer_feed(&t, 60, 2800);
    e = accel_timer_feed(&t, 56, 2900);
    assert(e == ACCEL_EVENT_ABORTED && t.result.outcome == ACCEL_LIFTED && t.state == ACCEL_ABORTED);
    /* Small wobble within ACCEL_LIFT_KMH is not a lift. */
    accel_timer_reset(&t);accel_timer_feed(&t, 0, 0);accel_timer_feed(&t, 0, 600);
    accel_timer_feed(&t, 5, 700);accel_timer_feed(&t, 50, 2700);
    assert(accel_timer_feed(&t, 48, 2800) == ACCEL_EVENT_NONE && t.state == ACCEL_RUNNING);
    /* Lost data mid-run: the tick reports it. */
    assert(accel_timer_tick(&t, 4000) == ACCEL_EVENT_NONE);
    assert(accel_timer_tick(&t, 4400) == ACCEL_EVENT_ABORTED && t.result.outcome == ACCEL_DATA_LOST);
    /* A gap above ACCEL_MAX_GAP_MS makes the time too coarse to count. */
    accel_timer_reset(&t);accel_timer_feed(&t, 0, 0);accel_timer_feed(&t, 0, 600);
    accel_timer_feed(&t, 5, 700);accel_timer_feed(&t, 20, 1300);accel_timer_feed(&t, 60, 3300);
    accel_timer_feed(&t, 90, 4000);accel_timer_feed(&t, 99, 4600);
    e = accel_timer_feed(&t, 101, 4700);
    assert(e == ACCEL_EVENT_ABORTED && t.result.outcome == ACCEL_COARSE && t.result.elapsed_ms > 0);
    /* Creeping in traffic quietly disarms. */
    accel_timer_reset(&t);accel_timer_feed(&t, 0, 0);accel_timer_feed(&t, 0, 600);
    accel_timer_feed(&t, 3, 700);
    for (int64_t ms = 800; ms < 4600; ms += 100) assert(accel_timer_feed(&t, 6, ms) == ACCEL_EVENT_NONE);
    assert(accel_timer_feed(&t, 6, 4800) == ACCEL_EVENT_DISARMED && t.state == ACCEL_WAITING);
    /* Ready with no data goes back to waiting; stale readings never start a run. */
    accel_timer_reset(&t);accel_timer_feed(&t, 0, 0);accel_timer_feed(&t, 0, 600);
    assert(accel_timer_tick(&t, 2200) == ACCEL_EVENT_DISARMED && t.state == ACCEL_WAITING);
    assert(accel_timer_feed(&t, 5, 2300) == ACCEL_EVENT_NONE && t.state == ACCEL_WAITING);
    /* Out-of-order readings are ignored. */
    assert(accel_timer_feed(&t, 0, 2200) == ACCEL_EVENT_NONE && t.last_t == 2300);
    /* After a result it re-arms at the next stop. */
    accel_timer_reset(&t);e = ACCEL_EVENT_NONE;
    int64_t end = simulate(&t, 0, 1000, 7000, 80, 0, true, &e, 10000);
    assert(e == ACCEL_EVENT_FINISHED);
    assert(accel_timer_feed(&t, 120, end + 100) == ACCEL_EVENT_NONE && t.state == ACCEL_DONE);
    assert(accel_timer_feed(&t, 0, end + 9000) == ACCEL_EVENT_NONE);
    assert(accel_timer_feed(&t, 0, end + 9500) == ACCEL_EVENT_ARMED);
    puts("0-100 timer: accuracy, arming, lift, creep, data loss and coarse runs passed");

    /* Top ten: sorted, ties below earlier runs, slower runs dropped once full. */
    accel_records r = {0};
    assert(accel_records_insert(&r, (accel_record){.elapsed_ms = 7000}) == 1);
    assert(accel_records_insert(&r, (accel_record){.elapsed_ms = 6500}) == 1);
    assert(accel_records_insert(&r, (accel_record){.elapsed_ms = 7000, .when = 5}) == 3);
    assert(r.count == 3 && r.runs[0].elapsed_ms == 6500 && r.runs[2].when == 5);
    for (unsigned i = 0; i < 7; i++) accel_records_insert(&r, (accel_record){.elapsed_ms = 8000 + i});
    assert(r.count == 10 && r.runs[9].elapsed_ms == 8006);
    assert(accel_records_insert(&r, (accel_record){.elapsed_ms = 9000}) == 0 && r.count == 10);
    assert(accel_records_insert(&r, (accel_record){.elapsed_ms = 8006}) == 0);
    assert(accel_records_insert(&r, (accel_record){.elapsed_ms = 6000}) == 1);
    assert(r.count == 10 && r.runs[0].elapsed_ms == 6000 && r.runs[9].elapsed_ms == 8005);
    assert(accel_records_insert(&r, (accel_record){0}) == 0);
    for (unsigned i = 1; i < r.count; i++) assert(r.runs[i - 1].elapsed_ms <= r.runs[i].elapsed_ms);
    assert(accel_records_clear(&r) && r.count == 0);
    puts("0-100 records: top ten ordering passed");
    return 0;
}
