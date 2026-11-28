#include "led_array.h"

#include <Arduino.h>

typedef struct {
  uint8_t pin;
  const char *name;
  bool state;
} led_slot_t;

static led_slot_t g_leds[LED_COUNT];
static size_t g_led_count = 0;
static bool g_active_high = true;

static void write_slot(size_t index, bool on) {
  if (index >= g_led_count) {
    return;
  }
  g_leds[index].state = on;
  const uint8_t level = (on == g_active_high) ? HIGH : LOW;
  digitalWrite(g_leds[index].pin, level);
}

void led_array_init(const led_descriptor_t *descriptors, size_t count, bool active_high) {
  if (descriptors == nullptr) {
    return;
  }

  g_active_high = active_high;
  g_led_count = (count > LED_COUNT) ? LED_COUNT : count;

  for (size_t i = 0; i < g_led_count; ++i) {
    g_leds[i].pin = descriptors[i].pin;
    g_leds[i].name = descriptors[i].name;
    pinMode(g_leds[i].pin, OUTPUT);
    write_slot(i, false);
  }
}

void led_array_set(led_id_t id, bool on) {
  write_slot((size_t)id, on);
}

void led_array_set_all(bool on) {
  for (size_t i = 0; i < g_led_count; ++i) {
    write_slot(i, on);
  }
}

bool led_array_get(led_id_t id) {
  const size_t index = (size_t)id;
  return (index < g_led_count) && g_leds[index].state;
}

void led_array_print_status(void) {
  Serial.println("LED status:");
  for (size_t i = 0; i < g_led_count; ++i) {
    Serial.printf("  [%u] %-16s: %s\n",
                  (unsigned)(i + 1),
                  g_leds[i].name,
                  g_leds[i].state ? "ON" : "OFF");
  }
}
