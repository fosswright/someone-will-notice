#ifndef TW_SIM_WORLD_H
#define TW_SIM_WORLD_H

#include <stdbool.h>
#include <stdint.h>

#include "geom.h"
#include "overworld.h"
#include "site.h"
#include "vis.h"

/* THE ROSTER BOUND LIVES HERE BECAUSE THE SAVE CARRIES PER-PAWN STATE.
 * It was `SIM_MAX_PAWNS` in `sim.h` and `sim.h` includes THIS file, so a
 * per-pawn array in `world_t` could not see it.
 *
 * ONE DEFINITION, TWO NAMES, AND THE SECOND IS AN ALIAS RATHER THAN A COPY --
 * `sim.h` does `#define SIM_MAX_PAWNS WORLD_MAX_PAWNS`. A parallel copy
 * cannot arise because there is no second value to drift. Two
 * independent constants plus an assertion WOULD be that problem with a guard on
 * it, and the better fix is to delete the copy rather than guard it.
 *
 * UNDER REVIEW, AND THE FORMAT TOLERATES IT: the roster size may be re-based
 * to the slice minimum. A
 * re-base DOWNWARD costs nothing here -- the saved array is simply slacker. Only
 * growing past 32 costs a migration. */
/* `WORLD_MAX_PAWNS` IS DEFINED IN `geom.h` for the reason above, and explained
 * here. */

/* THE TWO SENTINELS FOR `recall_band`, and they are DISTINCT STATES rather than
 * extreme numbers, because band 0 is a real band a real job can sit on.
 *
 * UNSET is also the reset value, written on every tick the bell is silent. That
 * is what makes the capture need no transition detection -- and no transition
 * detection would survive a load anyway, since a load replaces the world under
 * a running sim. */
#define RECALL_BAND_UNSET 0xFFu   /* no ring in progress, or not yet captured */
#define RECALL_BAND_NONE  0xFEu   /* fleeing or idle at the ring */

/* The world is 96x96. */
/* THE MARGIN: THE WORLD IS BIGGER THAN THE PART
 * THAT IS PLAYED, AND THE RING AROUND IT IS SEA.
 *
 * SEA IS THE CHOICE FOR NOW, and the limit is part of the choice. Ringing
 * every map with ocean settles the question of whether the island or a place
 * on it is the run toward the island -- every run becomes a whole island
 * exactly the size of the playable map. Sea keeps the other option reachable.
 * **A successor who drops the "for now" re-forecloses a question that was
 * deliberately kept open.**
 *
 * WHY IT REPLACED A STRIP OF BLACK. The margin exists so a sprite drawn taller
 * than its own cell has somewhere for its head to land. That space used to be
 * reserved on the PANEL, costing a row of world every frame, which was
 * judged much too big, so terrain the camera can scroll into replaces it.
 * **The allowance did not disappear, it moved off the screen and into the
 * world.**
 *
 * THE DEPTH IS DERIVED, NOT CHOSEN. It is however far the tallest drawn thing
 * hangs above its own tile, which is its height in cells less the one it
 * stands in. A taller sprite widens the margin by arithmetic rather than by
 * anyone remembering -- the same property the panel band had, kept.
 *
 * CONFIRMED AT ITS EXACT BOUNDARY ON THE DEVICE. The margin is
 * two and the tree draws two above its own tile, so a tree on the top playable
 * row has PRECISELY enough and not one cell spare: no clipping of pawn or
 * tree. **The arithmetic was derived and is now
 * observed at the tightest case the world contains** -- so a change that makes
 * any sprite taller without moving `WORLD_TALLEST_SPRITE_CELLS` clips
 * immediately, with no slack to hide in.
 *
 * IT IS DECLARED HERE RATHER THAN IN THE RENDERER BECAUSE THE WORLD IS WHAT
 * HAS TO BE BIGGER. `main.c` reads this; the sim cannot read `main.c`, and a
 * second copy in the renderer is the parallel-copy defect this project keeps
 * filing. */
/* `WORLD_TALLEST_SPRITE_CELLS`, `WORLD_MARGIN`, `WORLD_PLAY_W/H`, `WORLD_W/H`
 * and `WORLD_CELLS` are DEFINED IN `geom.h` and explained here. They moved
 * because `vis.h` -- which this file includes, so which is read
 * before anything here exists -- is sized from them. See `geom.h`. */

/* ELEVATION BANDS. Sixteen of them, 0 lowest.
 *
 * SIXTEEN IS MEANINGFUL HERE BECAUSE OF THE TIDE AND NOWHERE ELSE. A real tidal
 * flat a few hundred metres across has no high ground; this site is a resonant
 * embayment whose basin geometry amplifies the tide far beyond the open
 * coast's, which is what gives it a range worth dividing sixteen ways. The
 * number comes from an authored 4-bit band, not from a measurement. */
/* THE BAND COUNT IS PER SITE. `WORLD_BANDS` WAS `16u` AND IS GONE.
 *
 * Bands are sized by the tide -- the shore is the same thing,
 * smaller. A band is `tide_range_m / tide_bands` metres at every
 * site, so a site with more vertical gets MORE BANDS rather than BIGGER ones.
 * `site_band_count()` derives it; nothing stores it.
 *
 * A HARD-CODED BAND COUNT HAS LONG-TERM EFFECTS, and measurement bore that
 * out: at FLAT twelve of sixteen bands held nothing,
 * at HIGH 53% of the land was jammed into the top one.
 *
 * THIS IS THE SIZING BOUND ONLY. Anything declaring a per-band array uses it;
 * anything asking how many bands a WORLD has must call `world_band_count()`. */
#define WORLD_BANDS_MAX SITE_BANDS_MAX

/* Terrain kinds. Two of these deliberately share a GLYPH and differ only in
 * colour -- see the renderer -- because the design rests on free
 * recolouring alone. */
enum {
    K_WALL = 0, K_CONSTRUCTED, K_VEIN, K_FLOOR, K_RUBBLE, K_PAWN,
    /* OPEN WATER. Permanent sea at one edge of the site -- the thing
     * the tide's submersion condition is "reachable from". It is terrain rather
     * than a tide state: the tide moves a waterline across the flat, and this
     * is the water that is always there.
     *
     * APPENDED, NOT INSERTED, so no existing kind's value moves. Nothing
     * persists a kind by name and the save stores the raw byte, so an inserted
     * value would silently re-label every tile in every schema-4 file. */
    K_SEA,
    K_COUNT
};

#define DESIG_NONE  0u
#define DESIG_MINE  1u
/* A STOCKPILE. The player's rectangle verb creates it and NOTHING EVER
 * CLEARS IT -- finish_mine clears DESIG_MINE on completion and leaves this
 * alone. It is the first persistent thing designation creates: today the verb
 * produces jobs, which are transient and consumed.
 *
 * A NEW VALUE IN AN EXISTING ARRAY, so the save format is unchanged and no
 * schema bump is needed -- `desig` was already a full byte with six values
 * spare. */
#define DESIG_STOCK 2u

/* A REFUGE: a place the player marks on high
 * ground, and where the bell sends the colony. A third LEGAL VALUE IN AN ARRAY
 * THAT ALREADY EXISTS -- `desig` is already hashed and already in the save
 * payload -- so this costs no format change, which is the same reasoning that
 * made BUILD WALL's removal a one-line fix.
 *
 * IT IS A DESIGNATION AND NOT A JOB. Nothing consumes it and nothing clears it
 * on completion: unlike DESIG_MINE, which finish_mine clears, a refuge persists
 * until the player clears it. That is what "a place marked on high ground, like
 * the stockpile" means, and DESIG_STOCK is the precedent.
 *
 * OPEN: REGIONS get a boundary and WORK keeps a badge. A refuge is
 * persistent and has an inside, which puts it on the boundary side, but it is
 * described as "a place marked on high ground", singular, which does not.
 * THE DEPICTION IS UNSETTLED and must not
 * be settled by whichever art is easiest. */
#define DESIG_REFUGE 3u
/* Trees marked for felling. Like DESIG_MINE it is work: it carries a CHOP job
 * and finish_chop clears it. */
#define DESIG_CHOP   4u
/* DIG a clay bed (K_VEIN) and CUT reeds (PROP_REEDS). DESIG_MINE is the
 * QUARRY mark and now takes rock only. */
#define DESIG_DIG    5u
#define DESIG_CUT    6u
#define DESIG_QUARRY DESIG_MINE
/* RAKE a cockle bed (PROP_COCKLES) and GATHER samphire (PROP_SAMPHIRE): the
 * food the flats give at low water. */
#define DESIG_RAKE   7u
#define DESIG_GATHER 8u

/* WHAT STANDS ON A TILE: the stored prop layer (`world_t.prop`). Filled at
 * worldgen from `worldgen_prop_at`, so a fresh map looks exactly as the
 * derived props did; after that it is state -- a felled tree is a STUMP. */
enum { PROP_NONE = 0, PROP_TREE, PROP_TUSSOCK, PROP_STUMP,
       PROP_REEDS,        /* standing reeds: CUT them for REED */
       PROP_REEDS_CUT,    /* stubble; grows back after SIM_REED_REGROW growth steps */
       PROP_PIT,          /* a dug clay bed: silts back after SIM_PIT_SILT_TIDES */
       PROP_PIT_SILTING,  /* the same pit, half filled */
       PROP_COCKLES,      /* a cockle bed on the flats: RAKE it for COCKLES */
       PROP_COCKLES_RAKED,/* raked out; grows back after SIM_COCKLE_REGROW steps */
       PROP_SAMPHIRE,     /* samphire in the low marsh: GATHER it */
       PROP_SAMPHIRE_CUT, /* gathered; grows back after SIM_SAMPHIRE_REGROW steps */
       PROP_KINDS };
#define PROP_SHRUB PROP_TUSSOCK   /* the old name; the art calls it a shrub */

/* GROUND CLASSES (`world_t.ground`). Zero is ordinary open ground. */
#define GROUND_OPEN    0u
#define GROUND_SLICK   1u   /* weed-covered rock, the mid and low shore */
#define GROUND_ROCK    2u   /* bare barnacled rock, the high shore: walks as open */
#define GROUND_BOULDER 3u   /* the boulder band at a cliff foot */
#define GROUND_CLIFF   4u   /* a cliff (rock; open ground once quarried) */
#define GROUND_GULLY   5u   /* a joint gully or geo: weedy, slick */
#define GROUND_POOL    6u   /* a rock pool in the weed bands: slick */

/* WHAT A PAWN CAN CARRY OR A TILE CAN HOLD. One byte layer per kind:
 * `ore` (STONE), `wood`, `clay`, `reed`. Appended, never inserted: the
 * numbers are saved. */
enum { ITEM_NONE = 0, ITEM_STONE, ITEM_WOOD, ITEM_CLAY, ITEM_REED,
       ITEM_COCKLES, ITEM_SAMPHIRE,   /* food: raked and gathered on the flats */
       ITEM_KINDS };
/* The materials, before the food. The save's shore block holds per-kind
 * tallies for these five slots only; later kinds ride the needs block. */
#define ITEM_KINDS_V14 5
/* Food is eaten, not built with. */
#define ITEM_IS_FOOD(k) (((k) == ITEM_COCKLES) || ((k) == ITEM_SAMPHIRE))

/* Structure of arrays, packed. Separate arrays mean the
 * elevation band can arrive later without moving anything that
 * already exists, and a save can version one array at a time. */
typedef struct {
    uint8_t  waterline;   /* the band the water has risen to */
    int8_t   dir;         /* +1 rising, -1 falling -- DERIVED from phase each
                           * tick; stored because it is hashed and
                           * persisted, with tide_tick the one writer */
    /* THE CYCLE OBJECT. The tide previously held a per-step
     * clock and let duration emerge, so nowhere was
     * there "we are at phase X of cycle N", and both timing defects were
     * that missing object. Now it is held, not inferred:
     *
     * `phase` -- ticks into the current cycle, 0 .. site.cycle_ticks-1. It
     * advances EVERY tick, front in flight or not: the period is authored
     * and the band rate is what derives (the old arrangement was inverted).
     *
     * `cycle` -- completed cycles. EXACT BY CONSTRUCTION, which dissolved
     * a counting defect: the old count was sweeps / (2 * ceiling),
     * a proxy whose divisor matched no cycle the game ever played
     * (measured: springs every ~5 ordinary cycles against a constant naming
     * 4, spaced irregularly). The spring rhythm now runs on this counter
     * and the site's spring period finally names the rhythm it sets. */
    uint32_t phase;
    uint32_t cycle;
    uint8_t  sweeping;    /* a front is currently advancing */
    /* A STORM'S TIDE: the one cycle whose high water stands at `surge_high`
     * instead of where the moon puts it. 0 = none. storm.c sets it; cleared
     * here once that cycle is over. */
    uint8_t  surge_high;
    uint32_t surge_cycle;
    uint32_t sweeps;      /* completed sweeps -- the rebuild count's denominator */
    /* THE CANDIDATE QUEUE, and it is NOT "the front" in the usual sense.
     *
     * Renamed from `front`, because that name produced a wrong
     * inference from a reader with the source open. The tide's rule says "the set of
     * tiles changing state in a given step is the front itself" -- and THAT
     * set is the claims -- one ring of them per `TIDE_EDGE_TICKS`.
     * Small, and the rule is right about it.
     *
     * THIS holds every wet tile that might still have a claimable neighbour.
     * `seed_candidates` seeds it from all of wet plus sea, and interior tiles
     * leave only as the rate-limited loop reaches them. MEASURED: it peaks at
     * 3900 tiles of 9216 at seed 1234, 3281 and 3160 at seeds 99 and 7. That
     * is 35-42% of the map, not a perimeter.
     *
     * The two things were both called "the front" and the boundary is the one
     * the design means. A name accurate to someone who already knows and
     * misleading to everyone else invites a mistaken reading, and the fix is to
     * make the collision impossible rather than remember it.
     *
     * `candidates[0 .. candidate_n)` is dense and live -- advance_front
     * compacts every tick and nothing writes ahead of the read cursor. */
    uint32_t candidate_n;
    uint16_t candidates[WORLD_CELLS];
    /* TICKS LEFT BEFORE THE EDGE MAY MOVE ANOTHER TILE. The
     * front advances a whole ring at a time and then waits `TIDE_EDGE_TICKS`,
     * so the water creeps at a stated pace instead of arriving all at once.
     * Saved in the tide's reserved byte 20; an old file reads zero, which is
     * simply "may move now" and is what a load mid-sweep should do anyway. */
    uint8_t  edge_wait;
} tide_t;

typedef struct {
    uint8_t *kind;
    uint8_t *desig;
    /* ELEVATION IS A HEIGHT, AND `band` IS DERIVED FROM IT.
     *
     * `band[]` USED TO STAND HERE AND IS DELETED, NOT KEPT
     * BESIDE THIS. A band cached next to the height it comes from is a
     * parallel copy -- and the damp requirement is exactly that height must be
     * finer than a band, so a stored band would go stale the moment a tile
     * moved within one. Read it with `world_band()`.
     *
     * WIDTH IS FORCED BY THE `FLAT` SITE CLASS, NOT CHOSEN. `WORLD_BANDS` is 16
     * and `site_rise_divisor` reaches 40 steps per band at `relief_m` 2 -- 640
     * distinct heights, which a byte cannot express: a byte
     * covers only the upper half of `FLAT`, and `FLAT` is `relief_m <= 6`.
     *
     * INLINE, NOT ARENA, for `moisture`'s reason: a per-tile array is 9,216
     * bytes for ONE world against 8,192 of arena headroom, and this one is
     * 18,432.
     *
     * AND IT IS NOT IN `WORLD_BYTE_ARRAYS`. That list's folds and memsets pass
     * `WORLD_CELLS` as a LENGTH, which would cover the first half of this array
     * and return a stable, wrong hash. The width assert below refuses to build
     * if anything wider joins the list; this field is folded separately with
     * its own explicit length. */
    uint16_t height[WORLD_CELLS];
    /* THE TIDE'S STATE, one byte per tile: 0 dry, 1 submerged.
     *
     * ITS OWN ARRAY rather than a `kind` value, because a submerged tile is
     * still whatever it was underneath. Ground the colony
     * has seen keeps showing what was there when the water covered it, which
     * a `K_WATER` kind would have destroyed.
     *
     * A tile is submerged when its band is below the waterline AND it is
     * reachable from open water. The second condition is the whole
     * game -- a sealed low room stays dry -- and it is why this is a stored
     * array rather than a comparison against the waterline.
     *
     * NOT YET HASHED, AND THAT IS A DEBT, NOT A DECISION. The hash should
     * cover the tide state -- a hash that omits it could
     * pass while the two platforms disagreed about what is underwater, which
     * is the same shape as `jobs_done` and `grade_sum` once sitting
     * outside it. Hashing it moves `world_hash`, which moves the schema-4
     * golden fixture's recorded hash, which is a save-schema bump plus a
     * migration chain plus a fixture that something INDEPENDENT has to
     * validate. That is its own careful piece of work and it is
     * owed before anything reads `wet`.
     *
     * The exposure today is nil and stated so it is not overstated: NOTHING
     * READS THIS ARRAY YET. It has no effect on walkability, movement cost,
     * pathing or rendering, so a divergence in it could not change any other
     * hashed quantity. That stops being true the moment the first reader
     * lands, and the debt has to be paid before it does. */
    uint8_t *wet;
    /* THE TIDE'S CLOCK, MOVED HERE FROM `sim_t`.
     *
     * It sat in the sim because it is a clock rather than terrain, and that
     * reading is still true -- this struct is the world and a
     * clock is not a place. IT MOVED ANYWAY, and the reason is `wet`.
     *
     * `wet` IS tide state and it belongs in the world, so the tide was split
     * across two structs. `save_write` takes `const world_t *`, so a save
     * could restore the water and not the clock: reload mid-tide and the map
     * is wet at a waterline the clock does not agree with, resolved by the
     * next sweep in whichever direction it happens to be going.
     *
     * TOGETHER, A HALF-RESTORE IS IMPOSSIBLE BY CONSTRUCTION rather than by
     * anyone remembering. That is what bought the cost of putting a clock in
     * here. */
    tide_t   tide;
    /* WHAT HAS BEEN OBSERVED -- BEHIND THE SEAM.
     *
     * An OPAQUE HANDLE rather than a `uint8_t *`. `struct tw_vis` is defined
     * only in vis.c, so render and designation cannot reach the array even by
     * accident; "no direct reads on those paths" stops being a
     * grep and becomes a compile error. A failing build or a type error beats
     * discipline.
     *
     * Still per-world rather than a file-scope static, because test_sim holds
     * two worlds at once and one static would alias them. */
    tw_vis_t *vis;
    /* ORE LYING ON THE GROUND, per tile. A miner drops its yield on the
     * tile it stood on; nothing consumes it yet.
     *
     * ITS OWN ARRAY, NOT desig's SPARE BITS. desig has six spare bits and they
     * are the wrong place: every reader tests the WHOLE BYTE -- `desig != 0`
     * at nine sites -- so ore in the upper bits would make any_designated()
     * never go false and EV_DESIGNATION_DONE could never fire again. That is
     * the BUILD WALL defect removed earlier, reintroduced by storage
     * layout instead of by a verb. Same failure class,
     * direction. The comment above about versioning one array at a time is
     * what this array is for.
     *
     * uint8_t, and it CLAMPS AT 255 rather than wrapping -- the ceiling is
     * a safety limit, not a mechanic, and a wrap turns a heavily worked tile's
     * pile into near-zero silently. Saturation is counted in sim_t so it is
     * visible rather than silent; the largest pile measured in a 20000-tick
     * run is 7. */
    uint8_t *ore;
    /* THE CHANNEL NETWORK AS DATA, not merely incised into a
     * file-static height field and discarded. Non-zero where `carve_channels`
     * cut; the value is the bed depth it cut to, so the mark carries what the
     * carve knew rather than only that it happened.
     *
     * NOT HASHED AND NOT SAVED AT FIRST, DELIBERATELY, AND THE DEFERRAL HAD A
     * TRIGGER RATHER THAN A HOPE: hashing it re-baselines every fixture, and
     * saving it matters only once a load can restore a world whose channels
     * something reads. THE CONDITION: the first system that READS `chan` at
     * runtime -- rather than at generation -- makes both owed.
     *
     * THE TRIGGER FIRED, AND HALF THE DEBT IS PAID. The renderer's sediment
     * levees read it, so it is SAVED from schema 17 (save.h); without that a
     * loaded colony draws no banks. It is STILL NOT HASHED, and that is the
     * half the trigger did not actually earn: nothing in the SIM reads it, so
     * a divergence in the marks changes a picture and cannot change play. The
     * trigger for the other half is a sim rule that reads `chan`. */
    uint8_t *chan;
    uint32_t seed;
    /* THE THREE SITE INPUTS, here for the same reason `seed` is: they
     * DEFINE this world rather than being an argument to one call.
     *
     * AND THAT PLACEMENT WAS FORCED BY THE SEAM, not chosen for elegance:
     * `worldgen_build` has 22 invocations across nine files, so taking the
     * triple as a parameter changes every test and four instruments. */
    site_t   site;
    /* THE SEA THIS ISLAND SITS IN. Tidal range, regime, climate band and
     * island origin belong to a REGION, because resonance and shelf width are
     * properties of a basin -- neighbouring islands must share a tide or the
     * overworld map is the most visibly wrong thing on the screen.
     *
     * IT IS HERE FOR THE SAME REASON `site` IS: it defines this world rather
     * than being an argument to one call, and `save_write` takes a
     * `const world_t *`, so a saved world carries the sea it belongs to.
     *
     * IT IS SAVED AND IT IS NOT HASHED, and that is the `chan` precedent
     * applied deliberately rather than an omission. The site is what every sim
     * rule reads; the region is what the site was DRAWN FROM, so a divergence
     * in it cannot change a tick of play. Hashing it would re-baseline every
     * fixture to guard a provenance record. THE TRIGGER FOR THE OTHER HALF is
     * the first sim rule that reads `region` -- the same sentence `chan` has
     * carried, and for the same reason. */
    region_t region;
    /* THE FALL. Set when a roster that
     * existed reaches zero living pawns; never cleared. IN world_t FOR THE
     * SAME REASON THE TIDE'S CLOCK IS: save_write takes const world_t*, so
     * a fallen world's save carries its fall and a half-restore is
     * impossible by construction. sim_tick honours it by refusing pawn
     * simulation while the tide sweeps on -- the tide is the protagonist
     * and does not stop for grief.
     *
     * Hashed at byte 3 of the tide scalar fold (previously reserved-zero);
     * persisted at byte 3 of the save's scalar block (same reservation) --
     * schema 6, whose migration is ABSENCE: zero is the
     * true fall value of every older file. Combined-hash only, like the
     * other scalars. */
    uint8_t  fall;
    /* THE BELL. Non-zero while the player has the
     * colony recalled: every pawn drops work and heads for safety. Player
     * state, not tide state, and not derived from anything.
     *
     * IN world_t FOR THE FALL FLAG'S REASON, one step stronger. `sim_t` IS NOT
     * IN THE SAVE PAYLOAD AT ALL, so recall stored there would not survive a
     * load -- and a reload that silences a bell the player rang is a defect the
     * player would blame on the bell. world_t is what save_write serialises.
     *
     * NO SCHEMA BUMP, AND THAT IS CHECKED RATHER THAN HOPED. A bump was costed;
     * the tide's scalar block already carries a RESERVED 32-BIT
     * WORD at bytes 20..23 (`tide_store` writes `put32(&out[20], 0u)`), so this
     * rides byte 20 exactly as the fall flag rides byte 3 -- written by save.c
     * AFTER tide_store, at a fixed offset the candidate slice never moves.
     * The fall flag is the precedent for non-tide world state riding that
     * block. A pre-bell schema-7 file has byte 20 zero, which is the true
     * recall value of every file written before the bell existed, so the
     * migration is ABSENCE -- the same argument schema 6
     * made for `fall`.
     *
     * THE DEBT THIS TAKES ON, named rather than discovered: the block is called
     * the TIDE's scalars and now carries two pieces of world state that are not
     * the tide's. That name is becoming a lie one byte at a time, and the third
     * such rider should move the block's name rather than add to it.
     *
     * HASHED, because a hash which
     * does not cover what a change added prints agreement about everything
     * except the new thing. Recall changes where pawns walk, so a host/device
     * divergence in it would show as divergent positions later rather than as
     * the state that diverged. */
    uint8_t  recall;
    /* THE PER-PAWN RELEASE BANDS -- the first per-pawn state ever to enter
     * the world, and therefore the save.
     *
     * WHY IT IS HERE AND NOT IN `sim_t`, WHICH IS WHERE PAWNS LIVE. `sim_t` is
     * not in the save payload at all. `recall` is in `world_t` for exactly that
     * reason -- the bell must survive a reload -- and the release band puts the
     * RELEASE CONDITION on the other side of the same seam. Split them and a
     * load leaves the bell ringing with every release band gone: the colony
     * either never returns or returns at once, and NEITHER IS "each returns as
     * their own ground clears".
     *
     * FIXED 32, TAKEN KNOWINGLY. The roster is 7 and the bound
     * is under review, so this is mostly slack. A fixed array SURVIVES ANY
     * RE-BASE DOWNWARD as slack and costs a migration only if the roster GROWS
     * past 32; the alternative, a length-prefixed field, would be the FIRST
     * variable-length element in a payload that is fixed-offset everywhere.
     * Slack in a fixed format beats a novelty on a seven-step chain.
     *
     * DO NOT READ THIS AS A PATTERN. This fixes ONE FIELD'S LAYOUT and
     * deliberately does not fix how per-pawn state is stored in general. Pawn
     * health, hunger and fatigue each
     * arrive with their own migration and may choose differently. */
    uint8_t  recall_band[WORLD_MAX_PAWNS];
    /* SURFACE MOISTURE. See MOISTURE_MAX above for why this is a
     * quantity rather than a strip, why it is not in the hashed array list
     * yet (measure before choosing), and why it is not hydroperiod. */
    /* INLINE, NOT ARENA-ALLOCATED, AND THAT IS A MEASURED CHOICE RATHER THAN
     * an inconsistency with the five pointers above.
     *
     * THE ARENA IS THE DEVICE'S MEMORY BUDGET (512 KB) and it is nearly spent:
     * the fixture harness holds FOUR worlds at once and already reaches
     * the fixture harness holds FOUR worlds at once and already reaches
     * 516,096 of 524,288 bytes. `test_save.c` records why that matters --
     * "a FIFTH does not fit ... raising it so a host test passes would be
     * moving a number to improve an output." A sixth per-tile ARENA array
     * per world overflows it and `save_read` segfaults on a NULL destination.
     *
     * IN THE GAME the cost is the same either way -- 9,216 bytes, 1.8% of the
     * arena, taking one world plus subsystems from 62.1% to 63.9%. INLINE
     * moves it out of the arena and into the struct, which the test harness
     * can afford and the device does not notice.
     *
     * AND IT IS ZERO-INITIALISED BY BEING INLINE IN A STATIC `world_t`, which
     * is what the five arena arrays need explicit memsets for. */
    uint8_t  moisture[WORLD_CELLS];
    uint32_t moisture_phase;
    /* THE MOON, AND IT IS WORLD-SCOPED.
     *
     * Ticks into the lunar month, 0 .. WORLD_MOON_TICKS-1, advanced once per
     * tick by `tide_tick` -- the one writer, as `phase` is.
     *
     * WHY IT LIVES HERE AND NOT ON `site_t`. A day's length is world-scoped
     * and so is the sky; the TIDE REGIME is the site's. The moon is
     * what the two share: it is the same moon over every island, and what each
     * site does with it -- how big the spring is, how fast the water runs --
     * is the site's own amplitude. Putting it on the site would have said
     * "this island has its own moon", which is the same error with a different
     * noun. `site_spring_at_moon` is where the two meet.
     *
     * SPRINGS AT FULL AND AT NEW, which is why the illumination and the
     * spring rhythm are the SAME number read two ways: syzygy is when sun and
     * moon pull together, and it happens twice a month. So the brightest night
     * of the month and the darkest night of the month both carry the biggest
     * water, and nothing had to be invented to make the dark spring night the
     * worst night in the game.
     *
     * HELD RATHER THAN DERIVED FROM `tick`. `tick % WORLD_MOON_TICKS` would
     * give the same answer today and would be a second definition of the
     * clock the moment anything -- a scenario, a loaded save, a site with a
     * different day -- moved one of the two. It is hashed and saved, like
     * `phase`, for the reason `phase` is. */
    uint32_t moon;
    /* The stored prop layer (PROP_*). Inline for the arena reason above. */
    uint8_t  prop[WORLD_CELLS];
    /* WOOD lying on a tile, the partner of `ore` (which is stone). */
    uint8_t  wood[WORLD_CELLS];
    /* CLAY and REED lying on a tile. */
    uint8_t  clay[WORLD_CELLS];
    uint8_t  reed[WORLD_CELLS];
    /* COCKLES and SAMPHIRE lying on a tile: the food. */
    uint8_t  cockle[WORLD_CELLS];
    uint8_t  samphire[WORLD_CELLS];
    /* Tides counted toward a pit silting back or stubble growing back. */
    uint8_t  regrow[WORLD_CELLS];
    /* Where the sea left what it took: nonzero on a tile drift washed up on,
     * counting down one per high tide. The renderer draws debris there. */
    uint8_t  strand[WORLD_CELLS];
    /* THE GROUND CLASS OF A TILE (GROUND_*), where it is more than open
     * ground. DERIVED, NOT SAVED OR HASHED: `worldgen_ground` rebuilds it
     * from the site, the heights and the sea, none of which play changes,
     * at generation and again on load. Inline for `moisture`'s reason. */
    uint8_t  ground[WORLD_CELLS];
    /* WHERE WORLDGEN WOKE THE COLONY, leader first. Only an ORDER for
     * `sim_init`, which still reads the K_PAWN tiles: a tile listed here that
     * is no longer K_PAWN is skipped. Not saved -- the sim holds pawns after
     * init. `spawn_n` 0 means "no order, scan K_PAWN tiles". */
    int32_t  spawn[WORLD_MAX_PAWNS];
    uint8_t  spawn_n;
    /* FRESH WATER: WHERE IT COMES OUT OF THE GROUND.
     *
     * A short LIST rather than a per-tile band, because there are at most
     * `WORLD_MAX_SEEPS` of them on an island and a byte per cell to say "no"
     * 16,000 times is 16 KiB of nothing. Every reader wants the same two
     * questions -- where is the nearest one, and is this one drinkable -- and
     * both are a walk over a list of sixteen.
     *
     * `spoil` COUNTS HIGH TIDES until a seep the sea got into is drinkable
     * again. It is the part of this that changes during a run and outlives a
     * tide, and it is why the list is in the save (schema 23) rather than
     * rebuilt from the seed: the tiles could be rebuilt, the salt in them
     * could not.
     *
     * `touched` IS A WITHIN-TIDE ACCUMULATOR: did the sea reach this
     * seep at ANY tick since the last high water, not only at the exact tick
     * the tide turns. A flood front takes ticks to cross the ground
     * (`TIDE_EDGE_TICKS`, tide.h) and the ebb that follows a spring peak is
     * unpaced, so a seep just inside the reach of a spring tide could be
     * sampled dry at the instant `seep_spoil` used to check and wet on every
     * tick around it -- ~238,000 ticks (seed 1234) were measured where the
     * old instant-only check spoiled nothing at all. It rides bit 0x80 of
     * `seep_spoil`'s own byte in the save (`save.c`) rather than moving the
     * schema: `seep_spoil` never uses that bit, since it counts at most
     * `SIM_SEEP_CLEAR_TIDES`. A colony resumed mid-tide has to see the same
     * touch a colony that was never saved would have -- `test_saveload`
     * caught it not doing so before this byte was found for it. */
    int32_t  seep[WORLD_MAX_SEEPS];
    uint8_t  seep_n;
    uint8_t  seep_spoil[WORLD_MAX_SEEPS];
    uint8_t  seep_touched[WORLD_MAX_SEEPS];
    /* THE ARCHIPELAGO THIS ISLAND IS ONE OF, AND THE REASON IT IS HERE
     * IS THAT THE RECORD MUST NOT BE DECORATIVE.
     *
     * `overworld.h` held this record out of `world_t` on purpose while nothing
     * read it and no file carried it: "an 8 KiB array of sites that no rule
     * reads and no file carries is a decorative shape".
     * about". Both halves are now false. The run's `site` above is INSTALLED
     * from `over.site[over.home]`, so the tide and the land a colony plays are
     * the world's rather than a default's; the save serialises the whole
     * record (schema 19), so the world persists and a later run can return to
     * it; and the chart draws this and nothing else.
     *
     * 12 KiB against a `world_t` that was already 130. Inline rather than
     * arena-allocated for `moisture`'s reason one step stronger: the fixture
     * harness holds four worlds and the arena is nearly spent.
     *
     * IT IS SAVED AND IT IS NOT HASHED, which is `region`'s sentence applied
     * to a bigger record and for the same reason. The SITE is what every sim
     * rule reads and `world_hash` folds it; the overworld is what that site
     * was DRAWN FROM, and no tick of play reads another island. Folding it
     * would re-baseline every fixture to guard a provenance record. THE
     * TRIGGER for the other half is the first sim rule that reads another
     * island -- travel or a ruin. The ARM/x86 check does not
     * wait for that: `overworld_hash` is compared directly, so a generator
     * that diverged across the two architectures is caught by an instrument of
     * its own rather than by this one. */
    overworld_t over;
} world_t;

#define WORLD_ORE_MAX 255u


/* HOW MUCH OF THE DISC IS LIT, 0..WORLD_MOON_FULL, at a given phase.
 *
 * TRIANGULAR, NOT THE REAL COSINE, because the sim is integer-only and a
 * cosine table would buy a shape nobody can see on a 3.5" panel. What it must
 * get right is the ORDER -- dark, brightening, full, dimming, dark -- and the
 * two extremes landing on the two syzygies, which is what couples it to the
 * spring tide.
 *
 * AT THIS COMPRESSION THE MOON MOVES WITHIN ONE NIGHT, and that is stated
 * rather than hidden: a night is an eighth of this month, so the moon visibly
 * waxes or wanes between dusk and dawn, exactly as the tide visibly runs
 * within one day. A night that opens workable can close, which is the same
 * lesson the tide already teaches. */
unsigned world_moon_light_at(uint32_t moon);
unsigned world_moon_light(const world_t *w);

/* THE MOON AT THE START OF TIDE CYCLE `cycle`, wound forward or back from the
 * one the world is holding. The tide asks about cycles it has not reached
 * yet (`tide_ticks_to_cover` looks a spring period ahead), so this has to
 * answer for the future as well as for now. */
uint32_t world_moon_at_cycle(const world_t *w, uint32_t cycle);

/* Ticks of cycle 0 already gone when the run began. Read back off the moon,
 * which is new at tick 0, so it needs no field in the save and a file from
 * before the per-site start reads 0, which is what its run did. */
uint32_t world_tide_start_phase(const world_t *w);

/* Allocates from the arena. Call arena_reset() first if re-initialising.
 * Returns false if the arena cannot satisfy it -- refusing to start beats
 * dying halfway through init. */
bool world_init(world_t *world, uint32_t seed);

/* INSTALL A SITE AND ITS SEA, OR REFUSE THEM.
 *
 * THE SANCTIONED WAY IN, and the reason it exists is that the sampler
 * refuses the cells the matrix excludes. The
 * physical predicate is `site_check`'s -- relief must exceed the tidal range
 * or the site is underwater -- and a generator that hands over a
 * record failing it gets NOTHING INSTALLED and a reason back. A clamp here
 * would turn a sampler defect into a playable world that is quietly wrong,
 * which is the shape this whole chunk exists to retire.
 *
 * `region` may be NULL, meaning "keep the sea this world already has": a
 * jittered site still belongs to the sea it was drawn from.
 *
 * ASSIGNING `world->site` DIRECTLY STILL COMPILES, and that is deliberate
 * rather than a hole. `tests/test_site.c` sweeps relief past the predicate's
 * bounds on purpose -- it measures what the GENERATOR does across the whole
 * axis, including at sites the sampler would never produce -- and a setter
 * that could not be bypassed would delete that measurement. The refusal is on
 * the path the game and the generator take; the white-box tests say when they
 * are leaving it. */
site_check_t world_set_site(world_t *world, const site_t *site,
                            const region_t *region);

/* FNV-1a over every array, in a fixed order. The determinism instrument:
 * the compile-time tests and the tick gate both compare these. */
uint32_t world_hash(const world_t *world);

/* THE SAME STATE, HASHED PER ARRAY. Diagnostic only -- `world_hash` is
 * unchanged and remains what anything compares.
 *
 * WHY IT EXISTS: `make check-device` reduces the whole world to ONE NUMBER, and
 * that number now covers kind, desig, ore, band and visibility, over a
 * generator that is new. A divergence would be one number differing with at
 * least four candidate causes -- band arithmetic, the seen array, the
 * visibility fold, or the generator's RNG use -- and NOTHING ON THE DEVICE
 * COULD NARROW IT: the dump tools are host-side, so there is no ASCII to diff,
 * and the only remaining move is bisecting by rebuild.
 *
 * The project has already paid for the opposite: `sim_hash` was widened to
 * cover `jobs_done` and `grade_sum` because a single number could pass while
 * the platforms disagreed. **Widening made it catch more; splitting the print
 * makes it say what it caught.**
 *
 * Fills SIX: kind, desig, ore, band, visibility, WET. Each folded
 * independently from the same offset, so a matching pair means that array
 * agrees.
 *
 * `wet` WAS ADDED TO THE SPLIT AFTER IT JOINED THE COMBINED HASH. It got the widening and not the splitting, and the gap is the one
 * this comment describes: a host/device disagreement in `wet` alone printed
 * five AGREEING parts and one differing total, which reads as a defect in the
 * hash function rather than as a divergence in the tide. The tide needs
 * per-array hashes AND coverage; it had both, but not as
 * the same thing.
 *
 * THE TIDE'S SCALARS ARE STILL COMBINED-ONLY, deliberately. `waterline`,
 * `dir`, `sweeping`, `clock`, `sweeps` and `candidate_n` are six small
 * numbers, not an array, and a part folding all of them would say "something
 * in the tide's state" -- which is what the combined hash already says.
 * Splitting exists to name WHICH ARRAY, and they are not one. */
#define WORLD_HASH_PARTS 15
void world_hash_parts(const world_t *world, uint32_t *out);

/* THE PAYLOAD'S ARRAYS, ENUMERATED ONCE, AND VISIBLE TO THE PRINT SITES.
 *
 * `WORLD_PART_FIELDS` is DERIVED from `WORLD_BYTE_ARRAYS` plus `vis`, so there
 * is one list and one explicit special case rather than two lists that can
 * drift apart. `vis` cannot join the byte list: the handle is opaque, so there
 * is no pointer for a generic fold -- the seam working rather than an
 * exception to it.
 *
 * IT LIVES IN THE HEADER BECAUSE THE PRODUCER WAS NOT THE PROBLEM. An earlier
 * version bound array to index inside `world.c` and left BOTH PRINT SITES
 * positional against a hardcoded label string. Reordering the list then moved
 * every value correctly, passed the count guard, passed `make check`, agreed
 * on every hash -- and attached the wrong NAMES. That defect was caught once
 * by eye and was still reachable by the same move an hour after its fix.
 *
 * AND THE LABEL STRING WAS DUPLICATED ACROSS THE TWO HALVES OF THE GATE.
 * `main.c` is the device side, `tools/simhash.c` the host side, and
 * `check-device` COMPARES VALUES, NOT LABELS. Update one string and not the
 * other and the two platforms print different names for the same numbers,
 * agree perfectly, and the gate reports AGREE: a parallel copy and a hash
 * that misses what it should, in the one place this project has been burned by both.
 *
 * So the label and the value now come from the same list: `WORLD_PARTS_FMT`
 * builds the format string from the field names, `WORLD_PARTS_ARGS` builds the
 * argument list from the same names through the enum. Neither print site
 * spells a label. */
/* SURFACE MOISTURE. PER-TILE, and it is the QUANTITY
 * rather than the depiction: damp ground is one consumer of it.
 *
 * IT IS A QUANTITY AND NOT A STRIP so that it accounts for systems not yet
 * built, which include rain, evaporation, heat, drainage, etc. Sources and
 * sinks, with damp reading the result.
 *
 * HASHED, DECIDED ON A MEASUREMENT AND NOT BY ANALOGY. It is in
 * `WORLD_BYTE_ARRAYS`, so `world_hash` folds it and it gets its own part.
 * `save.c` does NOT use that list, so SAVED and HASHED stayed independent
 * choices and this one was made on its own evidence.
 *
 * FACING IS THE PRECEDENT AND ITS REASON DID NOT TRANSFER, WHICH IS THE WHOLE
 * POINT. Facing was left unhashed because "the headless scenario never calls
 * `sim_set_leader`, so facing is CONSTANT ZERO in the only run the hash covers
 * -- hashing a field that CANNOT VARY buys nothing." MOISTURE IS NOT CONSTANT:
 * 526 partial tiles ranging 3..8 at 4,000 ticks, and the part differs between
 * tick counts. A successor reaching for "facing wasn't hashed, so this needn't
 * be" meets the TEST rather than the conclusion.
 *
 * AND IT MUST LAND AFTER THE SAVE CARRIES IT, NOT BEFORE. Hashing a field the
 * save does not carry breaks round-trip identity BY CONSTRUCTION: a load
 * returns a world whose moisture is zero. Applying this first is exactly what
 * `make check` refused.
 *
 * IT IS NOT HYDROPERIOD. Hydroperiod is a per-BAND constant feeding the
 * ground classes; this is per-TILE and dynamic. Two quantities about water. */
#define MOISTURE_MAX 8u

/* TICKS PER UNIT LOST -- and the UNIT of this constant is the whole reason it
 * is shaped this way.
 *
 * INTEGER BY CONSTRUCTION. The sim has no floats, and
 * there is not one in `src/sim/`. A per-substrate DRAINAGE would naturally be
 * written as a fraction -- sand 2x faster, mud 0.5x -- so the table holds TICKS
 * instead: draining faster is FEWER ticks, holding water is MORE. The precedent
 * is `SIM_WATER_MOVE_MULT`, an integer multiplier on a TICK COUNT.
 *
 * PLACEHOLDER, BUT CHOSEN ON A MEASUREMENT RATHER THAN PICKED. FALSIFIES
 * IF: ground is still visibly damp when the next tide arrives (too slow), or
 * dry before the player has walked out of shot (too fast). NO THRESHOLD -- both
 * falsifiers are the named observer's eye.
 *
 * WHY 400 AND NOT 90, AND THE RELATIONSHIP IS THE REUSABLE PART. The decay pass
 * is SYNCHRONOUS: every drying tile steps together, so tiles that left the water
 * at the same moment stay equal forever. The tide recedes BAND BY BAND, so each
 * band is a COHORT -- and how many cohorts are visible at once is how many band
 * steps fit inside one full dry.
 *
 * MEASURED over 20,000 ticks at seed 1234, counting distinct non-zero levels
 * coexisting anywhere on the map:
 *
 *     DRY_TICKS   full dry    levels at once
 *        90         720           3          <- one band step: cohorts collapse
 *       200        1600           4
 *       400        3200           6          <- about four band steps
 *       800        6400           5          <- re-wetted before it can dry
 *
 * IT IS NOT MONOTONIC. Too fast and the ground is dry before the next band
 * leaves the water; too slow and the next tide saturates it again first. The
 * peak is where a full dry spans several band steps, and the neap step is
 * ~750 ticks.
 *
 * AND 6 IS NOT A COINCIDENCE WORTH LEANING ON: it is the same order as the 6-8
 * rankable brightness steps the panel affords. A
 * value that produces THREE levels would leave a render able to draw eight
 * showing a two-tone strip.
 *
 * LEVEL COUNT IS A PROXY AND THIS NUMBER WAS CUT ON IT. SAY SO. The
 * OBJECTIVE is "reads as ground drying", and that is the named observer's, not
 * a count. 400 was chosen because it stops the simulation supplying less
 * variation than the renderer can draw -- a floor, not a target. A SUCCESSOR
 * TUNING THIS UPWARD FOR MORE LEVELS WOULD BE OPTIMISING THE PROXY.
 *
 * AND THE PEAK BELONGS TO THE TIDE, NOT TO THIS CONSTANT. It sits where a
 * full dry spans several band steps, and the neap step is ~750 ticks.
 * IF THAT STEP MOVES, THIS NUMBER IS WRONG AND NOTHING WILL ANNOUNCE IT --
 * every hash still matches, every test still passes, and the ground quietly
 * stops grading.
 *
 * SUBSTRATE HOOK. Substrate is built as a site input but not yet read here. When it lands
 * this becomes a table indexed by it -- sandy flats drain fast, muddy flats
 * hold water -- and the shape does not change, only the row count. */
#define MOISTURE_DRY_TICKS 400u

/* HOW LONG THIS TILE HOLDS WATER, IN TICKS PER UNIT LOST.
 *
 * THE SCAFFOLDING, AND ITS WHOLE PURPOSE IS ONE RULE: THE SINK MUST NEVER
 * READ `band[]`.
 *
 * Dampness must not deteriorate along band lines. The stripe is
 * a QUANTISATION artefact rather than a distance one -- `band` is the only
 * elevation this world has, so anything keyed to it dries in steps the width of
 * a band.
 *
 * THE SOURCE MAY READ `band` AND MUST: that is the tide arriving, and a tile is
 * submerged when the waterline passes its band. THE SINK MAY NOT. Drying is a
 * property of the GROUND -- what it is made of and how it sits -- not of how
 * far the sea got.
 *
 * STUB -- A NAMED ACCESSOR, NOT AN INLINE CONSTANT.
 * Today it returns the one rate for every tile. Its callers already ask
 * per-tile, so sub-band relief lands as a CHANGE OF BODY and not a change of
 * shape: the pass, the call site and the units all stay.
 *
 * WHAT IT BECOMES, and both are already designed and unbuilt:
 *   - SUBSTRATE -- sandy flats drain fast, muddy flats hold water.
 *   - SUB-BAND RELIEF -- ridges drain in the top centimetres while hollows stay
 *     pooled. Wetland references describe salt pannes
 *     and pools in "poorly-drained depressions", hummocks and hollows, "ridges
 *     and pools".
 *
 * AND IT NEEDS SOMETHING TO PLUG INTO. Landform elevation does NOT
 * on its own end the stripe: bands computed from landform are still BANDS.
 * Height must arrive at finer resolution than a band or this accessor has
 * nothing to vary on.
 *
 * FALSIFIES IF: a per-tile rate makes drying read as noise rather than as
 * ground -- at which point the variation wants a source with structure, which
 * is what relief is for. */
/* A REAL FUNCTION AND NOT AN INLINE STUB, deliberately: it exists to GROW A
 * BODY, and an inline returning a constant folds away -- which also means the
 * zero guard at its call site reads as dead code to every static analyser
 * looking at today's return value rather than tomorrow's. */
uint32_t moisture_retention(const world_t *w, int tile);

/* `height` IS DELIBERATELY ABSENT: it is `uint16_t` and every fold and
 * memset over this list passes `WORLD_CELLS` as a BYTE LENGTH. The width
 * assert below makes joining it a build failure. */
#define WORLD_BYTE_ARRAYS(X) X(kind) X(desig) X(ore) X(wet) X(moisture) \
                             X(prop) X(wood) X(clay) X(reed) X(regrow) X(strand) \
                             X(cockle) X(samphire)
#define WORLD_PART_FIELDS(X) WORLD_BYTE_ARRAYS(X) X(height) X(vis)

/* Part indices by name. `vis` is last because the list puts it last. */
#define TW_ENUM_ONE(field) TW_PART_##field,
enum { WORLD_PART_FIELDS(TW_ENUM_ONE) TW_PART_COUNT };

/* THE BAND, DERIVED. The single reader of `height` for anyone asking
 * a COHORT question -- the tide floods by band, so "which band" stays a real
 * question and this is where it is answered.
 *
 * CLAMPED AT THE TOP, and the clamp is inherited rather than introduced:
 * `bands_from_heights` clamped the same way before this existed. The cost
 * is 6 to 10% of land in one band that is 27 to 46
 * heights deep, drawing no cliff faces because the renderer reads band DIFFERENCES. */
static inline uint16_t world_band_count(const world_t *w)
{
    return site_band_count(&w->site);
}

/* THE BAND, DERIVED AT THIS SITE'S SCALE.
 *
 * RETURNS `uint16_t`, NOT `uint8_t`. A band count of 160 does not fit a byte,
 * and the old return type would have truncated silently at exactly the site
 * class the per-site band count exists to make work. The width change is what makes
 * every caller a compile error rather than a wrong number.
 *
 * THE CLAMP IS AT THE SITE'S OWN COUNT rather than at a global sixteen. The
 * fixed clamp cost 53% of a HIGH-relief map in one band,
 * drawing no cliff faces because the renderer reads band DIFFERENCES -- and that is
 * the number this is meant to move. */
static inline uint16_t world_band(const world_t *w, int tile)
{
    unsigned units = (unsigned)site_band_units(&w->site);
    unsigned top   = (unsigned)site_band_count(&w->site) - 1u;
    unsigned b     = (unsigned)w->height[tile] / units;

    return (uint16_t)((b > top) ? top : b);
}

/* SLICK ROCK: weed-covered rock on a rocky shore's mid and low
 * bands, its gullies and its pools, worst underfoot once the water has just
 * left it. The bare high shore above the weed is not slick. */
static inline bool world_slick_rock(const world_t *w, int tile)
{
    uint8_t g = w->ground[tile];

    return ((g == (uint8_t)GROUND_SLICK) || (g == (uint8_t)GROUND_GULLY) ||
            (g == (uint8_t)GROUND_POOL)) &&
           (w->kind[tile] == (uint8_t)K_FLOOR);
}

/* AUTHORING AT BAND GRANULARITY, for sculpted scenarios and tests.
 *
 * IT PUTS THE TILE ON A BAND BOUNDARY, so a sculpted world has NO SUB-BAND
 * RELIEF -- which is what "I want this tile at band 8" means and is the honest
 * translation of the constants that used to be written straight into `band[]`.
 * `ARENA_LOW`, `ARENA_SAFE`, `POCKET_BAND`, `POCKET_WALL_BAND` and
 * `C9_PATCH_BAND` are those constants; they are CONVERTED here rather than
 * carried, because under a finer field the same integer would mean a fraction
 * as much with every test still running. */
static inline void world_set_band(world_t *w, int tile, unsigned band)
{
    w->height[tile] = (uint16_t)(band * (unsigned)site_band_units(&w->site));
}

/* HOW FAR A PAWN STANDING ON `tile` REVEALS. THE ONE PLACE THE TWO
 * CALLERS AGREE, so the rule cannot drift between the migration's fill and the
 * per-tick presence mark.
 *
 * IT EXISTS BECAUSE `vis.h` CANNOT SEE A `world_t` -- the include runs
 * site.h -> world.h -> vis.h, so the seam takes two scalars and this is where
 * the fields are read. Deriving the pair at each call site instead is the
 * duplicate-definition class, one level up from the constant.
 *
 * THE BAND IS NOT INVOLVED, BY DESIGN. Sight is metres of
 * elevation; a band is a unit of TIDE. */
static inline int world_sight_radius(const world_t *w, int tile)
{
    return fog_radius_for_height(w->height[tile], w->site.relief_m);
}

/* A COUNT MISMATCH IS A BUILD FAILURE, not a wrong number at runtime. Add a
 * field without bumping WORLD_HASH_PARTS and `out` is overrun; bump it without
 * adding a field and a part is left uninitialised. A negative-size typedef
 * because the build is -std=c99 and `_Static_assert` is C11. */
typedef char tw_parts_count_check[(WORLD_HASH_PARTS == TW_PART_COUNT)
                                  ? 1 : -1];

/* EVERY FIELD IN `WORLD_BYTE_ARRAYS` IS ONE BYTE PER CELL, ENFORCED.
 *
 * THE LIST'S NAME WAS THE ONLY GUARD AND A NAME IS NOT A CONTROL. Both folds
 * pass `WORLD_CELLS` as a LENGTH, and
 * `world_init`'s memsets do the same. Point any of them at a field wider than a
 * byte and they cover THE FIRST HALF and return a perfectly stable, perfectly
 * wrong answer. Every determinism check passes; half the data is outside the
 * property those checks exist to prove.
 *
 * A WIDER FIELD IS WHERE THAT BECOMES REACHABLE. `WORLD_CELLS` has meant both
 * "how many tiles" and "how many bytes" for the whole life of this project and
 * the two have never diverged, because every per-tile world array has been
 * `uint8_t`. A `uint16_t` height field is where they come apart, and NONE of
 * the sites that used the second meaning will say so.
 *
 * SO A WIDER FIELD MUST NOT JOIN THIS LIST -- it is folded separately, with its
 * own explicit length -- and this refuses to build if one does. Negative-size
 * typedef rather than `_Static_assert` because the build is `-std=c99`, the
 * same construction the count check above already uses.
 *
 * THE CORRECT IDIOM ALREADY EXISTS TWO FILES AWAY: `path.c` and `conn.c`
 * allocate `WORLD_CELLS * sizeof(uint16_t)`. It has simply never been used for
 * a field of `world_t`. */
#define TW_WIDTH_ONE(field) \
    typedef char tw_byte_width_##field[(sizeof(((world_t *)0)->field[0]) == 1u) \
                                       ? 1 : -1];
WORLD_BYTE_ARRAYS(TW_WIDTH_ONE)
#undef TW_WIDTH_ONE

/* THE READOUT, label and value from one place. Used by `tools/simhash.c` and
 * by `main.c --simhash`, which are the two halves `check-device` compares. */
/* THE SEPARATOR LEADS rather than trails, so the line has no trailing space.
 * This output is recorded verbatim and compared between host and
 * device -- trailing whitespace is the kind of thing an editor strips out of a
 * recorded line and a live run then fails to match. */
#define TW_PART_FMT(field) " " #field "=%08X"
#define TW_PART_ARG(field) , parts[TW_PART_##field]
#define WORLD_PARTS_FMT  WORLD_PART_FIELDS(TW_PART_FMT)
#define WORLD_PARTS_ARGS WORLD_PART_FIELDS(TW_PART_ARG)

static inline int world_idx(int col, int row) { return (row * WORLD_W) + col; }

/* REVEAL WHAT THE CAMP HAS ALREADY SEEN: every `K_PAWN` tile plus one presence
 * radius, through `vis_mark_radius`.
 *
 * IT LIVES HERE BECAUSE IT NEEDS BOTH SIDES. It reads `kind` and marks `vis`,
 * and `vis.h` cannot take a `world_t` without cycling on this header.
 *
 * ONE FUNCTION, TWO CALLERS BY DESIGN, AND BOTH ARE NOW WIRED. Its first is
 * the schema 4->5 migration. Its second is run-start visibility, which
 * the fog design decides is the spawn footprint plus one radius through the
 * same marking path a walking pawn uses. That second caller landed with fog
 * (`worldgen.c`, end of `worldgen_build`), replacing the `vis_mark_all` that
 * made the first-sight clause unsatisfiable by construction.
 *
 * IT MOVED EVERY RECORDED SIMHASH, which is why it waited for its own change
 * rather than riding the schema's: `vis` is folded into `world_hash`, so
 * run-start visibility is part of the determinism surface and a device run is
 * owed against the new values.
 *
 * WHY `K_PAWN` IS THE RIGHT DATA. It is written once, in `worldgen.c`, at
 * never updated -- so it is the spawn footprint, not where pawns are now. That
 * is exactly what makes it sound for a migration: a pawn BEGAN on that tile,
 * therefore a pawn HAS BEEN on it, which is what "observed" now means.
 * It under-claims -- those pawns walked further and the file never held where
 * -- and the colony re-reveals by moving, so the error corrects itself. */
/* FIRST TIDE: when worldgen recorded a spawn order, only the LEADER's spawn
 * (`spawn[0]`) is revealed -- the others are strangers nobody has seen yet.
 * A world with no spawn order (hand-built, or an old save) reveals every
 * K_PAWN tile as before. */
void world_reveal_spawns(world_t *world);

/* ONE COLONIST SEES FROM WHERE IT STANDS.
 *
 * THE ONE PATH PRESENCE TAKES, and it does BOTH halves of observing in one
 * call: the tiles go into `p`'s own knowledge and what they look like
 * right now goes into the colony's memory of them. Splitting the two
 * across call sites is how the map and the memory would come apart -- ground
 * that is known and remembered as nothing, drawn as an empty tile that is not
 * fog and not the world either.
 *
 * IT LIVES HERE BECAUSE IT NEEDS BOTH SIDES, exactly as `world_reveal_spawns`
 * does: it reads `kind`, `prop`, `desig`, `wet` and `moisture`, and writes
 * `vis`, and `vis.h` cannot take a `world_t` without cycling on this header.
 *
 * `route` IS `TW_ROUTE_DIRECT` FOR EVERY CALLER TODAY and the parameter is
 * still here, because `found_news` tells one colonist where a stranger has
 * been WITHOUT anyone having walked it -- knowledge arriving by mouth, at a
 * site that looks exactly like presence. Passing the route makes the two
 * distinguishable in the record rather than merged by convenience. */
void world_observe(world_t *world, int pawn, int tile, int radius, int route);

/* WHAT THE COLONY REMEMBERS OF A TILE. The renderer's read.
 *
 * FOR OBSERVED GROUND THIS IS THE WORLD, because `world_observe` refreshes it
 * every tick a colonist is in range -- so there is no "is it fresh" branch
 * anywhere and no second drawing path. For remembered-but-unwatched ground it
 * is what was last seen: a dug-out clay bed still reads as clay, a silted pit
 * still reads as a pit, the water's edge stays where it was last watched.
 *
 * AND FOR GROUND NOBODY HAS EVER SEEN IT IS ZEROES, which nothing draws --
 * every caller has already asked `vis_seen` and drawn fog. */
tw_memcell_t world_memory(const world_t *world, int tile);

/* REWRITE THE MEMORY OF EVERY TILE THE COLONY KNOWS FROM THE WORLD AS IT IS.
 *
 * ONE CALLER, AND IT IS A MIGRATION. A pre-schema-20 save recorded WHICH
 * ground had been seen and never WHAT IT LOOKED LIKE, so there is no last-seen
 * state in the file to restore. Filling it from the world as loaded says "the
 * colony's memory of everything it knows is correct as of this moment", which
 * is the only claim those files support -- and it is the claim they already
 * made, since the old renderer drew the live world through the fog. */
void world_refresh_memory(world_t *world);

/* THE COLONY NOTES A DECISION IT JUST MADE. One line at the designation call
 * sites; see `vis_remember_desig` for why a mark is not an observation. */
static inline void world_note_desig(world_t *w, int tile)
{
    if ((tile >= 0) && (tile < WORLD_CELLS)) {
        vis_remember_desig(w->vis, tile, w->desig[tile]);
    }
}

/* A PLACE: THE IDLE DESTINATION SET'S MEMBERSHIP RULE.
 *
 * A tile is a place if the player designated it a stockpile, or if ore is
 * lying on it. Those are the only two things in the world that MARK a tile;
 * everything else is undifferentiated. The set is 12-69 and breathes during a
 * run -- 12 stockpile tiles as a floor, ore piles above it appearing as mining
 * drops them and vanishing as hauling collects them).
 *
 * REACHABILITY IS NOT MEMBERSHIP, and that is a decision. A place
 * is a property of the WORLD. Whether a particular pawn can GET to one is a
 * feasibility check on an action, applied at the caller when a chosen
 * destination becomes a walk.
 *
 * WHY THE OTHER READING WAS REFUSED, because both were live in the tree once
 * and a reader will wonder:
 *
 *   The determinism checks evaluate against a single captured set S. If reachability
 *   were membership, S = S(from) and there is no shared set to compare
 *   against -- both checks lose the fixed thing they need.
 *
 *   And a fold that filters by reachability must read POSITION, at which point
 *   "two pawns with different histories chose differently" conflates history
 *   with where they were standing. That is the falsification, word
 *   for word: a pawn standing somewhere else is a different input to a
 *   distance function. Contention moved 1198 -> 1609 on that effect alone,
 *   with no change to job logic. The project has paid for that lesson once.
 *
 * THE TWO READINGS ARE NEARLY INDISTINGUISHABLE TODAY, which is why this
 * needed deciding rather than deduplicating. Roughly 97.6% of walkable cells
 * sit in one connectivity group -- quoted from idle_destination()'s comment in
 * sim.c, NOT measured here -- so filtered and unfiltered
 * return nearly the same set and no test in the tree separates them.
 *
 *   > THE TIDE IS THE SEPARATOR. The tide's mechanism is cutting the map into
 *   > pieces not reachable from one another, and "being cut off" is among what
 *   > the epithet layer is armed from. Under the
 *   > rejected reading the set would collapse per-pawn the moment water lands
 *   > and the recorded number would quietly stop meaning anything.
 *   > Under this one the set is stable and what changes is which members are
 *   > FEASIBLE -- a change in a different quantity, which is a change you can
 *   > see. The same shape as "no pile remains" and any_designated().
 *
 * ONE DEFINITION, DELIBERATELY. This rule was written twice -- scenario.c's
 * counter and idlestats.c's nearest-place scan -- in opposite polarities, and
 * the copy that produced the 12-69 was the one that did not filter while the
 * copy a pawn chose through did. A duplicate inside a measurement instrument
 * fails by CONFIRMING. A later change to
 * what counts as a place shows up as a change in the number rather than as a
 * silent redefinition, and two copies are two places for that change to land
 * in one of. */
static inline bool world_is_place(const world_t *w, int tile)
{
    return (w->desig[tile] == DESIG_STOCK) || (w->ore[tile] != 0u) ||
           (w->wood[tile] != 0u) || (w->clay[tile] != 0u) || (w->reed[tile] != 0u) ||
           (w->cockle[tile] != 0u) || (w->samphire[tile] != 0u);
}

/* The stored prop on a tile (PROP_*), PROP_NONE off the map. */
static inline uint8_t world_prop(const world_t *w, int tile)
{
    if ((tile < 0) || (tile >= WORLD_CELLS)) { return (uint8_t)PROP_NONE; }
    return w->prop[tile];
}

/* How many of ITEM_* lie on a tile. */
static inline uint32_t world_items(const world_t *w, int tile, int kind)
{
    if (kind == ITEM_STONE) { return (uint32_t)w->ore[tile]; }
    if (kind == ITEM_WOOD)  { return (uint32_t)w->wood[tile]; }
    if (kind == ITEM_CLAY)  { return (uint32_t)w->clay[tile]; }
    if (kind == ITEM_REED)  { return (uint32_t)w->reed[tile]; }
    if (kind == ITEM_COCKLES)  { return (uint32_t)w->cockle[tile]; }
    if (kind == ITEM_SAMPHIRE) { return (uint32_t)w->samphire[tile]; }
    return 0u;
}

/* The byte layer holding ITEM_* on every tile, or NULL for ITEM_NONE. */
static inline uint8_t *world_item_layer(world_t *w, int kind)
{
    if (kind == ITEM_STONE) { return w->ore; }
    if (kind == ITEM_WOOD)  { return w->wood; }
    if (kind == ITEM_CLAY)  { return w->clay; }
    if (kind == ITEM_REED)  { return w->reed; }
    if (kind == ITEM_COCKLES)  { return w->cockle; }
    if (kind == ITEM_SAMPHIRE) { return w->samphire; }
    return (uint8_t *)0;
}

/* Everything lying on a tile, all kinds together. */
static inline uint32_t world_items_all(const world_t *w, int tile)
{
    return (uint32_t)w->ore[tile] + (uint32_t)w->wood[tile] +
           (uint32_t)w->clay[tile] + (uint32_t)w->reed[tile] +
           (uint32_t)w->cockle[tile] + (uint32_t)w->samphire[tile];
}

/* CAN A PAWN STAND HERE. THE ONE DEFINITION.
 *
 * IT MOVED HERE FROM conn.c, WHERE IT WAS `conn_walkable`, AND conn_walkable
 * NOW CALLS IT. Every existing caller keeps its name; what changed is that
 * there is one body. It never had anything to do with connectivity -- it reads
 * `kind` and nothing else -- and it sat in conn.c only because that is where
 * it was first needed.
 *
 * THE MOVE IS WHAT LETS `world_is_frontier` NAME WALKABILITY. That predicate
 * is needed in this header, `world.h` cannot include `conn.h` (conn.h includes
 * world.h), and the alternative was a second copy of the kind test -- the
 * duplicate-predicate class this codebase produced five instances of in
 * one day, three of them in one hour around `tide_water_can_enter`.
 * The sweep belongs in the same change as the shared definition; that is the
 * lesson those three instances taught, so conn.c is converted here and not
 * later. */
/* WATER DEPTH IN BANDS, 0 when dry. DERIVED, NOT STORED:
 * `wet` carries the reachability half (a flood-fill result that cannot be
 * recomputed per-tile), and depth is the waterline over the band -- one band
 * is one metre on this site, so the number is metres of water over
 * the ground. The four states map onto it: DRY is 0 on ground the
 * tide does not reach, DAMP is 0 on ground it does (not represented -- no
 * reader exists yet; spoilage is the first candidate), STANDING is 1,
 * SUBMERGED is SIM_WATER_BLOCK_DEPTH and up (sim.h).
 *
 * The guard is defensive: the tide's drain keeps wet => band < waterline,
 * but this header cannot see tide.c to enforce it. */
static inline uint8_t world_water_depth(const world_t *w, int tile)
{
    uint16_t b;

    if (w->wet[tile] == 0u)          { return 0u; }
    /* THE BAND IS `uint16_t` NOW AND THE DEPTH IS NOT. Depth is bounded
     * by the waterline, which is the site's `tide_bands` at most, so a byte still
     * holds it -- but the comparison must happen at the WIDER type or a band
     * above 255 wraps and reads as shallow. */
    b = world_band(w, tile);
    if ((uint16_t)w->tide.waterline <= b) { return 0u; }
    return (uint8_t)((uint16_t)w->tide.waterline - b);
}

/* DEEP WATER IS NOT GROUND. Two bands of water -- two
 * metres, over a pawn's head -- block standing, so
 * connectivity genuinely breaks when the tide comes in: the per-sweep
 * conn_rebuild call sites already existed and this is the change
 * that gives them something to rebuild. Before it, walkability read `kind`
 * alone, water never entered the groups, and entrapment detection
 * was half-true: conn_reachable existed and the tide
 * never fed it. STANDING water (one band) stays walkable and costs
 * movement instead (sim.c). The depth constant lives in sim.h beside the
 * movement constants it belongs with; 2 is written here to keep this
 * header free of sim.h, and the two are welded by a compile check there. */
#define WORLD_WATER_BLOCKS_AT 2u

/* ONE OF EIGHT 45-DEGREE SECTORS about `(org_col, org_row)`, or -1 at
 * the origin itself. Integer comparison only -- no trigonometry, so the
 * partition is exact and identical on both platforms, which a hash comparison
 * across host and device depends on. The sector NUMBERS carry no compass
 * meaning; only the partition matters, and it is a fixed 45 degrees.
 *
 * IT LIVES HERE BECAUSE THREE CONSUMERS NEED IT and `sim.c` cannot include the
 * scenario header: the explore mechanism, the harness's aim-side counter, and
 * `tools/roam.c`'s outcome-side counter. One definition, not three that agree
 * today. */
int world_sector(int col, int row, int org_col, int org_row);

/* THE SEAM ONLY. NO RUNG IS ADDED HERE.
 *
 * The water can't be ankle high, chest high, drowned. THAT RULES THE
 * GRADIENT TOO COARSE AND RULES NOTHING
 * ELSE. It does not say how many rungs, where drowning sits, or whether depth
 * stays integer bands -- those are design
 * quantities left open: build the seam, defer the value.
 *
 * WHAT IS WRONG WITH TODAY'S ARRANGEMENT, STATED AS A COUNT. Every reader of
 * the water asks its DEPTH and compares that depth to a literal -- `!= 0` for
 * the wading tax, `>= WORLD_WATER_BLOCKS_AT` for blocking. There are twenty-odd
 * such comparisons across `sim.c`, `world.h`, `tide.c` and `scenario.c`, and
 * EACH ONE BAKES IN "THERE IS EXACTLY ONE WALKABLE WET STATE". Under that
 * arrangement adding a rung is an edit at every comparison, and a missed one is
 * silent -- the duplicate-predicate class this codebase produced five instances
 * of in one day, three of them in one hour around `tide_water_can_enter`.
 *
 * SO A NAME GOES BETWEEN THE DEPTH AND ITS READERS. A reader asks WHICH STATE
 * the water is in; ONE function turns a depth into a state. Adding a rung is
 * then a value here and a line there, and every reader that does not care about
 * the new rung keeps working untouched.
 *
 * IT SURVIVES EITHER GRANULARITY THAT MIGHT BE CHOSEN, WHICH IS WHY IT CAN BE BUILT
 * BEFORE THE CHOICE. More BANDS and a FINER UNIT than the band both change what
 * `world_water_depth` returns; neither changes what a reader wants to know. If
 * a third granularity exists that this does not survive, the seam is wrong and
 * that is the thing to say rather than to work around.
 *
 * THESE ARE THE THREE STATES THE CODE ALREADY HAS, NAMED AND NOT REDEFINED --
 * `world_water_depth`'s own comment above lists them. THE CONVERSION IS INERT BY
 * CONSTRUCTION: the determinism hashes must not move, and if they do the
 * conversion is wrong rather than the model.
 *
 * THE ORDINALS ARE RANKS, NOT DEPTHS. They ascend so "deeper" is comparable,
 * and they coincide with today's depths ONLY because there is one rung. DO NOT
 * COMPARE A STATE TO A DEPTH. That coincidence ends at the first rung added,
 * and it is precisely the drift this seam exists to prevent.
 *
 * WHY THE CONVERSION IS EXACT. `world_water_state` is defined so
 * that `d == 0` is DRY and `d >= WORLD_WATER_BLOCKS_AT` is SUBMERGED, so every
 * converted site is a substitution of DEFINITIONALLY EQUAL predicates.
 * `sim.c` and `scenario.c` compared against `SIM_WATER_BLOCK_DEPTH` while this
 * function compares against `WORLD_WATER_BLOCKS_AT`; they are equal because
 * `tw_block_depth_weld` in `sim.h` asserts it at compile time.
 *
 * AN UNMOVED HASH IS THE WEAKEST EVIDENCE of an inert change: it is one seed's
 * silence, and a behaviour change can leave it untouched at a seed where the
 * changed rule never fires. */
enum {
    WATER_DRY = 0,
    WATER_STANDING,
    WATER_SUBMERGED,
    WATER_STATES
};

/* HOW MANY WALKABLE WET RUNGS SIT BETWEEN DRY AND SUBMERGED. `PLACEHOLDER`,
 * and the number is deliberately left open. ONE today: `STANDING`, chest-high,
 * walkable and slowed. Written down so that "there is exactly one rung" is a
 * stated quantity a reader can find, rather than an assumption distributed
 * over twenty comparisons.
 *
 * NOTHING BRANCHES ON IT, AND THAT IS WHAT MAKES THE DIFF INERT. A seam value
 * that changed behaviour would not be a seam. Its only consumer is the weld
 * below, which turns "a rung was added to the enum and this was not updated"
 * into a build failure -- the fires-on-absence property, which is the only
 * kind of guard that catches a person who forgot.
 *
 * THE ONE PIECE OF ARITHMETIC HERE. The `+ 2`
 * below is arithmetic and it sits beside a chosen number. IT DOES NOT DERIVE THE NUMBER --
 * it asserts that two hand-written things
 * agree, and dry and submerged are the two states that are not rungs. It is
 * kept because a weld that cannot fail is not a weld.
 *
 * REVIEWED AND KEPT, because of this project's own instance:
 * `tw_prop_mining_check` in `worldgen.c` IS
 * EXACTLY THAT KIND OF WELD: it asserts a quantity nothing uses, it has passed
 * for months, and `tests/test_props.c` DECLINED TO SAMPLE THE SEPARATION ON THE
 * STRENGTH OF IT. That is the concrete harm -- an unfalsifiable assertion does
 * not merely fail to help, it TALKS A REAL CHECK OUT OF RUNNING. The weld
 * above fails on exactly the mistake it guards, which is the difference.
 *
 * WHAT WOULD FALSIFY THE VALUE: a person walking the leader from dry ground
 * into deep water and reporting the transition as a STEP rather than a SLOPE.
 * NO TEST CAN FALSIFY IT: no
 * check can say a gradient feels wrong. */
/* THE PLACEHOLDER IS GONE, AND THAT IS DELIBERATE, NOT A REGRESSION.
 *
 * THIS WAS A `WORLD_WATER_RUNGS` MACRO HOLDING 1, MARKED PLACEHOLDER, WITH A
 * WELD BESIDE IT. Both are deliberately removed: the water level should come
 * from what the landscape produces.
 *
 * **A COUNT THAT COMES FROM THE LANDSCAPE CANNOT BE A COMPILE-TIME CONSTANT.**
 * It is `WORLD_WATER_BLOCKS_AT` bands expressed in the SITE's height units, and
 * `site_band_units` is a function of the site. **So the number stops being a
 * `PLACEHOLDER` somebody has to judge and becomes a quantity the terrain
 * yields.**
 *
 * AND THE WELD GOES WITH IT. **A weld
 * asserts that two HAND-WRITTEN things agree. There is now only one, so there
 * is nothing to weld.** What replaced the weld is a check that
 * asserts the RULER the count is derived through -- a stronger guard,
 * because it can fail against the generator rather than against a second
 * literal. */
static inline int world_water_rung_count(const world_t *w)
{
    unsigned units = (unsigned)site_band_units(&w->site);

    if (units < 1u) { units = 1u; }
    /* THE COUNT IS `units`, AND THE FIRST DRAFT HAD IT AS
     * `WORLD_WATER_BLOCKS_AT * units - 1`. THE DETERMINISM HASH CAUGHT IT.
     *
     * THE WALKABLE WATER IS EXACTLY ONE BAND DEEP, not two. `world_water_depth`
     * blocks at `WORLD_WATER_BLOCKS_AT` BANDS, so the only walkable wet depth
     * is band 1 -- and a tile at band-depth 1 has a unit-depth in `1..units`.
     * The SECOND band is entirely submerged and contributes no rungs.
     *
     * THE ALGEBRA, BECAUSE THE WRONG VERSION LOOKED JUST AS REASONABLE:
     *   submerged  <=>  waterline - height/units >= 2
     *              <=>  height < (waterline - 1) * units
     *              <=>  surface - height > units
     * so the boundary is `units`, and `2 * units - 1` puts it three unit-steps
     * too deep -- which flips walkability on tiles between, moves connectivity,
     * and moved `ore` and `vis` in the determinism parts.
     *
     * SO THE GRADIENT IS THREE RUNGS AT THE SHIPPED SITE (0.29, 0.58, 0.875 m),
     * NOT SIX. The earlier figure counted two bands of units and the second
     * band is not walkable. */
    return (int)units;
}

/* DEPTH IN HEIGHT UNITS, AND THIS IS WHERE THE GRADIENT COMES
 * FROM.
 *
 * `world_water_depth` above divides by the band, so two tiles a third of a
 * band apart report the SAME depth. THIS DOES NOT: it subtracts the tile's
 * stored height from the water surface, so the resolution is the HEIGHT
 * FIELD'S rather than the band index's.
 *
 * MEASURED BEFORE IT WAS BUILT: `height %
 * units` spreads 32-34 / 33-35 / 31-33 % across eight seeds, so the sub-band
 * information genuinely exists. (~100% at remainder 0 would have ruled this
 * function out.)
 *
 * THE WATER SURFACE IS STILL BAND-QUANTISED and that is the known limit: the
 * waterline moves in whole bands, so a STANDING pawn still sees the depth jump
 * a full band at once. The gradient here is SPATIAL; the asymmetry is measured
 * rather than asserted. */
static inline uint8_t world_water_units(const world_t *w, int tile)
{
    unsigned units;
    unsigned surface;

    if (w->wet[tile] == 0u) { return 0u; }
    units = (unsigned)site_band_units(&w->site);
    if (units < 1u) { units = 1u; }
    surface = (unsigned)w->tide.waterline * units;
    if (surface <= (unsigned)w->height[tile]) { return 0u; }
    /* BOUNDED BY THE CEILING TIMES THE UNITS -- 24 at the shipped site, so a
     * byte holds it. Checked rather than assumed, and the subtraction happens
     * at `unsigned` for the reason `world_water_depth` gives one line up. */
    return (uint8_t)(surface - (unsigned)w->height[tile]);
}

/* THE RUNG: 0 IS DRY, 1..count ARE WALKABLE WET, count+1 IS SUBMERGED.
 *
 * THE ONE PLACE A DEPTH BECOMES A RUNG, which is what the seam bought. Every
 * reader below is expressed through this and nothing recomputes it. */
static inline int world_water_rung(const world_t *w, int tile)
{
    int u = (int)world_water_units(w, tile);
    int n = world_water_rung_count(w);

    if (u <= 0) { return 0; }
    return (u > n) ? (n + 1) : u;
}

/* DEPTH TO STATE, NOW DERIVED FROM THE RUNG RATHER THAN BESIDE IT.
 *
 * THE THREE EXISTING STATES MUST BEHAVE IDENTICALLY, and expressing
 * them through the rung is what makes that true BY CONSTRUCTION rather than by
 * a second set of comparisons that could drift. `rung == 0` is exactly
 * `depth == 0`; `rung > count` is exactly `depth >= WORLD_WATER_BLOCKS_AT`,
 * because the count is that many bands of units minus one. */
static inline int world_water_state(const world_t *w, int tile)
{
    int r = world_water_rung(w, tile);

    if (r == 0)                            { return WATER_DRY; }
    if (r > world_water_rung_count(w))     { return WATER_SUBMERGED; }
    return WATER_STANDING;
}

static inline bool world_is_walkable(const world_t *w, int tile)
{
    uint8_t k;

    if ((tile < 0) || (tile >= WORLD_CELLS)) { return false; }
    if (world_water_state(w, tile) == WATER_SUBMERGED) { return false; }
    k = w->kind[tile];
    return (k == (uint8_t)K_FLOOR) || (k == (uint8_t)K_RUBBLE) ||
           (k == (uint8_t)K_PAWN) || (k == (uint8_t)K_VEIN);
}

/* THE FRONTIER: SEEN, WALKABLE, AND 4-ADJACENT TO UNSEEN GROUND.
 *
 * The second world-derived member of the destination set S. The
 * caller composes `S = places U frontier`; this says only what a frontier tile
 * IS.
 *
 * WALKABILITY IS NAMED, NOT INFERRED, and that is the whole reason this is
 * three clauses rather than two. "Seen and adjacent to unseen" alone admits
 * K_WALL and K_SEA -- the shoreline is the largest such boundary on the map.
 * PLACES ARE WALKABLE BY CONSTRUCTION (a stockpile is floor-only;
 * ore sits on floor) so nothing upstream ever had to say this, and the
 * frontier is the first member of S that is not. Letting `conn_reachable` in
 * the caller filter them out would be walkability inferred from a proxy.
 *
 * IT IS PAWN-INDEPENDENT, so the determinism checks hold. It reads the world and the
 * colony's seen map, which has no per-pawn knowledge in it, so a
 * frontier tile is the same tile for every pawn and S stays a VALUE with no
 * position in it.
 *
 * AN EMPTY FRONTIER NEEDS NO SPECIAL CASE. A fully explored map has none, S
 * collapses back to places, and the fold behaves exactly as it did before fog.
 * The mechanism has a natural end rather than needing one. */
/* WHAT A TILE LOOKS LIKE RIGHT NOW, in the five fields the colony
 * carries away from it. The one place the world is reduced to a memory, so
 * "what gets remembered" is a list in one function rather than a convention
 * spread over the observer and the renderer.
 *
 * IT IS HERE, AT THE BOTTOM, because it reads `world_water_state`, which is
 * defined a few lines up and which no forward declaration would make usable
 * in an inline body. */
static inline tw_memcell_t world_cell_now(const world_t *w, int tile)
{
    tw_memcell_t c;

    c.kind     = w->kind[tile];
    c.prop     = w->prop[tile];
    c.desig    = w->desig[tile];
    /* THE RENDERER'S OWN QUESTION, ANSWERED ONCE. `wet` is the tide's mark and
     * the state is how deep it got; ground with no mark is dry whatever the
     * arithmetic says, which is the test `ground_wet_level` has always made. */
    c.water    = (w->wet[tile] == 0u)
                 ? (uint8_t)WATER_DRY
                 : ((world_water_state(w, tile) == WATER_SUBMERGED)
                    ? (uint8_t)WATER_SUBMERGED : (uint8_t)WATER_STANDING);
    c.moisture = w->moisture[tile];
    c.piles    = 0u;
    {
        int k;

        for (k = ITEM_NONE + 1; k < ITEM_KINDS; ++k) {
            if (world_items(w, tile, k) != 0u) {
                c.piles = (uint8_t)(c.piles | (1u << (unsigned)(k - 1)));
            }
        }
    }
    return c;
}

/* The memory's pile bits must hold every kind and its water byte every state. */
typedef char tw_mem_piles_fit[((1u << (ITEM_KINDS - 1)) - 1u <= (unsigned)TW_MEM_PILE_MAX)
                              ? 1 : -1];
typedef char tw_mem_water_fits[((unsigned)WATER_SUBMERGED < (1u << TW_MEM_WATER_BITS))
                               ? 1 : -1];

static inline bool world_is_frontier(const world_t *w, int tile)
{
    int row;
    int col;

    if (!world_is_walkable(w, tile))                       { return false; }
    if (!vis_seen(w->vis, tile, TW_VIEWER_COLONY))         { return false; }

    row = tile / WORLD_W;
    col = tile % WORLD_W;
    if ((row > 0) &&
        !vis_seen(w->vis, tile - WORLD_W, TW_VIEWER_COLONY))     { return true; }
    if ((row < (WORLD_H - 1)) &&
        !vis_seen(w->vis, tile + WORLD_W, TW_VIEWER_COLONY))     { return true; }
    if ((col > 0) &&
        !vis_seen(w->vis, tile - 1, TW_VIEWER_COLONY))           { return true; }
    if ((col < (WORLD_W - 1)) &&
        !vis_seen(w->vis, tile + 1, TW_VIEWER_COLONY))           { return true; }
    return false;
}

#endif /* TW_SIM_WORLD_H */
