#pragma once
#include <stdbool.h>

/* Settings override lasts until restart; opening the gauge resumes automatic mode. */
void obd_runtime_user_enable(bool enabled);
