#include "serial_cmd.h"

#include <Arduino.h>
#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "fridge_indicators.h"
#include "led_array.h"

static fridge_state_t *g_fridge = nullptr;
static char g_line_buf[64];
static size_t g_line_len = 0;

static void print_help() {
  Serial.println("\nFridge Microcontroller Commands:");
  Serial.println("  help              - Show this help");
  Serial.println("  status            - Print fridge state and LED indicators");
  Serial.println("  cool <temp>       - Run coolers toward target temp (e.g. 'cool 4')");
  Serial.println("  defrost <temp>    - Run defrost heater toward target temp (e.g. 'defrost 32')");
  Serial.println("  defrost off       - Stop defrost heater");
  Serial.println("  fan <temp>        - Run circulation fan toward target temp");
  Serial.println("  fan off           - Stop circulation fan");
  Serial.println("  door open         - Open door (drifts toward ambient temp)");
  Serial.println("  door close        - Close door");
  Serial.println("  shutdown          - Activate shutdown (blue LED, target -6.7 C)");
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
    print_help();
    return;
  }
  if (strcmp(line, "status") == 0) {
    fridge_print_status(g_fridge);
    led_array_print_status();
  } else if (strcmp(line, "shutdown") == 0) {
    fridge_service_shutdown(g_fridge);
    apply_and_report();
  } else if (strncmp(line, "cool ", 5) == 0 && parse_float_arg(line + 5, &target_c)) {
    fridge_service_set_cooler_target(g_fridge, target_c);
    apply_and_report();
  } else if (strcmp(line, "defrost off") == 0) {
    fridge_service_set_defrost_heater(g_fridge, false, 0.0f);
    apply_and_report();
  } else if (strncmp(line, "defrost ", 8) == 0 && parse_float_arg(line + 8, &target_c)) {
    fridge_service_set_defrost_heater(g_fridge, true, target_c);
    apply_and_report();
  } else if (strcmp(line, "fan off") == 0) {
    fridge_service_set_fan(g_fridge, false, 0.0f);
    apply_and_report();
  } else if (strncmp(line, "fan ", 4) == 0 && parse_float_arg(line + 4, &target_c)) {
    fridge_service_set_fan(g_fridge, true, target_c);
    apply_and_report();
  } else if (strcmp(line, "door open") == 0) {
    fridge_service_set_door_open(g_fridge, true, FRIDGE_AMBIENT_TEMP_C);
    apply_and_report();
  } else if (strcmp(line, "door close") == 0) {
    fridge_service_set_door_open(g_fridge, false, FRIDGE_AMBIENT_TEMP_C);
    apply_and_report();
  } else {
    Serial.println("Unknown command. Type 'help' for options.");
  }
  Serial.print("> ");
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
