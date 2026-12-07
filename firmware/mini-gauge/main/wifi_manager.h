#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define WIFI_RESULT_LIMIT 12
typedef enum { WIFI_OFF, WIFI_STARTING, WIFI_IDLE, WIFI_SCANNING, WIFI_CONNECTING, WIFI_ONLINE, WIFI_FAILED } wifi_status;
typedef struct { char ssid[33]; int rssi; bool open; } wifi_network;
bool wifi_manager_scan(void);
int wifi_manager_results(wifi_network *out, int capacity);
bool wifi_manager_connect(const char *ssid, const char *password);
bool wifi_manager_connect_saved(void);
void wifi_manager_disconnect(void);
/* Temporary radio pause while the BLE-only phone map is visible. */
void wifi_manager_phone_map(bool active);
wifi_status wifi_manager_status(void);
int wifi_manager_failure_reason(void);
