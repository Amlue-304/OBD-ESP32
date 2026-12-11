#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#define OBD_RESPONSE_MAX 2048
#define OBD_MAX_ECUS 8

typedef struct { char bytes[OBD_RESPONSE_MAX + 1]; size_t len; bool done; bool error; } obd_response;
void obd_response_reset(obd_response *r);
/* 0 = waiting, 1 = complete, -1 = malformed or oversized */
int obd_response_append(obd_response *r, const uint8_t *bytes, size_t len);
/* Strict CAN 11-bit single-frame replies from ECU 7E8 only. */
bool obd_parse_value(const char *response, uint8_t pid, unsigned *value);
/* Mode 01: speed, rpm, coolant, oil, intake temp, pressures, voltage, fuel. */
bool obd_parse_metric(const char *response, uint8_t pid, double *value);
bool obd_parse_support(const char *response, uint8_t page, uint32_t *mask);

typedef enum {
    OBD_PROTOCOL_AUTO = 0,
    OBD_PROTOCOL_ISO9141 = 3,
    OBD_PROTOCOL_KWP_SLOW = 4,
    OBD_PROTOCOL_KWP_FAST = 5,
    OBD_PROTOCOL_CAN11_500 = 6,
    OBD_PROTOCOL_CAN29_500 = 7,
    OBD_PROTOCOL_UNSUPPORTED = -1
} obd_protocol;

typedef struct { uint32_t source, data; bool conflict; } obd_reply;
bool obd_protocol_is_kline(obd_protocol protocol);
unsigned obd_metric_width(uint8_t pid);
double obd_metric_value(uint8_t pid, uint32_t data);
/* One entry per responder, with conflicting duplicates flagged independently. */
unsigned obd_read_replies(const char *response, obd_protocol protocol, uint8_t pid, unsigned width,
                          obd_reply out[OBD_MAX_ECUS]);
