#pragma once
#include <stdbool.h>

/* Onboard QMI8658 accelerometer on the shared board I2C bus. Only the
 * accelerometer runs, and only while the maze screen is shown. Call from the
 * LVGL task. */
bool tilt_sensor_start(void);   /* probes on first use; false if absent */
void tilt_sensor_stop(void);
/* Gravity in g in the screen frame: x right, y down, z into the screen. */
bool tilt_sensor_read(float *x, float *y, float *z);
