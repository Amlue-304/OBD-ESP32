#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void fuel_calibration_init(void);
/* The existing phone curve has no vehicle ID. Apply it only in the session that receives it. */
void fuel_calibration_set_session(bool active);
bool fuel_calibration_receive(const uint8_t *packet, size_t length);
double fuel_calibration_display(double standard_pid_percent);
bool fuel_calibration_active(void);
void fuel_calibration_note_sample(double standard_pid_percent, int64_t sampled_ms);
void fuel_calibration_clear_sample(void);
void fuel_calibration_sample_packet(uint8_t out[7], int64_t now_ms);
