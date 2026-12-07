#include "telemetry.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    telemetry t; double v;
    telemetry_clear(&t);
    assert(!telemetry_get(&t, METRIC_SPEED, 1000, 5000, &v));
    t.samples[METRIC_SPEED] = (metric_sample){0, 1000, true};
    t.samples[METRIC_COOLANT] = (metric_sample){85, 1000, true};
    assert(telemetry_get(&t, METRIC_SPEED, 1000, 100, &v) && v == 0);
    assert(telemetry_get(&t, METRIC_COOLANT, 1100, 100, &v) && v == 85);
    assert(!telemetry_get(&t, METRIC_COOLANT, 1101, 100, &v));
    assert(!telemetry_get(&t, METRIC_COOLANT, 999, 100, &v));
    assert(!telemetry_get(&t, METRIC_COUNT, 1000, 100, &v));
    telemetry_clear(&t);
    assert(!telemetry_get(&t, METRIC_OIL, 1000, 100, &v));
    t.samples[METRIC_MANIFOLD] = (metric_sample){150, 1000, true};
    assert(!telemetry_get(&t, METRIC_BOOST, 1000, 100, &v));
    t.samples[METRIC_BAROMETRIC] = (metric_sample){100, 1000, true};
    assert(telemetry_get(&t, METRIC_BOOST, 1000, 100, &v) && v == 0.5);
    t.samples[METRIC_MANIFOLD].value = 40;
    assert(telemetry_get(&t, METRIC_BOOST, 1000, 100, &v) && v == -0.6);
    t.samples[METRIC_MANIFOLD].value = 100;
    assert(telemetry_get(&t, METRIC_BOOST, 1000, 100, &v) && v == 0);
    assert(!telemetry_get(&t, METRIC_BOOST, 1101, 100, &v));
    t.samples[METRIC_MANIFOLD].timestamp_ms = 1101;
    /* Barometric pressure may be up to a minute old; manifold must be fresh. */
    assert(telemetry_get(&t, METRIC_BOOST, 1101, 100, &v) && v == 0);
    assert(!telemetry_get(&t, METRIC_BOOST, 61001, 100, &v));
    t.samples[METRIC_MANIFOLD].timestamp_ms = 61001;
    assert(!telemetry_get(&t, METRIC_BOOST, 61001, 100, &v));

    /* Extremes widen with each recorded reading; boost follows manifold. */
    double low, high;
    telemetry_clear(&t);
    assert(!telemetry_extremes(&t, METRIC_RPM, &low, &high));
    telemetry_record(&t, METRIC_RPM, 2100, 10);
    telemetry_record(&t, METRIC_RPM, 6400, 20);
    telemetry_record(&t, METRIC_RPM, 900, 30);
    assert(telemetry_extremes(&t, METRIC_RPM, &low, &high) && low == 900 && high == 6400);
    assert(telemetry_get(&t, METRIC_RPM, 30, 0, &v) && v == 900);
    telemetry_record(&t, METRIC_MANIFOLD, 180, 40);
    assert(!telemetry_extremes(&t, METRIC_BOOST, &low, &high));
    telemetry_record(&t, METRIC_BAROMETRIC, 100, 50);
    telemetry_record(&t, METRIC_MANIFOLD, 230, 60);
    telemetry_record(&t, METRIC_MANIFOLD, 120, 70);
    assert(telemetry_extremes(&t, METRIC_BOOST, &low, &high) && high > 1.29 && high < 1.31 && low > 0.19 && low < 0.21);
    telemetry_record(&t, METRIC_BOOST, 9, 80); /* Derived only. */
    assert(telemetry_extremes(&t, METRIC_BOOST, &low, &high) && high < 1.31);
    telemetry_clear_extremes(&t);
    assert(!telemetry_extremes(&t, METRIC_RPM, &low, &high) && telemetry_get(&t, METRIC_RPM, 80, 100, &v));
    puts("Telemetry tests passed");
}
