#ifndef CONFIG_H
#define CONFIG_H

#include <stddef.h>
#include <stdint.h>

// Serial monitor baud rate
static const uint32_t SERIAL_BAUD_RATE = 115200;

// Wi-Fi credentials (2.4 GHz network)
static const char WIFI_SSID[] = "Foros Hall ICCB";
static const char WIFI_PASSWORD[] = "11335577";
static const uint32_t WIFI_CONNECT_TIMEOUT_MS = 30000;

// Qwen server configuration
static const char TUNNEL_HOST[] = "sharp-hazards-chief-together.trycloudflare.com";
static const char SHARE_TOKEN[] = "4x17J50474C5_bDTv_xD5w";
static const char SAMPLE_PROMPT[] = "Reply with exactly: Arduino sample request succeeded.";
static const unsigned int LLM_MAX_TOKENS = 96;

// DS18B20 temperature sensors (1-Wire bus) & trigger configuration
static const uint8_t TEMP_SENSOR_PIN = 33;          // ESP32 DevKit GPIO 33
static const size_t TEMP_SENSOR_COUNT = 2;          // Two DS18B20 sensors on the bus
static const float TEMP_THRESHOLD_C = 30.0f;        // Trigger when BOTH >= 30.0 C
static const float TEMP_HYSTERESIS_C = 1.0f;        // Re-arm when either <= 29.0 C
static const uint32_t TEMP_POLL_INTERVAL_MS = 1000; // Poll interval in milliseconds

#endif  // CONFIG_H
