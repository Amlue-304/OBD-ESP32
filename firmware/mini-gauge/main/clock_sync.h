#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Encrypted phone-map BLE write: 0x52, 0x0e, version, Unix seconds LE,
 * signed UTC offset minutes LE, XOR of the preceding nine bytes. */
#define CLOCK_SYNC_PACKET_BYTES 10
#define CLOCK_SYNC_COMMAND 14

bool clock_sync_receive_at(const uint8_t *packet, size_t length, int64_t uptime_ms);
bool clock_sync_local_seconds_at(int64_t uptime_ms, int64_t *seconds);
bool clock_sync_receive(const uint8_t *packet, size_t length);
bool clock_sync_local_seconds(int64_t *seconds);
