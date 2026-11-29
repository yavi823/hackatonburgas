#ifndef CONFIG_H
#define CONFIG_H

#include <stddef.h>
#include <stdint.h>

#include "guardian_indicator_config.h"

// Serial monitor baud rate
static const uint32_t SERIAL_BAUD_RATE = 115200;

// Wi-Fi credentials (2.4 GHz network)
static const char WIFI_SSID[] = "Foros Hall ICCB";
static const char WIFI_PASSWORD[] = "11335577";
static const uint32_t WIFI_CONNECT_TIMEOUT_MS = 30000;

// Qwen server configuration
static const char TUNNEL_HOST[] = "incl-saving-tongue-magnitude.trycloudflare.com";  // Current demo tunnel; replace if it is restarted.
static const char GUARDIAN_API_KEY[] = "QwenFridgeDemo-2026!";  // Public demo credential; replace outside demo use.
static const char GUARDIAN_ID[] = "guardian-01";
static const char FRIDGE_ID[] = "fridge-01";  // Simulated fridge running on this board

// DS18B20 temperature sensors (1-Wire bus) & trigger configuration
static const uint8_t TEMP_SENSOR_PIN = 33;          // ESP32 DevKit GPIO 33
static const size_t TEMP_SENSOR_COUNT = 2;          // Two DS18B20 sensors on the bus
static const float TEMP_THRESHOLD_C = GUARDIAN_RED_MIN_C; // Emergency alert when either guardian sensor is >= red threshold.
static const uint8_t FRIDGE_THRESHOLD_OUTPUT_PIN = 27;   // HIGH when simulated fridge temperature is >= threshold.
static const float FRIDGE_BOOT_TEMP_C = 25.0f;      // Default simulated fridge temperature on startup.
static const uint32_t ALERT_REPORT_INTERVAL_MS = 10000;
static const uint32_t EPISODE_COOLDOWN_MS = 120000;
static const uint32_t TEMP_POLL_INTERVAL_MS = 1000; // Poll interval in milliseconds

static const float FRIDGE_INITIAL_TEMP_C = 22.0f;
static const float FRIDGE_AMBIENT_TEMP_C = 32.0f;
static const float FRIDGE_SHUTDOWN_TARGET_C = -6.7f;
static const float FRIDGE_MIN_TEMP_C = -30.0f;
static const float FRIDGE_MAX_TEMP_C = 60.0f;
static const float FRIDGE_COOL_STEP_C = 0.5f;
static const float FRIDGE_HEAT_STEP_C = 0.6f;
static const float FRIDGE_FAN_STEP_C = 0.3f;
static const float FRIDGE_DOOR_STEP_C = 0.4f;
static const float FRIDGE_SHUTDOWN_STEP_C = 0.5f;
static const uint32_t FRIDGE_SIM_INTERVAL_MS = 500;
static const uint32_t FRIDGE_REPORT_INTERVAL_MS = 10000;
static const uint32_t FRIDGE_DEMO_REPORT_INTERVAL_MS = 1000;
static const uint32_t EMERGENCY_STREAM_RECONNECT_MS = 10000;

#endif  // CONFIG_H
