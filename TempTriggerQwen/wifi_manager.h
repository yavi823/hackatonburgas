#ifndef WIFI_MANAGER_H
#define WIFI_MANAGER_H

#include <stdint.h>

/* Connects to the configured Wi-Fi network up to timeout_ms. */
bool wifi_connect(const char *ssid, const char *password, uint32_t timeout_ms);

/* Returns true if connected, attempting to reconnect if disconnected. */
bool wifi_ensure_connected(const char *ssid, const char *password, uint32_t timeout_ms);

#endif  // WIFI_MANAGER_H
