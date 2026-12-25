#include <string.h>

#include "site.h"

#include "overworld.h"   /* the world's moon: WORLD_MOON_* */

/* PLACEHOLDERS, all of them. The structure is what matters; these values are
 * set by the build, and a number set by decree is not a derivation of it. Each
 * carries what would falsify it. */

/* A weight at or above this dominates: the point is that corner.
 * FALSIFIER: a spread of sampled points that lands almost everything in
 * corners (cut too low) or almost nothing (too high). Nobody has sampled the
 * ternary, so this is chosen, not measured. */
#define BASIN_CORNER_CUT   500  /* PLACEHOLDER */

/* A weight at or below this is negligible: the point sits on the edge between
 * the other two.
 * FALSIFIER: the same sweep showing the edge regions empty or swallowing the
 * centre. */
#define BASIN_EDGE_CUT     150  /* PLACEHOLDER */

/* Below this precipitation the site is arid whatever its temperature --
 * dryness is what names the arid region.
 * FALSIFIER: arid sites that read as temperate at a viewing, or a temperature
 * band that never appears because aridity took it. */
#define CLIM_ARID_CUT      250  /* PLACEHOLDER */

/* Temperature cuts between boreal / temperate / tropical.
 * FALSIFIER: the mangrove-on-tropical clause never firing at any sampled
 * site, or firing at sites a person would call temperate. */
#define CLIM_BOREAL_CUT    333  /* PLACEHOLDER */
#define CLIM_TROPICAL_CUT  667  /* PLACEHOLDER */

/* Relief level cuts, in metres, sitting between the indicative ranges --
 * flat roughly 2-4, low roughly 8-16, high 40+. The RANGES are the record's
 * and are marked there as not fixed; these CUTS are this build's.
 * FALSIFIER: a site whose vertical extent reads as flat while classifying low,
 * or the high level unreachable at any relief the overworld would assign. */
#define RELIEF_FLAT_MAX_M    6  /* PLACEHOLDER */
#define RELIEF_LOW_MAX_M    28  /* PLACEHOLDER */

/* THE DIVISOR REFERENCE. `site_rise_divisor` is REF / relief_m, so relief and
 * divisor are inverse and vertical extent rises with relief.
 *
 * ITS VALUE IS CHOSEN SO THE HAND-FIXED SITE REPRODUCES THE ORIGINAL GENERATOR
 * EXACTLY: 80 / 16 = 5, which is the `TW_RISE` it replaced.
 *
 * The default site's world hash is no longer a control for "nothing
 * unintended changed": the landform model changed deliberately, so the
 * baselines moving is the signal. A spent control left in the present tense
 * reads exactly like a live one.
 *
 * The DIVISOR is unchanged and the derivation still holds: 80/16 = 5 is still
 * TW_RISE.
 * FALSIFIER: an ordinary relief value clamping at either end of the range
 * below, which would mean the reference is scaled wrongly rather than the
 * site being unusual. */
#define RISE_REF            80  /* PLACEHOLDER */
#define RISE_MIN             1
#define RISE_MAX            40

/* THE HAND-FIXED SITE. Tide-dominated with real river influence, temperate,
 * 16 m of relief -- a resonant embayment, which is the site every
 * measured number in this project was taken at.
 * FALSIFIER: it is a stand-in for one overworld sample, so ANY evidence that
 * the overworld would not produce this combination retires it. */
#define SITE_DEF_RIVER     250  /* PLACEHOLDER */
#define SITE_DEF_WAVE      150  /* PLACEHOLDER */
#define SITE_DEF_TIDE      600  /* PLACEHOLDER */
/* SITE_DEF_TEMP is in site.h: warmth reads it as its reference. */
#define SITE_DEF_PRECIP    600  /* PLACEHOLDER */
#define SITE_DEF_RELIEF_M   16  /* PLACEHOLDER */

/* THE HAND-FIXED SITE'S REGIME, AND EVERY ONE OF THESE WAS A `tide.h` MACRO.
 *
 * The reasoning below is moved from `tide.h` rather than summarised: a
 * number's reasons belong wherever the number went. What changed is the SCOPE
 * -- these are values the default site SAMPLES, not facts the build DEFINES --
 * and not one of the values. The shipped island is the same island.
 *
 * `[WAS TIDE_CYCLE_TICKS.]`
 *
 * THE TIDE AUTHORS A PERIOD; THE RATE DERIVES FROM AMPLITUDE. This replaces
 * TIDE_PERIOD_TICKS, which authored a rate (ticks per band
 * step) and let duration emerge -- backwards against real tides, where the
 * period is astronomically forced and near-universal and AMPLITUDE is what
 * varies by basin. Under the old arrangement a bigger tide was SLOWER; under
 * this one it is FASTER, which is what makes a spring tide dangerous rather
 * than merely deep.
 *
 * 6,210 ticks is half the lunar day, the real 12 h 25 m at this world's
 * 7.2 seconds a tick, and it drifts against the day where 6,000 stood still.
 *
 * STILL PROVISIONAL. Playing a spring and an ordinary cycle showed it a bit
 * fast and punishing for a first game: extinction in two and a half minutes
 * is not enough time to learn. Revisit when there is more going on inside
 * the simulation. Nothing licenses tuning this before that
 * revisit -- a round number that survived a viewing is still not a
 * derived number (EV_SEAM_EXHAUSTED's bar of 7 is the canonical
 * instance of the look-derived trap). */
#define SITE_DEF_CYCLE_TICKS (SITE_LUNAR_DAY_TICKS / 2u)

/* `[WAS TIDE_CEILING_BAND, AND BEFORE THAT SITE_TIDE_BANDS.]` The band count
 * is a FIELD now (`site.h`'s `SITE_TIDE_BANDS_RULED` states the fixed count
 * and `site_check` enforces it); what follows is why the ceiling is where it
 * is, which is a separate question from how many bands there are.
 *
 * THE HIGH WATER VARIES: amplitude modulates BOTH marks around a
 * mean, so a spring tide runs higher as well as lower and an ordinary cycle
 * tops out at the neap high below this. The ceiling keeps its meaning and
 * its meaning for every external reader -- the ceiling is still the highest
 * band water can occupy, it is just no longer reached every cycle.
 *
 * WHY THE FIXED CEILING WAS A DEFECT AND NOT A STYLE: high marsh is
 * DEFINED as the zone flooded only on spring tides, and with the high mark
 * identical every cycle that zone did not exist -- measured, the hydroperiod
 * gradient was a cliff (0.174 straight to 0.000) and two ground
 * classes were unreachable by construction, at any threshold.
 *
 * Falsifies if: at or below the veins' band (`band <= 5`), making the
 * tide decorative for mining; at or above the camp's ground
 * (`band >= 9`), drowning the refuge every spring; or equal to
 * the neap high, which erases the occasional zone this exists to create --
 * the ground-class table's own falsifier (a hydroperiod band containing no
 * tile) fires on that. */
/* DEFINED FROM THE FIXED BAND COUNT, NOT BESIDE IT. It was `8u` here
 * and the number is unchanged; what changed is that there is now ONE
 * definition. The tide spans this many bands at EVERY site, and
 * its SHARE of the vertical is what varies -- 8 of 160 at high relief, 8 of 11
 * at flat. */

/* `[WAS TIDE_NEAP_HIGH.]`
 *
 * The other half of the spring/neap split: bands from here up to the spring high flood
 * only on springs, which is the OCCASIONAL zone -- high salt marsh's home,
 * and the salt pan's salt supply under an arid climate (two ground classes
 * that the fixed ceiling made unreachable).
 *
 * Falsifies if: not strictly between the neap floor and the spring high
 * (`site_check`'s SITE_BAD_MARKS refuses the site -- a neap amplitude of zero is
 * a division by zero in the derived rate, not a quiet nonsense value); or
 * if the occasional zone it bounds holds no tile at a real site's relief,
 * which is the ground-class table's stated falsifier and is checked against
 * measurement once the cut points are cut. */
#define SITE_DEF_NEAP_HIGH   6u     /* PLACEHOLDER */

/* `[WAS TIDE_NEAP_FLOOR.]`
 *
 * On an ordinary cycle the water falls only this far, so **everything below
 * this band stays under water permanently** and the ore in it is unreachable.
 * On a spring low the floor drops to 0 and the richest ground opens.
 *
 * `[TRAP]` NOT CHOSEN FROM THE HISTOGRAM. `terrain` reports what a mark at
 * band N withholds -- 51 of 117 veins at seed 1234, 92 of 135 at seed 7 -- and
 * that says what a mark DOES, never what it SHOULD BE. Reading the value off
 * the output it will be judged by is the look-derived trap.
 *
 * Falsifier, both directions and both observable: TOO HIGH and the colony
 * cannot reach ore at all, which is a deadlock arriving through
 * the tide instead of through fog; TOO LOW and it withholds nothing and the
 * site runs dry inside one cycle, which is the measured state this replaces.
 *
 * IT IS AUTHORED, ONE BAND FOR EVERY SITE. The tide is "a property of the SITE,
 * not of the world" -- so the variance across seeds is
 * the site's character rather than something to normalise away. A mark that
 * withholds 44% at one seed and 68% at another is the point. THE DEFERRED
 * COST: the overworld does not exist, so a player gets one site with no say in
 * it, and seed 7 is a harder game for reasons they can neither see nor act on.
 */
#define SITE_DEF_NEAP_FLOOR  3u     /* PLACEHOLDER */

/* `[WAS TIDE_SPRING_PERIOD.]`
 *
 * Falsifier: too long and a colony never sees a spring low, so the ore below
 * the neap floor may as well not exist; too short and every low is a spring
 * low and the floor does not vary at all.
 *
 * THIS COUNTS EXACT CYCLES. It used to divide `sweeps` by a
 * constant that matched no cycle the game played (springs measured every ~5
 * ordinary cycles against this constant's 4, spaced irregularly). The cycle
 * counter is now held by the tide itself, so a spring genuinely arrives every
 * `spring_period` cycles: the defect was dissolved by the cycle object, not
 * repaired by arithmetic.
 *
 * `[TRAP]` REALITY GIVES THE MECHANISM AND NOT THE NUMBER. Spring-neap is
 * about 14.8 days, roughly 28 tidal cycles. At this game's cycle that is some
 * 235,000 ticks against a colony living 3,289 -- **the mechanism transfers and
 * the ratio does not.** This game's time is compressed about seventyfold. Take
 * the mechanism from reality; the constants come from the game. */
#define SITE_DEF_SPRING      2u     /* PLACEHOLDER; TUNE: springs at 3000, 15000, 27000 */

/* THE REGIME ITSELF. Semidiurnal describes THIS site and was never
 * expressible as anything else: one high per cycle was structural in `tide.c`,
 * so the record had no way to say "diurnal" and neither did the code. */
#define SITE_DEF_TIDE_TYPE   ((uint8_t)SITE_TIDE_SEMIDIURNAL)

/* FRESH SOURCES, SUBSTRATE AND RARITY HAVE NO PRIOR HOME and are the honest
 * defaults for fields nothing yet reads: the site's fresh water and
 * its ground classes are out of scope here, so they
 * are stated rather than guessed at. The mix is the shipped island read off
 * its own resources -- mud and sand in the flats, some rock on the high
 * ground, no peat anywhere. */
#define SITE_DEF_FRESH       0u     /* PLACEHOLDER: out of scope here */
#define SITE_DEF_RARITY      ((uint8_t)SITE_RARITY_COMMON)
#define SITE_DEF_SUB_ROCK    1u
#define SITE_DEF_SUB_SAND    2u
#define SITE_DEF_SUB_MUD     3u
#define SITE_DEF_SUB_PEAT    0u

/* THE HAND-FIXED SEA. A resonant embayment: a hypertidal temperate
 * drowned valley, which is the archipelago this island's numbers came from.
 * Its index and site count are ONE, because the generator that makes more is
 * the overworld generator and claiming a fuller sea here would be a record of a world
 * nobody built. */
#define REGION_DEF_INDEX     0u
#define REGION_DEF_ORIGIN    ((uint8_t)REGION_ORIGIN_DROWNED_VALLEY)
#define REGION_DEF_SITE_N    1u

/* MIXED's LESSER CYCLE KEEPS THIS MUCH OF THE AMPLITUDE, as a percentage.
 *
 * THE INEQUALITY IS THE REGIME. A mixed coast's two daily tides differ in
 * BOTH marks -- the lesser cycle neither rises as high nor falls as low -- and
 * that is precisely what makes one of the day's two lows worth walking out on
 * and the other not (knowing "which low is the good one" becomes knowledge worth
 * having). Applying it to the high alone would make the regime a cosmetic
 * difference in how deep the water gets.
 *
 * SHRUNK TOWARD THE CYCLE'S MIDPOINT so the mean sea level does not move: the
 * same arrangement `tide_cycle_high` already uses for spring and neap, and for
 * the same reason -- integer bands, no computed mean to disagree about across
 * two architectures.
 *
 * PLACEHOLDER, and it is a TUNE. FALSIFIER, both ends: at 100 the regime is
 * indistinguishable from semidiurnal and the record lies about the site; low
 * enough that the lesser cycle's marks collapse onto each other and the site
 * has one tide a day with a pause, which is a diurnal site described wrongly.
 * The floor below is what stops the second case being a division by zero
 * rather than a visible nonsense.
 *
 * `[A COUPLING THE GENERATOR HAS TO BREAK, FILED HERE RATHER THAN DISCOVERED.]`
 * The inequality alternates on cycle parity and the spring rhythm counts
 * cycles, so at an EVEN `spring_period` every spring lands on the greater
 * cycle and every neap on the lesser -- the two rhythms lock and the site has
 * two kinds of tide instead of four. At an odd period they walk against each
 * other, which is what a mixed coast actually does. Nothing here can fix it:
 * the period is sampled, and this is the constraint the sampler has to know. */
#define MIXED_LESSER_PCT    60u  /* PLACEHOLDER, TUNE */

site_basin_region_t site_basin_region(const site_t *s)
{
    int r = (int)s->river;
    int w = (int)s->wave;
    int t = (int)s->tide;

    /* CORNERS FIRST. A dominant weight names the corner regardless of how the
     * other two split, which is what "river-dominated" means. */
    if (r >= BASIN_CORNER_CUT) { return SITE_BASIN_RIVER; }
    if (w >= BASIN_CORNER_CUT) { return SITE_BASIN_WAVE; }
    if (t >= BASIN_CORNER_CUT) { return SITE_BASIN_TIDE; }

    /* THEN EDGES: one forcing negligible leaves the other two contesting.
     * Named for the PAIR that remains, which is the record's naming. */
    if (t <= BASIN_EDGE_CUT) { return SITE_BASIN_RIVER_WAVE; }
    if (w <= BASIN_EDGE_CUT) { return SITE_BASIN_RIVER_TIDE; }
    if (r <= BASIN_EDGE_CUT) { return SITE_BASIN_WAVE_TIDE; }

    return SITE_BASIN_MIXED;
}

site_climate_region_t site_climate_region(const site_t *s)
{
    if ((int)s->precipitation <= CLIM_ARID_CUT) { return SITE_CLIMATE_ARID; }
    if ((int)s->temperature   <= CLIM_BOREAL_CUT) { return SITE_CLIMATE_BOREAL; }
    if ((int)s->temperature   >= CLIM_TROPICAL_CUT) { return SITE_CLIMATE_TROPICAL; }
    return SITE_CLIMATE_TEMPERATE;
}

site_relief_level_t site_relief_level(const site_t *s)
{
    if ((int)s->relief_m <= RELIEF_FLAT_MAX_M) { return SITE_RELIEF_FLAT; }
    if ((int)s->relief_m <= RELIEF_LOW_MAX_M)  { return SITE_RELIEF_LOW; }
    return SITE_RELIEF_HIGH;
}

/* THE INVERSE OF THE THREE LOOKUPS ABOVE. Every boundary here is the SAME
 * constant the lookup tested, which is the whole point: a sampler that carried
 * its own copy would drift from the classification and produce "flat" sites
 * the lookup calls low. */
void site_relief_span_m(site_relief_level_t lvl, uint16_t *lo, uint16_t *hi)
{
    switch (lvl) {
    case SITE_RELIEF_FLAT:
        *lo = (uint16_t)SITE_RELIEF_MIN_M;
        *hi = (uint16_t)RELIEF_FLAT_MAX_M;
        break;
    case SITE_RELIEF_LOW:
        *lo = (uint16_t)(RELIEF_FLAT_MAX_M + 1);
        *hi = (uint16_t)RELIEF_LOW_MAX_M;
        break;
    case SITE_RELIEF_HIGH:
    default:
        *lo = (uint16_t)(RELIEF_LOW_MAX_M + 1);
        *hi = (uint16_t)SITE_RELIEF_MAX_M;
        break;
    }
}

/* THE ARID STRIP IS RAIN, NOT HEAT, which is what `site_climate_region` tests
 * first: below the arid cut the site is arid whatever its temperature. So the
 * other three regions start one unit above that cut, and arid takes the whole
 * temperature axis below it. */
void site_climate_box(site_climate_region_t c, uint16_t *t_lo, uint16_t *t_hi,
                      uint16_t *p_lo, uint16_t *p_hi)
{
    *p_lo = (uint16_t)(CLIM_ARID_CUT + 1);
    *p_hi = (uint16_t)SITE_AXIS_MAX;
    switch (c) {
    case SITE_CLIMATE_BOREAL:
        *t_lo = 0u;
        *t_hi = (uint16_t)CLIM_BOREAL_CUT;
        break;
    case SITE_CLIMATE_TROPICAL:
        *t_lo = (uint16_t)CLIM_TROPICAL_CUT;
        *t_hi = (uint16_t)SITE_AXIS_MAX;
        break;
    case SITE_CLIMATE_ARID:
        *t_lo = 0u;
        *t_hi = (uint16_t)SITE_AXIS_MAX;
        *p_lo = 0u;
        *p_hi = (uint16_t)CLIM_ARID_CUT;
        break;
    case SITE_CLIMATE_TEMPERATE:
    default:
        *t_lo = (uint16_t)(CLIM_BOREAL_CUT + 1);
        *t_hi = (uint16_t)(CLIM_TROPICAL_CUT - 1);
        break;
    }
}

void site_basin_cuts(uint16_t *corner, uint16_t *edge)
{
    *corner = (uint16_t)BASIN_CORNER_CUT;
    *edge   = (uint16_t)BASIN_EDGE_CUT;
}

/* A TABLE RATHER THAN NESTED TERNARIES, for the reason `terrain.c` already
 * gives: the branches are the content and burying them makes them unreadable.
 * clang-tidy rejects the nesting too. */
static const char *const BASIN_NAMES[SITE_BASIN_COUNT] = {
    "river-dominated", "wave-dominated", "tide-dominated",
    "river-wave", "river-tide", "wave-tide", "mixed"
};
static const char *const CLIMATE_NAMES[SITE_CLIMATE_COUNT] = {
    "boreal", "temperate", "tropical", "arid"
};
static const char *const RELIEF_NAMES[SITE_RELIEF_COUNT] = {
    "flat", "low", "high"
};

const char *site_basin_name(site_basin_region_t r)
{
    return (r < SITE_BASIN_COUNT) ? BASIN_NAMES[r] : "?";
}

const char *site_climate_name(site_climate_region_t r)
{
    return (r < SITE_CLIMATE_COUNT) ? CLIMATE_NAMES[r] : "?";
}

const char *site_relief_name(site_relief_level_t r)
{
    return (r < SITE_RELIEF_COUNT) ? RELIEF_NAMES[r] : "?";
}

uint16_t site_rise_divisor(const site_t *s)
{
    int relief = (int)s->relief_m;
    int d;

    /* A zero relief would divide by zero, and a site with no vertical is not a
     * site. Clamped rather than asserted: this is generation, and a refusal
     * here would take the whole run down for a value the caller can only have
     * got from a constant. */
    if (relief < 1) { relief = 1; }

    d = RISE_REF / relief;
    if (d < RISE_MIN) { d = RISE_MIN; }
    if (d > RISE_MAX) { d = RISE_MAX; }
    return (uint16_t)d;
}

/* See site.h. Integer throughout -- floating point is refused by the
 * isolation trap because determinism here is tested byte-for-byte across two
 * architectures.
 *
 * CLAMPED AT 1 AT THE BOTTOM. A band worth zero height units would divide by
 * zero in `world_band`, and it is reachable: a site with enormous relief drives
 * the numerator below the denominator. Clamped rather than asserted, for the
 * reason `site_rise_divisor` already gives -- this is generation, and a refusal
 * would take the run down for a value the caller can only have got from a
 * constant. THE CLAMP IS ALSO THE FALSIFIER'S UPPER END: if it ever engages,
 * the site has more bands than the height field has distinct values, and the
 * quantisation has stopped meaning anything. */
uint16_t site_band_units(const site_t *s)
{
    int relief = (int)s->relief_m;
    int bands  = (int)s->tide_bands;
    int units;

    if (relief < 1) { relief = 1; }
    /* SAME CLAMP, SAME REASON, ONE FIELD FURTHER OUT. The band count was a
     * compile-time constant and could not be zero; now it is a record a
     * corrupt save or an unfinished sampler could hand over, and a zero here
     * divides. `site_check` refuses such a record at the boundary -- this is
     * the belt inside the braces, for the callers that never went through it
     * (the tests build sites by hand on purpose). */
    if (bands  < 1) { bands  = 1; }
    units = ((int)SITE_HEIGHT_SPAN_UNITS * (int)s->tide_range_m)
            / (relief * bands);
    if (units < 1) { units = 1; }
    return (uint16_t)units;
}

uint16_t site_band_count(const site_t *s)
{
    int n = ((int)SITE_HEIGHT_SPAN_UNITS / (int)site_band_units(s)) + 1;

    if (n < 1)                        { n = 1; }
    if (n > (int)SITE_BANDS_MAX)     { n = (int)SITE_BANDS_MAX; }
    return (uint16_t)n;
}

/* THE FLOOR, ASKED OF `site_band_count` ITSELF rather than solved for. The
 * relation is a pair of integer divisions with clamps in both of them, so an
 * algebraic inverse would be right for most inputs and quietly wrong at the
 * edges -- the class of defect this file keeps finding. A bounded walk up the
 * relief range asks the live function the live question. */
uint16_t site_relief_min_m(uint16_t range_m)
{
    site_t probe;
    int    m;

    (void)memset(&probe, 0, sizeof probe);
    probe.tide_bands   = (uint8_t)SITE_TIDE_BANDS_RULED;
    probe.tide_range_m = range_m;
    for (m = (int)SITE_RELIEF_MIN_M; m <= (int)SITE_RELIEF_MAX_M; ++m) {
        probe.relief_m = (uint16_t)m;
        if ((int)site_band_count(&probe)
            >= ((int)probe.tide_bands + (int)SITE_CAMP_DRY_BANDS)) {
            return (uint16_t)m;
        }
    }
    /* No relief this generator can produce clears it. The caller clamps to
     * its level's top, and the site does not hold a camp. */
    return (uint16_t)(SITE_RELIEF_MAX_M + 1u);
}

int site_holds_camp(const site_t *s)
{
    return ((int)site_band_count(s)
            >= ((int)s->tide_bands + (int)SITE_CAMP_DRY_BANDS)) ? 1 : 0;
}

/* THE CHANNEL DERIVATIONS. Every one is calibrated so the HAND-FIXED SITE
 * reproduces the constants it replaces exactly — 6 channels, incise 3, odds 24.
 * The default world's hash moved deliberately with the landform model, so it
 * is no longer evidence that nothing unintended changed.
 *
 * NO ARITHMETIC IS OFFERED AS A DERIVATION. These are shapes with the right
 * direction and the right value at one point; the slopes are chosen.
 * FALSIFIER, shared: a sweep across the ternary that produces maps a viewing
 * cannot tell apart, which would mean the slopes are too shallow; or channel
 * counts that saturate `TW_MAX_HEADS` across most of the ternary, which is the
 * saturation `TW_BRANCH_ODDS`' own comment records having hidden a whole
 * measurement inside. */
#define CHAN_BASE            4  /* PLACEHOLDER */
#define CHAN_RIVER_SPAN      8  /* PLACEHOLDER */
#define INCISE_BASE          5  /* PLACEHOLDER */
#define INCISE_TIDE_SPAN     4  /* PLACEHOLDER */
#define ODDS_BASE           32  /* PLACEHOLDER */
#define ODDS_RIVER_SPAN     32  /* PLACEHOLDER */

uint16_t site_channels(const site_t *s)
{
    int n = CHAN_BASE + (((int)s->river * CHAN_RIVER_SPAN) / SITE_TERNARY_TOTAL);

    if (n < 1) { n = 1; }
    return (uint16_t)n;
}

uint16_t site_incise(const site_t *s)
{
    int n = INCISE_BASE - (((int)s->tide * INCISE_TIDE_SPAN) / SITE_TERNARY_TOTAL);

    /* A zero would divide by zero in the bed calculation, and an incision rate
     * of zero is not a slower creek — it is no creek at all. */
    if (n < 1) { n = 1; }
    return (uint16_t)n;
}

uint16_t site_branch_odds(const site_t *s)
{
    int n = ODDS_BASE - (((int)s->river * ODDS_RIVER_SPAN) / SITE_TERNARY_TOTAL);

    /* THE ODDS ARE A RECIPROCAL — the branch probability is 1/odds — so 1
     * means every step branches. Floored at 2 so a river-dominated site is
     * heavily branched rather than degenerate. */
    if (n < 2) { n = 2; }
    return (uint16_t)n;
}

/* ---- the regime, read off the record ------------------------------------- */

uint32_t site_half_ticks(const site_t *s)
{
    return (uint32_t)s->cycle_ticks / 2u;
}

uint32_t site_band_step_ticks(const site_t *s)
{
    uint32_t amp = (uint32_t)s->tide_bands;

    if (amp < 1u) { amp = 1u; }
    return site_half_ticks(s) / amp;
}

int site_cycle_is_spring(const site_t *s, uint32_t cycle, uint32_t moon)
{
    uint32_t cyc = (uint32_t)s->cycle_ticks;
    uint32_t p   = moon % (uint32_t)WORLD_MOON_TICKS;
    uint32_t to_new;
    uint32_t to_full;

    (void)cycle;   /* the moon says which cycle springs; the number does not */
    if (cyc == 0u) { return 0; }
    if (cyc >= (uint32_t)WORLD_MOON_TICKS) { return 1; }
    /* Ticks from this cycle's start forward to each syzygy. Inside the cycle
     * means "less than a cycle away", which is exact and needs no window. */
    to_new  = ((uint32_t)WORLD_MOON_TICKS - p) % (uint32_t)WORLD_MOON_TICKS;
    to_full = (((uint32_t)WORLD_MOON_HALF + (uint32_t)WORLD_MOON_TICKS) - p)
              % (uint32_t)WORLD_MOON_TICKS;
    return ((to_new < cyc) || (to_full < cyc)) ? 1 : 0;
}

static uint8_t spring_period_for(uint16_t cycle_ticks);

uint8_t site_spring_period(const site_t *s)
{
    return spring_period_for(s->cycle_ticks);
}

/* THE LESSER CYCLE'S SHARE OF THE AMPLITUDE. 100 unless this is the narrow
 * half of a MIXED site's day. ODD CYCLES ARE THE LESSER ONES, so cycle 0 --
 * where every run starts and where the spring lands -- is the big one, and a
 * fixture's first tide is unchanged whatever regime the site carries. */
static uint32_t cycle_amp_pct(const site_t *s, uint32_t cycle)
{
    if (s->tide_type != (uint8_t)SITE_TIDE_MIXED) { return 100u; }
    return ((cycle & 1u) == 0u) ? 100u : (uint32_t)MIXED_LESSER_PCT;
}

/* The cycle's marks, before the inequality: spring/neap. */
static void cycle_marks(const site_t *s, uint32_t cycle, uint32_t moon,
                        uint32_t *low, uint32_t *high)
{
    if (site_cycle_is_spring(s, cycle, moon) != 0) {
        *low  = 0u;
        *high = (uint32_t)s->tide_bands;
    } else {
        *low  = (uint32_t)s->neap_floor_band;
        *high = (uint32_t)s->neap_high_band;
    }
}

/* Shrink a mark toward the cycle's midpoint by the inequality. Integer, and
 * the midpoint is the sum rather than the mean so no half-band is thrown away
 * before the multiply. */
static uint32_t shrink(uint32_t mark, uint32_t low, uint32_t high, uint32_t pct)
{
    uint32_t sum2 = low + high;   /* twice the midpoint */

    if (pct >= 100u) { return mark; }
    if ((mark * 2u) >= sum2) {
        return (sum2 + (((mark * 2u) - sum2) * pct) / 100u) / 2u;
    }
    return (sum2 - ((sum2 - (mark * 2u)) * pct) / 100u) / 2u;
}

uint8_t site_cycle_low(const site_t *s, uint32_t cycle, uint32_t moon)
{
    uint32_t low;
    uint32_t high;
    uint32_t pct = cycle_amp_pct(s, cycle);

    cycle_marks(s, cycle, moon, &low, &high);
    return (uint8_t)shrink(low, low, high, pct);
}

uint8_t site_cycle_high(const site_t *s, uint32_t cycle, uint32_t moon)
{
    uint32_t low;
    uint32_t high;
    uint32_t pct = cycle_amp_pct(s, cycle);
    uint32_t got;

    cycle_marks(s, cycle, moon, &low, &high);
    got = shrink(high, low, high, pct);
    /* AMPLITUDE IS A DIVISOR (`half_ticks / amplitude`), so a lesser cycle
     * that closed its marks onto each other would divide by zero mid-run --
     * the failure `tide.h`'s compile-time marks guard used to refuse before
     * the marks were data. Held one band apart here, which is a tide that
     * barely moves rather than a tide that faults. */
    if (got <= (uint32_t)site_cycle_low(s, cycle, moon)) {
        got = (uint32_t)site_cycle_low(s, cycle, moon) + 1u;
    }
    return (uint8_t)got;
}

uint32_t site_cycles_per_day(const site_t *s, uint32_t day_ticks)
{
    if (s->cycle_ticks == 0u) { return 0u; }
    /* ROUNDED: the lunar day is a little over the solar one, and the regime
     * this names is two tides a day, not one and a bit. */
    return (day_ticks + ((uint32_t)s->cycle_ticks / 2u)) / (uint32_t)s->cycle_ticks;
}

/* ---- hydroperiod --------------------------------------------------------- */

site_hydro_zone_t site_hydro_zone(const site_t *s, uint16_t band)
{
    if (band <  (uint16_t)s->neap_floor_band) { return SITE_HYDRO_PERMANENT; }
    if (band <  (uint16_t)s->neap_high_band)  { return SITE_HYDRO_COVERED; }
    if (band <  (uint16_t)s->tide_bands)      { return SITE_HYDRO_OCCASIONAL; }
    return SITE_HYDRO_DRY;
}

void site_hydro_span(const site_t *s, site_hydro_zone_t z,
                     uint16_t *lo, uint16_t *hi)
{
    uint16_t top = (uint16_t)(site_band_count(s) - 1u);

    switch (z) {
    case SITE_HYDRO_PERMANENT:
        *lo = 0u;
        *hi = (uint16_t)(s->neap_floor_band - 1u);
        break;
    case SITE_HYDRO_COVERED:
        *lo = (uint16_t)s->neap_floor_band;
        *hi = (uint16_t)(s->neap_high_band - 1u);
        break;
    case SITE_HYDRO_OCCASIONAL:
        *lo = (uint16_t)s->neap_high_band;
        *hi = (uint16_t)(s->tide_bands - 1u);
        break;
    case SITE_HYDRO_DRY:
    default:
        *lo = (uint16_t)s->tide_bands;
        *hi = top;
        break;
    }
}

/* ---- substrate ----------------------------------------------------------- */

uint8_t site_substrate_share(const site_t *s, site_substrate_t which)
{
    unsigned shift;

    if ((unsigned)which >= (unsigned)SITE_SUB_COUNT) { return 0u; }
    shift = (unsigned)which * 2u;
    return (uint8_t)(((unsigned)s->substrate_mix >> shift)
                     & (unsigned)SITE_SUB_SHARE_MAX);
}

uint8_t site_substrate_pack(uint8_t rock, uint8_t sand, uint8_t mud, uint8_t peat)
{
    unsigned m = (unsigned)rock & (unsigned)SITE_SUB_SHARE_MAX;

    m |= ((unsigned)sand & (unsigned)SITE_SUB_SHARE_MAX) << 2;
    m |= ((unsigned)mud  & (unsigned)SITE_SUB_SHARE_MAX) << 4;
    m |= ((unsigned)peat & (unsigned)SITE_SUB_SHARE_MAX) << 6;
    return (uint8_t)m;
}

/* ---- the physical predicate ---------------------------------------------- */

/* THE MARKS, SPLIT OUT FOR THE COMPLEXITY LIMIT and because they are one
 * thought: the three inequalities `tide.h`'s `tw_tide_marks_check` refused the
 * BUILD over, now checked where the values arrive instead. */
static site_check_t check_marks(const site_t *s)
{
    if (s->tide_bands != (uint8_t)SITE_TIDE_BANDS_RULED) { return SITE_BAD_MARKS; }
    if (s->neap_floor_band == 0u)                        { return SITE_BAD_MARKS; }
    if (s->neap_high_band <= s->neap_floor_band)         { return SITE_BAD_MARKS; }
    if (s->tide_bands <= s->neap_high_band)              { return SITE_BAD_MARKS; }
    return SITE_OK;
}

static site_check_t check_kind(const site_t *s)
{
    if (s->tide_type >= (uint8_t)SITE_TIDE_TYPE_COUNT) { return SITE_BAD_KIND; }
    if (s->rarity    >= (uint8_t)SITE_RARITY_COUNT)    { return SITE_BAD_KIND; }
    if (s->fresh_sources > (uint8_t)SITE_FRESH_MAX)    { return SITE_BAD_KIND; }
    if (((unsigned)s->content & ~(unsigned)SITE_CONTENT_ALL) != 0u) {
        return SITE_BAD_KIND;
    }
    /* A kelp shelf only on the cells that carry one; the origin half of
     * the rule is the sea's and cannot be checked from here. */
    if (site_kelp_shelf(s) &&
        ((site_relief_level(s) != SITE_RELIEF_HIGH) ||
         ((site_basin_region(s) != SITE_BASIN_WAVE) &&
          (site_basin_region(s) != SITE_BASIN_MIXED)))) {
        return SITE_BAD_KIND;
    }
    if ((s->ambient_db < (uint8_t)SITE_AMBIENT_MIN_DB) ||
        (s->ambient_db > (uint8_t)SITE_AMBIENT_MAX_DB)) { return SITE_BAD_KIND; }
    return SITE_OK;
}

site_check_t site_check(const site_t *s)
{
    site_check_t r;

    if (((int)s->river + (int)s->wave + (int)s->tide) != SITE_TERNARY_TOTAL) {
        return SITE_BAD_TERNARY;
    }
    if (((int)s->temperature > SITE_AXIS_MAX) ||
        ((int)s->precipitation > SITE_AXIS_MAX)) {
        return SITE_BAD_CLIMATE;
    }
    if ((s->tide_range_m < 1u) ||
        (s->tide_range_m > (uint16_t)SITE_TIDE_RANGE_MAX_M)) {
        return SITE_BAD_RANGE;
    }
    if ((s->relief_m < (uint16_t)SITE_RELIEF_MIN_M) ||
        (s->relief_m > (uint16_t)SITE_RELIEF_MAX_M)) {
        return SITE_BAD_RELIEF;
    }
    /* THE PREDICATE THIS WHOLE CHECK EXISTS FOR:
     * relief at or below the tidal range means the water covers everything
     * and there is no site. Strictly greater -- equal is a site whose highest
     * ground is exactly the spring high, which the tide reaches. */
    if (s->relief_m <= s->tide_range_m) { return SITE_BAD_RELIEF; }
    if ((s->cycle_ticks < (uint16_t)SITE_CYCLE_TICKS_MIN) ||
        (s->cycle_ticks > (uint16_t)SITE_CYCLE_TICKS_MAX) ||
        ((s->cycle_ticks % 2u) != 0u)) {
        return SITE_BAD_CYCLE;
    }
    if ((s->spring_period < (uint8_t)SITE_SPRING_PERIOD_MIN) ||
        (s->spring_period > (uint8_t)SITE_SPRING_PERIOD_MAX)) {
        return SITE_BAD_CYCLE;
    }
    /* AND IT MUST BE THE ONE THE MOON IMPLIES. A stored period that
     * disagrees with the world's month would be a site claiming its own moon
     * -- the thing this validator exists to refuse now that the rhythm is
     * derived. The compile-time marks guard became a runtime validator for
     * exactly this reason (tide.h); this is the second. */
    if (s->spring_period != spring_period_for(s->cycle_ticks)) {
        return SITE_BAD_CYCLE;
    }
    r = check_marks(s);
    if (r != SITE_OK) { return r; }
    return check_kind(s);
}

static const char *const CHECK_NAMES[SITE_CHECK_COUNT] = {
    "ok", "ternary weights do not sum", "climate axis out of range",
    "relief out of range or not above the tidal range",
    "tidal range out of range", "tide marks out of order",
    "cycle length or spring period out of range",
    "tide type, rarity, fresh count or cell content out of range"
};

const char *site_check_name(site_check_t r)
{
    return (r < SITE_CHECK_COUNT) ? CHECK_NAMES[r] : "?";
}

/* THE BORE'S THREE CONDITIONS, each taken from the literature and none of them
 * chosen here: "a large tidal range (typically more than 6 metres)", a tide
 * "funneled into a shallow, narrowing river", and a river for it to run up.
 * The first is the range; the second and third are what a tide-dominated or
 * river-tide basin IS -- estuarine geometry -- plus enough of a
 * channel network to funnel.
 *
 * FALSIFIER: a sweep of generated worlds in which no site qualifies, which
 * would mean the conditions cannot co-occur under the sampler and the rule
 * guards nothing; or one in which most do, which would make a bore ordinary
 * when the literature calls it a handful of coasts on Earth. */
#define BORE_RANGE_MIN_M  6u   /* "typically more than 6 metres" */
#define BORE_CHANNELS_MIN 6u   /* PLACEHOLDER: a river network, not one gully */

int site_has_bore(const site_t *s)
{
    site_basin_region_t b = site_basin_region(s);

    if (s->tide_range_m <= (uint16_t)BORE_RANGE_MIN_M)       { return 0; }
    if ((b != SITE_BASIN_TIDE) && (b != SITE_BASIN_RIVER_TIDE)) { return 0; }
    if (site_channels(s) < (uint16_t)BORE_CHANNELS_MIN)      { return 0; }
    return 1;
}

/* `site_resources` was deleted: it derived the chart's resource line from the
 * SUBSTRATE MIX, the climate and the fresh water, which made the chart a
 * second description of the island and not a reading of it. At the shipped
 * island the two agreed; over 2,000 generated islands they disagree
 * constantly, and the disagreement runs the dangerous way -- an island the
 * chart calls WOOD-less grows 300 trees, and one it calls clay-bearing may
 * have thirteen tiles of flats. A player choosing a landing off that line is
 * choosing off a guess.
 *
 * WHAT REPLACES IT IS `worldgen_resources` AND `worldgen_yield`, in the
 * generator, because the generator is the only thing that knows what it places.
 * They are keyed to ITS zones -- the covered band span for clay, the occasional
 * span for reed, the prop window for timber, the rock line for stone -- and
 * their agreement with what is actually built is asserted by
 * `tests/test_overworld.c` over generated islands rather than assumed.
 *
 * WHEN WORLDGEN READS THE SUBSTRATE, that is where the substrate goes back in. */

/* ---- the region ---------------------------------------------------------- */

/* The classification is in METRES and the cuts are the field's own: micro
 * below 2, meso 2-4, macro above 4, hypertidal above 6. Inclusive at the top
 * of meso because the source says "2-4 m" of meso and "greater than 4" of
 * macro. */
region_tide_class_t region_tide_class(const region_t *r)
{
    if (r->tide_range_m <  2u) { return REGION_TIDE_MICRO; }
    if (r->tide_range_m <= 4u) { return REGION_TIDE_MESO; }
    if (r->tide_range_m <= 6u) { return REGION_TIDE_MACRO; }
    return REGION_TIDE_HYPER;
}

static const char *const TIDE_CLASS_NAMES[REGION_TIDE_CLASS_COUNT] = {
    "micro-tidal", "meso-tidal", "macro-tidal", "hypertidal"
};
static const char *const ORIGIN_NAMES[REGION_ORIGIN_COUNT] = {
    "volcanic", "coral", "glacial", "drowned valley", "continental fragment"
};

const char *region_tide_class_name(region_tide_class_t c)
{
    return (c < REGION_TIDE_CLASS_COUNT) ? TIDE_CLASS_NAMES[c] : "?";
}

const char *region_origin_name(region_origin_t o)
{
    return (o < REGION_ORIGIN_COUNT) ? ORIGIN_NAMES[o] : "?";
}

/* THE SEA IS CHECKED THROUGH THE SITE IT WOULD MAKE, not by a second copy of
 * the same inequalities. Every regime bound a region carries is a bound on the
 * sites drawn from it, so building the unjittered site and asking `site_check`
 * is the whole check -- and the two cannot drift, which is what a second list
 * of `if`s would guarantee. */
site_check_t region_check(const region_t *r)
{
    site_t s;

    if (r->climate >= (uint8_t)SITE_CLIMATE_COUNT)  { return SITE_BAD_CLIMATE; }
    if (r->origin  >= (uint8_t)REGION_ORIGIN_COUNT) { return SITE_BAD_KIND; }
    site_from_region(r, &s);
    return site_check(&s);
}

/* CYCLES BETWEEN SPRINGS, FROM A CYCLE LENGTH ALONE. The struct
 * form takes a whole site; a record being FILLED does not have one yet, so
 * the arithmetic lives here and `site_spring_period` calls it. */
static uint8_t spring_period_for(uint16_t cycle_ticks)
{
    uint32_t n;

    if (cycle_ticks == 0u) { return 1u; }
    /* ROUNDED UP, because the month does not divide the cycle and the gaps
     * between springs therefore alternate -- three cycles then four at the
     * shipped site. `tide_ticks_to_cover` looks `spring_period + 1` cycles
     * ahead to be sure of seeing a spring, so this has to be the LONGEST gap
     * and not the average one. */
    n = ((uint32_t)WORLD_MOON_HALF + (uint32_t)cycle_ticks - 1u)
        / (uint32_t)cycle_ticks;
    if (n < 1u)   { n = 1u; }
    if (n > 255u) { n = 255u; }
    return (uint8_t)n;
}

void region_default(region_t *out)
{
    out->seed          = 0u;
    out->index         = (uint16_t)REGION_DEF_INDEX;
    out->tide_range_m  = (uint16_t)SITE_DEF_TIDE_RANGE_M;
    out->cycle_ticks   = (uint16_t)SITE_DEF_CYCLE_TICKS;
    out->tide_type     = (uint8_t)SITE_DEF_TIDE_TYPE;
    /* DERIVED, NOT AUTHORED. The spring rhythm is the world's moon
     * measured in this sea's cycles; `SITE_DEF_SPRING` is retired as a value
     * and kept only as the note explaining what the number used to be. */
    out->spring_period = spring_period_for(out->cycle_ticks);
    out->climate       = (uint8_t)SITE_CLIMATE_TEMPERATE;
    out->origin        = (uint8_t)REGION_DEF_ORIGIN;
    out->site_n        = (uint8_t)REGION_DEF_SITE_N;
    out->reserved      = 0u;
}

/* THE SEA'S REGIME, DROPPED INTO A SITE, AND NOTHING ELSE. Everything a site
 * has that a sea does not -- the ternary, the relief, the substrate -- is the
 * caller's to fill; this writes the defaults so the record is never partly
 * uninitialised, which is the arena problem `world_init`'s memsets exist for,
 * arriving through a struct instead of an array. */
void site_from_region(const region_t *r, site_t *out)
{
    out->seed            = r->seed;
    out->index           = 0u;
    out->river           = (uint16_t)SITE_DEF_RIVER;
    out->wave            = (uint16_t)SITE_DEF_WAVE;
    out->tide            = (uint16_t)SITE_DEF_TIDE;
    out->temperature     = (uint16_t)SITE_DEF_TEMP;
    out->precipitation   = (uint16_t)SITE_DEF_PRECIP;
    out->relief_m        = (uint16_t)SITE_DEF_RELIEF_M;
    out->tide_range_m    = r->tide_range_m;
    out->cycle_ticks     = r->cycle_ticks;
    out->tide_type       = r->tide_type;
    out->spring_period   = spring_period_for(out->cycle_ticks);
    out->neap_floor_band = (uint8_t)SITE_DEF_NEAP_FLOOR;
    out->neap_high_band  = (uint8_t)SITE_DEF_NEAP_HIGH;
    out->tide_bands      = (uint8_t)SITE_TIDE_BANDS_RULED;
    out->fresh_sources   = (uint8_t)SITE_DEF_FRESH;
    out->substrate_mix   = site_substrate_pack((uint8_t)SITE_DEF_SUB_ROCK,
                                               (uint8_t)SITE_DEF_SUB_SAND,
                                               (uint8_t)SITE_DEF_SUB_MUD,
                                               (uint8_t)SITE_DEF_SUB_PEAT);
    out->rarity          = (uint8_t)SITE_DEF_RARITY;
    out->ambient_db      = (uint8_t)SITE_DEF_AMBIENT_DB;
    out->content         = 0u;
}

void site_default(site_t *out)
{
    region_t sea;

    /* THROUGH THE REGION, so the shipped island's tide and the shipped sea's
     * tide are one number rather than two that agree today. The point
     * is that range and regime belong to a sea; a default site that authored
     * its own would contradict the scope it is meant to demonstrate. */
    region_default(&sea);
    site_from_region(&sea, out);
}

/* ---- earshot ------------------------------------------------------------- */

/* floor(10^((88 - 0.5 - G - L) / 20) / 2) for L = 6..99 dB(A), G the
 * ground's loss (4.8 soft, 0 hard); site.h has the derivation. Tiles. L is
 * what the shout must beat after the day's surf and wind, so it runs past
 * the record's 25..80 by the rough surf and the wind at each end. Every 6 dB
 * halves it and every 20 dB divides it by ten, which tests/test_site.c holds
 * it to. */
#define EARSHOT_DB_LO  6
#define EARSHOT_DB_HI 99
static const uint16_t EARSHOT_TILES[SITE_GROUND_COUNT]
                                   [EARSHOT_DB_HI - EARSHOT_DB_LO + 1] = {
    {   /* soft: 5.3 dB on the way */
        3419, 3047, 2716, 2420, 2157, 1922, 1713, 1527,
        1361, 1213, 1081,  963,  858,  765,  682,  608,
         541,  483,  430,  383,  341,  304,  271,  242,
         215,  192,  171,  152,  136,  121,  108,   96,
          85,   76,   68,   60,   54,   48,   43,   38,
          34,   30,   27,   24,   21,   19,   17,   15,
          13,   12,   10,    9,    8,    7,    6,    6,
           5,    4,    4,    3,    3,    3,    2,    2,
           2,    1,    1,    1,    1,    1,    1,    0,
           0,    0,    0,    0,    0,    0,    0,    0,
           0,    0,    0,    0,    0,    0,    0,    0,
           0,    0,    0,    0,    0,    0,
    },
    {   /* hard: the air's 0.5 only */
        5942, 5296, 4720, 4206, 3749, 3341, 2978, 2654,
        2365, 2108, 1879, 1674, 1492, 1330, 1185, 1056,
         941,  839,  748,  666,  594,  529,  472,  420,
         374,  334,  297,  265,  236,  210,  187,  167,
         149,  133,  118,  105,   94,   83,   74,   66,
          59,   52,   47,   42,   37,   33,   29,   26,
          23,   21,   18,   16,   14,   13,   11,   10,
           9,    8,    7,    6,    5,    5,    4,    4,
           3,    3,    2,    2,    2,    2,    1,    1,
           1,    1,    1,    1,    0,    0,    0,    0,
           0,    0,    0,    0,    0,    0,    0,    0,
           0,    0,    0,    0,    0,    0,
    },
};

site_ground_t site_ground(const site_t *s)
{
    /* One setting per site: a site of tidal flats (fines outweigh rock and
     * peat) is packed, water-saturated sand and mud, which is acoustically
     * hard. The kelp shelf's rock is hard too. */
    unsigned fines = (unsigned)(site_substrate_share(s, SITE_SUB_SAND) +
                     site_substrate_share(s, SITE_SUB_MUD));
    unsigned firm  = (unsigned)(site_substrate_share(s, SITE_SUB_ROCK) +
                     site_substrate_share(s, SITE_SUB_PEAT));

    if (site_kelp_shelf(s) || (fines > firm)) { return SITE_GROUND_HARD; }
    return SITE_GROUND_SOFT;
}

static int earshot_at(const site_t *s, int level)
{
    if (level < EARSHOT_DB_LO) { level = EARSHOT_DB_LO; }
    if (level > EARSHOT_DB_HI) { level = EARSHOT_DB_HI; }
    return (int)EARSHOT_TILES[site_ground(s)][level - EARSHOT_DB_LO];
}

static int record_ambient(const site_t *s)
{
    unsigned a = (unsigned)s->ambient_db;

    if (a < SITE_AMBIENT_MIN_DB) { a = SITE_AMBIENT_MIN_DB; }
    if (a > SITE_AMBIENT_MAX_DB) { a = SITE_AMBIENT_MAX_DB; }
    return (int)a;
}

int site_earshot(const site_t *s)
{
    return earshot_at(s, record_ambient(s));
}

/* ---- the day's weather ---------------------------------------------------- */

/* One integer scramble of the site's seed per use, each with its own constant:
 * nothing is drawn from the overworld's stream, so no world moves. */
static uint32_t seed_mix(uint32_t h)
{
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

unsigned site_wind_dir(const site_t *s)
{
    return (unsigned)(seed_mix(s->seed ^ 0x57A11ED5u) % SITE_WIND_DIRS);
}

uint32_t site_tide_start_phase(const site_t *s)
{
    if ((s->seed == 0u) || (s->cycle_ticks == 0u)) { return 0u; }
    return seed_mix(s->seed ^ 0x71DE5EEDu) % (uint32_t)s->cycle_ticks;
}

void site_wind_vec(unsigned dir, int *dx, int *dy)
{
    static const int8_t X[SITE_WIND_DIRS] = {  0,  1, 1, 1, 0, -1, -1, -1 };
    static const int8_t Y[SITE_WIND_DIRS] = { -1, -1, 0, 1, 1,  1,  0, -1 };

    *dx = (int)X[dir % SITE_WIND_DIRS];
    *dy = (int)Y[dir % SITE_WIND_DIRS];
}

int site_day_ambient(const site_t *s, site_day_t day)
{
    int a = record_ambient(s);

    if (day == SITE_DAY_WINDY) { return a + SITE_SURF_ROUGH_DB; }
    if (day == SITE_DAY_CALM)  { return a - SITE_SURF_CALM_DB; }
    return a;
}

int site_earshot_day(const site_t *s, site_day_t day)
{
    return earshot_at(s, site_day_ambient(s, day));
}

/* Within 45 degrees of the wind's line: the angle to it has cos^2 >= 1/2,
 * which integers can ask exactly. +1 downwind, -1 upwind, 0 across. */
static int wind_side(const site_t *s, int dx, int dy)
{
    int     wx;
    int     wy;
    int32_t dot;
    int32_t ww;
    int32_t dd;

    site_wind_vec(site_wind_dir(s), &wx, &wy);
    dot = (int32_t)((wx * dx) + (wy * dy));
    ww  = (int32_t)((wx * wx) + (wy * wy));
    dd  = (int32_t)((dx * dx) + (dy * dy));
    if ((dot == 0) || ((2 * dot * dot) < (ww * dd))) { return 0; }
    return (dot > 0) ? 1 : -1;
}

int site_earshot_toward(const site_t *s, site_day_t day, int dx, int dy)
{
    int level = site_day_ambient(s, day);

    if (day == SITE_DAY_WINDY) { level -= wind_side(s, dx, dy) * SITE_WIND_DB; }
    return earshot_at(s, level);
}

const char *site_day_name(site_day_t day)
{
    switch (day) {
    case SITE_DAY_WINDY: return "windy";
    case SITE_DAY_CALM:  return "calm";
    default:             return "ordinary";
    }
}

/* ---- serialisation ------------------------------------------------------- */

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((unsigned)v >> 8);
}

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

static void put32b(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t get32b(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* THE LAYOUT, AND IT IS THE RECORD'S OWN ORDER. Reading the struct beside this
 * function is how a successor checks it; an order chosen for packing would
 * make that reading useless. */
void site_store(const site_t *s, uint8_t *out)
{
    put32b(&out[0],  s->seed);
    put16(&out[4],   s->index);
    put16(&out[6],   s->river);
    put16(&out[8],   s->wave);
    put16(&out[10],  s->tide);
    put16(&out[12],  s->temperature);
    put16(&out[14],  s->precipitation);
    put16(&out[16],  s->relief_m);
    put16(&out[18],  s->tide_range_m);
    put16(&out[20],  s->cycle_ticks);
    out[22] = s->tide_type;
    out[23] = s->spring_period;
    out[24] = s->neap_floor_band;
    out[25] = s->neap_high_band;
    out[26] = s->tide_bands;
    out[27] = s->fresh_sources;
    out[28] = s->substrate_mix;
    out[29] = s->rarity;
    out[30] = s->ambient_db;
    out[31] = s->content;
}

static uint8_t spring_period_for(uint16_t cycle_ticks);

int site_load(site_t *s, const uint8_t *in)
{
    site_t got;

    got.seed            = get32b(&in[0]);
    got.index           = get16(&in[4]);
    got.river           = get16(&in[6]);
    got.wave            = get16(&in[8]);
    got.tide            = get16(&in[10]);
    got.temperature     = get16(&in[12]);
    got.precipitation   = get16(&in[14]);
    got.relief_m        = get16(&in[16]);
    got.tide_range_m    = get16(&in[18]);
    got.cycle_ticks     = get16(&in[20]);
    got.tide_type       = in[22];
    got.spring_period   = in[23];
    got.neap_floor_band = in[24];
    got.neap_high_band  = in[25];
    got.tide_bands      = in[26];
    got.fresh_sources   = in[27];
    got.substrate_mix   = in[28];
    got.rarity          = in[29];
    got.ambient_db      = in[30];
    got.content         = in[31];
    /* A RECORD WRITTEN BEFORE THE AMBIENT HAS ZERO HERE, and every
     * such site heard at this coast's earshot, so that is what it implies. */
    if (got.ambient_db == 0u) { got.ambient_db = (uint8_t)SITE_DEF_AMBIENT_DB; }
    /* THE SPRING PERIOD IS RE-DERIVED RATHER THAN TRUSTED. It used to
     * be a drawn site property and is now the world's moon seen through this
     * site's cycle, so every file written before that carries a stale value
     * that `site_check` would refuse. Re-deriving here is also the right rule
     * for files written AFTER it: a field whose value is a function of another
     * field in the same record has one true source, and reading it off disk is
     * a second one. `site_check`'s equality test still guards a site BUILT in
     * memory, which is where a wrong one could still come from. */
    got.spring_period   = spring_period_for(got.cycle_ticks);
    /* NOTHING IS WRITTEN UNTIL THE WHOLE RECORD PASSES, which is
     * `world_set_site`'s rule arriving at the file: a half-installed site over
     * a good one is a world nobody generated. */
    if (site_check(&got) != SITE_OK) { return 0; }
    *s = got;
    return 1;
}

void region_store(const region_t *r, uint8_t *out)
{
    put32b(&out[0], r->seed);
    put16(&out[4],  r->index);
    put16(&out[6],  r->tide_range_m);
    put16(&out[8],  r->cycle_ticks);
    out[10] = r->tide_type;
    out[11] = r->spring_period;
    out[12] = r->climate;
    out[13] = r->origin;
    out[14] = r->site_n;
    out[15] = r->reserved;
}

int region_load(region_t *r, const uint8_t *in)
{
    region_t got;

    got.seed          = get32b(&in[0]);
    got.index         = get16(&in[4]);
    got.tide_range_m  = get16(&in[6]);
    got.cycle_ticks   = get16(&in[8]);
    got.tide_type     = in[10];
    got.spring_period = in[11];
    got.climate       = in[12];
    got.origin        = in[13];
    got.site_n        = in[14];
    got.reserved      = in[15];
    got.spring_period = spring_period_for(got.cycle_ticks);  /* as above */
    if (region_check(&got) != SITE_OK) { return 0; }
    *r = got;
    return 1;
}
