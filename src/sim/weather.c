/* THE YEAR, ITS SEASONS, AND THE DAY'S WEATHER: windy, calm or ordinary, and
 * what it does to hearing.
 *
 * Three layers. The year is the WORLD's clock (28 days); what a season
 * does is the SITE's, read off its climate region; the day's roll is the
 * RUN's, a hash of the seed and the day. The prevailing wind and the surf it
 * raises are the site's (site.h), and the physics of the shout is the
 * world's. Only the year's origin is saved (sim_t.year_day0); the day and the
 * seed rebuild the rest. */

#include "sim.h"
#include "site.h"

/* WHAT EACH CLIMATE MAKES OF EACH QUARTER, as the odds of the day's roll, per
 * mille. The SHAPES follow published climatology, documented:
 * cold coasts storm from the turn through the dark (extratropical surges
 * come mostly in winter, Wikipedia: Storm surge); tropical storms peak late
 * in the wet (Wikipedia: Tropical cyclone); a tropical year is a wet half and
 * a dry half (Wikipedia: Monsoon); the source names no windy season for an
 * arid coast, so it stays flat. THE NUMBERS ARE CHOSEN (TUNE): each row
 * averages to SIM_WX_WINDY/CALM_PER_MILLE over the year, so the old table is
 * every climate's mean and only the spread is new.
 * FALSIFIER: a cold coast whose dark season plays no rougher than its high
 * one, or a tropical one whose wet reads like its dry.
 * LATER COLUMNS: storm, rain and snow slot in beside windy and calm, and
 * WX_LOOK has a row per kind of day waiting for them. A storm column
 * is zero in a climate's landing season by rule, not by tuning. */
typedef struct {
    uint16_t windy;
    uint16_t calm;
} season_odds_t;

static const season_odds_t SEASON_ODDS[SITE_CLIMATE_COUNT][SIM_SEASON_COUNT] = {
    /*                 thaw        high        turn        dark   */
    /* BOREAL    */ { { 250, 250 }, { 150, 350 }, { 250, 200 }, { 350, 200 } },  /* TUNE */
    /* TEMPERATE */ { { 250, 250 }, { 150, 350 }, { 300, 200 }, { 300, 200 } },  /* TUNE */
    /* TROPICAL  */ { { 200, 300 }, { 250, 250 }, { 350, 150 }, { 200, 300 } },  /* TUNE */
    /* ARID      */ { { 250, 250 }, { 250, 250 }, { 250, 250 }, { 250, 250 } },  /* TUNE */
};

/* STORM DAYS: A SECOND FACT ABOUT THE DAY, NOT A NEW WEATHER KIND. The kind
 * follows the SITE's climate (a gale on the cold coasts, a cyclone on the
 * tropical and arid ones: no climate is exempt); which quarters can storm is the
 * site's too; the day's draw is the RUN's. The draw is its own hash, so the
 * windy/calm roll above is exactly what it was. Per mille a day, CHOSEN:
 * the sources give the season and the shape, not a daily rate. Cold coasts
 * storm from the turn through the dark (about 0.8 a year); a tropical
 * year storms in the wet, peaking at the turn (about 0.8 a year); an arid
 * coast sees a rare cyclone, about one in three years, which is the rate
 * recorded for a desert coast. The
 * quarter a run lands in is zero by rule in storm_odds(), not by this table.
 * FALSIFIER: a cold coast's dark that never storms in several years, or one
 * that storms every other day. */
static const uint16_t STORM_PER_MILLE[SITE_CLIMATE_COUNT][SIM_SEASON_COUNT] = {
    /*                 thaw  high  turn  dark */
    /* BOREAL    */ {    0,    0,   60,   60 },  /* TUNE: CHOSEN */
    /* TEMPERATE */ {    0,    0,   60,   60 },  /* TUNE: CHOSEN */
    /* TROPICAL  */ {    0,   40,   80,    0 },  /* TUNE: CHOSEN */
    /* ARID      */ {   20,   20,    0,    0 },  /* TUNE: one cyclone in three years */
};

static const sim_storm_t STORM_KIND[SITE_CLIMATE_COUNT] = {
    SIM_STORM_GALE,      /* BOREAL */
    SIM_STORM_GALE,      /* TEMPERATE */
    SIM_STORM_CYCLONE,   /* TROPICAL */
    SIM_STORM_CYCLONE,   /* ARID */
};

/* THE MILDEST SEASON PER CLIMATE, from the same reference table: the
 * cold coasts' long-day food season; the tropical dry quarter that another
 * dry one follows, so a first colony has two before the wet; the arid
 * cooling, between the hottest days and the cold nights. */
static const uint8_t MILDEST[SITE_CLIMATE_COUNT] = {
    (uint8_t)SIM_SEASON_HIGH,   /* BOREAL */
    (uint8_t)SIM_SEASON_HIGH,   /* TEMPERATE */
    (uint8_t)SIM_SEASON_DARK,   /* TROPICAL */
    (uint8_t)SIM_SEASON_TURN,   /* ARID */
};

/* HOW FAR THE YEAR SWINGS EACH CLIMATE: the site's temperature is its
 * yearly average, and the season moves it by half the annual range -- the
 * warmest month's mean minus the coldest's -- in whole degrees C:
 *   BOREAL 24: Anchorage, a maritime subarctic coast, January -8.4, July 15.3
 *     (Wikipedia: Anchorage, Alaska).
 *   TEMPERATE 12: oceanic climates vary "between 10-15 C" in the year
 *     (Wikipedia: Oceanic climate); 12 is CHOSEN inside that band.
 *   TROPICAL 4: a monsoon climate's range is "about 3.6 C" (Wikipedia:
 *     Tropical climate), rounded.
 *   ARID 7: Lima, a coastal desert, monthly means 19-26 (Wikipedia: Desert
 *     climate). One example, not a band.
 * FALSIFIER: a cold coast whose dark reads no harder than its high, or a
 * tropical one where the year is felt at all. */
static const uint8_t YEAR_RANGE_C[SITE_CLIMATE_COUNT] = {
    24u,   /* BOREAL */
    12u,   /* TEMPERATE: TUNE within the documented band */
    4u,    /* TROPICAL */
    7u,    /* ARID */
};

/* THE YEAR'S SHAPE: a cosine in per mille, peaking in the middle of the high
 * quarter and bottoming in the middle of the dark, so thaw and turn sit near
 * the average. Built on half-day centres, so each day and the one fourteen on
 * are exact opposites and the year sums to zero: the site's value IS the
 * year's mean felt temperature, not merely near it. */
static const int16_t YEAR_COS_PM[SIM_YEAR_DAYS] = {
    -707, -532, -330, -112,  112,  330,  532,          /* thaw */
     707,  847,  944,  994,  994,  944,  847,          /* high */
     707,  532,  330,  112, -112, -330, -532,          /* turn */
    -707, -847, -944, -994, -994, -944, -847,          /* dark */
};

static const char *const SEASON_NAMES[SIM_SEASON_COUNT] = {
    "thaw", "high", "turn", "dark"
};

static uint32_t mix(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

uint32_t sim_year_day(const sim_t *sim)
{
    return ((uint32_t)sim->year_day0 + (sim->tick / SIM_DAY_TICKS)) % SIM_YEAR_DAYS;
}

sim_season_t sim_season(const sim_t *sim)
{
    return (sim_season_t)(sim_year_day(sim) / SIM_SEASON_DAYS);
}

sim_season_t sim_season_mildest(site_climate_region_t c)
{
    if ((unsigned)c >= (unsigned)SITE_CLIMATE_COUNT) { c = SITE_CLIMATE_TEMPERATE; }
    return (sim_season_t)MILDEST[c];
}

uint8_t sim_season_landing_day(const site_t *s)
{
    return (uint8_t)((uint32_t)sim_season_mildest(site_climate_region(s)) * SIM_SEASON_DAYS);
}

const char *sim_season_name(sim_season_t s)
{
    return ((unsigned)s < (unsigned)SIM_SEASON_COUNT) ? SEASON_NAMES[s] : "?";
}

int sim_season_half_swing(site_climate_region_t c)
{
    uint16_t b_lo;
    uint16_t b_hi;
    uint16_t t_lo;
    uint16_t t_hi;
    uint16_t p_lo;
    uint16_t p_hi;

    if ((unsigned)c >= (unsigned)SITE_CLIMATE_COUNT) { c = SITE_CLIMATE_TEMPERATE; }
    site_climate_box(SITE_CLIMATE_BOREAL, &b_lo, &b_hi, &p_lo, &p_hi);
    site_climate_box(SITE_CLIMATE_TROPICAL, &t_lo, &t_hi, &p_lo, &p_hi);
    return ((int)YEAR_RANGE_C[c] * ((int)t_lo - (int)b_hi)) / (2 * SIM_KOPPEN_SPAN_C);
}

int sim_season_felt_on(uint32_t year_day, site_climate_region_t c)
{
    return (sim_season_half_swing(c) * (int)YEAR_COS_PM[year_day % SIM_YEAR_DAYS]) / 1000;
}

site_day_t sim_weather_on(uint32_t seed, uint32_t day,
                          site_climate_region_t c, sim_season_t season)
{
    /* Salted apart from talk's hash of the same seed, so the two never
     * move together. The hash is unchanged by seasons: only the cut moves. */
    uint32_t h = mix(seed ^ mix(day ^ 0xA17E57A7u)) % 1000u;
    const season_odds_t *o;

    if ((unsigned)c >= (unsigned)SITE_CLIMATE_COUNT)        { c = SITE_CLIMATE_TEMPERATE; }
    if ((unsigned)season >= (unsigned)SIM_SEASON_COUNT)     { season = SIM_SEASON_THAW; }
    o = &SEASON_ODDS[c][season];
    if (h < (uint32_t)o->windy)                             { return SITE_DAY_WINDY; }
    if (h < ((uint32_t)o->windy + (uint32_t)o->calm))       { return SITE_DAY_CALM; }
    return SITE_DAY_ORDINARY;
}

site_day_t sim_weather(const sim_t *sim, const world_t *world)
{
    return sim_weather_on(world->seed, sim->tick / SIM_DAY_TICKS,
                          site_climate_region(&world->site), sim_season(sim));
}

sim_storm_t sim_storm_on(uint32_t seed, uint32_t day,
                         site_climate_region_t c, sim_season_t season)
{
    /* Its own salt: the windy/calm hash is never read or reshaped. */
    uint32_t h = mix(seed ^ mix(day ^ 0x5707D4A7u)) % 1000u;

    if ((unsigned)c >= (unsigned)SITE_CLIMATE_COUNT)        { c = SITE_CLIMATE_TEMPERATE; }
    if ((unsigned)season >= (unsigned)SIM_SEASON_COUNT)     { return SIM_STORM_NONE; }
    /* The landing quarter is calm by rule, whatever the table says. */
    if (season == sim_season_mildest(c))                    { return SIM_STORM_NONE; }
    return (h < (uint32_t)STORM_PER_MILLE[c][season]) ? STORM_KIND[c] : SIM_STORM_NONE;
}

int sim_storm_season(site_climate_region_t c, sim_season_t season)
{
    if ((unsigned)c >= (unsigned)SITE_CLIMATE_COUNT)    { c = SITE_CLIMATE_TEMPERATE; }
    if ((unsigned)season >= (unsigned)SIM_SEASON_COUNT) { return 0; }
    return ((season != sim_season_mildest(c)) && (STORM_PER_MILLE[c][season] != 0u)) ? 1 : 0;
}

sim_storm_t sim_storm(const sim_t *sim, const world_t *world)
{
    return sim_storm_on(world->seed, sim->tick / SIM_DAY_TICKS,
                        site_climate_region(&world->site), sim_season(sim));
}

sim_storm_t sim_storm_tomorrow(const sim_t *sim, const world_t *world)
{
    uint32_t next = (sim_year_day(sim) + 1u) % SIM_YEAR_DAYS;

    return sim_storm_on(world->seed, (sim->tick / SIM_DAY_TICKS) + 1u,
                        site_climate_region(&world->site),
                        (sim_season_t)(next / SIM_SEASON_DAYS));
}

int sim_earshot_between(const sim_t *sim, const world_t *world,
                        int32_t from, int32_t to)
{
    int dx = ((int)to % WORLD_W) - ((int)from % WORLD_W);
    int dy = ((int)to / WORLD_W) - ((int)from / WORLD_W);

    return site_earshot_toward(&world->site, sim_weather(sim, world), dx, dy);
}

int sim_earshot_today(const sim_t *sim, const world_t *world)
{
    return site_earshot_day(&world->site, sim_weather(sim, world));
}
