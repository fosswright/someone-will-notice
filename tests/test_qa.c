/* FIRST TIDE QA regressions: one case per QA finding, each written to fail
 * against the code the finding describes. Flat, levelled worlds as in
 * test_slice.c, so each case's geometry is its own. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "scenario.h"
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

static void drain(void)
{
    sim_event_t e;

    while (sim_events_pop(&g_s.bus, &e)) { (void)0; }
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

#define FLAT_BAND 10u

static int tile(int col, int row) { return world_idx(col, row); }

/* A levelled world with pawns on `at[0..n)` (index order), entity ids
 * starting at `first_id`. */
static void flat_world_ids(const int *at, int n, uint32_t first_id)
{
    int i;

    arena_reset();
    check(world_init(&g_w, 4242u), "flat: world allocates");
    check(conn_init() && path_init() && chron_init(), "flat: subsystems allocate");
    chron_set_next_id(first_id);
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
        g_w.prop[i]  = (uint8_t)PROP_NONE;
        g_w.wet[i]   = 0u;
        world_set_band(&g_w, i, FLAT_BAND);
    }
    g_w.spawn_n = 0u;
    for (i = 0; i < n; ++i) { g_w.kind[at[i]] = (uint8_t)K_PAWN; }
    /* A LEVELLED WORLD NEEDS FRESH WATER LIKE ANY OTHER. `worldgen`
     * laid seeps on the terrain this helper has just flattened away, so the
     * list points at ground that is no longer what it was; one seep in the
     * middle of the cleared map is the smallest thing that makes the world
     * playable, which is what every case below assumes. */
    g_w.seep_n     = 1u;
    g_w.seep[0]    = (int32_t)world_idx(WORLD_W / 2, WORLD_H / 2);
    g_w.seep_spoil[0] = 0u;
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, NULL), "flat: sim_init");
    drain();
}

static void flat_world(const int *at, int n) { flat_world_ids(at, n, 1u); }

/* Walls on every tile at Chebyshev distance `r` from `centre`. */
static void wall_ring(int centre, int r)
{
    int dr;

    for (dr = -r; dr <= r; ++dr) {
        int dc;

        for (dc = -r; dc <= r; ++dc) {
            if ((abs(dc) != r) && (abs(dr) != r)) { continue; }
            g_w.kind[centre + (dr * WORLD_W) + dc] = (uint8_t)K_WALL;
        }
    }
}

static int count_jobs(int kind, int state)
{
    int j;
    int n = 0;

    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        if (g_s.job[j].state == (uint8_t)JOB_FREE) { continue; }
        if ((kind >= 0) && (g_s.job[j].kind != (uint8_t)kind))   { continue; }
        if ((state >= 0) && (g_s.job[j].state != (uint8_t)state)) { continue; }
        n++;
    }
    return n;
}

static void supply_camp(void)
{
    int k;

    for (k = ITEM_NONE + 1; k < ITEM_KINDS; ++k) {
        g_s.camp.have[k] = (uint8_t)sim_camp_need(&g_s, k);
    }
}

/* ---- 1. blocked work is reopened ---------------------------------------- */

static void t_blocked_chop(void)
{
    int at[1];
    int tree = tile(40, 40);
    int t;

    at[0] = tile(10, 10);
    flat_world(at, 1);
    sim_join_all(&g_s);
    g_w.prop[tree] = (uint8_t)PROP_TREE;
    wall_ring(tree, 2);
    conn_rebuild(&g_w);
    check(sim_designate(&g_s, &g_w, tree, DESIG_CHOP) == 1, "blocked chop: designated");
    run(100);
    check(g_w.prop[tree] == (uint8_t)PROP_TREE, "blocked chop: walled-in tree stands");
    /* The wall opens (as a mine would open it, or the tide would fall). */
    g_w.kind[tile(40, 38)] = (uint8_t)K_FLOOR;
    conn_rebuild(&g_w);
    for (t = 0; (t < 3000) && (g_w.prop[tree] == (uint8_t)PROP_TREE); ++t) { run(1); }
    check(g_w.prop[tree] == (uint8_t)PROP_STUMP, "blocked chop: felled once reachable");
}

/* A job already BLOCKED (from an earlier block) is reopened by a tide sweep
 * even when nothing is mined. */
static void t_blocked_tide(void)
{
    int at[1];
    int tree = tile(40, 40);
    int j;
    int t;
    uint32_t rb;

    at[0] = tile(10, 10);
    flat_world(at, 1);
    sim_join_all(&g_s);
    g_w.prop[tree] = (uint8_t)PROP_TREE;
    check(sim_designate(&g_s, &g_w, tree, DESIG_CHOP) == 1, "tide reopen: designated");
    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        if (g_s.job[j].state != (uint8_t)JOB_FREE) { g_s.job[j].state = (uint8_t)JOB_BLOCKED; }
    }
    rb = conn_rebuild_count();
    for (t = 0; (t < 6000) && (conn_rebuild_count() == rb); ++t) { run(1); }
    check(conn_rebuild_count() != rb, "tide reopen: the tide swept");
    run(20);
    check(count_jobs(JOB_KIND_CHOP, JOB_BLOCKED) == 0, "tide reopen: blocked chop reopened");
}

static void t_blocked_build(void)
{
    int at[1];
    int home = tile(10, 10);
    int c = tile(40, 40);
    int t;

    at[0] = home;
    flat_world(at, 1);
    sim_join_all(&g_s);
    check(sim_place_camp(&g_s, &g_w, c), "blocked build: camp placed");
    supply_camp();
    wall_ring(home, 2);
    conn_rebuild(&g_w);
    run(100);
    check(g_s.camp.state == (uint8_t)CAMP_BLUEPRINT, "blocked build: not built from a pocket");
    g_w.kind[tile(10, 12)] = (uint8_t)K_FLOOR;
    conn_rebuild(&g_w);
    for (t = 0; (t < 4000) && (g_s.camp.state != (uint8_t)CAMP_DONE); ++t) { run(1); }
    check(g_s.camp.state == (uint8_t)CAMP_DONE, "blocked build: built once reachable");

    /* ensure_build_jobs reopens a blocked build job rather than counting it. */
    flat_world(at, 1);
    sim_join_all(&g_s);
    check(sim_place_camp(&g_s, &g_w, c), "blocked build 2: camp placed");
    supply_camp();
    run(10);
    for (t = 0; t < SIM_MAX_JOBS; ++t) {
        if (g_s.job[t].kind == (uint8_t)JOB_KIND_BUILD &&
            g_s.job[t].state != (uint8_t)JOB_FREE && g_s.job[t].owner < 0) {
            g_s.job[t].state = (uint8_t)JOB_BLOCKED;
        }
    }
    run(10);
    check(count_jobs(JOB_KIND_BUILD, JOB_BLOCKED) == 0,
          "blocked build 2: ensure_build_jobs reopens blocked build jobs");
}

/* ---- 2. a released fetch is freed, and never destroys a load ------------- */

static uint32_t stone_total(void)
{
    uint32_t sum = 0u;
    int      i;

    for (i = 0; i < WORLD_CELLS; ++i) { sum += (uint32_t)g_w.ore[i]; }
    for (i = 0; i < g_s.pawn_n; ++i) {
        if (g_s.pawn[i].carry_kind == (uint8_t)ITEM_STONE) { sum += g_s.pawn[i].carry; }
    }
    return sum + (uint32_t)g_s.camp.have[ITEM_STONE];
}

static void t_fetch_release(void)
{
    int at[2];
    int stock = tile(30, 20);
    int stock2 = tile(30, 21);

    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    flat_world(at, 2);
    sim_join_all(&g_s);
    (void)sim_designate(&g_s, &g_w, stock, DESIG_STOCK);
    (void)sim_designate(&g_s, &g_w, stock2, DESIG_STOCK);
    g_w.wood[stock] = 12u;
    g_w.ore[stock2] = 6u;
    check(sim_place_camp(&g_s, &g_w, tile(40, 40)), "fetch: camp placed");
    /* Pawn 1 holds a wood fetch; pawn 0 has 3 stone in hand. */
    g_s.job[0].tile  = (int32_t)stock;
    g_s.job[0].state = (uint8_t)JOB_TAKEN;
    g_s.job[0].kind  = (uint8_t)JOB_KIND_SUPPLY;
    g_s.job[0].item  = (uint8_t)ITEM_WOOD;
    g_s.job[0].owner = 1;
    g_s.pawn[1].job  = 0;
    g_s.pawn[0].carry      = 3u;
    g_s.pawn[0].carry_kind = (uint8_t)ITEM_STONE;
    check(stone_total() == 9u, "fetch: 9 stone at the start");
    sim_set_leader(&g_s, 1);     /* releases pawn 1's fetch */
    check(g_s.job[0].state == (uint8_t)JOB_FREE, "fetch: a released fetch is freed");
    run(400);
    check(stone_total() == 9u, "fetch: no stone destroyed by a taken-over fetch");
}

/* ---- 3. a designation backlog does not starve the camp ------------------- */

static void t_supply_first(void)
{
    int at[3];
    int c;
    int r;
    int t;
    uint32_t first = 0u;

    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    at[2] = tile(24, 20);
    flat_world(at, 3);
    sim_join_all(&g_s);
    for (r = 30; r < 34; ++r) {
        for (c = 20; c < 30; ++c) {
            g_w.prop[tile(c, r)] = (uint8_t)PROP_TREE;
            (void)sim_designate(&g_s, &g_w, tile(c, r), DESIG_CHOP);
        }
    }
    (void)sim_designate(&g_s, &g_w, tile(20, 25), DESIG_STOCK);
    (void)sim_designate(&g_s, &g_w, tile(21, 25), DESIG_STOCK);
    g_w.wood[tile(20, 25)] = 12u;
    g_w.ore[tile(21, 25)]  = 6u;
    check(sim_place_camp(&g_s, &g_w, tile(50, 50)), "supply first: camp placed");
    for (t = 0; t < 2000; ++t) {
        run(1);
        if ((g_s.camp.have[ITEM_WOOD] != 0u) || (g_s.camp.have[ITEM_STONE] != 0u)) {
            first = g_s.tick;
            break;
        }
    }
    (void)printf("    supply first: first delivery at tick %u\n", (unsigned)first);
    check((first != 0u) && (first < 400u),
          "supply first: first delivery within 400 ticks despite 40 chops");
}

/* ---- 4. strangers mill the same whatever the entity-id counter ----------- */

static void t_mill_ids(void)
{
    int      at[4];
    int32_t  a[4];
    int      p;
    int      same = 1;

    at[0] = tile(10, 10);
    at[1] = tile(30, 30);
    at[2] = tile(50, 50);
    at[3] = tile(70, 70);
    flat_world_ids(at, 4, 1u);
    run(3000);
    for (p = 0; p < 4; ++p) { a[p] = g_s.pawn[p].tile; }
    flat_world_ids(at, 4, 777u);
    run(3000);
    for (p = 1; p < 4; ++p) {
        if (a[p] != g_s.pawn[p].tile) { same = 0; }
    }
    check(same, "mill: the same seed mills the same after the id counter moved");
}

/* ---- 5. the slice's state is in the hash ---------------------------------- */

static void t_hash_fields(void)
{
    static sim_t keep;
    int      at[2];
    uint32_t h0;

    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    flat_world(at, 2);
    run(5);
    h0 = sim_hash(&g_s, &g_w);
#define FIELD(expr, v, name) do { \
        (void)memcpy(&keep, &g_s, sizeof keep); \
        (expr) = (v); \
        check(sim_hash(&g_s, &g_w) != h0, "hash covers " name); \
        (void)memcpy(&g_s, &keep, sizeof keep); \
    } while (0)
    FIELD(g_s.job[3].item, (uint8_t)ITEM_WOOD, "job.item");
    FIELD(g_s.job[3].kind, (uint8_t)JOB_KIND_CHOP, "job.kind");
    FIELD(g_s.spring_highs, (uint16_t)2u, "spring_highs");
    FIELD(g_s.first_wood, (uint8_t)1u, "first_wood");
    FIELD(g_s.first_stone, (uint8_t)1u, "first_stone");
    FIELD(g_s.turn_pending, (uint8_t)1u, "turn_pending");
    FIELD(g_s.pawn[1].wake_tile, (int32_t)tile(5, 5), "wake_tile");
#undef FIELD
    check(sim_hash(&g_s, &g_w) == h0, "hash: restored");
}

static void t_slice_scenario(void)
{
    scenario_slice_t r;
    uint32_t         h1;
    uint32_t         h2;

    arena_reset();
    /* 24,000 TICKS, NOT 12,000. Half of a 12,000-tick day is now night,
     * and clay is closed after dark (no blue in firelight) while the flats are
     * moon-gated -- so a one-day scenario no longer reaches work this case is
     * about. Swept 24,000 to 48,000: `pits` is still 0 at 24,000 and the clay
     * is dug from 30,000 up. TWO AND A HALF DAYS, and the assertions are
     * unchanged -- what moved is how long the mechanism takes, which is the
     * finding, not the claim. */
    h1 = scenario_slice_hash(1234u, 30000, &r);
    (void)printf("    slice scenario: hash %08X rallied=%d camp=%d wood=%u stone=%u "
                 "felled=%u mined=%u\n", (unsigned)h1, r.rallied, r.camp_state,
                 (unsigned)r.have_wood, (unsigned)r.have_stone,
                 (unsigned)r.felled, (unsigned)r.mined);
    check(h1 != 0u, "slice scenario: ran");
    check(r.rallied >= 1, "slice scenario: a stranger rallied");
    check(r.camp_state == CAMP_DONE, "slice scenario: the camp was built");
    check(r.felled >= 1u, "slice scenario: a tree was felled");
    check(r.mined >= 1u, "slice scenario: the ground was dug or quarried");
    check(r.pits >= 1u, "slice scenario: clay was dug");
    check(r.cut >= 1u, "slice scenario: reeds were cut");
    check(r.sea_lost >= 1u, "slice scenario: the sea took what was left low");
    (void)printf("    slice scenario: raked=%u gathered=%u need_low=%u died=%u fed_min=%u "
                 "hearth=%u food=%u\n", (unsigned)r.raked, (unsigned)r.gathered,
                 (unsigned)r.need_low, (unsigned)r.need_died, (unsigned)r.fed_min,
                 (unsigned)r.hearth, (unsigned)r.food_stock);
    check((r.raked >= 1u) && (r.gathered >= 1u), "slice scenario: cockles raked, samphire gathered");
    check(r.food_stock >= 1u, "slice scenario: food reached the stockpile");
    check(r.hearth > 0u, "slice scenario: the hearth is kept burning");
    check(r.need_died == 0u, "slice scenario: nobody died of a need");
    check(r.fed_min > 0u, "slice scenario: nobody's hunger ran out");
    arena_reset();
    h2 = scenario_slice_hash(1234u, 30000, &r);
    check(h1 == h2, "slice scenario: same seed, same hash");
}

/* ---- 6. the leader survives a save; a finished run refuses orders -------- */

static void t_leader_save(void)
{
    int      at[3];
    int      tree = tile(24, 21);
    uint32_t gen = 0u;

    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    at[2] = tile(24, 20);
    flat_world(at, 3);
    sim_set_leader(&g_s, 2);
    check(save_write(&g_w, &g_s, "build/test_qa_leader.sav", 1u) == SAVE_OK, "leader: saved");
    g_s.leader = -1;
    check(save_read(&g_w, &g_s, "build/test_qa_leader.sav", &gen) == SAVE_OK, "leader: read");
    conn_rebuild(&g_w);
    check(g_s.leader == 2, "leader: the leader index round-trips");
    sim_set_leader(&g_s, 2);   /* the refusals below are about him, loaded or not */

    /* Leader dead: no orders. */
    g_w.prop[tree] = (uint8_t)PROP_TREE;
    g_s.pawn[1].tile = (int32_t)tile(23, 20);
    g_s.pawn[2].alive = 0u;
    check(sim_player_job(&g_s, &g_w, tree) != PLAYER_JOB_OK, "refuse: work with the leader dead");
    check(!sim_place_camp(&g_s, &g_w, tile(40, 40)), "refuse: camp with the leader dead");
    g_s.pawn[2].alive = 1u;
    g_s.camp.state  = (uint8_t)CAMP_NONE;   /* in case it was wrongly placed */
    g_s.camp.centre = -1;
    /* Run over: no orders either. */
    g_s.run_over = (uint8_t)SIM_RUN_COLONY_FELL;
    check(sim_player_job(&g_s, &g_w, tree) != PLAYER_JOB_OK, "refuse: work once the run is over");
    check(!sim_place_camp(&g_s, &g_w, tile(40, 40)), "refuse: camp once the run is over");
    check(!sim_rally(&g_s, &g_w, 1), "refuse: rally once the run is over");
    g_s.run_over = (uint8_t)SIM_RUN_ON;
    check(sim_player_job(&g_s, &g_w, tree) == PLAYER_JOB_OK, "refuse: work allowed while on");
}

/* ---- 7. a carrier with nowhere to go re-checks the camp; no bouncing ------ */

static void t_carrier_waits(void)
{
    int at[1];
    int c = tile(50, 50);
    int stock = tile(20, 22);
    int t;

    at[0] = tile(20, 20);
    flat_world(at, 1);
    sim_join_all(&g_s);
    check(sim_place_camp(&g_s, &g_w, c), "carrier: camp placed");
    wall_ring(c, 3);
    (void)sim_designate(&g_s, &g_w, stock, DESIG_STOCK);
    g_w.ore[stock] = (uint8_t)SIM_STOCK_PER_TILE;      /* full */
    conn_rebuild(&g_w);
    g_s.pawn[0].carry      = 5u;
    g_s.pawn[0].carry_kind = (uint8_t)ITEM_WOOD;
    g_s.pawn[0].haul_state = (uint8_t)HAUL_TO_SITE;
    run(300);
    check(g_s.camp.have[ITEM_WOOD] == 0u, "carrier: nothing delivered to a walled camp");
    g_w.kind[tile(50, 47)] = (uint8_t)K_FLOOR;
    conn_rebuild(&g_w);
    for (t = 0; (t < 2000) && (g_s.camp.have[ITEM_WOOD] == 0u); ++t) { run(1); }
    check(g_s.camp.have[ITEM_WOOD] == 5u, "carrier: a waiting carrier delivers once it can");

    /* No bounce: an unreachable camp is not fetched for. */
    flat_world(at, 1);
    sim_join_all(&g_s);
    check(sim_place_camp(&g_s, &g_w, c), "bounce: camp placed");
    wall_ring(c, 3);
    (void)sim_designate(&g_s, &g_w, stock, DESIG_STOCK);
    g_w.wood[stock] = 12u;
    conn_rebuild(&g_w);
    run(800);
    (void)printf("    bounce: pickups %u deposits %u\n", (unsigned)g_s.haul_pickups,
                 (unsigned)g_s.haul_deposits);
    check(g_s.haul_deposits <= 1u, "bounce: no stockpile<->camp shuttling");
}

/* ---- 8. a failed path to the camp backs off -------------------------------- */

static void t_site_backoff(void)
{
    int      at[1];
    int      c = tile(50, 50);
    uint32_t calls;

    at[0] = tile(20, 20);
    flat_world(at, 1);
    sim_join_all(&g_s);
    check(sim_place_camp(&g_s, &g_w, c), "backoff: camp placed");
    /* Walls WITHOUT a connectivity rebuild: conn says yes, A* says no. */
    wall_ring(c, 2);
    g_s.pawn[0].carry      = 5u;
    g_s.pawn[0].carry_kind = (uint8_t)ITEM_WOOD;
    g_s.pawn[0].haul_state = (uint8_t)HAUL_TO_SITE;
    path_reset_counters();
    run(100);
    calls = path_calls();
    (void)printf("    backoff: %u path calls in 100 ticks\n", (unsigned)calls);
    check(calls <= 10u, "backoff: a failing path is not retried every tick");
}

/* ---- 9. a full job pool refuses designation; camp work keeps its slots ---- */

static void t_pool_full(void)
{
    int at[1];
    int i;
    int ok = 0;
    int refused_marked = 0;

    at[0] = tile(10, 10);
    flat_world(at, 1);
    sim_join_all(&g_s);
    wall_ring(tile(10, 10), 1);      /* he takes nothing */
    conn_rebuild(&g_w);
    for (i = 0; i < 300; ++i) {
        int t = tile(20 + (i % 50), 20 + (i / 50));

        g_w.prop[t] = (uint8_t)PROP_TREE;
        if (sim_designate(&g_s, &g_w, t, DESIG_CHOP) == 1) {
            ok++;
        } else if (g_w.desig[t] == DESIG_CHOP) {
            refused_marked++;
        }
    }
    (void)printf("    pool: %d designations accepted of 300\n", ok);
    check(ok < SIM_MAX_JOBS, "pool: designation refused once the pool is full");
    check(ok == count_jobs(JOB_KIND_CHOP, -1), "pool: every accepted designation has a job");
    check(refused_marked == 0, "pool: a refused designation leaves no mark");
    check(sim_place_camp(&g_s, &g_w, tile(70, 60)), "pool: camp placed");
    supply_camp();
    run(10);
    check(count_jobs(JOB_KIND_BUILD, -1) == SIM_CAMP_BUILDERS,
          "pool: the camp's build jobs still get slots");
}

/* ---- 10. a migrated fallen colony loads as over ------------------------- */

static void t_migrated_fall(void)
{
    static uint8_t payload[SAVE_PAYLOAD_V20_MAX];
    int            at[2];
    save_header_t  head;
    FILE          *fh;
    size_t         len;
    uint32_t       h = 2166136261u;
    size_t         i;
    save_result_t  r;

    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    flat_world(at, 2);
    g_w.fall = 1u;
    check(save_write(&g_w, &g_s, "build/test_qa_fall.sav", 1u) == SAVE_OK, "fall: saved");
    fh = fopen("build/test_qa_fall.sav", "rb");
    check(fh != NULL, "fall: reopened");
    if (fh == NULL) { return; }
    check(fread(&head, sizeof head, 1u, fh) == 1u, "fall: header");
    len = (size_t)head.payload_bytes;
    check((len <= sizeof payload) && (fread(payload, len, 1u, fh) == 1u), "fall: payload");
    (void)fclose(fh);
    /* Back to schema 12: none of the blocks appended since then existed.
     * EVERY one of them comes off, which it did not before -- the chan and
     * site blocks used to be left on and absorbed by the v12 cap's slack, and
     * the archipelago is too big for that slack to hide. A payload that says
     * v12 and is exactly a v12 payload is what this fixture always meant. */
    len -= SAVE_SLICE_BYTES + SAVE_SHORE_BYTES + SAVE_NEEDS_BYTES
           + SAVE_CHAN_BYTES + SAVE_SITE_BYTES + SAVE_OVERWORLD_BYTES + SAVE_KNOW_BYTES
           + SAVE_SEEPS_BYTES + SAVE_PEOPLE_BYTES + SAVE_PRACTICE_BYTES
           + SAVE_TENURE_BYTES + SAVE_SEASON_BYTES + SAVE_ARRIVAL_BYTES + SAVE_WRECK_BYTES + SAVE_STORM_BYTES + SAVE_TALE_BYTES;
    for (i = 0u; i < len; ++i) { h ^= (uint32_t)payload[i]; h *= 16777619u; }
    head.save_schema   = 12u;
    head.payload_bytes = (uint32_t)len;
    head.checksum      = h;
    fh = fopen("build/test_qa_fall12.sav", "wb");
    check(fh != NULL, "fall: v12 written");
    if (fh == NULL) { return; }
    check((fwrite(&head, sizeof head, 1u, fh) == 1u) &&
              (fwrite(payload, len, 1u, fh) == 1u), "fall: v12 bytes");
    (void)fclose(fh);
    g_s.run_over = (uint8_t)SIM_RUN_ON;
    g_w.fall = 0u;
    r = save_read(&g_w, &g_s, "build/test_qa_fall12.sav", NULL);
    check(r == SAVE_OK, "fall: the v12 file migrates");
    check(g_w.fall == 1u, "fall: the fall flag loads");
    check(g_s.run_over != (uint8_t)SIM_RUN_ON, "fall: a migrated fallen colony's run is over");
}

/* ---- tuning: the camp costs more, and the goal needs the colony found ---- */

/* `n` pawns on a flat world, the first `joined` of them joined, the camp
 * standing, run past the first spring high. */
static int goal_with(int n, int joined, int dead)
{
    int at[7];
    int i;

    for (i = 0; i < n; ++i) { at[i] = tile(20 + (2 * i), 20); }
    flat_world(at, n);
    sim_set_leader(&g_s, 0);
    for (i = 0; i < joined; ++i) { g_s.pawn[i].joined = 1u; }
    check(sim_place_camp(&g_s, &g_w, tile(40, 40)), "goal: camp placed");
    g_s.camp.state = (uint8_t)CAMP_DONE;
    /* Dead ones still count as found: kill the last `dead` joined colonists. */
    for (i = joined - dead; i < joined; ++i) { g_s.pawn[i].alive = 0u; }
    /* THE LEADER'S NEEDS ARE HELD FOR THE RUN. This case is about the
     * GOAL and it has to last past the goal spring, which is longer than
     * thirst's whole clock; without this it measures whether the leader found
     * water, which is `t_fire`'s question. The colonists
     * are left to look after themselves. */
    {
        int tick;

        for (tick = 0; tick < (int)sim_goal_spring_tick(&g_w) + 50; ++tick) {
            int k;

            for (k = 0; k < NEED_COUNT; ++k) {
                g_s.pawn[g_s.leader].need[k] = (uint16_t)SIM_NEED_MAX;
            }
            run(1);
        }
    }
    check(g_s.spring_highs >= 2u, "goal: the goal spring high passed");
    return (int)g_s.goal;
}

/* The camp is sized for the colony it shelters: the first
 * `SIM_CAMP_HEADS_FREE` build the same hut and every head after that adds a
 * span. The free count is the colony (3) rather than the old goal's 4,
 * and the base moved back one head with the per-head rate -- so SEVEN
 * HEADS STILL LANDS ON 18/12/12/3, which is the check that the size changed
 * and the rule did not. */
static void t_camp_recipe(void)
{
    int at[7];
    int i;

    for (i = 0; i < 7; ++i) { at[i] = tile(20 + (2 * i), 20); }
    flat_world(at, 7);
    sim_set_leader(&g_s, 0);
    for (i = 0; i < 3; ++i) { g_s.pawn[i].joined = 1u; }
    check(sim_colony_found(&g_s) == 3, "recipe: three found");
    check(sim_camp_need(&g_s, ITEM_WOOD) == 10, "recipe: a hut for three, 10 wood");
    check(sim_camp_need(&g_s, ITEM_CLAY) == 8, "recipe: 8 clay");
    check(sim_camp_need(&g_s, ITEM_REED) == 8, "recipe: 8 reed");
    check(sim_camp_need(&g_s, ITEM_STONE) == 3, "recipe: 3 stone, one hearth");
    g_s.pawn[3].joined = 1u;
    check(sim_camp_need(&g_s, ITEM_WOOD) == 12, "recipe: the fourth head adds 2 wood");
    check(sim_camp_need(&g_s, ITEM_CLAY) == 9, "recipe: ... and 1 clay");
    for (i = 0; i < 7; ++i) { g_s.pawn[i].joined = 1u; }
    check(sim_camp_need(&g_s, ITEM_WOOD) == 18, "recipe: seven is still the old 18 wood");
    check(sim_camp_need(&g_s, ITEM_CLAY) == 12, "recipe: ... 12 clay");
    check(sim_camp_need(&g_s, ITEM_REED) == 12, "recipe: ... 12 reed");
    /* A death does not shrink it: the count is who was found, not who lives. */
    g_s.pawn[6].alive = 0u;
    check(sim_camp_need(&g_s, ITEM_WOOD) == 18, "recipe: a death does not shrink the camp");
}

/* THE GOAL IS EVERYONE FOUND. The old bar was 4 of the seven,
 * which a colony of three can never reach, so it becomes all of them. */
static void t_goal_found(void)
{
    check(goal_with(3, 2, 0) == 0, "goal: one still out there is not enough");
    check(goal_with(3, 3, 0) == 1, "goal: everyone found meets it");
    check(goal_with(3, 3, 1) == 1, "goal: the dead still count as found");
    check(goal_with(4, 3, 0) == 0, "goal: and it follows the roster, not a number");
}

int main(void)
{
    (void)printf("  test_qa (First Tide QA regressions)\n");
    t_blocked_chop();
    t_blocked_tide();
    t_blocked_build();
    t_fetch_release();
    t_supply_first();
    t_mill_ids();
    t_hash_fields();
    t_slice_scenario();
    t_leader_save();
    t_carrier_waits();
    t_site_backoff();
    t_pool_full();
    t_migrated_fall();
    t_camp_recipe();
    t_goal_found();
    if (fails != 0) {
        (void)printf("  test_qa: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_qa: OK\n");
    return 0;
}
