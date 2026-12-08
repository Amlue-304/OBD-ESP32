#include "fuel_tracker.h"
#include <assert.h>
#include <string.h>

static telemetry t;
static int64_t clock_ms = 1000;

static void sample(metric_id id, double value)
{
    t.samples[id].value = value; t.samples[id].timestamp_ms = clock_ms; t.samples[id].valid = true;
}

/* One second of polling: every metric refreshed. Slosh flips every
 * 10 s so the accepted (10 s apart) level samples alternate. */
static void drive(unsigned seconds, double speed, double rpm, double fuel_percent, double slosh)
{
    for (unsigned i = 0; i < seconds; i++) {
        clock_ms += 1000;
        sample(METRIC_SPEED, speed); sample(METRIC_RPM, rpm);
        sample(METRIC_MANIFOLD, 50); sample(METRIC_INTAKE_TEMP, 30);
        sample(METRIC_FUEL, fuel_percent + ((i / 10) % 2 ? slosh : -slosh));
        fuel_tracker_observe_at(&t, clock_ms, 1700000000);
    }
}

static void engine_off(unsigned seconds)
{
    for (unsigned i = 0; i < seconds; i++) {
        clock_ms += 1000;
        sample(METRIC_SPEED, 0); sample(METRIC_RPM, 0);
        fuel_tracker_observe_at(&t, clock_ms, 0);
    }
}

static fuel_run_record last(void)
{
    fuel_run_record r;
    assert(fuel_tracker_record(fuel_tracker_count() - 1, &r));
    return r;
}

static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

int main(void)
{
    memset(&t, 0, sizeof t);
    fuel_tracker_init();
    assert(!fuel_tracker_count() && !fuel_tracker_run_open());

    /* Ten minutes at 60 km/h, 2000 rpm, 50 kPa, 30 °C, tank at half. */
    drive(600, 60, 2000, 50, 1.0);
    assert(fuel_tracker_run_open() && !fuel_tracker_count());
    engine_off(200);
    assert(!fuel_tracker_run_open() && fuel_tracker_count() == 1);
    fuel_run_record r = last();
    assert(r.seq == 1 && r.start_unix == 1700000000);
    assert(r.distance_m > 9950 && r.distance_m < 10000);
    assert(r.run_s >= 598 && r.run_s <= 600 && r.model_s == r.run_s);
    /* 2000 rpm, 50 kPa, 303 K on the nominal 2.0 L model: about 1.48 ml/s. */
    assert(r.model_ml > 850 && r.model_ml < 900);
    assert(r.flags == (FUEL_RUN_HAS_START | FUEL_RUN_HAS_END));
    /* ±1 % slosh (bytes 125/130) stays within the spread limit. */
    assert(r.level_min >= 125 && r.level_max <= 130 && r.level_start >= 125 && r.level_end <= 130);
    uint8_t first_end = r.level_end;

    /* Refuel while parked: the next run starts well above the last level. */
    fuel_tracker_link_lost(clock_ms);
    drive(400, 50, 1800, 90, 0);
    fuel_tracker_link_lost(clock_ms);
    assert(fuel_tracker_count() == 2);
    r = last();
    assert(r.flags & FUEL_RUN_HAS_PRIOR && r.prior_level == first_end);
    assert(r.flags & FUEL_RUN_REFUEL && !(r.flags & FUEL_RUN_RISE) && r.level_start == 230);

    /* No refuel: same level, so no flag. */
    drive(400, 50, 1800, 90, 0);
    fuel_tracker_link_lost(clock_ms);
    r = last();
    assert(r.prior_level == 230 && !(r.flags & FUEL_RUN_REFUEL));

    /* A short engine blip is not a run. */
    drive(40, 0, 900, 90, 0);
    fuel_tracker_link_lost(clock_ms);
    assert(fuel_tracker_count() == 3);

    /* Slosh beyond the spread limit never yields a steady level. */
    drive(400, 80, 2500, 50, 5);
    fuel_tracker_link_lost(clock_ms);
    r = last();
    assert(fuel_tracker_count() == 4 && !(r.flags & (FUEL_RUN_HAS_START | FUEL_RUN_HAS_END)));

    /* Fuel added with the engine running shows as a rise within the run. */
    drive(300, 40, 1500, 30, 0);
    drive(300, 40, 1500, 70, 0);
    fuel_tracker_link_lost(clock_ms);
    r = last();
    assert(r.flags & FUEL_RUN_RISE && r.level_start == 77 && r.level_end == 179);
    assert(r.level_min == 77 && r.level_max == 179);

    /* Engine stops at a light (start-stop) without closing the run. */
    unsigned before = fuel_tracker_count();
    drive(200, 30, 1500, 70, 0);
    engine_off(90);
    drive(200, 30, 1500, 70, 0);
    assert(fuel_tracker_run_open() && fuel_tracker_count() == before);
    fuel_tracker_link_lost(clock_ms);
    r = last();
    assert(r.run_s >= 398 && r.run_s <= 400);

    /* The 0-100 timer polls speed alone: silent RPM keeps the run open and
     * distance still counts, until half an hour passes without RPM. */
    before = fuel_tracker_count();
    drive(200, 30, 1500, 70, 0);
    for (int i = 0; i < 600; i++) {
        clock_ms += 1000; sample(METRIC_SPEED, 36);
        fuel_tracker_observe_at(&t, clock_ms, 0);
    }
    assert(fuel_tracker_run_open() && fuel_tracker_count() == before);
    drive(100, 30, 1500, 70, 0);
    fuel_tracker_link_lost(clock_ms);
    r = last();
    assert(fuel_tracker_count() == before + 1 && r.distance_m > 8000);
    drive(200, 30, 1500, 70, 0);
    for (int i = 0; i < 1900 && fuel_tracker_run_open(); i++) {
        clock_ms += 1000; sample(METRIC_SPEED, 0);
        fuel_tracker_observe_at(&t, clock_ms, 0);
    }
    assert(!fuel_tracker_run_open() && fuel_tracker_count() == before + 2);

    /* The ring keeps the newest runs; seq keeps counting. */
    for (int i = 0; i < 40; i++) { drive(70, 20, 1000, 70, 0); fuel_tracker_link_lost(clock_ms); }
    assert(fuel_tracker_count() == FUEL_LOG_CAPACITY);
    fuel_run_record oldest;
    assert(fuel_tracker_record(0, &oldest) && oldest.seq == 48 - FUEL_LOG_CAPACITY + 1);
    assert(last().seq == 48);

    /* Phone link: select by seq, read back one record, then caught up. */
    uint8_t packet[FUEL_LOG_PACKET_BYTES];
    const uint8_t from_one[] = {82, 11, 1, 1, 0, 0, 0};
    assert(fuel_tracker_select(from_one, sizeof from_one));
    fuel_tracker_packet(packet);
    assert(packet[0] == 82 && packet[1] == 11 && packet[2] == 1 && packet[3] == 1);
    assert(get32(packet + 4) == 49 && packet[8] == FUEL_LOG_CAPACITY && packet[9] == 0);
    assert(get32(packet + 10) == oldest.seq && get32(packet + 18) == oldest.distance_m);
    assert(get32(packet + 22) == oldest.model_ml && get32(packet + 26) == oldest.run_s);
    assert(packet[34] == oldest.level_start && packet[39] == oldest.flags);
    const uint8_t from_48[] = {82, 11, 1, 48, 0, 0, 0};
    assert(fuel_tracker_select(from_48, sizeof from_48));
    fuel_tracker_packet(packet);
    assert(packet[3] == 1 && get32(packet + 10) == 48);
    const uint8_t from_49[] = {82, 11, 1, 49, 0, 0, 0};
    assert(fuel_tracker_select(from_49, sizeof from_49));
    fuel_tracker_packet(packet);
    assert(packet[3] == 0 && get32(packet + 4) == 49 && get32(packet + 10) == 0);
    const uint8_t bad[] = {82, 11, 2, 1, 0, 0, 0};
    assert(!fuel_tracker_select(bad, sizeof bad) && !fuel_tracker_select(from_one, 6));

    /* Without manifold pressure the run is kept but carries no model time. */
    drive(100, 30, 1500, 70, 0);
    t.samples[METRIC_MANIFOLD].valid = false;
    for (int i = 0; i < 100; i++) {
        clock_ms += 1000; sample(METRIC_SPEED, 30); sample(METRIC_RPM, 1500);
        fuel_tracker_observe_at(&t, clock_ms, 0);
    }
    fuel_tracker_link_lost(clock_ms);
    r = last();
    assert(r.run_s >= 198 && r.model_s >= 98 && r.model_s <= 120);
    return 0;
}
