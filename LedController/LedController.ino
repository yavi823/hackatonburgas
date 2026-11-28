/*
 * Simulated fridge microcontroller for the second ESP32 DevKit.
 * LED thresholds:
 *   < 27.5 C            -> green  (IO12)
 *   27.5 C .. < 30.0 C  -> yellow (IO14)
 *   >= 30.0 C           -> red    (IO27)
 *   fan active          -> GPIO26 HIGH
 */
#include <ArduinoJson.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_system.h>
#include <stdio.h>

#include <qwen_client.h>
#include <qwen_esp32_transport.h>

#include "config.h"
#include "fridge_indicators.h"
#include "fridge_sim.h"
#include "led_array.h"
#include "serial_cmd.h"

static const led_descriptor_t LED_DESCRIPTORS[LED_COUNT] = {
  { LED_GREEN_PIN,  "green (IO12)"  },
  { LED_YELLOW_PIN, "yellow (IO14)" },
  { LED_RED_PIN,    "red (IO27)"    },
  { LED_BLUE_PIN,   "fan output (IO26)" }
};

static fridge_state_t g_fridge;
static uint32_t g_last_step_ms = 0;
static uint32_t g_last_report_ms = 0;
static uint32_t g_last_task_poll_ms = 0;
static uint32_t g_last_wifi_attempt_ms = 0;
static uint32_t g_fridge_sequence = 0;
static uint32_t g_last_event_id_sent = 0;
static bool g_client_ready = false;
static qwen_client_t g_qwen;
static Preferences g_preferences;
static char g_boot_id[17];
static char g_http_response[4096];
static char g_task_body[256];
static char g_events_json[4096];
static char g_fridge_report_body[4608];
static StaticJsonDocument<2048> g_task_document;

static void update_simulation_tick() {
  if (fridge_sim_step(&g_fridge)) {
    fridge_indicators_update(&g_fridge, TEMP_WARN_THRESHOLD_C, TEMP_CRIT_THRESHOLD_C);
    fridge_print_status(&g_fridge);
  }
}

static void connect_wifi_nonblocking() {
  if (WiFi.status() == WL_CONNECTED) return;
  const uint32_t now = millis();
  if (g_last_wifi_attempt_ms == 0 || (uint32_t)(now - g_last_wifi_attempt_ms) >= 10000) {
    g_last_wifi_attempt_ms = now;
    Serial.printf("Connecting fridge simulator to Wi-Fi '%s'...\n", WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  }
}

static bool ensure_api_client() {
  if (g_client_ready) return true;
  if (qwen_esp32_setup(&g_qwen, TUNNEL_HOST, FRIDGE_API_KEY) != 0) {
    Serial.println("Fridge API setup failed; check tunnel host and fridge key.");
    return false;
  }
  g_client_ready = true;
  return true;
}

static void send_fridge_report() {
  if (WiFi.status() != WL_CONNECTED || !ensure_api_client()) return;
  uint32_t latest_event_id = g_last_event_id_sent;
  serial_cmd_copy_events_json(g_last_event_id_sent, g_events_json, sizeof(g_events_json), &latest_event_id);
  const int length = snprintf(g_fridge_report_body, sizeof(g_fridge_report_body),
      "{\"fridge_id\":\"%s\",\"boot_id\":\"%s\",\"seq\":%lu,\"temperature_c\":%.2f,\"mode\":\"%s\",\"events\":%s}",
      FRIDGE_ID, g_boot_id, (unsigned long)++g_fridge_sequence,
      g_fridge.current_temp_c, fridge_mode_name(g_fridge.mode), g_events_json);
  if (length < 0 || (size_t)length >= sizeof(g_fridge_report_body)) {
    Serial.println("Fridge telemetry exceeded its fixed buffer; report skipped.");
    return;
  }
  if (qwen_emergency_post_json(&g_qwen, "/api/emergency/fridge-events", g_fridge_report_body,
                               g_http_response, sizeof(g_http_response)) == 0) {
    g_last_event_id_sent = latest_event_id;
    Serial.printf("Fridge event report accepted (seq %lu, temp %.2f C).\n",
                  (unsigned long)g_fridge_sequence, g_fridge.current_temp_c);
  } else {
    Serial.printf("Fridge report failed (HTTP %d): %s\n",
                  qwen_client_last_status(&g_qwen), qwen_client_error(&g_qwen));
  }
}

static bool acknowledge_task(const char *task_id, const char *result) {
  const int length = snprintf(g_task_body, sizeof(g_task_body),
      "{\"fridge_id\":\"%s\",\"task_id\":\"%s\",\"result\":\"%s\"}",
      FRIDGE_ID, task_id, result);
  if (length < 0 || (size_t)length >= sizeof(g_task_body)) return false;
  if (qwen_emergency_post_json(&g_qwen, "/api/emergency/ack", g_task_body,
                               g_http_response, sizeof(g_http_response)) != 0) {
    Serial.printf("Task acknowledgement failed (HTTP %d): %s\n",
                  qwen_client_last_status(&g_qwen), qwen_client_error(&g_qwen));
    return false;
  }
  return true;
}

static bool decode_and_execute_task(JsonObjectConst task) {
  const char *task_id = task["task_id"] | "";
  const char *command_id = task["command_id"] | "";
  const bool executable = task["executable"] | false;
  const uint32_t expires_in_ms = task["expires_in_ms"] | 0;
  if (!task_id[0] || strlen(task_id) >= 32) return false;

  char last_id[32] = {0};
  g_preferences.getString("last_task_id", last_id, sizeof(last_id));
  if (strcmp(last_id, task_id) == 0) {
    Serial.printf("Duplicate task %s ignored; acknowledging prior execution.\n", task_id);
    acknowledge_task(task_id, "duplicate_skipped");
    return false;
  }
  // Write-ahead deduplication: if power fails during execution, a retry won't
  // repeat an actuator command. The server keeps returning this same task
  // until it receives this ESP's acknowledgement.
  if (g_preferences.putString("last_task_id", task_id) == 0) {
    Serial.println("Could not persist task ID; refusing to execute it.");
    acknowledge_task(task_id, "rejected");
    return false;
  }
  if (!executable || expires_in_ms == 0 || expires_in_ms > 25000 || !command_id[0]) {
    Serial.printf("Task %s is invalid or expired; it will not execute.\n", task_id);
    acknowledge_task(task_id, "rejected");
    return false;
  }

  JsonObjectConst parameters = task["parameters"].as<JsonObjectConst>();
  if (parameters.isNull()) {
    acknowledge_task(task_id, "rejected");
    return false;
  }
  bool has_target = false;
  float target_c = 0.0f;
  if (parameters.containsKey("target_c")) {
    if (parameters.size() != 1 || !parameters["target_c"].is<float>()) {
      acknowledge_task(task_id, "rejected");
      return false;
    }
    target_c = parameters["target_c"].as<float>();
    has_target = true;
  } else if (parameters.size() != 0) {
    acknowledge_task(task_id, "rejected");
    return false;
  }

  const bool executed = serial_cmd_execute_remote(command_id, has_target, target_c);
  Serial.printf("Emergency task %s: %s (%s).\n", task_id,
                executed ? "executed" : "rejected", command_id);
  acknowledge_task(task_id, executed ? "executed" : "rejected");
  return executed;
}

static void poll_emergency_task() {
  if (WiFi.status() != WL_CONNECTED || !ensure_api_client()) return;
  char body[96];
  snprintf(body, sizeof(body), "{\"fridge_id\":\"%s\"}", FRIDGE_ID);
  if (qwen_emergency_post_json(&g_qwen, "/api/emergency/next", body,
                               g_http_response, sizeof(g_http_response)) != 0) {
    Serial.printf("Task poll failed (HTTP %d): %s\n",
                  qwen_client_last_status(&g_qwen), qwen_client_error(&g_qwen));
    return;
  }
  g_task_document.clear();
  const DeserializationError error = deserializeJson(g_task_document, g_http_response);
  if (error) {
    Serial.printf("Could not parse task response: %s\n", error.c_str());
    return;
  }
  JsonObjectConst task = g_task_document["task"].as<JsonObjectConst>();
  if (task.isNull()) return;
  decode_and_execute_task(task);
}

void setup() {
  Serial.begin(SERIAL_BAUD_RATE);
  delay(500);
  Serial.println("\nFridge Simulator (LedController) starting");

  snprintf(g_boot_id, sizeof(g_boot_id), "%08lx%08lx",
           (unsigned long)esp_random(), (unsigned long)esp_random());
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  g_last_wifi_attempt_ms = millis();
  g_preferences.begin("fridge-agent", false);

  led_array_init(LED_DESCRIPTORS, LED_COUNT, LED_ACTIVE_HIGH);
  fridge_init(&g_fridge, FRIDGE_INITIAL_TEMP_C);
  fridge_service_set_fan(&g_fridge, true, FRIDGE_INITIAL_TEMP_C);
  fridge_indicators_update(&g_fridge, TEMP_WARN_THRESHOLD_C, TEMP_CRIT_THRESHOLD_C);
  fridge_print_status(&g_fridge);
  serial_cmd_init(&g_fridge);
  serial_cmd_log_event("FAN_TARGET", "executed", "default startup fan enabled; target held at initial temperature");
  Serial.println("Default simulator fan enabled; GPIO26 set HIGH.");

  g_last_step_ms = millis();
}

void loop() {
  serial_cmd_poll();

  const uint32_t now = millis();
  if ((uint32_t)(now - g_last_step_ms) >= FRIDGE_SIM_INTERVAL_MS) {
    g_last_step_ms = now;
    update_simulation_tick();
  }
  connect_wifi_nonblocking();
  if ((uint32_t)(now - g_last_report_ms) >= FRIDGE_REPORT_INTERVAL_MS) {
    g_last_report_ms = now;
    send_fridge_report();
  }
  if ((uint32_t)(now - g_last_task_poll_ms) >= FRIDGE_TASK_POLL_INTERVAL_MS) {
    g_last_task_poll_ms = now;
    poll_emergency_task();
  }
  delay(10);
}
