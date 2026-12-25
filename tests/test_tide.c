/* THE TIDE IS LEARNED IN STAGES, BY WATCHING.
 *
 * WHAT THESE TESTS ARE FOR. The gauge used to unlock at `tick >= 30000`, and a
 * test of that could only ever assert a number. The property wanted is of a
 * different kind: the same tick reached by two colonies teaches them
 * different amounts, because one was looking at the water and the other was
 * not. So every case here has a CONTROL that differs only in whether anybody
 * could see -- who was there, whether they were awake, whether they had
 * thrown in with the colony -- and the same clock on both sides.
 *
 * `test_slice.c`'s `t_sea_learned` holds the waterless control: a colony on
 * ground the tide never reaches, run past 30000, which learns nothing.
 */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "conn.h"
#include "chron.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "tide.h"
#include "world.h"
#include "worldgen.h"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

static world_t g_w;
static sim_t   g_s;

static uint32_t    g_seen[SEV_KIND_COUNT];
static sim_event_t g_last[SEV_KIND_COUNT];

static void drain(void)
{
    sim_event_t e;

    while (sim_events_pop(&g_s.bus, &e)) {
        if (e.kind < (uint8_t)SEV_KIND_COUNT) {
            g_seen[e.kind]++;
            g_last[e.kind] = e;
        }
    }
}

/* THE NEEDS ARE HELD FULL THROUGHOUT. Hunger and rest are not what is under
 * test, and a leader who lies down to sleep halfway through a run would make
 * the witnessing rule fire for a reason the case did not ask about -- which
 * is the point of the sleeping case below, where it is set deliberately. */
static void run(int ticks)
{
    sim_profile_t prof;
    int           t;

    (void)memset(&prof, 0, sizeof prof);
    for (t = 0; t < ticks; ++t) {
        int p;
        int k;

        for (p = 0; p < g_s.pawn_n; ++p) {
            for (k = 0; k < NEED_COUNT; ++k) {
                g_s.pawn[p].need[k] = (uint16_t)SIM_NEED_MAX;
            }
        }
        sim_tick(&g_s, &g_w, &prof);
        drain();
    }
}

#define DRY_BAND   10u   /* above the spring high (8): never wet */
#define POOL_BAND   1u   /* under every high, dry at a spring low */
#define POOL_C0    20
#define POOL_C1    31
#define POOL_R0    20
#define POOL_R1    31
#define DRAIN_COL  25    /* the pool's way to the open sea */
/* The shortest cycle a site may have (`site_check`), so the cases run in a
 * third of the ticks the shipped island would take. */
#define TEST_CYCLE ((uint16_t)SITE_CYCLE_TICKS_MIN)

static int tile(int col, int row) { return world_idx(col, row); }

/* A levelled dry island with ONE POOL the tide fills and empties, draining to
 * the open water at the bottom edge. Small on purpose: a sweep must finish
 * inside one
 * band step -- the edge takes TIDE_EDGE_TICKS a tile and the
 * shortened cycle these cases use gives it about 60 ticks. */
static void pool_ground(uint16_t cycle_ticks, uint8_t tide_type)
{
    int i;
    int r;

    arena_reset();
    check(world_init(&g_w, 4242u), "world allocates");
    check(conn_init() && path_init() && chron_init(), "subsystems allocate");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_w);
    g_w.site.cycle_ticks = cycle_ticks;
    g_w.site.tide_type   = tide_type;
    /* A SHORTENED CYCLE CHANGES THE SPRING PERIOD, because the period
     * is the world's half-month counted in cycles. `site_check` refuses a
     * record where the two disagree, so it is re-derived rather than left. */
    g_w.site.spring_period = site_spring_period(&g_w.site);
    check(site_check(&g_w.site) == SITE_OK, "the shortened site is still a place");
    for (i = 0; i < WORLD_CELLS; ++i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;
        int margin = (col < WORLD_MARGIN) || (row < WORLD_MARGIN) ||
                     (col >= WORLD_W - WORLD_MARGIN) || (row >= WORLD_H - WORLD_MARGIN);

        g_w.kind[i]   = (uint8_t)(margin ? K_SEA : K_FLOOR);
        g_w.desig[i]  = DESIG_NONE;
        g_w.ore[i]    = 0u;
        g_w.wood[i]   = 0u;
        g_w.clay[i]   = 0u;
        g_w.reed[i]   = 0u;
        g_w.regrow[i] = 0u;
        g_w.strand[i] = 0u;
        g_w.prop[i]   = (uint8_t)PROP_NONE;
        g_w.wet[i]    = 0u;
        world_set_band(&g_w, i, DRY_BAND);
    }
    for (r = POOL_R0; r <= POOL_R1; ++r) {
        int c;

        for (c = POOL_C0; c <= POOL_C1; ++c) { world_set_band(&g_w, tile(c, r), POOL_BAND); }
    }
    for (r = POOL_R1; r < WORLD_H - WORLD_MARGIN; ++r) {
        world_set_band(&g_w, tile(DRAIN_COL, r), POOL_BAND);
    }
    g_w.spawn_n = 0u;
    vis_clear(g_w.vis);
}

/* Pawn 0 becomes the leader (joined); pawn 1 stays a stranger.
 *
 * THE TWO ARE PLACED AFTER `sim_init`, NOT BY WHERE THE K_PAWN TILES ARE.
 * `sim_init` takes spawn tiles in INDEX order, so which of two tiles becomes
 * pawn 0 depends on their row -- and these cases turn entirely on which of the
 * two people is the colony and which is the stranger. `wake_tile` goes with
 * them, because a stranger mills around the place it woke. */
static void pool_start(int leader_at, int other_at)
{
    g_w.kind[tile(WORLD_MARGIN + 1, WORLD_MARGIN + 1)] = (uint8_t)K_PAWN;
    g_w.kind[tile(WORLD_MARGIN + 3, WORLD_MARGIN + 1)] = (uint8_t)K_PAWN;
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, NULL), "sim_init");
    check(g_s.pawn_n == 2, "two people on the island");
    sim_set_leader(&g_s, 0);
    g_s.pawn[0].tile = (int32_t)leader_at;
    g_s.pawn[0].wake_tile = (int32_t)leader_at;
    g_s.pawn[1].tile = (int32_t)other_at;
    g_s.pawn[1].wake_tile = (int32_t)other_at;
    (void)memset(g_seen, 0, sizeof g_seen);
    (void)memset(g_last, 0, sizeof g_last);
    tide_init(&g_w);
}

/* Beside the pool, two tiles off its rim -- inside any sight radius -- and on
 * dry ground, so the pawn standing here never flees and never wades. */
static int beside_pool(void)  { return tile(POOL_C0 - 2, POOL_R0); }
/* The far corner: no tile the water ever covers is within sight. */
static int far_from_pool(void) { return tile(WORLD_W - WORLD_MARGIN - 2, WORLD_MARGIN + 1); }

/* ---- 1. the ladder, one rung per watched tide --------------------------- */

/* A cycle of SITE_CYCLE_TICKS_MIN (3000) puts high water at 1500, 4500, 7500,
 * ... and the SPRINGS at 1500, 22500 and 43500. The ladder is one rung a
 * watched tide and each rung has its own precondition:
 *
 *   t=1500   1st high (spring)      watched
 *   t=4500   2nd                    watched
 *   t=7500   3rd                    SIM_RHYTHM_TIDES met -> THE RHYTHM
 *   t=10500  4th                    -> THE HIGH-WATER MARK
 *   t=43500  15th (spring, the 3rd) SIM_LEARN_SPRINGS met -> THE SEA LEARNED
 *
 * THE LAST RUNG MOVED A LONG WAY. A SHORT CYCLE NO LONGER
 * BUYS A SHORT SPRING INTERVAL, and that is the moon being world-scoped rather
 * than a regression: the springs come at the syzygies of a month measured in
 * TICKS, so shortening this site's cycle only puts more of its cycles between
 * them (`spring_period` is 7 here). The three rungs that count TIDES are
 * unmoved at 1500/7500/10500, which is still the property being tested -- the
 * thresholds count observations, not ticks. The one that counts SPRINGS now
 * needs 44,000 ticks instead of 14,000, and it is spelt out rather than hidden
 * behind a bigger number.
 *
 * THE SHORTEST LEGAL CYCLE IS STILL THE TEST'S CHOICE, NOT THE GAME'S. */
static void t_ladder(void)
{
    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());

    check(sim_tide_stage(&g_s) == SIM_TIDE_NOTHING, "ladder: it starts knowing nothing");
    check(!sim_sea_learned(&g_s, &g_w), "ladder: and cannot predict the sea");

    run(2000);
    check(g_s.tides_watched == 1u, "ladder: one tide watched");
    check(sim_tide_stage(&g_s) == SIM_TIDE_NOTHING,
          "ladder: one tide is not a pattern");
    check(sim_high_water_mark(&g_s) > 0u,
          "ladder: but the highest water seen is known from the first");

    run(6000);
    check(g_s.tides_watched == 3u, "ladder: three tides watched");
    check(sim_tide_stage(&g_s) == SIM_TIDE_RHYTHM, "ladder: THE RHYTHM");
    check(g_seen[SEV_TIDE_LEARNED] == 1u, "ladder: and it was told, once");
    check(g_last[SEV_TIDE_LEARNED].other == (int16_t)SIM_TIDE_RHYTHM,
          "ladder: the event says which stage");
    check(!sim_sea_learned(&g_s, &g_w),
          "ladder: knowing the pattern is not predicting the sea");

    run(3000);
    check(sim_tide_stage(&g_s) == SIM_TIDE_MARK, "ladder: THE HIGH-WATER MARK");
    check(g_seen[SEV_TIDE_LEARNED] == 2u, "ladder: told twice now");

    run(33000);   /* to the third spring, at t=43,500 */
    check(sim_tide_stage(&g_s) == SIM_TIDE_LEARNED, "ladder: THE SEA LEARNED");
    check(g_s.springs_watched >= (uint16_t)SIM_LEARN_SPRINGS,
          "ladder: ... on the third spring high it watched");
    check(sim_sea_learned(&g_s, &g_w), "ladder: and now it predicts");
    check(g_seen[SEV_SEA_LEARNED] == 1u,
          "ladder: SEV_SEA_LEARNED still fires, once, for the last stage");

    run(3000);
    check(sim_tide_stage(&g_s) == SIM_TIDE_LEARNED, "ladder: it stays learned");
    check(g_seen[SEV_SEA_LEARNED] == 1u, "ladder: and is not told again");
    (void)printf("    ladder: rhythm/mark/learned reached; %u tides, %u springs watched\n",
                 (unsigned)g_s.tides_watched, (unsigned)g_s.springs_watched);
}

/* ---- 2. nobody watching, nothing learned -------------------------------- */

/* THE CONTROL THAT MAKES THE LADDER MEAN SOMETHING. Same world, same clock,
 * same tides -- the one difference is where the colony's only member stands.
 * Under the old clock-based unlock these two runs were identical. */
static void t_nobody_watching(void)
{
    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(far_from_pool(), beside_pool());

    run(8000);
    check(g_s.tides_watched == 0u, "unwatched: no tide counted");
    check(sim_tide_stage(&g_s) == SIM_TIDE_NOTHING,
          "unwatched: three tides pass -- the ladder's whole first rung -- "
          "and the colony learns nothing");
    check(sim_high_water_mark(&g_s) == 0u, "unwatched: and has no mark");
    check(g_seen[SEV_SEA_LEARNED] == 0u, "unwatched: nothing is announced");
}

/* ---- 3. a stranger's tides are not the colony's ------------------------- */

/* Strangers do not count until rallied. The stranger here has
 * stood beside the water the whole time; what changes at the rally is not
 * where it is but whose it is. */
static void t_strangers(void)
{
    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(far_from_pool(), beside_pool());

    run(8000);
    check(g_s.pawn[1].joined == 0u, "stranger: still a stranger");
    check(g_s.tides_watched == 0u,
          "stranger: three tides watched by someone who is not of the colony");

    /* The leader walks over and rallies them wherever they have milled to. */
    g_s.pawn[g_s.leader].tile = g_s.pawn[1].tile;
    check(sim_rally(&g_s, &g_w, 1), "stranger: rallied");
    run(3000);
    check(g_s.tides_watched >= 1u, "stranger: their tides count from the rally on");
}

/* ---- 4. asleep is not watching ------------------------------------------ */

static void t_asleep(void)
{
    int t;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());

    /* Bedded down where he stands, through two whole tides. */
    for (t = 0; t < 6000; ++t) {
        g_s.pawn[g_s.leader].need_act  = (uint8_t)NEED_ACT_SLEEP;
        g_s.pawn[g_s.leader].need_tile = g_s.pawn[g_s.leader].tile;
        run(1);
    }
    check(g_s.tides_watched == 0u, "asleep: a sleeper watches no tides");
    check(sim_tide_stage(&g_s) == SIM_TIDE_NOTHING, "asleep: and learns nothing");

    g_s.pawn[g_s.leader].need_act  = (uint8_t)NEED_ACT_NONE;
    g_s.pawn[g_s.leader].need_tile = -1;
    run(9000);
    check(g_s.tides_watched == 3u, "asleep: awake again, the tides count");
    check(sim_tide_stage(&g_s) == SIM_TIDE_RHYTHM, "asleep: and the pattern arrives");
}

/* ---- 5. a mixed coast takes materially longer --------------------------- */

/* AN UNEVEN COAST IS HARDER TO READ, AS A MEASUREMENT. Two runs, identical but for the regime,
 * both on the real cycle length (6000 ticks -- two tides a day, which is what
 * makes the DAY the unit on an unequal coast). At tick 15,500 the even coast
 * has stated its pattern off three watched tides; the unequal one has closed
 * one whole day of the SIM_RHYTHM_DAYS it needs and still says nothing. */
static void t_mixed_is_slower(void)
{
    int      even_stage;
    uint16_t even_tides;
    int      mixed_stage;
    uint16_t mixed_days;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());
    run(8000);
    even_stage = sim_tide_stage(&g_s);
    even_tides = g_s.tides_watched;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_MIXED);
    pool_start(beside_pool(), far_from_pool());
    run(8000);
    mixed_stage = sim_tide_stage(&g_s);
    mixed_days  = g_s.days_watched;

    (void)printf("    regimes at tick 8000: even stage %d (%u tides), "
                 "mixed stage %d (%u whole days)\n",
                 even_stage, (unsigned)even_tides, mixed_stage,
                 (unsigned)mixed_days);
    check(even_tides >= (uint16_t)SIM_RHYTHM_TIDES,
          "mixed: the even coast has watched its three tides");
    check(even_stage >= SIM_TIDE_RHYTHM, "mixed: ... and has stated its pattern");
    check(mixed_stage == SIM_TIDE_NOTHING,
          "mixed: the unequal coast, same tides and same clock, has not");
    check(mixed_days < (uint16_t)SIM_RHYTHM_DAYS,
          "mixed: because the day is the unit there and it has not seen enough");
}

/* ---- 6. the mark is provisional, and the sea beats it ------------------- */

/* THE MARK IS THE HIGHEST WATER THE COLONY HAS WATCHED, in one case: under-
 * warning on a neap-only colony is BY CONSTRUCTION rather than a defect.
 *
 * This colony is out on the flats at every spring and only ever back at the
 * water for the NEAPS, so it climbs the whole ladder on neap tides and keeps a
 * mark two bands short of where the sea actually goes. Then it watches one
 * spring, and the sea corrects it. A mark that rose with the waterline
 * whatever anybody saw could not produce this run at all -- it would be
 * ground truth wearing colony knowledge's name. */
static void t_mark(void)
{
    uint8_t neap_mark;
    uint8_t after;
    int     t;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(far_from_pool(), far_from_pool());

    /* Beside the water on the neaps, away on the springs. */
    for (t = 0; t < 23000; ++t) {
        g_s.pawn[g_s.leader].tile =
            (int32_t)(site_cycle_is_spring(&g_w.site, g_w.tide.cycle,
                                           world_moon_at_cycle(&g_w, g_w.tide.cycle))
                          ? far_from_pool() : beside_pool());
        run(1);
    }
    neap_mark = sim_high_water_mark(&g_s);
    check(sim_tide_stage(&g_s) >= SIM_TIDE_MARK,
          "mark: a neap-only colony still climbs to the mark");
    check(neap_mark == (uint8_t)g_w.site.neap_high_band,
          "mark: and its mark stands at the neap high, not the spring high");
    check(neap_mark < (uint8_t)g_w.site.tide_bands,
          "mark: which is short of where the sea really goes (the under-warning)");

    /* It stays out for one spring and watches it. */
    for (t = 0; t < 4000; ++t) {
        g_s.pawn[g_s.leader].tile = (int32_t)beside_pool();
        run(1);
    }
    after = sim_high_water_mark(&g_s);
    check(after > neap_mark, "mark: the spring beat it");
    check(g_seen[SEV_MARK_BEATEN] >= 1u, "mark: and the colony was told so");
    check(g_last[SEV_MARK_BEATEN].other == (int16_t)after,
          "mark: the news carries the new mark");
    (void)printf("    mark: %u off the neaps, %u once a spring was watched, "
                 "beaten %u times\n",
                 (unsigned)neap_mark, (unsigned)after,
                 (unsigned)g_seen[SEV_MARK_BEATEN]);
}

/* ---- 7. what is learned survives the save ------------------------------- */

static void t_save(void)
{
    uint32_t gen = 0u;
    uint32_t h;
    uint8_t  stage;
    uint8_t  mark;
    uint16_t tides;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());
    run(11000);
    stage = (uint8_t)sim_tide_stage(&g_s);
    mark  = sim_high_water_mark(&g_s);
    tides = g_s.tides_watched;
    h     = sim_hash(&g_s, &g_w);
    check(stage >= (uint8_t)SIM_TIDE_MARK, "save: something worth saving was learned");

    check(save_write(&g_w, &g_s, "build/test_tide.sav", 7u) == SAVE_OK, "save: written");
    (void)memset(&g_s, 0, sizeof g_s);
    check(save_read(&g_w, &g_s, "build/test_tide.sav", &gen) == SAVE_OK, "save: read");
    check((uint8_t)sim_tide_stage(&g_s) == stage, "save: the stage came back");
    check(sim_high_water_mark(&g_s) == mark, "save: the high-water mark came back");
    check(g_s.tides_watched == tides, "save: and the count of what was watched");
    check(sim_hash(&g_s, &g_w) == h, "save: the hash is the same colony");
    (void)remove("build/test_tide.sav");
}

/* ---- 7b. the water comes later each day ---------------------------------- */

/* Run until the line is said, or `limit` ticks. Returns ticks run. */
static int run_until_later(int limit)
{
    int t = 0;

    while ((t < limit) && (g_seen[SEV_TIDE_LATER] == 0u)) { run(50); t += 50; }
    return t;
}

/* Said once, and not before its gate: the event arrives on a tick where the
 * days and the rung already stood, and never again however long they watch. */
static void t_later_once(uint16_t cycle, uint8_t type)
{
    (void)memset(g_seen, 0, sizeof g_seen);
    pool_ground(cycle, type);
    pool_start(beside_pool(), far_from_pool());
    while ((g_s.days_watched < (uint16_t)SIM_RHYTHM_DAYS) && (g_s.tick < 60000u)) {
        run(1);
        check((g_seen[SEV_TIDE_LATER] == 0u) ||
              (g_s.days_watched >= (uint16_t)SIM_RHYTHM_DAYS),
              "later: not before three whole days");
    }
    check(g_s.days_watched >= (uint16_t)SIM_RHYTHM_DAYS, "later: the days were watched");
    (void)run_until_later(4 * (int)cycle);
    check(g_seen[SEV_TIDE_LATER] == 1u, "later: said");
    check(g_s.tide_later_told == 1u, "later: and remembered");
    check(sim_tide_stage(&g_s) >= SIM_TIDE_RHYTHM, "later: with the rhythm stated");
    check(g_last[SEV_TIDE_LATER].tick != g_last[SEV_TIDE_LEARNED].tick,
          "later: never on a high a rung fires on");
    run(14000);
    check(g_seen[SEV_TIDE_LATER] == 1u, "later: once, however long they watch");
}

/* The same colony on the same ground, on a cycle that divides the day: the
 * control. It watches as much and must say nothing. */
static void t_later_day_dividing(void)
{
    (void)memset(g_seen, 0, sizeof g_seen);
    pool_ground((uint16_t)6000u, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());
    run(54000);
    check(g_s.days_watched >= (uint16_t)SIM_RHYTHM_DAYS,
          "later, 6,000: the days were watched");
    check(sim_tide_stage(&g_s) >= SIM_TIDE_RHYTHM, "later, 6,000: and the rhythm stated");
    check(g_seen[SEV_TIDE_LATER] == 0u, "later, 6,000: and the line is never said");
    check(g_s.tide_later_told == 0u, "later, 6,000: nor marked said");
}

/* Told survives the file. Left unsaid, it is still owed after a load; said, a
 * load does not say it again. */
static void t_later_save(void)
{
    uint32_t gen = 0u;
    uint32_t h;
    uint32_t at;

    (void)memset(g_seen, 0, sizeof g_seen);
    pool_ground((uint16_t)6210u, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());
    (void)run_until_later(60000);
    check(g_seen[SEV_TIDE_LATER] == 1u, "later, save: said before the save");
    h = sim_hash(&g_s, &g_w);
    check(save_write(&g_w, &g_s, "build/test_tide_later.sav", 7u) == SAVE_OK,
          "later, save: written");
    (void)memset(&g_s, 0, sizeof g_s);
    check(save_read(&g_w, &g_s, "build/test_tide_later.sav", &gen) == SAVE_OK,
          "later, save: read");
    check(g_s.tide_later_told == 1u, "later, save: the flag came back");
    check(sim_hash(&g_s, &g_w) == h, "later, save: the hash is the same colony");
    conn_rebuild(&g_w);
    at = g_s.tick;
    run(14000);
    check(g_s.tick > at, "later, save: the clock runs after the load");
    check(g_seen[SEV_TIDE_LATER] == 1u, "later, save: not said again after the load");
    /* THE CONTROL: the same file with the flag cleared says it, so the silence
     * above is the flag's and not a colony that stopped watching. */
    (void)memset(&g_s, 0, sizeof g_s);
    check(save_read(&g_w, &g_s, "build/test_tide_later.sav", &gen) == SAVE_OK,
          "later, save: read again");
    conn_rebuild(&g_w);
    g_s.tide_later_told = 0u;
    run(14000);
    check(g_seen[SEV_TIDE_LATER] == 2u, "later, save: a file without the flag still owes it");
    (void)remove("build/test_tide_later.sav");
}

/* ---- 8. determinism: the same watching gives the same knowing ----------- */

static void t_determinism(void)
{
    uint32_t a;
    uint32_t b;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());
    run(8000);
    a = sim_hash(&g_s, &g_w);

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());
    run(8000);
    b = sim_hash(&g_s, &g_w);
    check(a == b, "determinism: two identical runs learn identically");
    check(sim_tide_stage(&g_s) >= SIM_TIDE_RHYTHM,
          "determinism: ... and both of them learned something");
}

/* ======================================================================
 * THE GAUGE IS A BUILT POLE
 * ====================================================================== */

/* THE CAMP, WITHOUT PLAYING THE CAMP. Every pole case needs a standing camp
 * in front of it (POLE_ERR_NO_CAMP), and building one properly is
 * `test_slice.c`'s job. This puts one up on the dry ground away from the pool
 * so the rule is satisfied and the case can be about the pole. */
static void camp_stands(void)
{
    int c = tile(WORLD_MARGIN + 6, WORLD_MARGIN + 6);

    check(sim_place_camp(&g_s, &g_w, (int32_t)c), "pole: a camp to come after");
    g_s.camp.state = (uint8_t)CAMP_DONE;
}

/* Bands on this world: the pool is POOL_BAND (1) and everything else is
 * DRY_BAND (10). The shipped marks are neap floor 3, neap high 6, spring high
 * 8, so the pool at band 1 is PERMANENT -- under water even at a spring low --
 * and the dry ground is never reached at all. A third height is needed for a
 * pole that can actually stand, so one tile of the pool's rim is raised. */
static int pole_tile_at(unsigned band)
{
    int t = tile(POOL_C0, POOL_R0 + 2);

    world_set_band(&g_w, t, band);
    conn_rebuild(&g_w);
    return t;
}

/* ---- 9. siting: where a pole may and may not stand --------------------- */

static void t_pole_siting(void)
{
    int dry  = tile(WORLD_MARGIN + 10, WORLD_MARGIN + 10);
    int deep = tile(POOL_C0 + 3, POOL_R0 + 3);
    int good;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());

    good = pole_tile_at(4u);
    check(sim_pole_check(&g_s, &g_w, (int32_t)good) == POLE_ERR_NO_CAMP,
          "siting: no pole before the camp stands -- it is priced and ruled after it");
    camp_stands();

    check(sim_pole_check(&g_s, &g_w, (int32_t)dry) == POLE_ERR_NEVER_WET,
          "siting: refused on ground the water never reaches");
    check(sim_pole_check(&g_s, &g_w, (int32_t)deep) == POLE_ERR_NEVER_DRY,
          "siting: refused where the water never leaves");
    check(sim_pole_check(&g_s, &g_w, (int32_t)good) == POLE_OK,
          "siting: allowed on ground the tide covers and uncovers");

    check(sim_place_pole(&g_s, &g_w, (int32_t)good), "siting: sited");
    check(g_s.pole.state == (uint8_t)POLE_BLUEPRINT, "siting: a blueprint, not a pole");
    check(g_s.pole.band == 4u, "siting: footed on the band it was put on");
    drain();   /* the siting happens outside a tick, like the camp's */
    check(g_seen[SEV_POLE_BEGUN] == 1u, "siting: and said so once");
    check(sim_pole_check(&g_s, &g_w, (int32_t)good) == POLE_ERR_ALREADY,
          "siting: one pole at a time");
    check(!sim_pole_stands(&g_s), "siting: it does not stand until it is raised");
}

/* ---- 10. supplied, raised, and read ------------------------------------ */

/* The bill is small and the point of the case is the RAISING, so the timber
 * is put into the blueprint rather than hauled: the haul is the camp's own
 * machinery and `test_slice.c` exercises it. */
static void t_pole_raised(void)
{
    sim_pole_read_t r;
    int             at;
    int             t;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());
    camp_stands();
    at = pole_tile_at(4u);
    check(sim_place_pole(&g_s, &g_w, (int32_t)at), "raise: sited");
    check(!sim_pole_supplied(&g_s), "raise: and not yet supplied");
    check(sim_pole_read(&g_s, &g_w, &r) == POLE_READ_NONE,
          "raise: a blueprint reads nothing -- no pole, no gauge");

    g_s.pole.have[ITEM_WOOD]  = (uint8_t)sim_pole_need(ITEM_WOOD);
    g_s.pole.have[ITEM_STONE] = (uint8_t)sim_pole_need(ITEM_STONE);
    check(sim_pole_supplied(&g_s), "raise: supplied");

    /* The leader raises it himself. He can only work it when the water is
     * off it, which is the flats trip the siting bought. */
    for (t = 0; (t < 12000) && !sim_pole_stands(&g_s); ++t) {
        if ((g_w.wet[at] == 0u) &&
            (sim_leader_work(&g_s, &g_w, NULL) != JOB_KIND_RAISE)) {
            g_s.pawn[g_s.leader].tile = (int32_t)tile(POOL_C0 - 1, POOL_R0 + 2);
            (void)sim_player_job(&g_s, &g_w, (int32_t)at);
        }
        run(1);
    }
    check(sim_pole_stands(&g_s), "raise: it stands");
    check(g_seen[SEV_POLE_UP] == 1u, "raise: and said so once");

    /* WHAT IT SAYS depends on where the water is against it. */
    {
        int saw_dry = 0;
        int saw_on  = 0;

        for (t = 0; t < (int)TEST_CYCLE * 2; ++t) {
            int reading = sim_pole_read(&g_s, &g_w, &r);

            if (reading == POLE_READ_DRY) { saw_dry = 1; }
            if (reading == POLE_READ_ON)  {
                saw_on = 1;
                check(r.bands >= 1u, "read: water on the staff is at least one band");
                check((unsigned)r.foot + (unsigned)r.bands
                          == (unsigned)g_w.tide.waterline,
                      "read: and the reading is the waterline over its foot");
            }
            check(reading != POLE_READ_OVER,
                  "read: a pole footed at 4 is never overtopped here");
            run(1);
        }
        check(saw_dry != 0, "read: the water goes off its foot and it says so");
        check(saw_on != 0, "read: and comes back up it");
    }
}

/* ---- 11. the sea takes it ---------------------------------------------- */

/* THE SITING TRADE-OFF, AS A MEASUREMENT. A pole footed at the neap floor
 * reads further down the range than one footed higher -- and a spring high
 * goes over its top and carries it off. A tide that overtops it, or
 * the drift rule, can carry it away, and then the reading is gone until it is
 * rebuilt. */
static void t_pole_taken(void)
{
    int at;
    int t;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());
    camp_stands();
    /* Footed at the neap floor: its top is SIM_POLE_HEIGHT above, which is
     * under the spring high. */
    at = pole_tile_at((unsigned)g_w.site.neap_floor_band);
    check((unsigned)g_w.site.neap_floor_band + SIM_POLE_HEIGHT
              < (unsigned)g_w.site.tide_bands,
          "taken: this footing really is under the spring high");
    check(sim_place_pole(&g_s, &g_w, (int32_t)at), "taken: sited far out");
    g_s.pole.have[ITEM_WOOD]  = (uint8_t)sim_pole_need(ITEM_WOOD);
    g_s.pole.have[ITEM_STONE] = (uint8_t)sim_pole_need(ITEM_STONE);
    g_s.pole.state = (uint8_t)POLE_UP;   /* raised; the raising is case 10's */
    check(sim_pole_stands(&g_s), "taken: it stands");

    /* Run until a spring high has passed. */
    for (t = 0; (t < (int)TEST_CYCLE * 4) && sim_pole_stands(&g_s); ++t) { run(1); }
    check(!sim_pole_stands(&g_s), "taken: a spring went over its top and took it");
    check(g_s.pole.state == (uint8_t)POLE_NONE, "taken: there is no pole now");
    check(g_seen[SEV_POLE_LOST] == 1u, "taken: and the colony was told");
    {
        sim_pole_read_t r;

        check(sim_pole_read(&g_s, &g_w, &r) == POLE_READ_NONE,
              "taken: the reading is gone with it");
    }
    check((g_s.sea_lost[ITEM_WOOD] > 0u) || (g_s.sea_lost[ITEM_STONE] > 0u),
          "taken: the sea kept its share of the timber (the drift rule)");

    /* AND IT CAN BE REBUILT -- higher up, this time. */
    {
        int again = pole_tile_at((unsigned)g_w.site.tide_bands - 1u);

        check(sim_pole_check(&g_s, &g_w, (int32_t)again) == POLE_OK,
              "rebuilt: the ground is free again");
        check(sim_place_pole(&g_s, &g_w, (int32_t)again), "rebuilt: sited near the shore");
        g_s.pole.have[ITEM_WOOD]  = (uint8_t)sim_pole_need(ITEM_WOOD);
        g_s.pole.have[ITEM_STONE] = (uint8_t)sim_pole_need(ITEM_STONE);
        g_s.pole.state = (uint8_t)POLE_UP;
        for (t = 0; t < (int)TEST_CYCLE * 4; ++t) { run(1); }
        check(sim_pole_stands(&g_s), "rebuilt: near the shore it survives the springs");
        (void)printf("    pole: taken at band %u, rebuilt at %u and standing\n",
                     (unsigned)g_w.site.neap_floor_band,
                     (unsigned)g_s.pole.band);
    }
}

/* ---- 12. the pole survives the save, and the hash sees it -------------- */

static void t_pole_save(void)
{
    uint32_t gen = 0u;
    uint32_t h;
    uint32_t h_no_pole;
    int      at;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());
    camp_stands();
    h_no_pole = sim_hash(&g_s, &g_w);
    at = pole_tile_at(4u);
    check(sim_place_pole(&g_s, &g_w, (int32_t)at), "pole save: sited");
    g_s.pole.have[ITEM_WOOD] = 3u;
    g_s.pole.state = (uint8_t)POLE_UP;
    h = sim_hash(&g_s, &g_w);
    check(h != h_no_pole, "pole save: a colony with a pole hashes differently");

    check(save_write(&g_w, &g_s, "build/test_pole.sav", 7u) == SAVE_OK, "pole save: written");
    (void)memset(&g_s, 0, sizeof g_s);
    check(save_read(&g_w, &g_s, "build/test_pole.sav", &gen) == SAVE_OK, "pole save: read");
    check(g_s.pole.state == (uint8_t)POLE_UP, "pole save: it still stands");
    check(g_s.pole.tile == (int32_t)at, "pole save: in the same place");
    check(g_s.pole.band == 4u, "pole save: on the same footing");
    check(g_s.pole.have[ITEM_WOOD] == 3u, "pole save: with what was delivered");
    check(sim_hash(&g_s, &g_w) == h, "pole save: the hash is the same colony");
    (void)remove("build/test_pole.sav");
}

/* ---- 13. no pole, no gauge; pole without learning, a reading ----------- */

/* THE THREE STATES OF THE INTERFACE, ASKED OF THE SIM RATHER THAN OF THE
 * DRAWING. `draw_tide_gauge` reads exactly these two predicates, in this
 * order, and nothing else. */
static void t_gauge_gate(void)
{
    int at;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());
    camp_stands();

    run(44000);   /* the whole ladder: the sea is learned (3 springs) */
    check(sim_sea_learned(&g_s, &g_w), "gate: the colony has learned the sea");
    check(!sim_pole_stands(&g_s), "gate: and has built nothing to read it on");
    {
        sim_pole_read_t r;

        check(sim_pole_read(&g_s, &g_w, &r) == POLE_READ_NONE,
              "gate: so there is no gauge -- knowing is not an instrument");
    }

    at = pole_tile_at(4u);
    check(sim_place_pole(&g_s, &g_w, (int32_t)at), "gate: a pole is sited");
    g_s.pole.have[ITEM_WOOD]  = (uint8_t)sim_pole_need(ITEM_WOOD);
    g_s.pole.have[ITEM_STONE] = (uint8_t)sim_pole_need(ITEM_STONE);
    g_s.pole.state = (uint8_t)POLE_UP;
    check(sim_pole_stands(&g_s) && sim_sea_learned(&g_s, &g_w),
          "gate: pole plus learning is the gauge as it was");

    /* And the other way round: a pole with nothing learned reads the water
     * now and predicts nothing. */
    g_s.tide_stage = (uint8_t)SIM_TIDE_NOTHING;
    check(sim_pole_stands(&g_s), "gate: the pole is still up");
    check(!sim_sea_learned(&g_s, &g_w), "gate: ... and the sea is not learned");
    {
        sim_pole_read_t r;

        check(sim_pole_read(&g_s, &g_w, &r) != POLE_READ_NONE,
              "gate: the current reading stands on its own");
    }
}

/* ---- 14. the hearth does not eat the pole's timber ---------------------- */

/* THE REGRESSION THIS CASE EXISTS FOR. `camp_room` is what the camp can TAKE
 * and `camp_outstanding` is what it WANTS BROUGHT, and a finished camp's
 * hearth can nearly always take another log -- it burns them. The first draft
 * of `site_step` asked ROOM first, so every log a hauler fetched FOR THE POLE
 * went on the fire instead and the pole starved for as long as the hearth was
 * under its cap. `build_target` puts wants before room; this is the case that
 * would have caught it. */
static void t_hearth_does_not_eat_the_pole(void)
{
    int at;
    int t;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());
    camp_stands();
    /* A hearth ABOVE `SIM_HEARTH_LOW_WOOD`, so it does not WANT wood, and
     * below `SIM_HEARTH_MAX_WOOD`, so it has ROOM for it. That gap is the
     * whole case: under the low mark the fire genuinely wants the log and
     * should get it, which is why this sets the hearth deliberately. */
    g_s.camp.hearth = (uint16_t)((SIM_HEARTH_LOW_WOOD + 2u) * SIM_HEARTH_WOOD_TICKS);
    at = pole_tile_at(4u);
    check(sim_place_pole(&g_s, &g_w, (int32_t)at), "hearth: a pole is sited");

    /* A colonist walks in holding a log. `site_step` decides where it goes;
     * the pawn is put on the pole's own tile so the delivery lands this tick
     * rather than after a walk the case does not care about. */
    g_s.pawn[1].joined     = 1u;
    g_s.pawn[1].tile       = (int32_t)at;
    g_s.pawn[1].carry      = 1u;
    g_s.pawn[1].carry_kind = (uint8_t)ITEM_WOOD;
    g_s.pawn[1].haul_state = (uint8_t)HAUL_TO_SITE;
    for (t = 0; (t < 200) && (g_s.pole.have[ITEM_WOOD] == 0u); ++t) {
        if (g_s.pawn[1].carry == 0u) { break; }
        g_s.pawn[1].tile       = (int32_t)at;
        g_s.pawn[1].haul_state = (uint8_t)HAUL_TO_SITE;
        run(1);
    }
    check(g_s.pole.have[ITEM_WOOD] > 0u,
          "hearth: the log went to the pole, not onto a fire with room for it");
    (void)printf("    hearth: pole has %u wood, hearth %u ticks of fire\n",
                 (unsigned)g_s.pole.have[ITEM_WOOD], (unsigned)g_s.camp.hearth);
}

/* ---- 15. a carrier is never sent where it will not unload --------------- */

/* THE DEADLOCK THE FIRST DRAFT HAD, AND THE REASON IT NEEDS ITS OWN CASE.
 * `site_step` decided WHAT to deliver WHERE with the carrier's own load
 * excluded from the in-transit count, and `nearest_build_tile` decided WHERE
 * TO WALK with it included. The two answered differently in exactly one
 * direction: the camp's want already covered by the load in hand. The pawn
 * walked out to the POLE, refused to unload there because its own answer said
 * CAMP, re-pathed to the tile under its feet, and never fell through to the
 * stockpile -- the colony's wood parked on intertidal ground with the tide
 * coming in.
 *
 * The camp here wants 6 wood for a hearth under SIM_HEARTH_LOW_WOOD and the
 * carrier holds SIM_HAUL_CAP of it, which is the disagreement exactly. */
static void t_carrier_is_not_stranded(void)
{
    int at;
    int t;
    int stood_on_pole = 0;

    pool_ground(TEST_CYCLE, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    pool_start(beside_pool(), far_from_pool());
    camp_stands();
    g_s.camp.hearth = (uint16_t)((SIM_HEARTH_LOW_WOOD - 1u) * SIM_HEARTH_WOOD_TICKS);
    at = pole_tile_at(4u);
    check(sim_place_pole(&g_s, &g_w, (int32_t)at), "stranded: a pole is sited");
    check(sim_pole_need(ITEM_WOOD) > 0, "stranded: and it wants wood too");

    g_s.pawn[1].joined     = 1u;
    g_s.pawn[1].tile       = (int32_t)beside_pool();
    g_s.pawn[1].carry      = (uint8_t)SIM_HAUL_CAP;
    g_s.pawn[1].carry_kind = (uint8_t)ITEM_WOOD;
    g_s.pawn[1].haul_state = (uint8_t)HAUL_TO_SITE;

    for (t = 0; (t < 4000) && (g_s.pawn[1].carry > 0u); ++t) {
        run(1);
        if ((int)g_s.pawn[1].tile == at) { stood_on_pole = 1; }
    }
    check(g_s.pawn[1].carry == 0u,
          "stranded: the load was put down somewhere -- the carrier is not parked");
    /* And if it DID go to the pole, the pole has it: standing on the tile
     * holding the load is the failure this case is named for. */
    if (stood_on_pole != 0) {
        check(g_s.pole.have[ITEM_WOOD] > 0u,
              "stranded: a carrier that walked to the pole unloaded there");
    }
    (void)printf("    stranded: camp hearth %u, pole has %u wood, carrier holds %u\n",
                 (unsigned)g_s.camp.hearth, (unsigned)g_s.pole.have[ITEM_WOOD],
                 (unsigned)g_s.pawn[1].carry);
}

/* ---- the tide drifts against the day ---------------------------------------- */

/* The high waters of `n` cycles, read off the water itself. */
static void highs_of(uint16_t cycle, uint8_t type, uint32_t *at, int n)
{
    uint32_t t = 0u;
    int      got = 0;

    pool_ground(cycle, type);
    tide_init(&g_w);
    while ((got < n) && (t < (2u * (uint32_t)n * (uint32_t)cycle))) {
        int8_t was = g_w.tide.dir;

        (void)tide_tick(&g_w);
        t++;
        if ((was > 0) && (g_w.tide.dir < 0)) { at[got] = t; got++; }
    }
    check(got == n, "drift: every cycle has its high water");
}

static void t_drift(void)
{
    uint32_t at[4];
    int      s;

    highs_of(6210u, (uint8_t)SITE_TIDE_SEMIDIURNAL, at, 4);
    check((at[0] == 3105u) && (at[1] == 9315u), "drift: two highs in the lunar day");
    for (s = 0; s < 2; ++s) {
        check((at[s + 2] - SIM_DAY_TICKS) == (at[s] + 420u),
              "drift: semidiurnal high water comes 420 ticks later each day");
    }
    highs_of(6210u, (uint8_t)SITE_TIDE_MIXED, at, 4);
    check((at[2] - SIM_DAY_TICKS) == (at[0] + 420u),
          "drift: so does a mixed coast's");
    highs_of(12420u, (uint8_t)SITE_TIDE_DIURNAL, at, 2);
    check((at[0] == 6210u) && ((at[1] - SIM_DAY_TICKS) == (at[0] + 420u)),
          "drift: and a diurnal coast's, on the lunar day");
}

/* ---- each island's tide starts at its own time of day ------------------------ */

/* A seed whose start falls clear inside the half asked for. */
static uint32_t seed_starting(int falling)
{
    site_t   s    = g_w.site;
    uint32_t half = site_half_ticks(&s);
    uint32_t u;

    for (u = 1u; u < 100000u; ++u) {
        uint32_t p;

        s.seed = u;
        p = site_tide_start_phase(&s);
        if (falling != 0) {
            if ((p > (half + 500u)) && (p < ((uint32_t)s.cycle_ticks - 500u))) { return u; }
        } else if ((p > (half / 2u)) && (p < (half - 500u))) {
            return u;
        }
    }
    check(0, "start: no seed starts there");
    return 1u;
}

static void start_run_to(uint32_t tick)
{
    while (g_s.tick < tick) { run(1); }
}

static void t_start(uint16_t cycle, uint8_t type)
{
    uint32_t half = (uint32_t)cycle / 2u;
    uint32_t p;
    uint32_t goal;
    int      i;
    int      sea_wet = 0;
    int      deep_dry = 0;
    int      high_wet = 0;

    /* ON THE EBB: cycle 0's high water is behind the run. */
    pool_ground(cycle, type);
    g_w.site.seed = seed_starting(1);
    p = site_tide_start_phase(&g_w.site);
    pool_start(beside_pool(), far_from_pool());
    check((g_w.tide.phase == p) && (g_w.tide.cycle == 0u) && (g_w.tide.dir < 0),
          "start: on the ebb, part-way through cycle 0");
    check(g_w.moon == 0u, "start: the moon is new at the first dawn on every island");
    check(world_tide_start_phase(&g_w) == p, "start: the moon gives the start back");
    check(site_cycle_is_spring(&g_w.site, 0u, world_moon_at_cycle(&g_w, 0u)) != 0,
          "start: cycle 0 still holds the new moon, so it is a spring");
    check(g_w.tide.waterline > 0u, "start: the water stands where the phase says");
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((g_w.kind[i] == (uint8_t)K_SEA) && (g_w.wet[i] != 0u)) { sea_wet = 1; }
        if ((g_w.wet[i] != 0u) && (world_band(&g_w, i) >= g_w.tide.waterline)) { high_wet = 1; }
        if ((g_w.kind[i] == (uint8_t)K_FLOOR) && (g_w.wet[i] == 0u) &&
            (world_band(&g_w, i) < g_w.tide.waterline)) {
            int up = (i >= WORLD_W) ? (i - WORLD_W) : i;

            if (g_w.kind[up] == (uint8_t)K_SEA) { deep_dry = 1; }
        }
    }
    check(!sea_wet, "start: the laid-in flood marks no sea tile, as the front would not");
    check(!high_wet, "start: nothing over the line is wet");
    check(!deep_dry, "start: ground the sea reaches under the line is wet");
    check(sim_first_spring_high_tick(&g_w) == 0u, "start: the first spring high is behind the run");
    check(g_s.spring_highs == 1u, "start: and it is the one that never counts for the goal");
    goal = sim_goal_spring_tick(&g_w);
    check(goal < (3u * SIM_DAY_TICKS), "start: the goal is the next spring, not the one after");
    start_run_to((uint32_t)cycle - p - 1u);
    check(g_w.tide.cycle == 0u, "start: still cycle 0 the tick before its low");
    run(1);
    check((g_w.tide.cycle == 1u) && (g_w.tide.phase == 0u),
          "start: the first low falls a cycle less the start into the run");
    start_run_to(goal - 1u);
    check(g_s.spring_highs == 1u, "start: no spring high before the goal's");
    run(1);
    check(g_s.spring_highs == 2u, "start: the goal's spring high lands on its tick");

    /* ON THE FLOOD: the first spring high is still ahead, and sooner. */
    pool_ground(cycle, type);
    g_w.site.seed = seed_starting(0);
    p = site_tide_start_phase(&g_w.site);
    pool_start(beside_pool(), far_from_pool());
    check((g_w.tide.phase == p) && (g_w.tide.dir > 0), "start: on the flood");
    check(g_s.spring_highs == 0u, "start: no spring high yet");
    check(sim_first_spring_high_tick(&g_w) == (half - p), "start: the first spring high is half a cycle less the start");
    start_run_to(half - p);
    check(g_s.spring_highs == 1u, "start: and it lands on that tick");
    goal = sim_goal_spring_tick(&g_w);
    start_run_to(goal);
    check(g_s.spring_highs == 2u, "start: the goal's spring high lands on its tick");

    /* THE UNSEEDED DEFAULT, AND SO EVERY FIXTURE, STILL STARTS AT LOW WATER. */
    pool_ground(cycle, type);
    pool_start(beside_pool(), far_from_pool());
    check((g_w.tide.phase == 0u) && (g_w.tide.waterline == 0u) && (g_w.tide.dir > 0),
          "start: the default site wakes at low water");
}

int main(void)
{
    (void)printf(":: tide learned in stages, and the built pole\n");
    t_drift();
    t_start(6210u, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    t_start(12420u, (uint8_t)SITE_TIDE_DIURNAL);
    t_ladder();
    t_nobody_watching();
    t_strangers();
    t_asleep();
    t_mixed_is_slower();
    t_mark();
    t_save();
    t_later_once((uint16_t)6210u, (uint8_t)SITE_TIDE_SEMIDIURNAL);
    t_later_once((uint16_t)6210u, (uint8_t)SITE_TIDE_MIXED);
    t_later_once((uint16_t)12420u, (uint8_t)SITE_TIDE_DIURNAL);
    t_later_day_dividing();
    t_later_save();
    t_determinism();
    t_pole_siting();
    t_pole_raised();
    t_pole_taken();
    t_pole_save();
    t_gauge_gate();
    t_hearth_does_not_eat_the_pole();
    t_carrier_is_not_stranded();
    if (fails != 0) { (void)printf("    %d FAILED\n", fails); return 1; }
    (void)printf("    ok\n");
    return 0;
}
