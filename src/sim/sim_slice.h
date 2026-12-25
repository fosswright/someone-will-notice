#ifndef TW_SIM_SLICE_H
#define TW_SIM_SLICE_H

/* INTERNAL to src/sim: the two ways the sim reports what happened, shared by
 * sim.c and slice.c. The game never includes this; it reads sim_t.bus. */

#include <stdint.h>

#include "sim.h"

/* Push one event on the sim->game bus (events.h), stamped with sim->tick. */
void sim_tell(sim_t *sim, uint8_t kind, int p, int32_t tile, int16_t other);

/* Record one chronicle event: actor `p` (-1 none), target `other` (-1 none). */
void sim_chron(sim_t *sim, uint8_t type, int p, int other, int32_t place,
               int16_t mag);

#endif /* TW_SIM_SLICE_H */
