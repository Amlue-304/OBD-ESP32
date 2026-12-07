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
    assert(!telemetry_get(&t, METRIC_BOOST, 1101, 100, &v));
    puts("Telemetry tests passed");
}
