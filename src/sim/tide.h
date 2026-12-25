#ifndef TW_SIM_TIDE_H
#define TW_SIM_TIDE_H

#include <stddef.h>
#include <stdint.h>

#include "world.h"

/* THE TIDE.
 *
 * The waterline is ONE NUMBER. A tide clock advances on a fixed period
 * and produces a single current waterline band. A tile is submerged if its
 * band is below the waterline AND it is reachable from open water. The second
 * condition is the whole game -- a sealed low room stays dry below the line.
 *
 * WATER MOVES AS A FRONT, and the tide never teleports. Tiles change state
 * because the front reached them, not because a level was recomputed and
 * applied everywhere at once. A global recompute produces the same SET of
 * submerged tiles -- flood fill from open water is adjacent-only either way --
 * so the distinguishing property is temporal and nothing else: a front reaches
 * tiles IN AN ORDER, OVER TICKS.
 *
 * `[CONSTRAINT]` CONNECTIVITY IS REBUILT ONCE PER SWEEP, NOT ONCE PER TILE.
 * This is a specification of how the tide CALLS an existing system, not an
 * optimisation of that system. Cheap to honour now and expensive to retrofit,
 * because the natural implementation -- mutate a tile, rebuild -- is the wrong
 * one and does not look wrong while you write it.
 *
 * A SWEEP IS ONE BAND STEP, AND THAT DEFINITION IS THE UNIT the rebuild
 * count is denominated in. The waterline moves one band; the front then takes
 * as many ticks as it needs to reach every tile that band made eligible; the
 * sweep ends when the frontier empties. ONE `conn_rebuild` at that moment.
 * A count of rebuilds against an unstated unit is not a measurement, so the
 * unit is written here rather than left for the code to imply. */

/* THE MARKS AND THE PERIOD ARE GONE FROM HERE.
 *
 * SIX CONSTANTS STOOD IN THIS SPACE: the cycle length, its half, the spring
 * high, the two neap marks and the spring period. Every one of them was a
 * PROPERTY OF THIS SITE written as a fact about the WORLD, and a diurnal
 * tide is a statement about one site, not about every world. They are fields on `site_t` now.
 *
 * THEIR REASONING WENT WITH THEM to `site.c` beside the values the
 * hand-fixed site samples: each block carries a falsifier, and a number's
 * reasons belong wherever the number went. `grep -n 'WAS TIDE_' src/sim/site.c` is the inventory.
 *
 * WHAT TO READ INSTEAD: `world->site.cycle_ticks`, `site_half_ticks`,
 * `world->site.tide_bands` (the spring high), `neap_high_band`,
 * `neap_floor_band`, `spring_period` -- and `site_cycle_low` /
 * `site_cycle_high` for the marks of a given cycle, which is what the tide
 * itself asks and what expresses diurnal and mixed at all.
 *
 * THE COMPILE-TIME MARKS GUARD WENT TOO, and it became a RUNTIME VALIDATOR
 * rather than being deleted: `site_check`'s SITE_BAD_MARKS is the same three
 * inequalities, refused where the values now arrive instead of where they used
 * to be typed. */

/* HOW FAST THE WATER COMES AT YOU: one tile of ground per
 * `TIDE_EDGE_TICKS` ticks, everywhere along the edge at once.
 *
 * **THIS NUMBER IS CHOSEN. IT IS NOT DERIVED FROM ANYTHING AND IT MUST NOT BE
 * READ AS IF IT WERE** (`EV_SEAM_EXHAUSTED` is behind it). What is
 * measured is the company it keeps: `SIM_MOVE_TICKS` is 5 ticks a tile on dry
 * ground and `SIM_MOVE_TICKS * SIM_WATER_MOVE_MULT` is 15 wading. NINE PUTS
 * THE WATER BETWEEN THEM -- you outwalk it on dry ground and you cannot
 * outwade it once you are in it -- and that one comparison is the whole of
 * the tide's threat, in the units a player feels rather than in a difficulty
 * knob they cannot see.
 *
 * WHAT IT REPLACED: a budget of 24 CLAIMS PER TICK. Measured on the drop
 * islands of seeds 7, 27 and 7:0, a spring band step wetted 126-516 tiles in
 * 11-38 TICKS and carried the edge 9-31 tiles inland -- four to six times a
 * colonist's run -- and then the water stood still for the other ~340 ticks
 * of the step. Same average pace, all of it delivered in a tenth of the time,
 * which looked on the device as if the water almost popped into place.
 *
 * THE HEADROOM IS MEASURED EVEN THOUGH THE VALUE IS NOT: The widest
 * inland reach of a single spring band step over the DROP ISLANDS OF SEEDS
 * 1..40 is 41 tiles (seed 33; median 17, second widest 35). At nine ticks a
 * tile that is 369 ticks against a 375-tick band step, so on every island
 * measured the front finishes before the next step is due and never has to be
 * abandoned.
 *
 * FALSIFIES IF, and both are measurable:
 *   TOO SLOW -- an island opens more than `site_band_step_ticks /
 *     TIDE_EDGE_TICKS` tiles of reach in one step (41 here). The next step
 *     then falls due with the front still in flight, `advance_front` drops
 *     the pacing rather than delay the authored period, and the rest of that
 *     sweep arrives at once -- which is the pop coming back, on that island,
 *     visibly.
 *   TOO FAST -- a colonist who turns for safety at the instant the water
 *     touches their feet, from the ninetieth-percentile flooded tile (16 tiles
 *     from safety on VENREACH and on BRANSKAW), still drowns. That would mean
 *     the water beats a correct and immediate reaction, which makes the
 *     colonist's retreat instinct decorative and the death the water's rather than the player's.
 *
 * THE EBB IS NOT PACED, deliberately: a falling step drains by a per-tile
 * predicate with no adjacency in it, so there is no front to pace and water
 * leaving is still instant. Nobody needs to watch it go. */
#define TIDE_EDGE_TICKS 9u   /* TUNE: CHOSEN, not derived. See above. */

void tide_init(world_t *world);

/* ONE TICK OF THE TIDE. Returns non-zero on the tick a SWEEP COMPLETES, and
 * on no other tick.
 *
 * The return value rather than an internal call is deliberate: it puts the
 * `conn_rebuild` at ONE call site that can be audited, so
 * "once per sweep" is checkable by reading one line instead of trusting that
 * nothing inside here calls it too. */
/* ONE ARGUMENT, because the tide and the world are no longer separable. The
 * two-argument form invited passing a tide that was not this world's. */
int tide_tick(world_t *world);

/* WATER'S REACHABILITY RULE, IN ONE PLACE, and the only place it should ever
 * be written.
 *
 * Fills `out` with 1 for every tile the water can occupy at `waterline`:
 * reachable from open water through tiles that are not rock and whose band is
 * below the line: a tile is submerged if its band is below the
 * waterline AND it is reachable from open water, and the second condition is
 * the whole game.
 *
 * IT EXISTS BECAUSE THE RULE ALREADY HAD TWO IMPLEMENTATIONS. `terrain.c`'s
 * `fill_from_sea` was written before a tide existed and is the ORACLE
 * the tide is measured against; `advance_front` is the tide itself. They
 * disagreed about whether rock stops water, and a predictor drifting from the
 * thing it predicts does not fail -- it produces a residual, and a residual
 * reads as an unexplained phenomenon rather than as a bug in the ruler.
 *
 * A third caller needs the same question answered. This is that
 * answer, shared rather than copied. `terrain.c` adopting it is
 * still owed and is not done here. */
void tide_water_reaches(const world_t *world, uint8_t waterline, uint8_t *out);

/* THE PER-TILE HALF OF THAT RULE, exposed because a third caller wanted it.
 *
 * Can water occupy this tile at this waterline -- not rock, and below the
 * line. Reachability is the caller's traversal; this is what the traversal
 * consults.
 *
 * IT IS PUBLIC BECAUSE THE SWEEP FOUND A THIRD COPY. Introducing a shared
 * predicate does not retire the class -- it creates a moment where the old
 * copies are invisible, because the new function looks like the single source
 * of truth precisely by having just been written to be one. `scenario.c` had
 * spelled the rule out inline an hour after this was added. `terrain.c`'s
 * `is_rock` is the one remaining copy and is still owed. */
int tide_water_can_enter(const world_t *world, int idx, uint8_t waterline);

/* SERIALISATION, HERE RATHER THAN IN save.c, so the layout sits beside the
 * struct it describes. save.c knowing the tide's field order would be a second
 * description of one thing, and the two would agree until they did not.
 *
 * `tide_store` writes SAVE_TIDE_SCALARS bytes of fixed header followed by
 * `candidate_n` two-byte entries, and returns the total written.
 * `tide_load` reads them back and returns 0 on a malformed slice. */
/* The waterline this cycle's high water reaches: the site's spring high on a
 * spring, its neap high otherwise, and on a MIXED site the lesser cycle's
 * closes further in. `site_cycle_high` is where that is decided. */
uint8_t tide_high_waterline(const world_t *world);
/* Ticks until the waterline next steps up, or 0xFFFFFFFF when it will not
 * rise again this half-cycle. */
uint32_t tide_ticks_to_rise(const world_t *world);
/* The high water the tide is heading for: this cycle's while it rises, the
 * next cycle's once it falls. */
uint8_t tide_next_high(const world_t *world);
/* Ticks until the water first rises over `band` (0 if it is over it now,
 * 0xFFFFFFFF if no high within a spring period reaches it). */
uint32_t tide_ticks_to_cover(const world_t *world, uint16_t band);

size_t tide_store(const tide_t *tide, uint8_t *out);
/* THE LOAD TAKES THE SITE, because the one thing it validates -- a phase that
 * cannot have been produced by `tide_tick` -- is measured against the site's
 * cycle length, which is no longer a constant. The site is read off the file
 * BEFORE this is called (`save_read` says why). */
int    tide_load(tide_t *tide, const site_t *site,
                 const uint8_t *in, size_t avail);

#endif /* TW_SIM_TIDE_H */
