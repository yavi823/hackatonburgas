#include "wifi_manager.h"

#include <Arduino.h>
#include <WiFi.h>

bool wifi_connect(const char *ssid, const char *password, uint32_t timeout_ms) {
  if (ssid == nullptr || password == nullptr) {
    return false;
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);
  Serial.print("Connecting to Wi-Fi");

  const uint32_t started = millis();
  while (WiFi.status() != WL_CONNECTED &&
         (uint32_t)(millis() - started) < timeout_ms) {
    delay(500);
    Serial.print('.');
  }

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("\nWi-Fi connection timed out.");
    return false;
  }

  Serial.printf("\nWi-Fi connected. ESP32 IP: %s\n",
                WiFi.localIP().toString().c_str());
  return true;
}

bool wifi_ensure_connected(const char *ssid, const char *password, uint32_t timeout_ms) {
  if (WiFi.status() == WL_CONNECTED) {
    return true;
  }
  Serial.println("Wi-Fi disconnected; attempting reconnection...");
  return wifi_connect(ssid, password, timeout_ms);
}
