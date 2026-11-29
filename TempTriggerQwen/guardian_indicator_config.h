#ifndef GUARDIAN_INDICATOR_CONFIG_H
#define GUARDIAN_INDICATOR_CONFIG_H

#include <stdint.h>

// Guardian status LED bands use the highest of the independent sensor readings.
static const float GUARDIAN_GREEN_MAX_C = 27.5f;  // Green when both sensors are below this.
static const float GUARDIAN_RED_MIN_C = 30.0f;    // Red and buzzer at or above this.

static const uint8_t GUARDIAN_LED_GREEN_PIN = 26;
static const uint8_t GUARDIAN_LED_YELLOW_PIN = 14;
static const uint8_t GUARDIAN_LED_RED_PIN = 13;
// WARNING: GPIO7 is connected to SPI flash on common classic ESP32-WROOM DevKit boards.
// Keep this value only if the exact board/module exposes GPIO7 as a free pin.
static const uint8_t GUARDIAN_BUZZER_PIN = 7;
static const bool GUARDIAN_INDICATORS_ACTIVE_HIGH = true;
static const uint32_t GUARDIAN_RED_BUZZER_MS = 3000;

#endif  // GUARDIAN_INDICATOR_CONFIG_H
