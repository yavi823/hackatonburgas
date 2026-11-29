#ifndef GUARDIAN_INDICATOR_CONFIG_H
#define GUARDIAN_INDICATOR_CONFIG_H

#include <stdint.h>

// Guardian status LED bands use the highest of the independent sensor readings.
static const float GUARDIAN_GREEN_MAX_C = 27.5f;  // Green when both sensors are below this.
static const float GUARDIAN_RED_MIN_C = 30.0f;    // Red and buzzer at or above this.

// GPIO34 is input-only on the classic ESP32 Dev Module, so green uses free output GPIO4.
static const uint8_t GUARDIAN_LED_GREEN_PIN = 4;
static const uint8_t GUARDIAN_LED_YELLOW_PIN = 25;
static const uint8_t GUARDIAN_LED_RED_PIN = 26;
// GPIO7 is reserved for SPI flash on the classic ESP32 DevKit; GPIO32 drives the buzzer.
static const uint8_t GUARDIAN_BUZZER_PIN = 32;
static const bool GUARDIAN_INDICATORS_ACTIVE_HIGH = true;
static const uint32_t GUARDIAN_RED_BUZZER_MS = 3000;

#endif  // GUARDIAN_INDICATOR_CONFIG_H
