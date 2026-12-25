#ifndef TW_SIM_WORLDGEN_H
#define TW_SIM_WORLDGEN_H

#include "world.h"
/* THE CAMP'S RECIPE, BECAUSE THE GENERATOR NOW GUARANTEES IT. The floors below
 * are computed from `SIM_CAMP_*` and the per-tile yields rather than copied
 * beside them: a second 9 here would be a parallel copy, and it
 * would go stale the first time the recipe is retuned. `sim.h` includes
 * `world.h` and nothing in the sim layer includes this file, so the dependency
 * is one way. */
#include "sim.h"

/* Deterministic for a given seed. Generation is
 * simulation, not rendering, and keeping it on the isolated side is what makes
 * the isolation check stop being vacuous for src/sim. */
void worldgen_build(world_t *world);

/* THE HEIGHT AT OR BELOW WHICH ORE IS FOUND. PLACEHOLDER.
 *
 * EXPORTED rather than copied. It lives in the header because two
 * files must agree about it: `worldgen.c` places veins by it, and the ore
 * observer in `scenario.c` counts VISIBLE tiles on ore ground by it.
 * The observer's clause is "at least one visible tile is at band <= 5", and a
 * literal 5 there would let the generator move ore without the
 * measurement following it -- a measurement and its subject disagreeing
 * silently.
 *
 * Falsifier is worldgen's, unchanged: ore so high the tide never covers it, or
 * so low the colony cannot reach it. */
#define TW_VEIN_BAND     5u  /* PLACEHOLDER */

/* THE SLICE'S DEPOSITS BY TIDE BAND -- DERIVED FROM THE SITE'S MARKS, not
 * written down beside them.
 *
 * `[THE PARALLEL COPY THIS FILE USED TO CARRY.]` Clay
 * was `3u` and `5u` with the marks that produced them stated IN COMMENTS --
 * "TIDE_NEAP_FLOOR", "TIDE_NEAP_HIGH - 1" -- so the relationship was documented
 * and unenforced. Move a mark and every one of these silently stops tracking
 * it; on a site with 160 bands they are the bottom 4% of the map. Reeds,
 * cockles, samphire, the bar's crest and its gully were all the same shape.
 *
 * SO THEY ARE READ OFF THE TIDE NOW. Clay is the COVERED zone exactly -- the
 * ground every cycle uncovers and covers -- and reeds are the OCCASIONAL zone
 * exactly, the springs-only marsh. Those two need no offset at all, which is
 * the ground-class table's point about zones defined by marks: they re-derive
 * per site and no authored number can go stale against a tide it was cut for.
 * The other four ARE offsets, and they are written as offsets.
 *
 * EVERY VALUE IS UNCHANGED AT THE SHIPPED SITE: 3-5, 6-7, 2-4, 5-6, crest 5,
 * gully 2-3. What changed is that they cannot come apart from the water. */
typedef struct {
    uint16_t clay_lo,     clay_hi;      /* the covered zone */
    uint16_t reed_lo,     reed_hi;      /* the occasional zone */
    uint16_t cockle_lo,   cockle_hi;    /* around the neap floor: bars and mudflat */
    uint16_t samphire_lo, samphire_hi;  /* around the neap high: the low marsh */
    uint16_t bar_crest;                 /* clay's top band */
    uint16_t gully_lo,    gully_hi;     /* the creek a bar sits beside */
} worldgen_bands_t;

void worldgen_bands(const world_t *world, worldgen_bands_t *out);

/* CLAY IS A DENSITY OVER THE FLATS, NOT A BLOB COUNT. `TW_CLAY_BLOBS` (4) is
 * gone; `scatter` lays beds until this share of the covered zone is clay, so a
 * wide intertidal carries many beds and a narrow one carries few -- but never
 * none, because `TW_CLAY_FLOOR_TILES` is a floor under the share.
 *
 * SEVEN PER HUNDRED IS THE SHIPPED ISLAND'S OWN FIGURE, measured rather than
 * picked: 56 clay tiles over 840 tiles of flats. The rule is therefore read off
 * the one site every number in this project was taken at.
 * FALSIFIED BY: flats that read as a clay pavement (too high) or a day's work
 * that is all walking (too low); `tools/resprobe` reports both ends. */
#define TW_CLAY_PER_HUNDRED  7  /* TUNE: clay tiles per hundred tiles of flats */
#define TW_CLAY_BLOB_MIN   5    /* TUNE: tiles a bed tries for, at least */
#define TW_CLAY_BLOB_SPAN  7    /* TUNE: ... plus up to this many more */
#define TW_CLAY_TRIES     64    /* beds attempted before the budget gives up */

/* THE FIRST CAMP'S CLAY, IN BEDS, AND IT IS THE PLAYABILITY FLOOR IN THE ONE
 * PLACE THAT CAN HONOUR IT.
 *
 * The biggest recipe is `SIM_CAMP_CLAY` plus one a head for every head found
 * beyond the free ones (`SIM_CAMP_HEADS_PAID`, zero while the colony is three
 * and the free count is three), and one bed yields `SIM_DIG_CLAY`. Doubled, because a
 * dug pit silts back into a bed over four tides and a colony that has
 * to wait for that is a colony standing on the flats doing nothing.
 *
 * IT IS COMPUTED FROM `sim.h`'S RECIPE RATHER THAN COPIED FROM IT. The camp's
 * cost is sized against THIS site's clay and reed density; this is that
 * coupling written down and pointing the other way --
 * the generator guarantees the recipe instead of the recipe assuming the
 * generator. A literal here would go stale the first time the recipe moves. */
#define TW_CLAY_FLOOR_TILES \
    ((int)(2u * ((SIM_CAMP_CLAY \
                  + (SIM_CAMP_CLAY_PER_HEAD * (unsigned)SIM_CAMP_HEADS_PAID) \
                  + SIM_DIG_CLAY - 1u) / SIM_DIG_CLAY)))

#define TW_REED_CHAN_R    10    /* TUNE: tiles from a creek reeds grow within */
#define TW_REED_PER_HUNDRED 45u /* TUNE: reed stands per hundred eligible tiles */

/* THE FIRST CAMP'S REED, IN STANDS, on the same derivation and for the same
 * reason. Reeds grow back where they are cut, so this is not doubled. */
#define TW_REED_FLOOR_TILES \
    ((int)((SIM_CAMP_REED \
            + (SIM_CAMP_REED_PER_HEAD * (unsigned)SIM_CAMP_HEADS_PAID) \
            + SIM_CUT_YIELD - 1u) / SIM_CUT_YIELD))

/* Grows reeds on bare floor in the reed bands near the creeks (reeds.c).
 * worldgen_build's pass, and what a save from before reeds is given on load. */
void worldgen_reeds(world_t *world);

/* FOOD: cockle beds on the bars and mudflat, samphire in the low
 * marsh, in patches. TUNE. */
#define TW_FOOD_CELL           4    /* tiles on a side of a patch cell */
#define TW_COCKLE_PATCH_PCT   30u   /* cells that are a cockle patch */
#define TW_COCKLE_TILE_PCT    45u   /* ... and tiles in a patch that are a bed */
#define TW_SAMPHIRE_PATCH_PCT 30u
#define TW_SAMPHIRE_TILE_PCT  40u

/* Grows the food on bare floor (food.c). worldgen_build's last pass, and what
 * a save from before food is given on load. */
void worldgen_food(world_t *world);

/* FRESH WATER: SEEPS ON THE SHORE'S HIGHER GROUND. Lays
 * `world->seep` from the seed and the site's PRECIPITATION, with a
 * floor of one above the spring high in the main walkable component. Called by
 * `worldgen_build`, and on load for a save written before seeps existed --
 * `worldgen_reeds`' precedent exactly. `worldgen_seep_at` is the index of the
 * seep on a tile, or -1. */
void worldgen_seeps(world_t *world);
int  worldgen_seep_at(const world_t *world, int tile);

/* THE CHAMFER IS A MINOR TILT, NOT THE BASE. It was 8/8 -- a
 * full-weight distance-from-sea term whose contribution had a standard
 * deviation 9.28 times the levee's.
 *
 * IT IS NOT DELETED: it stays because the tide needs
 * somewhere to go -- a flat platform floods all at once and takes the ground
 * classes with it. What is wrong with it is its MONOTONIC DOMINANCE, not its
 * existence. A tilt toward the sea is what makes a shore a shore; being the
 * whole of the elevation is what made three reliefs one landscape.
 *
 * FALSIFIED BY: a coast that stops reading as a coast -- judged by eye, with
 * no threshold -- or a tide that floods the whole flat in one step. */
#define TW_REGIONAL      1   /* PLACEHOLDER, over TW_REG_DIV */
#define TW_REG_DIV       8   /* PLACEHOLDER */
/* FALSIFIED BY: the tide reaching every tile in one step, which is a platform
 * gone flat; or the levee never inverting the local gradient at any distance,
 * which is the old world with extra arithmetic. */

/* THE LEVEE IS THE PRIMARY TERM AND CARRIES THE MAP'S
 * RELIEF. Was 14, a crest correction sitting on a chamfer that did the real
 * work. Raised so the drainage network -- not the distance to open water -- is
 * what gives the land its shape.
 *
 * THE BASIS IS A SOURCE RATHER THAN AN AUTHORITY: coarse sediment drops
 * first when a tide overspills, so creek banks are the high ground. The model
 * takes that seriously enough to build the terrain out of it.
 *
 * FALSIFIED BY: levee crests so tall the floodplain between channels reads as
 * canyon rather than as flat; or a height span that
 * overruns `SITE_HEIGHT_SPAN_UNITS`, which a probe measures. */
#define TW_LEVEE_H      40   /* PLACEHOLDER */
/* THE MARSH PLATFORM -- BROAD FLAT GROUND ABOVE THE TIDE, WITH
 * THE LEVEES AS NARROW CRESTS STANDING ON IT.
 *
 * MECHANISM DOCUMENTED, MAGNITUDE NOT. Wetland references describe a tidal
 * creek bordered by RAISED banks with the marsh platform BEHIND them, flat and
 * cut by creeks, and a creek HIGHER than the platform behind it.
 * **THE PLATFORM'S EXISTENCE AND ITS RELATION TO THE LEVEE ARE DOCUMENTED. Its
 * height is not, and is not derived from the literature.**
 *
 * WHY A FLAT TERM CANNOT UNDO THE LEVEE'S ROLE: a
 * constant has NO VARIANCE. It lifts every land tile by the same amount, so it
 * cannot contribute to the regional-shaped spread and cannot push
 * the chamfer back into dominance. **What it can do is collapse the LANDFORM's
 * own variance if the levee is narrowed too far to compensate**, and that is the
 * failure to watch: the guard is absolute growth in the spread, measured
 * against 5.07 / 5.23 / 4.99.
 *
 * IT IS EXPRESSED IN BANDS ABOVE THE TIDE'S CEILING, NOT AS A HEIGHT, AND
 * THE FIRST VERSION WAS A HEIGHT. `TW_PLATFORM_H` was a literal 26. At band
 * units of 3 that put the platform's base in band 8 -- **the spring high is
 * also 8** -- so "broad flat ground ABOVE THE TIDE" had its base exactly at the
 * spring high, and **every vein placed below it was under water at 100% on all
 * three seeds.**
 *
 * **AN ABSOLUTE HEIGHT IN A SYSTEM WHERE EVERY OTHER PLACEMENT IS RELATIVE TO A
 * BAND IS THE SAME DEFECT AS A BAND INDEX CARRYING A HIDDEN DISTANCE, FROM THE
 * OTHER END.** The sight rule, the spawn rule and the ore rule each
 * named a place correctly against the old height distribution and a different
 * place against the new one. This one named a place correctly against nothing:
 * **it never referenced the ceiling it was supposed to clear.**
 *
 * THE FALSIFIER IS TWO-ENDED AND BOTH ENDS ARE MEASURED: the fraction of
 * placed veins the spring tide reaches.
 *
 *   **100% means the platform does not clear the tide** -- the state a literal
 *   26 produced, where every mining trip is a race;
 *   **0% means no ore is ever under the clock**, which discards the
 *   environmental pressure of reaching resources at certain times.
 *
 * **NEITHER END IS THE ANSWER AND NOBODY HAS DERIVED A NUMBER BETWEEN THEM.**
 * It is reported, not aimed at.
 *
 * FALSIFIER, THE OTHER TWO: openness above the spawn band failing to
 * return toward the old world's 286 / 280 / 282 of 289, or the landform
 * contribution falling back below its own baseline. */
#define TW_PLATFORM_CLEAR_BANDS  1u   /* PLACEHOLDER -- bands above the ceiling */

/* NARROW AGAIN, BECAUSE THE PLATFORM CARRIES THE HEIGHT NOW.
 * The levee was once widened to 12 to make it a primary term when there was
 * nothing else above the tide; with a platform under it the levee goes back to
 * being what the source describes -- A BANK, not a floodplain. Was 5
 * originally and 12 in between.
 *
 * FALSIFIED BY: a radius so wide that every tile is inside some floodplain and
 * the term saturates flat, which is `TW_BRANCH_ODDS`' saturation failure in a
 * new place -- the landform's standard deviation would COLLAPSE rather than
 * grow, which is why the check asserts absolute growth and not only the ratio;
 * or the levee failing to invert the local gradient, now measured against a
 * PLATFORM rather than against a chamfer. Its negative control
 * matters more, not less. */
#define TW_LEVEE_R       4   /* PLACEHOLDER */
/* FALSIFIED BY: the near-mean failing to clear its own standard error, which
 * is this term doing nothing; or a crest tall enough that `kinds_from_bands`
 * turns every creek bank into rock, which would show as ore that
 * cannot be reached. */

#define TW_NOISE_A       6   /* PLACEHOLDER */
/* FALSIFIED BY: the site reading as noise wearing marsh features, or as a
 * diagram with no surprises in it. NO THRESHOLD, because there is no number
 * that means "reads like a marsh". */

/* THE SHORE PROFILE: HOW FAST THE GROUND CLIMBS OUT OF THE WATER.
 *
 * THE DEFECT THIS ANSWERS: The
 * marsh platform was a SHELF: `landform` lifted every land tile that is not a
 * creek bed straight to `worldgen_platform_h`, which is one band ABOVE the
 * spring high at every site. So the only ground inside the tidal frame was the
 * creek network, the bars, the pockets, and the tiles where the noise happened
 * to dip the shelf a band -- an intertidal one to three tiles wide, with dry
 * ground on both sides of it. MEASURED by `tools/flatsprobe` over 2,000
 * islands: the furthest any tide-covered tile stood from ground the spring
 * tide never reaches was SEVEN on the mean and nineteen at the very worst, and
 * that number was the SAME -- seven -- in every relief class, every tidal
 * range, every basin, at every levee coverage and every creek density. **A
 * quantity that does not move with any input is not tuned wrongly; it is not
 * an input at all.** The shelf was the cause, not the banks.
 *
 * SO THE SURFACE IS A RAMP AND THE GRADIENT IS THE SITE'S. The marsh rises
 * from the water it drains to at `TW_SHORE_G_*` quarter-units per tile of
 * chamfer distance, and levels off at the platform. Two consequences fall out
 * rather than being authored:
 *
 *   THE FLAT'S WIDTH IS THE TIDAL VERTICAL OVER THE SLOPE, which is what a
 *   tidal flat IS. The platform's base is `(tide_bands + 1)` bands of
 *   `site_band_units`, and a band unit is `67 * range / (relief * 8)` -- so
 *   the run comes out proportional to RANGE OVER RELIEF with no term saying
 *   so. A big tide on low ground makes a wide flat; a small tide under a cliff
 *   makes a fringe.
 *
 *   THE UPPER CREEKS DO NOT DRAG THE LAND DOWN. The chamfer is seeded at each
 *   water tile's own height, and a creek bed climbs to the platform over its
 *   run, so inland the ramp is already at its cap and NOTHING ABOVE THE FLATS
 *   MOVES -- the island's relief, its rock line and its prop window are the
 *   ones the rock line and the prop window already had.
 *
 * THE AGENT SETS THE SLOPE. Waves rework a shoreface and steepen it; a
 * tide-dominated coast is the flat one. `river` is deliberately absent: a
 * river's sediment builds the BANKS (`TW_LEVEE_H`), not the profile.
 *
 * FALSIFIED BY: `tools/flatsprobe` finding the dangerous share stuck at zero
 * again (too steep), or the playability floor failing because an island's
 * whole surface is intertidal and there is nowhere to camp (too flat) --
 * `TW_SHORE_MAX` is the belt against the second, and `tools/resprobe --floor`
 * is what asks. */
#define TW_SHORE_DEN     4   /* the gradient's denominator: quarter-units */
#define TW_SHORE_G_BASE 18   /* PLACEHOLDER: quarter-units of rise per tile */
#define TW_SHORE_G_WAVE 14   /* PLACEHOLDER: ... plus this much of the wave share */
#define TW_SHORE_G_TIDE 26   /* PLACEHOLDER: ... less this much of the tide share */
#define TW_SHORE_G_MIN   2   /* PLACEHOLDER: half a unit a tile is the flattest */
/* THE RAMP'S OWN CEILING, IN TILES: a bound so a gentle site cannot put its
 * whole surface inside the tidal frame and leave nothing to camp on.
 *
 * `[IT IS A BOUND AND NOT A CONTROL, AND THE MEASUREMENT IS RECORDED HERE SO
 *   NOBODY TUNES IT EXPECTING OTHERWISE -- `TW_BRANCH_ODDS`' lesson, one file
 *   over.]` Swept at 32, 48 and 64 over 1,500 islands, with the playability
 * floor taken over 5,000:
 *
 *     32   42% dangerous   mean furthest 16   worst 44   floor 0 of 5,000
 *     48   42% dangerous   mean furthest 16   worst 46   floor 0 of 5,000
 *     64   42% dangerous   mean furthest 16   worst 49   floor 0 of 5,000
 *
 * A DOUBLING MOVES THE WORST CASE BY FIVE TILES AND MOVES NOTHING ELSE,
 * because the agent term already gives a steeper gradient than this floor at
 * almost every site the sampler draws -- the cap binds on the few flattest.
 * The first draft of this comment claimed "at 40 the floor starts failing",
 * which was NOT MEASURED and is not true. It is written down rather than
 * quietly deleted because a plausible sentence about a constant is exactly how
 * an unmeasured number gets believed.
 *
 * FALSIFIED BY: an island whose dry interior cannot hold a camp, which
 * `tools/resprobe --floor` asks. Kept
 * at 32 because that is the value the rest of this chunk was measured at, not
 * because the other two are worse. */
#define TW_SHORE_MAX    32   /* TUNE: tiles the ramp may run before it levels */


/* STANDING OBJECTS, DERIVED AND NOT STORED.
 *
 * A tile's ground type is DERIVED, only substrate is stored,
 * because DERIVED STATE CANNOT DRIFT FROM THE TRUTH. Prop placement is a PURE
 * FUNCTION of the tile index and the world's stable terrain, so there is no
 * array, nothing in the save payload, nothing in `world_hash`, no schema bump
 * and no fixture re-baseline. It also spends none of the arena, which matters:
 * few byte arrays remain and an authored elevation field is the first charge
 * on them.
 *
 * WHAT MAKES THAT SAFE IS THE INPUT SET, and it is the whole argument:
 * `band` is written only by `worldgen` and by `scenario`'s arena sculpting --
 * never by `sim.c` or `main.c` -- and it is restored on load. `kind` IS
 * mutated at runtime (mining completing), which is why the band
 * window below is chosen so that mining cannot reach it. `wet` is rewritten by
 * every tide sweep and is deliberately NOT an input: props would flicker with
 * the water.
 *
 * IF PROPS EVER BECOME MUTABLE -- chopped, built, cleared -- THEY ARE STATE
 * AND THIS DERIVATION IS UNAVAILABLE.
 *
 * THE DERIVATION HAS A KNOWN EXPIRY, not a hope. The end state is
 * written down: felling is timber among the resources, the first verb of the
 * activity model, and one of the player's future verbs.
 *
 * It is kept because
 * scenery is immutable TODAY and the cheap structure is right while that
 * holds. THE TRIGGER IS THE FELLING VERB ARRIVING:
 * holds. THE TRIGGER IS THE FELLING VERB ARRIVING: at that point a felled tree
 * is a tile that changed, a pure function cannot express it, and the per-tile
 * array, the schema bump and the migration chain all return -- this derivation
 * is DELETED rather than extended.
 *
 * That is the general shape: build the cheap thing and state what falsifies
 * it. Player-built structures are stored regardless, being placed and mutable
 * by definition; that is a SECOND layer and not a reversal of this one. */
/* `[FIRST TIDE]` THE TRIGGER ARRIVED: CHOP fells trees. Props are now the
 * stored layer `world_t.prop` (PROP_* in world.h), filled from this function
 * once at the end of worldgen_build. This function is the GENERATOR only;
 * everything that asks what stands on a tile reads `world_prop`. */

/* THE HEIGHT AT WHICH GROUND BECOMES ROCK, AS A FRACTION OF THE SITE'S
 * VERTICAL RATHER THAN A BAND LITERAL.
 *
 * IT WAS `TW_ROCK_BAND 11u` AGAINST A FIXED `WORLD_BANDS 16`. With a per-site
 * band count that literal caught almost everything: MEASURED at 85% of the land
 * turning to wall, 7,762 tiles of 9,084, and a colony with nothing to walk on
 * and no reachable vein. The TIDE ceiling was derived per site and the
 * generator's own design threshold was left behind; this is the same defect.
 *
 * THE FRACTION IS 53% AND IT REPRODUCES THE OLD WORLD EXACTLY.
 *
 * THE FIRST ATTEMPT USED 69% -- 11 of 16 BANDS -- AND PRODUCED A THIRD OF THE
 * ROCK THE WORLD HAD. The band count is the wrong denominator: `WORLD_BANDS`
 * was 16 but the top bands were CLAMP BUCKETS holding heights the divisor could
 * not reach, so 11 of 16 BANDS was not 11/16 of the VERTICAL.
 *
 * IN HEIGHT UNITS, WHICH IS WHERE THE THRESHOLD ACTUALLY SAT:
 *
 *     TW_ROCK_BAND 11  x  rise 5  =  height 55,  of a 104-unit span  =  52.9%
 *
 * VERIFIED BY REPRODUCTION RATHER THAN BY ARITHMETIC ALONE: wall tiles come
 * back at 1840 / 2111 / 2594 on seeds 1234 / 99 / 7, IDENTICAL to the counts
 * before the band count moved. 69% gave 700 / 712 / 1114.
 *
 * SO THIS IS THE PROPORTION THE WORLD ALREADY HAD, and any other value would be
 * a design change smuggled into a bug fix.
 *
 * PLACEHOLDER, AND THE FALSIFIER IS THE RESEARCH RATHER THAN A NUMBER.
 * "ROCK ABOVE A HEIGHT" HAS NO PHYSICAL SUPPORT. The control is the balance
 * between soil produced from bedrock and soil lost to erosion: bare-bedrock
 * slopes measure 8-9 degrees STEEPER than soil-mantled ones in the same
 * landscape, and in steep terrain that balance produces PATCHES of bare rock
 * alternating with soil -- not a boundary. Fracture density modulates it.
 * `documented`, from abstracts rather than full papers.
 *
 * THE SUCCESSOR IS SLOPE-DRIVEN AND ITS SEAM ALREADY EXISTS.
 * `moisture_retention` reads LOCAL RELIEF -- a tile's height against its four
 * neighbours -- and that is the same input rock wants. The next build should
 * find that hook rather than invent one.
 *
 * TRIGGER: the change that makes rock slope-driven. It is a DESIGN ACT and
 * not a constant swap -- rock stops being a line and becomes a patchy field,
 * which changes what mining looks like.
 *
 * AND SLOPE IS NOT THE END STATE EITHER. Soil science names a second control
 * this game has no concept of: ASPECT. North-facing slopes commonly hold over a
 * metre of soil where south-facing hold 0.2 to 0.4. Slope would be a BETTER
 * SIMPLIFICATION, not the real thing.
 *
 * AND THE RISK IS STATED BECAUSE IT WAS ACCEPTED KNOWINGLY: a placeholder here
 * is visible in every world generated, and placeholders in this project have
 * survived several rounds of work by looking derived. */
/* THE DENOMINATOR WAS STILL WRONG -- FOUND BY THE GENERATOR.
 *
 * THE LITERAL WAS FIXED BUT THE FRACTION WAS LEFT AGAINST THE WHOLE VERTICAL,
 * which is fine while every site has the same relief-to-range ratio and is not
 * fine the moment the overworld hands out forty different ones. The band count
 * is roughly `relief x tide_bands / range`, so the tide's share of the vertical
 * moves with that ratio -- and 53% of the WHOLE vertical crosses UNDER the
 * spring high on a site where the water owns more than half of it. MEASURED on
 * the first ten generated worlds: at seed 77 (6 m relief, 3 m tide) the rock
 * line landed at band 9 with the prop window at 9..8 -- EMPTY -- and the island
 * came out with 5,916 rock tiles and NOT ONE TREE. At seed 218 the rock line
 * landed at band 7, BELOW the spring high, so the sea covered the quarry.
 *
 * SO THE FRACTION IS OF THE DRY RANGE, the offset-from-the-live-marks rule:
 * rock begins
 * some way up the ground the tide never reaches, not some way up the whole
 * vertical the tide owns most of.
 *
 * 27% REPRODUCES THE SHIPPED ISLAND EXACTLY and is derived rather than chosen:
 * at the default site the old rule gives 23 x 53 / 100 = band 12, the dry range
 * is 23 - 8 = 15 bands, and 12 is 8 + 4 -- four bands into fifteen, 26.7%.
 * Rounded to 27 it lands on 12 again, so no tile of the measured island moves.
 *
 * AND THE FLOOR IS WHAT MAKES EVERY SITE FURNISHABLE. Two bands above the
 * spring high is the least that leaves the prop window (`tide_bands + 1` up to
 * `rock - 1`) one band to put a tree on. Without it a thin-dry site has rock
 * and no timber, which is not a different game but a
 * site with nothing to build the camp out of.
 * FALSIFIER: a generated site with no tree at any seed, or one whose quarry
 * sits under the spring high. Both are counted in the ten-world table. */
#define TW_ROCK_DRY_PERCENT   27u   /* PLACEHOLDER: of the ground above the tide */
#define TW_ROCK_MIN_ABOVE_TIDE 2u   /* bands, so the prop window is never empty */

/* THE CONSTANT IS PUBLIC AND THE FUNCTION THAT READS IT WAS NOT, until
 * something outside generation needed the rock band. It is a seam the moment
 * an observer needs to test against the same number worldgen placed rock by.
 *
 * THE TRIGGER HAS FIRED, AND IT IS NOT AN OBSERVER. The overworld's
 * DEFAULT DROP has to ask whether a site has any soil between the spring high
 * and the rock -- an island that is all quarry has nothing to build a camp out
 * of -- and it must ask the SAME number the generator will place rock by. A
 * second copy of this derivation in `overworld.c` would be a parallel copy
 * and would drift silently into a drop that lands colonies on bare
 * rock. It takes a SITE rather than a world because the drop is choosing
 * between islands none of which has been built. */
uint16_t worldgen_rock_band(const site_t *site);

/* ---- WHAT AN ISLAND OFFERS, AS THE GENERATOR WOULD BUILD IT ----------------
 *
 * THE CHART HAS TO SAY THIS BEFORE THE ISLAND EXISTS, which is the whole of the
 * difficulty: `CHOOSE OUR LANDING` shows forty islands and `worldgen_build` has
 * run on none of them. Building them all to ask would cost about a fifth of a
 * second here and seconds on the device, at NEW, for a screen.
 *
 * SO IT IS ANSWERED FROM THE ZONES THE GENERATOR PLACES BY, not from the
 * substrate the generator ignores (`site.c` has the deletion this replaces).
 * Each resource's yield follows the band span of its own ground:
 *
 *   CLAY   the covered zone, `neap_high - neap_floor` bands of flats
 *   REED   the occasional zone, `tide_bands - neap_high` bands of springs marsh
 *   WOOD   the prop window, `rock - (tide_bands + 1)` bands of soil
 *   STONE  how far the rock line stands above the water, `rock - tide_bands`,
 *          INVERTED: this map's ordinary dry ground is the marsh platform just
 *          above the tide, so a quarry high above it is a quarry there is
 *          little of. That reads backwards and is measured, not reasoned.
 *
 * THE CUTS ARE MEASURED over 2,000 generated islands and the medians they
 * separate are written beside them, so a successor can see what the words mean
 * in tiles. `tests/test_overworld.c` re-measures the agreement over generated
 * islands every run: this CANNOT go stale quietly, which is the only thing that
 * makes a table of measured cuts safe to keep.
 *
 * FALSIFIED BY: that test's agreement rate falling, or a LITTLE island the
 * chart offered that cannot furnish a camp -- which is the floor's job and is
 * counted separately by `tools/resprobe --floor`. */
typedef enum {
    WORLDGEN_YIELD_NONE = 0,  /* the ground for it does not exist here */
    WORLDGEN_YIELD_LITTLE,    /* it is there, and a round for it is a grind */
    WORLDGEN_YIELD_PLENTY     /* the island is not short of it */
} worldgen_yield_t;

/* `res` is one SITE_RES_* bit. */
worldgen_yield_t worldgen_yield(const site_t *s, uint8_t res);

/* The presence bits the chart draws: every resource whose yield is not NONE. */
uint8_t worldgen_resources(const site_t *s);

uint8_t worldgen_prop_at(const world_t *world, int idx);

/* THE BAND ORE IS ACTUALLY PLACED AT, READ FROM THE GENERATOR.
 *
 * `TW_VEIN_BAND` IS NO LONGER THAT BAND. Ore is placed "below the
 * platform, wherever that is", so `grow_blob` is handed this and not the
 * constant. The constant is kept for its record and its falsifier; it is not
 * the live quantity and nothing should filter on it.
 *
 * EXPORTED BECAUSE THREE READERS HAD ALREADY REIMPLEMENTED THE OLD RULE AND
 * WENT ON AGREEING WITH EACH OTHER WHILE DISAGREEING WITH THE GENERATOR --
 * `scenario.c`'s visible-ore-ground count, `tests/test_props.c`'s argument for
 * not sampling the mining separation, and `tools/idlestats.c`'s label. This is
 * `worldgen_heights`' rule applied one function over: ANYTHING THAT CAN DIFFER
 * MUST BE READ, NOT RECONSTRUCTED.
 *
 * It is `tide_bands + TW_PLATFORM_CLEAR_BANDS - 1` at every site: the
 * platform's height is that band count times the site's band units and this
 * divides by the same units, so the site scale cancels exactly. The compile-
 * time separation guard in `worldgen.c` is written on that expression rather
 * than on this call, which is why it can stay compile-time. */
uint16_t worldgen_vein_band(const world_t *world);

/* THE GENERATION-TIME HEIGHT FIELD, FOR PROBES ONLY.
 *
 * `g_h` is written before `band` and never read afterwards -- it is not saved,
 * not hashed, and not readable at runtime. Persisting it is not built.
 *
 * THIS ACCESSOR EXISTS SO A PROBE MEASURES THE SHIPPED MODEL RATHER THAN A
 * MIRROR OF IT. `tools/landform.c` reproduced the landform with its own two
 * chamfers and was WRONG IN A WAY THAT DID NOT SHOW: worldgen's chamfer is
 * seeded from the sea AND from every incised channel bed, and the mirror seeded
 * from the sea alone. Same shape, different field. `worldgen_heads_used` is the
 * precedent -- anything that can differ must be READ, not reconstructed.
 *
 * VALID ONLY IMMEDIATELY AFTER `worldgen_build` AND ONLY FOR THE LAST WORLD
 * BUILT. It is file-static and the next build overwrites it. */
const int16_t *worldgen_heights(void);

/* WHAT SPAWN PLACEMENT ACTUALLY DID. `fallbacks` is the number of
 * pawns that did not get `TW_SPAWN_BAND`, `lowest_band` the lowest band any
 * pawn was placed on, `unplaced` the number no band could take at all. Any
 * argument may be NULL.
 *
 * IT EXISTS BECAUSE THE OLD FALLBACK WAS SILENT and that silence is what let a
 * colony start below the spring high for as long as it did. An assertion that
 * the colony spawns above the ceiling needs these beside it: on a site where
 * that band does not exist, the assertion fills in the same answer either way. */
void worldgen_spawn_report(uint16_t *fallbacks, uint16_t *lowest_band,
                           uint16_t *unplaced);

/* THE PLAYABILITY FLOOR'S SECOND CLAUSE, AS THE GENERATOR ANSWERED IT.
 * `reach` is this site's own -- one tide step's worth of walking, there and
 * back -- and `worst` is the low-water walk from the leader's wake spot to the
 * FURTHEST of clay, rock and timber. `worst > reach` is an island that was
 * offered and cannot be furnished from where the colony woke; `0xFFFF` means
 * one of the three has no walk at all. Either argument may be NULL. */
void worldgen_floor_report(uint16_t *reach, uint16_t *worst);

/* THE WHOLE FLOOR TEST, on the island just built: both clauses, and the first
 * camp's bill (3 clay beds, 3 reed stands, 4 trees, 3 rock faces) counted off
 * the ground. Non-zero when the island can be started on. */
int worldgen_floor_met(const world_t *world);

/* THE ISLAND THE GAME WILL PLAY: island `i` of `o`, built in `w` from the
 * WORLD's seed and the island's record, as the run builds its landing. The
 * island's own seed names it; it does not lay its ground, so a camp test
 * built from it judges a map nobody plays. False if the record is refused.
 * Resets nothing: the caller owns the arena. */
bool worldgen_island(world_t *w, const overworld_t *o, int i);

/* THE GROUND CLASSES (`world_t.ground`), rebuilt from the seed, the site and
 * the kinds: on a kelp-shelf site, the rocky shore's zones (rockshore.h);
 * elsewhere all open. Called by `worldgen_build` and after a load. */
void worldgen_ground(world_t *world);

/* The kelp shelf's rocky-shore numbers, for the tests and probes that check
 * the shape against them rather than a copy. */
struct rockshore_params_s;
const struct rockshore_params_s *worldgen_kelp_shore(void);

#endif /* TW_SIM_WORLDGEN_H */
