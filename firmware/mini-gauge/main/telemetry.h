#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { METRIC_SPEED, METRIC_RPM, METRIC_COOLANT, METRIC_OIL,
    METRIC_INTAKE_TEMP, METRIC_MANIFOLD, METRIC_BAROMETRIC, METRIC_VOLTAGE,
    METRIC_FUEL, METRIC_BOOST, METRIC_AMBIENT_TEMP, METRIC_COUNT } metric_id;
typedef struct { double value; int64_t timestamp_ms; bool valid; } metric_sample;
typedef struct { metric_sample samples[METRIC_COUNT]; } telemetry;
void telemetry_clear(telemetry *data);
bool telemetry_get(const telemetry *data, metric_id id, int64_t now_ms,
                   int64_t max_age_ms, double *out);
