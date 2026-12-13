#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Pure helpers that recognise BLE ELM327-style adapters. No ESP-IDF types, so
 * the rules run in the host tests. 128-bit UUIDs use BLE wire order (LSB first). */

#define OBD_ADAPTER_NAME_MAX 24

typedef enum {
    OBD_ADAPTER_NONE = 0,
    OBD_ADAPTER_SERVICE,    /* advertises a common BLE serial service only */
    OBD_ADAPTER_NAME,       /* name looks like an OBD adapter (OBD, ELM, V-LINK, Vgate...) */
    OBD_ADAPTER_CX,         /* OBDLink CX: keeps its encrypted connection path */
    OBD_ADAPTER_REMEMBERED, /* the adapter that last reached a working session */
} obd_adapter_rank;

typedef struct {
    obd_adapter_rank rank;
    bool cx;                             /* name says OBDLink CX */
    char name[OBD_ADAPTER_NAME_MAX + 1]; /* printable ASCII only, "" when absent */
} obd_adapter_adv;

/* Classify one advertisement (advertising data followed by scan response). */
void obd_adapter_parse_adv(const uint8_t *data, size_t length, obd_adapter_adv *out);
obd_adapter_rank obd_adapter_rank_name(const char *name, bool *cx);

/* GATT characteristic properties, Bluetooth Core values. */
enum { OBD_PROP_READ = 0x02, OBD_PROP_WRITE_NR = 0x04, OBD_PROP_WRITE = 0x08,
       OBD_PROP_NOTIFY = 0x10, OBD_PROP_INDICATE = 0x20 };

typedef struct {
    uint8_t len;          /* 2, 4 or 16 */
    uint16_t uuid16;      /* valid when len == 2 */
    uint8_t uuid128[16];  /* valid when len == 16, wire order */
} obd_uuid;

typedef struct { uint16_t handle; uint8_t properties; obd_uuid uuid; } obd_gatt_char;
typedef struct { int notify, write; bool write_response, indicate; } obd_gatt_choice;

/* 0 = never a serial port (GAP, GATT, battery...); lower values are tried first. */
int obd_adapter_service_priority(const obd_uuid *service);
/* Pick the notify and write characteristics of one service. */
bool obd_adapter_choose(const obd_uuid *service, const obd_gatt_char *chars, unsigned count, obd_gatt_choice *out);
