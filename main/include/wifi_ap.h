#pragma once
#include <stdbool.h>
#include <stdint.h>

void wifi_ap_init(void);
void wifi_sta_connect(const char *ssid, const char *pass);
void wifi_sta_forget(void);
void wifi_ntp_sync_now(void);

bool wifi_sta_connected(void);
bool wifi_sta_configured(void);
const char *wifi_sta_get_ssid(void);
const char *wifi_sta_get_ip(void);
int8_t wifi_sta_get_rssi(void);
uint8_t wifi_ap_clients(void);