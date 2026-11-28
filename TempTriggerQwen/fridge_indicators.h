#ifndef FRIDGE_INDICATORS_H
#define FRIDGE_INDICATORS_H

#include "fridge_sim.h"

/*
 * Updates the 4 status LEDs from fridge temperature and shutdown state:
 *   temp < warn_c             -> green ON
 *   warn_c <= temp < crit_c   -> yellow ON
 *   temp >= crit_c            -> red ON
 *   shutdown_active           -> blue ON
 */
void fridge_indicators_update(const fridge_state_t *fridge, float warn_c, float crit_c);

#endif  // FRIDGE_INDICATORS_H
