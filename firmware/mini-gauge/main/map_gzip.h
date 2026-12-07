#pragma once
#include <stddef.h>
#include <stdint.h>
/* One bounded gzip member; CRC, size and complete input are validated. */
uint8_t *map_gzip_decode(const uint8_t *data,size_t length,size_t limit,size_t *out_length);
