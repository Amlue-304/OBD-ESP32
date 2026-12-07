#pragma once
/* RGB565 heading-up sampler for brief live and replay turn animations. */
#include <stdint.h>
/* A UI-local RGB565 viewport, inverse sampled from the north-up cache.
 * Heading is clockwise from north, in tenths of a degree; source centre is
 * expressed in cache pixels. Caller owns both non-overlapping buffers. */
void map_camera_render(const uint16_t *source,unsigned width,unsigned height,
    uint16_t *target,unsigned target_width,unsigned target_height,
    int center_x,int center_y,unsigned heading,uint16_t outside);
