#include "serial_cmd.h"

#include <Arduino.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "device_clock.h"
#include "fridge_indicators.h"
#include "led_array.h"

static fridge_state_t *g_fridge = nullptr;
static char g_line_buf[64];
static size_t g_line_len = 0;

typedef struct {
  uint32_t id;
  char command_id[40];
  char result[24];
  char detail[128];
  char timestamp_local[32];
  uint32_t uptime_ms;
} command_event_t;

static const size_t EVENT_CAPACITY = 12;
static command_event_t g_events[12];
static size_t g_event_start = 0;
static size_t g_event_count = 0;
static uint32_t g_event_id = 0;

static bool append_json_string(char *out, size_t capacity, size_t *used, const char *value) {
  if (*used + 2 >= capacity) return false;
  out[(*used)++] = '"';
  while (*value) {
    const unsigned char ch = (unsigned char)*value++;
    if (ch == '"' || ch == '\\') {
      if (*used + 2 >= capacity) return false;
      out[(*used)++] = '\\';
      out[(*used)++] = (char)ch;
    } else if (ch < 0x20) {
      if (*used + 6 >= capacity) return false;
      const int n = snprintf(out + *used, capacity - *used, "\\u%04x", ch);
      if (n != 6) return false;
      *used += 6;
    } else {
      if (*used + 1 >= capacity) return false;
      out[(*used)++] = (char)ch;
    }
  }
  if (*used + 1 >= capacity) return false;
  out[(*used)++] = '"';
  out[*used] = '\0';
  return true;
}

void serial_cmd_log_event(const char *command_id, const char *result, const char *detail) {
  if (!command_id || !result || !detail) return;
  size_t index;
  if (g_event_count < EVENT_CAPACITY) {
    index = (g_event_start + g_event_count) % EVENT_CAPACITY;
    ++g_event_count;
  } else {
    index = g_event_start;
    g_event_start = (g_event_start + 1) % EVENT_CAPACITY;
  }
  command_event_t *event = &g_events[index];
  event->id = ++g_event_id;
  snprintf(event->command_id, sizeof(event->command_id), "%s", command_id);
  snprintf(event->result, sizeof(event->result), "%s", result);
  snprintf(event->detail, sizeof(event->detail), "%s", detail);
  event->uptime_ms = millis();
  if (!device_clock_format_local(event->timestamp_local, sizeof(event->timestamp_local))) {
    event->timestamp_local[0] = '\0';
  }

  // Keep fridge actions visually distinct from status and Wi-Fi diagnostics.
  if (event->timestamp_local[0]) {
    Serial.printf("[FRIDGE EVENT #%04lu BG=%s uptime=%lums] %-16s | %-9s | ",
                  (unsigned long)event->id, event->timestamp_local,
                  (unsigned long)event->uptime_ms, event->command_id, event->result);
  } else {
    Serial.printf("[FRIDGE EVENT #%04lu BG=unsynced uptime=%lums] %-16s | %-9s | ",
                  (unsigned long)event->id, (unsigned long)event->uptime_ms,
                  event->command_id, event->result);
  }
  for (const unsigned char *ch = (const unsigned char *)event->detail; *ch; ++ch) {
    Serial.write((*ch >= 0x20 && *ch < 0x7f) ? *ch : '.');
  }
  Serial.println();
}

uint32_t serial_cmd_copy_events_json(uint32_t after_id, char *out, size_t capacity,
                                     uint32_t *latest_id) {
  if (!out || capacity < 3) return after_id;
  size_t used = 0;
  out[used++] = '[';
  out[used] = '\0';
  bool first = true;
  for (size_t i = 0; i < g_event_count; ++i) {
    const command_event_t *event = &g_events[(g_event_start + i) % EVENT_CAPACITY];
    if (event->id <= after_id) continue;
    char item[320];
    size_t item_used = 0;
    int n = snprintf(item, sizeof(item), "{\"event_id\":\"%lu\",\"device_time\":",
                     (unsigned long)event->id);
    if (n < 0 || (size_t)n >= sizeof(item)) break;
    item_used = (size_t)n;
    if (!append_json_string(item, sizeof(item), &item_used, event->timestamp_local) ||
        item_used + 32 >= sizeof(item)) break;
    n = snprintf(item + item_used, sizeof(item) - item_used,
                 ",\"uptime_ms\":%lu,\"command_id\":", (unsigned long)event->uptime_ms);
    if (n < 0 || (size_t)n >= sizeof(item) - item_used) break;
    item_used += (size_t)n;
    if (!append_json_string(item, sizeof(item), &item_used, event->command_id) ||
        item_used + 12 >= sizeof(item)) break;
    n = snprintf(item + item_used, sizeof(item) - item_used, ",\"result\":");
    if (n < 0 || (size_t)n >= sizeof(item) - item_used) break;
    item_used += (size_t)n;
    if (!append_json_string(item, sizeof(item), &item_used, event->result) ||
        item_used + 12 >= sizeof(item)) break;
    n = snprintf(item + item_used, sizeof(item) - item_used, ",\"detail\":");
    if (n < 0 || (size_t)n >= sizeof(item) - item_used) break;
    item_used += (size_t)n;
    if (!append_json_string(item, sizeof(item), &item_used, event->detail) ||
        item_used + 2 >= sizeof(item)) break;
    item[item_used++] = '}';
    item[item_used] = '\0';
    const size_t separator = first ? 0 : 1;
    if (used + separator + item_used + 2 >= capacity) break;
    if (!first) out[used++] = ',';
    memcpy(out + used, item, item_used);
    used += item_used;
    out[used] = '\0';
    first = false;
  }
  if (used + 2 >= capacity) return after_id;
  out[used++] = ']';
  out[used] = '\0';
  if (latest_id) *latest_id = g_event_id;
  return g_event_id;
}

static void print_help() {
  Serial.println("\nFridge Microcontroller Commands:");
  Serial.println("  help              - Show this help");
  Serial.println("  status            - Print fridge state and LED indicators");
  Serial.println("  settemp <temp>    - Set simulated current temperature (-30..60 C)");
  Serial.println("  cool <temp>       - Run coolers toward target temp (e.g. 'cool 4')");
  Serial.println("  defrost <temp>    - Run defrost heater toward target temp (e.g. 'defrost 32')");
  Serial.println("  defrost off       - Stop defrost heater");
  Serial.println("  fan <temp>        - Run circulation fan toward target temp");
  Serial.println("  fan off           - Stop circulation fan");
  Serial.println("  door open         - Open door (drifts toward ambient temp)");
  Serial.println("  door close        - Close door");
  Serial.println("  shutdown          - Activate simulator shutdown (fan off, target -6.7 C)");
  Serial.print("> ");
}

static bool parse_float_arg(const char *arg, float *out) {
  if (arg == nullptr || *arg == '\0' || out == nullptr) {
    return false;
  }
  char *end_ptr = nullptr;
  const float val = strtof(arg, &end_ptr);
  if (end_ptr == arg || *end_ptr != '\0' || !isfinite(val)) {
    return false;
  }
  *out = val;
  return true;
}

static void apply_and_report() {
  fridge_indicators_update(g_fridge, TEMP_WARN_THRESHOLD_C, TEMP_CRIT_THRESHOLD_C);
  fridge_print_status(g_fridge);
}

static void log_target_event(const char *command_id, float target_c) {
  char detail[64];
  snprintf(detail, sizeof(detail), "target_c=%.2f", target_c);
  serial_cmd_log_event(command_id, "executed", detail);
}

static void execute_line(char *line) {
  while (*line != '\0' && isspace((unsigned char)*line)) {
    line++;
  }
  size_t len = strlen(line);
  while (len > 0 && isspace((unsigned char)line[len - 1])) {
    line[--len] = '\0';
  }
  for (size_t i = 0; i < len; ++i) {
    line[i] = (char)tolower((unsigned char)line[i]);
  }
  if (len == 0) {
    Serial.print("> ");
    return;
  }

  float target_c = 0.0f;
  if (strcmp(line, "help") == 0) {
    serial_cmd_log_event("HELP", "executed", "serial help requested");
    print_help();
    return;
  }
  if (strcmp(line, "status") == 0) {
    fridge_print_status(g_fridge);
    led_array_print_status();
    serial_cmd_log_event("STATUS", "executed", fridge_mode_name(g_fridge->mode));
  } else if (strncmp(line, "settemp ", 8) == 0 && parse_float_arg(line + 8, &target_c) &&
             target_c >= FRIDGE_MIN_TEMP_C && target_c <= FRIDGE_MAX_TEMP_C) {
    fridge_service_set_current_temp(g_fridge, target_c);
    apply_and_report();
    log_target_event("SET_TEMP", target_c);
  } else if (strcmp(line, "shutdown") == 0) {
    fridge_service_shutdown(g_fridge);
    apply_and_report();
    serial_cmd_log_event("SHUTDOWN", "executed", "simulator shutdown target applied");
  } else if (strncmp(line, "cool ", 5) == 0 && parse_float_arg(line + 5, &target_c)) {
    fridge_service_set_cooler_target(g_fridge, target_c);
    apply_and_report();
    log_target_event("COOL_TARGET", target_c);
  } else if (strcmp(line, "defrost off") == 0) {
    fridge_service_set_defrost_heater(g_fridge, false, 0.0f);
    apply_and_report();
    serial_cmd_log_event("DEFROST_OFF", "executed", "defrost heater stopped");
  } else if (strncmp(line, "defrost ", 8) == 0 && parse_float_arg(line + 8, &target_c)) {
    fridge_service_set_defrost_heater(g_fridge, true, target_c);
    apply_and_report();
    log_target_event("DEFROST_TARGET", target_c);
  } else if (strcmp(line, "fan off") == 0) {
    fridge_service_set_fan(g_fridge, false, 0.0f);
    apply_and_report();
    serial_cmd_log_event("FAN_OFF", "executed", "circulation fan stopped");
  } else if (strncmp(line, "fan ", 4) == 0 && parse_float_arg(line + 4, &target_c)) {
    fridge_service_set_fan(g_fridge, true, target_c);
    apply_and_report();
    log_target_event("FAN_TARGET", target_c);
  } else if (strcmp(line, "door open") == 0) {
    fridge_service_set_door_open(g_fridge, true, FRIDGE_AMBIENT_TEMP_C);
    apply_and_report();
    serial_cmd_log_event("DOOR_OPEN", "executed", "door opened");
  } else if (strcmp(line, "door close") == 0) {
    fridge_service_set_door_open(g_fridge, false, FRIDGE_AMBIENT_TEMP_C);
    apply_and_report();
    serial_cmd_log_event("DOOR_CLOSE", "executed", "door closed");
  } else {
    serial_cmd_log_event("UNKNOWN", "rejected", line);
    Serial.println("Unknown command. Type 'help' for options.");
  }
  Serial.print("> ");
}

bool serial_cmd_execute_remote(const char *command_id, bool has_target, float target_c) {
  if (!g_fridge || !command_id) return false;
  if (strcmp(command_id, "SET_TEMP") == 0 && has_target && isfinite(target_c) &&
      target_c >= FRIDGE_MIN_TEMP_C && target_c <= FRIDGE_MAX_TEMP_C) {
    fridge_service_set_current_temp(g_fridge, target_c);
    apply_and_report();
    log_target_event(command_id, target_c);
  } else if (strcmp(command_id, "COOL_TARGET") == 0 && has_target && isfinite(target_c) &&
      target_c >= FRIDGE_MIN_TEMP_C && target_c <= 29.5f) {
    fridge_service_set_cooler_target(g_fridge, target_c);
    apply_and_report();
    log_target_event(command_id, target_c);
  } else if (strcmp(command_id, "DEFROST_TARGET") == 0 && has_target && isfinite(target_c) &&
             target_c >= FRIDGE_MIN_TEMP_C && target_c <= FRIDGE_MAX_TEMP_C) {
    fridge_service_set_defrost_heater(g_fridge, true, target_c);
    apply_and_report();
    log_target_event(command_id, target_c);
  } else if (strcmp(command_id, "DEFROST_OFF") == 0 && !has_target) {
    fridge_service_set_defrost_heater(g_fridge, false, 0.0f);
    apply_and_report();
    serial_cmd_log_event(command_id, "executed", "defrost heater stopped");
  } else if (strcmp(command_id, "FAN_TARGET") == 0 && has_target && isfinite(target_c) &&
             target_c >= FRIDGE_MIN_TEMP_C && target_c <= 29.5f) {
    fridge_service_set_fan(g_fridge, true, target_c);
    apply_and_report();
    log_target_event(command_id, target_c);
  } else if (strcmp(command_id, "FAN_OFF") == 0 && !has_target) {
    fridge_service_set_fan(g_fridge, false, 0.0f);
    apply_and_report();
    serial_cmd_log_event(command_id, "executed", "circulation fan stopped");
  } else if (strcmp(command_id, "DOOR_OPEN") == 0 && !has_target) {
    fridge_service_set_door_open(g_fridge, true, FRIDGE_AMBIENT_TEMP_C);
    apply_and_report();
    serial_cmd_log_event(command_id, "executed", "door opened");
  } else if (strcmp(command_id, "DOOR_CLOSE") == 0 && !has_target) {
    fridge_service_set_door_open(g_fridge, false, FRIDGE_AMBIENT_TEMP_C);
    apply_and_report();
    serial_cmd_log_event(command_id, "executed", "door closed");
  } else if (strcmp(command_id, "SHUTDOWN") == 0 && !has_target) {
    fridge_service_shutdown(g_fridge);
    apply_and_report();
    serial_cmd_log_event(command_id, "executed", "simulator shutdown target applied; fan output is low");
  } else {
    serial_cmd_log_event(command_id, "rejected", "unknown command or invalid parameter set");
    return false;
  }
  return true;
}

void serial_cmd_init(fridge_state_t *fridge) {
  g_fridge = fridge;
  print_help();
}

void serial_cmd_poll(void) {
  while (Serial.available()) {
    const char c = (char)Serial.read();
    if (c == '\r') {
      continue;
    }
    if (c == '\n') {
      g_line_buf[g_line_len] = '\0';
      g_line_len = 0;
      execute_line(g_line_buf);
    } else if (g_line_len + 1 < sizeof(g_line_buf)) {
      g_line_buf[g_line_len++] = c;
    } else {
      g_line_len = 0;
      Serial.println("\nCommand too long.");
      Serial.print("> ");
    }
  }
}
