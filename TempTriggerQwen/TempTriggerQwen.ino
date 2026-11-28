/*
 * Temperature-triggered Qwen prompt sender for ESP32 DevKit.
 * Reads two DS18B20 sensors sharing the 1-Wire bus on GPIO 33 and sends
 * SAMPLE_PROMPT once each time BOTH sensors reach >= TEMP_THRESHOLD_C
 * (with hysteresis re-arming).
 */
#include "config.h"
#include "llm_client.h"
#include "temp_sensor.h"
#include "temp_trigger.h"
#include "wifi_manager.h"

static temp_trigger_t g_temp_trigger;
static uint32_t g_last_poll_ms = 0;
static bool g_has_polled = false;
static bool g_llm_ready = false;

static void dispatch_threshold_prompt() {
  if (!wifi_ensure_connected(WIFI_SSID, WIFI_PASSWORD, WIFI_CONNECT_TIMEOUT_MS)) {
    return;
  }
  if (!g_llm_ready) {
    g_llm_ready = llm_client_init(TUNNEL_HOST, SHARE_TOKEN, LLM_MAX_TOKENS);
  }
  if (g_llm_ready) {
    llm_client_send_prompt(SAMPLE_PROMPT);
  }
}

// IMPORTANT: These names assume temp_sensor_read_all_c() returns sensor 1
// first and sensor 2 second. Confirm the ordering in temp_sensor.cpp.
// If the order is reversed, swap the labels below.
static const char *sensor_name(size_t index) {
  switch (index) {
    case 0: return "Defrost Heater";
    case 1: return "Fridge interior";
    default: return "Unknown sensor";
  }
}

static void log_temperatures(const float *temps_c, size_t count, bool armed) {
  for (size_t i = 0; i < count; ++i) {
    Serial.printf("%s: %.2f C\n", sensor_name(i), temps_c[i]);
  }
}

static void process_temperature_reading() {
  float temps_c[TEMP_SENSOR_COUNT] = {0.0f};
  if (!temp_sensor_read_all_c(temps_c, TEMP_SENSOR_COUNT)) {
    Serial.printf("Failed to read all %u DS18B20 sensors on GPIO %u (found: %u). Check wiring and 4.7k pull-up resistor.\n",
                  (unsigned)TEMP_SENSOR_COUNT, TEMP_SENSOR_PIN,
                  (unsigned)temp_sensor_discovered_count());
    return;
  }

  const bool was_armed = temp_trigger_is_armed(&g_temp_trigger);
  const bool fired = temp_trigger_should_fire(&g_temp_trigger, temps_c, TEMP_SENSOR_COUNT);
  const bool is_armed = temp_trigger_is_armed(&g_temp_trigger);

  log_temperatures(temps_c, TEMP_SENSOR_COUNT, is_armed);

  if (!was_armed && is_armed) {
    Serial.println("Temperature cooled below hysteresis; trigger re-armed.");
  }

  if (fired) {
    Serial.println("Both sensors reached temperature threshold. Sending prompt to Qwen...");
    dispatch_threshold_prompt();
  }
}

void setup() {
  Serial.begin(SERIAL_BAUD_RATE);
  delay(500);
  Serial.println("\nTempTriggerQwen starting");

  temp_sensor_init(TEMP_SENSOR_PIN, TEMP_SENSOR_COUNT);
  temp_trigger_init(&g_temp_trigger, TEMP_THRESHOLD_C, TEMP_HYSTERESIS_C);

  if (wifi_connect(WIFI_SSID, WIFI_PASSWORD, WIFI_CONNECT_TIMEOUT_MS)) {
    g_llm_ready = llm_client_init(TUNNEL_HOST, SHARE_TOKEN, LLM_MAX_TOKENS);
  }
}

void loop() {
  const uint32_t now = millis();
  if (g_has_polled && (uint32_t)(now - g_last_poll_ms) < TEMP_POLL_INTERVAL_MS) {
    delay(20);
    return;
  }

  g_has_polled = true;
  g_last_poll_ms = now;
  process_temperature_reading();
}
