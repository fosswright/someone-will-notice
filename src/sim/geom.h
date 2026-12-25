#ifndef TW_SIM_GEOM_H
#define TW_SIM_GEOM_H

/* THE MAP'S SIZE AND THE ROSTER'S BOUND -- ONE DEFINITION, AND THIS IS IT.
 *
 * These constants used to stand in `world.h`. `vis.h` now needs
 * them: the knowledge store is sized per tile AND per colonist, and `world.h`
 * includes `vis.h`, so anything `world.h` defines is not yet visible when
 * `vis.h` is read. A copy in `vis.h` plus an assertion would be a parallel copy
 * with a guard bolted on; deleting the copy is better. So the definitions moved DOWN to a header both can include.
 *
 * THE COMMENTARY STAYED WHERE IT WAS. `world.h` still explains why the margin
 * is two and why the roster bound lives outside `sim.h`; this file is the
 * numbers only, so there is nothing here to drift from there. */

#define WORLD_TALLEST_SPRITE_CELLS 3
#define WORLD_MARGIN  (WORLD_TALLEST_SPRITE_CELLS - 1)

#define WORLD_PLAY_W 96
#define WORLD_PLAY_H 96

#define WORLD_W (WORLD_PLAY_W + (WORLD_MARGIN * 2))
#define WORLD_H (WORLD_PLAY_H + (WORLD_MARGIN * 2))
#define WORLD_CELLS (WORLD_W * WORLD_H)

#define WORLD_MAX_PAWNS 32
/* THE MOST SEEPS AN ISLAND CAN HOLD. Here beside the pawn bound and
 * for the same reason: `world.h` and `worldgen.h` both need it and neither may
 * include the other. Six is the wettest island's count (`worldgen_seeps`);
 * sixteen leaves room for streams and rain catchment to be placed as seeps of
 * another kind without moving a save format. */
#define WORLD_MAX_SEEPS 16

#endif /* TW_SIM_GEOM_H */
