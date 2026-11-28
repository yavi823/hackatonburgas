#ifndef CONFIG_H
#define CONFIG_H

#include <stddef.h>
#include <stdint.h>

// Serial monitor baud rate
static const uint32_t SERIAL_BAUD_RATE = 115200;

// Wi-Fi credentials (2.4 GHz network)
static const char WIFI_SSID[] = "Alex S25";
static const char WIFI_PASSWORD[] = "pickleman";
static const uint32_t WIFI_CONNECT_TIMEOUT_MS = 30000;

// Qwen server configuration
static const char TUNNEL_HOST[] = "adapted-reputation-veterans-stereo.trycloudflare.com";  // Current demo tunnel; replace if it is restarted.
static const char GUARDIAN_API_KEY[] = "QwenFridgeDemo-2026!";  // Public demo credential; replace outside demo use.
static const char GUARDIAN_ID[] = "guardian-01";
static const char FRIDGE_ID[] = "fridge-01";  // Simulated fridge running on this board

// DS18B20 temperature sensors (1-Wire bus) & trigger configuration
static const uint8_t TEMP_SENSOR_PIN = 33;          // ESP32 DevKit GPIO 33
static const size_t TEMP_SENSOR_COUNT = 2;          // Two DS18B20 sensors on the bus
static const float TEMP_THRESHOLD_C = 30.0f;        // Alert when ANY independent sensor >= 30.0 C
static const float FRIDGE_BOOT_TEMP_C = 32.0f;      // Applied by the compiled SET_TEMP simulator command at boot.
static const uint32_t ALERT_REPORT_INTERVAL_MS = 10000;
static const uint32_t EPISODE_COOLDOWN_MS = 120000;
static const uint32_t TEMP_POLL_INTERVAL_MS = 1000; // Poll interval in milliseconds

// Fridge simulator indicators run on this same ESP32 as the guardian sensors.
static const uint8_t LED_GREEN_PIN = 12;
static const uint8_t LED_YELLOW_PIN = 14;
static const uint8_t LED_RED_PIN = 27;              // GPIO27 is also the temperature-threshold output.
static const uint8_t LED_BLUE_PIN = 26;              // Fan-state output: HIGH while the simulator fan is on.
static const bool LED_ACTIVE_HIGH = true;
static const float TEMP_WARN_THRESHOLD_C = 27.5f;
static const float TEMP_CRIT_THRESHOLD_C = TEMP_THRESHOLD_C;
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
static const uint32_t EMERGENCY_STREAM_RECONNECT_MS = 10000;

#endif  // CONFIG_H
