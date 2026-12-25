/* THE EVENING'S WORK AT THE FIRE, and STABLE.
 * Every case runs on a FLAT world, levelled dry and cleared, with a loose fire
 * lit beside the colony, so a case's geometry is its own. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "world.h"
#include "vis.h"
#include "worldgen.h"

#define CHRON "build/test_evening.chron"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

static world_t g_w;
static sim_t   g_s;

static void run(int ticks)
{
    sim_profile_t prof;
    sim_event_t   e;
    int           t;

    (void)memset(&prof, 0, sizeof prof);
    for (t = 0; t < ticks; ++t) {
        sim_tick(&g_s, &g_w, &prof);
        while (sim_events_pop(&g_s.bus, &e)) { (void)0; }
    }
}

static int tile(int col, int row) { return world_idx(col, row); }

#define FLAT_BAND 10u
#define FIRE_AT   tile(30, 30)
#define STOCK_AT  tile(33, 30)

/* Every need full, so a case is about the evening and not about a need. */
static void top_up(void)
{
    int i;
    int k;

    for (i = 0; i < g_s.pawn_n; ++i) {
        for (k = 0; k < NEED_COUNT; ++k) { g_s.pawn[i].need[k] = (uint16_t)SIM_NEED_MAX; }
    }
}

/* Three people, the leader at the fire's edge and two colonists nearby, a
 * loose fire lit at FIRE_AT with a long night of wood, and one stockpile tile
 * to hand. The clock is left at the start of the run's first day. */
static void evening_world(void)
{
    int at[3];
    int i;

    arena_reset();
    check(world_init(&g_w, 4242u), "flat: world allocates");
    check(conn_init() && path_init() && chron_init(), "flat: subsystems allocate");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    (void)remove(CHRON);
    worldgen_build(&g_w);
    for (i = 0; i < WORLD_CELLS; ++i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;
        int margin = (col < WORLD_MARGIN) || (row < WORLD_MARGIN) ||
                     (col >= WORLD_W - WORLD_MARGIN) || (row >= WORLD_H - WORLD_MARGIN);

        g_w.kind[i]     = (uint8_t)(margin ? K_SEA : K_FLOOR);
        g_w.desig[i]    = DESIG_NONE;
        g_w.ore[i]      = 0u;
        g_w.wood[i]     = 0u;
        g_w.clay[i]     = 0u;
        g_w.reed[i]     = 0u;
        g_w.cockle[i]   = 0u;
        g_w.samphire[i] = 0u;
        g_w.regrow[i]   = 0u;
        g_w.prop[i]     = (uint8_t)PROP_NONE;
        g_w.wet[i]      = 0u;
        world_set_band(&g_w, i, FLAT_BAND);
    }
    g_w.spawn_n = 0u;
    vis_clear(g_w.vis);
    at[0] = tile(29, 30);
    at[1] = tile(36, 36);
    at[2] = tile(24, 24);
    for (i = 0; i < 3; ++i) { g_w.kind[at[i]] = (uint8_t)K_PAWN; }
    g_w.seep_n        = 1u;
    g_w.seep[0]       = (int32_t)tile(31, 29);
    g_w.seep_spoil[0] = 0u;
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, CHRON), "flat: sim_init");
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    top_up();
    g_w.wood[FIRE_AT] = (uint8_t)SIM_FIRE_LIGHT_WOOD;
    check(sim_light_fire(&g_s, &g_w, (int32_t)FIRE_AT), "flat: the fire is lit");
    g_s.fire.fuel = 60000u;
    g_w.desig[STOCK_AT] = DESIG_STOCK;
}

/* Set the clock to `day_tick` of day `day` (0-based). */
static void clock_to(uint32_t day, uint32_t day_tick)
{
    g_s.tick = (day * SIM_DAY_TICKS) + day_tick - 1u;
}

/* ---- 1. the day's food, readied at the fire, and only in the awake dark ---- */

static void t_food(void)
{
    uint32_t work0;

    evening_world();
    g_w.cockle[STOCK_AT] = 20u;

    /* BY DAY, NOTHING: the evening's work is the evening's. */
    clock_to(1u, 1000u);
    run(600);
    check(g_s.ready[FIRESIDE_FOOD] == 0u, "food: nothing readied by day");

    /* THE LIT EVENING: the colonists come to the fire and ready the food. */
    clock_to(1u, SIM_SUNSET_TICK + 700u);
    top_up();
    work0 = g_s.ptime[PTIME_WORK];
    run(800);
    (void)printf("    food: %u readied in 800 ticks of evening, %u fireside ticks\n",
                 (unsigned)g_s.ready[FIRESIDE_FOOD], g_s.fireside_ticks);
    check(g_s.ready[FIRESIDE_FOOD] == (uint8_t)(3u * SIM_FOOD_PER_DAY),
          "FOOD: a day's eating for everyone is readied, and no more");
    check(g_s.fireside_units[FIRESIDE_FOOD] == (3u * SIM_FOOD_PER_DAY),
          "food: exactly that many units were worked");
    check(g_s.ptime[PTIME_WORK] > work0, "food: the evening's work counts as work, not idle");
    check(sim_at_fire(&g_s, g_s.pawn[1].tile) && sim_at_fire(&g_s, g_s.pawn[2].tile),
          "food: they went TO the fire to do it");
    check(g_w.cockle[STOCK_AT] == 20u, "food: readying eats nothing");

    /* THE SLEEP HOURS ARE NOT WORKED. */
    g_s.ready[FIRESIDE_FOOD] = 0u;
    clock_to(1u, SIM_SLEEP_TICK + 10u);
    top_up();
    run(600);
    check(g_s.ready[FIRESIDE_FOOD] == 0u, "food: nothing readied in the sleep hours");

    /* NOR WITH NO FIRE. */
    clock_to(2u, SIM_SUNSET_TICK + 700u);
    g_s.fire.fuel = 0u;
    g_s.fire.tile = -1;
    top_up();
    run(600);
    check(g_s.ready[FIRESIDE_FOOD] == 0u, "food: nothing readied with no fire to work by");
}

/* ---- 2. a readied mouthful is eaten faster, and spends its unit ----------- */

static void t_eat(void)
{
    uint16_t before;

    evening_world();
    g_w.cockle[STOCK_AT] = 20u;
    clock_to(1u, 1000u);
    top_up();
    /* Colonist 1 at the fire, hungry, the store to hand: a cooked meal. */
    g_s.pawn[1].tile = (int32_t)tile(31, 30);
    g_s.pawn[1].need[NEED_HUNGER] = (uint16_t)(SIM_NEED_SEEK - 50u);
    g_s.ready[FIRESIDE_FOOD] = 1u;
    before = g_s.pawn[1].need[NEED_HUNGER];
    run((int)SIM_EAT_READY_TICKS + 2);
    check(g_s.pawn[1].need[NEED_HUNGER] > before + 100u,
          "EAT: a readied mouthful is eaten in SIM_EAT_READY_TICKS");
    check(g_s.ready[FIRESIDE_FOOD] == 0u, "eat: and it spent the readied unit");
    before = g_s.pawn[1].need[NEED_HUNGER];
    run((int)SIM_EAT_READY_TICKS + 2);
    check(g_s.pawn[1].need[NEED_HUNGER] < before + 100u,
          "eat: the next, unreadied, is not eaten that fast");
}

/* ---- 3. reed and clay readied for a waiting camp shorten its build -------- */

static uint32_t build_ticks(uint8_t reed_ready, uint8_t clay_ready)
{
    uint32_t t;
    int      k;

    evening_world();
    check(sim_place_camp(&g_s, &g_w, tile(30, 33)), "build: camp placed");
    for (k = 0; k < ITEM_KINDS; ++k) {
        g_s.camp.have[k] = (uint8_t)sim_camp_need(&g_s, k);
    }
    g_s.ready[FIRESIDE_REED] = reed_ready;
    g_s.ready[FIRESIDE_CLAY] = clay_ready;
    clock_to(1u, 500u);
    for (t = 0u; t < 5000u; t += 10u) {
        top_up();
        run(10);
        if (g_s.camp.state == (uint8_t)CAMP_DONE) { break; }
    }
    return t;
}

static void t_build(void)
{
    uint32_t plain;
    uint32_t readied;

    /* THE EVENING READIES WHAT WAS DELIVERED, AND ONLY THAT. */
    evening_world();
    check(sim_place_camp(&g_s, &g_w, tile(30, 33)), "build: camp placed");
    g_s.camp.have[ITEM_REED] = 5u;
    g_s.camp.have[ITEM_CLAY] = 2u;
    clock_to(1u, SIM_SUNSET_TICK + 50u);
    top_up();
    run(1500);
    check((g_s.ready[FIRESIDE_REED] == 5u) && (g_s.ready[FIRESIDE_CLAY] == 2u),
          "BUILD: the delivered reed and clay are readied at the fire, no more");

    plain   = build_ticks(0u, 0u);
    readied = build_ticks((uint8_t)SIM_CAMP_REED, (uint8_t)SIM_CAMP_CLAY);
    (void)printf("    build: %u ticks from nothing readied, %u with it all readied\n",
                 plain, readied);
    check(plain < 5000u, "build: PRECONDITION -- the camp is built at all");
    check(readied < plain, "BUILD: readied material builds sooner");
    check(g_s.ready[FIRESIDE_REED] == 0u, "build: the readied reed went into the roof");
}

/* ---- 3b. before any camp, the reed and clay stocked at the loose
 * fire are readied, and kept for the camp to come ------------------------- */

static void t_before_camp(void)
{
    uint8_t reed_need;
    uint8_t clay_need;
    int     k;

    evening_world();
    check(g_s.camp.state == (uint8_t)CAMP_NONE, "pre-camp: PRECONDITION -- no camp");
    g_w.reed[STOCK_AT] = 20u;
    g_w.clay[STOCK_AT] = 20u;
    reed_need = (uint8_t)sim_camp_need(&g_s, ITEM_REED);
    clay_need = (uint8_t)sim_camp_need(&g_s, ITEM_CLAY);

    clock_to(1u, SIM_SUNSET_TICK + 50u);
    top_up();
    run(1500);
    (void)printf("    pre-camp: %u reed and %u clay readied of %u and %u a camp takes\n",
                 (unsigned)g_s.ready[FIRESIDE_REED], (unsigned)g_s.ready[FIRESIDE_CLAY],
                 (unsigned)reed_need, (unsigned)clay_need);
    check((g_s.ready[FIRESIDE_REED] == reed_need) && (g_s.ready[FIRESIDE_CLAY] == clay_need),
          "PRE-CAMP: the stocked reed and clay are readied at the loose fire, "
          "up to what a camp takes and no more");
    check((g_w.reed[STOCK_AT] == 20u) && (g_w.clay[STOCK_AT] == 20u),
          "pre-camp: readying takes nothing off the pile");

    /* THE NIGHT PASSES AND THE READIED STOCK IS KEPT. */
    clock_to(1u, SIM_SLEEP_TICK - 5u);
    top_up();
    run(20);
    check((g_s.ready[FIRESIDE_REED] == reed_need) && (g_s.ready[FIRESIDE_CLAY] == clay_need),
          "PRE-CAMP: lying down does not throw the readied reed and clay away");

    /* A CAMP IS PLACED AND SUPPLIED: what was readied goes on the build. */
    check(sim_place_camp(&g_s, &g_w, tile(30, 33)), "pre-camp: camp placed");
    check((g_s.ready[FIRESIDE_REED] == reed_need) && (g_s.ready[FIRESIDE_CLAY] == clay_need),
          "PRE-CAMP: placing the camp keeps what was readied for it");
    for (k = 0; k < ITEM_KINDS; ++k) {
        g_s.camp.have[k] = (uint8_t)sim_camp_need(&g_s, k);
    }
    clock_to(2u, 500u);
    {
        uint32_t t;

        for (t = 0u; t < 5000u; t += 10u) {
            top_up();
            run(10);
            if (g_s.camp.state == (uint8_t)CAMP_DONE) { break; }
        }
        (void)printf("    pre-camp: the camp built in %u ticks\n", (unsigned)t);
    }
    check(g_s.camp.state == (uint8_t)CAMP_DONE, "pre-camp: the camp stands");
    check(g_s.fireside_units[FIRESIDE_REED] >= reed_need,
          "pre-camp: the units were worked at the fire, not set by hand");

    /* AND THE READIED COUNT NEVER OUTRUNS THE PILE. */
    evening_world();
    g_w.reed[STOCK_AT] = 20u;
    g_s.ready[FIRESIDE_REED] = reed_need;
    g_w.reed[STOCK_AT] = 2u;
    clock_to(1u, SIM_SLEEP_TICK - 5u);
    top_up();
    run(20);
    check(g_s.ready[FIRESIDE_REED] == 2u,
          "pre-camp: readied reed is clamped to the reed the colony still holds");
}

/* ---- 4. stable: three conditions, two evenings, one chronicle line -------- */

static int chron_count(uint8_t type)
{
    chron_event_t ev[64];
    int           n;
    int           i;
    int           c = 0;

    chron_flush(CHRON);
    n = chron_tail(CHRON, ev, 64);
    for (i = 0; i < n; ++i) {
        if (ev[i].type == type) { c++; }
    }
    return c;
}

/* One evening: everyone slept warm last night, food and fire as given. */
static void one_evening(uint32_t day, uint8_t slept)
{
    int i;

    clock_to(day, SIM_SUNSET_TICK - 5u);
    for (i = 0; i < g_s.pawn_n; ++i) { g_s.pawn[i].slept_now = slept; }
    g_s.fire.fuel = (g_s.fire.tile >= 0) ? 60000u : 0u;
    top_up();
    run((int)(SIM_SLEEP_TICK - SIM_SUNSET_TICK) + 10);
}

static void t_stable(void)
{
    evening_world();
    g_w.cockle[STOCK_AT] = 40u;
    check(!sim_colony_stable(&g_s), "stable: not at the start");

    one_evening(1u, (uint8_t)SLEPT_WARM);
    check(sim_stable_run(&g_s) == 1u, "stable: one evening held is a run of one");
    check(!sim_colony_stable(&g_s), "STABLE: one evening is not enough");

    one_evening(2u, (uint8_t)SLEPT_WARM);
    check(sim_colony_stable(&g_s), "STABLE: two evenings running is");
    check(chron_count((uint8_t)EV_COLONY_STABLE) == 1, "STABLE: and the chronicle says so");

    one_evening(3u, (uint8_t)SLEPT_WARM);
    check(sim_stable_run(&g_s) == 3u, "stable: a third evening holds");
    check(chron_count((uint8_t)EV_COLONY_STABLE) == 1, "STABLE: the line is written ONCE");

    /* ANY ONE CONDITION FAILING ENDS IT. */
    one_evening(4u, (uint8_t)SLEPT_ROUGH);
    check(!sim_colony_stable(&g_s) && (sim_stable_run(&g_s) == 0u),
          "STABLE: somebody slept on the bare ground -- it falls away");
    one_evening(5u, (uint8_t)SLEPT_WARM);
    one_evening(6u, (uint8_t)SLEPT_WARM);
    check(sim_colony_stable(&g_s), "stable: and comes back");
    one_evening(7u, 0u);
    check(!sim_colony_stable(&g_s), "STABLE: somebody did not sleep at all last night");
    one_evening(8u, (uint8_t)SLEPT_WARM);
    one_evening(9u, (uint8_t)SLEPT_WARM);
    g_w.cockle[STOCK_AT] = (uint8_t)((3u * SIM_FOOD_PER_DAY) - 1u);
    one_evening(10u, (uint8_t)SLEPT_WARM);
    check(!sim_colony_stable(&g_s), "STABLE: less than a day's food for everyone");
    g_w.cockle[STOCK_AT] = 40u;
    one_evening(11u, (uint8_t)SLEPT_WARM);
    one_evening(12u, (uint8_t)SLEPT_WARM);
    check(sim_colony_stable(&g_s), "stable: fed again, two evenings on");
    g_s.fire.fuel = 0u;
    g_s.fire.tile = -1;
    one_evening(13u, (uint8_t)SLEPT_WARM);
    check(!sim_colony_stable(&g_s), "STABLE: no fire tonight");
    check(chron_count((uint8_t)EV_COLONY_STABLE) == 1, "stable: still one line in the record");
}

/* ---- 5. where they slept is recorded by the rung they slept on ----------- */

static void t_slept(void)
{
    evening_world();
    clock_to(1u, SIM_SLEEP_TICK + 100u);
    top_up();
    g_s.pawn[1].tile      = (int32_t)tile(31, 31);   /* beside the fire */
    g_s.pawn[1].need[NEED_REST] = (uint16_t)(SIM_NEED_SEEK - 50u);
    g_s.pawn[1].need_act  = (uint8_t)NEED_ACT_SLEEP;
    g_s.pawn[1].need_tile = (int32_t)tile(31, 31);
    g_s.pawn[2].tile      = (int32_t)tile(60, 60);   /* rough, far off */
    g_s.pawn[2].need[NEED_REST] = (uint16_t)(SIM_NEED_SEEK - 50u);
    g_s.pawn[2].need_act  = (uint8_t)NEED_ACT_SLEEP;
    g_s.pawn[2].need_tile = (int32_t)tile(60, 60);
    run(50);
    check(g_s.pawn[1].slept_now == (uint8_t)SLEPT_WARM, "SLEPT: beside the fire is warm");
    check(g_s.pawn[2].slept_now == (uint8_t)SLEPT_ROUGH, "SLEPT: the bare ground is rough");
    clock_to(2u, SIM_SUNSET_TICK - 1u);
    run(3);
    check((g_s.pawn[1].slept_last == (uint8_t)SLEPT_WARM) &&
              (g_s.pawn[2].slept_last == (uint8_t)SLEPT_ROUGH),
          "slept: at sunset the night is filed as last night");
}

/* ---- 6. it all survives a save ------------------------------------------- */

static void t_save(void)
{
    uint32_t h0;

    evening_world();
    g_s.ready[FIRESIDE_FOOD] = 4u;
    g_s.ready[FIRESIDE_REED] = 3u;
    g_s.ready[FIRESIDE_CLAY] = 2u;
    g_s.stable_run     = 2u;
    g_s.stable_reached = 1u;
    g_s.pawn[1].fside      = (uint8_t)FIRESIDE_REED;
    g_s.pawn[1].work       = 7u;
    g_s.pawn[1].slept_now  = (uint8_t)SLEPT_WARM;
    g_s.pawn[2].slept_last = (uint8_t)(SLEPT_WARM | SLEPT_ROUGH);
    h0 = sim_hash(&g_s, &g_w);
    check(save_write(&g_w, &g_s, "build/test_evening.sav", 1u) == SAVE_OK, "save: written");
    (void)memset(g_s.ready, 0, sizeof g_s.ready);
    g_s.stable_run         = 0u;
    g_s.stable_reached     = 0u;
    g_s.pawn[1].fside      = 0u;
    g_s.pawn[1].slept_now  = 0u;
    g_s.pawn[2].slept_last = 0u;
    check(save_read(&g_w, &g_s, "build/test_evening.sav", NULL) == SAVE_OK, "save: read");
    conn_rebuild(&g_w);
    check((g_s.ready[FIRESIDE_FOOD] == 4u) && (g_s.ready[FIRESIDE_REED] == 3u) &&
              (g_s.ready[FIRESIDE_CLAY] == 2u), "save: what the evenings readied");
    check(sim_colony_stable(&g_s) && (g_s.stable_reached == 1u), "save: stable, and that it was reached");
    check((g_s.pawn[1].fside == (uint8_t)FIRESIDE_REED) &&
              (g_s.pawn[1].slept_now == (uint8_t)SLEPT_WARM) &&
              (g_s.pawn[2].slept_last == (uint8_t)(SLEPT_WARM | SLEPT_ROUGH)),
          "save: the work in hand and the nights' sleep");
    check(sim_hash(&g_s, &g_w) == h0, "SAVE: the hash is restored");
}

int main(void)
{
    (void)printf("  test_evening (the evening's work at the fire, and stable)\n");
    t_food();
    t_eat();
    t_build();
    t_before_camp();
    t_stable();
    t_slept();
    t_save();
    if (fails != 0) {
        (void)printf("  test_evening: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_evening: OK\n");
    return 0;
}
