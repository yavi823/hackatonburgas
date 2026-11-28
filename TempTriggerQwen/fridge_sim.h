#ifndef FRIDGE_SIM_H
#define FRIDGE_SIM_H

typedef enum {
  FRIDGE_MODE_IDLE = 0,
  FRIDGE_MODE_COOLING,
  FRIDGE_MODE_DEFROST,
  FRIDGE_MODE_FAN,
  FRIDGE_MODE_DOOR_OPEN,
  FRIDGE_MODE_SHUTDOWN
} fridge_mode_t;

typedef struct {
  float current_temp_c;
  float target_temp_c;
  float step_rate_c;
  fridge_mode_t mode;
  bool cooler_active;
  bool defrost_active;
  bool fan_active;
  bool door_open;
  bool shutdown_active;
} fridge_state_t;

/* Initializes the simulated fridge state at initial_temp_c in IDLE mode. */
void fridge_init(fridge_state_t *fridge, float initial_temp_c);

/* Simulator-only command: set the current temperature and return to idle. */
void fridge_service_set_current_temp(fridge_state_t *fridge, float temp_c);

/* Cooler service: sets target temperature and drives cooling subsystem. */
void fridge_service_set_cooler_target(fridge_state_t *fridge, float target_temp_c);

/* Defrost heater service: heats toward target_temp_c when enabled, or idles when disabled. */
void fridge_service_set_defrost_heater(fridge_state_t *fridge, bool enabled, float target_temp_c);

/* Circulation fan service: equalizes chamber temperature toward target_temp_c. */
void fridge_service_set_fan(fridge_state_t *fridge, bool enabled, float target_temp_c);

/* Door state service: open door drifts chamber temperature toward ambient_temp_c. */
void fridge_service_set_door_open(fridge_state_t *fridge, bool open, float ambient_temp_c);

/* Shutdown service: clears actuator states (including fan) and targets FRIDGE_SHUTDOWN_TARGET_C. */
void fridge_service_shutdown(fridge_state_t *fridge);

/* Advances the thermal simulation by one tick toward target_temp_c; returns true if changed. */
bool fridge_sim_step(fridge_state_t *fridge);

/* Returns human-readable name of the current fridge operating mode. */
const char *fridge_mode_name(fridge_mode_t mode);

/* Prints current fridge telemetry and active subsystems to Serial. */
void fridge_print_status(const fridge_state_t *fridge);

#endif  // FRIDGE_SIM_H
