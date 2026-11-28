#ifndef SERIAL_CMD_H
#define SERIAL_CMD_H

#include <stddef.h>
#include <stdint.h>
#include "fridge_sim.h"

/* Initializes Serial command handling against the given fridge state. */
void serial_cmd_init(fridge_state_t *fridge);

/* Reads incoming Serial characters non-blockingly and executes complete lines. */
void serial_cmd_poll(void);

/* Execute a compiled command ID from the authenticated emergency task API. */
bool serial_cmd_execute_remote(const char *command_id, bool has_target, float target_c);

/* Add a local execution/result record to the bounded event history. */
void serial_cmd_log_event(const char *command_id, const char *result, const char *detail);

/* Copy recent event records into a JSON array; returns the newest event ID. */
uint32_t serial_cmd_copy_events_json(uint32_t after_id, char *out, size_t capacity,
                                     uint32_t *latest_id);

#endif  // SERIAL_CMD_H
