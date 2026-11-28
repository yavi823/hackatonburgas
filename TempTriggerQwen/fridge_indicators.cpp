#include "fridge_indicators.h"

#include "led_array.h"

void fridge_indicators_update(const fridge_state_t *fridge, float warn_c, float crit_c) {
  if (fridge == nullptr) {
    return;
  }

  const float temp_c = fridge->current_temp_c;
  const bool is_green = temp_c < warn_c;
  const bool is_yellow = (temp_c >= warn_c) && (temp_c < crit_c);
  const bool is_red = temp_c >= crit_c;

  led_array_set(LED_GREEN, is_green);
  led_array_set(LED_YELLOW, is_yellow);
  led_array_set(LED_RED, is_red);
  led_array_set(LED_BLUE, fridge->shutdown_active);
}
