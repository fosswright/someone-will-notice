#ifndef TW_SIM_VIS_H
#define TW_SIM_VIS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "geom.h"

/* THE KNOWLEDGE SEAM -- NOW PER COLONIST.
 *
 * WHAT CHANGED, IN ONE SENTENCE. This file used to hold ONE shared
 * `uint8_t seen[WORLD_CELLS]` -- a union fog. All knowledge is now PER PAWN AND
 * DIFFUSIBLE AND THE MAP IS THE UNION OVER LIVING PAWNS.
 *
 * FOUR STATES:
 *   - `own[p]`    -- the tiles colonist `p` knows. Fixed size, no
 *                    malloc: one bit per tile per colonist.
 *   - `told[p]`   -- of those, the ones it was TOLD rather than stood in
 *                    (the record must distinguish direct from
 *                    indirect, so a forecast built on hearsay can be wrong
 *                    where one built on presence is not). `told` is a subset
 *                    of `own` by construction.
 *   - `kept`      -- ground WRITTEN INTO THE RECORD. It survives every death
 *                    (the archiving route). Ownerless on purpose:
 *                    a record has no witness.
 *   - `colony`    -- the union over LIVING JOINED colonists, plus `kept`. A
 *                    CACHE, exact at every instant, never a second truth --
 *                    see `member` below.
 *
 * AND ONE MEMORY: `m_*`, what a tile LOOKED LIKE when it was last watched
 *. Colony-scoped rather than per colonist, which is the one honest
 * economy in here and is stated at the arrays themselves.
 *
 * THE HANDLE IS STILL OPAQUE and that is still the point: `struct tw_vis` is
 * defined only in vis.c, so nothing outside can dereference it and "render
 * reads through the seam" is a compile error rather than a spot check.
 *
 * IT IS STILL PER-WORLD, NOT A STATIC. `test_sim.c` holds two worlds and
 * `test_save.c` three; one static would alias them and the determinism test
 * would compare two runs sharing one knowledge state. */
typedef struct tw_vis tw_vis_t;

/* WHO IS LOOKING. A struct so it cannot be interchanged with a tile index or a
 * pawn index -- `ent_ref_t` is a struct for the same reason.
 *
 * The signature is what binds callers: a per-pawn source arrives as a
 * function body here rather than as a parameter added everywhere, so
 * `vis_seen` grew a per-pawn body and not one caller's argument list moved.
 *
 * THE COLONY IS NOT A PAWN. The map is the union over living
 * pawns, so the colony viewer is a real and distinct case. */
typedef struct { int16_t v; } tw_viewer_t;

#define TW_VIEWER_COLONY   ((tw_viewer_t){ -1 })
#define TW_VIEWER_PAWN(i)  ((tw_viewer_t){ (int16_t)(i) })

/* HOW A COLONIST CAME TO KNOW A TILE (two routes). */
enum {
    TW_ROUTE_DIRECT = 0,   /* it was there */
    TW_ROUTE_TOLD   = 1    /* somebody told it */
};

/* WHAT A TILE LOOKED LIKE WHEN IT WAS LAST WATCHED.
 *
 * FIVE BYTES, NOT THE WORLD: kind, resource, designation, wetness.
 * `kind` and `prop` between them ARE the resource -- a clay bed is
 * `K_VEIN`, reeds and cockles and samphire and trees are props -- so the four
 * categories land as five bytes with no fifth concept.
 *
 * `water` IS A STATE, NOT A DEPTH, and it holds `world.h`'s own
 * `WATER_DRY` / `WATER_STANDING` / `WATER_SUBMERGED` -- dry, standing in it,
 * over your head. The renderer asks exactly that question of the live world,
 * so remembering the answer rather than the depth keeps the memory the same
 * size as the question. The mapping is written once, in `world_observe`.
 * `moisture` is the drying trail -- the other half of "the water's edge stays
 * where it was last watched", because ground the sea has left reads damp for a
 * while and that is part of the picture a colonist carries away. */
typedef struct {
    uint8_t kind;
    uint8_t prop;
    uint8_t desig;
    uint8_t water;
    uint8_t moisture;
    /* WHICH KINDS LAY PILED THERE, one bit per item kind (`world_cell_now`
     * says which bit). Without it a stockpile emptied on screen the moment its
     * watcher stepped out of sight, though nothing had touched it. Stored in
     * the spare bits of the water byte, so the file layout did not move. */
    uint8_t piles;
} tw_memcell_t;
/* The water byte keeps the state in its low bits and the piles above. */
#define TW_MEM_WATER_BITS 2u
#define TW_MEM_PILE_MAX   ((uint8_t)(0xFFu >> TW_MEM_WATER_BITS))

/* `K_WALL` is 0, and K_WALL is rock -- a real thing a tile can BE, not an
 * absence. Every other field's zero already reads as "nothing" (`PROP_NONE`,
 * `DESIG_NONE`, `WATER_DRY`); `kind` was the one field where zero was a real
 * answer, so a tile the colony knows about but has never actually watched
 * came back looking like rock. `TW_KIND_UNSEEN` is a value no live tile ever
 * has and `vis_remember` never writes, so an unwritten memory cell can say so
 * instead of lying. */
#define TW_KIND_UNSEEN ((uint8_t)0xFFu)

/* Allocates from the arena, like every other world array. NULL on exhaustion.
 * See `arena.h`: this is why `ARENA_BYTES` moved. */
tw_vis_t *vis_create(void);

/* THE SEAM. Every visibility question in the game goes through this.
 *
 * `TW_VIEWER_COLONY` answers the union over living joined colonists plus the
 * record; `TW_VIEWER_PAWN(i)` answers what that one person knows. */
bool vis_seen(const tw_vis_t *vis, int tile, tw_viewer_t viewer);

/* IS ANYBODY WATCHING THIS TILE RIGHT NOW?
 *
 * PRESENTATION ONLY, AND STATED SO BEFORE IT IS USED. It is cleared at the top
 * of every presence pass and re-set by `world_observe`, so it is a pure
 * function of where the living stand this tick: not saved, not hashed, read by
 * nothing in the simulation.
 *
 * IT EXISTS BECAUSE THE MEMORY IS ONLY HALF A RULE WITHOUT IT. The memory covers
 * kind, resource, designation, wetness and the piles; it does NOT cover the
 * wrack the sea leaves, which moves every tide. Drawing that live on ground
 * nobody is looking at would leak the present through a picture of the past
 * -- so the renderer draws it only where somebody is watching. Piles were on
 * that list until a stockpile's food was seen to vanish one step away. */
/* FORGET EVERYTHING, INCLUDING THE RECORD. A test fixture's reset, and named
 * so it cannot be mistaken for anything a colony does: nothing in the game
 * calls it. It replaces `vis_load(vis, zeroes)`, which four tests used when
 * the whole of this module was one array and which is now a 131 KB read from
 * a 10 KB buffer. */
void vis_clear(tw_vis_t *vis);

void vis_watch_clear(tw_vis_t *vis);
bool vis_watched(const tw_vis_t *vis, int tile);

/* WAS IT HEARSAY? True only if `p` knows `tile` and did not stand in it.
 * The distinction is readable at the moment a discovery is recorded. */
bool vis_told(const tw_vis_t *vis, int tile, int pawn);

/* ONE COLONIST LEARNS ONE TILE, by one of the two routes.
 *
 * A TILE LEARNED DIRECTLY STOPS BEING HEARSAY. Presence overwrites a telling,
 * never the other way round: you cannot un-see a place by being told about it.
 * That asymmetry is the whole of "a forecast built on presence is not
 * wrong", and it is enforced here rather than at the call sites. */
void vis_learn(tw_vis_t *vis, int tile, int pawn, int route);

/* AND A SQUARE OF THEM, Chebyshev, clamped at the edges. `radius` 0 is the one
 * tile. The one path presence takes; see `world_observe`, which pairs it with
 * the memory write so the two cannot come apart. */
void vis_learn_radius(tw_vis_t *vis, int tile, int pawn, int radius, int route);

/* WHO COUNTS TOWARD THE COLONY'S MAP: alive AND joined.
 *
 * CALLED EVERY TICK FOR EVERY COLONIST, WITH THE ANSWER AS IT IS NOW, and that
 * is deliberate. A cache that is updated at transitions goes stale the first
 * time somebody adds a fourth way to stop being a member; a cache re-asserted
 * unconditionally cannot. The transitions are detected HERE, and only a
 * transition does work: joining ORs one colonist's bits in, leaving rebuilds
 * the union from the survivors. Thirty-two byte compares a tick buys the
 * property that `colony` is never a second truth. */
void vis_set_member(tw_vis_t *vis, int pawn, bool member);

/* A COLONIST DIES AND TAKES WHAT ONLY IT KNEW.
 *
 * Clears `own[p]` and `told[p]`, drops membership, rebuilds the union. Ground
 * nobody else has walked and nobody wrote down LEAVES THE MAP -- recoverable
 * by walking it again, so no state is unrecoverable. */
void vis_forget_pawn(tw_vis_t *vis, int pawn);

/* WRITE GROUND INTO THE RECORD. Permanent, ownerless, survives every death.
 *
 * THIS IS WHAT `vis_mark_radius` BECAME, AND THE RENAME IS THE POINT. The
 * old function marked the one shared bitmap with no owner. Now there
 * is no such thing as ownerless knowledge EXCEPT the record, so every caller
 * that used to mark anonymously is saying, in the function's own name, that the
 * ground is written down. Its two remaining callers -- the schema 4->5
 * migration and `--bench` -- both mean exactly that. */
void vis_record(tw_vis_t *vis, int tile, int radius);
bool vis_recorded(const tw_vis_t *vis, int tile);

/* THE MEMORY. What the tile looked like when it was last watched, and what
 * the colony will be shown for it until somebody looks again. */
void vis_remember(tw_vis_t *vis, int tile, tw_memcell_t cell);

/* THE DESIGNATION ALONE, AND WITHOUT CLAIMING ANYBODY LOOKED.
 *
 * A DESIGNATION IS THE COLONY'S OWN DECISION, NOT AN OBSERVATION. The player
 * marks ground the colony KNOWS -- `vis_seen` gates every designation -- and
 * the mark has to appear when it is made, even on ground nobody is standing
 * on. So the decision is written straight into the memory.
 *
 * IT STILL GOES STALE IN THE OTHER DIRECTION, which is the half the memory wants: a
 * mark the colony clears by WORKING the tile stays on the map until somebody
 * looks at it again, exactly as the dug-out clay bed does. */
void vis_remember_desig(tw_vis_t *vis, int tile, uint8_t desig);

/* THE WATER ALONE, on ground the colony has looked at before: a waking
 * colonist sees the sea further than the land, so the water it saw is the
 * water it remembers when it walks away. Never-seen ground is left blank. */
void vis_remember_water(tw_vis_t *vis, int tile, uint8_t water);
tw_memcell_t vis_recall(const tw_vis_t *vis, int tile);

/* THE TELLING CURSOR. Where this colonist's last conversation had got
 * to in the roving pass. Lives here because it is knowledge state: it is saved
 * and hashed with the rest, so a reload cannot change who learns what next. */
uint16_t vis_tell_cursor(const tw_vis_t *vis, int pawn);
void     vis_set_tell_cursor(tw_vis_t *vis, int pawn, uint16_t at);

/* HOW MANY TILES THE COLONY KNOWS RIGHT NOW. The instrument fog is measured
 * with; a full scan, so callers should not ask it every tick. */
int vis_colony_count(const tw_vis_t *vis);

/* PLACEHOLDER. How far presence reveals.
 *
 * Falsifier: a map that reveals too slowly to play,
 * or fast enough that fog does nothing.
 *
 * `[TRAP]` THE MIGRATION IS NOT EVIDENCE FOR THIS VALUE. The 4->5 fill is this
 * constant's first caller and **neither half of that falsifier can be
 * exercised by a migration** -- a one-shot fill of a spawn footprint reveals
 * nothing slowly and nothing fast, and no run happens afterwards to disagree.
 * So it arrives with no possible falsification until fog exists, and its first
 * use will make whatever value is here look reasonable for reasons unrelated
 * to what would prove it wrong.
 *
 * WHOEVER TUNES FOG: this number was never chosen. It was needed. Measure it
 * against a run that explores, and treat any figure the migration produced as
 * having no bearing. Presence radius is also meant to SCALE WITH BAND,
 * which this flat constant does not yet do. */
#define FOG_PRESENCE_RADIUS 3

/* METRES OF ELEVATION PER ONE EXTRA TILE OF SIGHT.
 *
 * SIGHT DERIVES FROM METRES, NOT FROM BANDS, and the distinction is a physical
 * one: a 40-metre site genuinely sees further than a 4-metre one; a site with
 * the same hills and a different tide does not. A BAND IS A TIDE UNIT. Tracking
 * it made the fog range a function of the water, which is the wrong quantity
 * for how far a person can see.
 *
 * DERIVED, NOT PLACEHOLDER -- AND WHAT IT IS DERIVED FROM IS THE SENTENCE
 * THAT MATTERS. The old form was `band / 4` at a fixed sixteen bands.
 * The reference site has `SITE_DEF_RELIEF_M` metres of vertical over those
 * sixteen bands, so ONE BAND WAS ONE METRE and `band / 4` WAS four metres per
 * step. Carrying 4 across reproduces the calibration at the site every
 * measurement in this project was taken at -- 3 to 6 tiles, unchanged.
 *
 * THE DERIVATION IS ANCHORED TO ONE SITE AND SAYS SO. The day
 * `SITE_DEF_RELIEF_M` moves, or the day sixteen bands stops being the number
 * this was calibrated against, THIS STOPS BEING DERIVED FROM ANYTHING and
 * becomes a value somebody chose. That is the falsifier, and it is a
 * documentary one rather than a measurement.
 *
 * The behavioural falsifier is two-sided and unchanged in kind: too small and
 * every metre is its own sight range, so the map opens from anywhere and
 * elevation stops mattering; too large and the division floors to zero
 * everywhere, the scaling is inert, and this is FOG_PRESENCE_RADIUS with extra
 * arithmetic -- which would look implemented and discriminate nothing.
 *
 * TRAP, AND IT SURVIVES THE REDERIVATION. FOG_PRESENCE_RADIUS is still not
 * derived: three is what the schema 4->5 migration needed before fog existed.
 * Whoever tunes fog: measure it against a run that explores, and treat anything
 * that migration produced as having no bearing -- a one-shot fill of a spawn
 * footprint cannot exercise either half of the falsifier above. */
#define FOG_METRES_PER_STEP 4   /* derived -- see above */

/* HOW FAR A PAWN STANDING AT `height` REVEALS, on a site with `relief_m` metres
 * of vertical. THE RULE, IN ONE PLACE.
 *
 * IT TAKES A HEIGHT AND A RELIEF, NOT A BAND. Height against
 * `SITE_HEIGHT_SPAN_UNITS` is the site's vertical as
 * a fraction; multiplied by `relief_m` it is METRES, and the tide is nowhere in
 * it. Passing the two scalars rather than a `world_t` keeps `vis.h` free of
 * `world.h` -- the include runs the other way. `world_sight_radius` in
 * `world.h` is the convenience that spares every caller the field access.
 *
 * ONE DIVISION, AND THE ORDER MATTERS.
 * The body computes `height * relief_m / (SPAN * STEP)` -- a single truncation.
 * Converting to metres first and dividing again is provably IDENTICAL here
 * (`floor(floor(x/a)/b) == floor(x/(a*b))` for positive integers, so the nested
 * divisions cannot compound), which is why the two-step form is safe to reason
 * in even though the code does not use it.
 *
 * WHAT IS NOT SAFE IS THE ROUTE THROUGH A BAND, and it is worth the line
 * because that route is what this replaced: `band = height / units` then
 * `metres = band * TIDE_RANGE_M / TIDE_BANDS` is TWO INDEPENDENT divisions, and
 * they do compound. At the reference site the top of the map comes out at
 * radius 7 that way against 6 this way. */
int fog_radius_for_height(uint16_t height, uint16_t relief_m);

/* Serialisation and hashing. Separate from the seam because they are about the
 * STATE rather than about a question anyone asks of it.
 *
 * `VIS_STORE_BYTES` IS THE FILE BLOCK AND THE LAYOUT IS vis.c's, not save.c's
 * -- `site_store`'s rule, applied to a much bigger record: this file owns the
 * order, `save.h` owns only the arithmetic that needs the size.
 *
 * THE UNION IS NOT IN IT. `colony` is derived from `own`, `member` and `kept`,
 * and `vis_load` rebuilds it; writing it would put a second description of one
 * thing in the file, which is what the retired band slot is a monument to. */
#define TW_KNOW_BITS  ((size_t)WORLD_CELLS)
#define TW_KNOW_BYTES ((TW_KNOW_BITS + 7u) / 8u)
#define VIS_STORE_BYTES                                                  \
    ((((size_t)WORLD_MAX_PAWNS * 2u) + 1u) * TW_KNOW_BYTES               \
     + (size_t)WORLD_MAX_PAWNS                                           \
     + ((size_t)WORLD_MAX_PAWNS * 2u)                                    \
     + (5u * (size_t)WORLD_CELLS))

uint32_t vis_hash(const tw_vis_t *vis, uint32_t hash);
void     vis_store(const tw_vis_t *vis, uint8_t *out);
bool     vis_load(tw_vis_t *vis, const uint8_t *in);

/* THE COLONY UNION AS ONE BYTE PER TILE, for the schema slot that used to hold
 * the whole of what this module knew. DERIVED AND WRITE-ONLY: `save_read`
 * consults it for a pre-schema-20 file and never for a current one. */
void vis_store_union(const tw_vis_t *vis, uint8_t *out);

#endif /* TW_SIM_VIS_H */
