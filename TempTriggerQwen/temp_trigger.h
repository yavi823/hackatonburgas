#ifndef TEMP_TRIGGER_H
#define TEMP_TRIGGER_H

#include <stddef.h>

typedef struct {
  float threshold_c;
  float hysteresis_c;
  bool armed;
} temp_trigger_t;

/* Initializes a threshold trigger with hysteresis (re-arms below threshold_c - hysteresis_c). */
void temp_trigger_init(temp_trigger_t *trigger, float threshold_c, float hysteresis_c);

/*
 * Evaluates count sensor readings; returns true once when ALL sensors are >= threshold_c,
 * and re-arms once at least one sensor cools to <= threshold_c - hysteresis_c.
 */
bool temp_trigger_should_fire(temp_trigger_t *trigger, const float *temps_c, size_t count);

/* Returns whether the trigger is currently armed. */
bool temp_trigger_is_armed(const temp_trigger_t *trigger);

#endif  // TEMP_TRIGGER_H
