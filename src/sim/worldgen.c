#include <string.h>

#include "rng.h"
#include "rockshore.h"
#include "tide.h"
#include "worldgen.h"

/* THE FLATS. This generator replaced a cave generator.
 *
 * WHY. The cave generator forced a two-tile K_WALL border on every
 * edge and then smoothed noise at 46% density -- a SEALED map. A
 * tile is submerged if its band is below the waterline AND IT IS REACHABLE
 * FROM OPEN WATER, and on a sealed map there is no open water and nowhere for
 * it to enter. Nothing would ever have flooded.
 *
 * WHAT SHAPE IT MAKES, and it is a conclusion rather than a taste. A tide is
 * directional at the scale of a COAST and NOT at the scale of a flat: water
 * arrives through creek networks, rising in the channels, overtopping their
 * banks, and only then spreading. So the generator wants CHANNELS, NOT A
 * SLOPE -- and a slope would break three things at once (the learnable
 * flood direction has nothing to learn, the flood order the map must not
 * announce is displayed for free, and flood order would be a function of
 * elevation).
 *
 * ONE MECHANISM ANSWERS TWO NEEDS, which is the part worth keeping:
 *
 *   Ground rises with distance from the nearest channel. A tile beside a
 *   channel floods when the channel does; a tile behind higher ground floods
 *   only when the water tops the ridge. So flood order is
 *   NOT a function of elevation, and shading cannot
 *   display the flood order.
 *
 *   A depression far from any channel is low ground whose route to the sea
 *   climbs. Where the surrounding ground rises past TW_ROCK_BAND it becomes
 *   rock, and the depression is ENCLOSED -- a sealed room, which the
 *   reachability condition needs to exist before it can be
 *   tested at all.
 *
 * Neither case is authored as a special case. Both fall out of "height is
 * distance from water". */

/* PLACEHOLDERS, all of them. Structure first, values behind
 * named constants, falsifiers stated, and NO ARITHMETIC OFFERED -- none of
 * these is derived and none should look it.
 *
 *   TW_SEA_SPAN      how much of the seaward edge is open water
 *                    FALSIFIED BY: the sea span coming out at 0 or 1
 *   TW_CHANNELS      how many creeks reach inland
 *                    FALSIFIED BY: finding no band with two
 *                    flood-levels, which means every low tile is on a creek
 *   TW_CHANNEL_LEN   how far a creek runs before it stops
 *                    FALSIFIED BY: the same, from the other direction
 *   TW_RISE          tiles of distance per band of height
 *                    FALSIFIED BY: the tide covering only one band
 *   TW_POCKETS       how many depressions are carved away from the creeks
 *                    FALSIFIED BY: counting zero enclosed low
 *                    tiles, or so many that the tide has no teeth (the
 *                    balance lever -- it is COUNTED and does not
 *                    gate it, deliberately)
 *   TW_POCKET_R      how wide a depression is
 *   TW_ROCK_BAND     the height at which ground becomes rock
 *                    FALSIFIED BY: a value of 1 (nothing encloses) or
 *                    no minable work
 *   TW_VEIN_BAND     the height at or below which ore is found
 *                    FALSIFIED BY: median vein band not below
 *                    the map's median
 *   TW_SPAWN_BAND    the height pawns are placed at
 *                    FALSIFIED BY: a colony drowning in
 *                    its own camp
 */
#define TW_SEA_SPAN     44   /* PLACEHOLDER */
#define TW_SEA_DEPTH     3   /* PLACEHOLDER */
#define TW_CHANNELS      6   /* PLACEHOLDER */
#define TW_CHANNEL_LEN  80   /* PLACEHOLDER */
/* THE INCISION RATE, and it is the constant whose absence made the first map a
 * slope. A creek's bed rises one sub-band per TW_INCISE tiles travelled.
 *
 * IT WAS EFFECTIVELY 1 AND HAD TO BE MORE. The bed was set to `step` -- tiles
 * travelled -- while the chamfer independently gives every tile its distance
 * from the sea, and for a creek walking inland THOSE ARE THE SAME NUMBER. The
 * bed was never lower than the ground beside it, so nothing was ever cut.
 * Measured before the fix: band == floor(distance_to_sea / TW_RISE) for 95%
 * and 96% of tiles at two of three seeds.
 *
 * `[THAT NUMBER IS FROM BEFORE THE FIX. RE-MEASURED with `tools/relief.c`,
 *   at `TW_INCISE` 3]`
 *
 *     seed 1234   32% agree   6099 below, 0 above   (4101 of 6638 unclamped disagree)
 *     seed   99   18% agree   7399 below, 0 above   (5618 of 6714 unclamped disagree)
 *     seed    7   34% agree   5973 below, 0 above   (4720 of 6938 unclamped disagree)
 *
 * SO THE INCISION IS LIVE AND CUTS HARD. 95-96% agreement described the
 * DEFECT this paragraph opens by narrating -- bed set to `step`, nothing ever
 * cut -- and read as a live description of the fixed code because the number
 * carried no conditions.
 *
 * EVERY DISAGREEMENT IS DOWNWARD, at all three seeds, which is the incision
 * signature and not an artefact: an incised bed becomes a low seed that the
 * chamfer then propagates inland. The clamp confound was measured and
 * separated rather than argued away -- the parenthesised figures exclude every
 * tile whose raw distance ran past the band ceiling.
 *
 * A MEASUREMENT CARRIES ITS CONDITIONS.
 *
 * THE LITERATURE NAMES THIS KNOB: fast channel incision produces more branched
 * and irregular networks, slow incision produces few straight channels.
 *
 * FALSIFIED BY: water not penetrating past dry ground
 * -- which is incision too slow; or channels reaching band 0 across the whole
 * map, which is too fast. */
#define TW_INCISE        3   /* PLACEHOLDER */
/* One step in TW_BRANCH_ODDS spawns a new head at the current tile. Stochastic
 * headward branching, the reduced-complexity model's own mechanism.
 *
 * IT CONTROLS NOTHING THAT IS MEASURED, AND THE MEASUREMENT IS RECORDED HERE
 * SO NOBODY TUNES IT EXPECTING OTHERWISE. Strahler orders across
 * seeds 1234/99/7, TW_INCISE 3:
 *
 *     odds 12 -> 3,3,3    branch points 3,0,3    channel set 6748,6881,6306
 *     odds 24 -> 4,3,3    branch points 2,1,1    channel set 6774,6738,6340
 *     odds 40 -> 4,4,3    branch points 3,2,1    channel set 6598,6831,6351
 *     odds 80 -> 4,3,2    branch points 4,1,0    channel set 6522,6845,6386
 *
 * A 6.7x range moves every number and moves NONE OF THEM IN A DIRECTION --
 * INERT IN THAT RANGE, which is what the evidence supports and is narrower
 * than "inert". The map genuinely changes, because different draws are
 * consumed and everything downstream shifts; what does not change is any
 * measured property, in any direction.
 *
 * AND THE REASON IS THAT THE WHOLE SAMPLE SAT INSIDE SATURATION. Measured
 * afterwards, heads used across seeds 1234/99/7:
 *
 *     odds   6 -> 24, 24, 24   SATURATED
 *     odds  12 -> 24, 24, 24   SATURATED
 *     odds  80 ->  7, 15, 15
 *     odds 160 ->  7,  8, 10
 *     odds 320 ->  7,  6,  8
 *     odds 640 ->  7,  6,  6
 *
 * SO THE LIVE RANGE IS ABOVE ~40, NOT BELOW 12, AND THE DIRECTION IS EASY TO
 * INVERT: this is a RECIPROCAL -- the branch probability is 1/TW_BRANCH_ODDS
 * -- so a SMALLER value branches MORE. Every value in the original sample
 * branched hard enough to hit the cap, which is why none of them appeared to
 * do anything.
 *
 * Recorded so the next reader does not repeat the same sample and reach the
 * same non-conclusion. TW_MAX_HEADS below is what bounded all of it.
 *
 * FALSIFIED BY: the network showing one Strahler order. */
#define TW_BRANCH_ODDS  24   /* PLACEHOLDER */
/* A bound, so the worklist cannot run away -- AND, measured, THE ACTUAL
 * CONTROL ON NETWORK SIZE. Saturation is REPORTED by the terrain tool
 * rather than silently truncating, which is the only reason any of the above
 * was noticed: anything that can skip must say what it validated. */
#define TW_MAX_HEADS    24   /* PLACEHOLDER */
#define TW_RISE          5   /* PLACEHOLDER */
#define TW_POCKETS       9   /* PLACEHOLDER */
#define TW_POCKET_R      4   /* PLACEHOLDER */
/* `TW_ROCK_BAND` WAS `11u` HERE AND IS NOW DERIVED PER SITE -- see
 * `TW_ROCK_PERCENT` in worldgen.h for the measurement, the falsifier
 * and the slope successor. */
/* WHERE ORE SITS: BELOW THE PLATFORM, WHEREVER THAT IS.
 *
 * `TW_VEIN_BAND` WAS 5 AND IT MEANT "THE LOW GROUND". A fixed band index only
 * meant that while the heights sat where they used to: the marsh platform lifted
 * every flat tile to band 9 or above and **ore fell from 175/182/135 veins to
 * 20/38/69** -- not because the rule changed but because there was almost
 * nothing left below band 5.
 *
 * "Below the platform" has two answers: the tiles below its
 * HEIGHT -- channel beds plus the sea margin and the low flats beside them,
 * 2062/1865/1809 tiles -- or the DRAINAGE alone, 734/869/732. **They differ by
 * roughly 1,300 tiles and the difference decides whether the ore is minable at
 * all**, because every tile in the narrow set is where the water runs.
 * THIS FUNCTION SELECTS THE BROAD SET.
 *
 * WHY THE BROAD ONE IS NOT THE SOFT ONE: the low flats and the sea margin are
 * inside it, and the spring tide reaches them. Colonists survive and cannot
 * reach certain resources at certain times, which is the environmental
 * pressure the game is after. Some ore is under the clock, some workable.
 *
 * FALSIFIER, FOR THE CHOICE RATHER THAN THE CONSTANT: **the fraction
 * of placed veins the spring tide reaches.** If that is near zero, the broad
 * set has been built in a way that discards its own justification -- the tide
 * would have stopped mattering to mining.
 * The vein COUNT is reported and is not a target: 175/182/135 was a consequence
 * of terrain that no longer exists, and matching it would be tuning to an old
 * number. */
/* THE PLATFORM'S BASE, IN HEIGHT UNITS, DERIVED FROM THE CEILING IT
 * MUST CLEAR. See `TW_PLATFORM_CLEAR_BANDS` in worldgen.h for why this is not a
 * literal height any more. */
static uint16_t worldgen_platform_h(const world_t *world)
{
    unsigned units = (unsigned)site_band_units(&world->site);

    return (uint16_t)(((unsigned)world->site.tide_bands
                       + (unsigned)TW_PLATFORM_CLEAR_BANDS)
                      * ((units < 1u) ? 1u : units));
}

/* THE LEVEE CREST REACHES THE TOP OF THE SITE'S VERTICAL, and that is a
 * derivation rather than a tuning.
 *
 * `TW_LEVEE_H` was 40 RAW HEIGHT UNITS. The creek banks are the only term in
 * `landform` with real variance -- the platform is flat by construction and the
 * chamfer is a weak tilt -- so THE LEVEE IS WHAT CARRIES THE ISLAND'S RELIEF,
 * and a constant 40 gives every island the same absolute relief whatever its
 * record says. At the shipped island's three units to a band that is thirteen
 * bands of bank on a twenty-three-band site, so the land fills its vertical.
 * At one unit to a band it is thirteen bands on a SIXTY-EIGHT-band site: the
 * ground never climbs past band 20 against a rock line at 24, and MEASURED over
 * 600 generated islands seventeen came out with NO ROCK AT ALL -- no hearth
 * stone, no camp, on an island the chart offered.
 *
 * SO THE CREST IS WHAT IS LEFT OF THE SITE'S VERTICAL ABOVE THE MARSH PLATFORM.
 * `SITE_HEIGHT_SPAN_UNITS` is the generator's own span and the platform's base
 * is the tide plus a band; the bank rises from one to the other. That is the
 * model already in the file said out loud -- the surviving rock is not
 * an upland, this map's high ground IS its creek banks -- and it makes the
 * island's relief follow the record that claims it.
 *
 * IT REPRODUCES THE SHIPPED ISLAND EXACTLY, and this is the part worth reading
 * twice: 67 - 27 = 40, which is the number that was authored by hand. The
 * placeholder was the right value at the one site it was tuned at, and wrong
 * everywhere else in the space -- `SITE_HEIGHT_SPAN_UNITS`' own history in
 * reverse.
 *
 * FALSIFIED BY: a generated site with no rock, or one whose banks stand so far
 * over the platform that the floodplain reads as canyon (`TW_LEVEE_H`'s own
 * falsifier, unchanged and now asked at every island rather than at one). */
/* THE SITE'S DRY VERTICAL: what is left of the generator's span above the marsh
 * platform, in height units. Forty at the shipped island. */
static int worldgen_dry_h(const world_t *world)
{
    int top = (int)SITE_HEIGHT_SPAN_UNITS - (int)worldgen_platform_h(world);

    /* A site whose tide owns its whole vertical has no dry ground to shape: the
     * platform is already at the top. `site_check` refuses a relief under the
     * range, so this is the belt inside the braces. */
    return (top < 0) ? 0 : top;
}

/* A HEIGHT AUTHORED AT THE SHIPPED ISLAND, RE-READ AS THE SAME SHARE OF THIS
 * SITE'S DRY VERTICAL. Identity at the shipped island, where the dry vertical
 * IS forty, so every number `landform` was tuned with survives unchanged there
 * and travels correctly everywhere else. */
#define TW_DRY_REF      40   /* the shipped island's dry vertical, in units */

static int dry_share(const world_t *world, int shipped)
{
    return (shipped * worldgen_dry_h(world)) / TW_DRY_REF;
}

static int worldgen_levee_h(const world_t *world)
{
    return dry_share(world, TW_LEVEE_H);
}

/* THE SHORE'S GRADIENT, in quarter-units of rise per tile of chamfer distance
 * from the water. See `TW_SHORE_G_*` in worldgen.h for what it answers and how
 * it is falsified. Waves steepen a shoreface; the tide flattens it. */
static int shore_gradient(const world_t *world)
{
    const site_t *s = &world->site;
    int g = TW_SHORE_G_BASE
            + (int)(((unsigned)s->wave * (unsigned)TW_SHORE_G_WAVE)
                    / (unsigned)SITE_TERNARY_TOTAL)
            - (int)(((unsigned)s->tide * (unsigned)TW_SHORE_G_TIDE)
                    / (unsigned)SITE_TERNARY_TOTAL);
    int plat = (int)worldgen_platform_h(world);
    int least;

    if (g < TW_SHORE_G_MIN) { g = TW_SHORE_G_MIN; }
    /* THE CEILING ON THE RUN IS A CEILING ON THE GRADIENT FROM BELOW, because
     * the run is the platform over the slope: a gentler slope than this would
     * put the whole island inside the tidal frame. `+ TW_SHORE_MAX - 1` so the
     * integer division rounds the run DOWN to the cap rather than past it. */
    least = ((plat * TW_SHORE_DEN) + TW_SHORE_MAX - 1) / TW_SHORE_MAX;
    if (g < least) { g = least; }
    return g;
}

/* THE MARSH SURFACE, from the ramp field: it climbs out of the water at the
 * site's own gradient and levels off at the platform. `r` is in quarter-units
 * because the gradient is, so this is the one place the two meet. */
static int shore_base(int r, int plat)
{
    int h = r / TW_SHORE_DEN;

    return (h > plat) ? plat : h;
}

uint16_t worldgen_vein_band(const world_t *world)
{
    unsigned units = (unsigned)site_band_units(&world->site);
    unsigned pb    = (unsigned)worldgen_platform_h(world)
                     / ((units < 1u) ? 1u : units);

    return (uint16_t)((pb < 1u) ? 0u : (pb - 1u));
}

/* THE RESOURCE BANDS, READ OFF THE TIDE'S MARKS (see worldgen.h).
 *
 * THE OFFSETS ARE THIS FUNCTION'S ONLY AUTHORED CONTENT and they are the ones
 * the literals encoded: cockles straddle the neap floor by one band each way,
 * samphire sits in the top band of the covered zone and the first of the
 * occasional one, the bar's top is clay's top, and a bar's gully is the band
 * below the neap floor and the floor itself. Nothing is clamped at the bottom
 * because `site_check` refuses a neap floor of 0, so `floor - 1` is a band. */
static void worldgen_bands_impl(const world_t *world, worldgen_bands_t *out);

void worldgen_bands(const world_t *world, worldgen_bands_t *out)
{
    worldgen_bands_impl(world, out);
}

static void worldgen_bands_impl(const world_t *world, worldgen_bands_t *out)
{
    uint16_t lo;
    uint16_t hi;
    uint16_t floor_b = (uint16_t)world->site.neap_floor_band;
    uint16_t high_b  = (uint16_t)world->site.neap_high_band;

    site_hydro_span(&world->site, SITE_HYDRO_COVERED, &lo, &hi);
    out->clay_lo = lo;
    out->clay_hi = hi;
    out->bar_crest = hi;                       /* clay's top band */
    site_hydro_span(&world->site, SITE_HYDRO_OCCASIONAL, &lo, &hi);
    out->reed_lo = lo;
    out->reed_hi = hi;
    out->cockle_lo   = (uint16_t)(floor_b - 1u);
    out->cockle_hi   = (uint16_t)(floor_b + 1u);
    out->samphire_lo = (uint16_t)(high_b - 1u);
    out->samphire_hi = high_b;
    out->gully_lo    = (uint16_t)(floor_b - 1u);
    out->gully_hi    = floor_b;
}

uint16_t worldgen_rock_band(const site_t *site)
{
    unsigned n   = (unsigned)site_band_count(site);
    unsigned top = (unsigned)site->tide_bands;
    unsigned dry = (n > top) ? (n - top) : 0u;
    unsigned at  = top + ((dry * (unsigned)TW_ROCK_DRY_PERCENT) / 100u);

    /* A FLOOR AND A CEILING, both so the prop window between the tide and the
     * rock is never empty: at least two bands of soil above the spring high,
     * and never so high that the site is all soil and holds no quarry. */
    if (at < (top + (unsigned)TW_ROCK_MIN_ABOVE_TIDE)) {
        at = top + (unsigned)TW_ROCK_MIN_ABOVE_TIDE;
    }
    if ((n > 1u) && (at > (n - 1u))) { at = n - 1u; }
    return (uint16_t)at;
}
/* THE MEASURED CUTS. Each is "bands of this resource's own ground", and the
 * median tile count either side of it over 2,000 generated islands is written
 * beside it -- the number the word stands for. */
#define YIELD_CLAY_BANDS   3u   /* 13 tiles below, 50 above */
#define YIELD_STONE_ABOVE  4u   /* 1,729-3,828 at or below; 332-748 above */

/* REED AND TIMBER ARE NEVER SCARCE ON THIS GENERATOR, and saying so is worth
 * more than a cut that separates 120 stands from 176.
 *
 * MEASURED over 2,000 islands: reed stands run 27 to 412 and trees 109 to 387,
 * against a first camp's bill of THREE stands and FOUR trees. The occasional
 * zone's span does move the count -- 120 at one band, 255 at four -- but the
 * thin end is forty times the bill, and a chart that printed "REED(LITTLE)"
 * over 120 stands would be training the player to ignore the word. Scarcity is
 * only worth a word where it changes what you can do, and on this generator
 * that is clay (13 tiles against a bill of 3) and stone.
 *
 * FALSIFIED BY: `tests/test_overworld.c`'s floor check, which counts the
 * minimum of every resource on every island it builds -- a generator that
 * started producing thin reed would fail the bill there, not pass quietly
 * here. The cut to add back is the occasional span at two bands. */
#define YIELD_REED_BANDS   1u   /* the zone exists at all */
#define YIELD_WOOD_BANDS   1u   /* the prop window exists at all */

worldgen_yield_t worldgen_yield(const site_t *s, uint8_t res)
{
    unsigned rock = (unsigned)worldgen_rock_band(s);
    unsigned top  = (unsigned)s->tide_bands;
    unsigned span;

    switch (res) {
    case SITE_RES_CLAY:
        span = ((unsigned)s->neap_high_band > (unsigned)s->neap_floor_band)
               ? ((unsigned)s->neap_high_band - (unsigned)s->neap_floor_band) : 0u;
        break;
    case SITE_RES_REED:
        span = (top > (unsigned)s->neap_high_band)
               ? (top - (unsigned)s->neap_high_band) : 0u;
        break;
    case SITE_RES_WOOD:
        span = (rock > (top + 1u)) ? (rock - (top + 1u)) : 0u;
        break;
    case SITE_RES_STONE:
    default:
        /* Inverted, and the one case whose ground cannot be absent: the rock
         * line is floored above the tide, so there is always SOME quarry. */
        return ((rock - top) <= (unsigned)YIELD_STONE_ABOVE)
               ? WORLDGEN_YIELD_PLENTY : WORLDGEN_YIELD_LITTLE;
    }
    if (span == 0u) { return WORLDGEN_YIELD_NONE; }
    switch (res) {
    case SITE_RES_CLAY:
        return (span >= (unsigned)YIELD_CLAY_BANDS)
               ? WORLDGEN_YIELD_PLENTY : WORLDGEN_YIELD_LITTLE;
    case SITE_RES_REED:
        return (span >= (unsigned)YIELD_REED_BANDS)
               ? WORLDGEN_YIELD_PLENTY : WORLDGEN_YIELD_LITTLE;
    default:
        return (span >= (unsigned)YIELD_WOOD_BANDS)
               ? WORLDGEN_YIELD_PLENTY : WORLDGEN_YIELD_LITTLE;
    }
}

uint8_t worldgen_resources(const site_t *s)
{
    unsigned r = 0u;
    unsigned b;

    for (b = (unsigned)SITE_RES_WOOD; b <= (unsigned)SITE_RES_STONE; b <<= 1) {
        if (worldgen_yield(s, (uint8_t)b) != WORLDGEN_YIELD_NONE) { r |= b; }
    }
    return (uint8_t)r;
}

/* TW_VEIN_BAND IS DEFINED IN worldgen.h, not here, because the
 * instrument in `scenario.c` must ask "is this tile on ore ground" against the
 * SAME number worldgen placed ore by. A second 5 in the observer would be a
 * duplicate constant in a measurement. It carries its PLACEHOLDER marker
 * with it so `grep -rn PLACEHOLDER src/` is still the inventory. */
/* THE PLACEHOLDER IS DISCHARGED, AND ITS OWN COMMENT PREDICTED THIS.
 *
 * `place_pawns` wants the GUARANTEED-DRY set -- ground above the
 * tide's maximum ceiling. TW_SPAWN_BAND was
 * the placeholder standing in for that ceiling, which is now
 * the site's spring high, and this is the quantity it was waiting for.
 *
 * THE VALUE DOES NOT CHANGE: 8 + 1 is the 9 that was written by hand. What
 * changes is that it can no longer drift. Move the tide's ceiling and spawn
 * follows it, which is what "above the ceiling" meant all along.
 *
 * AND IT MAKES A RELATIONSHIP STRUCTURAL THAT WAS SITTING UNASSERTED: this is
 * the same expression as PROP_BAND_LOW below, so the colony spawns on exactly
 * the lowest band props occupy -- not by coincidence at one seed but because
 * both mean "the first band the tide never reaches". Two independent
 * PLACEHOLDER literals that happened to agree is EV_SEAM_EXHAUSTED's shape:
 * a relationship that looks decided because the numbers line up. Derived from
 * one source, they cannot disagree. */
/* `[AND IT IS A FUNCTION NOW, for the reason the macro's own comment gives.]`
 * "Move the tide's ceiling and spawn follows it" was true of a macro only
 * while the ceiling was a compile-time constant. It is the site's
 * `tide_bands`, so this reads it -- same expression, same value at the shipped
 * site, and it now follows a ceiling that can differ per island. */
static uint16_t worldgen_spawn_band(const world_t *world)
{
    return (uint16_t)((unsigned)world->site.tide_bands + 1u);
}

#define H_BIG 30000

/* Height in SUB-BAND units, one per tile of distance. Generation-time only:
 * written before `band` and never read afterwards. A file-scope static rather
 * than a local because it is 18 KB and worldgen_build is called from a stack
 * that also holds the world. */
static int16_t g_h[WORLD_CELLS];

/* DISTANCE TO THE NEAREST CHANNEL TILE, in tiles. Generation-time only, the
 * same treatment as `g_h` and for the same reason: the LEVEE needs to know how
 * far a tile is from a creek, and `chan` says only whether a tile IS one.
 *
 * A SECOND FILE STATIC RATHER THAN AN ARENA OR WORLD ARRAY, deliberately: a
 * per-tile byte array is 9216 bytes for ONE world against 8192 of arena
 * headroom (the arena was already at 516096 of 524288), and this value is
 * consumed before `worldgen_build` returns. NOTHING SAVES IT, NOTHING HASHES
 * IT, AND NOTHING READS IT AT RUNTIME. */
static int16_t g_dc[WORLD_CELLS];

/* THE MARSH'S SURFACE BEFORE THE BANKS AND THE NOISE, in QUARTER-UNITS. Same
 * treatment as `g_dc` and for the same reasons: generation-time only, consumed
 * before `worldgen_build` returns, saved nowhere and hashed nowhere. */
static int16_t g_ramp[WORLD_CELLS];

/* HOW MANY CREEK HEADS THE LAST BUILD USED. Read by the terrain tool so that
 * saturating TW_MAX_HEADS is REPORTED rather than silently truncating the
 * network -- anything that can skip must say what it validated, not that it
 * succeeded. */
int worldgen_heads_used(void);
static int g_heads_used;

int worldgen_heads_used(void) { return g_heads_used; }

/* See worldgen.h: probes read the shipped field rather than reconstructing it,
 * because a reconstruction that is subtly different does not announce itself. */
const int16_t *worldgen_heights(void) { return g_h; }

static void carve_sea(world_t *world, rng_t *rng, int *side, int *start);
static void carve_channels(world_t *world, rng_t *rng, int side, int start);
static void incise_tile(world_t *world, int idx, int step, int incise);
static void heights_from_water(world_t *world);
static void carve_pockets(world_t *world, rng_t *rng);
static void kinds_from_bands(world_t *world);
static void grow_blob(world_t *world, rng_t *rng, int row, int col, int want,
                      uint8_t kind, uint8_t through, uint16_t max_band);
static void scatter(world_t *world, rng_t *rng);
static void place_pawns(world_t *world);
static uint16_t label_components(const world_t *world);

/* THE SEA. One edge, chosen from the seed and fixed for the site -- which is
 * fixed per site -- what the map must not announce is the flood ORDER rather
 * than the compass. The
 * sea is visible and its direction is free knowledge; that was never the
 * secret. */
/* IT RETURNS `start`, AND THAT IS THE WHOLE REPAIR.
 *
 * `start` was a local and the creek placer had no parameter that could carry
 * it, so `carve_channels` laid its heads out from map index ZERO whatever this
 * function did -- structurally unable to know where the water is. At two of
 * four seeds the two spans did not overlap at all and the drainage never
 * touched the sea.
 *
 * MISSING INFORMATION, NOT A MISCALCULATION. That is why the fix is a
 * signature and not arithmetic. */
static void carve_sea(world_t *world, rng_t *rng, int *side, int *start_out)
{
    int s     = (int)rng_below(rng, 4u);
    int start = (int)rng_below(rng, (uint32_t)(WORLD_W - TW_SEA_SPAN));
    int i;
    int d;

    *side      = s;
    *start_out = start;
    for (i = 0; i < TW_SEA_SPAN; ++i) {
        for (d = 0; d < TW_SEA_DEPTH; ++d) {
            int row;
            int col;

            switch (s) {
            case 0:  row = d;                    col = start + i;        break;
            case 1:  row = (WORLD_H - 1) - d;    col = start + i;        break;
            case 2:  row = start + i;            col = d;                break;
            default: row = start + i;            col = (WORLD_W - 1) - d; break;
            }
            if ((row < 0) || (col < 0) || (row >= WORLD_H) || (col >= WORLD_W)) {
                continue;
            }
            world->kind[world_idx(col, row)] = (uint8_t)K_SEA;
            g_h[world_idx(col, row)] = 0;
        }
    }
}

/* CREEKS. Each starts on the sea span and walks inland. The bed RISES as it
 * goes, which is what a real creek does and what makes flood order interesting
 * -- a bed at band 0 all the way inland would put every neighbouring tile at
 * band 1 and flood-level 1, and flood order would carry no information. */
static void channel_step(rng_t *rng, int side, int *row, int *col);

/* ONE STEP OF A CREEK. Inland two steps in three; the third wanders sideways.
 *
 * ONE rng_below CALL PER STATEMENT, always. C does not specify argument
 * evaluation order, and two calls sharing an argument list once produced
 * DIFFERENT WORLDS FROM THE SAME SEED on host and device. Each build was internally consistent, which is exactly what made
 * it invisible: saves round-tripped perfectly on both. */
static void channel_step(rng_t *rng, int side, int *row, int *col)
{
    int turn = (int)rng_below(rng, 3u);
    int lateral;

    if (turn != 0) {
        switch (side) {
        case 0:  (*row)++; break;
        case 1:  (*row)--; break;
        case 2:  (*col)++; break;
        default: (*col)--; break;
        }
        return;
    }
    lateral = (int)rng_below(rng, 2u);
    if (side <= 1) { *col += (lateral == 0) ? -1 : 1; }
    else           { *row += (lateral == 0) ? -1 : 1; }
}

/* HEADWARD EROSION FROM THE SEA INWARD, with stochastic branching.
 *
 * A worklist of creek heads rather than a fixed set of walks: each head walks
 * inland, and one step in TW_BRANCH_ODDS pushes a new head at the current
 * tile, which then diverges because channel_step is random. That is the
 * reduced-complexity tidal-network model, and carve_channels was already the
 * shape of it -- what was missing was incision and branching.
 *
 * THE BED CARRIES ITS PARENT'S DISTANCE. A branch fifty tiles inland starts at
 * bed fifty, not at zero: it is a tributary of a creek that has already
 * climbed, not a second creek from the sea.
 *
 * The worklist is bounded by TW_MAX_HEADS, so the outer loop has a fixed
 * bound even though n_heads grows inside it. */
/* ONE TILE'S INCISION, AND THE MARK THAT RECORDS IT.
 *
 * EXTRACTED FROM `carve_channels` because adding the mark took that function
 * over the complexity threshold -- and here the
 * checker is right rather than counting branches that are the content: cutting
 * a tile and recording that it was cut is one idea, and the walk around it is
 * another.
 *
 * "MARKED" AND "INCISED" ARE THE SAME EVENT, not two accounts of one. The mark
 * is written inside the same condition, from the same `bed`, so they cannot
 * drift apart -- a second loop deriving marks from heights afterwards is the
 * parallel-copy class, and it would agree with itself even when the carve
 * changed.
 *
 * `+1` so a bed of 0 is still a mark: 0 means NO CHANNEL, and bed zero is the
 * deepest channel there is. Clamped so a long creek cannot wrap to 0 and erase
 * its own mark. */
/* THE CREEK'S BED CLIMBS THE SITE'S OWN TIDAL VERTICAL, NOT A FIXED NUMBER OF
 * HEIGHT UNITS -- and this is the defect
 * found one layer below where it was first filed.
 *
 * `bed = step / incise` is a rise in RAW HEIGHT UNITS, and a height unit is a
 * different fraction of the tide at every site (`site_band_units`). The
 * intertidal ground on this map IS the creek network: `landform` lifts every
 * other land tile to the marsh platform, so a band between the neap marks holds
 * ground only where a creek bed passes through it. MEASURED over 600 generated
 * islands: at six height units to a band the bed climbed to band 4 and stopped,
 * the covered zone held NO ground at all, and the island had no clay -- 26 of
 * 600 islands, with another 57 holding no reed ground for the same reason one
 * zone up. At one unit to a band the bed left the tide after 24 tiles of its
 * 80-tile run and the intertidal was a fringe, which is seed 1234's lost colony.
 *
 * SO THE CLIMB IS A FRACTION OF THE MARSH PLATFORM'S BASE -- the top of the
 * tide plus one band -- taken over the creek's own run. That is what a tidal
 * creek is: it drains the platform to the sea, so its bed crosses the whole
 * intertidal whatever that is worth in height here. The basin's `incise` still
 * sets the gradient and still means what it meant; it now says how steep the
 * climb is against that vertical, with the shipped island's value as one.
 *
 * IT REPRODUCES THE SHIPPED ISLAND EXACTLY. There `platform_h` is 27, the run
 * is 80 and `incise` is 3, so the bed is `27*step/80` against the old `step/3`,
 * and those two agree on EVERY step from 0 to 79 -- checked exhaustively, not
 * by rounding argument.
 *
 * FALSIFIED BY: a generated site whose covered zone holds no ground, which is
 * the state this replaces and which `tools/resprobe` counts. */
#define TW_INCISE_REF    3   /* the shipped island's incise: the gradient's 1 */

static int channel_bed(const world_t *world, int step, int incise)
{
    /* THE RUN THE CLIMB TAKES, AND IT IS CAPPED AT THE CREEK'S OWN LENGTH.
     * A creek that has not reached the platform by the end of its run has left
     * the upper intertidal with no ground in it -- MEASURED, nine of 600
     * islands had no reed zone for exactly that reason, because a river-
     * dominated basin's gentle bed ran out of creek at band five. A tidal
     * creek drains the marsh; one that does not reach the marsh is not one.
     * Below the cap the basin's gradient still does its work: an incise of 1
     * climbs out of the tide in a quarter of the run and is a stream above it. */
    int run = (TW_CHANNEL_LEN * incise) / TW_INCISE_REF;

    if (run > TW_CHANNEL_LEN) { run = TW_CHANNEL_LEN; }
    if (run < 1)              { run = 1; }
    return (step * (int)worldgen_platform_h(world)) / run;
}

static void incise_tile(world_t *world, int idx, int step, int incise)
{
    int bed;
    int mark;

    if (world->kind[idx] == (uint8_t)K_SEA) { return; }

    bed = channel_bed(world, step, incise);
    if (g_h[idx] <= (int16_t)bed) { return; }

    mark = bed + 1;
    if (mark > 255) { mark = 255; }
    g_h[idx] = (int16_t)bed;
    world->chan[idx] = (uint8_t)mark;
}

static void carve_channels(world_t *world, rng_t *rng, int side, int start)
{
    int16_t hrow[TW_MAX_HEADS];
    int16_t hcol[TW_MAX_HEADS];
    int16_t hstep[TW_MAX_HEADS];
    int     n_heads = 0;
    int     h;

    /* THE CHANNEL PARAMETERS NOW COME FROM BASIN FORM, which is what
     * the ternary controls. The default site reproduces the
     * constants these replace exactly. */
    int n_chan = (int)site_channels(&world->site);
    int odds   = (int)site_branch_odds(&world->site);
    int incise = (int)site_incise(&world->site);

    for (h = 0; (h < n_chan) && (n_heads < TW_MAX_HEADS); ++h) {
        /* `start +` IS THE FIX. `off` is an offset INTO the sea
         * span, and the span begins at `start` -- so a head placed at bare
         * `off` sits on a stretch of coast the same LENGTH as the sea and
         * anchored at zero, which is only the sea by coincidence.
         *
         * NO `rng` CALL IS ADDED OR REMOVED. Same draws, same order, same
         * count, so the stream is untouched and the sea's own position is
         * unchanged -- which is the empirical check that the hash move has
         * exactly one cause. */
        int off = start + (int)rng_below(rng, (uint32_t)TW_SEA_SPAN);
        int row;
        int col;

        switch (side) {
        case 0:  row = TW_SEA_DEPTH;                 col = off;                          break;
        case 1:  row = (WORLD_H - 1) - TW_SEA_DEPTH; col = off;                          break;
        case 2:  row = off;                          col = TW_SEA_DEPTH;                 break;
        default: row = off;                          col = (WORLD_W - 1) - TW_SEA_DEPTH; break;
        }
        hrow[n_heads]  = (int16_t)row;
        hcol[n_heads]  = (int16_t)col;
        hstep[n_heads] = 0;
        n_heads++;
    }

    for (h = 0; (h < n_heads) && (h < TW_MAX_HEADS); ++h) {
        int row  = (int)hrow[h];
        int col  = (int)hcol[h];
        int step = (int)hstep[h];
        int k;

        for (k = 0; (k < TW_CHANNEL_LEN) && (step < TW_CHANNEL_LEN); ++k) {
            int idx;
            int roll;

            if ((row < 0) || (col < 0) || (row >= WORLD_H) || (col >= WORLD_W)) {
                break;
            }
            idx = world_idx(col, row);
            incise_tile(world, idx, step, incise);
            /* ONE rng_below PER STATEMENT. Two in one argument list once gave
             * host and device different worlds from the same seed. */
            roll = (int)rng_below(rng, (uint32_t)odds);
            if ((roll == 0) && (n_heads < TW_MAX_HEADS)) {
                hrow[n_heads]  = (int16_t)row;
                hcol[n_heads]  = (int16_t)col;
                hstep[n_heads] = (int16_t)step;
                n_heads++;
            }
            channel_step(rng, side, &row, &col);
            step++;
        }
    }
    g_heads_used = n_heads;
}

static void chamfer_forward(int16_t *f, int step);
static void chamfer_backward(int16_t *f, int step);
static void bands_from_heights(world_t *world);
static void landform(world_t *world);

/* THE CHAMFER NOW TAKES ITS FIELD. It ran on `g_h` alone for a long time;
 * the levee needs the same exact transform over a different seed set, and two
 * copies of a distance transform is the parallel-copy class with an
 * off-by-one waiting in it.
 *
 * `[AND ITS STEP, WHICH IS THE SHORE'S GRADIENT.]` A distance transform with a
 * step of one answers "how many tiles to the water"; with a step of `grad` it
 * answers "how high is a surface that rises at `grad` per tile from every
 * water tile's own level", which is the marsh's own long profile. Same
 * transform, same exactness -- the two-pass chamfer is exact for any uniform
 * step -- and one function rather than a second one that would agree with it
 * today. */
static void chamfer_forward(int16_t *f, int step)
{
    int row;

    for (row = 0; row < WORLD_H; ++row) {
        int col;

        for (col = 0; col < WORLD_W; ++col) {
            int idx = world_idx(col, row);
            int up  = (row > 0) ? (f[world_idx(col, row - 1)] + step) : H_BIG;
            int lf  = (col > 0) ? (f[world_idx(col - 1, row)] + step) : H_BIG;

            if (up < f[idx]) { f[idx] = (int16_t)up; }
            if (lf < f[idx]) { f[idx] = (int16_t)lf; }
        }
    }
}

static void chamfer_backward(int16_t *f, int step)
{
    int row;

    for (row = WORLD_H - 1; row >= 0; --row) {
        int col;

        for (col = WORLD_W - 1; col >= 0; --col) {
            int idx = world_idx(col, row);
            int dn  = (row < (WORLD_H - 1)) ? (f[world_idx(col, row + 1)] + step) : H_BIG;
            int rt  = (col < (WORLD_W - 1)) ? (f[world_idx(col + 1, row)] + step) : H_BIG;

            if (dn < f[idx]) { f[idx] = (int16_t)dn; }
            if (rt < f[idx]) { f[idx] = (int16_t)rt; }
        }
    }
}

/* THE HEIGHT IS PUBLISHED; THE BAND IS NO LONGER STORED.
 *
 * THIS FUNCTION USED TO QUANTISE `g_h` INTO `world->band[]` and throw the
 * remainder away -- but height must be finer than a band, and a stored band
 * cannot be. `world_band()` now derives it on demand from this field.
 *
 * THE DIVISOR IS UNCHANGED AND SO IS THE CLAMP. `site_rise_divisor` still
 * decides how many sub-band steps a band holds, and heights above the ceiling
 * still read as the top band. What is gone is the DISCARDING.
 *
 * SEA IS LEFT AT WHATEVER THE CARVE SET, which is 0, because `carve_sea` seeds
 * `g_h` there and nothing raises it. The old code skipped K_SEA when writing
 * the band; there is nothing to skip now. */
static void bands_from_heights(world_t *world)
{
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        int h = (int)g_h[i];

        if (h < 0)      { h = 0; }
        if (h > 65535)  { h = 65535; }
        world->height[i] = (uint16_t)h;
    }
}

/* ELEVATION IS LANDFORM WITH NOISE, NOT A FUNCTION OF DISTANCE.
 *
 * LANDFORM PRIMARY, NOISE SECONDARY. Decoupling does not mean elevation
 * becomes independent of water: a levee is high because it is beside a
 * channel. The relationship survives and INVERTS LOCALLY. What dies is
 * "further from water, higher, all the way inland."
 *
 * THREE TERMS, AND ONLY THE FIRST SURVIVES FROM THE OLD MODEL:
 *
 *   REGIONAL  the chamfer distance, WEAKENED. It stays because the tide needs
 *             somewhere to go -- a flat platform floods all at once and takes
 *             the ground classes with it. What dies is its
 *             MONOTONIC DOMINANCE, not its existence.
 *   LEVEE     a crest beside a channel falling inland over TW_LEVEE_R tiles.
 *             THIS IS THE INVERSION. Real wetlands show it -- coarse
 *             sediment drops first when a tide overspills -- but the
 *             reference is a source, not an authority: this is a video game.
 *   NOISE     some randomness, so procedural generation actually
 *             introduces some.
 *
 * It has been seen in play: the tide fills visibly through channels, which is
 * the observable this model predicts. `tools/landform.c` proved the height
 * field has that structure; play is the evidence that the structure is
 * legible as water behaviour at play speed, which no probe can establish.
 *
 * MEASURED BEFORE IT SHIPPED, by `tools/landform.c`, on three seeds: the
 * near-channel mean exceeds the platform mean behind it at 9.9, 13.5 and 13.4
 * standard errors. THE PROBE CARRIES ITS OWN NEGATIVE CONTROL because the
 * first form did not: "near exceeds far" is a bare comparison of two sample
 * means and READ AS A LEVEE WITH THE LEVEE TERM ZEROED, on all three seeds.
 *
 * SEA AND CHANNEL BEDS ARE LEFT ALONE. They are water, not landform: the sea
 * is band 0 by construction and a creek bed is what `carve_channels` cut. A
 * levee added to a bed would fill the creek it is supposed to line.
 */
/* THE LANDFORM CONSTANTS LIVE IN worldgen.h, NOT HERE, for the reason
 * `TW_VEIN_BAND` already does: something outside this file reads them.
 * `tools/landform.c` measures this model, and a probe carrying its own copy of
 * the numbers measures a model that is not shipped -- which is exactly what
 * happened while `TW_REGIONAL` was raised from 4 to 8 here and left at 4
 * there. ONE DEFINITION, BOTH READERS. */

/* The same construction `prop_hash` uses: derived from the tile and the seed,
 * stored nowhere, reproducing on load for free. */
static int landform_noise(const world_t *world, int idx);

static int landform_noise(const world_t *world, int idx)
{
    uint32_t h = ((uint32_t)idx ^ world->seed) * 2654435761u;

    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    {
        int a = dry_share(world, TW_NOISE_A);

        return (int)(h % (uint32_t)((2 * a) + 1)) - a;
    }
}

static void landform(world_t *world)
{
    int i;
    int plat;
    int grad;

    for (i = 0; i < WORLD_CELLS; ++i) {
        g_dc[i] = (world->chan[i] != 0u) ? (int16_t)0 : (int16_t)H_BIG;
    }
    chamfer_forward(g_dc, 1);
    chamfer_backward(g_dc, 1);

    plat = (int)worldgen_platform_h(world);
    grad = shore_gradient(world);

    /* THE MARSH'S LONG PROFILE, seeded at each water tile's OWN SURFACE and
     * climbing at the shore's gradient. It is a second field and not `g_h`
     * scaled, and the difference is the whole of it: `g_h` is
     * `min(h_water + tiles)`, which mixes a height in units with a distance in
     * tiles at a fixed one-to-one, so scaling it scales the water's level too
     * and an upper creek whose bed has reached the platform pulls the ground
     * beside it back DOWN. Seeding the height and stepping by the gradient
     * gives `min(h_water + tiles * gradient)`, which is what a surface rising
     * away from its drainage is. Measured, that mistake cost a 68-band island
     * eighteen bands of its relief. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        g_ramp[i] = ((world->kind[i] == (uint8_t)K_SEA) ||
                     (world->chan[i] != 0u))
                    ? (int16_t)((int)g_h[i] * TW_SHORE_DEN)
                    : (int16_t)H_BIG;
    }
    chamfer_forward(g_ramp, grad);
    chamfer_backward(g_ramp, grad);

    for (i = 0; i < WORLD_CELLS; ++i) {
        int lev = 0;
        int base;
        int h;

        if (world->kind[i] == (uint8_t)K_SEA) { continue; }
        if (world->chan[i] != 0u)             { continue; }

        /* THE PLATFORM IS FLAT AND UNIFORM WHERE THE MARSH HAS
         * REACHED IT, and a ramp below that. See `TW_SHORE_G_*`: the shelf was
         * what made the intertidal a ribbon at every site. Above the ramp this
         * is `worldgen_platform_h` exactly, so nothing inland moves. */
        base = shore_base((int)g_ramp[i], plat);
        if (g_dc[i] < TW_LEVEE_R) {
            lev = (worldgen_levee_h(world) * (TW_LEVEE_R - (int)g_dc[i]))
                  / TW_LEVEE_R;
            /* THE BANK IS BUILT ON THE MARSH, AND THERE IS NO MARSH BELOW THE
             * MARSH PLATFORM. A levee is an accumulation of sediment dropped
             * when the tide
             * overspills its channel onto vegetated ground -- so a creek
             * crossing an open mudflat has no bank to speak of, and one
             * crossing the mature platform has the full crest. Without this
             * the ramp would be pointless: `worldgen_levee_h` is the whole dry
             * vertical, so every creek on the new flats would carry a wall of
             * safe ground four tiles wide on each side and the intertidal
             * would be a ribbon again with extra arithmetic. */
            lev = (lev * base) / plat;
        }
        h = base
            + dry_share(world, ((int)g_h[i] * TW_REGIONAL) / TW_REG_DIV)
            + lev
            + landform_noise(world, i);
        /* A NEGATIVE HEIGHT WOULD BAND TO ZERO AND READ AS SEA-LEVEL GROUND.
         * The noise floor is -TW_NOISE_A, so this clamps rather than trusting
         * the terms to stay positive. */
        if (h < 0) { h = 0; }
        g_h[i] = (int16_t)h;
    }
}

/* GROUND RISES WITH DISTANCE FROM WATER. Two chamfer passes, forward and
 * backward, which is EXACT for a 4-neighbour distance transform -- no
 * iteration count to tune and no convergence to assume. */
static void heights_from_water(world_t *world)
{
    chamfer_forward(g_h, 1);
    chamfer_backward(g_h, 1);
    landform(world);
    bands_from_heights(world);
}

/* DEPRESSIONS AWAY FROM THE CREEKS. Low ground whose route to the sea CLIMBS,
 * which gives both sealed rooms and late-flooding ground without authoring
 * either: where
 * the rim happens to rise past TW_ROCK_BAND the pocket is sealed, and where
 * it does not the pocket still floods late.
 *
 * THE BALANCE LEVER LIVES HERE and is deliberately not tuned. Enclosed low
 * ground is ore the tide can never reach, so large pockets take the tide's
 * teeth out and zero pockets leave no sealed room. The tiles are COUNTED
 * and the number is not gated, which is the right treatment for a quantity
 * nothing authors. */
static void deepen(world_t *world, int prow, int pcol, uint8_t depth);
static int  g_w_kind_is_sea(const world_t *world, int idx);

static int g_w_kind_is_sea(const world_t *world, int idx)
{
    return (world->kind[idx] == (uint8_t)K_SEA) ? 1 : 0;
}

/* A pocket only DEEPENS ground; it never raises it, so a pocket landing on a
 * creek cannot dam it and cut the map's water routes. */
static int inner(int row, int col);

/* Inside the map and off the border ring. Named because four call sites had
 * the same four comparisons and the lint counts each one. */
static int inner(int row, int col)
{
    return (row >= 1) && (col >= 1) &&
           (row < (WORLD_H - 1)) && (col < (WORLD_W - 1));
}

static void deepen(world_t *world, int prow, int pcol, uint8_t depth)
{
    int dr;

    for (dr = -TW_POCKET_R; dr <= TW_POCKET_R; ++dr) {
        int adr  = (dr < 0) ? -dr : dr;
        int span = TW_POCKET_R - adr;   /* a diamond, without a per-tile test */
        int dc;

        for (dc = -span; dc <= span; ++dc) {
            int row = prow + dr;
            int col = pcol + dc;
            int idx = world_idx(col, row);

            uint16_t prev;

            if (inner(row, col) == 0)               { continue; }
            if (g_w_kind_is_sea(world, idx) != 0)   { continue; }
            prev = world->height[idx];
            /* THE POCKET FLOOR, IN HEIGHT. `depth` is a BAND, so it is scaled
             * to the band's own boundary -- the pocket is authored at band
             * granularity.
             *
             * `world_set_band` is the helper for exactly this: it owns the
             * band-to-height scaling and every other call site uses it. The
             * scaling is not re-derived here, so the writer and
             * `world_band`'s reader cannot drift apart. (Scaling through
             * `site_rise_divisor` instead of `site_band_units` once gave two
             * divisors: a band authored here came back as a different band
             * when read, wrong at 24 of 80 reliefs, scattered, including the
             * shipped relief of 16.) */
            /* THE STAMP ONLY LOWERS, WHICH IS WHAT MAKES IT A POCKET AND NOT
             * A PLATEAU. `world_set_band` writes unconditionally, so ground
             * already at or below the floor has its original height put back --
             * the guard the previous version carried as `if (height > floor_h)`
             * and which must survive the change to the helper. */
            world_set_band(world, idx, (unsigned)depth);
            if (prev <= world->height[idx]) { world->height[idx] = prev; }
        }
    }
}

static void carve_pockets(world_t *world, rng_t *rng)
{
    int p;

    for (p = 0; p < TW_POCKETS; ++p) {
        int prow = (int)rng_below(rng, (uint32_t)WORLD_H);
        int pcol = (int)rng_below(rng, (uint32_t)WORLD_W);
        int depth = (int)rng_below(rng, 3u);

        deepen(world, prow, pcol, (uint8_t)depth);
    }
}

/* ROCK IS HIGH GROUND. The map's walls are ridges rather than a cave's
 * negative space, which is what makes an enclosed pocket possible without
 * anything authoring one.
 *
 * A CREEK BANK IS NOT ROCK: tides don't make stones, and levees are an
 * accumulation of sediment. A levee is deposited by the tide overspilling the
 * channel, coarse sediment dropping first at the margin. It is the one
 * landform on this map whose material is stated by the source, and it is
 * sediment.
 *
 * `[WHAT THIS REPAIRED, MEASURED RATHER THAN ARGUED.]` `TW_LEVEE_H` 40 over a
 * band unit of 3 is THIRTEEN BANDS of levee standing on a platform whose base
 * is band 9, so a full-height crest sits at band 22 against a rock line of 12
 * -- **ten bands inside stone, at every relief in the site space, by
 * construction.** The creeks were therefore walled in by their own banks:
 * every one of the 637 tiles sealing the drainage off from the
 * colony at one seed was within `TW_LEVEE_R` of a channel, and the colony could
 * reach 6 tiles of intertidal ground out of 663.
 *
 * `[WHAT IT DOES NOT REPAIR, STATED SO NOBODY READS IT AS DONE.]` **The
 * surviving rock is not an upland.** It occupies bands 12-15 against a map
 * maximum of 22, which is the platform's base of 9 plus the noise term's +-6
 * crossing the rock line -- **a per-tile hash, not geology** -- and 16-26% of
 * it is isolated single tiles. A band-indexed rock rule assumes elevation is
 * geology; on this composition elevation is platform plus noise plus levee
 * and none of the three is.
 *
 * **AND THE DEPICTION HALF IS NOT BUILT.** One piece
 * of art would serve two purposes. A levee that stops being `K_WALL` does not
 * thereby acquire a look -- it draws as ordinary floor, which is the same
 * conflation from the other end: a raised sediment bank rendered as flat
 * marsh. That needs the ground classes. */
/* BARS AND GULLIES. Beside the lower creeks the flats get raised sand bars,
 * each ringed by a gully that opens into the creek, with an apron rising from
 * the gully back to the platform. The flood reaches the gully through the
 * creek a band or two before it reaches the bar's top, so whoever is out on
 * the bar has the way home go under while the bar is still dry; then the bar
 * goes under too. Clay lies on the bars (`scatter`). */
#define TW_BARS            7    /* TUNE: bars tried per map */
#define TW_BAR_TRIES      64    /* TUNE: creek anchors tried per bar */
#define TW_BAR_LEN_MIN     5    /* TUNE: half-length along the creek, tiles */
#define TW_BAR_LEN_SPAN    4    /* TUNE: ... plus up to this less one */
#define TW_BAR_WID_MIN     2    /* TUNE: half-width across it */
#define TW_BAR_WID_SPAN    2    /* TUNE */
#define TW_BAR_RING        2    /* TUNE: the gully's width; 2 closes it to walkers */
#define TW_BAR_APRON       6    /* TUNE: tiles from the gully up to the platform */
#define TW_BAR_ANCHOR_LO   1u   /* the lowest creek bed a bar sits beside */
#define TW_BAR_CLAY_MIN    6    /* TUNE: clay beds a bar tries for, at least */
#define TW_BAR_CLAY_SPAN   5    /* TUNE: ... plus up to this less one */
#define TW_BAR_SPAN (((TW_BAR_LEN_MIN + TW_BAR_LEN_SPAN + TW_BAR_RING + TW_BAR_APRON) * 3 / 2) * 2 + 1)
#define TW_BAR_BOX  (TW_BAR_SPAN * TW_BAR_SPAN)

/* The top of every bar stands at least two bands over its gully: one band
 * would put the bar's edge under water the step the gully closes.
 *
 * `[A RUNTIME CHECK NOW, BECAUSE THE BANDS IT CHECKS ARE THE SITE'S.]` It was
 * a negative-size typedef over three literals. The literals are gone -- crest
 * and gully derive from the neap marks -- so the same three inequalities are
 * asserted against the live values, once per build, at the one place bars are
 * placed. A site whose marks make bars impossible places none rather than
 * failing to compile, which is the right answer for a value a generator
 * samples: the BUILD cannot be wrong about a site it has not seen. */
static int bar_bands_ok(const world_t *world)
{
    worldgen_bands_t b;

    worldgen_bands(world, &b);
    return (b.bar_crest >= (b.gully_hi + 2u)) &&
           (b.bar_crest <= b.clay_hi) &&
           (b.gully_lo > (uint16_t)TW_BAR_ANCHOR_LO);
}

/* Per tile: 0, or a bar's number (1..) on its top, or BAR_RING_MARK + bar
 * number in its gully. Read by scatter for the clay. */
#define BAR_RING_MARK 64u
static uint8_t  g_bar[WORLD_CELLS];
static int16_t  g_bar_row[TW_BARS];
static int16_t  g_bar_col[TW_BARS];
static int      g_bar_n;
static int32_t  g_bar_undo_idx[TW_BAR_BOX];
static uint16_t g_bar_undo_h[TW_BAR_BOX];
static uint8_t  g_bar_reach[WORLD_CELLS];
static uint16_t g_bar_anchor[WORLD_CELLS];

#define TW_BAR_WOBBLE     30    /* TUNE: percent the outline swells or pinches */
#define TW_BAR_WOBBLE_CELL 4    /* tiles between the wobble's control points */
#define TW_BAR_SHEAR       2    /* TUNE: a bar leans up to this many quarters */

/* Smooth integer noise, -TW_BAR_WOBBLE..TW_BAR_WOBBLE: hashed control points
 * every TW_BAR_WOBBLE_CELL tiles, blended bilinearly, so outlines bulge and
 * pinch instead of reading as drawn ellipses. */
static int bar_wobble_at(uint32_t seed, int gx, int gy)
{
    uint32_t h = ((uint32_t)gx * 73856093u) ^ ((uint32_t)gy * 19349663u) ^ (seed * 83492791u);

    h ^= h >> 13;
    h *= 2246822519u;
    h ^= h >> 16;
    return (int)(h % (uint32_t)((2 * TW_BAR_WOBBLE) + 1)) - TW_BAR_WOBBLE;
}

static int bar_wobble(uint32_t seed, int row, int col)
{
    int c  = TW_BAR_WOBBLE_CELL;
    int gx = col / c;
    int gy = row / c;
    int fx = col % c;
    int fy = row % c;

    return ((bar_wobble_at(seed, gx, gy) * (c - fx) * (c - fy)) +
            (bar_wobble_at(seed, gx + 1, gy) * fx * (c - fy)) +
            (bar_wobble_at(seed, gx, gy + 1) * (c - fx) * fy) +
            (bar_wobble_at(seed, gx + 1, gy + 1) * fx * fy)) / (c * c);
}

/* Inside the ellipse with half-axes `a` (along) and `b` (across), swollen by
 * `wob` percent? */
static int in_ellipse(int du, int dv, int a, int b, int wob)
{
    return (((du * du * b * b) + (dv * dv * a * a)) * 100) <= (a * a * b * b * (100 + wob));
}

/* 0 outside, 1 on top, 2 in the gully, 3.. apron step (k + 2). */
static int bar_zone(int du, int dv, int a, int b, int wob)
{
    int k;

    if (in_ellipse(du, dv, a, b, wob)) { return 1; }
    if (in_ellipse(du, dv, a + TW_BAR_RING, b + TW_BAR_RING, wob)) { return 2; }
    for (k = 1; k <= TW_BAR_APRON; ++k) {
        if (in_ellipse(du, dv, a + TW_BAR_RING + k, b + TW_BAR_RING + k, wob)) {
            return k + 2;
        }
    }
    return 0;
}

typedef struct {
    int      row, col;   /* centre */
    int      a, b;       /* half-axes along and across the creek */
    int      vertical;   /* the long axis runs along rows */
    int      shear;      /* lean, in quarters of a tile per tile */
    unsigned gully;      /* the gully's band */
    uint32_t seed;       /* the outline's wobble */
} bar_t;

static int bar_du(const bar_t *br, int row, int col)
{
    return br->vertical ? (row - br->row) : (col - br->col);
}

static int bar_dv(const bar_t *br, int row, int col)
{
    int du = bar_du(br, row, col);
    int dv = br->vertical ? (col - br->col) : (row - br->row);

    return dv - ((du * br->shear) / 4);
}

static int bar_zone_at(const bar_t *br, int row, int col)
{
    int wob = bar_wobble(br->seed, row, col);

    return bar_zone(bar_du(br, row, col), bar_dv(br, row, col), br->a, br->b, wob);
}

/* Can a bar stand here: inside the playable ground, off the other bars, and
 * with no creek through its top? */
static int bar_fits(const world_t *world, const bar_t *br)
{
    int reach = (((br->a > br->b) ? br->a : br->b) + TW_BAR_RING + TW_BAR_APRON) * 3 / 2;
    int row;

    for (row = br->row - reach; row <= br->row + reach; ++row) {
        int col;

        for (col = br->col - reach; col <= br->col + reach; ++col) {
            int zone = bar_zone_at(br, row, col);
            int idx;

            if (zone == 0) { continue; }
            if ((row < WORLD_MARGIN) || (col < WORLD_MARGIN) ||
                (row >= (WORLD_H - WORLD_MARGIN)) || (col >= (WORLD_W - WORLD_MARGIN))) {
                if (zone <= 2) { return 0; }
                continue;
            }
            idx = world_idx(col, row);
            if (zone <= 2) {
                if (g_bar[idx] != 0u)                                  { return 0; }
                if (world->kind[idx] == (uint8_t)K_SEA)                { return 0; }
                if ((zone == 1) && (world->chan[idx] != 0u))           { return 0; }
            } else if ((g_bar[idx] != 0u) && (g_bar[idx] < BAR_RING_MARK)) {
                return 0;
            }
        }
    }
    return 1;
}

/* Sculpt one bar; returns the number of tiles changed (for the undo). */
static int bar_sculpt(world_t *world, rng_t *rng, const bar_t *br, uint8_t id)
{
    unsigned u      = (unsigned)site_band_units(&world->site);
    int      reach  = (((br->a > br->b) ? br->a : br->b) + TW_BAR_RING + TW_BAR_APRON) * 3 / 2;
    int      e_full = br->a * br->a * br->b * br->b;
    worldgen_bands_t bands;
    int      crest;
    int      edge;
    int      gully  = (int)(br->gully * u);
    int      apron0 = (int)((br->gully + 1u) * u);
    int      plat   = (int)worldgen_platform_h(world);
    int      n      = 0;
    int      row;

    worldgen_bands(world, &bands);
    crest = (int)((((unsigned)bands.bar_crest + 1u) * u) - 1u);
    edge  = (int)(((unsigned)bands.bar_crest - 1u) * u);

    for (row = br->row - reach; row <= br->row + reach; ++row) {
        int col;

        for (col = br->col - reach; col <= br->col + reach; ++col) {
            int du   = bar_du(br, row, col);
            int dv   = bar_dv(br, row, col);
            int wob  = bar_wobble(br->seed, row, col);
            int zone = bar_zone(du, dv, br->a, br->b, wob);
            int idx;
            int h;

            if (zone == 0) { continue; }
            if (inner(row, col) == 0) { continue; }
            idx = world_idx(col, row);
            if (world->kind[idx] == (uint8_t)K_SEA) { continue; }
            if (zone == 1) {
                int ew = e_full * (100 + wob);
                int e  = ((du * du * br->b * br->b) + (dv * dv * br->a * br->a)) * 100;

                /* A dome: the crest in the middle, the edge a band down. */
                h = edge + (((crest - edge) * (ew - e)) / ew);
            } else if (zone == 2) {
                h = gully + (int)rng_below(rng, u);
            } else {
                h = apron0 + (((plat - apron0) * (zone - 2)) / TW_BAR_APRON)
                    + (int)rng_below(rng, 2u);
            }
            if ((zone != 1) && (h >= (int)world->height[idx])) { continue; }
            if (n < TW_BAR_BOX) {
                g_bar_undo_idx[n] = (int32_t)idx;
                g_bar_undo_h[n]   = world->height[idx];
                n++;
            }
            world->height[idx] = (uint16_t)h;
            if (zone == 1)      { g_bar[idx] = id; }
            else if (zone == 2) { g_bar[idx] = (uint8_t)(BAR_RING_MARK + id); }
            else                { (void)0; }
        }
    }
    return n;
}

static int32_t g_bar_q[WORLD_CELLS];
static uint8_t g_bar_seen[WORLD_CELLS];

/* Is the bar a trap? The flood must reach its gully through the creek at the
 * band over the gully, and once the gully is too deep to wade the bar's top
 * must have no dry way to ground the spring high never reaches. Otherwise it
 * is taken back. */
static int bar_is_trap(const world_t *world, const bar_t *br, uint8_t id)
{
    unsigned u     = (unsigned)site_band_units(&world->site);
    unsigned level = br->gully + 2u;
    int      found = 0;
    int      head  = 0;
    int      tail  = 0;
    int      i;

    tide_water_reaches(world, (uint8_t)(br->gully + 1u), g_bar_reach);
    for (i = 0; (i < WORLD_CELLS) && (found == 0); ++i) {
        if ((g_bar[i] == (uint8_t)(BAR_RING_MARK + id)) && (g_bar_reach[i] != 0u)) {
            found = 1;
        }
    }
    if (found == 0) { return 0; }
    tide_water_reaches(world, (uint8_t)level, g_bar_reach);
    (void)memset(g_bar_seen, 0, sizeof g_bar_seen);
    i = world_idx(br->col, br->row);
    if (g_bar[i] != id) { return 0; }
    g_bar_seen[i] = 1u;
    g_bar_q[tail++] = (int32_t)i;
    while (head < tail) {
        int idx = (int)g_bar_q[head++];
        int row = idx / WORLD_W;
        int col = idx % WORLD_W;
        int nbr[4];
        int d;

        if (world_band(world, idx) >= (uint16_t)world->site.tide_bands) { return 0; }
        nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
        nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
        nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
        nbr[3] = (col > 0)             ? (idx - 1)       : -1;
        for (d = 0; d < 4; ++d) {
            int n = nbr[d];

            if ((n < 0) || (g_bar_seen[n] != 0u))              { continue; }
            if (world->kind[n] == (uint8_t)K_SEA)              { continue; }
            if ((g_bar_reach[n] != 0u) &&
                ((level * u) > ((unsigned)world->height[n] + u))) { continue; }
            g_bar_seen[n] = 1u;
            g_bar_q[tail++] = (int32_t)n;
        }
    }
    return 1;
}

static void bar_undo(world_t *world, int n, uint8_t id)
{
    int i;

    for (i = n - 1; i >= 0; --i) {
        world->height[g_bar_undo_idx[i]] = g_bar_undo_h[i];
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((g_bar[i] == id) || (g_bar[i] == (uint8_t)(BAR_RING_MARK + id))) {
            g_bar[i] = 0u;
        }
    }
}

int worldgen_bars_used(void);
int worldgen_bars_used(void) { return g_bar_n; }

static void shape_flats(world_t *world, int side)
{
    rng_t rng;
    worldgen_bands_t bands;
    int   k;

    int   n_anchor = 0;
    int   i;

    /* Cleared before any early return: a site with no bars must not inherit
     * the last island's, or its floor test depends on what was built before. */
    (void)memset(g_bar, 0, sizeof g_bar);
    g_bar_n = 0;
    /* THE BARS' GEOMETRY MUST FIT BETWEEN THE MARKS, or none is placed. The
     * compile-time check this replaces could only ever ask about one site. */
    if (bar_bands_ok(world) == 0) { return; }
    worldgen_bands(world, &bands);
    rng_seed(&rng, (uint64_t)world->seed, 83uLL);
    /* The anchors: the lower creek's bed, where a bar can sit beside it. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        uint16_t b = world_band(world, i);

        if (world->chan[i] == 0u)                        { continue; }
        if (world->kind[i] == (uint8_t)K_SEA)            { continue; }
        if ((b < (uint16_t)TW_BAR_ANCHOR_LO) || (b > bands.gully_hi)) { continue; }
        g_bar_anchor[n_anchor] = (uint16_t)i;
        n_anchor++;
    }
    if (n_anchor == 0) { return; }
    for (k = 0; k < TW_BARS; ++k) {
        int t;

        for (t = 0; t < TW_BAR_TRIES; ++t) {
            bar_t    br;
            int      aidx = (int)g_bar_anchor[rng_below(&rng, (uint32_t)n_anchor)];
            int      arow = aidx / WORLD_W;
            int      acol = aidx % WORLD_W;
            int      dir  = (rng_below(&rng, 2u) == 0u) ? -1 : 1;
            int      off;
            uint16_t ab;
            uint8_t  id = (uint8_t)(g_bar_n + 1);
            int      n;

            br.a        = TW_BAR_LEN_MIN + (int)rng_below(&rng, (uint32_t)TW_BAR_LEN_SPAN);
            br.b        = TW_BAR_WID_MIN + (int)rng_below(&rng, (uint32_t)TW_BAR_WID_SPAN);
            br.gully    = (unsigned)bands.gully_lo +
                          rng_below(&rng, (uint32_t)(bands.gully_hi
                                                     - bands.gully_lo) + 1u);
            br.vertical = (side <= 1) ? 1 : 0;
            br.shear    = (int)rng_below(&rng, (uint32_t)((2 * TW_BAR_SHEAR) + 1)) - TW_BAR_SHEAR;
            br.seed     = world->seed ^ ((uint32_t)(k * 97 + t) * 2654435761u);
            ab = world_band(world, aidx);
            if (ab > (uint16_t)br.gully) { continue; }
            /* Beside the creek: the gully's near side takes in the anchor. */
            off = (br.b + TW_BAR_RING) * dir;
            br.row = br.vertical ? arow : (arow + off);
            br.col = br.vertical ? (acol + off) : acol;
            if (!bar_fits(world, &br)) { continue; }
            n = bar_sculpt(world, &rng, &br, id);
            if (!bar_is_trap(world, &br, id)) { bar_undo(world, n, id); continue; }
            g_bar_row[g_bar_n] = (int16_t)br.row;
            g_bar_col[g_bar_n] = (int16_t)br.col;
            g_bar_n++;
            break;
        }
    }
}

#define TW_STONE_CLUMP_MAX 2 /* TUNE: rock clumps this small or smaller become walkable rubble */

/* Scattered one- and two-block rock reads as a maze of pillars; as rubble it
 * is walkable, while larger clumps stay solid to quarry. */
static void small_rock_to_rubble(world_t *world)
{
    static uint8_t done[WORLD_CELLS];
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) { done[i] = 0u; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        int part[TW_STONE_CLUMP_MAX + 1];
        int n = 0;
        int head = 0;
        int k;

        if ((done[i] != 0u) || (world->kind[i] != (uint8_t)K_WALL)) { continue; }
        done[i] = 1u;
        part[n++] = i;
        while ((head < n) && (n < (TW_STONE_CLUMP_MAX + 1))) {
            int t = part[head++];
            int c = t % WORLD_W;
            int r = t / WORLD_W;
            int nbr[4];
            int d;

            nbr[0] = (c > 0) ? (t - 1) : -1;
            nbr[1] = (c < (WORLD_W - 1)) ? (t + 1) : -1;
            nbr[2] = (r > 0) ? (t - WORLD_W) : -1;
            nbr[3] = (r < (WORLD_H - 1)) ? (t + WORLD_W) : -1;
            for (d = 0; (d < 4) && (n < (TW_STONE_CLUMP_MAX + 1)); ++d) {
                if ((nbr[d] >= 0) && (done[nbr[d]] == 0u) &&
                    (world->kind[nbr[d]] == (uint8_t)K_WALL)) {
                    done[nbr[d]] = 1u;
                    part[n++] = nbr[d];
                }
            }
        }
        if (n <= TW_STONE_CLUMP_MAX) {
            for (k = 0; k < n; ++k) { world->kind[part[k]] = (uint8_t)K_RUBBLE; }
        }
    }
}

static void kinds_from_bands(world_t *world)
{
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        if (world->kind[i] == (uint8_t)K_SEA) { continue; }
        /* `g_dc` IS THE DISTANCE-TO-CHANNEL FIELD `landform` ALREADY BUILT,
         * and it is read rather than recomputed so the exclusion cannot drift
         * from the term it excludes. `heights_from_water` runs `landform`
         * before this, so it is live. THE SAME `< TW_LEVEE_R` TEST THAT
         * APPLIES THE LEVEE (`:647`) EXEMPTS IT -- one predicate, two readers,
         * and if it ever moves both move together. */
        /* ONE CONDITION, NOT TWO ARMS WITH THE SAME BODY: a levee tile and
         * a low tile are both floor, and spelling them as separate branches
         * says they are different cases when they are not. */
        if ((g_dc[i] >= TW_LEVEE_R) &&
            (world_band(world, i) >= worldgen_rock_band(&world->site))) {
            world->kind[i] = (uint8_t)K_WALL;
        } else {
            world->kind[i] = (uint8_t)K_FLOOR;
        }
    }
}

static void grow_blob(world_t *world, rng_t *rng, int row, int col, int want,
                      uint8_t kind, uint8_t through, uint16_t max_band)
{
    int placed = 0;
    int step;

    for (step = 0; (step < (want * 8)) && (placed < want); ++step) {
        int idx;

        if ((row < 1) || (col < 1) ||
            (row >= (WORLD_H - 1)) || (col >= (WORLD_W - 1))) { return; }
        idx = world_idx(col, row);
        if ((world->kind[idx] == through) && (world_band(world, idx) <= max_band)) {
            world->kind[idx] = kind;
            placed++;
        }
        switch (rng_below(rng, 4u)) {
        case 0:  row--; break;
        case 1:  row++; break;
        case 2:  col--; break;
        default: col++; break;
        }
    }
}

/* THE WALKABLE COMPONENTS AND THE FLOOD FILL'S QUEUE. Declared here rather
 * than beside `place_pawns` because `scatter` asks the same question one pass
 * earlier: clay is only laid where the colony can walk to it. */
static uint16_t g_comp[WORLD_CELLS];   /* component label, 0 = not walkable */
static int32_t  g_spawn_q[WORLD_CELLS];
static uint16_t g_cand[WORLD_CELLS];

/* Where a spring high can reach: scatter's scratch. */
static uint8_t g_spring_wet[WORLD_CELLS];

/* THE FLATS -- THE GROUND CLAY LIVES ON, as a mask rather than as a band test
 * repeated at four call sites.
 *
 * It is floor in the covered zone that a neap high can actually flow to, which
 * is exactly the set the old place-then-prune pass ended up with: `g_spring_wet`
 * is `tide_water_reaches(neap_high)`, so a tile in it is already at or below
 * `clay_hi`, and the prune's other arm was the `clay_lo` test. What changes is
 * that the set is known BEFORE anything is placed instead of after, which is
 * what lets a bed be counted, budgeted and kept on the strip. */
static uint8_t g_clay_ok[WORLD_CELLS];

/* The same set as a list, so a bed's start is DRAWN rather than rejected for.
 * Rejection sampling was the first shape and it is why this needs saying: on a
 * narrow strip the flats are 2% of the map, sixty-four draws miss them a
 * quarter of the time, and a miss is indistinguishable from an island with no
 * flats. Sixty of 600 islands came out with no clay over ground that was
 * there -- the exact failure the density rule exists to end, reintroduced by
 * the sampler under it. A list cannot miss. */
static int32_t g_clay_list[WORLD_CELLS];

/* Can the colony walk to this tile's edge? A bed on a scrap of flats cut off
 * by open water is not a resource, and MEASURED, two islands of 2,000 put
 * every one of their beds on such a scrap -- the island read as having clay
 * and the colony could not reach a tile of it. The component labels are the
 * ones spawn uses, taken before any bed is laid; laying beds changes them,
 * which is why `place_pawns` takes them again. */
static int clay_in_reach(int i, uint16_t main_label)
{
    int row = i / WORLD_W;
    int col = i % WORLD_W;

    if (main_label == 0u) { return 1; }
    return (((row > 0) && (g_comp[i - WORLD_W] == main_label)) ||
            ((row < (WORLD_H - 1)) && (g_comp[i + WORLD_W] == main_label)) ||
            ((col > 0) && (g_comp[i - 1] == main_label)) ||
            ((col < (WORLD_W - 1)) && (g_comp[i + 1] == main_label))) ? 1 : 0;
}

static int clay_ground(world_t *world, const worldgen_bands_t *b)
{
    uint16_t main_label = label_components(world);
    int      n = 0;
    int      i;

    tide_water_reaches(world, world->site.neap_high_band, g_spring_wet);
    for (i = 0; i < WORLD_CELLS; ++i) {
        uint16_t band = world_band(world, i);
        /* Not on rock: on a rocky shore the clay lies in the coves. */
        int      ok   = ((world->kind[i] == (uint8_t)K_FLOOR) &&
                         (world->ground[i] == (uint8_t)GROUND_OPEN) &&
                         (g_spring_wet[i] != 0u) &&
                         (clay_in_reach(i, main_label) != 0) &&
                         (band >= b->clay_lo) && (band <= b->clay_hi)) ? 1 : 0;

        g_clay_ok[i] = (uint8_t)ok;
        if (ok != 0) {
            g_clay_list[n] = (int32_t)i;
            n++;
        }
    }
    return n;
}

/* One bed: a random walk that stays on the flats, so a bed hugs the strip it
 * lies on instead of wandering off it and being pruned. Returns what it laid.
 * A tile already turned to clay is still walkable ground for the walk -- the
 * mask says where the flats ARE, `kind` says what has been placed on them. */
static int grow_clay(world_t *world, rng_t *rng, int row, int col, int want)
{
    int placed = 0;
    int step;

    for (step = 0; (step < (want * 8)) && (placed < want); ++step) {
        int idx = world_idx(col, row);
        int nr  = row;
        int nc  = col;

        if ((g_clay_ok[idx] != 0u) && (world->kind[idx] == (uint8_t)K_FLOOR)) {
            world->kind[idx] = (uint8_t)K_VEIN;
            placed++;
        }
        switch (rng_below(rng, 4u)) {
        case 0:  nr--; break;
        case 1:  nr++; break;
        case 2:  nc--; break;
        default: nc++; break;
        }
        if ((inner(nr, nc) != 0) && (g_clay_ok[world_idx(nc, nr)] != 0u)) {
            row = nr;
            col = nc;
        }
    }
    return placed;
}

/* A clay bed on bar `id`'s top: a random walk that stays on the bar. Returns
 * what it laid, so the budget below counts it. */
static int grow_bar_clay(world_t *world, rng_t *rng, int k)
{
    uint8_t id   = (uint8_t)(k + 1);
    int     row  = (int)g_bar_row[k];
    int     col  = (int)g_bar_col[k];
    int     want = TW_BAR_CLAY_MIN + (int)rng_below(rng, (uint32_t)TW_BAR_CLAY_SPAN);
    int     placed = 0;
    int     step;

    for (step = 0; (step < (want * 8)) && (placed < want); ++step) {
        int idx = world_idx(col, row);
        int nr  = row;
        int nc  = col;

        if ((world->kind[idx] == (uint8_t)K_FLOOR) && (g_clay_ok[idx] != 0u)) {
            world->kind[idx] = (uint8_t)K_VEIN;
            placed++;
        }
        switch (rng_below(rng, 4u)) {
        case 0:  nr--; break;
        case 1:  nr++; break;
        case 2:  nc--; break;
        default: nc++; break;
        }
        if ((inner(nr, nc) != 0) && (g_bar[world_idx(nc, nr)] == id)) {
            row = nr;
            col = nc;
        }
    }
    return placed;
}

static void scatter(world_t *world, rng_t *rng)
{
    worldgen_bands_t bands;
    int i;

    worldgen_bands(world, &bands);

    /* CLAY BEDS LIE IN THE FLATS THE TIDE UNCOVERS EVERY CYCLE -- the covered
     * zone, between the neap floor and the neap high, so every trip for clay is
     * on the daily clock. A clay bed is K_VEIN: walked over, dug from beside
     * it. There is no stone in the low ground.
     *
     * `[HOW MUCH IS A DENSITY OVER THAT GROUND, NOT A BLOB COUNT.]` It was
     * `TW_CLAY_BLOBS` loose beds plus one per bar, at every site -- so a wide
     * intertidal got four beds scattered through a thousand tiles of flats and
     * a narrow one got four random walks that could not find a start and laid
     * NOTHING. MEASURED over 600 generated islands: clay ran from 0
     * to 87 tiles with no relation to how much flats the island had, and five
     * islands with between 171 and 1,203 tiles of perfectly good flats came out
     * with NO CLAY AT ALL. The camp needs nine.
     *
     * SO THE TARGET IS A SHARE OF THE FLATS, and the beds are laid until it is
     * met. `TW_CLAY_PER_HUNDRED` is what the shipped island already had -- 56
     * beds over 840 tiles of flats -- so the rule is read off the one site every
     * number here was measured at rather than chosen against it.
     *
     * AND THE FLOOR IS THE CAMP'S OWN BILL, which is the playability floor
     * arriving in the generator: where the flats exist at all, they carry at
     * least what the first camp needs, so a narrow strip is a DENSE strip
     * instead of an empty one. Where the ground itself is smaller than the bill,
     * the whole of it is clay and the island is honestly poor -- that is the
     * case the chart has to say out loud, not one the generator can fix. */
    {
        int ground = clay_ground(world, &bands);
        int target = (ground * (int)TW_CLAY_PER_HUNDRED) / 100;
        int placed = 0;
        int tries;

        if (target < TW_CLAY_FLOOR_TILES) { target = TW_CLAY_FLOOR_TILES; }
        if (target > ground)              { target = ground; }
        for (i = 0; i < g_bar_n; ++i) {
            placed += grow_bar_clay(world, rng, i);
        }
        for (tries = 0;
             (placed < target) && (ground > 0) && (tries < TW_CLAY_TRIES);
             ++tries) {
            int want = TW_CLAY_BLOB_MIN
                       + (int)rng_below(rng, (uint32_t)TW_CLAY_BLOB_SPAN);
            int seed = (int)g_clay_list[rng_below(rng, (uint32_t)ground)];

            if (want > (target - placed)) { want = target - placed; }
            placed += grow_clay(world, rng, seed / WORLD_W, seed % WORLD_W,
                                want);
        }
    }
    for (i = 0; i < 18; ++i) {
        int row  = (int)rng_below(rng, (uint32_t)WORLD_H);
        int col  = (int)rng_below(rng, (uint32_t)WORLD_W);
        int want = 3 + (int)rng_below(rng, 5u);

        grow_blob(world, rng, row, col, want, (uint8_t)K_RUBBLE, (uint8_t)K_FLOOR,
                  (uint16_t)(world_band_count(world) - 1u));
    }
    place_pawns(world);
}

/* THE COLONY WAKES SCATTERED.
 *
 * THREE people -- the leader first -- each on a random dry tile across
 * the whole playable map, kept apart from one another, preferring ground above
 * the spring high so nobody drowns in the first minute, and inside the largest
 * connected stretch of walkable ground so the leader can walk to every one of
 * them at low water. Each preference is relaxed in turn rather than failing;
 * what had to be relaxed is counted in `worldgen_spawn_report`.
 *
 * IT WAS SEVEN, AND IT WAS WRITTEN HERE AND ASSUMED EVERYWHERE ELSE. The count
 * is `sim.h`'s now, because the camp's recipe, the slice goal and the
 * generator's own clay and reed floors all have to agree with it.
 *
 * `TW_SPAWN_MIN_SEP` IS UNCHANGED AT 16 AND THAT IS DELIBERATE. It is a
 * distance between two wake spots, not a function of how many there are, and
 * fewer people on the same map means the relaxation ladder is asked less
 * often rather than differently.
 *
 * Its own RNG stream, so the terrain drawn before it is untouched by it. */
#define TW_SPAWN_PAWNS    SIM_COLONY_PAWNS
#define TW_SPAWN_MIN_SEP 16   /* TUNE: Chebyshev tiles between two wake spots */

/* Labels every walkable component and returns the label of the largest.
 * Iterative flood fill, no recursion. */
static uint16_t label_components(const world_t *world)
{
    uint16_t label = 0u;
    uint16_t best = 0u;
    int      best_n = 0;
    int      i;

    (void)memset(g_comp, 0, sizeof g_comp);
    for (i = 0; i < WORLD_CELLS; ++i) {
        int head = 0;
        int tail = 0;

        if ((g_comp[i] != 0u) || !world_is_walkable(world, i)) { continue; }
        if (label == 0xFFFFu) { break; }
        label++;
        g_comp[i] = label;
        g_spawn_q[tail] = (int32_t)i;
        tail++;
        while (head < tail) {
            int idx = (int)g_spawn_q[head];
            int row = idx / WORLD_W;
            int col = idx % WORLD_W;
            int nbr[4];
            int d;

            head++;
            nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
            nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
            nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
            nbr[3] = (col > 0)             ? (idx - 1)       : -1;
            for (d = 0; d < 4; ++d) {
                if (nbr[d] < 0)                        { continue; }
                if (g_comp[nbr[d]] != 0u)              { continue; }
                if (!world_is_walkable(world, nbr[d])) { continue; }
                g_comp[nbr[d]] = label;
                g_spawn_q[tail] = (int32_t)nbr[d];
                tail++;
            }
        }
        if (tail > best_n) { best_n = tail; best = label; }
    }
    return best;
}

/* The relaxation ladder, strictest first. */
typedef struct {
    int high;      /* band >= TW_SPAWN_BAND required */
    int main;      /* in the largest walkable component */
    int no_prop;   /* not under a tree or tussock */
    int sep;       /* minimum Chebyshev distance to every earlier spawn */
    int bill;      /* the first camp's materials within TW_CAMP_REACH */
} spawn_tier_t;

/* THE PLAYABILITY FLOOR'S SECOND CLAUSE: THE LEADER WAKES WITHIN REACH OF THE
 * CAMP'S BILL, and "reach" is the site's own and not a number of tiles.
 *
 * A COLONIST MUST BE ABLE TO WALK TO A MATERIAL AND BACK INSIDE ONE STEP OF THE
 * TIDE. That is what makes the flats a round and not an expedition: the whole
 * pressure this game is built on is that the water takes the
 * ground back on a clock, and a resource further away than the clock allows is
 * not a resource, it is a death. So the reach is the interval between the
 * water's own steps at this site divided by the cost of walking a tile there
 * and back.
 *
 * AT THE SHIPPED ISLAND THAT IS 37 TILES, from a 3,000-tick half cycle over
 * eight bands. On a site whose tide runs faster it is fewer, which is the
 * point: the same rule, read at the site, gives a different island.
 *
 * `TW_LEADER_CLAY_MIN` is unchanged and is the other end of the same idea --
 * the leader does not wake ON the flats.
 *
 * WHY CLAY, ROCK AND TIMBER AND NOT REED. The first three are on the map when
 * spawn is chosen; reeds are grown after it. They are also, measured over 600
 * islands, the NEAREST of the four at the median and the p99 both -- reeds grow
 * by the creeks and the creeks are where the clay is -- so a leader within
 * reach of clay is within reach of reed. That claim is a measurement and it is
 * reported by the playability probes rather than assumed here. */
#define TW_LEADER_CLAY_MIN  8   /* TUNE: tiles, low water */

static int camp_reach(const world_t *world)
{
    /* THE STEP OF THE TIDE THE DAY DIVIDES, not the drifting one, and that is
     * what keeps every seed's landing where it was: the live step is 388 ticks
     * and would make this 38 tiles, and one tile of reach re-rolls who wakes
     * where on the whole island. The difference is on the safe side. */
    uint32_t per_day = site_cycles_per_day(&world->site, SIM_DAY_TICKS);
    uint32_t bands   = (world->site.tide_bands < 1u) ? 1u : (uint32_t)world->site.tide_bands;
    uint32_t step    = (per_day == 0u) ? site_band_step_ticks(&world->site)
                                       : (SIM_DAY_TICKS / (2u * per_day)) / bands;
    int t = (int)step / (2 * SIM_MOVE_TICKS);

    /* A site whose tide steps faster than a colonist walks would give a reach
     * of nothing and refuse every tile; the ladder would then relax to "any
     * dry ground", which hides the finding. One tile is the floor and the
     * relaxation count is what reports it. */
    return (t < 1) ? 1 : t;
}

static const spawn_tier_t LEADER_TIERS[] = {
    { 1, 1, 1, 0, 1 },
    { 1, 1, 0, 0, 1 },
    { 1, 1, 1, 0, 0 },
    { 1, 1, 0, 0, 0 },
    { 0, 1, 0, 0, 0 },
    { 0, 0, 0, 0, 0 }
};
#define LEADER_TIER_N ((int)(sizeof LEADER_TIERS / sizeof LEADER_TIERS[0]))

static const spawn_tier_t SPAWN_TIERS[] = {
    { 1, 1, 1, TW_SPAWN_MIN_SEP, 0 },
    { 1, 1, 1, TW_SPAWN_MIN_SEP / 2, 0 },
    { 1, 1, 0, 2, 0 },
    { 0, 1, 0, TW_SPAWN_MIN_SEP / 2, 0 },
    { 0, 1, 0, 1, 0 },
    { 0, 0, 0, 1, 0 }
};
#define SPAWN_TIER_N ((int)(sizeof SPAWN_TIERS / sizeof SPAWN_TIERS[0]))

/* Walking distance, at a neap low, to the nearest tile each material is worked
 * from. A creek too deep to wade at the neap low is no way through.
 *
 * `g_billwalk` is the WORST of the three, so one test on one field answers
 * "can a camp be built from here". `g_claywalk` is kept apart because the
 * flats carry a minimum as well as a maximum. */
static uint16_t g_claywalk[WORLD_CELLS];
static uint16_t g_walk[WORLD_CELLS];
static uint16_t g_billwalk[WORLD_CELLS];

#define BILL_CLAY 0
#define BILL_ROCK 1
#define BILL_WOOD 2

static int low_walkable(const world_t *world, int i)
{
    if (!world_is_walkable(world, i)) { return 0; }
    return (g_bar_reach[i] == 0u) ||
           (((unsigned)world_band(world, i) + WORLD_WATER_BLOCKS_AT) >
            (unsigned)world->site.neap_floor_band);
}

/* Is this walkable tile a place the material is worked FROM? Clay and rock are
 * worked from beside them (they are not walked on); a tree is chopped from the
 * tile it stands on. Timber is asked of `worldgen_prop_at`, which is a pure
 * function of the ground -- the prop layer is filled after spawn, and reading
 * the generator rather than the array is what lets this run here at all. */
static int bill_source(const world_t *world, int i, int what)
{
    int row = i / WORLD_W;
    int col = i % WORLD_W;
    uint8_t want = (what == BILL_CLAY) ? (uint8_t)K_VEIN : (uint8_t)K_WALL;

    if (what == BILL_WOOD) {
        return (worldgen_prop_at(world, i) == (uint8_t)PROP_TREE) ? 1 : 0;
    }
    return ((((row > 0) && (world->kind[i - WORLD_W] == want)) ||
             ((row < (WORLD_H - 1)) && (world->kind[i + WORLD_W] == want)) ||
             ((col > 0) && (world->kind[i - 1] == want)) ||
             ((col < (WORLD_W - 1)) && (world->kind[i + 1] == want))) != 0) ? 1 : 0;
}

static void material_walk(const world_t *world, int what, uint16_t *out)
{
    int head = 0;
    int tail = 0;
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        out[i] = 0xFFFFu;
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (!low_walkable(world, i))         { continue; }
        if (!bill_source(world, i, what))    { continue; }
        out[i] = 0u;
        g_spawn_q[tail] = (int32_t)i;
        tail++;
    }
    while (head < tail) {
        int idx = (int)g_spawn_q[head];
        int row = idx / WORLD_W;
        int col = idx % WORLD_W;
        int nbr[4];
        int d;

        head++;
        nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
        nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
        nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
        nbr[3] = (col > 0)             ? (idx - 1)       : -1;
        for (d = 0; d < 4; ++d) {
            if (nbr[d] < 0)                           { continue; }
            if (out[nbr[d]] != 0xFFFFu)               { continue; }
            if (!low_walkable(world, nbr[d]))         { continue; }
            out[nbr[d]] = (uint16_t)(out[idx] + 1u);
            g_spawn_q[tail] = (int32_t)nbr[d];
            tail++;
        }
    }
}

static void clay_walk(const world_t *world)
{
    int i;

    tide_water_reaches(world, world->site.neap_floor_band, g_bar_reach);
    material_walk(world, BILL_CLAY, g_claywalk);
    for (i = 0; i < WORLD_CELLS; ++i) { g_billwalk[i] = g_claywalk[i]; }
    material_walk(world, BILL_ROCK, g_walk);
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (g_walk[i] > g_billwalk[i]) { g_billwalk[i] = g_walk[i]; }
    }
    material_walk(world, BILL_WOOD, g_walk);
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (g_walk[i] > g_billwalk[i]) { g_billwalk[i] = g_walk[i]; }
    }
}

static int spawn_far_enough(const world_t *world, int idx, int sep)
{
    int col = idx % WORLD_W;
    int row = idx / WORLD_W;
    int k;

    for (k = 0; k < (int)world->spawn_n; ++k) {
        int oc = (int)world->spawn[k] % WORLD_W;
        int orow = (int)world->spawn[k] / WORLD_W;
        int dc = (col > oc) ? (col - oc) : (oc - col);
        int dr = (row > orow) ? (row - orow) : (orow - row);

        if (((dc > dr) ? dc : dr) < sep) { return 0; }
    }
    return 1;
}

static int spawn_candidates(const world_t *world, const spawn_tier_t *t,
                            uint16_t main_label)
{
    int n = 0;
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        if (world->kind[i] != (uint8_t)K_FLOOR)                     { continue; }
        if (t->high && (world_band(world, i) < worldgen_spawn_band(world))) {
            continue;
        }
        if (t->main && ((main_label == 0u) || (g_comp[i] != main_label))) {
            continue;
        }
        if (t->no_prop &&
            (worldgen_prop_at(world, i) != (uint8_t)PROP_NONE))     { continue; }
        if (!spawn_far_enough(world, i, t->sep))                    { continue; }
        if (t->bill && ((g_claywalk[i] < (uint16_t)TW_LEADER_CLAY_MIN) ||
                        (g_billwalk[i] > (uint16_t)camp_reach(world)))) { continue; }
        g_cand[n] = (uint16_t)i;
        n++;
    }
    return n;
}

/* What the ladder had to give up, counted -- a silent fallback is how the
 * clustered spawn once put the colony on the lowest ground. */
static uint16_t g_spawn_fallbacks;   /* pawns that did not get TW_SPAWN_BAND */
static uint16_t g_spawn_lowest_band; /* the lowest band any pawn was placed on */
static uint16_t g_spawn_unplaced;    /* pawns no tile could take at all */

void worldgen_spawn_report(uint16_t *fallbacks, uint16_t *lowest_band,
                           uint16_t *unplaced)
{
    if (fallbacks != NULL)   { *fallbacks   = g_spawn_fallbacks; }
    if (lowest_band != NULL) { *lowest_band = g_spawn_lowest_band; }
    if (unplaced != NULL)    { *unplaced    = g_spawn_unplaced; }
}

/* WHETHER THE FLOOR WAS MET, FROM THE GENERATOR'S OWN FIELDS. The ladder
 * relaxes rather than fails, so "the leader was placed" says nothing about
 * whether he was placed within reach of a camp; this is the quantity that
 * does, and it is READ rather than reconstructed for the same reason
 * `worldgen_heights` is -- a probe that re-derives `low_walkable` and
 * `camp_reach` would measure a model that is not the shipped one. */
static uint16_t g_floor_reach;
static uint16_t g_floor_worst;

void worldgen_floor_report(uint16_t *reach, uint16_t *worst)
{
    if (reach != NULL) { *reach = g_floor_reach; }
    if (worst != NULL) { *worst = g_floor_worst; }
}

/* The bill in tiles; the same figures as the camp's recipe list. */
#define FLOOR_BILL_CLAY   3   /* 9 clay at 3 a bed */
#define FLOOR_BILL_REED   3   /* 9 reed at 3 a stand */
#define FLOOR_BILL_WOOD   4   /* 12 wood at 3 a tree */
#define FLOOR_BILL_STONE  3   /* 3 stone at 1 a face */

bool worldgen_island(world_t *w, const overworld_t *o, int i)
{
    if ((i < 0) || (i >= (int)o->site_n))                 { return false; }
    if (!world_init(w, o->seed))                           { return false; }
    if (world_set_site(w, &o->site[i], &o->region[o->place[i].region]) != SITE_OK) {
        return false;
    }
    worldgen_build(w);
    return true;
}

int worldgen_floor_met(const world_t *world)
{
    int clay = 0;
    int reed = 0;
    int wood = 0;
    int rock = 0;
    int i;

    if (g_floor_worst > g_floor_reach) { return 0; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        clay += (world->kind[i] == (uint8_t)K_VEIN) ? 1 : 0;
        rock += (world->kind[i] == (uint8_t)K_WALL) ? 1 : 0;
        reed += (world->prop[i] == (uint8_t)PROP_REEDS) ? 1 : 0;
        wood += (world->prop[i] == (uint8_t)PROP_TREE) ? 1 : 0;
    }
    return ((clay >= FLOOR_BILL_CLAY) && (reed >= FLOOR_BILL_REED) &&
            (wood >= FLOOR_BILL_WOOD) && (rock >= FLOOR_BILL_STONE)) ? 1 : 0;
}

static void place_pawns(world_t *world)
{
    rng_t    rng;
    uint16_t main_label = label_components(world);
    int      i;

    rng_seed(&rng, (uint64_t)world->seed, 171uLL);
    clay_walk(world);
    g_spawn_fallbacks   = 0u;
    g_spawn_unplaced    = 0u;
    g_floor_reach       = 0u;
    g_floor_worst       = 0xFFFFu;
    g_spawn_lowest_band = world_band_count(world);
    world->spawn_n      = 0u;

    for (i = 0; i < TW_SPAWN_PAWNS; ++i) {
        const spawn_tier_t *tiers  = (i == 0) ? LEADER_TIERS : SPAWN_TIERS;
        int                 tier_n = (i == 0) ? LEADER_TIER_N : SPAWN_TIER_N;
        int                 placed = -1;
        int                 t;

        for (t = 0; (t < tier_n) && (placed < 0); ++t) {
            int n = spawn_candidates(world, &tiers[t], main_label);

            if (n <= 0) { continue; }
            placed = (int)g_cand[rng_below(&rng, (uint32_t)n)];
        }
        if (placed < 0) { g_spawn_unplaced++; continue; }
        if (i == 0) {
            g_floor_reach = (uint16_t)camp_reach(world);
            g_floor_worst = g_billwalk[placed];
        }
        world->kind[placed] = (uint8_t)K_PAWN;
        world->spawn[world->spawn_n] = (int32_t)placed;
        world->spawn_n++;
        if (world_band(world, placed) < worldgen_spawn_band(world)) {
            g_spawn_fallbacks++;
        }
        if (world_band(world, placed) < g_spawn_lowest_band) {
            g_spawn_lowest_band = world_band(world, placed);
        }
    }
}

/* THE BAND WINDOW PROPS OCCUPY, DERIVED FROM THE TWO CONSTANTS THAT BOUND IT
 * rather than written as literals -- both carry PLACEHOLDER, so a window
 * stated as "9 to 10" would silently stop meaning what it says the moment
 * either moved.
 *
 * ABOVE THE TIDE: water reaches the site's spring high, so the first
 * band it never covers is one above. Props here cannot flicker with the water.
 *
 * BELOW THE ROCK: ground becomes rock at TW_ROCK_BAND, and rock is what the
 * colony mines. MEASURED at seed 1234 with tools/terrain: every vein sits at
 * band 5 or lower, so mining creates floor far beneath this window and a prop
 * cannot pop into existence when a wall is dug out. That artifact is the one
 * thing a kind-gated derivation would have produced, and the window removes
 * the possibility rather than accepting the behaviour.
 *
 * MEASURED EXTENT at seed 1234, and the two numbers are DIFFERENT QUANTITIES
 * rather than one of them being wrong: 971 tiles fall in the band range, of
 * which 947 are K_FLOOR and therefore eligible. The 24-tile difference is 17
 * rubble and 7 spawn tiles. The band range is not the window -- the rule also
 * demands floor -- so 947 is the number that describes what this function can
 * place on, and it is the one test_props reports. Stated apart because "971
 * tiles in the window" reads as the eligible count and is not.
 *
 * `[FIRST TIDE]` SPAWN TILES GET NO PROP. Props are now a stored layer
 * filled at the end of worldgen_build, while the wake spots are still K_PAWN
 * and so not eligible -- each colonist wakes in a one-tile clearing. The old
 * question (a prop on the colony's starting ground) is settled by that. */
#define PROP_BAND_LOW(w)  ((uint16_t)((unsigned)(w)->site.tide_bands + 1u))
/* FOLLOWS THE ROCK, which is now per site. */
#define PROP_BAND_HIGH(w)   ((uint16_t)(worldgen_rock_band(&(w)->site) - 1u))

/* THE MINING SEPARATION IS STRUCTURAL, NOT EMPIRICAL, AND THIS IS WHERE IT IS
 * ENFORCED.
 *
 * `grow_blob` is handed a MAXIMUM BAND, so no vein is placed above it at ANY
 * seed. Mining therefore cannot create floor inside the prop window, and the
 * pop-into-existence artifact is impossible rather than merely unobserved.
 *
 * THE ASSERTION IS WRITTEN ON THE LIVE QUANTITY, AND IT CAN STAY COMPILE-TIME
 * BECAUSE THAT QUANTITY IS A MACRO EXPRESSION. (An earlier form asserted
 * `TW_VEIN_BAND < PROP_BAND_LOW`, which nothing used any more, so it went on
 * passing while the real separation could break with the build still green.)
 * `worldgen_platform_h` is `(tide_bands + TW_PLATFORM_CLEAR_BANDS)` times the
 * site's band units and `worldgen_vein_band` divides by the same clamped
 * divisor, so THE SITE SCALE CANCELS EXACTLY and the band is that sum minus
 * one at every site. This is that expression, not a re-derivation of it -- if
 * the two ever come apart, the assertion is the thing that is wrong.
 *
 * WHAT IT EXPANDS TO, BECAUSE THE SYMBOLIC FORM HIDES IT: substitute
 * `PROP_BAND_LOW` and the ceiling cancels off both sides, so this says
 * **`TW_PLATFORM_CLEAR_BANDS < 2`** and nothing else. The symbolic form is
 * still the right one to write -- it survives `PROP_BAND_LOW` being
 * re-derived -- but a reader should not take the name `tw_prop_mining_check`
 * to mean the separation is enforced in general; today it is a bound on one
 * constant.
 *
 * THAT CONSTANT HAS EXACTLY ONE LEGAL VALUE. A clearance of 0 puts the
 * platform's base AT the ceiling, which drowned 100% of veins, and this guard
 * excludes 2 from above. `TW_PLATFORM_CLEAR_BANDS` is labelled PLACEHOLDER and
 * a placeholder pinned to a single value is not one any more. Stated here
 * rather than left for whoever tries to move it. The measured evidence
 * points the other way in any case: at seed 1234 the spring tide reaches 1
 * vein of 157, near the falsifier's 0% end, so a fix that needs this
 * constant to move needs it SMALLER, which the lower bound forbids. A fix that
 * reaches for this constant is a fix in the wrong place.
 *
 * WHAT THIS COUPLES, STATED BECAUSE IT IS A COST: this guard fails the build
 * when the constant moves up. THAT IS THE SEPARATION REPORTING THAT IT BROKE,
 * not a veto on the constant: at a clearance of 2 the ore genuinely does land
 * in the props' lowest band. A guard that forbids the normal order of work
 * trains its own bypass, but a negative-size typedef has no bypass path: there
 * is no flag for a compile error, so nobody can make going around it routine.
 * The remedy when it fires is to move `PROP_BAND_LOW`'s derivation with it,
 * not to weaken this line.
 *
 * ASSERTED AT COMPILE TIME because a seed sample cannot prove it and a comment
 * cannot enforce it. Negative-size typedef because the build is -std=c99, the
 * same shape as tide.h's marks check. */
/* IT STAYS COMPILE-TIME THOUGH THE CEILING IS A FIELD NOW, and the comment
 * above already says why: the ceiling CANCELS OFF BOTH SIDES. Both terms
 * are "the site's spring high plus a constant", so the guard is a statement
 * about `TW_PLATFORM_CLEAR_BANDS` alone whatever the ceiling is. Written with
 * `SITE_TIDE_BANDS_RULED` -- which is a compile-time constant because the
 * band count is fixed and `site_check` REFUSES any site
 * that differs -- so the symbolic form survives and nothing is asserted about
 * a value a record could change. */
typedef char tw_prop_mining_check[
    (((int)SITE_TIDE_BANDS_RULED + (int)TW_PLATFORM_CLEAR_BANDS - 1)
     < ((int)SITE_TIDE_BANDS_RULED + 1)) ? 1 : -1];

/* PLACEHOLDER. Props per hundred eligible tiles.
 * Falsifies if: the observer reports the ground still reads flat and empty
 * with them present (too low -- they are not carrying the projection); or the ground reads as forest rather than as coast,
 * or props obscure the pawns (too high). No arithmetic is offered for it and
 * it is a named constant rather than a literal at the use site. */
#define PROP_PER_HUNDRED 14u

/* An integer scramble of the tile index. Not rng.c: this must be a PURE
 * FUNCTION of the index, with no stream position and no state, or the same
 * tile would answer differently depending on what else had been drawn. */
static uint32_t prop_hash(int idx)
{
    uint32_t h = (uint32_t)idx * 2654435761u;

    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h;
}

uint8_t worldgen_prop_at(const world_t *world, int idx)
{
    uint32_t h;
    uint16_t band;

    if ((world == NULL) || (idx < 0) || (idx >= WORLD_CELLS)) {
        return (uint8_t)PROP_NONE;
    }
    /* Ground only. The kind test is safe HERE and would not be safe anywhere
     * lower: mining turns rock into floor, so a kind-gated prop below the
     * window would appear as the colony dug. Veins are at band 5 and under. */
    if (world->kind[idx] != (uint8_t)K_FLOOR) { return (uint8_t)PROP_NONE; }
    band = world_band(world, idx);
    if ((band < PROP_BAND_LOW(world)) || (band > PROP_BAND_HIGH(world))) {
        return (uint8_t)PROP_NONE;
    }
    h = prop_hash(idx);
    if ((h % 100u) >= PROP_PER_HUNDRED) { return (uint8_t)PROP_NONE; }
    /* A separate bit of the same hash, so which prop is independent of
     * whether there is one. */
    return (uint8_t)((((h >> 16) & 1u) != 0u) ? PROP_SHRUB : PROP_TREE);
}

/* THE RING OUTSIDE THE PLAYABLE MAP
 * IS SEA.
 *
 * IT RUNS BEFORE `scatter`, WHICH IS THE WHOLE OF ITS PLACEMENT. `scatter`
 * ends in `place_pawns`, so pawns and veins do not exist yet -- sealing after
 * it would overwrite a colonist with ocean, and sealing before
 * `kinds_from_bands` would have the kind pass write over the seal. There is
 * exactly one gap between those two and this is it.
 *
 * NOTHING EXCLUDES THE MARGIN FROM SPAWN OR FROM THE EXPLORE FRONTIER, AND
 * NOTHING NEEDS TO. `world_is_walkable` admits only `K_FLOOR`, `K_RUBBLE`,
 * `K_PAWN` and the clay bed `K_VEIN`; the frontier predicate calls it, and placement wants walkable
 * ground. Sea is refused by the rule that is already there, so the margin
 * costs no new rule -- which is worth more than a cheap exclusion, because a
 * rule nobody added cannot go out of step with the one that already exists.
 *
 * THE HEIGHTS UNDER IT ARE LEFT WHERE THE GENERATOR PUT THEM. They describe
 * ground that is now ocean and nothing reads them for anything the player can
 * see; overwriting them would be inventing a seabed nobody asked for. */
static void seal_margin(world_t *world);

static void seal_margin(world_t *world)
{
    int row;

    for (row = 0; row < WORLD_H; ++row) {
        int col;

        for (col = 0; col < WORLD_W; ++col) {
            if ((row >= WORLD_MARGIN) && (row < (WORLD_H - WORLD_MARGIN)) &&
                (col >= WORLD_MARGIN) && (col < (WORLD_W - WORLD_MARGIN))) {
                continue;
            }
            world->kind[world_idx(col, row)] = (uint8_t)K_SEA;
        }
    }
}

/* THE KELP SHELF IS A ROCKY SHORE, shaped by `rockshore.c` instead of
 * the flats' creeks. Every number here is chosen, and looked at; the sources
 * give none of them. */
static const rockshore_params_t TW_KELP_SHORE = {
    20, 60,   /* platform width at 1 m and 16 m of tide */
    1, 2,     /* pocket coves per island */
    4, 3,     /* TUNE: a cove's half-width, 4-7 tiles */
    6,        /* TUNE: how far a cove's bay bites back into the cliff line */
    3,        /* TUNE: how far a headland juts beside a cove */
    2,        /* TUNE: the cliff line's slow wander */
    4, 9,     /* TUNE: a gully every 4-13 tiles along the shore */
    2,        /* TUNE: a gully wanders up to 2 tiles either side of its line */
    30,       /* TUNE: 30 in 100 gullies fork once */
    12,       /* TUNE: pools per thousand weed-band tiles, four times that by a gully */
    3,        /* TUNE: the widest boulder band */
    2         /* cliff thickness: a geo cuts one, rock stands behind it */
};

const struct rockshore_params_s *worldgen_kelp_shore(void) { return &TW_KELP_SHORE; }

static rockshore_plan_t g_shore_plan;
static uint8_t          g_shore_zone[WORLD_CELLS];

static void shore_prepare(const world_t *world)
{
    rockshore_plan(world, &TW_KELP_SHORE, &g_shore_plan);
    rockshore_zones(world, &TW_KELP_SHORE, &g_shore_plan, g_shore_zone);
}

/* The kelp shelf's heights: the land behind the cliff rises as the flats'
 * land does, clear of the spring high, then the shore is laid over it.
 * Returns the sea's side. */
static int kelp_shore(world_t *world)
{
    int plat = (int)worldgen_platform_h(world);
    int i;

    shore_prepare(world);
    for (i = 0; i < WORLD_CELLS; ++i) {
        int u;
        int d;
        int h;

        rockshore_ud(&g_shore_plan, i, &u, &d);
        h = plat + dry_share(world, (d * TW_REGIONAL) / TW_REG_DIV)
            + landform_noise(world, i);
        g_h[i]  = (int16_t)((h < plat) ? plat : h);
        g_dc[i] = (int16_t)H_BIG;
    }
    rockshore_shape(world, &TW_KELP_SHORE, &g_shore_plan, g_shore_zone, g_h, plat);
    bands_from_heights(world);
    return (int)g_shore_plan.side;
}

/* Heights, the sea and the seed alone decide the ground, none of which play
 * changes, so the same answer comes back after a load. Off a rocky shore it
 * is all open ground. */
void worldgen_ground(world_t *world)
{
    (void)memset(world->ground, (int)GROUND_OPEN, sizeof world->ground);
    if (!site_kelp_shelf(&world->site)) { return; }
    shore_prepare(world);
    rockshore_ground(world, &TW_KELP_SHORE, &g_shore_plan, g_shore_zone);
}

/* SMALL_STONES: turn one- and two-block rock into walkable rubble. */
static void build_island(world_t *world, int small_stones)
{
    rng_t rng;
    int   side = 0;
    /* WHERE THE SEA'S SPAN BEGINS, CARRIED TO THE CREEK PLACER., CARRIED TO THE CREEK PLACER.
     * Its absence is the whole of the outlet defect. */
    int   sea_start = 0;
    int   i;

    rng_seed(&rng, (uint64_t)world->seed, 54uLL);

    for (i = 0; i < WORLD_CELLS; ++i) {
        world->kind[i]  = (uint8_t)K_FLOOR;
        world->desig[i] = DESIG_NONE;
        /* THE INIT CEILING, AT THIS SITE'S SCALE. It is overwritten for
         * every tile the chamfer reaches; what keeps it is ground the transform
         * never got to, which must read as the TOP of this site rather than of
         * a global sixteen. */
        world->height[i] = (uint16_t)((unsigned)(world_band_count(world) - 1u)
                           * (unsigned)site_band_units(&world->site));
        g_h[i]          = (int16_t)H_BIG;
    }

    if (site_kelp_shelf(&world->site)) {
        side = kelp_shore(world);
    } else {
        carve_sea(world, &rng, &side, &sea_start);
        carve_channels(world, &rng, side, sea_start);
        heights_from_water(world);
        carve_pockets(world, &rng);
    }
    shape_flats(world, side);
    kinds_from_bands(world);
    if (small_stones != 0) { small_rock_to_rubble(world); }
    if (site_kelp_shelf(&world->site)) { rockshore_kinds(world, g_shore_zone); }
    seal_margin(world);
    worldgen_ground(world);
    scatter(world, &rng);

    /* RUN-START VISIBILITY IS THE CAMP'S OWN FOOTPRINT.
     *
     * The run-start visible count has to be far below WORLD_CELLS and bounded
     * by the camp's surroundings, which a fully-marked map cannot satisfy. A
     * second reveal path is the parallel-state class, so there is none.
     *
     * AFTER `scatter`, WHICH IS WHERE THE PAWNS COME FROM. `scatter` ends in
     * `place_pawns`, so K_PAWN tiles exist by this line and not before it.
     * Calling it earlier marks nothing and looks identical.
     *
     * NO SECOND RULE AND NO SEPARATE INITIAL-REVEAL CONSTANT. The opening
     * view is *what the colony has already seen*, through the same marking
     * path a walking pawn uses, at the same height-scaled radius.
     *
     * The opening view itself is revealed in `sim_init`, not here. Under
     * per-colonist knowledge it has to belong to SOMEBODY, and this function
     * runs before pawn indices exist: the only thing it could write is
     * ownerless knowledge, which is the record, and a wake patch in the record
     * can never fade with the person who woke on it. `sim_init` does it one
     * step later, at the same radius through the same path, with names
     * attached. */

    /* THE STORED PROP LAYER, from the same generator the renderer used to call
     * per frame, so a fresh map looks exactly as before. Spawn tiles are
     * K_PAWN here and get no prop -- each colonist wakes in a small clearing. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        world->prop[i] = worldgen_prop_at(world, i);
    }
    /* REEDS in the springs-only marsh by the creeks: stored, not derived,
     * because they are cut and grow back.
     *
     * `[ONE PASS NOW, NOT TWO.]` This loop used to be a COPY of `reeds.c`'s --
     * same window, same hash, same share, a different distance field -- with
     * `reeds.c` serving only the load path for saves from before reeds existed.
     * They agreed, so nothing said so, and the density floor added to one of
     * them would have been absent from the map the player actually walks on.
     * The generator calls the shared pass. */
    worldgen_reeds(world);
    worldgen_food(world);
    /* THE SEEPS, LAST, because the prop pass above is what decides
     * which ground is bare and a seep wants bare ground. */
    worldgen_seeps(world);
}

/* Less solid rock can leave a camp island with no start that has its first
 * bill within reach. Such an island is rebuilt with the small-stones pass off
 * so it keeps its original rock; the build is deterministic, so the retry is
 * too. */
void worldgen_build(world_t *world)
{
    build_island(world, 1);
    if ((site_holds_camp(&world->site) != 0) && (g_floor_worst > g_floor_reach)) {
        build_island(world, 0);
    }
}

/* ---- FRESH WATER ----------------------------------------------------------
 *
 * WHAT THE GENERATOR CAN PLACE HONESTLY, and the choice is narrower than the
 * possible list. Springs and seeps, streams, and rain catchment were all offered;
 * only the first is a thing THIS generator knows enough to put down.
 *
 *   SEEPS, YES. A seep is groundwater reaching the surface where the water
 *   table cuts the slope, and the two things that decide where that happens
 *   are the two things this generator already has: HEIGHT and the BREAK OF
 *   SLOPE where the marsh ramp meets the dry platform. Wetland
 *   taxonomy calls a groundwater-fed wetland a FEN and separates it from a
 *   BOG, which is rainwater only, by water source alone -- and the
 *   salinity gradient runs freshwater -> brackish -> saline
 *   landward across exactly this ground. A seep near the top of the
 *   shore is where that gradient says fresh water shows itself.
 *
 *   STREAMS, NOT YET. A stream is a seep plus a channel down to the sea, and
 *   this generator's channels are TIDAL creeks cut by `carve_channels` from
 *   the water upward. A freshwater channel cut downward from a seep would
 *   either reuse that machinery (and be a tidal creek wearing a new name) or
 *   be a second channel system crossing the first. That is its own feature.
 *
 *   RAIN CATCHMENT, NOT YET, AND THE REASON IS A DELIBERATE SEAM.
 *   Catching rain needs something to catch it IN, and there are no vessels.
 *   See `sim.h`'s note on drinking: nobody carries water, so every drink is a
 *   walk to a source, and that is deliberately obvious.
 *
 * HOW MANY: PRECIPITATION DECIDES WHETHER FRESH WATER ARRIVES AT ALL. The
 * honest case against that is that nothing yet consumes precipitation: no
 * rain, no rivers, no evaporation exists, so it is a third unbuilt system made
 * load-bearing. This is that system. An arid island gets one seep and a wet
 * one gets `TW_SEEPS_MAX`.
 *
 * WHERE: A WINDOW THAT STRADDLES THE SPRING HIGH, AND THAT IS THE WHOLE OF THE
 * TENSION. Seeps above the spring high are reliable and far up the shore;
 * seeps at or below it are nearer and the spring tides get into them, and a
 * seep the sea has been in is SPOILED until enough tides have flushed the salt
 * back out. The nearest water may be the water you cannot drink.
 *
 * THE PLAYABILITY FLOOR GAINS A WATER CLAUSE. At least one seep ABOVE
 * the spring high, in the leader's own walkable component: an island where the
 * only fresh water is brackish on springs is an island that kills a colony for
 * a reason it cannot act on. */
/* TUNE. THE COUNT AND THE WINDOW ARE BOTH ABOUT THE WALK, and that is the
 * quantity thirst actually costs (nobody carries water). A first pass had
 * one seep on a dry island inside a three-band window, which put seed 7's two
 * seeps forty tiles from where the colony worked and made the leader's day
 * four round trips. Two at the dry end and eight at the wet keeps the
 * precipitation axis legible -- a dry island still has a quarter the water of a wet one --
 * while making it likely that ONE of them is near the ground you are on; and
 * a window reaching six bands up puts water in the dry interior as well as at
 * the break of slope, which is where a colony that has fled the tide is. */
#define TW_SEEPS_MIN        2   /* TUNE: seeps on the driest island */
#define TW_SEEPS_MAX        8   /* TUNE: ... and on the wettest */
#define TW_SEEP_BAND_LO     1   /* TUNE: bands BELOW the spring high the window reaches */
#define TW_SEEP_BAND_HI     6   /* TUNE: ... and above it */
#define TW_SEEP_MIN_SEP     8   /* TUNE: Chebyshev tiles between two seeps */

/* Its own candidate scratch: `g_cand` is `uint16_t` and a tile index does not
 * fit one on this map. Static, because there is no malloc here. */
static int32_t g_seep_cand[WORLD_CELLS];

/* How many seeps this site's climate gives it: TW_SEEPS_MIN at all times, and
 * up to TW_SEEPS_MAX as precipitation rises. */
static int seep_count(const site_t *s)
{
    uint32_t p = (uint32_t)s->precipitation;

    if (p > (uint32_t)SITE_AXIS_MAX) { p = (uint32_t)SITE_AXIS_MAX; }
    return TW_SEEPS_MIN
           + (int)((p * (uint32_t)(TW_SEEPS_MAX - TW_SEEPS_MIN))
                   / (uint32_t)SITE_AXIS_MAX);
}

/* Can a seep come out here? Walkable, bare, unmarked ground in the band
 * window, inside the island's main walkable component. `safe_only` asks for
 * the floor's clause: ground no spring tide reaches. */
static int seep_ok(const world_t *world, int t, uint16_t main_label, int safe_only)
{
    uint16_t band = world_band(world, t);
    uint16_t high = (uint16_t)world->site.tide_bands;

    if (!world_is_walkable(world, t))             { return 0; }
    if (world->prop[t] != (uint8_t)PROP_NONE)     { return 0; }
    if (world->desig[t] != DESIG_NONE)            { return 0; }
    if (world_items_all(world, t) != 0u)          { return 0; }
    if (g_comp[t] != main_label)                  { return 0; }
    if (band > (uint16_t)(high + TW_SEEP_BAND_HI)) { return 0; }
    if (safe_only) { return (band > high) ? 1 : 0; }
    return (band + TW_SEEP_BAND_LO >= high) ? 1 : 0;
}

static int seep_too_near(const world_t *world, int t)
{
    int c = t % WORLD_W;
    int r = t / WORLD_W;
    int k;

    for (k = 0; k < (int)world->seep_n; ++k) {
        int oc = (int)world->seep[k] % WORLD_W;
        int orr = (int)world->seep[k] / WORLD_W;
        int dc = (c > oc) ? (c - oc) : (oc - c);
        int dr = (r > orr) ? (r - orr) : (orr - r);

        if (((dc > dr) ? dc : dr) < TW_SEEP_MIN_SEP) { return 1; }
    }
    return 0;
}

/* One pass, laying `want` seeps; `safe_only` restricts it to the floor's
 * ground. Candidates are gathered and one is drawn, which is `place_pawns`'
 * shape -- a tiered draw rather than a scan-and-take, so the placement is a
 * property of the seed and not of the index order. */
static void seep_pass(world_t *world, rng_t *rng, uint16_t main_label,
                      int want, int safe_only)
{
    int placed;

    for (placed = 0; placed < want; ++placed) {
        int n = 0;
        int i;

        if ((int)world->seep_n >= WORLD_MAX_SEEPS) { return; }
        for (i = 0; i < WORLD_CELLS; ++i) {
            if (!seep_ok(world, i, main_label, safe_only)) { continue; }
            if (seep_too_near(world, i))                   { continue; }
            g_seep_cand[n] = (int32_t)i;
            n++;
        }
        if (n <= 0) { return; }
        world->seep[world->seep_n] = g_seep_cand[rng_below(rng, (uint32_t)n)];
        world->seep_spoil[world->seep_n]   = 0u;
        world->seep_touched[world->seep_n] = 0u;
        world->seep_n++;
    }
}

void worldgen_seeps(world_t *world)
{
    rng_t    rng;
    uint16_t main_label = label_components(world);
    int      want = seep_count(&world->site);

    rng_seed(&rng, (uint64_t)world->seed, 918uLL);
    world->seep_n = 0u;
    (void)memset(world->seep_spoil, 0, sizeof world->seep_spoil);
    (void)memset(world->seep_touched, 0, sizeof world->seep_touched);
    /* THE FLOOR FIRST, so an island that can hold only one seep holds the one
     * the colony can rely on. */
    seep_pass(world, &rng, main_label, 1, 1);
    if (world->seep_n < (uint8_t)want) {
        seep_pass(world, &rng, main_label, want - (int)world->seep_n, 0);
    }
}

int worldgen_seep_at(const world_t *world, int tile)
{
    int k;

    for (k = 0; k < (int)world->seep_n; ++k) {
        if ((int)world->seep[k] == tile) { return k; }
    }
    return -1;
}
