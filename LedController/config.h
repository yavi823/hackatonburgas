#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>

// 2.4 GHz Wi-Fi and the currently running Cloudflare tunnel.
static const char WIFI_SSID[] = "YOUR_WIFI_SSID";
static const char WIFI_PASSWORD[] = "YOUR_WIFI_PASSWORD";
static const char TUNNEL_HOST[] = "YOUR_TUNNEL_HOST";
static const char FRIDGE_API_KEY[] = "YOUR_FRIDGE_API_KEY";
static const char FRIDGE_ID[] = "fridge-01";

// Serial monitor baud rate
static const uint32_t SERIAL_BAUD_RATE = 115200;

// 4-LED pin mapping on the second ESP32 DevKit
// Note: GPIO 12 is an ESP32 strapping pin; wire LEDs active-HIGH
// (GPIO -> resistor -> LED -> GND) so IO12 is not pulled HIGH at boot.
static const uint8_t LED_GREEN_PIN = 12;
static const uint8_t LED_YELLOW_PIN = 14;
static const uint8_t LED_RED_PIN = 27;
static const uint8_t LED_BLUE_PIN = 26;  // Fan-state output: HIGH while the simulator fan is on.
static const bool LED_ACTIVE_HIGH = true;

// Thermal indicator thresholds (Celsius)
static const float TEMP_WARN_THRESHOLD_C = 27.5f;  // < 27.5: green, 27.5..30: yellow
static const float TEMP_CRIT_THRESHOLD_C = 30.0f;  // >= 30.0: red

// Fridge simulation parameters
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
static const uint32_t FRIDGE_TASK_POLL_INTERVAL_MS = 2000;

#endif  // CONFIG_H
