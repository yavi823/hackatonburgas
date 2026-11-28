/*
 * Simulated fridge microcontroller for the second ESP32 DevKit.
 * LED thresholds:
 *   < 27.5 C            -> green  (IO12)
 *   27.5 C .. < 30.0 C  -> yellow (IO14)
 *   >= 30.0 C           -> red    (IO27)
 *   shutdown active     -> blue   (IO26)
 */
#include "config.h"
#include "fridge_indicators.h"
#include "fridge_sim.h"
#include "led_array.h"
#include "serial_cmd.h"

static const led_descriptor_t LED_DESCRIPTORS[LED_COUNT] = {
  { LED_GREEN_PIN,  "green (IO12)"  },
  { LED_YELLOW_PIN, "yellow (IO14)" },
  { LED_RED_PIN,    "red (IO27)"    },
  { LED_BLUE_PIN,   "blue (IO26)"   }
};

static fridge_state_t g_fridge;
static uint32_t g_last_step_ms = 0;

static void update_simulation_tick() {
  if (fridge_sim_step(&g_fridge)) {
    fridge_indicators_update(&g_fridge, TEMP_WARN_THRESHOLD_C, TEMP_CRIT_THRESHOLD_C);
    fridge_print_status(&g_fridge);
  }
}

void setup() {
  Serial.begin(SERIAL_BAUD_RATE);
  delay(500);
  Serial.println("\nFridge Simulator (LedController) starting");

  led_array_init(LED_DESCRIPTORS, LED_COUNT, LED_ACTIVE_HIGH);
  fridge_init(&g_fridge, FRIDGE_INITIAL_TEMP_C);
  fridge_indicators_update(&g_fridge, TEMP_WARN_THRESHOLD_C, TEMP_CRIT_THRESHOLD_C);
  fridge_print_status(&g_fridge);
  serial_cmd_init(&g_fridge);

  g_last_step_ms = millis();
}

void loop() {
  serial_cmd_poll();

  const uint32_t now = millis();
  if ((uint32_t)(now - g_last_step_ms) >= FRIDGE_SIM_INTERVAL_MS) {
    g_last_step_ms = now;
    update_simulation_tick();
  }
  delay(10);
}
