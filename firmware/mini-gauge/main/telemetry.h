#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { METRIC_SPEED, METRIC_RPM, METRIC_COOLANT, METRIC_OIL,
    METRIC_INTAKE_TEMP, METRIC_MANIFOLD, METRIC_BAROMETRIC, METRIC_VOLTAGE,
    METRIC_FUEL, METRIC_BOOST, METRIC_AMBIENT_TEMP, METRIC_MASS_AIR_FLOW,
    METRIC_ENGINE_LOAD, METRIC_THROTTLE_POSITION, METRIC_IGNITION_ADVANCE, METRIC_COUNT } metric_id;
typedef struct { double value; int64_t timestamp_ms; bool valid; } metric_sample;
/* Lowest and highest value seen since the last clear, including derived boost. */
typedef struct { double min, max; bool valid; } metric_extremes;
typedef struct { metric_sample samples[METRIC_COUNT]; metric_extremes extremes[METRIC_COUNT]; } telemetry;
void telemetry_clear(telemetry *data);
void telemetry_clear_extremes(telemetry *data);
/* Store a fresh reading and widen its extremes (boost follows manifold/barometric). */
void telemetry_record(telemetry *data, metric_id id, double value, int64_t now_ms);
bool telemetry_get(const telemetry *data, metric_id id, int64_t now_ms,
                   int64_t max_age_ms, double *out);
bool telemetry_extremes(const telemetry *data, metric_id id, double *min, double *max);
