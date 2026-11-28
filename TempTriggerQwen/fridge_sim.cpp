#include "fridge_sim.h"

#include <Arduino.h>
#include <math.h>

#include "config.h"
#include "device_clock.h"

static float clamp_temp(float temp_c) {
  if (temp_c < FRIDGE_MIN_TEMP_C) {
    return FRIDGE_MIN_TEMP_C;
  }
  if (temp_c > FRIDGE_MAX_TEMP_C) {
    return FRIDGE_MAX_TEMP_C;
  }
  return temp_c;
}

static void clear_actuators(fridge_state_t *fridge) {
  fridge->cooler_active = false;
  fridge->defrost_active = false;
  fridge->fan_active = false;
  fridge->door_open = false;
  fridge->shutdown_active = false;
}

static void set_idle(fridge_state_t *fridge) {
  clear_actuators(fridge);
  fridge->mode = FRIDGE_MODE_IDLE;
  fridge->target_temp_c = fridge->current_temp_c;
  fridge->step_rate_c = 0.0f;
}

void fridge_init(fridge_state_t *fridge, float initial_temp_c) {
  if (fridge == nullptr) {
    return;
  }
  const float clamped = clamp_temp(initial_temp_c);
  fridge->current_temp_c = clamped;
  fridge->target_temp_c = clamped;
  fridge->step_rate_c = 0.0f;
  fridge->mode = FRIDGE_MODE_IDLE;
  clear_actuators(fridge);
}

void fridge_service_set_current_temp(fridge_state_t *fridge, float temp_c) {
  if (fridge == nullptr || !isfinite(temp_c)) {
    return;
  }
  fridge->current_temp_c = clamp_temp(temp_c);
  set_idle(fridge);
}

void fridge_service_set_cooler_target(fridge_state_t *fridge, float target_temp_c) {
  if (fridge == nullptr) {
    return;
  }
  clear_actuators(fridge);
  fridge->cooler_active = true;
  fridge->mode = FRIDGE_MODE_COOLING;
  fridge->target_temp_c = clamp_temp(target_temp_c);
  fridge->step_rate_c = FRIDGE_COOL_STEP_C;
}

void fridge_service_set_defrost_heater(fridge_state_t *fridge, bool enabled, float target_temp_c) {
  if (fridge == nullptr) {
    return;
  }
  if (!enabled) {
    set_idle(fridge);
    return;
  }
  clear_actuators(fridge);
  fridge->defrost_active = true;
  fridge->mode = FRIDGE_MODE_DEFROST;
  fridge->target_temp_c = clamp_temp(target_temp_c);
  fridge->step_rate_c = FRIDGE_HEAT_STEP_C;
}

void fridge_service_set_fan(fridge_state_t *fridge, bool enabled, float target_temp_c) {
  if (fridge == nullptr) {
    return;
  }
  if (!enabled) {
    set_idle(fridge);
    return;
  }
  clear_actuators(fridge);
  fridge->fan_active = true;
  fridge->mode = FRIDGE_MODE_FAN;
  fridge->target_temp_c = clamp_temp(target_temp_c);
  fridge->step_rate_c = FRIDGE_FAN_STEP_C;
}

void fridge_service_set_door_open(fridge_state_t *fridge, bool open, float ambient_temp_c) {
  if (fridge == nullptr) {
    return;
  }
  if (!open) {
    set_idle(fridge);
    return;
  }
  clear_actuators(fridge);
  fridge->door_open = true;
  fridge->mode = FRIDGE_MODE_DOOR_OPEN;
  fridge->target_temp_c = clamp_temp(ambient_temp_c);
  fridge->step_rate_c = FRIDGE_DOOR_STEP_C;
}

void fridge_service_shutdown(fridge_state_t *fridge) {
  if (fridge == nullptr) {
    return;
  }
  clear_actuators(fridge);
  fridge->shutdown_active = true;
  fridge->mode = FRIDGE_MODE_SHUTDOWN;
  fridge->target_temp_c = FRIDGE_SHUTDOWN_TARGET_C;
  fridge->step_rate_c = FRIDGE_SHUTDOWN_STEP_C;
}

bool fridge_sim_step(fridge_state_t *fridge) {
  if (fridge == nullptr || fridge->step_rate_c <= 0.0f) {
    return false;
  }

  const float delta = fridge->target_temp_c - fridge->current_temp_c;
  if (fabsf(delta) < 0.001f) {
    fridge->current_temp_c = fridge->target_temp_c;
    return false;
  }

  if (fabsf(delta) <= fridge->step_rate_c) {
    fridge->current_temp_c = fridge->target_temp_c;
  } else {
    fridge->current_temp_c += (delta > 0.0f) ? fridge->step_rate_c : -fridge->step_rate_c;
  }
  return true;
}

const char *fridge_mode_name(fridge_mode_t mode) {
  switch (mode) {
    case FRIDGE_MODE_COOLING:   return "COOLING";
    case FRIDGE_MODE_DEFROST:   return "DEFROST";
    case FRIDGE_MODE_FAN:       return "FAN";
    case FRIDGE_MODE_DOOR_OPEN: return "DOOR_OPEN";
    case FRIDGE_MODE_SHUTDOWN:  return "SHUTDOWN";
    case FRIDGE_MODE_IDLE:
    default:                    return "IDLE";
  }
}

void fridge_print_status(const fridge_state_t *fridge) {
  if (fridge == nullptr) {
    return;
  }
  char timestamp[32];
  if (device_clock_format_local(timestamp, sizeof(timestamp))) {
    Serial.printf("[FRIDGE STATUS BG=%s] ", timestamp);
  } else {
    Serial.printf("[FRIDGE STATUS BG=unsynced uptime=%lums] ", (unsigned long)millis());
  }
  Serial.printf("Fridge [%s] | Temp: %.2f C -> Target: %.2f C | Cooler:%s Defrost:%s Fan:%s Door:%s Shutdown:%s\n",
                fridge_mode_name(fridge->mode),
                fridge->current_temp_c,
                fridge->target_temp_c,
                fridge->cooler_active ? "ON" : "OFF",
                fridge->defrost_active ? "ON" : "OFF",
                fridge->fan_active ? "ON" : "OFF",
                fridge->door_open ? "OPEN" : "CLOSED",
                fridge->shutdown_active ? "ON" : "OFF");
}
