/* THE GENERATOR, checked against the things it is allowed to produce.
 *
 * Every criterion here is written so it could FAIL. The one that would
 * otherwise fill itself in whatever happened is DETERMINISM -- "the same seed
 * gives the same world" passes trivially if the generator is a constant -- so
 * it is paired with its control: different seeds must give different worlds,
 * and the ten-seed sweep below would show a generator that had stopped
 * generating.
 *
 * TEN SEEDS RATHER THAN ONE, because almost everything asserted here is a
 * property of a DISTRIBUTION -- that no excluded cell is ever drawn, that no
 * two islands overlap, that every sea holds an island -- and one world is a
 * lead, not a premise. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "overworld.h"
#include "site.h"
#include "tide.h"
#include "world.h"
#include "rockshore.h"
#include "worldgen.h"

static overworld_t g_a;   /* 12 KiB each: too big for a test's stack */
static overworld_t g_b;

static const uint32_t SEEDS[10] = {
    1234u, 77u, 7u, 42u, 5u, 218u, 99u, 1000u, 31337u, 2u
};

static int fail(const char *what, uint32_t seed)
{
    (void)printf("  test_overworld: FAIL -- %s (seed %lu)\n", what,
                 (unsigned long)seed);
    return 1;
}

/* ONE SEED, ONE WORLD -- and its control, that two seeds are two worlds.
 * Without the second half the first passes on a generator that returns the
 * same archipelago for every seed, which is the likelier defect. */
static int crit_deterministic(void)
{
    int k;

    for (k = 0; k < 10; ++k) {
        overworld_generate(&g_a, SEEDS[k]);
        overworld_generate(&g_b, SEEDS[k]);
        if (overworld_hash(&g_a) != overworld_hash(&g_b)) {
            return fail("the same seed gave two worlds", SEEDS[k]);
        }
        if (memcmp(&g_a, &g_b, sizeof g_a) != 0) {
            return fail("the same seed gave two records the hash cannot tell apart",
                        SEEDS[k]);
        }
    }
    overworld_generate(&g_a, 1234u);
    overworld_generate(&g_b, 1235u);
    if (overworld_hash(&g_a) == overworld_hash(&g_b)) {
        return fail("two seeds gave one world", 1234u);
    }
    /* AND THE PER-SITE SEED IS WHAT MAKES ONE ISLAND REGENERABLE. Two islands
     * in one world must not share a seed, or regenerating one is regenerating
     * the other. */
    {
        int i;
        int j;

        overworld_generate(&g_a, 1234u);
        for (i = 0; i < (int)g_a.site_n; ++i) {
            for (j = i + 1; j < (int)g_a.site_n; ++j) {
                if (g_a.site[i].seed == g_a.site[j].seed) {
                    return fail("two islands share a seed", 1234u);
                }
            }
        }
    }
    return 0;
}

/* EVERY GENERATED SITE PASSES ITS OWN PREDICATE, and so does every sea and
 * the world record around them. `site_check` is what refuses a site under
 * water; a generator that produced one would be handing the run a
 * place that cannot exist. */
static int crit_predicate(void)
{
    int k;

    for (k = 0; k < 10; ++k) {
        int i;

        overworld_generate(&g_a, SEEDS[k]);
        if (overworld_check(&g_a) != SITE_OK) {
            (void)printf("    %s\n", site_check_name(overworld_check(&g_a)));
            return fail("the generated world fails its own check", SEEDS[k]);
        }
        for (i = 0; i < (int)g_a.site_n; ++i) {
            if (site_check(&g_a.site[i]) != SITE_OK) {
                return fail("a generated site fails site_check", SEEDS[k]);
            }
            if (g_a.site[i].relief_m <= g_a.site[i].tide_range_m) {
                return fail("a generated site is under water", SEEDS[k]);
            }
            if (g_a.site[i].index != (uint16_t)i) {
                return fail("a site does not know its own index", SEEDS[k]);
            }
        }
    }
    return 0;
}

/* THE COUNTS, and every sea holds at least one island. A sea with none
 * is a tide and a name attached to empty water: the chart would draw it and
 * the player could never reach it. */
static int crit_counts(void)
{
    int k;

    for (k = 0; k < 10; ++k) {
        int count[OVERWORLD_REGIONS_MAX];
        int i;

        overworld_generate(&g_a, SEEDS[k]);
        if ((g_a.region_n < OVERWORLD_SEAS_MIN) ||
            (g_a.region_n > OVERWORLD_SEAS_MAX)) {
            return fail("the sea count is outside the few intended", SEEDS[k]);
        }
        if ((g_a.site_n < OVERWORLD_ISLANDS_MIN) ||
            (g_a.site_n > OVERWORLD_ISLANDS_MAX)) {
            return fail("the island count is outside the intended 30-60", SEEDS[k]);
        }
        for (i = 0; i < (int)g_a.region_n; ++i) { count[i] = 0; }
        for (i = 0; i < (int)g_a.site_n; ++i) {
            count[g_a.place[i].region]++;
        }
        for (i = 0; i < (int)g_a.region_n; ++i) {
            if (count[i] == 0) { return fail("a sea holds no island", SEEDS[k]); }
            if (count[i] != (int)g_a.region[i].site_n) {
                return fail("a sea's island count disagrees with the places",
                            SEEDS[k]);
            }
        }
    }
    return 0;
}

/* NO TWO ISLANDS OVERLAP. Coasts must have water between them or the chart
 * draws one blot and the archipelago stops being a set of places. */
static int crit_no_overlap(void)
{
    int k;

    for (k = 0; k < 10; ++k) {
        int i;

        overworld_generate(&g_a, SEEDS[k]);
        for (i = 0; i < (int)g_a.site_n; ++i) {
            int j;

            if ((g_a.place[i].x >= (uint16_t)OVERWORLD_MAP_W) ||
                (g_a.place[i].y >= (uint16_t)OVERWORLD_MAP_H)) {
                return fail("an island sits off the sheet", SEEDS[k]);
            }
            for (j = i + 1; j < (int)g_a.site_n; ++j) {
                long dx  = (long)g_a.place[i].x - (long)g_a.place[j].x;
                long dy  = (long)g_a.place[i].y - (long)g_a.place[j].y;
                long sum = (long)g_a.place[i].radius + (long)g_a.place[j].radius;

                if (((dx * dx) + (dy * dy)) <= (sum * sum)) {
                    return fail("two islands overlap", SEEDS[k]);
                }
            }
        }
    }
    return 0;
}

/* THE MATRIX'S EXCLUSIONS NEVER APPEAR, AND THE RARITY IS THE CELL'S.
 *
 * THE TABLE IS ASKED THROUGH ITS OWN LOOKUP rather than copied here: a second
 * copy of 84 cells in a test is a copy that agrees with the sampler until
 * somebody edits one of them. And the SITE'S CLIMATE MUST BE ITS SEA'S:
 * the climate band is a region property, so a site whose sampled axes classify
 * elsewhere would mean the sampler drew outside the box it was given.
 *
 * THE BORE EXCLUSION RIDES HERE TOO: no bore except where the range is large
 * in a narrowing channel. The barrier ceiling that stood beside it dropped
 * cells the table keeps, so a barrier coast on a sea over 4 m is now required
 * to appear, not forbidden. */
static int crit_exclusions(void)
{
    int k;
    int bores = 0;
    int macro_barriers = 0;

    for (k = 0; k < 10; ++k) {
        int i;

        overworld_generate(&g_a, SEEDS[k]);
        for (i = 0; i < (int)g_a.site_n; ++i) {
            const site_t   *s = &g_a.site[i];
            const region_t *r = &g_a.region[g_a.place[i].region];
            site_basin_region_t   b = site_basin_region(s);
            site_relief_level_t   l = site_relief_level(s);
            site_climate_region_t c = site_climate_region(s);
            uint8_t rating;

            if ((uint8_t)c != r->climate) {
                return fail("a site's climate is not its sea's", SEEDS[k]);
            }
            rating = overworld_cell_rating(b, c, l);
            if (rating == (uint8_t)OVERWORLD_CELL_X) {
                return fail("a site was drawn from an excluded cell", SEEDS[k]);
            }
            if (s->rarity != rating) {
                return fail("a site's rarity is not its cell's rating", SEEDS[k]);
            }
            if ((s->tide_range_m > 4u) &&
                ((b == SITE_BASIN_WAVE_TIDE) || (b == SITE_BASIN_RIVER_WAVE))) {
                macro_barriers++;
            }
            if (site_has_bore(s) != 0) {
                bores++;
                if (s->tide_range_m <= 6u) {
                    return fail("a bore where the range is small", SEEDS[k]);
                }
                if ((b != SITE_BASIN_TIDE) && (b != SITE_BASIN_RIVER_TIDE)) {
                    return fail("a bore without a narrowing channel", SEEDS[k]);
                }
            }
        }
    }
    /* THE NEGATIVE CONTROL FOR THE BORE RULE. Without this the two refusals
     * above fill themselves in on a world where no site ever qualifies -- a
     * rule that guards nothing reads exactly like a rule that holds. */
    if (bores == 0) {
        return fail("no site in ten worlds qualifies for a bore, so the rule "
                    "guarding them was never exercised", 0u);
    }
    if (macro_barriers == 0) {
        return fail("no barrier coast on a sea over 4 m in ten worlds", 0u);
    }
    return 0;
}

/* THE FIRST MORNING.
 *
 * THIS USED TO ASSERT THE OPPOSITE OF WHAT IT NOW ASSERTS. It read "home is
 * CHARTED", which is exactly what must not happen -- a colony that woke here
 * this morning knowing the coast, the creeks, the resources and the tide. Home
 * is GLIMPSED: they have seen where they are standing.
 *
 * The rest is checked against the QUALITY RULE itself rather than against a
 * count, so a change to the rule cannot make the knowledge and the rule
 * disagree -- and the eye is zero, because on the first morning nobody has
 * climbed anything. */
static int crit_knowledge(void)
{
    int k;
    int any_seen    = 0;
    int any_unknown = 0;
    int climb_helps = 0;

    for (k = 0; k < 10; ++k) {
        int i;

        overworld_generate(&g_a, SEEDS[k]);
        if (g_a.know[g_a.home] != (uint8_t)OVERWORLD_GLIMPSED) {
            return fail("the island the colony woke on is not glimpsed", SEEDS[k]);
        }
        for (i = 0; i < (int)g_a.site_n; ++i) {
            uint8_t want;
            uint8_t high;

            if (i == (int)g_a.home) { continue; }
            want = overworld_quality_from(&g_a, g_a.home, (uint16_t)i, 0u);
            if (g_a.know[i] != want) {
                return fail("an island's quality is not the rule's answer",
                            SEEDS[k]);
            }
            if (want != (uint8_t)OVERWORLD_UNKNOWN) { any_seen = 1; }
            else                                    { any_unknown = 1; }
            /* HIGHER GROUND MUST BUY SOMETHING, or the ladder has one
             * rung and relief governs nothing. Looking from the top of the
             * home island is the most a colony can ever manage. */
            high = overworld_quality_from(&g_a, g_a.home, (uint16_t)i,
                                          (uint16_t)(g_a.site[g_a.home].relief_m * 10u));
            if (high < want) {
                return fail("climbing made an island LESS known", SEEDS[k]);
            }
            if (high > want) { climb_helps = 1; }
        }
    }
    /* Each end must occur somewhere, or "the shapes you can see from your
     * shore" is an empty promise at one end or charting is pointless at the
     * other. */
    if (any_seen == 0)    { return fail("no world sights anything from home", 0u); }
    if (any_unknown == 0) { return fail("no world leaves anything unknown", 0u); }
    if (climb_helps == 0) {
        return fail("no world's high ground reveals anything the shore does not",
                    0u);
    }
    return 0;
}

/* THE WORLD SURVIVES THE FILE. A round trip that changes nothing, and a
 * corrupted one that is refused -- the second is what makes the first a
 * result: `site_load`'s own lesson, that round-tripping is not validation. */
static int crit_roundtrip(void)
{
    static uint8_t buf[OVERWORLD_STORE_BYTES];
    int k;

    for (k = 0; k < 10; ++k) {
        overworld_generate(&g_a, SEEDS[k]);
        overworld_store(&g_a, buf);
        if (overworld_load(&g_b, buf) == 0) {
            return fail("a stored world would not load", SEEDS[k]);
        }
        if (overworld_hash(&g_a) != overworld_hash(&g_b)) {
            return fail("the world changed shape in the file", SEEDS[k]);
        }
        if (g_b.site_n != g_a.site_n) { return fail("islands lost in the file", SEEDS[k]); }
        if (g_b.home != g_a.home)     { return fail("home lost in the file", SEEDS[k]); }
    }
    overworld_generate(&g_a, 1234u);
    overworld_store(&g_a, buf);
    buf[6] = 0xFFu;   /* an island count no record can hold */
    buf[7] = 0xFFu;
    if (overworld_load(&g_b, buf) != 0) {
        return fail("a corrupt island count was accepted", 1234u);
    }
    overworld_store(&g_a, buf);
    buf[16u + 6u] = 0xFFu;   /* the first sea's tidal range, out of bounds */
    buf[16u + 7u] = 0xFFu;
    if (overworld_load(&g_b, buf) != 0) {
        return fail("a sea with an impossible tide was accepted", 1234u);
    }
    return 0;
}

/* THE DEFAULT DROP IS A PLACE THE BUILD CAN VOUCH FOR, and it is the same
 * island every time for a seed.
 *
 * THE ASSERTION IS THE PREFERENCE CHAIN AND NOT ITS FIRST LINK, because the
 * chain is the rule: an ORDINARY coast this build can furnish, failing that
 * any coast it can furnish, failing that an ordinary one. Asserting only
 * "common" would fail on a world with no common island a colony could live on
 * -- which seed 77 is -- and asserting only "furnishable" would pass on a drop
 * that had quietly stopped preferring the ordinary. So each link is checked
 * against whether the world HAD anything better.
 *
 * `worldgen_rock_band` is asked here for the same reason the drop asks it:
 * a second copy of the soil-window derivation in a test is a copy that agrees
 * until somebody edits one of them. */
static int furnishable(const site_t *s)
{
    uint16_t rock = worldgen_rock_band(s);

    return ((rock > (uint16_t)s->tide_bands) &&
            (((unsigned)rock - (unsigned)s->tide_bands) >= 4u)) ? 1 : 0;
}

static int crit_drop(void)
{
    int k;
    int fell_back = 0;

    for (k = 0; k < 10; ++k) {
        uint16_t a;
        uint16_t b;
        int      any_both = 0;
        int      any_fit  = 0;
        int      i;

        overworld_generate(&g_a, SEEDS[k]);
        a = overworld_drop(&g_a, SEEDS[k]);
        b = overworld_drop(&g_a, SEEDS[k]);
        if (a != b)               { return fail("the drop is not a function", SEEDS[k]); }
        if (a >= g_a.site_n)      { return fail("the drop is off the world", SEEDS[k]); }
        for (i = 0; i < (int)g_a.site_n; ++i) {
            int fit    = furnishable(&g_a.site[i]);
            int common = (g_a.site[i].rarity == (uint8_t)SITE_RARITY_COMMON);

            if (fit != 0)                  { any_fit = 1; }
            if ((fit != 0) && (common != 0)) { any_both = 1; }
        }
        if ((any_both != 0) &&
            ((furnishable(&g_a.site[a]) == 0) ||
             (g_a.site[a].rarity != (uint8_t)SITE_RARITY_COMMON))) {
            return fail("the world had an ordinary liveable coast and the drop "
                        "did not take it", SEEDS[k]);
        }
        if ((any_both == 0) && (any_fit != 0)) {
            fell_back = 1;
            if (furnishable(&g_a.site[a]) == 0) {
                return fail("the world had a liveable coast and the drop did "
                            "not take it", SEEDS[k]);
            }
        }
    }
    /* Recorded rather than asserted: whether any of the ten worlds needed the
     * second link is a property of the weights, not a rule. */
    (void)printf("  test_overworld (drop): the ordinary-and-liveable link "
                 "served %s worlds\n", (fell_back != 0) ? "most" : "all ten");
    return 0;
}

/* EVERY ISLAND THE GENERATOR OFFERS CAN BE FURNISHED, and THE CHART
 * IS NOT LYING ABOUT IT.
 *
 * These two are the only criteria here that BUILD the islands, and that is the
 * point of them. Everything above asks whether the RECORD is legal; a record
 * can be perfectly legal and describe a place with thirteen tiles of clay on
 * it. The generator is the only witness to what an island actually holds, so
 * these two call it.
 *
 * The first is the playability floor's first clause, and it is asked of the
 * ground rather than of the record: every island holds at least the first
 * camp's bill of clay, reed, timber and stone. The second clause -- that the
 * leader wakes within reach of it -- is `worldgen_floor_report`, asked here
 * too.
 *
 * BOTH CLAUSES ARE ASKED ONLY OF ISLANDS WHOSE RELIEF HOLDS A CAMP. The
 * sampler no longer withholds a relief level whose top is below the camp
 * floor, so a flat island on a large tide is offered even though its dry
 * ground is too thin; those are built, counted and printed, not failed. The
 * restored cells are reported rather than filtered out again.
 *
 * The chart check is what keeps `worldgen_yield`'s MEASURED CUTS from going
 * stale. It is a SEPARATION test and not an accuracy one, which is the honest
 * form: the cuts claim that PLENTY islands hold more than LITTLE ones, so the
 * test asserts that the two groups' means are apart by a real margin. A cut
 * that stopped meaning anything -- the generator changed under it -- collapses
 * that gap and fails here rather than in a player's landing choice.
 *
 * A hundred and twenty islands, not six hundred: the sweep in `tools/resprobe` is the wide
 * instrument and this is the tripwire. */
#define YIELD_ISLANDS 120

static world_t g_w;   /* 139 KiB: a file static for the same reason as g_a */

/* TRIPWIRE: DOES THE TIDE STILL HAVE TEETH -- is there ground the
 * spring high floods that is far enough from ground it never reaches for a
 * colonist to be cut off on it?
 *
 * IT EXISTS BECAUSE THE ABSENCE OF THIS WAS INVISIBLE FOR A WHOLE CHUNK. The
 * resource-density work took the flats down to a ribbon -- no covered tile
 * more than seven from safety at any site in the space -- and nothing failed,
 * because nothing asked. `tools/flatsprobe` is the wide instrument and this is
 * the tripwire, the same division `crit_floor_and_chart` already draws with
 * `tools/resprobe`.
 *
 * `FAR_TILES` and the share are both well under what is measured (15 tiles,
 * 43% of islands over 2,000), because a tripwire that sits at the measurement
 * fails on noise. It is asking whether the teeth are THERE, not how sharp.
 *
 * IT CARRIES ITS OWN NEGATIVE CONTROL, because "52 of 120" proves nothing
 * unless the other side is reachable: with `TW_SHORE_G_BASE` set to 400 --
 * a gradient steep enough to put the marsh straight back on its shelf -- this
 * reports 0 of 120, furthest 14, and fails. Run before it was believed. */
#define FAR_TILES 15
#define TEETH_PCT 20

static uint8_t g_wet[WORLD_CELLS];
static int32_t g_q[WORLD_CELLS];
static int32_t g_d[WORLD_CELLS];

/* The furthest a tile the spring high floods stands from ground it never
 * reaches, over walkable ground: a BFS out of safety, all sources at once. */
static int furthest_from_safety(const world_t *w)
{
    int head = 0;
    int tail = 0;
    int worst = 0;
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        g_d[i] = -1;
        if (!world_is_walkable(w, i))                       { continue; }
        if (world_band(w, i) < (uint16_t)w->site.tide_bands) { continue; }
        g_d[i] = 0;
        g_q[tail] = (int32_t)i;
        tail++;
    }
    while (head < tail) {
        int idx = (int)g_q[head];
        int col = idx % WORLD_W;
        int row = idx / WORLD_W;
        int k;

        head++;
        for (k = 0; k < 4; ++k) {
            int nc = col + ((k == 2) ? -1 : ((k == 3) ? 1 : 0));
            int nr = row + ((k == 0) ? -1 : ((k == 1) ? 1 : 0));
            int n;

            if ((nc < 0) || (nr < 0) || (nc >= WORLD_W) || (nr >= WORLD_H)) { continue; }
            n = world_idx(nc, nr);
            if (g_d[n] >= 0)              { continue; }
            if (!world_is_walkable(w, n)) { continue; }
            g_d[n] = g_d[idx] + 1;
            g_q[tail] = (int32_t)n;
            tail++;
        }
    }
    /* Only ground the sea can FLOW onto: a low pocket it cannot reach is not
     * danger, which was the first draft of `drown`'s mistake. */
    tide_water_reaches(w, (uint8_t)w->site.tide_bands, g_wet);
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (g_wet[i] == 0u)                                  { continue; }
        if (!world_is_walkable(w, i))                        { continue; }
        if (world_band(w, i) >= (uint16_t)w->site.tide_bands) { continue; }
        if ((int)g_d[i] > worst) { worst = (int)g_d[i]; }
    }
    return worst;
}

static int camp_bill(int res)
{
    switch (res) {
    case SITE_RES_CLAY:  return 3;   /* 9 clay at 3 a bed */
    case SITE_RES_REED:  return 3;   /* 9 reed at 3 a stand */
    case SITE_RES_WOOD:  return 4;   /* 12 wood at 3 a tree */
    default:             return 3;   /* 3 stone at 1 a face */
    }
}

static int count_res(const world_t *w, int res)
{
    int n = 0;
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        switch (res) {
        case SITE_RES_CLAY:  n += (w->kind[i] == (uint8_t)K_VEIN) ? 1 : 0;      break;
        case SITE_RES_REED:  n += (w->prop[i] == (uint8_t)PROP_REEDS) ? 1 : 0;  break;
        case SITE_RES_WOOD:  n += (w->prop[i] == (uint8_t)PROP_TREE) ? 1 : 0;   break;
        default:             n += (w->kind[i] == (uint8_t)K_WALL) ? 1 : 0;      break;
        }
    }
    return n;
}

static int crit_floor_and_chart(void)
{
    static const int RES[4] = {
        SITE_RES_CLAY, SITE_RES_REED, SITE_RES_WOOD, SITE_RES_STONE
    };
    long little_sum[4] = { 0, 0, 0, 0 };
    long plenty_sum[4] = { 0, 0, 0, 0 };
    int  little_n[4]   = { 0, 0, 0, 0 };
    int  plenty_n[4]   = { 0, 0, 0, 0 };
    int  built = 0;
    int  start_quarter[4] = { 0, 0, 0, 0 };
    int  teeth = 0;
    int  far_worst = 0;
    int  thin = 0;
    int  thin_short = 0;
    int  k;

    for (k = 0; (k < 10) && (built < YIELD_ISLANDS); ++k) {
        int i;

        overworld_generate(&g_a, SEEDS[k]);
        for (i = 0; (i < (int)g_a.site_n) && (built < YIELD_ISLANDS); ++i) {
            const site_t   *s  = &g_a.site[i];
            const region_t *rg = &g_a.region[g_a.place[i].region];
            uint16_t        reach = 0u;
            uint16_t        worst = 0u;
            int             r;

            if (s->cycle_ticks != ((s->tide_type == (uint8_t)SITE_TIDE_DIURNAL) ? 12420u : 6210u)) {
                return fail("a site's cycle is not its regime's share of the lunar day", SEEDS[k]);
            }
            /* EACH ISLAND'S TIDE STARTS AT ITS OWN TIME OF DAY, spread over the
             * whole cycle, and within it. */
            {
                uint32_t start = site_tide_start_phase(s);

                if (start >= (uint32_t)s->cycle_ticks) {
                    return fail("a tide starts past the end of its own cycle", SEEDS[k]);
                }
                start_quarter[(start * 4u) / (uint32_t)s->cycle_ticks]++;
            }
            arena_reset();
            if (!world_init(&g_w, s->seed)) { return fail("arena too small", SEEDS[k]); }
            if (world_set_site(&g_w, s, rg) != SITE_OK) {
                return fail("the generator offered a site world_set_site refuses",
                            SEEDS[k]);
            }
            worldgen_build(&g_w);
            worldgen_floor_report(&reach, &worst);
            if (site_holds_camp(s) == 0) {
                int short_of = (worst > reach) ? 1 : 0;

                for (r = 0; r < 4; ++r) {
                    if (count_res(&g_w, RES[r]) < camp_bill(RES[r])) { short_of = 1; }
                }
                thin++;
                thin_short += short_of;
                built++;
                continue;
            }
            if (worst > reach) {
                (void)printf("    island %d of seed %lu: worst walk %u, reach %u\n",
                             i, (unsigned long)SEEDS[k], (unsigned)worst,
                             (unsigned)reach);
                return fail("an offered island wakes the leader out of reach of "
                            "the camp's bill", SEEDS[k]);
            }
            for (r = 0; r < 4; ++r) {
                int n = count_res(&g_w, RES[r]);

                if (n < camp_bill(RES[r])) {
                    (void)printf("    island %d of seed %lu: resource bit %d, "
                                 "%d tiles, bill %d\n", i, (unsigned long)SEEDS[k],
                                 RES[r], n, camp_bill(RES[r]));
                    return fail("an offered island holds less than the first "
                                "camp's bill", SEEDS[k]);
                }
                if (worldgen_yield(s, (uint8_t)RES[r]) == WORLDGEN_YIELD_PLENTY) {
                    plenty_sum[r] += n;
                    plenty_n[r]++;
                } else {
                    little_sum[r] += n;
                    little_n[r]++;
                }
            }
            {
                int far = furthest_from_safety(&g_w);

                if (far > far_worst)  { far_worst = far; }
                if (far >= FAR_TILES) { teeth++; }
            }
            built++;
        }
    }
    if (built < YIELD_ISLANDS) { return fail("too few islands to judge", 0u); }
    for (k = 0; k < 4; ++k) {
        if (start_quarter[k] == 0) { return fail("no island's tide starts in this quarter of the cycle", 0u); }
    }
    (void)printf("  test_overworld (teeth): %d of %d islands hold flats %d+ "
                 "tiles from ground the spring tide never reaches; furthest "
                 "%d\n", teeth, built, FAR_TILES, far_worst);
    if (teeth < ((built * TEETH_PCT) / 100)) {
        return fail("THE FLATS HAVE LOST THEIR TEETH -- too few islands hold "
                    "ground far enough from safety to drown anyone", 0u);
    }
    for (k = 0; k < 4; ++k) {
        long lo;
        long hi;

        if ((little_n[k] == 0) || (plenty_n[k] == 0)) {
            /* Not a failure: these ten worlds need not contain both classes of
             * every resource. Said out loud so an empty class is not read as a
             * passing test. */
            (void)printf("    resource bit %d: only one yield class in these "
                         "worlds (%d little, %d plenty)\n",
                         RES[k], little_n[k], plenty_n[k]);
            continue;
        }
        lo = little_sum[k] / (long)little_n[k];
        hi = plenty_sum[k] / (long)plenty_n[k];
        (void)printf("    resource bit %d: LITTLE mean %ld (%d), PLENTY mean "
                     "%ld (%d)\n", RES[k], lo, little_n[k], hi, plenty_n[k]);
        if (hi <= ((lo * 3) / 2)) {
            return fail("the chart's PLENTY and LITTLE no longer separate -- "
                        "worldgen_yield's cuts are stale", 0u);
        }
    }
    (void)printf("  test_overworld (floor): %d islands built; every one whose "
                 "relief holds a camp holds its bill within reach of the "
                 "wake\n", built);
    (void)printf("  test_overworld (floor): %d islands below the camp floor, "
                 "%d of them short of the bill or out of its reach\n",
                 thin, thin_short);
    return 0;
}

/* The ten-world table for judging the overworld weights.
 * Printed rather than asserted: it is what a person reads to see whether the
 * weights produce a world worth living in, which no threshold can answer. */
static void report(void)
{
    int k;

    (void)printf("  test_overworld: seed    hash     seas islands  C/U/R     "
                 "range  relief  sighted  home\n");
    for (k = 0; k < 10; ++k) {
        int c = 0;
        int u = 0;
        int r = 0;
        int sighted = 0;
        int rlo = 99;
        int rhi = 0;
        int elo = 999;
        int ehi = 0;
        int i;

        overworld_generate(&g_a, SEEDS[k]);
        for (i = 0; i < (int)g_a.site_n; ++i) {
            const site_t *s = &g_a.site[i];

            if (s->rarity == (uint8_t)SITE_RARITY_COMMON)        { c++; }
            else if (s->rarity == (uint8_t)SITE_RARITY_UNCOMMON) { u++; }
            else                                                 { r++; }
            if (g_a.know[i] != (uint8_t)OVERWORLD_UNKNOWN)       { sighted++; }
            if ((int)s->tide_range_m < rlo) { rlo = (int)s->tide_range_m; }
            if ((int)s->tide_range_m > rhi) { rhi = (int)s->tide_range_m; }
            if ((int)s->relief_m < elo)     { elo = (int)s->relief_m; }
            if ((int)s->relief_m > ehi)     { ehi = (int)s->relief_m; }
        }
        (void)printf("                  %-7lu %08X  %d   %2d     %2d/%2d/%2d  "
                     "%d-%2dm  %2d-%2dm    %2d    %s %s %um/%um\n",
                     (unsigned long)SEEDS[k], overworld_hash(&g_a),
                     (int)g_a.region_n, (int)g_a.site_n, c, u, r,
                     rlo, rhi, elo, ehi, sighted,
                     site_basin_name(site_basin_region(&g_a.site[g_a.home])),
                     site_relief_name(site_relief_level(&g_a.site[g_a.home])),
                     (unsigned)g_a.site[g_a.home].relief_m,
                     (unsigned)g_a.site[g_a.home].tide_range_m);
    }
}

/* THE KELP SHELF. Only on HIGH-relief STRAND or CONTESTED SHORE cells
 * of a glacial or volcanic sea, with the documented surf and hard ground;
 * every other island hears as this coast does. One kelp island is built:
 * its slick rock is ground the spring tide reaches, a step onto it costs
 * the slick tax, rebuilding the ground class gives the same map, and the
 * island passes the camp test. */
static int crit_kelp(void)
{
    int kelp = 0;
    int built = 0;
    int k;

    for (k = 0; k < 10; ++k) {
        int i;

        overworld_generate(&g_a, SEEDS[k]);
        for (i = 0; i < (int)g_a.site_n; ++i) {
            const site_t   *s  = &g_a.site[i];
            const region_t *rg = &g_a.region[g_a.place[i].region];
            int             j;
            int             slick = 0;

            if (!site_kelp_shelf(s)) {
                if (s->ambient_db != (uint8_t)SITE_DEF_AMBIENT_DB) {
                    return fail("kelp: a plain island hears as this coast", SEEDS[k]);
                }
                /* Hard exactly when its sand and mud outweigh rock and peat. */
                {
                    unsigned fines = (unsigned)(site_substrate_share(s, SITE_SUB_SAND) +
                                     site_substrate_share(s, SITE_SUB_MUD));
                    unsigned firm  = (unsigned)(site_substrate_share(s, SITE_SUB_ROCK) +
                                     site_substrate_share(s, SITE_SUB_PEAT));

                    if ((site_ground(s) == SITE_GROUND_HARD) != (fines > firm)) {
                        return fail("kelp: a plain island is hard ground only if flats", SEEDS[k]);
                    }
                }
                continue;
            }
            kelp++;
            if ((site_relief_level(s) != SITE_RELIEF_HIGH) ||
                ((site_basin_region(s) != SITE_BASIN_WAVE) &&
                 (site_basin_region(s) != SITE_BASIN_MIXED)) ||
                ((rg->origin != (uint8_t)REGION_ORIGIN_GLACIAL) &&
                 (rg->origin != (uint8_t)REGION_ORIGIN_VOLCANIC))) {
                return fail("kelp: a kelp shelf off its cell", SEEDS[k]);
            }
            if ((s->ambient_db != (uint8_t)SITE_KELP_AMBIENT_DB) ||
                (site_earshot_day(s, SITE_DAY_WINDY) != 1)) {
                return fail("kelp: the shelf's rough surf is 78 dB and earshot 1", SEEDS[k]);
            }
            if (built != 0) { continue; }
            built = 1;
            arena_reset();
            if (!world_init(&g_w, SEEDS[k])) { return fail("kelp: arena", SEEDS[k]); }
            if (world_set_site(&g_w, s, rg) != SITE_OK) {
                return fail("kelp: the site installs", SEEDS[k]);
            }
            worldgen_build(&g_w);
            for (j = 0; j < WORLD_CELLS; ++j) {
                if (!world_slick_rock(&g_w, j)) { continue; }
                slick++;
                if (world_band(&g_w, j) >= (uint16_t)g_w.site.tide_bands) {
                    return fail("kelp: slick rock above the spring high", SEEDS[k]);
                }
                if ((world_water_depth(&g_w, j) == 0u) &&
                    (sim_water_effect(&g_w, j).move_mult != (uint8_t)SIM_SLICK_MOVE_MULT)) {
                    return fail("kelp: a dry step onto slick rock pays the slick tax", SEEDS[k]);
                }
            }
            if (slick == 0) { return fail("kelp: the shelf has slick rock", SEEDS[k]); }
            /* A rocky shore, not a mudflat in rock colours. No creeks;
             * bare rock above the weed walks as open ground; a cliff; sand in
             * one or two coves; a platform 20-60 tiles wide. */
            {
                rockshore_plan_t plan;
                int bare = 0;
                int cliff = 0;
                int cove = 0;
                int u;

                for (j = 0; j < WORLD_CELLS; ++j) {
                    if (g_w.chan[j] != 0u) { return fail("kelp: a rocky shore has no creeks", SEEDS[k]); }
                    if ((g_w.ground[j] == (uint8_t)GROUND_ROCK) &&
                        (g_w.kind[j] == (uint8_t)K_FLOOR)) {
                        bare++;
                        if ((world_water_depth(&g_w, j) == 0u) &&
                            (sim_water_effect(&g_w, j).move_mult != 1u)) {
                            return fail("kelp: bare high-shore rock walks as open ground", SEEDS[k]);
                        }
                    }
                    if (g_w.ground[j] == (uint8_t)GROUND_CLIFF) {
                        cliff++;
                        if (g_w.kind[j] != (uint8_t)K_WALL) {
                            return fail("kelp: the cliff is rock", SEEDS[k]);
                        }
                    }
                    if ((g_w.ground[j] == (uint8_t)GROUND_OPEN) &&
                        (g_w.kind[j] != (uint8_t)K_SEA) &&
                        (world_band(&g_w, j) < (uint16_t)g_w.site.tide_bands)) {
                        cove++;
                    }
                }
                if ((bare == 0) || (cliff == 0) || (cove == 0)) {
                    return fail("kelp: bare rock, a cliff and cove sand", SEEDS[k]);
                }
                rockshore_plan(&g_w, worldgen_kelp_shore(), &plan);
                if ((plan.cove_n < 1u) || (plan.cove_n > 2u)) {
                    return fail("kelp: one or two coves", SEEDS[k]);
                }
                for (u = 0; u < WORLD_W; ++u) {
                    int wide = (int)plan.foot[u] - ROCKSHORE_SEA_ROWS;

                    if ((wide < 20) || (wide > 60)) {
                        return fail("kelp: the platform is 20-60 tiles wide", SEEDS[k]);
                    }
                }
                /* No comb: the gaps between gullies and their lines
                 * both vary, so they are not evenly spaced or all parallel. */
                {
                    int g;
                    int gaps = 0;
                    int lines = 0;

                    if (plan.gully_n < 3u) { return fail("kelp: the shelf has gullies", SEEDS[k]); }
                    for (g = 2; g < (int)plan.gully_n; ++g) {
                        if ((plan.g_u0[g] - plan.g_u0[g - 1]) != (plan.g_u0[1] - plan.g_u0[0])) { gaps = 1; }
                        if (plan.g_slope[g] != plan.g_slope[0]) { lines = 1; }
                    }
                    if ((gaps == 0) || (lines == 0)) {
                        return fail("kelp: gullies vary in spacing and line", SEEDS[k]);
                    }
                }
            }
            {
                static uint8_t before[WORLD_CELLS];

                (void)memcpy(before, g_w.ground, sizeof before);
                worldgen_ground(&g_w);
                if (memcmp(before, g_w.ground, sizeof before) != 0) {
                    return fail("kelp: the ground class rebuilds the same", SEEDS[k]);
                }
            }
            if (worldgen_floor_met(&g_w) == 0) {
                return fail("kelp: the kelp island passes the camp test", SEEDS[k]);
            }
            (void)printf("  kelp: seed %lu island %d, %d slick tiles\n",
                         (unsigned long)SEEDS[k], i, slick);
        }
    }
    if (kelp == 0) { return fail("kelp: no kelp shelf in ten worlds", 0u); }
    (void)printf("  kelp: %d kelp-shelf islands over ten worlds\n", kelp);
    return 0;
}

int main(void)
{
    if (crit_deterministic() != 0) { return 1; }
    if (crit_predicate() != 0)     { return 1; }
    if (crit_counts() != 0)        { return 1; }
    if (crit_no_overlap() != 0)    { return 1; }
    if (crit_exclusions() != 0)    { return 1; }
    if (crit_knowledge() != 0)     { return 1; }
    if (crit_roundtrip() != 0)     { return 1; }
    if (crit_drop() != 0)          { return 1; }
    if (crit_floor_and_chart() != 0) { return 1; }
    if (crit_kelp() != 0)          { return 1; }
    report();
    (void)printf("  test_overworld: OK -- ten worlds, every site legal\n");
    return 0;
}
