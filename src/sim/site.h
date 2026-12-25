#ifndef TW_SIM_SITE_H
#define TW_SIM_SITE_H

#include <stdint.h>

/* THE THREE SITE INPUTS: basin form, climate, relief.
 *
 * THEY ARE CONTINUOUS VALUES, NOT LABELS, AND THAT IS THE WHOLE POINT OF THIS
 * HEADER. All three axes share one shape -- NAMED REGIONS
 * for the design table, CONTINUOUS VALUES SAMPLED WITHIN them. A site is a
 * POINT; the region is something you LOOK UP about that point.
 *
 * THE FAILURE THIS SHAPE EXISTS TO PREVENT, stated because it would look like
 * working code: three enums -- ESTUARY / TEMPERATE / FLAT -- threaded through
 * the generator. That compiles, produces a site, and satisfies any test
 * written about one map, while making a second site impossible to express
 * without rewriting the engine. A test fails such an implementation by
 * construction: two points inside ONE region must produce DIFFERENT maps, and
 * a label cannot tell them apart.
 *
 * INTEGER ARITHMETIC THROUGHOUT. `math.h` is trapped for isolated code because
 * determinism here is byte-identical across x86 and ARM; floating point is how
 * that breaks late and quietly. */

/* The ternary's weights sum to this. A fixed total makes a position exact in
 * integers -- no normalisation step, no rounding, nothing to disagree about
 * across platforms. */
#define SITE_TERNARY_TOTAL 1000

/* Climate axes run 0..SITE_AXIS_MAX. Two axes: temperature and
 * precipitation. */
#define SITE_AXIS_MAX      1000

/* The hand-fixed site's temperature (site.c's SITE_DEF_*). Public because
 * the sim's warmth drains were measured here and scale from it. */
#define SITE_DEF_TEMP       500  /* PLACEHOLDER */

/* HOW MANY TIDES A DAY, AND WHETHER THEY MATCH.
 *
 * REGIME IS GEOGRAPHY, NOT ASTRONOMY: the same moon gives two similar highs
 * on one coast, one on another, and two unequal ones on a third. It was never
 * in `site_t` and one high per cycle was structural in `tide.c`, so
 * "semidiurnal" was a world fact when it is only a fact about one site.
 *
 * THE THREE ARE EXPRESSED AS A CYCLE LENGTH PLUS AN INEQUALITY, not as three
 * code paths. A cycle is still one low, through high, to the next low:
 * SEMIDIURNAL runs two of them in a day, DIURNAL one, and MIXED two whose
 * marks alternate wide and narrow. That is what makes "which low is the good
 * one" a thing to learn rather than a thing to read off a label. */
typedef enum {
    SITE_TIDE_SEMIDIURNAL = 0,  /* two highs a day, of similar size */
    SITE_TIDE_DIURNAL,          /* one high a day */
    SITE_TIDE_MIXED,            /* two a day, unequal -- the diurnal inequality */
    SITE_TIDE_TYPE_COUNT
} site_tide_type_t;

/* THE 84-CELL MATRIX'S RATING FOR THE CELL THIS SITE WAS DRAWN FROM.
 * X -- excluded -- is NOT a value here: an
 * excluded cell produces no site, so a refusal is the generator's and never a
 * record. */
typedef enum {
    SITE_RARITY_COMMON = 0,
    SITE_RARITY_UNCOMMON,
    SITE_RARITY_RARE,
    SITE_RARITY_COUNT
} site_rarity_t;

/* THE FOUR SUBSTRATES, PACKED TWO BITS EACH INTO ONE BYTE.
 *
 * A MIX RATHER THAN A CLASS. Four substrates, and the ground-class table
 * makes them orthogonal to hydroperiod, so a site is not "a mud site" -- it is
 * some of each, and the shares are what decide whether there is clay to dig or
 * peat to cut. Two bits is a share of 0..3; the shares are NOT normalised,
 * because a site with little of everything is a real place and forcing a total
 * would make it inexpressible. */
typedef enum {
    SITE_SUB_ROCK = 0,
    SITE_SUB_SAND,
    SITE_SUB_MUD,
    SITE_SUB_PEAT,
    SITE_SUB_COUNT
} site_substrate_t;
#define SITE_SUB_SHARE_MAX 3u

/* THE SITE RECORD.
 *
 * `[32 BYTES, AND THE SIZE IS CHECKED RATHER THAN HOPED.]` The overworld holds
 * one of these per island, so the archipelago costs 256 x 32 = 8 KiB against
 * the device's ~71.6 MiB. A record
 * that quietly grew to 40 would cost 2 KiB more per world with nothing saying
 * so, which is `SITE_HEIGHT_SPAN_UNITS`' own history -- a number that moved
 * three times silently. `tw_site_record_size_check` below is the assertion
 * that history asks for.
 *
 * INTEGER FIELDS ONLY, and every one of them is written by a generator. What
 * is DERIVED from them is never stored: band units and count, the three region
 * lookups, channel count, incision, branch odds, the platform, vein and rock
 * bands, and the hydroperiod zone of a band. A stored copy beside the height
 * it derives from would be a parallel copy, so every quantity this record
 * implies is derived. */
typedef struct {
    /* IDENTITY. The world seed makes the archipelago; each site's own seed
     * derives from it and the index (`overworld_site_seed`), so regenerating
     * one island cannot perturb its neighbours -- the failure a single
     * run-wide `uint32_t` has. */
    uint32_t seed;
    uint16_t index;

    /* BASIN FORM -- a position in the river / wave / tide ternary (Galloway
     * 1975). The three weights sum to SITE_TERNARY_TOTAL. */
    uint16_t river;
    uint16_t wave;
    uint16_t tide;

    /* CLIMATE -- temperature x precipitation. */
    uint16_t temperature;
    uint16_t precipitation;

    /* RELIEF -- "how much vertical the site has", in metres.
     * NOT a level: the level is looked up from it.
     *
     * THE PHYSICAL PREDICATE LIVES ON THIS FIELD: relief must EXCEED
     * `tide_range_m`, or the site is underwater (arithmetic rather than
     * authorship, which is why it is not in the matrix table). `site_check`
     * enforces it. */
    uint16_t relief_m;

    /* THE REGIME -- what the game read off `tide.h`'s macros until now.
     *
     * RANGE IS THE SEA'S AND THE SITE JITTERS IT: resonance and shelf
     * width are basin properties, so neighbours must share a tide or the
     * overworld map reads as a shuffled bag. `region_t` carries the sea's
     * value; this is this island's. */
    uint16_t tide_range_m;   /* 1..SITE_TIDE_RANGE_MAX_M, the amplitude, per site */
    uint16_t cycle_ticks;    /* one low, through high, to the next low */
    uint8_t  tide_type;      /* site_tide_type_t */
    uint8_t  spring_period;  /* cycles between spring lows */
    uint8_t  neap_floor_band;/* the highest the low-water mark reaches */
    uint8_t  neap_high_band; /* where an ordinary cycle's high turns */
    uint8_t  tide_bands;     /* the spring high: how many bands the tide spans */

    /* WHAT THE SITE HAS THAT IS NOT THE TIDE. */
    uint8_t  fresh_sources;  /* 0..SITE_FRESH_MAX: springs and creek heads */
    uint8_t  substrate_mix;  /* two bits per site_substrate_t, low pair first */
    uint8_t  rarity;         /* site_rarity_t, from the 84-cell matrix */

    /* WHAT A SHOUT MUST BEAT HERE: the ambient at a listener, dB(A), on an
     * ORDINARY day. Surf on this coast; a rough or calm day moves it
     * (site_day_ambient). Earshot is derived from it (site_earshot). */
    uint8_t  ambient_db;     /* SITE_AMBIENT_MIN_DB..SITE_AMBIENT_MAX_DB */

    /* WHAT THE CELL PUT ON THIS ISLAND BEYOND ITS REGIME (SITE_CONTENT_*
     * bits). Not derivable from the fields above: the kelp shelf needs the
     * sea's origin, which the record does not carry. Was the reserved byte,
     * so every older record reads as no content. */
    uint8_t  content;
} site_t;

typedef char tw_site_record_size_check[(sizeof(site_t) == 32u) ? 1 : -1];

/* THE LUNAR DAY: the real 24 h 50 m against a 12,000-tick solar day. A
 * semidiurnal or mixed sea turns twice in it (the M2 tide, 12 h 25 m), a
 * diurnal one once, so high water comes 420 ticks later each day. A saved site
 * keeps whatever cycle its record holds. */
#define SITE_LUNAR_DAY_TICKS 12420u

/* THE BOUNDS THE PREDICATE ENFORCES. Each is a physical range, and each is
 * a refusal rather than a clamp: a sampler that produced one of these has a
 * defect, and clamping would hide it inside a playable world. */
#define SITE_TIDE_RANGE_MAX_M   16u
#define SITE_RELIEF_MIN_M        2u
#define SITE_RELIEF_MAX_M       64u
#define SITE_CYCLE_TICKS_MIN  3000u
#define SITE_CYCLE_TICKS_MAX 12420u
#define SITE_SPRING_PERIOD_MIN   2u
#define SITE_SPRING_PERIOD_MAX   8u
#define SITE_FRESH_MAX           8u

/* EARSHOT: HOW FAR A SHOUT CARRIES, IN TILES, ON THIS SITE.
 *
 * The shout and how it falls off are the world's: 88 dB(A) at a metre, 6 dB
 * per doubling of distance, and 5.3 dB lost on the way (air 0.5, porous
 * ground 4.8), heard at 0 dB over the ambient (shout-distance research).
 * What it must beat is the site's `ambient_db`. So
 *     earshot = floor(10^((88 - 5.3 - ambient) / 20) / 2)   (2 m a tile)
 * precomputed per whole dB in site.c, because the sim has no floats. This
 * coast's surf, 49 dB(A) inside the documented 48-52, gives 24 over soft ground.
 *
 * ONE NUMBER, read by the shout bus and the mixer (game layer) and by the
 * chronicle's "died alone" (sim). */
#define SITE_AMBIENT_MIN_DB     25u  /* sheltered coastal forest, ~27 measured */
#define SITE_AMBIENT_MAX_DB     80u  /* in heavy surf, ~78 measured */
#define SITE_DEF_AMBIENT_DB     49u  /* this coast: surf audible, not stood in */
int site_earshot(const site_t *s);

/* THE GROUND A SHOUT CROSSES IS THE SITE'S; WHAT GROUND DOES TO IT IS NOT.
 * Soft ground (grass, marsh, loose land) takes about 4.8 dB at any range we
 * care about; hard ground (rock, water, packed flats) about 0 (ISO 9613-2 via
 * shout-distance research). The air's 0.5 dB is taken on both.
 * A site is HARD if its substrate is mostly tidal flats (sand and mud
 * outweigh rock and peat) or it is the kelp shelf's slick rock. This coast is
 * flats, so it hears 42. */
typedef enum {
    SITE_GROUND_SOFT = 0,
    SITE_GROUND_HARD,
    SITE_GROUND_COUNT
} site_ground_t;
site_ground_t site_ground(const site_t *s);

/* THE DAY'S WEATHER, AND WHAT IT DOES TO HEARING. Hearing only:
 * nothing here wets, chills or lifts the tide.
 *
 * SURF FOLLOWS THE SEA STATE. Bolin & Abom (2010) measured breaking-wave
 * noise rising from 60 dB at 0.4 m wave height to 78 dB at 2.0 m: 18 dB
 * between a smooth sea and a rough one. A rough (windy) day is the 2.0 m sea,
 * a calm day the 0.4 m one, and an ordinary day sits halfway between them in
 * log wave height (CHOSEN), so 9 dB either side of the site's own ambient.
 * Every site's calm and rough days are assumed to span the same ratio.
 *
 * THE WIND IS DIRECTIONAL. On a windy day a listener within 45 degrees
 * downwind of the shouter hears it 10 dB better, one within 45 degrees
 * upwind 10 dB worse, and one across the wind neither (the +-10 dB and the
 * 45 degree cone come from the shout-distance research). Calm and
 * ordinary days take no wind term: the physics above them is already ISO
 * 9613-2's favourable case.
 *
 * THE PREVAILING WIND IS THE SITE'S: one of eight directions, derived from
 * the site's seed, so the record carries no new byte. */
typedef enum {
    SITE_DAY_ORDINARY = 0,
    SITE_DAY_WINDY,
    SITE_DAY_CALM,
    SITE_DAY_COUNT
} site_day_t;
#define SITE_SURF_ROUGH_DB   9   /* TUNE: CHOSEN midpoint of Bolin's documented 18 */
#define SITE_SURF_CALM_DB    9   /* TUNE: the other half */
#define SITE_WIND_DB        10   /* documented */
#define SITE_WIND_DIRS       8u
/* The direction the prevailing wind blows TOWARD, 0 = north (row - 1),
 * clockwise in eighths. */
unsigned site_wind_dir(const site_t *s);
void     site_wind_vec(unsigned dir, int *dx, int *dy);
/* The ambient a listener hears today, dB(A), before the wind's term. */
int      site_day_ambient(const site_t *s, site_day_t day);
/* Earshot today with no wind term: the mixer's radius. */
int      site_earshot_day(const site_t *s, site_day_t day);
/* Earshot today for a listener at (dx, dy) tiles from the shouter. */
int      site_earshot_toward(const site_t *s, site_day_t day, int dx, int dy);
const char *site_day_name(site_day_t day);

/* CELL CONTENTS (`site_t.content`).
 *
 * THE KELP ROCKY SHELF: a HIGH-relief
 * STRAND or CONTESTED SHORE cell on a GLACIAL or VOLCANIC sea. Its
 * intertidal is slick rock (world.h `world_slick_rock`), its surf is the
 * loud end of the documented range, and its ground is hard. */
#define SITE_CONTENT_KELP_SHELF 0x01u
#define SITE_CONTENT_ALL        SITE_CONTENT_KELP_SHELF
/* Airborne surf at 2.0 m wave height (Bolin & Abom 2010, abstract) is the
 * shelf's ROUGH day. The record holds the ordinary day, the rough day less
 * SITE_SURF_ROUGH_DB, so the shelf is 78 when the wind is up. */
#define SITE_KELP_ROUGH_DB      78u
#define SITE_KELP_AMBIENT_DB    (SITE_KELP_ROUGH_DB - (unsigned)SITE_SURF_ROUGH_DB)
static inline int site_kelp_shelf(const site_t *s)
{
    return ((unsigned)s->content & SITE_CONTENT_KELP_SHELF) != 0u;
}

/* SEVEN TERNARY REGIONS: three corners, three edges, one centre.
 * Order is the record's order and the names are the record's names. */
typedef enum {
    SITE_BASIN_RIVER = 0,
    SITE_BASIN_WAVE,
    SITE_BASIN_TIDE,
    SITE_BASIN_RIVER_WAVE,
    SITE_BASIN_RIVER_TIDE,
    SITE_BASIN_WAVE_TIDE,
    SITE_BASIN_MIXED,
    SITE_BASIN_COUNT
} site_basin_region_t;

/* FOUR CLIMATE REGIONS. */
typedef enum {
    SITE_CLIMATE_BOREAL = 0,
    SITE_CLIMATE_TEMPERATE,
    SITE_CLIMATE_TROPICAL,
    SITE_CLIMATE_ARID,
    SITE_CLIMATE_COUNT
} site_climate_region_t;

/* THREE RELIEF LEVELS. */
typedef enum {
    SITE_RELIEF_FLAT = 0,
    SITE_RELIEF_LOW,
    SITE_RELIEF_HIGH,
    SITE_RELIEF_COUNT
} site_relief_level_t;

/* THE REGION SETS ARE FIXED, AS A COMPILE ERROR.
 *
 * Seven ternary regions, four climate regions, three relief levels.
 * **An engine that quietly re-decided one of those would
 * not look like a failure -- it would look like an engine**, which is why the
 * count is checked rather than trusted.
 *
 * A COMPILE-TIME ASSERTION RATHER THAN A TEST, and the test is where it
 * started: as a runtime `if`, cppcheck correctly said the comparison is always
 * false, because these are constants. A failing build or a type error beats
 * discipline, and `world.h`'s
 * `tw_parts_count_check` is the same shape. Change the set and the
 * build stops. */
typedef char tw_basin_region_count_check[(SITE_BASIN_COUNT == 7) ? 1 : -1];
typedef char tw_climate_region_count_check[(SITE_CLIMATE_COUNT == 4) ? 1 : -1];
typedef char tw_relief_level_count_check[(SITE_RELIEF_COUNT == 3) ? 1 : -1];

/* THE LOOKUPS ARE SEPARATE FROM GENERATION so a region can be asked
 * for without building a world. A region computed inside generation and
 * unavailable outside it is the same coupling as an enum, one layer down. */
site_basin_region_t  site_basin_region(const site_t *s);
site_climate_region_t site_climate_region(const site_t *s);
site_relief_level_t  site_relief_level(const site_t *s);

/* THE BOUNDARIES, SO A SAMPLER CAN DRAW INSIDE A REGION.
 *
 * THE LOOKUPS ABOVE ANSWER "which region is this point in"; a generator has to
 * answer the opposite question -- "give me a point in THIS region" -- and the
 * only two ways to do that are to read the boundaries or to carry a second
 * copy of them. The lookups are separate from generation so a region can be
 * asked for without building a world; these keep the INVERSE on the same
 * side of the seam, because a cut point written down twice is a parallel
 * copy and the drift would be invisible -- a sampler that draws
 * "flat" sites the lookup then calls low.
 *
 * The relief span is inclusive at both ends and covers `SITE_RELIEF_MIN_M` to
 * `SITE_RELIEF_MAX_M` between the three levels with no gap and no overlap. The
 * climate box is the axis rectangle the region occupies; ARID is the low-rain
 * strip and takes its temperature from what the other three leave. */
void site_relief_span_m(site_relief_level_t lvl, uint16_t *lo, uint16_t *hi);
void site_climate_box(site_climate_region_t c, uint16_t *t_lo, uint16_t *t_hi,
                      uint16_t *p_lo, uint16_t *p_hi);
void site_basin_cuts(uint16_t *corner, uint16_t *edge);

/* Names, for instruments and for the count-and-name check. */
const char *site_basin_name(site_basin_region_t r);
const char *site_climate_name(site_climate_region_t r);
const char *site_relief_name(site_relief_level_t r);

/* THE DIVISOR TURNING DISTANCE-FROM-WATER INTO BANDS, derived from relief.
 *
 * MORE RELIEF, MORE VERTICAL EXTENT, which is the axis's own definition --
 * "how much vertical the site has" -- rather
 * than a threshold chosen to be passed. More relief gives a SMALLER divisor,
 * so the same distance spans more bands.
 *
 * AND IT DOES NOT DECOUPLE ELEVATION FROM DISTANCE-TO-WATER. Height remains a
 * pure function of that distance; relief scales it. The catalog's filed
 * pure function of that distance; relief scales it. Elevation as an
 * AUTHORED FIELD, decoupled from distance, is still not built, and a filed
 * gap described as met stops being worked. */
uint16_t site_rise_divisor(const site_t *s);

/* THE TIDE'S VERTICAL RANGE, IN METRES.
 *
 * `PLACEHOLDER`: the SEAM is what the band sizing needs and the NUMBER is not
 * deliberated here. Bands are sized by the tide -- the shore is the same
 * thing, smaller -- and a band cannot be sized by the tide until the tide has
 * a size.
 *
 * `site_t`'s `tide` field is a BASIN-FORM WEIGHT in the river/wave/tide
 * ternary -- how tide-dominated the site is, not how far the water moves.
 * Nothing in the project had expressed the tide in metres; the tide is in
 * BANDS everywhere else.
 *
 * NO BODY HEIGHT IS RULED. A tile is two metres and a band one metre on this
 * site, and pawn speeds derive from that, but a pawn's stature is not stated
 * anywhere. The only implied bound is derived: `SIM_WATER_BLOCK_DEPTH` is 2
 * bands and `sim.h` calls that "over a standing pawn's head", so a pawn is
 * SHORTER THAN TWO BANDS.
 *
 * WHAT WOULD FALSIFY IT: a band count that is absurd at either end -- a site
 * with one or two bands, where the tide owns everything and the FLAT
 * character disappears; or thousands, where a band is millimetres and the
 * quantisation stops meaning anything. A probe reports the count at all
 * three relief levels, which is where that shows.
 *
 * IT IS A FIELD NOW: islands differ first in tidal range, so `site_t` carries
 * `tide_range_m` and this constant is DEMOTED to the value `site_default`
 * samples. It exists so the one site every number in this project was measured
 * at reproduces exactly. NOTHING ELSE MAY READ IT -- a second reader is a
 * parallel copy. */
#define SITE_DEF_TIDE_RANGE_M 7u   /* PLACEHOLDER */

/* HOW MANY BANDS THE TIDE SPANS. This is a CONSTANT and its SHARE of
 * the site's vertical is what varies -- the water stops owning half the vertical
 * because the vertical grows, not because this number moves.
 *
 * IT IS A FIELD TOO, AND THE FIELD MAKES THE CONSTANT VISIBLE: a rule carried
 * only by a macro is a rule nobody can see when they read a site. `site_check`
 * REFUSES any site whose `tide_bands` differs from this, so the field states
 * the rule and the predicate enforces it -- and the day the rule changes, one
 * constant and one check move together instead of twenty call sites drifting
 * apart. */
#define SITE_TIDE_BANDS_RULED 8u

/* THE HEIGHT FIELD'S NOMINAL FULL SPAN, IN ITS OWN UNITS.
 *
 * MEASURED, NOT CHOSEN: `worldgen`'s composition is the chamfer distance at
 * TW_REGIONAL/TW_REG_DIV plus a levee of at most TW_LEVEE_H plus noise of at
 * most TW_NOISE_A, and the observed range was 0..103 at every relief level and
 * every seed tried (103, 99, 93 at the top, over three seeds).
 *
 * IT IS THE DENOMINATOR THAT TURNS METRES INTO HEIGHT UNITS, and it is a
 * PROPERTY OF THE GENERATOR rather than of the site -- which is exactly why
 * the three relief levels once produced one landscape: the span did not
 * move when relief did.
 *
 * FALSIFIED BY: a generated world whose height exceeds it, which makes the top
 * of the map fall outside the band count derived from it. Counting distinct
 * depths would show it. */
/* MEASURED AGAIN AFTER THE COMPOSITION CHANGED. The old value, 104, was
 * measured from a chamfer-dominated field spanning 0..103. With the chamfer
 * demoted to a minor tilt, the marsh platform lifting the flats and the levees
 * standing on it as crests, and the platform's base re-expressed against the
 * tide's ceiling, the observed range is 0..66 -- a span of 67 (three seeds).
 *
 * THIS CONSTANT HAS MOVED THREE TIMES, SILENTLY, because nothing asserts it:
 * each move followed a composition change. Keep this comment to one value,
 * stated once.
 *
 * IT WAS NEVER A CHOSEN NUMBER AND IS STILL NOT ONE. It is a property of the
 * generator, and the generator changed. Leaving 104 would have made every
 * metres-to-units conversion overstate the site's vertical by more than double
 * -- silently, because nothing asserts the span. */
#define SITE_HEIGHT_SPAN_UNITS 67u

/* THE CEILING ON THE DERIVED COUNT, and it is a SIZING BOUND rather than a
 * design number: histograms and per-band tables are declared at this width.
 * `world.h` defines `WORLD_BANDS_MAX` from it for the same one-definition
 * reason the tide's marks are fields on the record rather than macros.
 *
 * `[254 AND NOT 256, AND THE REASON IS THE SAVE FORMAT.]` `recall_band[]` is a
 * per-pawn BYTE in `world_t` and in the saved payload, and it carries two
 * SENTINELS at the top of that byte -- `RECALL_BAND_UNSET` is `0xFF` and
 * `RECALL_BAND_NONE` is `0xFE` (see `world.h`). A site with 256 bands
 * would produce a real band 254 that reads as "fleeing or idle at the ring".
 *
 * SO THE CEILING IS SET BY A FIELD WIDTH ELSEWHERE, WHICH IS WORTH SAYING
 * PLAINLY RATHER THAN LEAVING AS A ROUND NUMBER. Widening `recall_band` is a
 * schema change and buys nothing today: the largest count this generator
 * produces is about 160, at 40 m of relief. IF A SITE EVER NEEDS MORE THAN 254
 * BANDS, THAT FIELD IS WHAT HAS TO MOVE FIRST. */
#define SITE_BANDS_MAX 254u

/* HOW MANY HEIGHT UNITS ONE BAND IS WORTH, AT THIS SITE.
 *
 * A BAND IS `tide_range_m / tide_bands` METRES, and the height
 * field is in abstract units whose full span is the site's relief. So one band
 * is that fraction of the span:
 *
 *     band_units = HEIGHT_SPAN_UNITS * tide_range_m / (relief_m * tide_bands)
 *
 * BOTH TERMS ARE NOW READ OFF THE RECORD: the expression is unchanged and
 * the constants it took are gone.
 *
 * WHICH IS WHY THE BAND COUNT VARIES AND THE CEILING DOES NOT. The tide always
 * spans `tide_bands` bands; what changes is how many bands the SITE has
 * above them. A 40 m site gets small bands and many of them; a 4 m site gets
 * large bands and few. The ceiling stays 8 and its SHARE of the
 * vertical is what moves. */
uint16_t site_band_units(const site_t *s);

/* HOW MANY BANDS THIS SITE HAS. Derived from the above, never stored: a stored
 * count beside the thing it derives from is a parallel copy of the kind
 * that once made `band[]` a defect. */
uint16_t site_band_count(const site_t *s);

/* ---- the playability floor ------------------------------------------------
 *
 * THE GROUND ABOVE THE SPRING HIGH HAS TO HOLD A CAMP, and that is a different
 * question from "can this site exist". A relief of one metre over the
 * range clears the water and drowns the colony anyway: `worldgen` puts the
 * marsh platform one band above the tide, the soil the trees stand on between
 * there and the rock line, and the quarry above that, so a site with two or
 * three bands of dry vertical has no room to stack them. It comes out as an
 * island with no timber, or with eight tiles of rock on the whole map, and
 * either way the first camp cannot be built.
 *
 * SIX BANDS IS THE MEASURED FLOOR, over 600 generated islands and reported in
 * a playtest. At five bands of band-unit (a 12-band site) the whole
 * map yielded a mean of 8 rock tiles against the hearth's 3; at 14 bands it
 * yielded 1,831. The break is sharp because the three layers are each at least
 * one band and the rock line's own floor (`TW_ROCK_MIN_ABOVE_TIDE`) is two.
 *
 * IT IS A MINIMUM RELIEF FOR A GIVEN RANGE, and it is computed rather than
 * tabulated so it cannot come apart from `site_band_units`: the same function
 * that sizes a band answers what relief the site needs for enough of them.
 *
 * WHY THIS IS NOT A `site_check` REFUSAL. `site_check` refuses a record that
 * CANNOT EXIST -- a site under its own tide, marks out of order, a ternary that
 * does not sum. A steep island on a big tide exists; it is a place you cannot
 * furnish, which is a statement about this build's economy rather than about
 * the world. So it is applied where the choice is made: the overworld raises a
 * site's relief toward it as far as the site's relief level allows. It does
 * NOT withhold a level that cannot reach it, as the physical predicate
 * withholds the ones that cannot clear the water, because that dropped cells the matrix keeps; a flat
 * island on a large tide is offered and may not hold a camp. Old saves and
 * hand-built test sites are not invalidated by it.
 *
 * FALSIFIED BY: an island the generator offers that clears this floor and
 * whose whole map holds less than the first camp's bill of any material.
 * `tools/resprobe --floor` counts them. */
#define SITE_CAMP_DRY_BANDS 6u

/* The least relief, in metres, at which a site of this tidal range has
 * `SITE_CAMP_DRY_BANDS` bands of ground above its spring high. */
uint16_t site_relief_min_m(uint16_t range_m);

/* Whether this record clears that floor. */
int site_holds_camp(const site_t *s);

/* BASIN FORM DRIVES THE CHANNEL NETWORK, which is what the ternary
 * controls: "coastal MORPHOLOGY is controlled by the relative strengths of
 * three forcings", with the corners being a river-dominated BIRD'S-FOOT DELTA,
 * a wave-dominated CUSPATE SHORELINE, and tide-dominated ESTUARINE GEOMETRY.
 * Those are descriptions of channel networks, so the ternary sets the channel
 * parameters and nothing else:
 *
 *   river  -> MORE creeks and MORE branching   (deltaic)
 *   tide   -> DEEPER incision                  (estuarine)
 *   wave   -> fewer creeks, by taking the share the other two do not
 *
 * WHY IT WAS NOT ENOUGH TO ACCEPT THE AXIS: a test failed on first run with
 * basin form wired into the struct and into nothing else. Two points inside one
 * region produced the SAME world, because only relief reached the generator.
 * "Accepted and ignored" is the failure that makes an interface decorative, and
 * a check caught it rather than a reading. */
uint16_t site_channels(const site_t *s);
uint16_t site_incise(const site_t *s);
uint16_t site_branch_odds(const site_t *s);

/* ---- the regime, read off the record --------------------------------------
 *
 * THESE WERE `tide.c` STATICS OVER `tide.h` MACROS, and moving them here is
 * what makes the regime a property of the RECORD rather than of the build.
 * They are pure functions of a site plus a cycle number, so the gauge, the
 * generator and a test can ask the same question the water answers, and none
 * of them needs a running tide to do it. */

/* Half a cycle: low to high, or high to low. Derived, not authored. */
uint32_t site_half_ticks(const site_t *s);

/* THE FASTEST BAND STEP THIS SITE CAN PRODUCE, IN TICKS.
 *
 * The rate is derived from amplitude: a half-cycle spans the marks in
 * `half_ticks`, so a step is `half_ticks / amplitude` and the SPRING rise --
 * the full ceiling -- is the quickest water the site ever makes. That is the
 * interval every "how long have I got" number in the sim was sized against,
 * and it is a site quantity, not a world one. */
uint32_t site_band_step_ticks(const site_t *s);

/* THE MARKS FOR ONE CYCLE. Spring/neap by the MOON; on MIXED, the
 * alternate cycle's marks close toward the middle, which is the diurnal
 * inequality and is what makes one of the day's two lows the good one.
 *
 * `moon` IS THE PHASE AT THIS CYCLE'S START, 0..WORLD_MOON_TICKS-1, and the
 * caller gets it from `world_moon_at_cycle`. THE SIGNATURE GREW ON PURPOSE:
 * the spring rhythm used to be `cycle % spring_period`, a SITE property
 * standing in for a WORLD one: a diurnal tide is a statement about one site,
 * not about the world as a whole. Sites do not get their own moons. */
uint8_t site_cycle_low(const site_t *s, uint32_t cycle, uint32_t moon);
uint8_t site_cycle_high(const site_t *s, uint32_t cycle, uint32_t moon);

/* IS THIS CYCLE A SPRING? A SYZYGY FALLS INSIDE IT.
 *
 * Sun and moon pull together at new moon AND at full, so springs come twice a
 * month and the brightest nights and the darkest nights both carry the
 * biggest water. The test is exact and needs no window constant: the cycle
 * covers `[moon, moon + cycle_ticks)` of the month, and it is a spring if
 * either syzygy is in that span.
 *
 * THAT MAKES `spring_period` DERIVED RATHER THAN DRAWN. It is still stored
 * and still read -- `tide_ticks_to_cover` needs to know how far ahead to look
 * for a spring -- but it is now a CONSEQUENCE of the world's month and this
 * site's cycle, and `site_check` refuses a record where the two disagree.
 * `site_spring_period` is the derivation. */
int site_cycle_is_spring(const site_t *s, uint32_t cycle, uint32_t moon);

/* CYCLES BETWEEN SPRINGS AT THIS SITE, derived from the world's month. Half a
 * month, because a spring comes at each syzygy, measured in this site's own
 * cycles. Clamped into the record's range; at least 1. */
uint8_t site_spring_period(const site_t *s);

/* HOW FAR INTO ITS FIRST CYCLE THIS SITE'S TIDE IS AT THE FIRST DAWN. Real ports
 * differ like this (the "establishment"), so each island's first low falls at
 * its own time of day: uniform over one cycle, from the site's own seed. Only a
 * new run reads it; a saved tide carries its phase. The unseeded default record
 * starts at low water, which is what every fixture built on it expects. */
uint32_t site_tide_start_phase(const site_t *s);

/* HOW MANY TIDE CYCLES THIS SITE RUNS IN A WORLD DAY. Derived: the day is
 * world-scoped and the cycle is the site's, so this is the rounded
 * quotient and never a stored number. Two at the shipped site; one on a diurnal
 * coast. */
uint32_t site_cycles_per_day(const site_t *s, uint32_t day_ticks);

/* ---- hydroperiod, derived from the marks ---------------------------------
 *
 * The ground-class table establishes that hydroperiod comes from the band and
 * the tide's parameters -- not from the current waterline -- so it is a
 * PER-SITE CONSTANT PER BAND, computed, never stored. Four of its five zones
 * need no number at all: they are defined by which marks reach the tile.
 *
 * AND THIS IS WHERE THE RESOURCE BANDS COME FROM. `worldgen.h` carried clay
 * 3-5 and reeds 6-7 as literals with the marks named only in comments; they
 * are the COVERED and OCCASIONAL zones exactly, so they
 * are read from here instead and cannot drift from the tide again. */
typedef enum {
    SITE_HYDRO_PERMANENT = 0, /* below the neap floor: bare only on a spring low */
    SITE_HYDRO_COVERED,       /* neap floor .. neap high - 1: covered every cycle */
    SITE_HYDRO_OCCASIONAL,    /* neap high .. ceiling - 1: flooded only on springs */
    SITE_HYDRO_DRY,           /* the ceiling and up: the water never comes */
    SITE_HYDRO_COUNT
} site_hydro_zone_t;

site_hydro_zone_t site_hydro_zone(const site_t *s, uint16_t band);

/* The zone's band span, inclusive. DRY has no top, so `hi` comes back as the
 * site's last band. A zone can be EMPTY -- `lo > hi` says so, and on a site
 * whose relief sits under the spring high the DRY zone genuinely is, which is
 * the same site `site_check` refuses from the other end. */
void site_hydro_span(const site_t *s, site_hydro_zone_t z,
                     uint16_t *lo, uint16_t *hi);

/* ---- substrate ----------------------------------------------------------- */
uint8_t site_substrate_share(const site_t *s, site_substrate_t which);
uint8_t site_substrate_pack(uint8_t rock, uint8_t sand, uint8_t mud, uint8_t peat);

/* ---- the physical predicate ----------------------------------------------
 *
 * WHY A REFUSAL AND NOT A CLAMP. The underwater predicate is kept OUT of the
 * 84-cell table on purpose: it is arithmetic, not authorship, and the
 * generator tests it against the SAMPLED values. A clamp would turn a sampler
 * defect into a playable world that is quietly wrong -- decorative. This is
 * also what `tide.h`'s
 * compile-time marks guard becomes now the marks are data: the same three
 * inequalities, checked where the values arrive.
 *
 * IT IS A REASON AND NOT A BOOL because the caller that refuses a site has to
 * be able to say which sampler is broken. */
typedef enum {
    SITE_OK = 0,
    SITE_BAD_TERNARY,   /* river + wave + tide != SITE_TERNARY_TOTAL */
    SITE_BAD_CLIMATE,   /* an axis past SITE_AXIS_MAX */
    SITE_BAD_RELIEF,    /* relief out of bounds, or NOT ABOVE the tidal range */
    SITE_BAD_RANGE,     /* tide_range_m out of 1..SITE_TIDE_RANGE_MAX_M */
    SITE_BAD_MARKS,     /* 0 < neap floor < neap high < tide_bands, and bands as fixed */
    SITE_BAD_CYCLE,     /* cycle length or spring period out of bounds */
    SITE_BAD_KIND,      /* tide type, rarity, substrate or fresh count out of range */
    SITE_CHECK_COUNT
} site_check_t;

site_check_t site_check(const site_t *s);
const char  *site_check_name(site_check_t r);

/* A TIDAL BORE, AS A DERIVED PREDICATE.
 *
 * Two exclusions apply to physical coasts. The first -- no barrier islands at
 * macrotidal range -- is a refusal the SAMPLER makes, because a barrier coast
 * is a cell of the matrix and a cell can be withheld. The second cannot be
 * made that way: a bore is not a kind of coast, it is something a coast DOES,
 * and the conditions are "a large tidal range (typically more than 6 metres)"
 * plus a tide "funneled into a shallow, narrowing river" -- range, plus a
 * channel network deep enough to funnel.
 *
 * SO IT IS DERIVED AND NEVER STORED, which is this record's own discipline
 * rather than a dodge: a stored flag beside the two fields it
 * follows from is a parallel copy. `site_t` has two reserved bytes and this
 * deliberately does not take one.
 *
 * WHAT IT IS NOT: a mechanic. Nothing in the game makes a bore yet. What this
 * buys today is that the rule cannot be broken silently -- the predicate is
 * the rule, a test asserts no generated site claims a bore outside those
 * conditions, and the day a bore has something to announce, this is what
 * it asks. */
int site_has_bore(const site_t *s);

/* WHAT A SITE OFFERS IS THE GENERATOR'S STATEMENT, NOT THE RECORD'S, and the
 * four bits live here only so that one set of names serves the chart, the
 * generator and the save. `site_resources` is gone; `worldgen_resources` and
 * `worldgen_yield` in `worldgen.h` answer the question, because what an island
 * offers is what `worldgen` puts on it. See `site.c` for the deletion and why.
 * Which resources are present and how plentiful. */
#define SITE_RES_WOOD   0x01u
#define SITE_RES_CLAY   0x02u
#define SITE_RES_REED   0x04u
#define SITE_RES_STONE  0x08u

/* ---- the region: what a sea shares ---------------------------------
 *
 * TIDAL RANGE AND REGIME COME FROM BASIN RESONANCE AND SHELF WIDTH, which are
 * properties of a SEA and not of an island. The region is a third scope for
 * exactly that: neighbouring islands must
 * hilltops of one drainage, a fjord coast's all ice-scoured blocks of one
 * bedrock -- and it is the cheapest source of the coherence that stops an
 * archipelago reading as a shuffled bag. */
typedef enum {
    REGION_ORIGIN_VOLCANIC = 0,
    REGION_ORIGIN_CORAL,
    REGION_ORIGIN_GLACIAL,
    REGION_ORIGIN_DROWNED_VALLEY,
    REGION_ORIGIN_FRAGMENT,
    REGION_ORIGIN_COUNT
} region_origin_t;

/* The field's own classification, adopted whole because it is fixed and cheap:
 * micro < 2 m, meso 2-4, macro > 4, hypertidal > 6. Derived from
 * the range, never stored beside it. */
typedef enum {
    REGION_TIDE_MICRO = 0,
    REGION_TIDE_MESO,
    REGION_TIDE_MACRO,
    REGION_TIDE_HYPER,
    REGION_TIDE_CLASS_COUNT
} region_tide_class_t;

typedef struct {
    uint32_t seed;
    uint16_t index;
    uint16_t tide_range_m;  /* the sea's; a site jitters around it */
    uint16_t cycle_ticks;
    uint8_t  tide_type;     /* site_tide_type_t -- the whole sea's regime */
    uint8_t  spring_period;
    uint8_t  climate;       /* site_climate_region_t: the band this sea sits in */
    uint8_t  origin;        /* region_origin_t */
    uint8_t  site_n;        /* islands in this sea */
    uint8_t  reserved;
} region_t;

typedef char tw_region_record_size_check[(sizeof(region_t) == 16u) ? 1 : -1];

region_tide_class_t region_tide_class(const region_t *r);
const char         *region_tide_class_name(region_tide_class_t c);
const char         *region_origin_name(region_origin_t o);
site_check_t        region_check(const region_t *r);

/* THE ONE HAND-FIXED SEA, standing in for the generator exactly as
 * `site_default` does. Its regime is what `site_default` copies, so the two
 * cannot disagree about the tide the shipped island runs on. */
void region_default(region_t *out);

/* THE ONE HAND-FIXED SITE. The overworld is a
 * generator feeding site generation; it does not exist, so its output is
 * stood in for here. THIS IS A SAMPLED POINT, NOT A LABEL -- that is what
 * keeps a second site a matter of different arguments rather than a rewrite. */
void site_default(site_t *out);

/* The site this sea would give an island that does not jitter: the region's
 * regime, dropped into a site record. `site_default` is this over the default
 * sea, which is what stops the two drifting apart. */
void site_from_region(const region_t *r, site_t *out);

/* ---- serialisation, HERE rather than in save.c or world.c -----------------
 *
 * `tide.h` already states the argument and it applies twice over now: save.c
 * knowing a record's field order would be a second description of one thing,
 * and the two would agree until they did not. THREE readers want these bytes
 * -- the save, the hash, and any future overworld block -- so the layout is
 * written once, here, beside the struct it describes.
 *
 * LITTLE-ENDIAN, FIELD BY FIELD, NEVER A STRUCT COPY. A `memcpy` of `site_t`
 * would put the compiler's padding and the host's byte order into the file AND
 * into `world_hash`, and the two platforms are ARM and x86 -- which is the
 * divergence `make check-device` exists to catch, arriving through the
 * serialiser that was meant to be transparent.
 *
 * `site_load` REFUSES A RECORD THAT FAILS `site_check`. A save whose site is
 * underwater is not a save this build can honour, and accepting it would put
 * an impossible world on the screen rather than an error in the log. */
#define SITE_STORE_BYTES   32u
#define REGION_STORE_BYTES 16u

void site_store(const site_t *s, uint8_t *out);
int  site_load(site_t *s, const uint8_t *in);
void region_store(const region_t *r, uint8_t *out);
int  region_load(region_t *r, const uint8_t *in);

#endif /* TW_SIM_SITE_H */
