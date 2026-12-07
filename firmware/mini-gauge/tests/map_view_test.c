#include "map_view.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define LAT 356812360
#define LON 1397671250
static uint16_t sequence;
static map_fix fix_at(double north_m, double east_m, double heading, double speed_mps, int64_t received, uint16_t age)
{
    double lat = LAT + north_m / 0.011132, lon = LON + east_m / (0.011132 * cos(LAT / 1e7 * M_PI / 180));
    return (map_fix){.latitude_e7 = (int32_t)lround(lat), .longitude_e7 = (int32_t)lround(lon), .valid = true, .version = 2,
        .heading_cdeg = (uint16_t)lround(fmod(heading + 360, 360) * 100), .heading_deg = (uint16_t)lround(fmod(heading + 360, 360)) % 360,
        .speed_cm_s = (uint16_t)lround(speed_mps * 100), .accuracy_cm = 500, .source_age_ms = age,
        .received_ms = received, .sequence = ++sequence};
}
static double north_of(const map_view_pose *p) { return (p->latitude_e7 - LAT) * 0.011132; }
static double east_of(const map_view_pose *p)
{ return (p->longitude_e7 - LON) * 0.011132 * cos(LAT / 1e7 * M_PI / 180); }

static void straight_prediction(void)
{
    map_view v; map_view_reset(&v); map_view_set_lead(&v, 0);
    map_fix f = fix_at(0, 0, 0, 10, 1000, 0);
    assert(map_view_fix(&v, &f));
    map_view_pose p;
    assert(map_view_frame(&v, 1500, &p) && p.valid && p.fresh && p.heading_valid);
    assert(fabs(north_of(&p) - 5) < .05 && fabs(east_of(&p)) < .05);
    /* Phone-side source age counts as elapsed time; no extra renewal. */
    map_view_reset(&v); map_view_set_lead(&v, 0);
    f = fix_at(0, 0, 90, 10, 1000, 400);
    assert(map_view_fix(&v, &f));
    assert(map_view_frame(&v, 1000, &p));
    assert(fabs(east_of(&p) - 4) < .05);
    /* Extrapolation is capped at 1.5 s even with lead. */
    map_view_set_lead(&v, 5000);
    assert(v.lead_ms == MAP_VIEW_LEAD_MAX_MS);
    assert(map_view_frame(&v, 2500, &p) && fabs(east_of(&p) - 15) < .05);
    /* After the fix stops being fresh the pose freezes at the sample. */
    assert(map_view_frame(&v, 1000 + 3000, &p) && p.valid && !p.fresh);
    assert(fabs(east_of(&p)) < .05 && p.turn_rate_dps == 0);
}

static void arc_prediction(void)
{
    map_view v; map_view_reset(&v); map_view_set_lead(&v, 0);
    /* 20 deg/s right turn at 10 m/s, one sample per second. */
    double heading = 0, x = 0, y = 0;
    map_view_pose p;
    for (int i = 0; i < 4; i++) {
        map_fix f = fix_at(y, x, heading, 10, 1000 + i * 1000, 0);
        assert(map_view_fix(&v, &f));
        double h0 = heading * M_PI / 180, h1 = (heading + 20) * M_PI / 180, mid = (h0 + h1) / 2;
        x += sin(mid) * 10; y += cos(mid) * 10; heading += 20;
    }
    assert(map_view_frame(&v, 4000, &p));
    assert(fabs(p.turn_rate_dps - 20) < 1);
    /* Half a second later the target heading has kept turning. */
    assert(map_view_frame(&v, 4500, &p));
    assert(fabs(p.target_heading_deg - 70) < 1.5);
    /* Duplicate or older samples are ignored. */
    map_fix dup = v.fix;
    assert(!map_view_fix(&v, &dup));
    map_fix old = fix_at(0, 0, 0, 10, 500, 0);
    assert(!map_view_fix(&v, &old));
    /* Turn hold expires after 2.5 s without a new sample. */
    assert(map_view_frame(&v, 4000 + 2600, &p) && p.fresh);
    assert(fabs(p.target_heading_deg - 60) < .5);
}

static void correction_fades(void)
{
    map_view v; map_view_reset(&v); map_view_set_lead(&v, 0);
    map_fix f = fix_at(0, 0, 0, 10, 1000, 0);
    map_view_fix(&v, &f);
    /* Predicted 10 m north, actual sample 6 m north: 4 m visual correction. */
    f = fix_at(6, 0, 0, 10, 2000, 0);
    assert(map_view_fix(&v, &f));
    map_view_pose p;
    assert(map_view_frame(&v, 2000, &p) && fabs(north_of(&p) - 10) < .1);
    assert(map_view_frame(&v, 2200, &p) && fabs(north_of(&p) - (8 + 2)) < .1);
    assert(map_view_frame(&v, 2400, &p) && fabs(north_of(&p) - 10) < .1);
    assert(map_view_frame(&v, 2600, &p) && fabs(north_of(&p) - 12) < .1);
    /* Very large jumps are taken immediately. */
    f = fix_at(500, 0, 0, 10, 3000, 0);
    assert(map_view_fix(&v, &f));
    assert(map_view_frame(&v, 3000, &p) && fabs(north_of(&p) - 500) < .1);
}

static void camera_slew(void)
{
    map_view v; map_view_reset(&v); map_view_set_lead(&v, 0);
    map_fix f = fix_at(0, 0, 0, 0, 1000, 0);
    map_view_fix(&v, &f);
    map_view_pose p;
    assert(map_view_frame(&v, 1000, &p) && p.heading_deg == 0);
    f = fix_at(0, 0, 170, 0, 1100, 0);
    map_view_fix(&v, &f);
    float last = 0;
    for (int t = 1150; t <= 1700; t += 50) {
        assert(map_view_frame(&v, t, &p));
        float step = p.heading_deg - last;
        assert(step >= 0 && step <= 3.5f + 1e-3f);
        last = p.heading_deg;
    }
    /* Converges, and wraps through north without spinning the long way. */
    for (int t = 1750; t < 9000; t += 50) map_view_frame(&v, t, &p);
    assert(fabsf(p.heading_deg - 170) < .5f);
    map_view_reset(&v); map_view_set_lead(&v, 0);
    f = fix_at(0, 0, 350, 0, 1000, 0); map_view_fix(&v, &f); map_view_frame(&v, 1000, &p);
    f = fix_at(0, 0, 10, 0, 1100, 0); map_view_fix(&v, &f);
    for (int t = 1150; t < 2500; t += 50) map_view_frame(&v, t, &p);
    assert(fabsf(p.heading_deg - 10) < .5f);
    /* No course ever: north-up, heading not valid. */
    map_view_reset(&v);
    f = fix_at(0, 0, 0, 0, 1000, 0); f.heading_cdeg = UINT16_MAX; map_view_fix(&v, &f);
    assert(map_view_frame(&v, 1000, &p) && !p.heading_valid && p.heading_deg == 0);
}

static void reanchor_is_continuous(void)
{
    map_view v; map_view_reset(&v); map_view_set_lead(&v, 0);
    map_fix f = fix_at(0, 0, 90, 30, 1000, 0);
    map_view_fix(&v, &f);
    map_view_pose before, after;
    f = fix_at(0, 19990, 90, 30, 2000, 0); map_view_fix(&v, &f);
    map_view_frame(&v, 2000, &before);
    f = fix_at(0, 20020, 90, 30, 3000, 0); assert(map_view_fix(&v, &f));
    assert(v.anchor_longitude_e7 != LON);
    map_view_frame(&v, 3000, &after);
    assert(fabs(east_of(&after) - 20020) < 1.0 && fabs(east_of(&before) - 19990) < 1.0);
}

int main(void)
{
    straight_prediction();
    arc_prediction();
    correction_fades();
    camera_slew();
    reanchor_is_continuous();
    puts("map_view tests passed");
    return 0;
}
