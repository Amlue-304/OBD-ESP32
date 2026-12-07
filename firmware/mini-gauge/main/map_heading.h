#pragma once
#include "map_fix.h"

typedef struct {
    float accel_g[3];
    float gyro_dps[3];
} map_imu_sample;

typedef struct {
    float up[3], bias_dps, degrees;
    int64_t sampled_ms, anchor_ms, fix_ms;
    uint16_t sequence;
    bool have_up, anchored;
} map_heading;

/* For display only. GPS position, validity and timestamps remain untouched. */
bool map_heading_step(map_heading *state, const map_fix *fix, const map_imu_sample *imu,
                      int64_t now_ms, double *degrees);

#ifdef ESP_PLATFORM
bool map_imu_read(int64_t now_ms, map_imu_sample *out);
void map_imu_stop(void);
#endif
