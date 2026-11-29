/*
 * Combined guardian + simulated fridge on one ESP32 DevKit.
 * Either DS18B20 reaching 30 C starts the episode. Guardian sensor readings,
 * fridge simulator state, and recent command events are sent together.
 */
#include <ArduinoJson.h>
#include <math.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_system.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "device_clock.h"
#include "emergency_stream.h"
#include "fridge_sim.h"
#include "guardian_display.h"
#include "guardian_indicators.h"
#include "serial_cmd.h"
#include "temp_sensor.h"

static fridge_state_t g_fridge;
static Preferences g_preferences;
static StaticJsonDocument<2048> g_task_document;
static char g_boot_id[17];
static char g_task_body[384];
static char g_events_json[4096];
static char g_telemetry_body[4800];
static uint32_t g_sequence = 0;
static uint32_t g_last_event_id_sent = 0;
static uint32_t g_last_sensor_poll_ms = 0;
static uint32_t g_last_fridge_step_ms = 0;
static uint32_t g_last_report_ms = 0;
static uint32_t g_cooldown_started_ms = 0;
static uint32_t g_last_wifi_attempt_ms = 0;
static uint32_t g_last_stream_attempt_ms = 0;
static bool g_was_stream_connected = false;
static bool g_has_reported = false;
static bool g_alert_mode = false;
static bool g_cooling_down = false;
static bool g_guardian_sample_valid = false;
static bool g_demo_mode = false;
static uint32_t g_telemetry_report_interval_ms = FRIDGE_REPORT_INTERVAL_MS;
static int8_t g_fridge_threshold_output_state = -1;

static void update_fridge_threshold_output() {
  const bool high = g_fridge.current_temp_c >= TEMP_THRESHOLD_C;
  digitalWrite(FRIDGE_THRESHOLD_OUTPUT_PIN, high ? HIGH : LOW);
  const int8_t state = high ? 1 : 0;
  if (state != g_fridge_threshold_output_state) {
    Serial.printf("[FRIDGE OUTPUT] GPIO%u -> %s (simulated fridge %.2f C; threshold %.2f C).\n",
                  FRIDGE_THRESHOLD_OUTPUT_PIN, high ? "HIGH" : "LOW",
                  g_fridge.current_temp_c, TEMP_THRESHOLD_C);
    g_fridge_threshold_output_state = state;
  }
}

static void connect_wifi_nonblocking() {
  if (WiFi.status() == WL_CONNECTED) return;
  const uint32_t now = millis();
  if (g_last_wifi_attempt_ms == 0 || (uint32_t)(now - g_last_wifi_attempt_ms) >= 10000) {
    g_last_wifi_attempt_ms = now;
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    Serial.println("Reconnecting to Wi-Fi...");
  }
}

static void print_guardian_readings(const float *temps_c, float maximum_c) {
  char timestamp[32];
  if (device_clock_format_local(timestamp, sizeof(timestamp))) {
    Serial.printf("[TEMP SCAN BG=%s] ", timestamp);
  } else {
    Serial.printf("[TEMP SCAN BG=unsynced uptime=%lums] ", (unsigned long)millis());
  }
  for (size_t i = 0; i < TEMP_SENSOR_COUNT; ++i) {
    Serial.printf("Guardian sensor %u: %.2f C%s", (unsigned)(i + 1), temps_c[i],
                  (i + 1 < TEMP_SENSOR_COUNT) ? " | " : " ");
  }
  Serial.printf("max %.2f C; threshold %.2f C; episode %s\n",
                maximum_c, TEMP_THRESHOLD_C, g_alert_mode ? "active" : "idle");
}

static bool send_combined_telemetry(const float *temps_c, float guardian_temp_c) {
  if (WiFi.status() != WL_CONNECTED || !emergency_stream_connected()) return false;

  uint32_t latest_event_id = g_last_event_id_sent;
  serial_cmd_copy_events_json(g_last_event_id_sent, g_events_json, sizeof(g_events_json), &latest_event_id);
  char device_local_time[32];
  if (!device_clock_format_local(device_local_time, sizeof(device_local_time))) device_local_time[0] = '\0';

  size_t used = (size_t)snprintf(g_telemetry_body, sizeof(g_telemetry_body),
      "{\"type\":\"telemetry\",\"data\":{\"guardian_id\":\"%s\",\"fridge_id\":\"%s\",\"boot_id\":\"%s\","
      "\"seq\":%lu,\"device_time\":\"%s\",\"uptime_ms\":%lu,"
      "\"temperature_c\":%.2f,\"sensors_c\":[",
      GUARDIAN_ID, FRIDGE_ID, g_boot_id, (unsigned long)++g_sequence, device_local_time,
      (unsigned long)millis(), guardian_temp_c);
  for (size_t i = 0; i < TEMP_SENSOR_COUNT && used < sizeof(g_telemetry_body); ++i) {
    const int n = snprintf(g_telemetry_body + used, sizeof(g_telemetry_body) - used,
                           "%s%.2f", i ? "," : "", temps_c[i]);
    if (n < 0 || (size_t)n >= sizeof(g_telemetry_body) - used) {
      Serial.println("Combined sensor JSON exceeded its fixed buffer.");
      return false;
    }
    used += (size_t)n;
  }
  const int n = snprintf(g_telemetry_body + used, sizeof(g_telemetry_body) - used,
      "],\"fridge_temperature_c\":%.2f,\"mode\":\"%s\","
      "\"actuators\":{\"cooler\":%s,\"defrost_heater\":%s,\"fan\":%s,"
      "\"door_open\":%s,\"shutdown\":%s},\"events\":%s}}",
      g_fridge.current_temp_c, fridge_mode_name(g_fridge.mode),
      g_fridge.cooler_active ? "true" : "false",
      g_fridge.defrost_active ? "true" : "false",
      g_fridge.fan_active ? "true" : "false",
      g_fridge.door_open ? "true" : "false",
      g_fridge.shutdown_active ? "true" : "false", g_events_json);
  if (n < 0 || (size_t)n >= sizeof(g_telemetry_body) - used) {
    Serial.println("Combined telemetry exceeded its fixed buffer.");
    return false;
  }

  if (emergency_stream_send_json(g_telemetry_body)) {
    g_last_event_id_sent = latest_event_id;
    Serial.printf("Combined report accepted (seq %lu, guardian %.2f C, fridge %.2f C).\n",
                  (unsigned long)g_sequence, guardian_temp_c, g_fridge.current_temp_c);
    return true;
  } else {
    Serial.println("Combined report could not be queued on the WSS connection.");
    return false;
  }
}

static bool send_fridge_only_telemetry() {
  if (WiFi.status() != WL_CONNECTED || !emergency_stream_connected()) return false;

  uint32_t latest_event_id = g_last_event_id_sent;
  serial_cmd_copy_events_json(g_last_event_id_sent, g_events_json, sizeof(g_events_json), &latest_event_id);
  char device_local_time[32];
  if (!device_clock_format_local(device_local_time, sizeof(device_local_time))) device_local_time[0] = '\0';

  const int n = snprintf(g_telemetry_body, sizeof(g_telemetry_body),
      "{\"type\":\"fridge_telemetry\",\"data\":{\"fridge_id\":\"%s\",\"boot_id\":\"%s\","
      "\"seq\":%lu,\"device_time\":\"%s\",\"uptime_ms\":%lu,"
      "\"temperature_c\":%.2f,\"mode\":\"%s\","
      "\"actuators\":{\"cooler\":%s,\"defrost_heater\":%s,\"fan\":%s,"
      "\"door_open\":%s,\"shutdown\":%s},\"events\":%s}}",
      FRIDGE_ID, g_boot_id, (unsigned long)++g_sequence, device_local_time,
      (unsigned long)millis(), g_fridge.current_temp_c, fridge_mode_name(g_fridge.mode),
      g_fridge.cooler_active ? "true" : "false",
      g_fridge.defrost_active ? "true" : "false",
      g_fridge.fan_active ? "true" : "false",
      g_fridge.door_open ? "true" : "false",
      g_fridge.shutdown_active ? "true" : "false", g_events_json);
  if (n < 0 || (size_t)n >= sizeof(g_telemetry_body)) {
    Serial.println("Fridge-only demo telemetry exceeded its fixed buffer.");
    return false;
  }
  if (!emergency_stream_send_json(g_telemetry_body)) return false;
  g_last_event_id_sent = latest_event_id;
  Serial.printf("[DEMO TELEMETRY] Fridge %.2f C (seq %lu).\n",
                g_fridge.current_temp_c, (unsigned long)g_sequence);
  return true;
}

static bool acknowledge_task(const char *task_id, const char *result) {
  const int length = snprintf(g_task_body, sizeof(g_task_body),
      "{\"type\":\"ack\",\"fridge_id\":\"%s\",\"task_id\":\"%s\",\"result\":\"%s\"}",
      FRIDGE_ID, task_id, result);
  if (length < 0 || (size_t)length >= sizeof(g_task_body)) return false;
  if (!emergency_stream_send_json(g_task_body)) {
    Serial.println("Task acknowledgement could not be queued on WSS; it will be redelivered after reconnect.");
    return false;
  }
  return true;
}

static void execute_received_task(JsonObjectConst task) {
  const char *task_id = task["task_id"] | "";
  const char *command_id = task["command_id"] | "";
  const bool executable = task["executable"] | false;
  const uint32_t expires_in_ms = task["expires_in_ms"] | 0;
  if (!task_id[0] || strlen(task_id) >= 32) return;
  if (!g_demo_mode && (!g_guardian_sample_valid || !g_alert_mode || g_cooling_down)) {
    Serial.println("Task skipped because the latest local guardian sample is invalid or below threshold.");
    acknowledge_task(task_id, "rejected");
    return;
  }

  char last_task_id[32] = {0};
  g_preferences.getString("last_task_id", last_task_id, sizeof(last_task_id));
  if (strcmp(last_task_id, task_id) == 0) {
    Serial.printf("Duplicate task %s skipped.\n", task_id);
    acknowledge_task(task_id, "duplicate_skipped");
    return;
  }
  // Persist before running so a lost HTTP acknowledgement cannot run a task twice.
  if (g_preferences.putString("last_task_id", task_id) == 0) {
    Serial.println("Could not persist task ID; refusing execution.");
    acknowledge_task(task_id, "rejected");
    return;
  }
  if (!executable || expires_in_ms == 0 || expires_in_ms > 25000 || !command_id[0]) {
    acknowledge_task(task_id, "rejected");
    return;
  }

  JsonObjectConst parameters = task["parameters"].as<JsonObjectConst>();
  if (parameters.isNull()) {
    acknowledge_task(task_id, "rejected");
    return;
  }
  bool has_target = false;
  float target_c = 0.0f;
  if (parameters.containsKey("target_c")) {
    if (parameters.size() != 1 || !parameters["target_c"].is<float>()) {
      acknowledge_task(task_id, "rejected");
      return;
    }
    target_c = parameters["target_c"].as<float>();
    has_target = true;
  } else if (parameters.size() != 0) {
    acknowledge_task(task_id, "rejected");
    return;
  }

  const bool executed = serial_cmd_execute_remote(command_id, has_target, target_c);
  Serial.printf("Emergency task %s: %s (%s).\n", task_id,
                executed ? "executed" : "rejected", command_id);
  acknowledge_task(task_id, executed ? "executed" : "rejected");
}

static void on_emergency_stream_message(const char *message, size_t length) {
  g_task_document.clear();
  const DeserializationError error = deserializeJson(g_task_document, message, length);
  if (error) {
    Serial.printf("Could not parse WSS message: %s\n", error.c_str());
    return;
  }
  const char *type = g_task_document["type"] | "";
  if (strcmp(type, "task") == 0) {
    JsonObjectConst task = g_task_document["task"].as<JsonObjectConst>();
    if (!task.isNull()) execute_received_task(task);
  } else if (strcmp(type, "connected") == 0) {
    Serial.println("Emergency command stream ready.");
  } else if (strcmp(type, "demo_mode") == 0) {
    g_demo_mode = g_task_document["enabled"] | false;
    g_telemetry_report_interval_ms = g_demo_mode ? FRIDGE_DEMO_REPORT_INTERVAL_MS : FRIDGE_REPORT_INTERVAL_MS;
    g_has_reported = false;
    g_last_report_ms = millis() - g_telemetry_report_interval_ms;
    Serial.printf("[DEMO] %s; fridge telemetry interval %lu ms.\n",
                  g_demo_mode ? "temperature sequence mode on" : "temperature sequence mode off",
                  (unsigned long)g_telemetry_report_interval_ms);
  } else if (strcmp(type, "telemetry_ack") == 0) {
    Serial.printf("Server accepted telemetry: %s (seq %lu).\n",
                  g_task_document["state"] | "unknown",
                  (unsigned long)(g_task_document["accepted_seq"] | 0));
  } else if (strcmp(type, "ack_ack") == 0) {
    Serial.printf("Server acknowledged task %s.\n", g_task_document["task_id"] | "");
  } else if (strcmp(type, "error") == 0) {
    Serial.printf("Emergency stream error: %s\n", g_task_document["error"] | "unknown");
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

static void process_guardian_sample() {
  float temps_c[TEMP_SENSOR_COUNT] = {NAN, NAN};
  const size_t valid_count = temp_sensor_read_available_c(temps_c, TEMP_SENSOR_COUNT);
  if (valid_count < TEMP_SENSOR_COUNT) {
    g_guardian_sample_valid = false;
    guardian_display_show_readings(temps_c, TEMP_SENSOR_COUNT, NAN, TEMP_THRESHOLD_C);
    Serial.printf("Guardian sensor read failed (valid readings %u/%u; devices found %u). "
                  "No new server decision will be requested.\n",
                  (unsigned)valid_count, (unsigned)TEMP_SENSOR_COUNT,
                  (unsigned)temp_sensor_discovered_count());
    const uint32_t now = millis();
    if (g_demo_mode && (!g_has_reported ||
        (uint32_t)(now - g_last_report_ms) >= g_telemetry_report_interval_ms)) {
      if (send_fridge_only_telemetry()) {
        g_last_report_ms = now;
        g_has_reported = true;
      }
    }
    return;
  }
  g_guardian_sample_valid = true;

  float max_temp_c = temps_c[0];
  bool breached = false;
  for (size_t i = 0; i < TEMP_SENSOR_COUNT; ++i) {
    if (temps_c[i] > max_temp_c) max_temp_c = temps_c[i];
    if (temps_c[i] >= TEMP_THRESHOLD_C) breached = true;
  }
  print_guardian_readings(temps_c, max_temp_c);
  guardian_display_show_readings(temps_c, TEMP_SENSOR_COUNT, max_temp_c, TEMP_THRESHOLD_C);
  guardian_indicators_update(max_temp_c);

  const uint32_t now = millis();
  bool send_now = false;
  if (breached) {
    if (!g_alert_mode || g_cooling_down) {
      Serial.println("Guardian breach: starting or resuming the emergency session.");
      send_now = true;
    }
    g_alert_mode = true;
    g_cooling_down = false;
  } else if (g_alert_mode && !g_cooling_down) {
    g_cooling_down = true;
    g_cooldown_started_ms = now;
    Serial.println("Guardian recovered below 30 C; retaining episode for 120 seconds.");
    send_now = true;
  }

  if (g_alert_mode && g_cooling_down &&
      (uint32_t)(now - g_cooldown_started_ms) >= EPISODE_COOLDOWN_MS) {
    g_alert_mode = false;
    g_cooling_down = false;
    g_has_reported = false;
    Serial.println("Recovery window ended; emergency session closed.");
    return;
  }

  if (!g_has_reported || send_now || (uint32_t)(now - g_last_report_ms) >= g_telemetry_report_interval_ms) {
    if (send_combined_telemetry(temps_c, max_temp_c)) {
      g_last_report_ms = now;
      g_has_reported = true;
    }
  }
}

static void maintain_emergency_stream() {
  if (WiFi.status() != WL_CONNECTED) return;
  const uint32_t now = millis();
  if (!emergency_stream_connected() &&
      (g_last_stream_attempt_ms == 0 || (uint32_t)(now - g_last_stream_attempt_ms) >= EMERGENCY_STREAM_RECONNECT_MS)) {
    g_last_stream_attempt_ms = now;
    emergency_stream_connect(TUNNEL_HOST, GUARDIAN_API_KEY);
  }

  const bool connected = emergency_stream_connected();
  if (connected && !g_was_stream_connected) {
    Serial.println("Connected to server command stream; sending a fresh snapshot when alert is active.");
    g_has_reported = false;
  } else if (!connected && g_was_stream_connected) {
    Serial.println("Emergency command stream disconnected; reconnecting in the background.");
  }
  g_was_stream_connected = connected;
  if (connected) emergency_stream_poll(on_emergency_stream_message);
}

void setup() {
  Serial.begin(SERIAL_BAUD_RATE);
  delay(500);
  Serial.println("\nCombined Guardian + Fridge Simulator starting");
  guardian_display_init();
  snprintf(g_boot_id, sizeof(g_boot_id), "%08lx%08lx",
           (unsigned long)esp_random(), (unsigned long)esp_random());

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  // ESP32 time is synchronized over NTP when network access is available.
  // Serial output and payloads retain uptime_ms until the first successful sync.
  configTzTime("EET-2EEST,M3.5.0/3,M10.5.0/4", "pool.ntp.org", "time.cloudflare.com");
  g_last_wifi_attempt_ms = millis();
  Serial.println("Emergency WSS command stream will connect after Wi-Fi is ready.");
  g_preferences.begin("fridge-agent", false);

  temp_sensor_init(TEMP_SENSOR_PIN, TEMP_SENSOR_COUNT);
  guardian_indicators_init();
  Serial.printf("Guardian LEDs: green < %.1f C (GPIO%u), yellow %.1f-<%.1f C (GPIO%u), "
                "red >= %.1f C (GPIO%u); red buzzer GPIO%u for %lu ms.\n",
                GUARDIAN_GREEN_MAX_C, GUARDIAN_LED_GREEN_PIN,
                GUARDIAN_GREEN_MAX_C, GUARDIAN_RED_MIN_C, GUARDIAN_LED_YELLOW_PIN,
                GUARDIAN_RED_MIN_C, GUARDIAN_LED_RED_PIN,
                GUARDIAN_BUZZER_PIN, (unsigned long)GUARDIAN_RED_BUZZER_MS);
  pinMode(FRIDGE_THRESHOLD_OUTPUT_PIN, OUTPUT);
  digitalWrite(FRIDGE_THRESHOLD_OUTPUT_PIN, LOW);
  fridge_init(&g_fridge, FRIDGE_INITIAL_TEMP_C);
  update_fridge_threshold_output();
  fridge_print_status(&g_fridge);
  serial_cmd_init(&g_fridge);
  if (serial_cmd_execute_remote("SET_TEMP", true, FRIDGE_BOOT_TEMP_C)) {
    Serial.printf("Startup simulator command SET_TEMP applied: %.2f C.\n", FRIDGE_BOOT_TEMP_C);
  } else {
    Serial.println("Startup simulator command SET_TEMP failed; keeping initialized temperature.");
  }
  update_fridge_threshold_output();
  fridge_service_set_fan(&g_fridge, true, g_fridge.current_temp_c);
  fridge_print_status(&g_fridge);
  serial_cmd_log_event("FAN_TARGET", "executed", "default startup fan enabled; target held at current temperature");
  Serial.println("Default simulated fridge fan enabled.");

  const uint32_t now = millis();
  g_last_sensor_poll_ms = now - TEMP_POLL_INTERVAL_MS;
  g_last_fridge_step_ms = now;
  g_last_report_ms = now;
}

void loop() {
  serial_cmd_poll();
  update_fridge_threshold_output();
  guardian_indicators_service();
  const uint32_t now = millis();
  if ((uint32_t)(now - g_last_fridge_step_ms) >= FRIDGE_SIM_INTERVAL_MS) {
    g_last_fridge_step_ms = now;
    if (fridge_sim_step(&g_fridge)) {
      update_fridge_threshold_output();
      fridge_print_status(&g_fridge);
    }
  }
  connect_wifi_nonblocking();
  if ((uint32_t)(now - g_last_sensor_poll_ms) >= TEMP_POLL_INTERVAL_MS) {
    g_last_sensor_poll_ms = now;
    process_guardian_sample();
  }
  maintain_emergency_stream();
  delay(10);
}
