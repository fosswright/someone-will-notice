#ifndef TW_SIM_CONN_H
#define TW_SIM_CONN_H

#include <stdbool.h>
#include <stdint.h>

#include "world.h"

#define CONN_NONE 0u   /* solid, or not part of any walkable region */

/* Connectivity groups: an O(1) reachability test.
 *
 * Built early rather than deferred, and the argument is our own worldgen
 * rather than a general performance claim -- the cave generator produces
 * genuinely disconnected caverns, so a player designates ore across a rock
 * wall in the first minute. Without groups that is a full A* exploring the
 * entire reachable region before failing, landing in exactly the tick that has
 * 0.35 ms of slack.
 *
 * Derived data. Deliberately NOT part of world_t and NOT saved: it is
 * recomputed on load, and keeping it out of the hash means a change to the
 * labelling algorithm cannot look like a change to the world. */
bool     conn_init(void);
void     conn_rebuild(const world_t *world);
bool     conn_reachable(int from_idx, int to_idx);
uint32_t conn_rebuild_count(void);

/* CONNECTIVITY IS STALE WHEN THE TERRAIN HAS BEEN REPLACED UNDER IT.
 *
 * `conn`'s group labels describe the world they were built from. A LOAD swaps
 * `kind` and `band` wholesale, so every label describes a world that is no
 * longer there -- a parallel copy of state that stopped being updated,
 * and `conn_reachable` answering from it is a wrong answer that looks exactly
 * like a right one.
 *
 * THE ORDER THAT MUST HOLD IS: world -> conn_rebuild -> sim -> re-path. It was
 * a COMMENT at main.c's load site and a comment is not a control; a failing
 * check beats discipline. `save_read` marks stale on
 * every successful load, `conn_rebuild` clears it, and `sim_tick` REFUSES TO
 * ADVANCE while it is set, counting the refusals so the guard is observable
 * rather than silent.
 *
 * IT IS NOT A PROXY. The question asked is the question that matters -- has
 * connectivity been rebuilt since the terrain changed -- rather than something
 * correlated with it. */
void     conn_mark_stale(void);
bool     conn_stale(void);
uint32_t conn_stale_refusals(void);
void     conn_note_stale_refusal(void);

/* A tile a pawn can stand on. Mining turns a wall into floor, which is why
 * every completed job triggers a rebuild. */
bool conn_walkable(const world_t *world, int idx);

#endif /* TW_SIM_CONN_H */
