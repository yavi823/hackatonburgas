#include "temp_trigger.h"

#include <math.h>

void temp_trigger_init(temp_trigger_t *trigger, float threshold_c, float hysteresis_c) {
  if (trigger == nullptr) {
    return;
  }
  trigger->threshold_c = threshold_c;
  trigger->hysteresis_c = (hysteresis_c < 0.0f) ? 0.0f : hysteresis_c;
  trigger->armed = true;
}

bool temp_trigger_should_fire(temp_trigger_t *trigger, const float *temps_c, size_t count) {
  if (trigger == nullptr || temps_c == nullptr || count == 0) {
    return false;
  }

  float min_temp_c = temps_c[0];
  for (size_t i = 0; i < count; ++i) {
    if (isnan(temps_c[i])) {
      return false;
    }
    if (temps_c[i] < min_temp_c) {
      min_temp_c = temps_c[i];
    }
  }

  if (trigger->armed) {
    if (min_temp_c >= trigger->threshold_c) {
      trigger->armed = false;
      return true;
    }
    return false;
  }

  const float rearm_c = trigger->threshold_c - trigger->hysteresis_c;
  const bool cooled_down = (trigger->hysteresis_c > 0.0f)
                               ? (min_temp_c <= rearm_c)
                               : (min_temp_c < trigger->threshold_c);
  if (cooled_down) {
    trigger->armed = true;
  }
  return false;
}

bool temp_trigger_is_armed(const temp_trigger_t *trigger) {
  return (trigger != nullptr) && trigger->armed;
}
