#pragma once
#include <stdint.h>
/* One PSRAM bitmap includes a margin for inexpensive scrolling. */
#define MAP_CACHE_PIXELS 640
#define MAP_CACHE_VIEW_FACTOR (MAP_CACHE_PIXELS/466.0)
/* Width across the whole circular screen, not a radius. */
unsigned map_scale_width(unsigned zoom);
double map_scale_span(int32_t latitude_e7,unsigned width_m);
