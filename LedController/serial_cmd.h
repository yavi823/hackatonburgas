#ifndef SERIAL_CMD_H
#define SERIAL_CMD_H

#include "fridge_sim.h"

/* Initializes Serial command handling against the given fridge state. */
void serial_cmd_init(fridge_state_t *fridge);

/* Reads incoming Serial characters non-blockingly and executes complete lines. */
void serial_cmd_poll(void);

#endif  // SERIAL_CMD_H
