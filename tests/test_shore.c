/* THE SHORE -- clay and reeds, pits that silt back, the sea taking what is
 * left low, and the creek closing behind the people out on the flats. Cases
 * run on a flat dry world with a creek cut into it from the sea, so the
 * geometry is the case's own. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "tide.h"
#include "world.h"
#include "vis.h"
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
static uint32_t    g_first[SEV_KIND_COUNT];   /* tick of the first of each kind */

static void drain(void)
{
    sim_event_t e;

    while (sim_events_pop(&g_s.bus, &e)) {
        if (e.kind < (uint8_t)SEV_KIND_COUNT) {
            if (g_seen[e.kind] == 0u) { g_first[e.kind] = e.tick; }
            g_seen[e.kind]++;
            g_last[e.kind] = e;
        }
    }
}

static void run(int ticks)
{
    sim_profile_t prof;
    int           t;

    (void)memset(&prof, 0, sizeof prof);
    for (t = 0; t < ticks; ++t) {
        sim_tick(&g_s, &g_w, &prof);
        drain();
    }
}

#define FLAT_BAND  10u
#define CREEK_COL  30
#define CREEK_TOP  40

static int tile(int col, int row) { return world_idx(col, row); }

/* A levelled dry world, with a creek at band 1 running from the sea at the
 * bottom edge up column CREEK_COL to CREEK_TOP. */
static void shore_ground(void)
{
    int i;
    int r;

    arena_reset();
    check(world_init(&g_w, 4242u), "world allocates");
    check(conn_init() && path_init() && chron_init(), "subsystems allocate");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_w);
    for (i = 0; i < WORLD_CELLS; ++i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;
        int margin = (col < WORLD_MARGIN) || (row < WORLD_MARGIN) ||
                     (col >= WORLD_W - WORLD_MARGIN) || (row >= WORLD_H - WORLD_MARGIN);

        g_w.kind[i]  = (uint8_t)(margin ? K_SEA : K_FLOOR);
        g_w.desig[i] = DESIG_NONE;
        g_w.ore[i]   = 0u;
        g_w.wood[i]  = 0u;
        g_w.clay[i]  = 0u;
        g_w.reed[i]  = 0u;
        g_w.regrow[i] = 0u;
        g_w.strand[i] = 0u;
        g_w.prop[i]  = (uint8_t)PROP_NONE;
        g_w.wet[i]   = 0u;
        world_set_band(&g_w, i, FLAT_BAND);
    }
    for (r = CREEK_TOP; r < WORLD_H - WORLD_MARGIN; ++r) {
        world_set_band(&g_w, tile(CREEK_COL, r), 1u);
    }
    g_w.spawn_n = 0u;
    {

        vis_clear(g_w.vis);
    }
}

/* Pawns on `at[0..n)` (index order is pawn order), and the sim started. */
static void shore_start(const int *at, int n)
{
    int i;

    for (i = 0; i < n; ++i) { g_w.kind[at[i]] = (uint8_t)K_PAWN; }
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, NULL), "sim_init");
    /* THESE CASES ARE A COLONY THAT HAS WATCHED ITS SEA. Safe ground
     * is now the highest water WATCHED plus a margin, and a colony fresh out
     * of `sim_init` has watched nothing, so without this line every "walked
     * home above the spring high" case would be asserting the behaviour of a
     * colony that does not yet know where the sea comes to -- which is its own
     * case (`t_unwatched`) and not what these cases are about. The mark is set
     * to the site's true spring high: this is a colony that has been here and
     * seen one. */
    g_s.hw_mark    = g_w.site.tide_bands;
    g_s.tide_stage = (uint8_t)SIM_TIDE_MARK;
    (void)memset(g_seen, 0, sizeof g_seen);
    (void)memset(g_first, 0, sizeof g_first);
}

static void shore_world(const int *at, int n)
{
    shore_ground();
    shore_start(at, n);
}

/* ---- reeds are cut, and grow back ------------------------------------------ */

static void t_cut(void)
{
    int at[2];
    int reed = tile(20, 30);
    int t;
    int saw = 0;

    at[0] = tile(10, 10);
    at[1] = tile(20, 27);
    shore_world(at, 2);
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    g_w.prop[reed] = (uint8_t)PROP_REEDS;
    check(sim_player_job_kind(&g_s, &g_w, reed) == JOB_KIND_CUT, "cut: reeds offer CUT");
    check(sim_designate(&g_s, &g_w, reed, DESIG_CHOP) == 0, "cut: reeds are not CHOP work");
    check(sim_designate(&g_s, &g_w, reed, DESIG_CUT) == 1, "cut: reeds marked");
    (void)sim_designate(&g_s, &g_w, tile(22, 20), DESIG_STOCK);
    for (t = 0; t < 1500; ++t) {
        run(1);
        if (sim_pawn_carry_kind(&g_s, 1) == (uint8_t)ITEM_REED) { saw = 1; }
    }
    check(g_w.prop[reed] == (uint8_t)PROP_REEDS_CUT, "cut: stubble is left");
    check(g_w.desig[reed] == DESIG_NONE, "cut: the mark is cleared");
    check(saw, "cut: the carried kind reads REED");
    check(sim_colony_stock(&g_s, &g_w, ITEM_REED) == SIM_CUT_YIELD, "cut: the reed is stocked");
    check((g_s.first_reed == 1u) && (g_seen[SEV_FIRST_REED] == 1u), "cut: FIRST_REED");
    check(sim_designate(&g_s, &g_w, reed, DESIG_CUT) == 0, "cut: stubble can't be cut");
    /* Grows back by the day, not the tide: SIM_REED_REGROW growth steps
     * (two days) after it was cut, give or take one step. */
    run((int)(SIM_REED_REGROW * SIM_GROW_STEP_TICKS) - (int)SIM_GROW_STEP_TICKS
        - (int)g_s.tick);
    check(g_w.prop[reed] == (uint8_t)PROP_REEDS_CUT, "cut: still stubble a step short of two days");
    run((int)(SIM_REED_REGROW * SIM_GROW_STEP_TICKS) + (int)SIM_GROW_STEP_TICKS + 1
        - (int)g_s.tick);
    check(g_w.prop[reed] == (uint8_t)PROP_REEDS, "cut: reeds again after two days");
}

/* ---- a dug pit silts back into a clay bed ----------------------------------- */

static void t_pit_silts(void)
{
    int at[1];
    int bed = tile(CREEK_COL + 1, 60);
    int dry = tile(CREEK_COL + 8, 60);

    at[0] = tile(10, 10);
    shore_world(at, 1);
    sim_set_leader(&g_s, 0);
    world_set_band(&g_w, bed, 4u);
    world_set_band(&g_w, dry, 4u);   /* a pit the water never reaches */
    g_w.prop[bed] = (uint8_t)PROP_PIT;
    g_w.prop[dry] = (uint8_t)PROP_PIT;
    conn_rebuild(&g_w);
    run(9500);
    check(g_w.prop[bed] == (uint8_t)PROP_PIT_SILTING, "pit: two covered highs, it is silting");
    check(g_w.kind[bed] == (uint8_t)K_FLOOR, "pit: and still a pit");
    run(22250 - (int)g_s.tick);
    check((g_w.kind[bed] == (uint8_t)K_VEIN) && (g_w.prop[bed] == (uint8_t)PROP_NONE),
          "pit: a clay bed again after four covered highs");
    check(g_w.prop[dry] == (uint8_t)PROP_PIT, "pit: a pit the tide never covers stays a pit");
    check(sim_designate(&g_s, &g_w, bed, DESIG_DIG) == 1, "pit: and it can be dug again");
}

/* ---- the sea takes what's left low ----------------------------------------- */

static void t_drift(void)
{
    int at[1];
    int low   = tile(CREEK_COL + 1, 70);   /* band 3 beside the creek */
    int stock = tile(CREEK_COL - 1, 75);   /* a stockpile the tide reaches */
    int i;
    int strand = -1;
    int n_strand = 0;

    /* The leader alone: nobody hauls the piles out of the water's way. */
    at[0] = tile(10, 10);
    shore_world(at, 1);
    sim_set_leader(&g_s, 0);
    world_set_band(&g_w, low, 3u);
    world_set_band(&g_w, stock, 7u);
    conn_rebuild(&g_w);
    check(sim_spring_reaches(&g_w, stock) && !sim_spring_reaches(&g_w, tile(10, 12)),
          "drift: the spring tides reach the low stockpile, not high ground");
    check(sim_designate(&g_s, &g_w, stock, DESIG_STOCK) == 1,
          "drift: a stockpile on low ground may still be marked");
    g_w.clay[low]   = 6u;
    g_w.wood[low]   = 4u;
    g_w.reed[stock] = 5u;
    /* The spring high reaches band 3 at waterline 4 and band 7 at 8. */
    run(3200);
    check(g_w.clay[low] == 0u && g_w.wood[low] == 0u, "drift: nothing stays on flooded ground");
    check(g_s.sea_lost[ITEM_CLAY] == 3u, "drift: half the clay is lost");
    check(g_s.sea_lost[ITEM_WOOD] == 2u, "drift: half the wood is lost");
    check(g_s.sea_lost[ITEM_REED] == 3u, "drift: the stockpile's reed drifts too (5 -> 3 lost)");
    check(sim_colony_stock(&g_s, &g_w, ITEM_REED) == 0u, "drift: the flooded stockpile is empty");
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (g_w.strand[i] != 0u) { n_strand++; strand = i; }
    }
    check(n_strand >= 1, "drift: the rest washes up, and the tile is marked strand");
    {
        uint32_t c = 0u;
        uint32_t w = 0u;
        uint32_t r = 0u;

        for (i = 0; i < WORLD_CELLS; ++i) {
            if (g_w.strand[i] == 0u) { continue; }
            c += g_w.clay[i];
            w += g_w.wood[i];
            r += g_w.reed[i];
            check(world_band(&g_w, i) >= (uint16_t)g_w.site.tide_bands,
                  "drift: the strand is at the spring high's line");
        }
        check((c == 3u) && (w == 2u) && (r == 2u), "drift: what was not lost is on the strand");
    }
    check(g_seen[SEV_SEA_TOOK] == 3u, "drift: THE SEA TOOK once per kind this tide");
    check((g_last[SEV_SEA_TOOK].pawn >= 0) &&
              (g_s.pawn[g_last[SEV_SEA_TOOK].pawn].joined != 0u),
          "drift: a colonist says it");
    /* The strand fades after SIM_STRAND_TIDES more highs. */
    if (strand >= 0) {
        run(9500 + (int)(SIM_STRAND_TIDES * (uint32_t)g_w.site.cycle_ticks) - (int)g_s.tick);
        check(g_w.strand[strand] == 0u, "drift: the strand mark fades");
    }
}

/* ---- the creek closes behind you --------------------------------------------- */

/* A bar of band 5 out on the flats, walled round, reached only by a strip of
 * band 3 from the creek; home is the dry ground beside the creek. The creek
 * (band 1) goes under long before the bar is wet. */
static int g_bar;

static void bar_world(const int *at, int n)
{
    int c;
    int r;

    shore_ground();
    for (r = 58; r <= 66; ++r) {
        for (c = CREEK_COL + 1; c <= 46; ++c) {
            g_w.kind[tile(c, r)] = (uint8_t)K_WALL;
        }
    }
    for (c = CREEK_COL + 1; c <= 39; ++c) {        /* the strip, row 62 */
        g_w.kind[tile(c, 62)] = (uint8_t)K_FLOOR;
        world_set_band(&g_w, tile(c, 62), 3u);
    }
    for (r = 60; r <= 64; ++r) {                   /* the bar */
        for (c = 40; c <= 44; ++c) {
            g_w.kind[tile(c, r)] = (uint8_t)K_FLOOR;
            world_set_band(&g_w, tile(c, r), 5u);
        }
    }
    g_bar = tile(42, 62);
    shore_start(at, n);
}

static void t_way_home(void)
{
    int at[3];
    int wet_first = 0;
    int t;

    /* A colonist on the bar, the leader at home, a colonist at home. */
    at[0] = tile(10, 10);
    at[1] = tile(20, 20);
    at[2] = tile(41, 61);
    bar_world(at, 3);
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    for (t = 0; t < 3200; ++t) {
        run(1);
        if ((g_seen[SEV_WAY_HOME_CLOSING] == 0u) &&
            (world_water_depth(&g_w, (int)g_s.pawn[2].tile) != 0u)) {
            wet_first = 1;
        }
    }
    check(g_seen[SEV_WAY_HOME_CLOSING] == 1u, "home: the colonist on the bar is told, once");
    check(g_last[SEV_WAY_HOME_CLOSING].pawn == 2, "home: and it is the one out there");
    check(!wet_first, "home: told before the water is at their feet");
    check(g_first[SEV_WAY_HOME_CLOSING] < 1165u,
          "home: told before the creek goes under (the step to waterline 3, tick 1165)");
    (void)printf("    home: told at tick %u (other %d ticks to the step)\n",
                 (unsigned)g_first[SEV_WAY_HOME_CLOSING],
                 (int)g_last[SEV_WAY_HOME_CLOSING].other);
    check(g_s.pawn[2].alive != 0u, "home: the colonist lived");
    check(world_band(&g_w, (int)g_s.pawn[2].tile) >= (uint16_t)g_w.site.tide_bands,
          "home: and walked home above the spring high");
    check(g_seen[SEV_CUT_OFF] == 0u, "home: nobody was cut off");
    check(g_s.pawn[2].homeward == 0u, "home: the news is forgotten at the turn");
}

/* ---- the standing order for danger ------------------------------------ */

static int cheb(int32_t a, int32_t b)
{
    int dc = ((int)a % WORLD_W) - ((int)b % WORLD_W);
    int dr = ((int)a / WORLD_W) - ((int)b / WORLD_W);

    if (dc < 0) { dc = -dc; }
    if (dr < 0) { dr = -dr; }
    return (dc > dr) ? dc : dr;
}

static int safe_ground(int p)
{
    return world_band(&g_w, (int)g_s.pawn[p].tile) >= (uint16_t)g_w.site.tide_bands;
}

/* The leader out on the bar with two colonists beside him (1, 2), and a third
 * (3) on the strip, nine tiles off. `refuge` marks a 5x5 refuge at 9..13 on
 * dry ground. Runs until all four are told, and 20 ticks on. */
static void danger_case(uint8_t order, int refuge)
{
    int at[4];
    int t;
    int c;
    int r;

    at[0] = tile(20, 20);
    at[1] = tile(41, 61);
    at[2] = tile(43, 61);
    at[3] = tile(33, 62);   /* pawns are numbered in row order: keep this last */
    bar_world(at, 4);
    g_s.pawn[0].tile = (int32_t)tile(42, 60);   /* the leader, out on the bar */
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    if (refuge != 0) {
        for (r = 9; r <= 13; ++r) {       /* 5x5, as a finished camp marks */
            for (c = 9; c <= 13; ++c) {
                check(sim_designate(&g_s, &g_w, tile(c, r), DESIG_REFUGE) == 1,
                      "danger: refuge marked");
            }
        }
    }
    check(sim_set_danger(&g_s, order) == (order != (uint8_t)SIM_DANGER_HOME),
          "danger: the order is set (a no-op for the default)");
    check(g_s.danger == order, "danger: and held");
    /* Idle colonists wander: put them back where the case needs them just
     * before the news (tick 885). */
    run(870);
    for (t = 1; t < 4; ++t) {
        g_s.pawn[t].tile     = (int32_t)at[t];
        g_s.pawn[t].path.len = 0;
    }
    for (t = 0; (t < 1100) && (g_seen[SEV_WAY_HOME_CLOSING] < 4u); ++t) { run(1); }
    run(20);
    check(g_seen[SEV_WAY_HOME_CLOSING] == 4u, "danger: all four are told");
    check(g_s.pawn[0].homeward == 0u, "danger: the leader is never moved");
}

static void t_danger_home(void)
{
    int p;

    danger_case((uint8_t)SIM_DANGER_HOME, 0);
    check(g_s.danger == (uint8_t)SIM_DANGER_HOME, "home: EVERYONE HOME is the default");
    for (p = 1; p <= 3; ++p) {
        check(g_s.pawn[p].homeward == (uint8_t)SIM_HOMEWARD_HOME,
              "home: every colonist heads home, the leader's neighbours too");
    }
    run(1300 - (int)g_s.tick);
    for (p = 1; p <= 3; ++p) {
        check((g_s.pawn[p].alive != 0u) && safe_ground(p), "home: and each gets there");
    }
    check(g_s.pawn[0].tile == (int32_t)tile(42, 60), "home: he stands where he stood, alone");
    (void)printf("    EVERYONE HOME: by tick %u, 1-3 on safe ground %d%d%d; leader left on the bar\n",
                 (unsigned)g_s.tick, safe_ground(1), safe_ground(2), safe_ground(3));
}

static void t_danger_follow(void)
{
    int32_t shore = (int32_t)tile(26, 62);
    int     at_side = 1;
    int     p;

    danger_case((uint8_t)SIM_DANGER_FOLLOW, 0);
    check((g_s.pawn[1].homeward == (uint8_t)SIM_HOMEWARD_FOLLOW) &&
              (g_s.pawn[2].homeward == (uint8_t)SIM_HOMEWARD_FOLLOW),
          "follow: the two beside him follow him");
    check(g_s.pawn[3].homeward == (uint8_t)SIM_HOMEWARD_HOME, "follow: the one nine off heads home");
    /* He stays: so do they, at his side. */
    run(60);
    check((cheb(g_s.pawn[1].tile, g_s.pawn[0].tile) <= SIM_FOLLOW_CLOSE) &&
              (cheb(g_s.pawn[2].tile, g_s.pawn[0].tile) <= SIM_FOLLOW_CLOSE),
          "follow: while he stays they stand beside him");
    (void)printf("    FOLLOW ME (he stays): at tick %u, 1 and 2 are %d and %d tiles from him\n",
                 (unsigned)g_s.tick, cheb(g_s.pawn[1].tile, g_s.pawn[0].tile),
                 cheb(g_s.pawn[2].tile, g_s.pawn[0].tile));
    /* He goes ashore: they go with him, over the strip, and keep with him. */
    g_s.pawn[0].tile = shore;
    run(1300 - (int)g_s.tick);
    for (p = 1; p <= 2; ++p) {
        if (cheb(g_s.pawn[p].tile, shore) > SIM_FOLLOW_CLOSE) { at_side = 0; }
    }
    check(at_side, "follow: when he goes ashore they end at his side");
    check((g_s.pawn[1].alive != 0u) && (g_s.pawn[2].alive != 0u) && (g_s.pawn[3].alive != 0u),
          "follow: all alive");
    check(g_s.pawn[1].homeward == (uint8_t)SIM_HOMEWARD_FOLLOW,
          "follow: still following until the turn, though he is out of the flats");
    check(safe_ground(3), "follow: the one sent home is home");
    (void)printf("    FOLLOW ME (he goes ashore): at tick %u, 1 and 2 are %d and %d tiles from him, 3 home %d\n",
                 (unsigned)g_s.tick, cheb(g_s.pawn[1].tile, shore), cheb(g_s.pawn[2].tile, shore),
                 safe_ground(3));
}

static void t_danger_camp(void)
{
    int p;
    int in_refuge = 0;

    danger_case((uint8_t)SIM_DANGER_CAMP, 1);
    for (p = 1; p <= 3; ++p) {
        check(g_s.pawn[p].homeward == (uint8_t)SIM_HOMEWARD_REFUGE,
              "camp: every colonist heads for the refuge");
    }
    run(1500 - (int)g_s.tick);
    for (p = 1; p <= 3; ++p) {
        if (g_w.desig[g_s.pawn[p].tile] == DESIG_REFUGE) { in_refuge++; }
        check(g_s.pawn[p].alive != 0u, "camp: alive");
    }
    check(in_refuge == 3, "camp: all three reach the refuge");
    (void)printf("    TO THE CAMP: by tick %u, %d of 3 inside the refuge\n", (unsigned)g_s.tick,
                 in_refuge);

    /* No refuge marked: it is EVERYONE HOME. */
    danger_case((uint8_t)SIM_DANGER_CAMP, 0);
    run(1300 - (int)g_s.tick);
    for (p = 1; p <= 3; ++p) {
        check((g_s.pawn[p].alive != 0u) && safe_ground(p),
              "camp: with no refuge they go to safe ground");
    }
}

/* Changing the order out there turns them: followers go home. */
static void t_danger_change(void)
{
    uint32_t h0;

    danger_case((uint8_t)SIM_DANGER_FOLLOW, 0);
    check(g_s.pawn[1].homeward == (uint8_t)SIM_HOMEWARD_FOLLOW, "change: following");
    h0 = sim_hash(&g_s, &g_w);
    check(sim_set_danger(&g_s, (uint8_t)SIM_DANGER_HOME), "change: EVERYONE HOME ordered");
    check(sim_hash(&g_s, &g_w) != h0, "change: the order is hashed");
    check(!sim_set_danger(&g_s, (uint8_t)SIM_DANGER_HOME), "change: the same order is no change");
    check(!sim_set_danger(&g_s, (uint8_t)SIM_DANGER_COUNT), "change: an unknown order is refused");
    run(20);
    check((g_s.pawn[1].homeward == (uint8_t)SIM_HOMEWARD_HOME) &&
              (g_s.pawn[2].homeward == (uint8_t)SIM_HOMEWARD_HOME),
          "change: the followers head home");
    run(1300 - (int)g_s.tick);
    check(safe_ground(1) && safe_ground(2), "change: and get there");
}

/* One digger on the bar, the bed marked at `mark_at`; runs to tick 2300 and
 * reports whether it was still digging after the news, when the bed was dug
 * (or -1), and whether it headed home. */
static void finish_case(int mark_at, int *stayed_working, int *dug_at, int *went_home)
{
    int at[2];
    int bed = tile(44, 64);
    int t;

    at[0] = tile(10, 10);
    at[1] = tile(43, 63);
    bar_world(at, 2);
    g_w.kind[bed] = (uint8_t)K_VEIN;
    conn_rebuild(&g_w);
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    run(mark_at);
    check(sim_designate(&g_s, &g_w, bed, DESIG_DIG) == 1, "finish: a bed on the bar marked");
    *stayed_working = 0;
    *dug_at = -1;
    *went_home = 0;
    for (t = mark_at; t < 2300; ++t) {
        int pct = 0;

        run(1);
        if ((g_seen[SEV_WAY_HOME_CLOSING] != 0u) && (g_s.tick > g_first[SEV_WAY_HOME_CLOSING] + 10u) &&
            (sim_pawn_work(&g_s, &g_w, 1, &pct) == JOB_KIND_DIG) && (g_s.pawn[1].homeward == 0u)) {
            *stayed_working = 1;
        }
        if (g_s.pawn[1].homeward != 0u) { *went_home = 1; }
        if ((*dug_at < 0) && (g_w.kind[bed] != (uint8_t)K_VEIN)) { *dug_at = (int)g_s.tick; }
    }
    check(g_seen[SEV_WAY_HOME_CLOSING] >= 1u, "finish: the digger is told");
    check(g_s.pawn[1].alive != 0u, "finish: the digger lives");
    check(g_seen[SEV_CUT_OFF] == 0u, "finish: nobody is cut off");
    (void)printf("    finish (marked at %d): told at %u, dug at %d, home %d, cut off %u, drowned %u\n",
                 mark_at, (unsigned)g_first[SEV_WAY_HOME_CLOSING], *dug_at, *went_home,
                 (unsigned)g_seen[SEV_CUT_OFF], (unsigned)g_seen[SEV_DROWNED]);
}

static void t_finish_first(void)
{
    int stayed;
    int dug;
    int home;

    /* Nearly done when the news comes, and the rest of the bed and the walk
     * off the bar fit before the creek goes under: it finishes, then goes. */
    finish_case(220, &stayed, &dug, &home);
    check(stayed, "finish: the rest fits, so it keeps digging after the news");
    check(dug > (int)g_first[SEV_WAY_HOME_CLOSING], "finish: and the bed is dug after it");
    check(home, "finish: and then it heads home");
    check(world_band(&g_w, (int)g_s.pawn[1].tile) >= (uint16_t)g_w.site.tide_bands,
          "finish: and gets there");

    /* Past SIM_HOME_FINISH_PCT but too much left to finish before the step:
     * it leaves the bed at once. */
    finish_case(440, &stayed, &dug, &home);
    check(!stayed, "leave: the rest doesn't fit, so it stops digging");
    check(home, "leave: it heads home at the news");
    check((dug < 0) || (dug > 1165), "leave: the bed is not dug before the step");
    check(world_band(&g_w, (int)g_s.pawn[1].tile) >= (uint16_t)g_w.site.tide_bands,
          "leave: and gets home");
}

static void t_no_news(void)
{
    int at[2];

    /* On the flats but with a dry way home beside them: nothing to say. */
    at[0] = tile(10, 10);
    at[1] = tile(CREEK_COL - 2, 70);
    shore_world(at, 2);
    world_set_band(&g_w, tile(CREEK_COL - 2, 70), 5u);
    conn_rebuild(&g_w);
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    run(3000);
    check(g_seen[SEV_WAY_HOME_CLOSING] == 0u, "quiet: no news when the way home stays dry");
}

/* ---- the shore round-trips a save ---------------------------------------- */

static void t_save(void)
{
    int      at[2];
    uint32_t gen = 0u;

    at[0] = tile(10, 10);
    at[1] = tile(12, 10);
    shore_world(at, 2);
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    check(sim_place_camp(&g_s, &g_w, tile(20, 20)), "save: camp placed");
    g_s.camp.have[ITEM_CLAY] = 7u;
    g_s.camp.have[ITEM_REED] = 5u;
    g_w.clay[tile(30, 30)] = 4u;
    g_w.reed[tile(31, 30)] = 6u;
    g_w.regrow[tile(32, 30)] = 2u;
    g_w.strand[tile(33, 30)] = 1u;
    g_s.first_clay = 1u;
    g_s.first_reed = 1u;
    g_s.sea_told = 0x08u;
    g_s.sea_lost[ITEM_CLAY] = 11u;
    g_s.pawn[1].home_told = 1u;
    g_s.pawn[1].homeward = (uint8_t)SIM_HOMEWARD_FOLLOW;
    g_s.pawn[1].home_floor = 7u;
    check(sim_set_danger(&g_s, (uint8_t)SIM_DANGER_CAMP), "save: order set");
    check(save_write(&g_w, &g_s, "build/test_shore.sav", 3u) == SAVE_OK, "save: written");
    g_s.camp.have[ITEM_CLAY] = 0u;
    g_s.camp.have[ITEM_REED] = 0u;
    g_w.clay[tile(30, 30)] = 0u;
    g_w.reed[tile(31, 30)] = 0u;
    g_w.regrow[tile(32, 30)] = 0u;
    g_w.strand[tile(33, 30)] = 0u;
    g_s.first_clay = 0u;
    g_s.first_reed = 0u;
    g_s.sea_told = 0u;
    g_s.sea_lost[ITEM_CLAY] = 0u;
    g_s.pawn[1].home_told = 0u;
    g_s.pawn[1].homeward = 0u;
    g_s.pawn[1].home_floor = 0u;
    g_s.danger = (uint8_t)SIM_DANGER_HOME;
    check(save_read(&g_w, &g_s, "build/test_shore.sav", &gen) == SAVE_OK, "save: read");
    check((g_s.camp.have[ITEM_CLAY] == 7u) && (g_s.camp.have[ITEM_REED] == 5u),
          "save: the camp's clay and reed");
    check((g_w.clay[tile(30, 30)] == 4u) && (g_w.reed[tile(31, 30)] == 6u),
          "save: the clay and reed layers");
    check((g_w.regrow[tile(32, 30)] == 2u) && (g_w.strand[tile(33, 30)] == 1u),
          "save: regrowth and the strand");
    check((g_s.first_clay == 1u) && (g_s.first_reed == 1u) && (g_s.sea_told == 0x08u) &&
              (g_s.sea_lost[ITEM_CLAY] == 11u),
          "save: the shore's flags and the sea's tally");
    check((g_s.pawn[1].home_told == 1u) &&
              (g_s.pawn[1].homeward == (uint8_t)SIM_HOMEWARD_FOLLOW),
          "save: who was told the way home is closing, and what they do");
    check(g_s.pawn[1].home_floor == 7u, "SAVE: the warned colonist's home floor");
    check(g_s.danger == (uint8_t)SIM_DANGER_CAMP, "save: the standing order for danger");
}

/* A schema-14 file (byte [5] of the shore head zero) loads as EVERYONE HOME. */
static void t_v14(void)
{
    static uint8_t payload[SAVE_PAYLOAD_V20_MAX];
    save_header_t  head;
    FILE          *fh;
    size_t         len;
    uint32_t       h = 2166136261u;
    size_t         i;
    int            at[2];

    at[0] = tile(10, 10);
    at[1] = tile(12, 10);
    shore_world(at, 2);
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    /* A schema-14 colony had watched nothing it wrote down: the bytes the
     * watched mark took are reserved zero in such a file and the migration
     * refuses one that has them set, so `shore_start`'s watched mark comes off
     * here. */
    g_s.hw_mark    = 0u;
    g_s.tide_stage = (uint8_t)SIM_TIDE_NOTHING;
    check(save_write(&g_w, &g_s, "build/test_shore_14.sav", 1u) == SAVE_OK, "v14: saved");
    fh = fopen("build/test_shore_14.sav", "rb");
    check(fh != NULL, "v14: reopened");
    if (fh == NULL) { return; }
    check(fread(&head, sizeof head, 1u, fh) == 1u, "v14: header");
    len = (size_t)head.payload_bytes;
    check((len <= sizeof payload) && (fread(payload, len, 1u, fh) == 1u), "v14: payload");
    (void)fclose(fh);
    /* Back to schema 14/15, with the site and the archipelago off too. */
    len -= SAVE_CHAN_BYTES + SAVE_NEEDS_BYTES + SAVE_SITE_BYTES
           + SAVE_OVERWORLD_BYTES + SAVE_KNOW_BYTES
           + SAVE_SEEPS_BYTES + SAVE_PEOPLE_BYTES + SAVE_PRACTICE_BYTES
           + SAVE_TENURE_BYTES + SAVE_SEASON_BYTES + SAVE_ARRIVAL_BYTES + SAVE_WRECK_BYTES + SAVE_STORM_BYTES + SAVE_TALE_BYTES;
    check(payload[len - SAVE_SHORE_BYTES + 5u] == 0u, "v14: the default order writes zero");
    for (i = 0u; i < len; ++i) { h ^= (uint32_t)payload[i]; h *= 16777619u; }
    head.save_schema   = 14u;
    head.payload_bytes = (uint32_t)len;
    head.checksum      = h;
    fh = fopen("build/test_shore_14.sav", "wb");
    check(fh != NULL, "v14: rewritten");
    if (fh == NULL) { return; }
    check((fwrite(&head, sizeof head, 1u, fh) == 1u) && (fwrite(payload, len, 1u, fh) == 1u),
          "v14: bytes");
    (void)fclose(fh);
    g_s.danger = (uint8_t)SIM_DANGER_FOLLOW;
    check(save_read(&g_w, &g_s, "build/test_shore_14.sav", NULL) == SAVE_OK, "v14: loads");
    check(g_s.danger == (uint8_t)SIM_DANGER_HOME, "v14: as EVERYONE HOME");
}

/* A COLONY THAT HAS NOT WATCHED A SPRING DOES NOT KNOW WHERE TO GO.
 *
 * The same bar, the same news, the same standing order as `t_danger_home` --
 * and the mark taken away, which is the whole difference. Safe ground is the
 * highest water WATCHED plus a margin, so a colony whose watching has only
 * ever reached a low waterline believes the bar top is safe ground and stops
 * there, on ground a spring covers. The assertion is on the DESTINATION
 * rather than on a death, because dying depends on the geometry and being
 * wrong does not. */
static void t_unwatched(void)
{
    int at[4];
    int t;
    int stayed_low = 0;
    int bar_band;

    at[0] = tile(20, 20);
    at[1] = tile(41, 61);
    at[2] = tile(43, 61);
    at[3] = tile(33, 62);
    bar_world(at, 4);
    /* A ledge a band above the bar, still under the spring high: a
     * warned colonist climbs a band, so this is the low ground it climbs to. */
    for (t = 60; t <= 64; ++t) {
        g_w.kind[tile(45, t)] = (uint8_t)K_FLOOR;
        world_set_band(&g_w, tile(45, t), 6u);
    }
    conn_rebuild(&g_w);
    g_s.pawn[0].tile = (int32_t)tile(42, 60);
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    /* THE ONE CHANGE: this colony has watched no high water. What it comes to
     * believe over the next few hundred ticks is whatever water it sees. */
    g_s.hw_mark    = 0u;
    g_s.tide_stage = (uint8_t)SIM_TIDE_NOTHING;
    check(sim_safe_band(&g_s) == 0u, "unwatched: nothing watched, nothing believed");
    run(870);
    for (t = 1; t < 4; ++t) {
        g_s.pawn[t].tile     = (int32_t)at[t];
        g_s.pawn[t].path.len = 0;
    }
    for (t = 0; (t < 1100) && (g_seen[SEV_WAY_HOME_CLOSING] < 4u); ++t) { run(1); }
    check(g_seen[SEV_WAY_HOME_CLOSING] == 4u,
          "unwatched: they are still told -- the shout reads the water, not the mark");
    /* AND THEN ON UNTIL SOMEBODY HAS ACTUALLY SEEN WATER, because
     * the shout no longer implies it. The warning fires off a sweep in
     * flight, and a sweep used to last a dozen ticks and now lasts hundreds
     * (`TIDE_EDGE_TICKS`) -- so the four are told while the water is still
     * creeping toward them and `watch_high` is still zero. The case is
     * unchanged, a colony that has watched only a LOW waterline; this is
     * where it acquires the low waterline it is being tested on, and the
     * loop stops at the FIRST one so it stays low. */
    for (t = 0; (t < 2000) && (sim_safe_band(&g_s) == 0u); ++t) { run(1); }
    bar_band = (int)sim_safe_band(&g_s);
    check((bar_band > 0) && (bar_band < (int)g_w.site.tide_bands),
          "unwatched: and what they believe is short of the spring high");
    run(200);
    for (t = 1; t <= 3; ++t) {
        if ((g_s.pawn[t].alive != 0u) && !safe_ground(t)) { stayed_low = 1; }
    }
    check(stayed_low != 0,
          "unwatched: so somebody shelters on ground a spring tide covers");
    (void)printf("    UNWATCHED: safe band %d of a true %d at tick %u;"
                 " 1-3 above the spring high %d%d%d\n",
                 bar_band, (int)g_w.site.tide_bands, (unsigned)g_s.tick,
                 safe_ground(1), safe_ground(2), safe_ground(3));
    /* AND THE SEA CORRECTS THEM. The water goes on rising over ground they
     * called safe; the mark rises with it, and so does the belief. */
    for (t = 0; (t < 2000) && (sim_safe_band(&g_s) <= (uint8_t)bar_band); ++t) { run(1); }
    check(sim_safe_band(&g_s) > (uint8_t)bar_band,
          "unwatched: the sea comes higher than they knew and their idea of safe rises");
}

/* ---- the warned climb a band ---------------------------------------
 * Seed 7's case on the case's own ground: a colonist warned on a bar the
 * colony believes safe (bar band 5, belief 4 -- seed 7 had 6 and 4) must not
 * stand there. Its floor is the band it was warned on plus SIM_SAFE_MARGIN, so
 * it walks off by the strip before that goes under, and lives. Without the
 * floor it counts the bar as home and drowns on it. */
static void t_warned_climb(void)
{
    int     at[2];
    int     t;
    int     warned_band = -1;
    int32_t warned_at = -1;
    int     floor_seen = 0;

    at[0] = tile(10, 10);
    at[1] = tile(41, 61);
    bar_world(at, 2);
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    /* A colony that has watched only a low tide: the bar looks safe to it. */
    g_s.hw_mark    = 3u;
    g_s.watch_high = 0u;
    check(sim_believed_safe(&g_s, &g_w, (int32_t)g_bar), "climb: the bar is believed safe");
    check(sim_spring_reaches(&g_w, (int32_t)g_bar), "climb: and a spring covers it");
    for (t = 0; (t < 3000) && (g_seen[SEV_WAY_HOME_CLOSING] == 0u); ++t) {
        g_s.pawn[1].tile     = (int32_t)at[1];   /* idle, it wanders: hold it */
        g_s.pawn[1].path.len = 0;
        run(1);
    }
    check(g_seen[SEV_WAY_HOME_CLOSING] == 1u, "climb: the colonist on the bar is warned");
    if (g_seen[SEV_WAY_HOME_CLOSING] != 0u) {
        warned_at   = g_last[SEV_WAY_HOME_CLOSING].tile;
        warned_band = (int)world_band(&g_w, (int)warned_at);
        floor_seen  = (int)g_s.pawn[1].home_floor;
    }
    check(sim_believed_safe(&g_s, &g_w, warned_at),
          "climb: warned on ground the colony still believes safe");
    check(floor_seen == warned_band + (int)SIM_SAFE_MARGIN,
          "CLIMB: its floor is the warned band plus the margin");
    {
        uint32_t h0 = sim_hash(&g_s, &g_w);
        uint8_t  f  = g_s.pawn[1].home_floor;

        g_s.pawn[1].home_floor = 0u;
        check(sim_hash(&g_s, &g_w) != h0, "climb: the floor is hashed");
        g_s.pawn[1].home_floor = f;
    }
    run(40);
    check(g_s.pawn[1].tile != warned_at, "CLIMB: it does not stand where it was warned");
    run(3000);
    (void)printf("    climb: warned at %d,%d band %d (belief %u), now %d,%d band %u, alive %u\n",
                 (int)(warned_at % WORLD_W), (int)(warned_at / WORLD_W), warned_band,
                 (unsigned)sim_safe_band(&g_s) , (int)(g_s.pawn[1].tile % WORLD_W),
                 (int)(g_s.pawn[1].tile / WORLD_W),
                 (unsigned)world_band(&g_w, (int)g_s.pawn[1].tile), (unsigned)g_s.pawn[1].alive);
    check(g_s.pawn[1].alive != 0u, "CLIMB: the warned colonist lives");
    check((int)world_band(&g_w, (int)g_s.pawn[1].tile) >= warned_band + (int)SIM_SAFE_MARGIN,
          "CLIMB: on ground at least a band above where it was warned");
    check(g_s.pawn[1].home_floor == 0u, "climb: the floor is forgotten at the turn");
}

int main(void)
{
    (void)printf("  test_shore (clay, reeds, drift, the way home)\n");
    t_cut();
    t_pit_silts();
    t_drift();
    t_way_home();
    t_danger_home();
    t_unwatched();
    t_warned_climb();
    t_danger_follow();
    t_danger_camp();
    t_danger_change();
    t_finish_first();
    t_no_news();
    t_save();
    t_v14();
    if (fails != 0) {
        (void)printf("  test_shore: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_shore: OK\n");
    return 0;
}
