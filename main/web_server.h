#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DOOM_WIFI_SSID      "ESP32-DOOM"
#define DOOM_WIFI_PASS      ""
#define DOOM_WIFI_CHANNEL   1
#define DOOM_WIFI_MAX_CONN  4

#if __has_include("wifi_secrets.h")
#include "wifi_secrets.h"
#endif

#ifndef DOOM_STA_SSID
#define DOOM_STA_SSID       ""
#endif
#ifndef DOOM_STA_PASS
#define DOOM_STA_PASS       ""
#endif

/**
 * @brief Initialize Wi-Fi AP+STA (SoftAP 192.168.4.1 + STA LAN client),
 *        start esp_http_server with WebSocket /ws endpoint, and launch
 *        the Core 0 30 FPS frame streamer.
 */
esp_err_t web_server_start(void);

/**
 * @brief Return number of currently connected WebSocket CRT viewers.
 */
int web_server_client_count(void);

/**
 * @brief Copy current STA IPv4 address string if connected to router.
 * @return true if STA has a valid IP, false otherwise.
 */
bool web_server_get_sta_ip(char *out_ip, size_t out_len);

#ifdef __cplusplus
}
#endif
