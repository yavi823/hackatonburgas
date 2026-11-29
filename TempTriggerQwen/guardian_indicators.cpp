#include "guardian_indicators.h"

#include <Arduino.h>

#include "guardian_indicator_config.h"

static bool g_was_red = false;
static bool g_buzzer_active = false;
static uint32_t g_buzzer_started_ms = 0;
static int8_t g_last_band = -1;

static void write_indicator(uint8_t pin, bool on) {
  const bool high = on == GUARDIAN_INDICATORS_ACTIVE_HIGH;
  digitalWrite(pin, high ? HIGH : LOW);
}

void guardian_indicators_init() {
  pinMode(GUARDIAN_LED_GREEN_PIN, OUTPUT);
  pinMode(GUARDIAN_LED_YELLOW_PIN, OUTPUT);
  pinMode(GUARDIAN_LED_RED_PIN, OUTPUT);
  pinMode(GUARDIAN_BUZZER_PIN, OUTPUT);
  write_indicator(GUARDIAN_LED_GREEN_PIN, false);
  write_indicator(GUARDIAN_LED_YELLOW_PIN, false);
  write_indicator(GUARDIAN_LED_RED_PIN, false);
  digitalWrite(GUARDIAN_BUZZER_PIN, LOW);
  g_was_red = false;
  g_buzzer_active = false;
  g_buzzer_started_ms = 0;
  g_last_band = -1;
}

void guardian_indicators_update(float guardian_max_temp_c) {
  const bool red = guardian_max_temp_c >= GUARDIAN_RED_MIN_C;
  const bool yellow = guardian_max_temp_c >= GUARDIAN_GREEN_MAX_C && !red;
  const bool green = guardian_max_temp_c < GUARDIAN_GREEN_MAX_C;
  const int8_t band = red ? 2 : (yellow ? 1 : 0);

  // Exactly one status LED is selected for every valid temperature sample.
  write_indicator(GUARDIAN_LED_GREEN_PIN, green);
  write_indicator(GUARDIAN_LED_YELLOW_PIN, yellow);
  write_indicator(GUARDIAN_LED_RED_PIN, red);

  if (band != g_last_band) {
    const char *name = red ? "RED" : (yellow ? "YELLOW" : "GREEN");
    const uint8_t pin = red ? GUARDIAN_LED_RED_PIN :
                        (yellow ? GUARDIAN_LED_YELLOW_PIN : GUARDIAN_LED_GREEN_PIN);
    Serial.printf("[INDICATOR] %s: guardian max %.2f C; GPIO%u ON, other status LEDs OFF.\n",
                  name, guardian_max_temp_c, pin);
    g_last_band = band;
  }

  if (red && !g_was_red) {
    g_buzzer_started_ms = millis();
    g_buzzer_active = true;
    digitalWrite(GUARDIAN_BUZZER_PIN, HIGH);
    Serial.printf("[INDICATOR] Buzzer started on GPIO%u for %lu ms (red threshold %.2f C).\n",
                  GUARDIAN_BUZZER_PIN,
                  (unsigned long)GUARDIAN_RED_BUZZER_MS,
                  GUARDIAN_RED_MIN_C);
  } else if (!red && g_was_red) {
    Serial.printf("[INDICATOR] RED cleared: guardian max %.2f C; buzzer will not repeat until next red entry.\n",
                  guardian_max_temp_c);
  }
  g_was_red = red;
  guardian_indicators_service();
}

void guardian_indicators_service() {
  if (g_buzzer_active &&
      (uint32_t)(millis() - g_buzzer_started_ms) >= GUARDIAN_RED_BUZZER_MS) {
    digitalWrite(GUARDIAN_BUZZER_PIN, LOW);
    g_buzzer_active = false;
    Serial.println("[INDICATOR] Buzzer pulse complete.");
  }
}
