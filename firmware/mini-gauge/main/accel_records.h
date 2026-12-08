#pragma once
#include <stdbool.h>
#include <stdint.h>

/* The ten fastest 0-100 km/h runs, fastest first, kept across power cycles. */
enum { ACCEL_RECORD_LIMIT = 10 };
typedef struct {
    uint32_t elapsed_ms;
    uint32_t when;       /* local time, seconds since 1970; 0 when the clock was not set */
    uint16_t rate_x10;   /* speed readings per second x10 during the run */
    uint16_t max_gap_ms;
} accel_record;
typedef struct { uint8_t count; accel_record runs[ACCEL_RECORD_LIMIT]; } accel_records;

void accel_records_load(accel_records *records);
/* Returns the new run's rank (1 = fastest) or 0 when it is not in the top ten. */
unsigned accel_records_insert(accel_records *records, accel_record run);
/* Persist after a change; false when storage failed (the list stays in RAM). */
bool accel_records_save(const accel_records *records);
bool accel_records_clear(accel_records *records);
