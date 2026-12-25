/* THE SHORE, QA round 2: one case per finding, each written to fail against
 * the code the finding describes. Levelled worlds with a creek cut in from
 * the sea (as test_shore.c), so each case's geometry is its own; the save
 * case uses a generated map. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "overworld.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "tide.h"
#include "vis.h"
#include "world.h"
#include "worldgen.h"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

static world_t     g_w;
static sim_t       g_s;
static uint32_t    g_seen[SEV_KIND_COUNT];
static sim_event_t g_last[SEV_KIND_COUNT];
static uint32_t    g_first[SEV_KIND_COUNT];
static uint32_t    g_need[ITEM_KINDS];

static void drain(void)
{
    sim_event_t e;

    while (sim_events_pop(&g_s.bus, &e)) {
        if (e.kind >= (uint8_t)SEV_KIND_COUNT) { continue; }
        if (g_seen[e.kind] == 0u) { g_first[e.kind] = e.tick; }
        g_seen[e.kind]++;
        g_last[e.kind] = e;
        if ((e.kind == (uint8_t)SEV_NEED_MATERIAL) && (e.other > 0) &&
            (e.other < ITEM_KINDS)) {
            g_need[e.other]++;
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
        world_set_band(&g_w, i, FLAT_BAND);
    }
    for (r = CREEK_TOP; r < WORLD_H - WORLD_MARGIN; ++r) {
        world_set_band(&g_w, tile(CREEK_COL, r), 1u);
    }
    g_w.spawn_n = 0u;
    vis_clear(g_w.vis);
}

/* Pawns on `at[0..n)`, the sim started, pawn 0 the leader, all joined. */
static void shore_start(const int *at, int n)
{
    int i;

    for (i = 0; i < n; ++i) { g_w.kind[at[i]] = (uint8_t)K_PAWN; }
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, NULL), "sim_init");
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    (void)memset(g_seen, 0, sizeof g_seen);
    (void)memset(g_first, 0, sizeof g_first);
    (void)memset(g_need, 0, sizeof g_need);
}

/* A walled block out on the flats holding a bar of band `bar_band`, reached
 * by a strip of band 3 from the creek; home is the dry ground outside. */
static void bar_ground(unsigned bar_band)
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
            world_set_band(&g_w, tile(c, r), bar_band);
        }
    }
}

static int count_items(int kind)
{
    int      i;
    uint32_t n = 0u;

    for (i = 0; i < WORLD_CELLS; ++i) { n += world_items(&g_w, i, kind); }
    return (int)n;
}

/* ---- 1. nobody is sent out to work the coming step cuts off ------------- */

/* The bar goes when the creek does, at the step to waterline 3 (tick 1165). */
static void t_gate(void)
{
    int at[2];
    int bed = tile(44, 64);
    int took = 0;

    at[0] = tile(10, 10);
    at[1] = tile(20, 20);
    bar_ground(5u);
    g_w.kind[bed] = (uint8_t)K_VEIN;
    shore_start(at, 2);
    run(940);
    check(tide_ticks_to_rise(&g_w) <= sim_home_warn_ticks(&g_w), "gate: inside the warning window");
    check(sim_designate(&g_s, &g_w, bed, DESIG_DIG) == 1, "gate: a bed on the bar marked");
    while (g_s.tick < 1165u) {
        run(1);
        if (g_s.pawn[1].job >= 0) { took = 1; }
    }
    check(!took, "gate: the digger is not sent out to the bar as the creek is about to close");

    /* The same mark early in the rise is taken. */
    bar_ground(5u);
    g_w.kind[bed] = (uint8_t)K_VEIN;
    shore_start(at, 2);
    run(300);
    check(sim_designate(&g_s, &g_w, bed, DESIG_DIG) == 1, "gate: marked early");
    run(20);
    check(g_s.pawn[1].job >= 0, "gate: early in the rise the work is taken");
}

/* ---- 1b. the walk to water before bed keeps the flats gate after dark --- */

/* A seep on the bar, the block opening as the creek is about to close: the
 * colonist turns in thirsty rather than walk out to it. Early in the rise
 * the same seep is drunk at. No fire, so the reach plays no part. */
static int night_drink_case(int rise_ticks)
{
    int at[2];
    int seep = tile(42, 62);
    int drank = 0;
    int i;

    at[0] = tile(10, 10);
    at[1] = tile(20, 20);
    bar_ground(5u);
    shore_start(at, 2);
    g_w.seep[0] = (int32_t)seep;
    g_w.seep_n  = 1u;
    g_w.seep_spoil[0]   = 0u;
    g_w.seep_touched[0] = 0u;
    run(rise_ticks);
    g_s.tick = SIM_SLEEP_TICK;
    g_s.pawn[1].need[NEED_THIRST] = 340u;
    for (i = 0; i < 200; ++i) {
        run(1);
        if (g_s.pawn[1].need_act == (uint8_t)NEED_ACT_DRINK) { drank = 1; }
    }
    return drank;
}

static void t_night_drink_gate(void)
{
    int drank = night_drink_case(940);

    check(drank == 0, "NIGHT DRINK: the creek about to close, it does not walk out to the bar's water");
    check(sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP, "night drink: it turns in thirsty");
    check(night_drink_case(300) != 0, "night drink: early in the rise the same water is drunk at");
}

/* ---- 1c. nor is a load fetched off the bar after dark ----------- */

/* Wood lying on the bar, under a moon with company and no fire: as the creek
 * is about to close it is left; early in the rise it is fetched. */
static int night_haul_case(int rise_ticks)
{
    int at[3];
    int pile = tile(42, 62);
    int i;

    at[0] = tile(10, 10);
    at[1] = tile(20, 20);
    at[2] = tile(22, 20);
    bar_ground(5u);
    shore_start(at, 3);
    for (i = 0; i < WORLD_CELLS; ++i) { vis_learn(g_w.vis, i, 1, 0); }
    run(rise_ticks);
    (void)sim_designate(&g_s, &g_w, tile(12, 12), DESIG_STOCK);
    g_w.wood[pile] = 2u;
    g_w.moon = (uint32_t)WORLD_MOON_HALF;
    g_s.tick = (uint32_t)SIM_SUNSET_TICK + 900u;
    for (i = 0; i < 100; ++i) {
        int p;

        run(1);
        for (p = 1; p < g_s.pawn_n; ++p) {
            int j = (int)g_s.pawn[p].job;

            if ((j >= 0) && (g_s.job[j].kind == (uint8_t)JOB_KIND_HAUL)) { return 1; }
        }
    }
    return 0;
}

static void t_night_haul_gate(void)
{
    check(night_haul_case(940) == 0,
          "NIGHT HAUL: the creek about to close, nobody goes out to the bar for the wood");
    check(night_haul_case(300) != 0, "night haul: early in the rise the wood is fetched");
}

/* ---- 1d. cut off in the block on a bar it believes safe --------
 *
 * The colony's mark is short, so the bar reads as safe and a
 * colonist cut off on it in the sleep block lies down there. The spring takes
 * the bar. Under a moon the water at its feet wakes it (the water instinct
 * runs before the needs), as it would anyone standing there. */
static void t_cut_off_bar(void)
{
    int at[3];
    int bar = tile(42, 62);
    int i;
    int slept_dry  = 0;
    int first_wet  = -1;
    int asleep_wet = 0;

    at[0] = tile(10, 10);
    at[1] = tile(20, 20);
    at[2] = tile(22, 20);
    bar_ground(7u);
    shore_start(at, 3);
    g_s.hw_mark = 3u;                     /* believed safe from band 4 */
    run(1300);                            /* the creek has closed */
    g_s.pawn[2].tile       = (int32_t)bar;
    g_s.pawn[2].path.len   = 0;
    g_s.pawn[2].homeward   = (uint8_t)SIM_HOMEWARD_HOME;
    g_s.pawn[2].home_told  = 1u;
    g_s.pawn[2].home_floor = 0u;
    g_w.moon = (uint32_t)WORLD_MOON_HALF;
    g_s.tick = SIM_SLEEP_TICK;
    for (i = 0; i < 2500; ++i) {
        int d;

        run(1);
        d = (int)world_water_depth(&g_w, (int)g_s.pawn[2].tile);
        if ((d == 0) && (first_wet < 0) &&
            (sim_pawn_need_act(&g_s, 2) == NEED_ACT_SLEEP)) { slept_dry = 1; }
        if ((d > 0) && (first_wet < 0)) { first_wet = i; }
        if ((d > 0) && (sim_pawn_need_act(&g_s, 2) == NEED_ACT_SLEEP)) { asleep_wet++; }
    }
    check(slept_dry, "CUT OFF ON THE BAR: in the block it sleeps on the ground it believes safe");
    check(first_wet >= 0, "cut off on the bar: and the spring takes the bar");
    check(asleep_wet <= 1, "CUT OFF ON THE BAR: the water at its feet wakes it");
    check(g_s.pawn[2].alive != 0u, "cut off on the bar: it lives");
}

/* AND ANY DRINK AFTER DARK, not only the one before bed: before
 * dawn, the creek about to close, a colonist under SEEK does not walk out to
 * the bar's water; by day, the tide the same, it does. */
static int ordinary_night_drink_case(int rise_ticks, uint32_t day_tick)
{
    int at[2];
    int seep = tile(42, 62);
    int drank = 0;
    int i;

    at[0] = tile(10, 10);
    at[1] = tile(20, 20);
    bar_ground(5u);
    shore_start(at, 2);
    g_w.seep[0] = (int32_t)seep;
    g_w.seep_n  = 1u;
    g_w.seep_spoil[0]   = 0u;
    g_w.seep_touched[0] = 0u;
    run(rise_ticks);
    g_s.tick = day_tick;
    g_s.pawn[1].need[NEED_THIRST] = (uint16_t)(SIM_NEED_SEEK - 50u);
    for (i = 0; i < 200; ++i) {
        run(1);
        if (g_s.pawn[1].need_act == (uint8_t)NEED_ACT_DRINK) { drank = 1; }
    }
    return drank;
}

static void t_ordinary_night_drink_gate(void)
{
    check(ordinary_night_drink_case(940, SIM_WAKE_TICK + 100u) == 0,
          "NIGHT DRINK: before dawn, the creek about to close, it does not walk out to the bar's water");
    check(ordinary_night_drink_case(940, SIM_SUNSET_TICK + 100u) == 0,
          "NIGHT DRINK: at dusk, nor then");
    check(ordinary_night_drink_case(300, SIM_WAKE_TICK + 100u) != 0,
          "night drink: before dawn, early in the rise, the same water is drunk at");
    check(ordinary_night_drink_case(940, SIM_SUNSET_TICK - 2000u) != 0,
          "night drink: by day, the creek about to close, it is drunk at as before");
}

/* Reeds under water are not cut. */
static void t_cut_wet(void)
{
    int at[2];
    int reed = tile(CREEK_COL + 1, 70);
    int t;
    int cut_wet = 0;

    at[0] = tile(10, 10);
    at[1] = tile(CREEK_COL + 2, 70);
    shore_ground();
    world_set_band(&g_w, reed, 3u);
    g_w.prop[reed] = (uint8_t)PROP_REEDS;
    shore_start(at, 2);
    for (t = 0; (t < 3000) && (g_w.wet[reed] == 0u); ++t) { run(1); }
    check(g_w.wet[reed] != 0u, "cut: the reeds are under water");
    check(sim_designate(&g_s, &g_w, reed, DESIG_CUT) == 1, "cut: reeds marked");
    for (t = 0; t < 600; ++t) {
        run(1);
        if ((g_w.prop[reed] != (uint8_t)PROP_REEDS) && (g_w.wet[reed] != 0u)) { cut_wet = 1; }
    }
    check(!cut_wet, "cut: reeds under water are not cut");
}

/* The last step of a spring high lands just after the turn. A bar that only
 * that step cuts off: band 7, joined to home by a strip of band 6. The
 * leader stands on it (he is told, never moved). */
static void t_after_turn(void)
{
    int      at[2];
    uint32_t after = 0u;

    at[0] = tile(20, 20);
    at[1] = tile(42, 62);
    bar_ground(7u);
    g_w.kind[tile(42, 59)] = (uint8_t)K_FLOOR;
    g_w.kind[tile(42, 58)] = (uint8_t)K_FLOOR;
    world_set_band(&g_w, tile(42, 59), 6u);
    world_set_band(&g_w, tile(42, 58), 6u);
    shore_start(at, 2);
    sim_set_leader(&g_s, 1);    /* pawns are numbered in tile order */
    run(2990);
    while (g_s.tick < 3200u) {
        uint32_t n = g_seen[SEV_WAY_HOME_CLOSING];

        run(1);
        if ((g_seen[SEV_WAY_HOME_CLOSING] > n) && (g_w.tide.dir < 0) &&
            (g_last[SEV_WAY_HOME_CLOSING].pawn == 1)) {
            after = g_s.tick;
        }
    }
    check(g_w.tide.waterline == tide_high_waterline(&g_w), "turn: the water is at the spring high");
    check(after != 0u, "turn: the step that lands after the turn is still told");
    (void)printf("    turn: told after the turn at tick %u\n", (unsigned)after);
}

/* Standing in shallow water to work, with dry ground a step away, is not a
 * way home: the pawn is judged by where it stands. The reeds can only be cut
 * from a band-4 tile at the creek's edge. */
static void t_own_way(void)
{
    int at[2];
    int reed  = tile(CREEK_COL + 1, 69);
    int stand = tile(CREEK_COL + 1, 70);
    int t;
    int told_there = 0;

    at[0] = tile(10, 10);
    at[1] = tile(CREEK_COL + 3, 70);
    shore_ground();
    world_set_band(&g_w, stand, 4u);
    g_w.kind[tile(CREEK_COL + 1, 68)] = (uint8_t)K_WALL;
    g_w.kind[tile(CREEK_COL + 2, 69)] = (uint8_t)K_WALL;
    g_w.prop[reed] = (uint8_t)PROP_REEDS;
    shore_start(at, 2);
    /* Just after the step that wets the stand, well before the next. */
    for (t = 0; t < 3000; ++t) {
        run(1);
        if ((world_water_depth(&g_w, stand) != 0u) && (g_w.tide.sweeping == 0u)) { break; }
    }
    check(world_water_depth(&g_w, stand) == 1u, "own: the stand is in shallow water");
    check(tide_ticks_to_rise(&g_w) > sim_home_warn_ticks(&g_w) + 40u, "own: before the warning window");
    check(sim_designate(&g_s, &g_w, reed, DESIG_CUT) == 1, "own: reeds marked");
    for (t = 0; t < 400; ++t) {
        run(1);
        if ((g_seen[SEV_WAY_HOME_CLOSING] != 0u) && (g_last[SEV_WAY_HOME_CLOSING].pawn == 1) &&
            (g_last[SEV_WAY_HOME_CLOSING].tile == (int32_t)stand)) {
            told_there = 1;
        }
    }
    check(told_there, "own: the colonist working in the water is told before the step");
}

/* ---- 3. what the flats yield goes home in the worker's hands ------------ */

static void t_carry_home(void)
{
    int at[2];
    int bed   = tile(25, 25);
    int reed  = tile(28, 25);
    int stock = tile(20, 24);
    int t;
    int left  = 0;

    at[0] = tile(10, 10);
    at[1] = tile(20, 22);
    shore_ground();
    g_w.kind[bed] = (uint8_t)K_VEIN;
    world_set_band(&g_w, bed, 4u);   /* flats work, in a hollow the sea can't reach */
    g_w.prop[reed] = (uint8_t)PROP_REEDS;
    shore_start(at, 2);
    check(sim_designate(&g_s, &g_w, stock, DESIG_STOCK) == 1, "carry: a stockpile");
    check(sim_designate(&g_s, &g_w, bed, DESIG_DIG) == 1, "carry: a bed marked");
    for (t = 0; (t < 2000) && (g_w.kind[bed] == (uint8_t)K_VEIN); ++t) { run(1); }
    check(g_w.kind[bed] != (uint8_t)K_VEIN, "carry: the bed is dug");
    check((sim_pawn_carry_kind(&g_s, 1) == (uint8_t)ITEM_CLAY) && (g_s.pawn[1].carry == SIM_DIG_CLAY),
          "carry: the digger holds the clay");
    check(count_items(ITEM_CLAY) == 0, "carry: no clay is left on the ground at the dig");
    check(sim_designate(&g_s, &g_w, reed, DESIG_CUT) == 1, "carry: reeds marked");
    for (t = 0; t < 1500; ++t) {
        run(1);
        if ((world_items(&g_w, stock, ITEM_REED) == 0u) &&
            (count_items(ITEM_REED) != 0)) {
            left = 1;
        }
    }
    check(!left, "carry: no reed is left on the ground at the cut");
    check(sim_colony_stock(&g_s, &g_w, ITEM_CLAY) == SIM_DIG_CLAY, "carry: the clay is stocked");
    check(sim_colony_stock(&g_s, &g_w, ITEM_REED) == SIM_CUT_YIELD, "carry: the reed is stocked");
}

/* ---- 5. NEED STONE: blocked or unreachable quarrying is not work ---------- */

static void t_need_quarry(void)
{
    int at[2];
    int rock = tile(60, 20);
    int bed  = tile(40, 20);
    int dr;
    int dc;

    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    shore_ground();
    g_w.kind[rock] = (uint8_t)K_WALL;
    for (dr = -2; dr <= 2; ++dr) {      /* walled in: nobody can stand beside it */
        for (dc = -2; dc <= 2; ++dc) {
            if ((abs(dr) == 2) || (abs(dc) == 2)) { g_w.kind[rock + (dr * WORLD_W) + dc] = (uint8_t)K_WALL; }
        }
    }
    g_w.kind[bed] = (uint8_t)K_VEIN;
    world_set_band(&g_w, bed, 4u);
    shore_start(at, 2);
    check(sim_place_camp(&g_s, &g_w, tile(30, 30)), "need: camp placed");
    check(sim_designate(&g_s, &g_w, rock, DESIG_QUARRY) == 1, "need: an unreachable rock marked");
    sim_add_job(&g_s, bed);    /* an old save's MINE mark on a clay bed: DIG work */
    run((int)SIM_NEED_TELL_EVERY * 3);
    check(g_need[ITEM_STONE] != 0u,
          "need: a quarry mark nobody can reach, and a bed marked MINE, don't quiet NEED STONE");
}

/* ---- 6. a stale path does not walk onto a tile that stopped being floor --- */

static void t_path_silt(void)
{
    int at[2];
    int tree  = tile(20, 32);
    int ahead = tile(20, 26);
    int t;
    int on_bed = 0;

    at[0] = tile(10, 10);
    at[1] = tile(20, 20);
    shore_ground();
    g_w.prop[tree] = (uint8_t)PROP_TREE;
    shore_start(at, 2);
    check(sim_designate(&g_s, &g_w, tree, DESIG_CHOP) == 1, "path: a tree marked");
    for (t = 0; (t < 100) && (g_s.pawn[1].path.len == 0); ++t) { run(1); }
    check(g_s.pawn[1].path.len > 0, "path: the colonist sets off");
    /* Ground on the route stops being walkable (clay no longer does that). */
    g_w.kind[ahead] = (uint8_t)K_WALL;
    conn_rebuild(&g_w);
    for (t = 0; t < 300; ++t) {
        run(1);
        if (g_w.kind[g_s.pawn[1].tile] == (uint8_t)K_WALL) { on_bed = 1; }
    }
    check(!on_bed, "path: the colonist never steps onto a tile that stopped being ground");
}

/* ---- 7. out of reach is not at hand; full stockpiles don't strand a load -- */

static void t_need_reach(void)
{
    int at[2];
    int pile = tile(60, 20);

    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    shore_ground();
    {
        int dr;
        int dc;

        for (dr = -1; dr <= 1; ++dr) {
            for (dc = -1; dc <= 1; ++dc) {
                if ((dr != 0) || (dc != 0)) { g_w.kind[pile + (dr * WORLD_W) + dc] = (uint8_t)K_WALL; }
            }
        }
    }
    g_w.ore[pile] = 5u;     /* stone enough, walled in */
    shore_start(at, 2);
    check(sim_place_camp(&g_s, &g_w, tile(30, 30)), "reach: camp placed");
    run((int)SIM_NEED_TELL_EVERY * 2);
    check(g_need[ITEM_STONE] != 0u, "reach: stone nobody can reach is not at hand");
}

static void t_full_drop(void)
{
    int at[3];
    int stock = tile(30, 20);
    int i;
    int dry_pile = 0;

    at[0] = tile(10, 10);
    at[1] = tile(31, 21);
    at[2] = tile(33, 21);
    shore_ground();
    shore_start(at, 3);
    check(sim_designate(&g_s, &g_w, stock, DESIG_STOCK) == 1, "full: a stockpile");
    g_w.ore[stock] = (uint8_t)SIM_STOCK_PER_TILE;    /* and it is full */
    g_s.pawn[1].carry      = 10u;                    /* a full load, bound for it */
    g_s.pawn[1].carry_kind = (uint8_t)ITEM_WOOD;
    g_s.pawn[1].haul_state = (uint8_t)HAUL_TO_STOCK;
    g_s.pawn[2].carry      = 4u;                     /* a part load, nothing more to add */
    g_s.pawn[2].carry_kind = (uint8_t)ITEM_REED;
    run((int)SIM_FULL_WAIT_TICKS + 300);
    check(g_s.pawn[1].carry == 0u, "full: the full load is put down after the wait");
    check(g_s.pawn[1].haul_state == (uint8_t)HAUL_NONE, "full: and the hauler is free");
    check(g_s.pawn[2].carry == 0u, "full: the part load is put down too");
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((g_w.wood[i] == 10u) && (g_w.desig[i] != DESIG_STOCK) &&
            (world_water_state(&g_w, i) == WATER_DRY) && !sim_spring_reaches(&g_w, i)) {
            dry_pile = 1;
        }
    }
    check(dry_pile, "full: on dry high ground, not a stockpile");
    check(g_w.wood[stock] == 0u, "full: nothing is forced onto the full stockpile");
}

/* ---- the shore's periodic work is off the assignment tick ---------------- */

static void t_phase(void)
{
    int at[1];
    int low = tile(CREEK_COL + 1, 70);

    at[0] = tile(10, 10);
    shore_ground();
    world_set_band(&g_w, low, 3u);
    g_w.clay[low] = 4u;
    shore_start(at, 1);
    run(3200);
    check(g_seen[SEV_SEA_TOOK] != 0u, "phase: the sea took the clay");
    check((g_first[SEV_SEA_TOOK] % 10u) == SIM_SHORE_PHASE, "phase: drift runs on tick % 10 == 5");
}

/* ---- 2. a save from before the shore is given reeds ------------------------ */

static void t_v13_reeds(void)
{
    static uint8_t payload[SAVE_PAYLOAD_V38_MAX];
    worldgen_bands_t bands;
    save_header_t  head;
    FILE          *fh;
    size_t         len;
    uint32_t       h = 2166136261u;
    size_t         i;
    int            reeds_before = 0;
    int            reeds = 0;
    int            off_band = 0;
    int            trees_before = 0;
    int            trees = 0;

    arena_reset();
    check(world_init(&g_w, 1234u), "v13: world allocates");
    check(conn_init() && path_init() && chron_init(), "v13: subsystems allocate");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_w);
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, NULL), "v13: sim_init");
    /* A schema-13 world: no reeds. */
    for (i = 0u; i < (size_t)WORLD_CELLS; ++i) {
        if (g_w.prop[i] == (uint8_t)PROP_REEDS) { g_w.prop[i] = (uint8_t)PROP_NONE; reeds_before++; }
        if (g_w.prop[i] == (uint8_t)PROP_TREE)  { trees_before++; }
    }
    check(reeds_before > 0, "v13: the map grows reeds today");
    check(save_write(&g_w, &g_s, "build/test_shore2_13.sav", 1u) == SAVE_OK, "v13: saved");
    fh = fopen("build/test_shore2_13.sav", "rb");
    check(fh != NULL, "v13: reopened");
    if (fh == NULL) { return; }
    check(fread(&head, sizeof head, 1u, fh) == 1u, "v13: header");
    len = (size_t)head.payload_bytes;
    check((len <= sizeof payload) && (fread(payload, len, 1u, fh) == 1u), "v13: payload");
    (void)fclose(fh);
    /* Back to schema 13: every block appended since comes off. The site and
     * the archipelago join the list -- the site used to ride the cap's slack
     * and the archipelago is far too big to. */
    len -= SAVE_CHAN_BYTES + SAVE_SHORE_BYTES + SAVE_NEEDS_BYTES
           + SAVE_SITE_BYTES + SAVE_OVERWORLD_BYTES + SAVE_KNOW_BYTES
           + SAVE_SEEPS_BYTES + SAVE_PEOPLE_BYTES + SAVE_PRACTICE_BYTES
           + SAVE_TENURE_BYTES + SAVE_SEASON_BYTES + SAVE_ARRIVAL_BYTES + SAVE_WRECK_BYTES + SAVE_STORM_BYTES + SAVE_TALE_BYTES;
    for (i = 0u; i < len; ++i) { h ^= (uint32_t)payload[i]; h *= 16777619u; }
    head.save_schema   = 13u;
    head.payload_bytes = (uint32_t)len;
    head.checksum      = h;
    fh = fopen("build/test_shore2_13.sav", "wb");
    check(fh != NULL, "v13: rewritten");
    if (fh == NULL) { return; }
    check((fwrite(&head, sizeof head, 1u, fh) == 1u) && (fwrite(payload, len, 1u, fh) == 1u),
          "v13: bytes");
    (void)fclose(fh);
    (void)memset(g_w.chan, 0, (size_t)WORLD_CELLS);
    check(save_read(&g_w, &g_s, "build/test_shore2_13.sav", NULL) == SAVE_OK, "v13: loads");
    worldgen_bands(&g_w, &bands);
    for (i = 0u; i < (size_t)WORLD_CELLS; ++i) {
        uint16_t b = world_band(&g_w, (int)i);

        if (g_w.prop[i] == (uint8_t)PROP_TREE) { trees++; }
        if (g_w.prop[i] != (uint8_t)PROP_REEDS) { continue; }
        reeds++;
        if ((b < bands.reed_lo) || (b > bands.reed_hi) ||
            (g_w.kind[i] != (uint8_t)K_FLOOR)) {
            off_band++;
        }
    }
    (void)printf("    v13: %d reeds on the map, %d after the migration\n", reeds_before, reeds);
    check(reeds * 2 > reeds_before, "v13: the migrated map has reeds again");
    check(off_band == 0, "v13: only on floor in the reed bands");
    check(trees == trees_before, "v13: nothing else is overgrown");
}

int main(void)
{
    (void)printf("  test_shore2 (QA round 2: the way home, yields, needs, loads)\n");
    t_gate();
    t_night_drink_gate();
    t_ordinary_night_drink_gate();
    t_night_haul_gate();
    t_cut_off_bar();
    t_cut_wet();
    t_after_turn();
    t_own_way();
    t_carry_home();
    t_need_quarry();
    t_path_silt();
    t_need_reach();
    t_full_drop();
    t_phase();
    t_v13_reeds();
    if (fails != 0) {
        (void)printf("  test_shore2: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_shore2: OK\n");
    return 0;
}
