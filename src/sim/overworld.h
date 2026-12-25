#ifndef TW_SIM_OVERWORLD_H
#define TW_SIM_OVERWORLD_H

#include <stddef.h>
#include <stdint.h>

#include "site.h"

/* THE WORLD RECORD: what is true everywhere, plus the archipelago.
 *
 * A new game rolls a WORLD -- a few seas, each with its own tide,
 * holding 30-60 islands between them -- and it persists for the save, so a
 * later run can return to it and ruins have somewhere to be. This is
 * the record that world lives in.
 *
 * The record is a field of `world_t`, and three things make it real: the
 * run's site is INSTALLED from the island the colony woke on, the save
 * SERIALISES the whole world, and the sampler REFUSES the cells the
 * exclusion matrix rules out. The chart draws this record and nothing else.
 *
 * THE BUDGET, BECAUSE IT IS THE ONLY QUESTION THE SIZE RAISES. 256 sites at 32
 * bytes is 8 KiB; eight regions at 16 is 128 bytes; the neighbour and visited
 * tables are 1,280 more. Call it 9.6 KiB against the device's ~71.6 MiB, which
 * is why a wider site is free -- `world_t` is already 130 KiB.
 * No malloc: this is a plain struct a caller declares. */

/* 256 IS THE ARRAY'S SIZE AND 30-60 IS THE WORLD'S. The world wants 30-60
 * islands and the record is sized at 256, which is head-room rather than a
 * target: a generator that rejects and retries wants room to overshoot before it settles. The INDEX is a
 * `uint16_t` on the site so the cap can move without the record moving. */
#define OVERWORLD_SITES_MAX    256u
#define OVERWORLD_REGIONS_MAX    8u
/* Four, because the map is a graph of seas and crossings and four is what the
 * sketch costs. Reachability between islands is out of scope (travel is
 * deferred) -- this is the room for it, not the rule. */
#define OVERWORLD_NEIGHBOURS     4u
/* No neighbour in this slot. 255 rather than 0, because 0 is a real site
 * index -- the same sentinel argument `recall_band` makes for 0xFF. */
#define OVERWORLD_NO_NEIGHBOUR 255u

/* THE DAY IS WORLD-SCOPED and it is the one time
 * quantity that is NOT the tide's. `sim.h` owns the number; this carries it
 * because the world record is where a world fact belongs, and `overworld.c`
 * REFUSES THE BUILD if the two ever disagree. */
#define OVERWORLD_DAY_TICKS 12000u

/* ---- THE MOON ------------------------------------------------------
 *
 * WORLD-SCOPED, LIKE THE DAY AND UNLIKE THE TIDE REGIME. It is the same moon
 * over every island; what each site does with it is that site's amplitude.
 * Springs come at BOTH syzygies -- new moon and full -- so the brightest
 * nights of the month and the darkest nights both carry the biggest water.
 *
 * `[TUNE]` THE MONTH, IN HALF-DAYS, AND SEVEN IS NOT A ROUND NUMBER ON
 * PURPOSE. Three and a half days.
 *
 * WHY NOT A WHOLE NUMBER OF DAYS: `gen_seas` used to DRAW the spring period
 * and its own comment says why it had to draw an ODD one on a mixed coast --
 * the diurnal inequality alternates on cycle parity, so at an even period
 * every spring lands on the greater cycle and the site has two kinds of tide
 * instead of four. With a fixed moon the period is no longer free to be drawn, so
 * that constraint cannot be satisfied by sampling; it is dissolved instead.
 * A month that is not a whole multiple of two cycles makes the syzygies WALK
 * across the parity, which is what real spring-neap does -- 14.77 days against
 * a 12 h 25 m cycle is 28.5 cycles, never a whole number. At the shipped site
 * springs fall on cycles 0, 3, 7, 10, 14 ... : gaps of three and four, odd and
 * even by turns.
 *
 * WHAT IT GIVES A RUN. A colony of three lives about four days,
 * and four nights on this month are: dim, FULL, waning, NEW. Both extremes
 * inside a run that ends, with the spring tide landing on the full-moon night
 * and again on the new-moon night -- so the dark spring night is night four
 * and nothing had to be invented to put it there.
 *
 * FALSIFIES IF: springs lock onto one parity at any shipped regime (the
 * coupling above, returned); a run never reaches the dark spring night (too
 * long); or a player cannot tell one night's moon from the next (too short). */
#define WORLD_MOON_HALFDAYS 7u   /* TUNE */
#define WORLD_MOON_TICKS    ((WORLD_MOON_HALFDAYS) * (OVERWORLD_DAY_TICKS / 2u))
#define WORLD_MOON_HALF     (WORLD_MOON_TICKS / 2u)
/* Illumination runs 0 (new) to this (full). A percentage, so it reads as one. */
#define WORLD_MOON_FULL  100u

/* THE SHEET THE ARCHIPELAGO IS LAID ON. Powers of two so every mapping into
 * the chart is a multiply and a shift, and 2:1 because that is the shape of
 * the chart's water area -- the whole world at one scale, never rescaled as
 * the colony learns. `worldmap.h` states the same two numbers for the screen
 * and `worldmap.c` refuses the build if they ever disagree. */
#define OVERWORLD_MAP_W  4096
#define OVERWORLD_MAP_H  2048

/* A few seas holding 30-60 islands between them, as bounds the generator
 * is checked against rather than as prose. The sea count is small because a
 * sea is a TIDE the player has to learn, not a region on a map: eight tides
 * in one world would make none of them memorable. */
#define OVERWORLD_SEAS_MIN      3u
#define OVERWORLD_SEAS_MAX      6u   /* <= OVERWORLD_REGIONS_MAX */
#define OVERWORLD_ISLANDS_MIN  30u
#define OVERWORLD_ISLANDS_MAX  60u

/* HOW MUCH OF AN ISLAND THE COLONY HAS. Ordered: a later state
 * knows more. The chart's own enum mirrors these and `worldmap.c` checks it.
 *
 * A silhouette is not one thing. A smudge
 * that breaks the horizon tells you an island is THERE and nothing else; the
 * same island from the top of a hill has a shape you could draw and call by a
 * name. The ladder rises from glimpsed to sketched as the colony
 * sees an island from higher ground or reaches it, and that is what makes
 * RELIEF decide how much of the world a colony can know.
 *
 * CHARTED IS "WE HAVE WALKED IT" and nothing in this build can reach it but
 * the landing chart, which is outside the fiction (there is no colony yet).
 * The island the colony woke on is NOT charted: it is drawn per tile from the
 * fog. */
#define OVERWORLD_UNKNOWN  0u
#define OVERWORLD_GLIMPSED 1u   /* a smudge on the horizon: it is there */
#define OVERWORLD_SKETCHED 2u   /* a shape that can be drawn, and named */
#define OVERWORLD_CHARTED  3u   /* walked: coast, creeks, what grows there */

/* WHERE AN ISLAND IS, AND HOW BIG. NOT ON `site_t`, deliberately: a site is
 * what a PLACE IS, and where it sits in the archipelago is what the WORLD
 * says about it. The record is also frozen at 32 bytes with two reserved, and
 * a position plus a radius does not fit in two. Eight bytes, checked. */
typedef struct {
    uint16_t x;        /* 0..OVERWORLD_MAP_W-1 */
    uint16_t y;        /* 0..OVERWORLD_MAP_H-1 */
    uint16_t radius;   /* mean coastal radius, in the sheet's units */
    uint8_t  region;   /* the sea it sits in */
    uint8_t  reserved;
} ow_place_t;

typedef char tw_ow_place_size_check[(sizeof(ow_place_t) == 8u) ? 1 : -1];

typedef struct {
    uint32_t seed;        /* the world's; every site's derives from it */
    uint16_t day_ticks;
    uint16_t site_n;
    uint16_t region_n;
    uint16_t home;        /* the site the colony woke on */
    region_t region[OVERWORLD_REGIONS_MAX];
    /* Where each sea's name and tide sit on the chart: the centre its islands
     * were placed around, so a sea is a PLACE on the sheet and not a label
     * attached to a scattered set. */
    uint16_t region_x[OVERWORLD_REGIONS_MAX];
    uint16_t region_y[OVERWORLD_REGIONS_MAX];
    site_t   site[OVERWORLD_SITES_MAX];
    ow_place_t place[OVERWORLD_SITES_MAX];
    uint8_t  neighbour[OVERWORLD_SITES_MAX][OVERWORLD_NEIGHBOURS];
    /* What the last run left. Room, not rule -- ruins are out of scope and
     * nothing sets this yet. */
    uint8_t  visited[OVERWORLD_SITES_MAX];
    /* WHAT THE COLONY KNOWS, which is not what the world IS. The world
     * is real from the start; this is the only part of it a chart may draw. */
    uint8_t  know[OVERWORLD_SITES_MAX];
} overworld_t;

/* A SITE'S OWN SEED, FROM THE WORLD'S AND ITS INDEX.
 *
 * THE DEFECT THIS AVOIDS, IN ONE LINE: `world.h` holds one `uint32_t` for the
 * whole run, so without this, regenerating one island perturbs every other --
 * the archipelago stops being stable under any change to any part of it. The
 * derivation is FNV over the four seed bytes and the two index bytes, reusing
 * `world.c`'s own mixing rather than inventing a second hash to keep
 * byte-identical across x86 and ARM. */
uint32_t overworld_site_seed(uint32_t world_seed, uint16_t index);

/* TODAY'S WORLD, TOLD TRUTHFULLY: one sea, one island, the hand-fixed pair
 * `region_default` and `site_default` already describe, and the player on it.
 * A default that claimed forty islands would be a record of a world nobody
 * generated. */
void overworld_default(overworld_t *out);

/* Every region and every site passes its own predicate, the counts are within
 * the arrays, `home` names a site that exists, and no neighbour points past
 * `site_n`. Returns SITE_OK or the first reason. */
site_check_t overworld_check(const overworld_t *o);

/* ---- the generator (build order step 2) -----------------------------------
 *
 * ONE WORLD FROM ONE SEED, AND THE SAME ONE ON x86 AND ARM. Integer
 * arithmetic throughout and `rng.c`'s PCG32 for every draw; no float can
 * reach here because the isolation trap refuses `math.h`.
 *
 * THE ORDER IS A DERIVATION CHAIN, which keeps
 * generation from reading as noise: later fields are computed from earlier
 * ones so they agree. Seas first, because tidal range and
 * regime come from basin resonance and shelf width and belong to a SEA;
 * then islands placed inside their sea, so neighbours are neighbours; then
 * each island's site drawn through an 84-cell exclusion/rarity
 * matrix against ITS SEA's climate and origin, so a drowned-valley sea's
 * islands are hilltops of one drainage and a glacial sea's are scoured
 * blocks. Nothing is sampled independently of what came before it.
 *
 * REJECTION, NOT REPAIR. A cell the matrix excludes is never drawn; a site
 * whose relief would not clear its tide is never built; an island
 * that would overlap another is retried. Every loop is bounded and the world
 * settles for fewer islands rather than spinning. */
void overworld_generate(overworld_t *out, uint32_t seed);

/* THE 84-CELL MATRIX'S RATING FOR ONE CELL, exported so a test can ask the
 * table the same question the sampler does rather than carrying a second copy
 * of it. Returns `SITE_RARITY_*`, or `OVERWORLD_CELL_X` for a cell this world
 * refuses. */
#define OVERWORLD_CELL_X 3u
uint8_t overworld_cell_rating(site_basin_region_t basin,
                              site_climate_region_t climate,
                              site_relief_level_t relief);

/* THE WHOLE WORLD FOLDED TO ONE NUMBER, so the ARM/x86 check can compare a
 * generated archipelago and not merely a site. Over the same serialised bytes
 * the save uses, for `world_hash`'s reason: a struct walk would fold the
 * compiler's padding and the host's byte order into the instrument meant to
 * detect exactly that. */
uint32_t overworld_hash(const overworld_t *o);

/* ---- what the colony can see ----------------------------------------
 *
 * THE RULE IS THE HORIZON, which is set by HEIGHT and by nothing else: a tall
 * island is seen from further because it comes over the curve sooner. Each
 * island gets a sighting distance from its relief, and two islands are in
 * sight of each other when the water between their shores is shorter than the
 * sum of the two -- the observer's horizon plus the target's, which is how
 * far apart two hills can be and still see one another. */
int  overworld_in_sight(const overworld_t *o, uint16_t a, uint16_t b);

/* HOW FAR ONE ISLAND CAN BE SEEN FROM, in the sheet's units. Exported because
 * the CHART draws the water a charted island has been surveyed out to, and
 * what you can see from an island's high ground is what you can chart from its
 * shore -- so that wash is this quantity and not a second one that would drift
 * from it. */
uint16_t overworld_sight_reach(const site_t *s);

/* THE SAME HORIZON, FROM AN EYE `eye_m` METRES UP.
 *
 * `overworld_sight_reach` is this at the island's FULL relief -- how far the
 * island can be seen FROM, which is a property of the island. What a colony
 * can see OUT to is this at the height it has actually climbed to, and on the
 * first morning that is the beach. One formula, two arguments, so the two
 * readings cannot drift apart. */
uint16_t overworld_eye_reach(uint16_t eye_m);

/* THE SAME, AT A TENTH OF A METRE. An island's relief is a whole number of
 * metres and this is not: the eye the colony has climbed to moves in far
 * smaller steps than that, and an integer square root over whole metres
 * cannot see those steps. The units are the argument's, not a scaling
 * convention -- see the body. */
uint16_t overworld_eye_reach_dm(uint16_t eye_dm);

/* WHAT A COLONY ON `home` CAN MAKE OF ISLAND `i`, LOOKING FROM `eye_m`
 * METRES UP. UNKNOWN / GLIMPSED / SKETCHED, never CHARTED -- charting is
 * being there.
 *
 * The horizon is the observer's plus the target's, as `overworld_in_sight`
 * has it. A shape RESOLVES well inside that limit rather than at it, so the
 * top of the ladder needs the island to stand within `OW_SKETCH_PCT` of the
 * distance at which it would merely break the skyline. */
uint8_t overworld_quality_from(const overworld_t *o, uint16_t home,
                               uint16_t i, uint16_t eye_dm);

/* THE TICK-0 BASELINE, AND IT IS A COLONY THAT HAS SEEN NOTHING YET.
 *
 * THE HOME ISLAND IS NOT CHARTED. Charting it would put its coast, its
 * creeks, its resources and its tide on the chart before anyone had walked
 * ten paces, and a colony that just woke up somewhere new would not know
 * them. Home is GLIMPSED: they have seen where they are
 * standing. What they come to know of it is per tile and comes from the fog.
 *
 * `eye_dm` is how high the colony can see from, in TENTHS OF A METRE; pass 0
 * for the shore. */
void overworld_know_from(overworld_t *o, uint16_t home, uint16_t eye_dm);

/* THE DEFAULT DROP: an island picked from the world's ORDINARY coast --
 * the matrix's COMMON cells, so most landings are mostly flats. A player who has not chosen gets a place that is
 * typical of its world, not a rare one. Falls back to any island if a world
 * somehow has no common one. */
uint16_t overworld_drop(const overworld_t *o, uint32_t seed);

/* ---- serialisation --------------------------------------------------------
 *
 * FIXED SIZE, at the ARRAYS' size rather than the world's. Every block in the
 * save is located by subtracting from the END of the payload (`save.h`), and
 * a variable-length block at the end would take that property away from every
 * block in front of it. 11,920 bytes against a ~185 KB save. */
#define OVERWORLD_STORE_BYTES                                   \
    (16u + ((size_t)OVERWORLD_REGIONS_MAX * (size_t)REGION_STORE_BYTES)   \
         + ((size_t)OVERWORLD_REGIONS_MAX * 4u)                           \
         + ((size_t)OVERWORLD_SITES_MAX * (size_t)SITE_STORE_BYTES)       \
         + ((size_t)OVERWORLD_SITES_MAX * 8u)                             \
         + ((size_t)OVERWORLD_SITES_MAX * (size_t)OVERWORLD_NEIGHBOURS)   \
         + ((size_t)OVERWORLD_SITES_MAX * 2u))

void overworld_store(const overworld_t *o, uint8_t *out);
/* Refuses a record that fails `overworld_check`, and writes nothing when it
 * does -- `site_load`'s rule one scope out. */
int  overworld_load(overworld_t *o, const uint8_t *in);

#endif /* TW_SIM_OVERWORLD_H */
