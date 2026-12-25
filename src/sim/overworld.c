#include "overworld.h"

#include <string.h>

#include "rng.h"
#include "sim.h"
#include "worldgen.h"

/* THE DAY IS ONE NUMBER, AND THE BUILD SAYS SO. `sim.h` owns it because needs,
 * growth and the card are denominated in it; the world record carries it
 * because a world fact belongs on the world. Two copies that must agree is the
 * parallel-copy class, so they are checked rather than trusted -- `world.h`'s
 * `tw_parts_count_check` and `site.h`'s region counts are the same shape. */
typedef char tw_overworld_day_check[(OVERWORLD_DAY_TICKS == SIM_DAY_TICKS)
                                    ? 1 : -1];
/* The sea count must fit the record it is stored in. */
typedef char tw_overworld_seas_check[(OVERWORLD_SEAS_MAX <= OVERWORLD_REGIONS_MAX)
                                     ? 1 : -1];
/* And the island count must fit the arrays AND the sentinel: a neighbour slot
 * is a byte and 255 means "none", so no island may be numbered 255. */
typedef char tw_overworld_islands_check[
    ((OVERWORLD_ISLANDS_MAX < OVERWORLD_SITES_MAX) &&
     (OVERWORLD_SITES_MAX <= (OVERWORLD_NO_NEIGHBOUR + 1u))) ? 1 : -1];

/* Same constants `world.c` folds with, for the reason overworld.h gives. */
#define OW_FNV_OFFSET 2166136261u
#define OW_FNV_PRIME  16777619u

uint32_t overworld_site_seed(uint32_t world_seed, uint16_t index)
{
    uint32_t h = OW_FNV_OFFSET;
    uint8_t  b[6];
    int      i;

    b[0] = (uint8_t)(world_seed & 0xFFu);
    b[1] = (uint8_t)((world_seed >> 8) & 0xFFu);
    b[2] = (uint8_t)((world_seed >> 16) & 0xFFu);
    b[3] = (uint8_t)((world_seed >> 24) & 0xFFu);
    b[4] = (uint8_t)(index & 0xFFu);
    b[5] = (uint8_t)(index >> 8);
    for (i = 0; i < 6; ++i) {
        h ^= (uint32_t)b[i];
        h *= OW_FNV_PRIME;
    }
    /* A ZERO SEED IS A REAL SEED EVERYWHERE ELSE IN THIS PROJECT and nothing
     * here needs to reserve it, so it is left alone: pushing it to 1 would put
     * two indices on one seed for no gain. */
    return h;
}

/* A SEA'S SEED, FROM THE SAME DERIVATION AT AN INDEX NO ISLAND CAN REACH.
 * Islands are numbered below `OVERWORLD_SITES_MAX`; seas take the high half of
 * the index space, so a sea and an island can never share a seed and the two
 * name generators can never collide. */
#define OW_REGION_SEED_BASE 0x1000u

void overworld_default(overworld_t *out)
{
    (void)memset(out, 0, sizeof *out);
    out->seed      = 0u;
    out->day_ticks = (uint16_t)OVERWORLD_DAY_TICKS;
    out->region_n  = 1u;
    out->site_n    = 1u;
    out->home      = 0u;
    region_default(&out->region[0]);
    site_default(&out->site[0]);
    out->site[0].seed  = overworld_site_seed(out->seed, 0u);
    out->site[0].index = 0u;
    out->region[0].seed = overworld_site_seed(out->seed, OW_REGION_SEED_BASE);
    out->region_x[0] = (uint16_t)(OVERWORLD_MAP_W / 2);
    out->region_y[0] = (uint16_t)(OVERWORLD_MAP_H / 2);
    out->place[0].x  = (uint16_t)(OVERWORLD_MAP_W / 2);
    out->place[0].y  = (uint16_t)(OVERWORLD_MAP_H / 2);
    out->place[0].radius = 120u;
    out->place[0].region = 0u;
    /* They have seen where they stand and nothing else. */
    out->know[0] = (uint8_t)OVERWORLD_GLIMPSED;
    (void)memset(out->neighbour, (int)OVERWORLD_NO_NEIGHBOUR,
                 sizeof out->neighbour);
}

/* Split out for the complexity limit: the arrays' bounds are one thought and
 * the records' validity is another. */
static site_check_t check_shape(const overworld_t *o)
{
    unsigned i;
    unsigned d;

    if ((o->region_n == 0u) || (o->region_n > OVERWORLD_REGIONS_MAX)) {
        return SITE_BAD_KIND;
    }
    if ((o->site_n == 0u) || (o->site_n > OVERWORLD_SITES_MAX)) {
        return SITE_BAD_KIND;
    }
    if (o->home >= o->site_n)                  { return SITE_BAD_KIND; }
    if (o->day_ticks != OVERWORLD_DAY_TICKS)   { return SITE_BAD_CYCLE; }
    for (i = 0u; i < (unsigned)o->site_n; ++i) {
        if ((unsigned)o->place[i].region >= (unsigned)o->region_n) {
            return SITE_BAD_KIND;
        }
        if (o->know[i] > (uint8_t)OVERWORLD_CHARTED) { return SITE_BAD_KIND; }
        for (d = 0u; d < OVERWORLD_NEIGHBOURS; ++d) {
            uint8_t n = o->neighbour[i][d];

            if (n == (uint8_t)OVERWORLD_NO_NEIGHBOUR) { continue; }
            if ((unsigned)n >= (unsigned)o->site_n)   { return SITE_BAD_KIND; }
        }
    }
    return SITE_OK;
}

site_check_t overworld_check(const overworld_t *o)
{
    site_check_t r = check_shape(o);
    unsigned     i;

    if (r != SITE_OK) { return r; }
    for (i = 0u; i < (unsigned)o->region_n; ++i) {
        r = region_check(&o->region[i]);
        if (r != SITE_OK) { return r; }
    }
    for (i = 0u; i < (unsigned)o->site_n; ++i) {
        r = site_check(&o->site[i]);
        if (r != SITE_OK) { return r; }
    }
    return SITE_OK;
}

/* ==========================================================================
 * THE GENERATOR
 * ========================================================================== */

/* ---- the 84-cell matrix, as data ------------------------------------------
 *
 * SEVEN basin regions x FOUR climate regions x THREE relief
 * levels, in the enums' own order, each with a rarity rating. The twelve X
 * cells are the only exclusions -- ARID against every river-fed region -- and
 * they are the design: "a model generates whatever its axes produce; a game
 * says this exists, that cannot, this is rare."
 *
 * FALSIFIER: a generated world that feels wrong -- mostly-flats coming out
 * mostly-cliffs, or arid coasts outnumbering wet ones -- falsifies the
 * WEIGHTS below, not these categories. */
#define MX_C ((uint8_t)SITE_RARITY_COMMON)
#define MX_U ((uint8_t)SITE_RARITY_UNCOMMON)
#define MX_R ((uint8_t)SITE_RARITY_RARE)
#define MX_X ((uint8_t)OVERWORLD_CELL_X)

static const uint8_t MATRIX[SITE_RELIEF_COUNT][SITE_BASIN_COUNT][SITE_CLIMATE_COUNT] = {
    /* FLAT: the low-vertical islands.        BOREAL TEMPERATE TROPICAL ARID */
    { /* DELTA           */ { MX_R, MX_R, MX_R, MX_X },
      /* STRAND          */ { MX_U, MX_U, MX_U, MX_U },
      /* TIDEFLATS       */ { MX_U, MX_C, MX_C, MX_U },
      /* BARRED MOUTH    */ { MX_R, MX_R, MX_R, MX_X },
      /* ESTUARY         */ { MX_U, MX_C, MX_C, MX_X },
      /* LAGOON COAST    */ { MX_U, MX_C, MX_U, MX_U },
      /* CONTESTED SHORE */ { MX_U, MX_U, MX_U, MX_X } },
    /* LOW: this site's level. */
    { { MX_R, MX_R, MX_R, MX_X },
      { MX_U, MX_U, MX_U, MX_U },
      { MX_U, MX_C, MX_U, MX_U },
      { MX_R, MX_U, MX_R, MX_X },
      { MX_U, MX_C, MX_U, MX_X },
      { MX_U, MX_C, MX_U, MX_U },
      { MX_U, MX_U, MX_U, MX_X } },
    /* HIGH: the thin-shore sites. */
    { { MX_R, MX_R, MX_R, MX_X },
      { MX_U, MX_U, MX_U, MX_R },
      { MX_R, MX_R, MX_R, MX_R },
      { MX_R, MX_R, MX_R, MX_X },
      { MX_R, MX_R, MX_R, MX_X },
      { MX_R, MX_R, MX_R, MX_R },
      { MX_R, MX_R, MX_R, MX_X } },
};

uint8_t overworld_cell_rating(site_basin_region_t basin,
                              site_climate_region_t climate,
                              site_relief_level_t relief)
{
    if ((basin >= SITE_BASIN_COUNT) || (climate >= SITE_CLIMATE_COUNT) ||
        (relief >= SITE_RELIEF_COUNT)) {
        return (uint8_t)OVERWORLD_CELL_X;
    }
    return MATRIX[relief][basin][climate];
}

/* THE SAMPLING WEIGHTS. The ratings do not say how often each rarity occurs,
 * so these are placeholders, marked as such.
 *
 * FALSIFIER, shared by all three: a world whose COMMON cells are not the
 * majority of its islands, which would mean the ratings are labels rather than
 * a distribution; or one in which RARE never appears across ten seeds, which
 * would make "a find" mean "impossible". The measurement is a table of ten
 * generated worlds. */
#define W_COMMON    6000  /* PLACEHOLDER */
#define W_UNCOMMON  2500  /* PLACEHOLDER */
#define W_RARE       600  /* PLACEHOLDER */

static int rating_weight(uint8_t rating)
{
    if (rating == MX_C) { return W_COMMON; }
    if (rating == MX_U) { return W_UNCOMMON; }
    if (rating == MX_R) { return W_RARE; }
    return 0;
}

/* HIGH RELIEF IS EVERYWHERE SCARCE, as a
 * multiplier on the cell rather than as an edit to the ratings -- the ratings
 * are fixed, the distribution hung on them is this build's.
 * FALSIFIER: high-relief islands that never appear, or that appear as often as
 * flat ones. */
static const int RELIEF_W[SITE_RELIEF_COUNT] = { 100, 85, 25 };  /* PLACEHOLDER, percent */

/* ORIGIN IS WHAT MAKES NEIGHBOURS RELATIVES, and it acts here:
 * the sea's origin bends the same 84 cells toward the kind of island that
 * origin makes. A drowned-valley sea draws estuaries and tideflats at low
 * relief -- the summits of one drowned drainage; a glacial sea draws high,
 * river-tide, ice-scoured blocks of one bedrock; a coral sea draws flat lagoon
 * coasts and no delta worth the name, because a cay has no river.
 *
 * THIS IS THE CHEAPEST SOURCE OF COHERENCE AND IT IS WHY IT IS HERE rather
 * than in a post-pass that "makes islands similar": similarity produced by
 * biasing the draw is similarity with variety still in it, and two islands in
 * one sea are relatives rather than copies.
 * FALSIFIER: a sea whose islands a reader cannot tell from another sea's. */
static const int ORIGIN_RELIEF[REGION_ORIGIN_COUNT][SITE_RELIEF_COUNT] = {
    /* VOLCANIC       */ {  40, 100, 220 },
    /* CORAL          */ { 220,  70,  10 },
    /* GLACIAL        */ {  40, 100, 200 },
    /* DROWNED VALLEY */ { 100, 160,  60 },
    /* FRAGMENT       */ {  90, 120, 110 },
};

static const int ORIGIN_BASIN[REGION_ORIGIN_COUNT][SITE_BASIN_COUNT] = {
    /*                   DELTA STRAND TIDEFL BARRED ESTUARY LAGOON CONTESTED */
    /* VOLCANIC       */ {  60,  160,    80,    70,     80,    90,      100 },
    /* CORAL          */ {  20,  140,    90,    40,     30,   220,      100 },
    /* GLACIAL        */ {  90,   90,   100,    60,    170,   100,      100 },
    /* DROWNED VALLEY */ { 110,   60,   170,    60,    200,    80,      100 },
    /* FRAGMENT       */ { 100,  100,   100,   100,    100,   100,      100 },
};

/* ---- the sheet ------------------------------------------------------------ */

#define OW_EDGE        140   /* TUNE: island centres keep off the neatline */
#define OW_R_MIN        45   /* TUNE: a mean coastal radius, sheet units */
#define OW_R_MAX       140   /* TUNE */
#define OW_GAP          80   /* TUNE: open water between two coasts */
#define OW_PLACE_TRIES 400   /* bounded: the world settles rather than spins */

/* THE HORIZON, AND IT IS SET BY HEIGHT AND BY NOTHING ELSE. A hill is seen
 * from further because it comes over the curve sooner, and the real relation
 * is the square root of the height -- which is why this takes an integer
 * square root rather than scaling linearly and making a 64 m island visible
 * across the whole world.
 *
 * FALSIFIER, both ends and both counted in the ten-world table: a first
 * morning that sights nothing, which makes "the shapes you can see from
 * your shore" an empty promise; or one that sights most of the world, which
 * makes charting pointless before it starts. */
#define OW_SIGHT_BASE  140   /* PLACEHOLDER, TUNE: sheet units, at zero relief */
#define OW_SIGHT_PER    55   /* PLACEHOLDER, TUNE: units per root-metre of relief */

/* HOW FAR INSIDE THE HORIZON A SHAPE STOPS BEING A SMUDGE.
 *
 * An island AT the limit of sight is a mark on the skyline; the same island at
 * half that distance shows headlands and bays. The number is the fraction of
 * the sighting distance inside which the colony can draw the thing rather than
 * merely record that it is there.
 *
 * FALSIFIER, both ends: at 100 nothing is ever merely glimpsed and the ladder
 * has one rung; at 10 nothing is ever sketched from any hill this generator
 * makes, so climbing buys a smudge and detail never "rises ... as you see them
 * from higher ground". */
#define OW_SKETCH_PCT   50   /* PLACEHOLDER, TUNE */

/* The draw streams, named so two of them cannot silently become one. */
#define OW_SEQ_WORLD 0x5EA5u
#define OW_SEQ_DROP  0xD0D0u

/* ---- draws ---------------------------------------------------------------- */

static uint32_t ow_between(rng_t *r, uint32_t lo, uint32_t hi)
{
    if (hi <= lo) { return lo; }
    return lo + rng_below(r, (hi - lo) + 1u);
}

/* Bounded: the largest value this is ever asked for is `SITE_RELIEF_MAX_M`. */
static uint32_t ow_isqrt(uint32_t v)
{
    uint32_t n = 0u;

    while ((n < 256u) && (((n + 1u) * (n + 1u)) <= v)) { n++; }
    return n;
}

/* Weighted choice over `n` weights. Returns the first index whose running
 * total passes the roll; a table of all zeroes returns 0, which no caller
 * builds -- every table here has at least one live cell by construction. */
static uint32_t ow_pick(rng_t *r, const int *w, uint32_t n)
{
    long     total = 0L;
    uint32_t i;
    long     roll;

    for (i = 0u; i < n; ++i) { total += (long)w[i]; }
    if (total <= 0L) { return 0u; }
    roll = (long)rng_below(r, (uint32_t)total);
    for (i = 0u; i < n; ++i) {
        roll -= (long)w[i];
        if (roll < 0L) { return i; }
    }
    return n - 1u;
}

/* ---- the seas -------------------------------------------------------------
 *
 * LATITUDE DISTRIBUTES CLIMATE: the sheet's north
 * edge is the cold end and its south edge the warm one, a sea's climate is
 * drawn from the band its centre sits in, and ARID only appears in the warm
 * band -- which is where a sabkha coast belongs.
 *
 * FALSIFIER: a world whose seas all draw the same climate, which would mean
 * the bands are too weak to distribute anything. */
#define OW_LAT_BANDS 3
static const int CLIMATE_W[OW_LAT_BANDS][SITE_CLIMATE_COUNT] = {
    /*            BOREAL TEMPERATE TROPICAL ARID */
    /* cold   */ {   45,       55,       0,   0 },  /* PLACEHOLDER */
    /* middle */ {   15,       70,      15,   0 },
    /* warm   */ {    0,       32,      48,  20 },
};

/* ORIGIN BY CLIMATE, because two of the five are climate-gated in the literature
 * itself: a coral cay is built by reef, which is tropical; a fjord coast is
 * ice-scoured, which is not. The other three occur anywhere. */
static const int ORIGIN_W[SITE_CLIMATE_COUNT][REGION_ORIGIN_COUNT] = {
    /*             VOLCANIC CORAL GLACIAL DROWNED FRAGMENT */
    /* BOREAL   */ {     18,    0,     34,     26,      22 },  /* PLACEHOLDER */
    /* TEMPERATE*/ {     20,    0,      8,     44,      28 },
    /* TROPICAL */ {     30,   26,      0,     24,      20 },
    /* ARID     */ {     26,    8,      0,     28,      38 },
};

/* THE SEA'S TIDAL RANGE. Resonance and shelf width are properties of a BASIN
 * so this is drawn once per sea and the site only jitters it.
 * The shape of the distribution is the field's own classification -- micro
 * below 2 m, meso 2-4, macro above 4, hypertidal above 6 -- with the mass in
 * meso and macro and a thinning tail into the hypertidal, because Earth has a
 * handful of Fundys and a great many ordinary coasts.
 *
 * CAPPED AT 12 AND NOT AT `SITE_TIDE_RANGE_MAX_M`, and the reason is the
 * physical predicate rather than realism: relief must EXCEED the range
 * so a sea at 16 m could only hold high-relief islands and the
 * matrix's eight common cells -- all of them flat or low -- would be empty for
 * a whole sea. The record still allows 16; the generator declines to hand a
 * whole sea a tide that empties its own table.
 * FALSIFIER: ten worlds with no hypertidal sea (the tail is too thin to matter)
 * or with most seas hypertidal (the shipped island stops being unusual). */
#define OW_RANGE_MAX_M 12u   /* PLACEHOLDER, TUNE */
static const int RANGE_W[OW_RANGE_MAX_M] = {   /* PLACEHOLDER: 1..12 metres */
    90, 110, 120, 110, 90, 80, 60, 45, 32, 22, 14, 9
};

/* THE REGIME. "The East coast has predominantly semi-diurnal tides, as do
 * Europe's Atlantic coasts, while the West coast predominantly has mixed
 * tides" -- so semidiurnal is the ordinary case, mixed is common
 * and diurnal is the scarce one. */
static const int REGIME_W[SITE_TIDE_TYPE_COUNT] = { 55, 17, 28 };  /* PLACEHOLDER */

/* SPRING-NEAP IS LUNAR AND IS THE ONE TIDE PROPERTY THAT MUST NOT BE
 * SITE-JITTERED. It still varies
 * BETWEEN worlds' seas here, and that is deliberate:
 * the moon is the world's, and what a sea does with it -- how many
 * of its own cycles fall between two springs -- follows from its cycle length,
 * which is the sea's. Within a sea every island shares it.
 *
 * `[THE DRAW IS DEAD AND ITS RESULT IS DISCARDED; THE TABLES STAY.]`
 * A sea rolling its own spring period was a sea rolling its own moon, and two
 * seas drawing 2 and 7 were two moons in one world. The period is now the
 * world's month measured in the sea's own cycles, and the sea still chooses
 * the REGIME that decides how many of its cycles that is. The `ow_pick` call
 * remains so the RNG stream -- and therefore every world in the game --
 * does not move; see `gen_seas`.
 *
 * `[AND THE MIXED-COAST PARITY COUPLING IS DISSOLVED RATHER THAN SATISFIED.]`
 * `SPRING_W_MIXED` existed to force an ODD period, because the diurnal
 * inequality alternates on cycle parity and an even period locks every spring
 * onto the greater cycle -- two kinds of tide instead of four. The sampler can
 * no longer honour that, so the MONTH does: `WORLD_MOON_HALFDAYS` is seven,
 * which is not a whole multiple of two cycles at any regime, so the syzygies
 * walk across the parity. That is also what the real spring-neap interval does
 * (28.5 cycles, never whole), so the fix is the mechanism rather than a
 * weighting on top of it. */
static const int SPRING_W[SITE_SPRING_PERIOD_MAX + 1] = {
    /* 0 */ 0, /* 1 */ 0, /* 2 */ 40, /* 3 */ 25, /* 4 */ 18,
    /* 5 */ 10, /* 6 */ 7, /* 7 */ 0, /* 8 */ 0   /* PLACEHOLDER */
};
static const int SPRING_W_MIXED[SITE_SPRING_PERIOD_MAX + 1] = {
    0, 0, 0, /* 3 */ 50, 0, /* 5 */ 30, 0, /* 7 */ 20, 0   /* PLACEHOLDER */
};

/* HOW LONG ONE CYCLE IS, DERIVED FROM THE REGIME AND NOT DRAWN. A regime IS
 * how many tides a lunar day: diurnal is one, semidiurnal and mixed are two.
 * The lunar day does not divide the solar one, and that is the point: high
 * water comes later each day, so no site is locked to the clock. */
static uint16_t cycle_for_regime(uint8_t regime)
{
    if (regime == (uint8_t)SITE_TIDE_DIURNAL) {
        return (uint16_t)SITE_LUNAR_DAY_TICKS;
    }
    return (uint16_t)(SITE_LUNAR_DAY_TICKS / 2u);
}

/* The grid the seas are laid on. Two rows wherever there is room for them,
 * because one row is one latitude and a world with one climate is the thing
 * the bands exist to prevent. */
static void sea_grid(uint16_t n, int *cols, int *rows)
{
    *rows = 2;
    *cols = ((int)n + 1) / 2;
    if (*cols < 2) { *cols = 2; }
}

static void gen_sea_places(overworld_t *o, rng_t *rng)
{
    int  cols;
    int  rows;
    int  cell[OVERWORLD_REGIONS_MAX * 2];
    int  cell_n;
    int  i;

    sea_grid(o->region_n, &cols, &rows);
    cell_n = cols * rows;
    for (i = 0; i < cell_n; ++i) { cell[i] = i; }
    /* Fisher-Yates, so which cells a short world leaves as open ocean is the
     * seed's business and not always the last ones. */
    for (i = cell_n - 1; i > 0; --i) {
        int j = (int)rng_below(rng, (uint32_t)(i + 1));
        int t = cell[i];

        cell[i] = cell[j];
        cell[j] = t;
    }
    for (i = 0; i < (int)o->region_n; ++i) {
        int cw = OVERWORLD_MAP_W / cols;
        int ch = OVERWORLD_MAP_H / rows;
        int cx = ((cell[i] % cols) * cw) + (cw / 2);
        int cy = ((cell[i] / cols) * ch) + (ch / 2);

        cx += (int)ow_between(rng, 0u, (uint32_t)(cw / 4)) - (cw / 8);
        cy += (int)ow_between(rng, 0u, (uint32_t)(ch / 4)) - (ch / 8);
        o->region_x[i] = (uint16_t)cx;
        o->region_y[i] = (uint16_t)cy;
    }
}

static void gen_seas(overworld_t *o, rng_t *rng)
{
    int i;

    o->region_n = (uint16_t)ow_between(rng, OVERWORLD_SEAS_MIN, OVERWORLD_SEAS_MAX);
    gen_sea_places(o, rng);
    for (i = 0; i < (int)o->region_n; ++i) {
        region_t *r    = &o->region[i];
        int       band = ((int)o->region_y[i] * OW_LAT_BANDS) / OVERWORLD_MAP_H;

        if (band < 0)               { band = 0; }
        if (band >= OW_LAT_BANDS)   { band = OW_LAT_BANDS - 1; }
        r->seed  = overworld_site_seed(o->seed,
                                       (uint16_t)(OW_REGION_SEED_BASE + (unsigned)i));
        r->index = (uint16_t)i;
        r->climate = (uint8_t)ow_pick(rng, CLIMATE_W[band], SITE_CLIMATE_COUNT);
        r->origin  = (uint8_t)ow_pick(rng, ORIGIN_W[r->climate],
                                      REGION_ORIGIN_COUNT);
        r->tide_range_m = (uint16_t)(ow_pick(rng, RANGE_W, OW_RANGE_MAX_M) + 1u);
        r->tide_type    = (uint8_t)ow_pick(rng, REGIME_W, SITE_TIDE_TYPE_COUNT);
        r->cycle_ticks  = cycle_for_regime(r->tide_type);
        /* NOT DRAWN ANY MORE. The spring rhythm is the WORLD's moon
         * seen through this sea's cycle, so a sea cannot roll its own: two
         * seas drawing 2 and 7 were two moons in one world.
         * `SPRING_W`/`SPRING_W_MIXED` went with the draw.
         * What a sea still chooses is its REGIME, and that is what decides
         * how many of its cycles fit between the syzygies. */
        /* THE DRAW IS TAKEN AND THROWN AWAY, AND THAT IS NOT TIDINESS
         * LEFT UNDONE. Deleting the `ow_pick` outright shifts every later
         * draw in the stream, so EVERY WORLD FROM EVERY SEED BECOMES A
         * DIFFERENT WORLD -- seed 27 stops being VENREACH and seed 7's island
         * moves, so existing saves and recorded runs stop matching. The spring period is derived now; the RNG's
         * CONSUMPTION is part of the world's identity and is kept.
         *
         * IT GOES THE DAY SOMETHING ELSE MOVES THE STREAM ANYWAY, and the
         * comment is the note to whoever does that. */
        (void)ow_pick(rng,
                      (r->tide_type == (uint8_t)SITE_TIDE_MIXED) ? SPRING_W_MIXED
                                                                 : SPRING_W,
                      (uint32_t)SITE_SPRING_PERIOD_MAX + 1u);
        r->spring_period = (uint8_t)((WORLD_MOON_HALF + r->cycle_ticks - 1u)
                                     / r->cycle_ticks);
        r->site_n   = 0u;
        r->reserved = 0u;
    }
}

/* ---- placing the islands --------------------------------------------------
 *
 * REJECTION, A KNOWN PATTERN: Dwarf Fortress rejects
 * and regenerates worlds that miss their criteria. Here it is one island at a
 * time -- a position that would put two coasts inside `OW_GAP` of each other
 * is thrown away and redrawn -- and the loop is bounded, so a crowded world
 * settles for fewer islands rather than spinning.
 *
 * EACH SEA GETS ITS ANCHOR FIRST, at its own centre, so "every sea has at
 * least one island" is true by construction rather than by luck. The rest are
 * scattered over the whole sheet and take the sea whose centre is nearest,
 * which makes a sea a CONTIGUOUS piece of water rather than a label on a
 * scattered set -- and it is what lets neighbours share a tide visibly. */

static int overlaps(const overworld_t *o, int n, int x, int y, int r)
{
    int i;

    for (i = 0; i < n; ++i) {
        long dx  = (long)x - (long)o->place[i].x;
        long dy  = (long)y - (long)o->place[i].y;
        long gap = (long)r + (long)o->place[i].radius + (long)OW_GAP;

        if (((dx * dx) + (dy * dy)) < (gap * gap)) { return 1; }
    }
    return 0;
}

static uint8_t nearest_sea(const overworld_t *o, int x, int y)
{
    int  best  = 0;
    long bestd = 0L;
    int  i;

    for (i = 0; i < (int)o->region_n; ++i) {
        long dx = (long)x - (long)o->region_x[i];
        long dy = (long)y - (long)o->region_y[i];
        long d  = (dx * dx) + (dy * dy);

        if ((i == 0) || (d < bestd)) { bestd = d; best = i; }
    }
    return (uint8_t)best;
}

static int place_islands(overworld_t *o, rng_t *rng, int want)
{
    int n = 0;
    int i;
    int tries;

    for (i = 0; i < (int)o->region_n; ++i) {
        for (tries = 0; tries < OW_PLACE_TRIES; ++tries) {
            int r = (int)ow_between(rng, OW_R_MIN, OW_R_MAX);
            int x = (int)o->region_x[i] + (int)ow_between(rng, 0u, 300u) - 150;
            int y = (int)o->region_y[i] + (int)ow_between(rng, 0u, 300u) - 150;

            if (x < OW_EDGE) { x = OW_EDGE; }
            if (y < OW_EDGE) { y = OW_EDGE; }
            if (x > (OVERWORLD_MAP_W - OW_EDGE)) { x = OVERWORLD_MAP_W - OW_EDGE; }
            if (y > (OVERWORLD_MAP_H - OW_EDGE)) { y = OVERWORLD_MAP_H - OW_EDGE; }
            if (overlaps(o, n, x, y, r) != 0) { continue; }
            o->place[n].x      = (uint16_t)x;
            o->place[n].y      = (uint16_t)y;
            o->place[n].radius = (uint16_t)r;
            o->place[n].region = (uint8_t)i;
            n++;
            break;
        }
    }
    for (tries = 0; (tries < (want * OW_PLACE_TRIES)) && (n < want); ++tries) {
        int r = (int)ow_between(rng, OW_R_MIN, OW_R_MAX);
        int x = (int)ow_between(rng, OW_EDGE, OVERWORLD_MAP_W - OW_EDGE);
        int y = (int)ow_between(rng, OW_EDGE, OVERWORLD_MAP_H - OW_EDGE);

        if (overlaps(o, n, x, y, r) != 0) { continue; }
        o->place[n].x      = (uint16_t)x;
        o->place[n].y      = (uint16_t)y;
        o->place[n].radius = (uint16_t)r;
        o->place[n].region = nearest_sea(o, x, y);
        n++;
    }
    return n;
}

/* ---- sampling one site ----------------------------------------------------
 *
 * THE CELL FIRST, THEN A POINT INSIDE IT. That order is what makes
 * two islands drawn from
 * ONE cell are different places, because the cell is a region and the site is
 * a point in it. A generator that stopped at the cell would be the three enums
 * `site.h` exists to refuse. */

/* Build the weight of every (relief, basin) cell for this sea's climate, with
 * the physical exclusions applied. Returns the number of live cells. */
static int cell_weights(int *w, const region_t *sea, uint16_t range_m)
{
    int live = 0;
    int r;

    for (r = 0; r < (int)SITE_RELIEF_COUNT; ++r) {
        uint16_t lo;
        uint16_t hi;
        int      b;

        site_relief_span_m((site_relief_level_t)r, &lo, &hi);
        for (b = 0; b < (int)SITE_BASIN_COUNT; ++b) {
            uint8_t rating = MATRIX[r][b][sea->climate];
            int     v      = rating_weight(rating);

            /* THE RELIEF-EXCEEDS-RANGE PREDICATE, APPLIED TO THE WHOLE LEVEL. Relief must
             * EXCEED the range or the site is under water; the highest relief
             * this level can produce is `hi`, so a level that cannot clear the
             * range holds no site at all. This is arithmetic, not authorship,
             * and it is the only tide-range test left here: the camp floor and
             * the barrier ceiling that stood beside it dropped cells the table
             * keeps, so a site drawn from them may not hold a camp. */
            if ((uint16_t)hi <= range_m) { v = 0; }
            if (v > 0) {
                v = (v * RELIEF_W[r]) / 100;
                v = (v * ORIGIN_RELIEF[sea->origin][r]) / 100;
                v = (v * ORIGIN_BASIN[sea->origin][b]) / 100;
                if (v < 1) { v = 1; }
                live++;
            }
            w[(r * (int)SITE_BASIN_COUNT) + b] = v;
        }
    }
    return live;
}

/* A POINT INSIDE ONE TERNARY REGION, constructed rather than rejected: the
 * edge regions are slivers and rejection would need thousands of draws to land
 * in one. Every branch is written against `site_basin_region`'s own cuts, read
 * through `site_basin_cuts`, and the sampler asserts nothing -- `gen_site`
 * checks the point classifies where it was asked for and falls back if a cut
 * ever moves under it. */
static void ternary_point(rng_t *rng, site_basin_region_t want,
                          uint16_t *river, uint16_t *wave, uint16_t *tide)
{
    uint16_t corner;
    uint16_t edge;
    uint32_t a;
    uint32_t b;
    uint32_t c;

    site_basin_cuts(&corner, &edge);
    switch (want) {
    case SITE_BASIN_RIVER:
    case SITE_BASIN_WAVE:
    case SITE_BASIN_TIDE:
        /* A dominant weight, kept clear of the cut at both ends: at exactly
         * the cut two axes could both qualify and the lookup's order would
         * decide, which is a corner chosen by tie-break rather than by draw. */
        a = ow_between(rng, (uint32_t)corner + 20u, (uint32_t)corner + 200u);
        b = ow_between(rng, 0u, (uint32_t)SITE_TERNARY_TOTAL - a);
        c = (uint32_t)SITE_TERNARY_TOTAL - a - b;
        break;
    case SITE_BASIN_RIVER_WAVE:
    case SITE_BASIN_RIVER_TIDE:
    case SITE_BASIN_WAVE_TIDE:
        /* One forcing negligible; the other two split what is left, both kept
         * below the corner cut so neither claims a corner. */
        c = ow_between(rng, 40u, (uint32_t)edge);
        a = ow_between(rng, ((uint32_t)SITE_TERNARY_TOTAL - c) - ((uint32_t)corner - 1u),
                       (uint32_t)corner - 1u);
        b = ((uint32_t)SITE_TERNARY_TOTAL - c) - a;
        break;
    case SITE_BASIN_MIXED:
    default:
        /* All three contesting: every weight above the edge cut and below the
         * corner cut. */
        a = ow_between(rng, (uint32_t)edge + 50u, (uint32_t)corner - 40u);
        {
            uint32_t rest = (uint32_t)SITE_TERNARY_TOTAL - a;
            uint32_t blo  = (rest > ((uint32_t)corner - 41u))
                            ? (rest - ((uint32_t)corner - 41u)) : ((uint32_t)edge + 10u);
            uint32_t bhi  = rest - ((uint32_t)edge + 10u);

            if (blo < ((uint32_t)edge + 10u)) { blo = (uint32_t)edge + 10u; }
            if (bhi > ((uint32_t)corner - 41u)) { bhi = (uint32_t)corner - 41u; }
            b = ow_between(rng, blo, bhi);
            c = rest - b;
        }
        break;
    }
    /* The three are assigned so the NAMED axis of a corner, or the NEGLIGIBLE
     * axis of an edge, lands where the region says it does. */
    switch (want) {
    case SITE_BASIN_RIVER:      *river = (uint16_t)a; *wave = (uint16_t)b; *tide = (uint16_t)c; break;
    case SITE_BASIN_WAVE:       *wave = (uint16_t)a; *tide = (uint16_t)b; *river = (uint16_t)c; break;
    case SITE_BASIN_TIDE:       *tide = (uint16_t)a; *river = (uint16_t)b; *wave = (uint16_t)c; break;
    case SITE_BASIN_RIVER_WAVE: *tide = (uint16_t)c; *river = (uint16_t)a; *wave = (uint16_t)b; break;
    case SITE_BASIN_RIVER_TIDE: *wave = (uint16_t)c; *river = (uint16_t)a; *tide = (uint16_t)b; break;
    case SITE_BASIN_WAVE_TIDE:  *river = (uint16_t)c; *wave = (uint16_t)a; *tide = (uint16_t)b; break;
    case SITE_BASIN_MIXED:
    default:                    *river = (uint16_t)a; *wave = (uint16_t)b; *tide = (uint16_t)c; break;
    }
}

/* THE SUBSTRATE, DERIVED FROM WHAT MADE THE ISLAND AND WHAT WORKS ITS SHORE.
 * Grain size "decides more of our
 * resource list than climate does" while sitting on none of the three axes --
 * so it is derived here from the two things that do determine it: the rock the
 * origin left, and the energy the basin form spends on it. Wave energy sorts
 * sand out of mud; a sheltered tide-run coast keeps the mud; peat needs a cold
 * wet place to rot in slowly. */
static uint8_t substrate_for(const site_t *s, const region_t *sea)
{
    int rock = 1;
    int sand = 1;
    int mud  = 1;
    int peat = 0;

    switch ((region_origin_t)sea->origin) {
    case REGION_ORIGIN_VOLCANIC: rock = 3; sand = 2; mud = 0; break;
    case REGION_ORIGIN_CORAL:    rock = 0; sand = 3; mud = 1; break;
    case REGION_ORIGIN_GLACIAL:  rock = 3; sand = 1; mud = 1; break;
    case REGION_ORIGIN_DROWNED_VALLEY: rock = 1; sand = 1; mud = 3; break;
    case REGION_ORIGIN_FRAGMENT:
    default:                     rock = 2; sand = 2; mud = 1; break;
    }
    /* Wave energy strips the fines and leaves sand; the tide brings them and
     * lays them down. The ternary already carries both, so this reads it. */
    if (s->wave >= 400u) { sand++; mud--; }
    if (s->tide >= 400u) { mud++; }
    if (s->river >= 400u) { mud++; }
    /* High ground is where the rock is, which is the only reason a quarry
     * exists on a coast the sea owns the rest of. */
    if (site_relief_level(s) == SITE_RELIEF_HIGH) { rock++; }
    if (site_relief_level(s) == SITE_RELIEF_FLAT) { rock--; }
    /* Peat is cold, wet and slow. Nothing else makes it. */
    if ((sea->climate == (uint8_t)SITE_CLIMATE_BOREAL) &&
        (s->precipitation >= 600u)) {
        peat = (s->precipitation >= 800u) ? 2 : 1;
    }
    if (rock < 0) { rock = 0; }
    if (sand < 0) { sand = 0; }
    if (mud  < 0) { mud  = 0; }
    if (rock > (int)SITE_SUB_SHARE_MAX) { rock = (int)SITE_SUB_SHARE_MAX; }
    if (sand > (int)SITE_SUB_SHARE_MAX) { sand = (int)SITE_SUB_SHARE_MAX; }
    if (mud  > (int)SITE_SUB_SHARE_MAX) { mud  = (int)SITE_SUB_SHARE_MAX; }
    return site_substrate_pack((uint8_t)rock, (uint8_t)sand, (uint8_t)mud,
                               (uint8_t)peat);
}

/* FRESH WATER IS RAIN TIMES WIDTH, which is the freshwater-lens relation:
 * recharge is rainfall minus evaporation, and lens thickness
 * "depends on island width ... smaller islands face disproportionately greater
 * vulnerability". A river-fed coast gets one more, because a river is fresh
 * water arriving from somewhere else. */
static uint8_t fresh_for(const site_t *s, uint16_t radius)
{
    int f = ((int)s->precipitation * ((int)SITE_FRESH_MAX + 1)) / (SITE_AXIS_MAX + 1);

    f = (f * (int)radius) / OW_R_MAX;
    if (s->river >= 400u) { f++; }
    if (f < 0) { f = 0; }
    if (f > (int)SITE_FRESH_MAX) { f = (int)SITE_FRESH_MAX; }
    return (uint8_t)f;
}

static void gen_site(overworld_t *o, uint16_t idx)
{
    const region_t *sea = &o->region[o->place[idx].region];
    site_t         *s   = &o->site[idx];
    rng_t           rng;
    int             w[SITE_RELIEF_COUNT * SITE_BASIN_COUNT];
    uint32_t        cell;
    int             lvl;
    int             basin;
    uint16_t        lo;
    uint16_t        hi;
    uint16_t        t_lo;
    uint16_t        t_hi;
    uint16_t        p_lo;
    uint16_t        p_hi;
    int             jitter;

    /* THE SITE'S OWN SEED. Every draw
     * below comes from it, so regenerating one island cannot perturb its
     * neighbours and the archipelago is stable under any change to any part of
     * it. */
    s->seed  = overworld_site_seed(o->seed, idx);
    s->index = idx;
    rng_seed(&rng, (uint64_t)s->seed, (uint64_t)idx);

    /* THE SEA'S TIDE, JITTERED. Range is the sea's and the site moves it
     * a metre either way -- a headland and a bight in one basin do differ.
     * Regime, cycle and the spring rhythm are NOT jittered: the regime is the
     * basin's resonance and the spring-neap is the moon's. */
    jitter = (int)rng_below(&rng, 3u) - 1;
    {
        int rm = (int)sea->tide_range_m + jitter;

        if (rm < 1) { rm = 1; }
        if (rm > (int)OW_RANGE_MAX_M) { rm = (int)OW_RANGE_MAX_M; }
        s->tide_range_m = (uint16_t)rm;
    }
    s->cycle_ticks   = sea->cycle_ticks;
    s->tide_type     = sea->tide_type;
    s->spring_period = sea->spring_period;
    s->tide_bands    = (uint8_t)SITE_TIDE_BANDS_RULED;
    /* HOW FAR AN ORDINARY TIDE FALLS AND RISES inside the spring's span. The
     * shipped island is 3 and 6; a site that keeps more of its flats under
     * water every cycle, or bares them further, is a different day's work. */
    s->neap_floor_band = (uint8_t)ow_between(&rng, 2u, 4u);
    s->neap_high_band  = (uint8_t)ow_between(&rng,
                                             (uint32_t)s->neap_floor_band + 2u, 7u);

    (void)cell_weights(w, sea, s->tide_range_m);
    cell  = ow_pick(&rng, w, (uint32_t)(SITE_RELIEF_COUNT * SITE_BASIN_COUNT));
    lvl   = (int)(cell / (uint32_t)SITE_BASIN_COUNT);
    basin = (int)(cell % (uint32_t)SITE_BASIN_COUNT);

    ternary_point(&rng, (site_basin_region_t)basin, &s->river, &s->wave, &s->tide);
    site_climate_box((site_climate_region_t)sea->climate, &t_lo, &t_hi, &p_lo, &p_hi);
    s->temperature   = (uint16_t)ow_between(&rng, t_lo, t_hi);
    s->precipitation = (uint16_t)ow_between(&rng, p_lo, p_hi);

    site_relief_span_m((site_relief_level_t)lvl, &lo, &hi);
    /* RAISED TOWARD THE CAMP FLOOR where the level allows it, so a cell that
     * can hold a camp does. Where the level's top is below the floor the site
     * takes the top, which `cell_weights` guarantees is still above the water. */
    if (lo < site_relief_min_m(s->tide_range_m)) {
        lo = site_relief_min_m(s->tide_range_m);
    }
    if (lo > hi) { lo = hi; }
    s->relief_m = (uint16_t)ow_between(&rng, lo, hi);

    s->substrate_mix = substrate_for(s, sea);
    s->fresh_sources = fresh_for(s, o->place[idx].radius);
    /* THE RARITY IS THE CELL'S RATING AND IS NOT DRAWN AGAIN. A record whose
     * rarity disagreed with the cell it came from would be the only witness a
     * later reader has, saying the wrong thing. */
    s->rarity     = MATRIX[lvl][basin][sea->climate];
    /* THE KELP SHELF: a thin wave-worked shore on the hard rock a
     * glacier or a volcano left. No draw, so no other island moves. */
    s->content = 0u;
    if ((site_relief_level(s) == SITE_RELIEF_HIGH) &&
        ((site_basin_region(s) == SITE_BASIN_WAVE) ||
         (site_basin_region(s) == SITE_BASIN_MIXED)) &&
        ((sea->origin == (uint8_t)REGION_ORIGIN_GLACIAL) ||
         (sea->origin == (uint8_t)REGION_ORIGIN_VOLCANIC))) {
        s->content = (uint8_t)SITE_CONTENT_KELP_SHELF;
    }
    /* Only the kelp shelf has a documented ambient of its own (its ordinary
     * day; the weather makes it 78 when rough); every other island hears as
     * this coast does. */
    s->ambient_db = site_kelp_shelf(s) ? (uint8_t)SITE_KELP_AMBIENT_DB
                                       : (uint8_t)SITE_DEF_AMBIENT_DB;
}

/* ---- neighbours ----------------------------------------------------------- */

static void gen_neighbours(overworld_t *o)
{
    int i;

    (void)memset(o->neighbour, (int)OVERWORLD_NO_NEIGHBOUR, sizeof o->neighbour);
    for (i = 0; i < (int)o->site_n; ++i) {
        unsigned d;

        for (d = 0u; d < OVERWORLD_NEIGHBOURS; ++d) {
            int  best  = -1;
            long bestd = 0L;
            int  j;

            for (j = 0; j < (int)o->site_n; ++j) {
                long dx;
                long dy;
                long dd;
                unsigned k;
                int  taken = 0;

                if (j == i) { continue; }
                for (k = 0u; k < d; ++k) {
                    if ((int)o->neighbour[i][k] == j) { taken = 1; }
                }
                if (taken != 0) { continue; }
                dx = (long)o->place[i].x - (long)o->place[j].x;
                dy = (long)o->place[i].y - (long)o->place[j].y;
                dd = (dx * dx) + (dy * dy);
                if ((best < 0) || (dd < bestd)) { best = j; bestd = dd; }
            }
            if (best < 0) { break; }
            o->neighbour[i][d] = (uint8_t)best;
        }
    }
}

/* ---- what can be seen ----------------------------------------------------- */

/* THE ROOT IS TAKEN AT A TENTH OF A METRE.
 *
 * Over whole metres an integer root is FLAT across
 * wide stretches of the range this generator uses: `isqrt(18)` and `isqrt(22)`
 * are both 4, so a colony climbing from most of the way up its 22 m island to
 * the top of it would gain nothing at all, and detail improving "as you see
 * them from higher ground" would be inert at every site under 25 m -- which
 * is most of them. Rooting at decimetres and dividing back is monotone over
 * the whole range, is still ONE integer square root, and is identical at every
 * perfect-square relief, which is where the ten-world table was read. */
uint16_t overworld_eye_reach_dm(uint16_t eye_dm)
{
    return (uint16_t)((unsigned)OW_SIGHT_BASE +
                      (((unsigned)OW_SIGHT_PER *
                        ow_isqrt((uint32_t)eye_dm * 10u)) / 10u));
}

uint16_t overworld_eye_reach(uint16_t eye_m)
{
    return overworld_eye_reach_dm((uint16_t)((unsigned)eye_m * 10u));
}

uint16_t overworld_sight_reach(const site_t *s)
{
    return overworld_eye_reach(s->relief_m);
}

int overworld_in_sight(const overworld_t *o, uint16_t a, uint16_t b)
{
    long dx;
    long dy;
    long reach;

    if ((a >= o->site_n) || (b >= o->site_n) || (a == b)) { return 0; }
    dx = (long)o->place[a].x - (long)o->place[b].x;
    dy = (long)o->place[a].y - (long)o->place[b].y;
    /* SHORE TO SHORE, not centre to centre: what comes over the horizon is the
     * far island's land, and the near one is looked at from its own beach. */
    reach = (long)overworld_sight_reach(&o->site[a]) +
            (long)overworld_sight_reach(&o->site[b]) +
            (long)o->place[a].radius + (long)o->place[b].radius;
    return (((dx * dx) + (dy * dy)) <= (reach * reach)) ? 1 : 0;
}

uint8_t overworld_quality_from(const overworld_t *o, uint16_t home,
                               uint16_t i, uint16_t eye_dm)
{
    long dx;
    long dy;
    long d2;
    long reach;
    long near_;

    if ((home >= o->site_n) || (i >= o->site_n) || (i == home)) {
        return (uint8_t)OVERWORLD_UNKNOWN;
    }
    dx = (long)o->place[home].x - (long)o->place[i].x;
    dy = (long)o->place[home].y - (long)o->place[i].y;
    d2 = (dx * dx) + (dy * dy);
    /* SHORE TO SHORE, `overworld_in_sight`'s own reckoning -- but the near
     * side's horizon is the EYE's and not the island's, because a colony that
     * has not climbed its own hill has not looked from it. */
    reach = (long)overworld_eye_reach_dm(eye_dm) +
            (long)overworld_sight_reach(&o->site[i]) +
            (long)o->place[home].radius + (long)o->place[i].radius;
    if (d2 > (reach * reach)) { return (uint8_t)OVERWORLD_UNKNOWN; }
    near_ = (reach * OW_SKETCH_PCT) / 100L;
    if (d2 <= (near_ * near_)) { return (uint8_t)OVERWORLD_SKETCHED; }
    return (uint8_t)OVERWORLD_GLIMPSED;
}

void overworld_know_from(overworld_t *o, uint16_t home, uint16_t eye_dm)
{
    int i;

    if (home >= o->site_n) { home = 0u; }
    o->home = home;
    for (i = 0; i < (int)o->site_n; ++i) {
        /* THE ISLAND THEY WOKE ON IS NOT CHARTED. They have seen the
         * ground they are standing on; the rest of it is fog. */
        o->know[i] = (i == (int)home)
                       ? (uint8_t)OVERWORLD_GLIMPSED
                       : overworld_quality_from(o, home, (uint16_t)i, eye_dm);
    }
}

/* `[AND IT PREFERS LOW RELIEF, WHICH IS A DEFERRAL AND NOT A TASTE.]`
 *
 * The premise is that EVERY site must
 * carry enough to be worth playing -- "a site with a thin shore is not a
 * POORER site, it is a DIFFERENT GAME, with different resources and pressure
 * coming from somewhere other than the tide". THAT OTHER PRESSURE DOES NOT
 * EXIST yet: measured, 53% of a 40 m site
 * sits in one undifferentiated top band, and the inland taxonomy is
 * deferred. A flat island has the mirror problem from the other end --
 * the tide owns most of its vertical and there is little ground it never
 * reaches.
 *
 * SO THE DEFAULT DROP LANDS WHERE THIS BUILD CAN VOUCH FOR THE GAME: the
 * matrix's ordinary coast, at the relief level derived for the site
 * every number in this project was measured at. THE PLAYER MAY STILL CHOOSE
 * ANY ISLAND -- that is what the chart is for, and a high or flat one plays
 * differently on purpose. What is deferred is only the promise that the
 * unchosen landing is a fair one.
 *
 * THE DEFERRAL LIFTS when the inland taxonomy and the non-tidal pressure land;
 * at that point this preference is the thing to delete, and it is written as
 * one fallback chain so deleting it is one edit. */
/* CAN THIS BUILD FURNISH THIS SITE? Soil between the spring high and the rock,
 * and enough of it -- `worldgen` puts trees only in that window, and the camp
 * is built out of what grows there.
 *
 * FOUR BANDS IS THE SHIPPED ISLAND'S OWN WINDOW (rock at band 12, the spring
 * high at 8), so this is the site every number in the project was measured at
 * used as the floor rather than a threshold chosen to be passed. Measured
 * against what fails it: at seed 77 the drop was landing on a 6 m island with
 * a two-band window, and the harness gave up with "no camp site" -- 107 trees
 * on the whole map and no three-by-three of open ground above the water.
 *
 * IT ASKS `worldgen` RATHER THAN RE-DERIVING, which is why that function
 * stopped being static: two copies of the rock line would drift into a drop
 * that lands colonies on bare rock and nothing would say so. */
#define OW_DROP_SOIL_BANDS 4u   /* the shipped island's window; see above */

static int can_furnish(const site_t *s)
{
    uint16_t rock = worldgen_rock_band(s);

    if (rock <= (uint16_t)s->tide_bands) { return 0; }
    return ((rock - (uint16_t)s->tide_bands) >= (uint16_t)OW_DROP_SOIL_BANDS)
           ? 1 : 0;
}

/* THE PREFERENCE IS A CHAIN AND THE ORDER IS THE ARGUMENT: an ORDINARY coast
 * this build can furnish; failing that, any coast it can furnish; failing
 * that, an ordinary one; failing that, anything. Each fallback gives up one
 * promise and says which. */
uint16_t overworld_drop(const overworld_t *o, uint32_t seed)
{
    rng_t    rng;
    uint16_t best[OVERWORLD_SITES_MAX];
    uint16_t liveable[OVERWORLD_SITES_MAX];
    uint16_t ordinary[OVERWORLD_SITES_MAX];
    int      nb = 0;
    int      nl = 0;
    int      no = 0;
    int      i;

    rng_seed(&rng, (uint64_t)seed, (uint64_t)OW_SEQ_DROP);
    for (i = 0; i < (int)o->site_n; ++i) {
        int common = (o->site[i].rarity == (uint8_t)SITE_RARITY_COMMON);
        int fit    = can_furnish(&o->site[i]);

        if (common != 0) { ordinary[no++] = (uint16_t)i; }
        if (fit != 0)    { liveable[nl++] = (uint16_t)i; }
        if ((common != 0) && (fit != 0)) { best[nb++] = (uint16_t)i; }
    }
    if (nb > 0) { return best[rng_below(&rng, (uint32_t)nb)]; }
    if (nl > 0) { return liveable[rng_below(&rng, (uint32_t)nl)]; }
    if (no > 0) { return ordinary[rng_below(&rng, (uint32_t)no)]; }
    return (uint16_t)rng_below(&rng, (uint32_t)o->site_n);
}

/* ---- the whole thing ------------------------------------------------------ */

void overworld_generate(overworld_t *out, uint32_t seed)
{
    rng_t rng;
    int   want;
    int   n;
    int   i;

    (void)memset(out, 0, sizeof *out);
    out->seed      = seed;
    out->day_ticks = (uint16_t)OVERWORLD_DAY_TICKS;
    rng_seed(&rng, (uint64_t)seed, (uint64_t)OW_SEQ_WORLD);
    gen_seas(out, &rng);
    want = (int)ow_between(&rng, OVERWORLD_ISLANDS_MIN, OVERWORLD_ISLANDS_MAX);
    n = place_islands(out, &rng, want);
    out->site_n = (uint16_t)n;
    for (i = 0; i < n; ++i) {
        gen_site(out, (uint16_t)i);
        out->region[out->place[i].region].site_n =
            (uint8_t)(out->region[out->place[i].region].site_n + 1u);
    }
    gen_neighbours(out);
    /* THE EYE IS ON THE BEACH. A generated world's tick-0 chart is what a
     * colony that has just woken on the shore can see, not what it could see
     * from the top of its island. */
    overworld_know_from(out, overworld_drop(out, seed), 0u);
}

/* ==========================================================================
 * SERIALISATION AND THE FOLD
 *
 * THE BLOCK IS THE ARRAYS' SIZE AND NOT THE WORLD'S, and the reason is the
 * save's own shape rather than laziness: every block in the payload is found
 * by subtracting a FIXED size from the end (`save.h`), so a variable-length
 * block at the end would take that property away from every block in front of
 * it. Unused slots store as zeros and load as zeros.
 *
 * FIELD BY FIELD, LITTLE-ENDIAN, NEVER A STRUCT COPY -- the same argument as
 * `site.h`: a memcpy would put the compiler's padding and the host's byte
 * order into the file AND into the hash, and the two platforms are ARM and
 * x86, which is the divergence `make check-device` exists to catch.
 * ========================================================================== */

#define OW_OFF_REGIONS  16u
#define OW_OFF_RCENTRES (OW_OFF_REGIONS + \
                         ((size_t)OVERWORLD_REGIONS_MAX * (size_t)REGION_STORE_BYTES))
#define OW_OFF_SITES    (OW_OFF_RCENTRES + ((size_t)OVERWORLD_REGIONS_MAX * 4u))
#define OW_OFF_PLACES   (OW_OFF_SITES + \
                         ((size_t)OVERWORLD_SITES_MAX * (size_t)SITE_STORE_BYTES))
#define OW_OFF_NEIGHB   (OW_OFF_PLACES + ((size_t)OVERWORLD_SITES_MAX * 8u))
#define OW_OFF_VISITED  (OW_OFF_NEIGHB + \
                         ((size_t)OVERWORLD_SITES_MAX * (size_t)OVERWORLD_NEIGHBOURS))
#define OW_OFF_KNOW     (OW_OFF_VISITED + (size_t)OVERWORLD_SITES_MAX)
#define OW_OFF_END      (OW_OFF_KNOW + (size_t)OVERWORLD_SITES_MAX)

/* The layout above and the size the header exports are two statements of one
 * thing, so they are checked against each other rather than trusted. */
typedef char tw_ow_store_size_check[(OW_OFF_END == OVERWORLD_STORE_BYTES) ? 1 : -1];

static void ow_put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((unsigned)v >> 8);
}

static uint16_t ow_get16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | (uint16_t)((uint16_t)p[1] << 8));
}

static void ow_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t ow_get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void overworld_store(const overworld_t *o, uint8_t *out)
{
    unsigned i;

    (void)memset(out, 0, OVERWORLD_STORE_BYTES);
    ow_put32(&out[0], o->seed);
    ow_put16(&out[4], o->day_ticks);
    ow_put16(&out[6], o->site_n);
    ow_put16(&out[8], o->region_n);
    ow_put16(&out[10], o->home);
    for (i = 0u; i < OVERWORLD_REGIONS_MAX; ++i) {
        region_store(&o->region[i],
                     &out[OW_OFF_REGIONS + ((size_t)i * (size_t)REGION_STORE_BYTES)]);
        ow_put16(&out[OW_OFF_RCENTRES + ((size_t)i * 4u)], o->region_x[i]);
        ow_put16(&out[OW_OFF_RCENTRES + ((size_t)i * 4u) + 2u], o->region_y[i]);
    }
    for (i = 0u; i < OVERWORLD_SITES_MAX; ++i) {
        uint8_t *p = &out[OW_OFF_PLACES + ((size_t)i * 8u)];
        unsigned d;

        site_store(&o->site[i],
                   &out[OW_OFF_SITES + ((size_t)i * (size_t)SITE_STORE_BYTES)]);
        ow_put16(&p[0], o->place[i].x);
        ow_put16(&p[2], o->place[i].y);
        ow_put16(&p[4], o->place[i].radius);
        p[6] = o->place[i].region;
        p[7] = o->place[i].reserved;
        for (d = 0u; d < OVERWORLD_NEIGHBOURS; ++d) {
            out[OW_OFF_NEIGHB + ((size_t)i * (size_t)OVERWORLD_NEIGHBOURS) + d] =
                o->neighbour[i][d];
        }
        out[OW_OFF_VISITED + i] = o->visited[i];
        out[OW_OFF_KNOW + i]    = o->know[i];
    }
}

int overworld_load(overworld_t *o, const uint8_t *in)
{
    static overworld_t got;   /* 12 KiB: far too big for a handheld's stack */
    unsigned           i;

    (void)memset(&got, 0, sizeof got);
    got.seed      = ow_get32(&in[0]);
    got.day_ticks = ow_get16(&in[4]);
    got.site_n    = ow_get16(&in[6]);
    got.region_n  = ow_get16(&in[8]);
    got.home      = ow_get16(&in[10]);
    /* THE COUNTS ARE CHECKED BEFORE THEY ARE USED AS BOUNDS. A corrupt header
     * claiming 60,000 islands would otherwise walk this loop off the end of
     * the record it is filling. */
    if ((got.site_n == 0u) || (got.site_n > OVERWORLD_SITES_MAX))     { return 0; }
    if ((got.region_n == 0u) || (got.region_n > OVERWORLD_REGIONS_MAX)) { return 0; }
    for (i = 0u; i < (unsigned)got.region_n; ++i) {
        if (region_load(&got.region[i],
                        &in[OW_OFF_REGIONS +
                            ((size_t)i * (size_t)REGION_STORE_BYTES)]) == 0) {
            return 0;
        }
        got.region_x[i] = ow_get16(&in[OW_OFF_RCENTRES + ((size_t)i * 4u)]);
        got.region_y[i] = ow_get16(&in[OW_OFF_RCENTRES + ((size_t)i * 4u) + 2u]);
    }
    for (i = 0u; i < (unsigned)got.site_n; ++i) {
        const uint8_t *p = &in[OW_OFF_PLACES + ((size_t)i * 8u)];
        unsigned       d;

        if (site_load(&got.site[i],
                      &in[OW_OFF_SITES +
                          ((size_t)i * (size_t)SITE_STORE_BYTES)]) == 0) {
            return 0;
        }
        got.place[i].x        = ow_get16(&p[0]);
        got.place[i].y        = ow_get16(&p[2]);
        got.place[i].radius   = ow_get16(&p[4]);
        got.place[i].region   = p[6];
        got.place[i].reserved = p[7];
        for (d = 0u; d < OVERWORLD_NEIGHBOURS; ++d) {
            got.neighbour[i][d] =
                in[OW_OFF_NEIGHB + ((size_t)i * (size_t)OVERWORLD_NEIGHBOURS) + d];
        }
        got.visited[i] = in[OW_OFF_VISITED + i];
        got.know[i]    = in[OW_OFF_KNOW + i];
    }
    /* The slots past `site_n` stay as the memset left them -- zeros, which is a
     * real island index rather than the no-neighbour sentinel. Nothing reads
     * them: every loop here and in `overworld_check` is bounded by `site_n`,
     * and the generator rewrites the whole neighbour table before use. */
    if (overworld_check(&got) != SITE_OK) { return 0; }
    *o = got;
    return 1;
}

/* THE FOLD. Over the same bytes the file carries, a record at a time, so no
 * 12 KiB buffer is needed and the hash and the save cannot disagree about what
 * a world IS. */
static uint32_t ow_fnv(uint32_t h, const uint8_t *b, size_t n)
{
    size_t i;

    for (i = 0u; i < n; ++i) {
        h ^= (uint32_t)b[i];
        h *= OW_FNV_PRIME;
    }
    return h;
}

uint32_t overworld_hash(const overworld_t *o)
{
    uint32_t h = OW_FNV_OFFSET;
    uint8_t  rec[SITE_STORE_BYTES];
    uint8_t  head[12];
    unsigned i;

    ow_put32(&head[0], o->seed);
    ow_put16(&head[4], o->day_ticks);
    ow_put16(&head[6], o->site_n);
    ow_put16(&head[8], o->region_n);
    ow_put16(&head[10], o->home);
    h = ow_fnv(h, head, sizeof head);
    for (i = 0u; i < (unsigned)o->region_n; ++i) {
        region_store(&o->region[i], rec);
        h = ow_fnv(h, rec, (size_t)REGION_STORE_BYTES);
        ow_put16(&rec[0], o->region_x[i]);
        ow_put16(&rec[2], o->region_y[i]);
        h = ow_fnv(h, rec, 4u);
    }
    for (i = 0u; i < (unsigned)o->site_n; ++i) {
        site_store(&o->site[i], rec);
        h = ow_fnv(h, rec, (size_t)SITE_STORE_BYTES);
        ow_put16(&rec[0], o->place[i].x);
        ow_put16(&rec[2], o->place[i].y);
        ow_put16(&rec[4], o->place[i].radius);
        rec[6] = o->place[i].region;
        rec[7] = o->know[i];
        rec[8] = o->neighbour[i][0];
        rec[9] = o->neighbour[i][1];
        rec[10] = o->neighbour[i][2];
        rec[11] = o->neighbour[i][3];
        h = ow_fnv(h, rec, 12u);
    }
    return h;
}
