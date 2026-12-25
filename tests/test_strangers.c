/* A STRANGER IS SURVIVING, OR FAILING TO, ON ITS OWN.
 *
 * Two halves. The MECHANISMS on a levelled world, where each case's geometry
 * is its own: a stranger drinks at a seep it has found, rakes a bed and eats,
 * fells a tree and lights its own fire, takes nothing the colony has marked,
 * dies when it cannot, and its body is found. Then the INSTRUMENT: three fixed
 * worlds (seed 7, seed 27, seed 7 island 0), built as `world_start`
 * builds them, played with nobody rallying anyone, and a `strangers:` line per
 * stranger saying how long it lived, what killed it, and what it did. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "overworld.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "site.h"
#include "tide.h"
#include "vis.h"
#include "world.h"
#include "worldgen.h"

#define CHRON "build/test_strangers.chron"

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

    while (sim_events_pop(&g_s.bus, &e)) { }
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

static int tile(int col, int row) { return world_idx(col, row); }

/* ---- the levelled world ---------------------------------------------------- */

#define FLAT_BAND 10u

/* Pawn 0 the leader at `lead`, pawn 1 a stranger at `st` (pawns take index
 * order, so `lead` must come first), every need full,
 * no seep, no food, no trees: each case lays what it needs. */
static void flat_world(int lead, int st)
{
    int i;

    arena_reset();
    check(world_init(&g_w, 4242u), "flat: world allocates");
    check(conn_init() && path_init() && chron_init(), "flat: subsystems allocate");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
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
        g_w.moisture[i] = 0u;
        world_set_band(&g_w, i, FLAT_BAND);
    }
    g_w.spawn_n = 0u;
    vis_clear(g_w.vis);
    g_w.kind[lead] = (uint8_t)K_PAWN;
    g_w.kind[st]   = (uint8_t)K_PAWN;
    g_w.seep_n = 0u;
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, CHRON), "flat: sim_init");
    sim_set_leader(&g_s, 0);
    for (i = 0; i < g_s.pawn_n; ++i) {
        int k;

        for (k = 0; k < NEED_COUNT; ++k) { g_s.pawn[i].need[k] = (uint16_t)SIM_NEED_MAX; }
    }
}

static void add_seep(int t)
{
    g_w.seep[g_w.seep_n]       = (int32_t)t;
    g_w.seep_spoil[g_w.seep_n] = 0u;
    g_w.seep_n++;
}

/* 1. THIRST: it finds the seep by looking, and drinks. The seep is out of its
 * sight when it wakes (but within SIM_STRANGER_SEARCH_R), so the first
 * walk is a search. */
static void t_drinks(void)
{
    int st  = tile(20, 20);
    int sp  = tile(20, 30);

    flat_world(tile(85, 6), st);
    add_seep(sp);
    check(!vis_seen(g_w.vis, sp, TW_VIEWER_PAWN(1)), "drink: the seep starts unseen");
    g_s.pawn[1].need[NEED_THIRST] = 400u;
    run(3000);
    check(g_s.pawn[1].alive != 0u, "drink: the stranger lives");
    check(g_s.stranger_drinks > 0u, "drink: it drank");
    check(g_s.pawn[1].need[NEED_THIRST] > 400u, "drink: its thirst was met");
    check(vis_seen(g_w.vis, sp, TW_VIEWER_PAWN(1)), "drink: it knows the seep now");
    check(!vis_seen(g_w.vis, sp, TW_VIEWER_COLONY), "drink: the colony does not");
    (void)printf("    drink: thirst 400 -> %u after 3000 ticks, %u draughts\n",
                 (unsigned)g_s.pawn[1].need[NEED_THIRST], (unsigned)g_s.stranger_drinks);
}

/* 2. HUNGER: it rakes a cockle bed with its own hands and eats from them; a
 * bed the colony has marked it leaves alone. */
static void t_forages(void)
{
    int st     = tile(30, 30);
    int marked = tile(31, 30);
    int bed    = tile(34, 30);

    flat_world(tile(85, 6), st);
    add_seep(tile(30, 34));
    g_w.prop[marked] = (uint8_t)PROP_COCKLES;
    g_w.desig[marked] = DESIG_RAKE;
    g_w.prop[bed] = (uint8_t)PROP_COCKLES;
    g_s.pawn[1].need[NEED_HUNGER] = 400u;
    run(1500);
    check(g_w.prop[marked] == (uint8_t)PROP_COCKLES, "forage: the colony's marked bed is untouched");
    check(g_w.prop[bed] == (uint8_t)PROP_COCKLES_RAKED, "forage: it raked the free bed");
    check(g_s.stranger_meals > 0u, "forage: it ate");
    check(g_s.pawn[1].need[NEED_HUNGER] > 400u, "forage: its hunger was met");
    (void)printf("    forage: hunger 400 -> %u, %u mouthfuls, holding %u\n",
                 (unsigned)g_s.pawn[1].need[NEED_HUNGER], (unsigned)g_s.stranger_meals,
                 (unsigned)g_s.pawn[1].carry);
}

/* 2b. WATCHED, IT GOES ON LIVING. With the leader two tiles off -- in rally
 * reach, not close enough to speak to -- it still walks to the bed and eats:
 * a stranger that froze whenever he came near was only ever seen idle. Beside
 * him it stops and turns to him, unless it is dying. */
static void t_forages_watched(void)
{
    int st  = tile(30, 30);
    int bed = tile(34, 30);

    flat_world(tile(30, 28), st);
    add_seep(tile(30, 34));
    g_w.prop[bed] = (uint8_t)PROP_COCKLES;
    g_s.pawn[1].need[NEED_HUNGER] = 400u;
    run(1500);
    check(g_w.prop[bed] == (uint8_t)PROP_COCKLES_RAKED,
          "watched: with the leader two tiles off it still goes and rakes");
    check(g_s.stranger_meals > 0u, "watched: and eats");

    flat_world(tile(29, 30), st);
    add_seep(tile(30, 34));
    g_w.prop[bed] = (uint8_t)PROP_COCKLES;
    g_s.pawn[1].need[NEED_HUNGER] = 400u;
    run(1500);
    check(g_s.pawn[1].tile == (int32_t)st, "heed: with the leader beside it, it stays to talk");
    check(g_w.prop[bed] == (uint8_t)PROP_COCKLES, "heed: and leaves the bed for now");

    flat_world(tile(29, 30), st);
    add_seep(tile(30, 34));
    g_w.prop[bed] = (uint8_t)PROP_COCKLES;
    g_s.pawn[1].need[NEED_HUNGER] = (uint16_t)(SIM_NEED_CRIT - 50u);
    run(1500);
    check(g_s.stranger_meals > 0u, "heed: but a starving stranger goes and eats anyway");
}

/* 3. WARMTH on a cold site: it fells a tree, lights its OWN fire near where
 * it woke, and warms at it; the colony's loose fire is not it. Then the rally
 * hands the fire to a colony that has none, and what it holds goes to the
 * colony's store. */
static void t_fire_and_rally(void)
{
    int st   = tile(40, 40);
    int tree = tile(44, 40);

    flat_world(tile(85, 6), st);
    add_seep(tile(40, 44));
    g_w.site.temperature = 300u;   /* boreal enough that warmth drains */
    g_w.prop[tree] = (uint8_t)PROP_TREE;
    g_s.pawn[1].need[NEED_WARMTH] = 400u;
    run(2000);
    check(g_w.prop[tree] == (uint8_t)PROP_STUMP, "fire: it felled the tree");
    check(sim_stranger_fire(&g_s, 1) >= 0, "fire: its own fire burns");
    check(sim_fire_tile(&g_s) < 0, "fire: the colony's loose fire is not it");
    check(g_s.pawn[1].need[NEED_WARMTH] > 400u, "fire: it warmed");
    check(g_s.pawn[1].tile != sim_stranger_fire(&g_s, 1), "fire: beside its fire, not on it");
    (void)printf("    fire: warmth 400 -> %u, fire at %d,%d fuel %u\n",
                 (unsigned)g_s.pawn[1].need[NEED_WARMTH],
                 (int)(sim_stranger_fire(&g_s, 1) % WORLD_W),
                 (int)(sim_stranger_fire(&g_s, 1) / WORLD_W),
                 (unsigned)g_s.pawn[1].sfire_fuel);
    /* The fire survives a save: tile and fuel, and the hash with them. */
    {
        uint32_t h0   = sim_hash(&g_s, &g_w);
        int32_t  at   = g_s.pawn[1].sfire_tile;
        uint16_t fuel = g_s.pawn[1].sfire_fuel;

        check(save_write(&g_w, &g_s, "build/test_strangers.sav", 1u) == SAVE_OK, "save: written");
        g_s.pawn[1].sfire_fuel = 0u;
        g_s.pawn[1].sfire_tile = -1;
        check(save_read(&g_w, &g_s, "build/test_strangers.sav", NULL) == SAVE_OK, "save: read");
        conn_rebuild(&g_w);
        check((g_s.pawn[1].sfire_tile == at) && (g_s.pawn[1].sfire_fuel == fuel),
              "save: a stranger's fire comes back");
        check(sim_hash(&g_s, &g_w) == h0, "save: and the hash with it");
    }
    /* A stranger's fire lights the night like the colony's: its camp is
     * what the player sees of it in the dark. */
    {
        uint32_t t0   = g_s.tick;
        int32_t  at   = sim_stranger_fire(&g_s, 1);
        int32_t  far  = tile(10, 40);

        g_s.tick = (t0 - sim_day_tick(&g_s)) + SIM_SLEEP_TICK;   /* deep night */
        check(sim_dark_at(&g_s, &g_w, far) > 0u, "light: the night is dark away from it");
        check(sim_dark_at(&g_s, &g_w, at) < sim_dark_at(&g_s, &g_w, far),
              "light: its own fire lights the ground around it");
        g_s.tick = t0;
    }
    /* The rally, with the leader stood beside it. */
    {
        int32_t   fire_at     = sim_stranger_fire(&g_s, 1);
        ent_key_t stranger_key = ent_key_make(chron_run_ordinal(), g_s.pawn[1].id);
        ent_key_t leader_key   = ent_key_make(chron_run_ordinal(), g_s.pawn[0].id);
        chron_event_t tail[8];
        int           n;
        int           i;
        int           got = 0;

        g_s.pawn[1].carry      = 2u;
        g_s.pawn[1].carry_kind = (uint8_t)ITEM_COCKLES;
        g_s.pawn[0].tile = g_s.pawn[1].tile + 1;
        check(sim_rally(&g_s, &g_w, 1), "rally: the stranger joins");
        check(sim_fire_tile(&g_s) >= 0, "rally: its fire is the colony's now");
        check(sim_stranger_fire(&g_s, 1) < 0, "rally: and no longer its own");
        check(g_s.pawn[1].haul_state == (uint8_t)HAUL_TO_STOCK, "rally: what it holds goes to the store");
        check(g_s.pawn[1].need_act == (uint8_t)NEED_ACT_NONE, "rally: its own errand ends");

        /* EV_FIRE_LIT NAMES WHOEVER LIT IT:
         * the colony's fire came from the stranger's own, so the record must
         * say so and not fall back to crediting the leader, who never
         * touched it. */
        n = chron_tail(CHRON, tail, 8);
        for (i = 0; i < n; ++i) {
            if (tail[i].type != (uint8_t)EV_FIRE_LIT)  { continue; }
            if (tail[i].place != (uint16_t)fire_at)    { continue; }
            check(ent_key_eq(chron_key_for(tail[i].actor), stranger_key),
                  "rally: EV_FIRE_LIT credits the stranger who lit it");
            check(!ent_key_eq(chron_key_for(tail[i].actor), leader_key),
                  "rally: not the leader, who never lit this one");
            got = 1;
        }
        check(got != 0, "rally: the inherited fire wrote its own EV_FIRE_LIT");
    }
}

/* 3b. HEEDING THE LEADER PAUSES ITS WANDERING, NOT ITS FIRE: with the leader
 * stood beside it from the very first tick -- the
 * one condition that froze it solid before this fix -- it still fells its
 * tree, lights its own fire and warms at it. */
static void t_fire_watched(void)
{
    int st   = tile(50, 50);
    int tree = tile(54, 50);

    flat_world(st + 1, st);
    add_seep(tile(50, 54));
    g_w.site.temperature = 300u;   /* boreal enough that warmth drains */
    g_w.prop[tree] = (uint8_t)PROP_TREE;
    g_s.pawn[1].need[NEED_WARMTH] = 400u;
    run(2000);
    check(g_w.prop[tree] == (uint8_t)PROP_STUMP,
          "watched fire: with the leader beside it throughout, it still fells the tree");
    check(sim_stranger_fire(&g_s, 1) >= 0,
          "watched fire: and still lights its own fire");
    check(g_s.pawn[1].need[NEED_WARMTH] > 400u, "watched fire: and warms at it");
}

/* 3d. A STRANGER DRINKS BEFORE BED, on a colonist's rule: under SEEK, to a
 * seep it has seen, then to its sleep spot; one it hasn't seen is no water. */
static void stranger_bed_case(int seen, uint32_t day_tick, int early, uint16_t *hi, int *slept)
{
    int st = tile(30, 30);
    int sp = tile(30, 40);
    int i;

    flat_world(tile(85, 6), st);
    add_seep(sp);
    if (seen != 0) { vis_learn(g_w.vis, sp, 1, TW_ROUTE_DIRECT); }
    g_s.tick = (g_s.tick - sim_day_tick(&g_s)) + day_tick;
    g_s.pawn[1].need[NEED_THIRST] = 400u;
    if (early != 0) { g_s.pawn[1].need[NEED_REST] = (uint16_t)(SIM_REST_SEEK - 1u); }
    if (early < 0) {   /* already asleep where it stands as the block opens */
        g_s.pawn[1].need[NEED_REST] = 500u;
        g_s.pawn[1].need_act  = (uint8_t)NEED_ACT_SLEEP;
        g_s.pawn[1].need_tile = g_s.pawn[1].tile;
    }
    *hi = 0u;
    *slept = 0;
    for (i = 0; i < 2500; ++i) {
        run(1);
        if (g_s.pawn[1].need[NEED_THIRST] > *hi) { *hi = g_s.pawn[1].need[NEED_THIRST]; }
        if ((*hi >= (uint16_t)SIM_NEED_SATED) &&
            (sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP)) { *slept = 1; }
    }
}

static void t_drinks_before_bed(void)
{
    uint16_t hi;
    int      slept;

    stranger_bed_case(1, SIM_SLEEP_TICK, 0, &hi, &slept);
    (void)printf("    stranger bed: thirst 400 at the block, drank to %u\n", (unsigned)hi);
    check(hi >= (uint16_t)SIM_NEED_SATED, "STRANGER BED: under SEEK at the block, it drinks first");
    check(slept, "stranger bed: and then lies down");
    stranger_bed_case(1, SIM_SUNSET_TICK - 1500u, 1, &hi, &slept);
    check(hi >= (uint16_t)SIM_NEED_SATED, "STRANGER BED: an early night drinks first too");
    check(slept, "stranger bed: and lies down after");
    stranger_bed_case(1, SIM_SLEEP_TICK - 20u, -1, &hi, &slept);
    check(hi >= (uint16_t)SIM_NEED_SATED, "STRANGER BED: asleep as the block opens, it gets up and drinks");
    check(slept, "stranger bed: and lies back down");
    stranger_bed_case(0, SIM_SLEEP_TICK, 0, &hi, &slept);
    check((hi <= 400u) && (sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP),
          "STRANGER BED: water it has never seen is no water; it turns in thirsty");
}

/* 3e. A STRANGER'S DRINK AFTER DARK KEEPS ITS OWN FIRE'S REACH:
 * water it has seen, past SIM_NIGHT_REACH of the fire it keeps, is not walked
 * to at dusk; by day it is, and with no fire there is no reach to keep. */
static int stranger_dusk_drink(uint32_t day_tick, int fire)
{
    int st = tile(30, 30);
    int sp = tile(30 + SIM_NIGHT_REACH + 6, 30);
    int drank = 0;
    int i;

    flat_world(tile(85, 6), st);
    add_seep(sp);
    vis_learn(g_w.vis, sp, 1, TW_ROUTE_DIRECT);
    if (fire != 0) {
        g_s.pawn[1].sfire_tile = (int32_t)tile(30, 31);
        g_s.pawn[1].sfire_fuel = (uint16_t)(SIM_FIRE_LIGHT_WOOD * SIM_HEARTH_WOOD_TICKS);
    }
    g_s.tick = (g_s.tick - sim_day_tick(&g_s)) + day_tick;
    g_s.pawn[1].need[NEED_THIRST] = 400u;
    for (i = 0; i < 400; ++i) {
        run(1);
        if (g_s.pawn[1].need_act == (uint8_t)NEED_ACT_DRINK) { drank = 1; }
    }
    return drank;
}

static void t_stranger_night_drink(void)
{
    check(stranger_dusk_drink(SIM_SUNSET_TICK + 100u, 1) == 0,
          "STRANGER NIGHT DRINK: at dusk, water past its fire's reach is not walked to");
    check(stranger_dusk_drink(SIM_SUNSET_TICK - 2000u, 1) != 0,
          "stranger night drink: by day the same water is drunk at");
    check(stranger_dusk_drink(SIM_SUNSET_TICK + 100u, 0) != 0,
          "stranger night drink: with no fire there is no reach, and it drinks");
}

/* 3f. AND BEFORE DARK IT DRINKS FIRST, as a colonist does: under
 * SIM_THIRST_DUSK as sunset nears, with water past its fire's reach, thirst
 * goes before a lower hunger (eaten first, the drink would be asked after
 * sunset and refused). Over the line, the hunger goes first and the night
 * keeps the water. */
static int stranger_drinks_first(uint16_t thirst)
{
    int st   = tile(30, 30);
    int sp   = tile(30 + SIM_NIGHT_REACH + 6, 30);
    int pile = tile(30, 36);
    int i;

    flat_world(tile(85, 6), st);
    add_seep(sp);
    vis_learn(g_w.vis, sp, 1, TW_ROUTE_DIRECT);
    g_w.cockle[pile] = 5u;
    vis_learn(g_w.vis, pile, 1, TW_ROUTE_DIRECT);
    g_s.pawn[1].sfire_tile = (int32_t)tile(30, 31);
    g_s.pawn[1].sfire_fuel = (uint16_t)(SIM_FIRE_LIGHT_WOOD * SIM_HEARTH_WOOD_TICKS);
    g_s.tick = (g_s.tick - sim_day_tick(&g_s)) + SIM_SUNSET_TICK - 60u;
    g_s.pawn[1].need[NEED_HUNGER] = 300u;
    g_s.pawn[1].need[NEED_THIRST] = thirst;
    for (i = 0; i < 60; ++i) {
        run(1);
        if (g_s.pawn[1].need_act == (uint8_t)NEED_ACT_DRINK) { return 1; }
        if (g_s.pawn[1].need_act == (uint8_t)NEED_ACT_EAT)   { return 0; }
    }
    return -1;
}

static void t_stranger_dusk_drink(void)
{
    check(stranger_drinks_first((uint16_t)(SIM_THIRST_DUSK - 50u)) == 1,
          "STRANGER DUSK DRINK: under the line as sunset nears, it drinks before it eats");
    check(stranger_drinks_first((uint16_t)(SIM_THIRST_DUSK + 50u)) == 0,
          "stranger dusk drink: over the line, the hunger goes first");
}

/* 3c. THE PICTURE AND THE WORK RULE MUST AGREE:
 * `sim_dark_at` already lights the ground around a stranger's camp for the
 * player to see; `sim_night_work`'s AT-FIRE tier must count the same fire, or
 * gleaning beside a stranger's camp is drawn lit but ruled dark. */
static void t_fire_is_night_work_fire(void)
{
    int st = tile(60, 60);

    flat_world(tile(85, 6), st);
    g_s.pawn[1].sfire_tile = (int32_t)st;
    g_s.pawn[1].sfire_fuel = (uint16_t)(SIM_FIRE_LIGHT_WOOD * SIM_HEARTH_WOOD_TICKS);
    g_s.tick = (g_s.tick - sim_day_tick(&g_s)) + SIM_SLEEP_TICK;   /* deep night */
    check(sim_dark_at(&g_s, &g_w, (int32_t)st) <
          sim_dark_at(&g_s, &g_w, tile(70, 70)),
          "night-work fire: the picture already lights a stranger's camp");
    check(sim_night_work(&g_s, &g_w, (uint8_t)JOB_KIND_RAKE, (int32_t)st) ==
          NIGHT_WORK_FIRE,
          "night-work fire: and the work rule now agrees -- a stranger's lit "
          "fire counts as firelight too");
}

/* 4. IT CAN DIE, UNHEARD, AND THE BODY TELLS. No water anywhere: it searches,
 * dies of thirst, and when a colonist later comes within sight the body is
 * found and says what killed it. */
static void t_dies_and_is_found(void)
{
    int st = tile(30, 30);
    int dead_at;

    flat_world(tile(85, 6), st);
    {
        int d;

        /* A pen, so where it dies is known and nobody wanders into sight. */
        for (d = -4; d <= 4; ++d) {
            g_w.kind[tile(30 + d, 26)] = (uint8_t)K_WALL;
            g_w.kind[tile(30 + d, 34)] = (uint8_t)K_WALL;
            g_w.kind[tile(26, 30 + d)] = (uint8_t)K_WALL;
            g_w.kind[tile(34, 30 + d)] = (uint8_t)K_WALL;
        }
        conn_rebuild(&g_w);
    }
    g_s.pawn[1].need[NEED_THIRST] = 50u;
    run((int)SIM_THIRST_DEATH_TICKS + 800);
    check(g_s.pawn[1].alive == 0u, "death: with no water it dies");
    check(sim_pawn_death_need(&g_s, 1) == NEED_THIRST, "death: of thirst, read off the body");
    check(!sim_body_found(&g_s, 1), "death: nobody knows yet");
    dead_at = (int)g_s.pawn[1].tile;
    /* The finder is dealt a believing origin, so the find can wear it down:
     * origins are dealt from the seed, and nothing else here reads it now. */
    {
        int k;

        for (k = 0; (k < 64) && !sim_origin_believes(sim_pawn_origin(&g_w, 0)); ++k) {
            g_w.seed++;
        }
    }
    g_s.pawn[0].tile = tile(30, 24);
    run(2);
    check(sim_body_found(&g_s, 1), "death: a colonist in sight finds the body");
    check(vis_seen(g_w.vis, dead_at, TW_VIEWER_COLONY), "death: and the colony knows where");

    /* NAMED IN THE RECORD, NOT JUST A COUNTER:
     * who found the body, and where -- `sim->bodies_found` alone never said
     * either. */
    {
        chron_event_t tail[8];
        int           n = chron_tail(CHRON, tail, 8);
        int           i;
        int           got = 0;
        ent_key_t     finder_key   = ent_key_make(chron_run_ordinal(), g_s.pawn[0].id);
        ent_key_t     stranger_key = ent_key_make(chron_run_ordinal(), g_s.pawn[1].id);

        for (i = 0; i < n; ++i) {
            if (tail[i].type != (uint8_t)EV_STRANGER_FOUND_DEAD) { continue; }
            check(ent_key_eq(chron_key_for(tail[i].actor), finder_key),
                  "death: EV_STRANGER_FOUND_DEAD names the finder");
            check(ent_key_eq(chron_key_for(tail[i].target), stranger_key),
                  "death: and the stranger");
            check(tail[i].place == (uint16_t)dead_at, "death: and where the body lay");
            got = 1;
        }
        check(got != 0, "death: the find is in the chronicle, not just the counter");
    }
    /* FINDING THE DEAD WEARS A BELIEVER DOWN one step. */
    check(g_s.pawn[0].belief == (uint8_t)(SIM_BELIEF_FULL - SIM_BELIEF_STEP),
          "belief: a believer who finds the dead loses one step");
    check(g_s.pawn[1].belief == (uint8_t)SIM_BELIEF_FULL, "belief: the dead lose none");
    (void)printf("    belief: finder origin %d, belief %u after one body\n",
                 sim_pawn_origin(&g_w, 0), (unsigned)g_s.pawn[0].belief);
}

/* 5. FOUND ALIVE, RECORDED EVEN WHEN THE LEADER FINDS THEM HIMSELF: found_news
 * only calls out over the shout bus for someone ELSE'S find (he does not need
 * telling what he just saw), so the shout bus alone would miss this case. */
static void t_found_alive_chron(void)
{
    int st = tile(30, 30);
    int r;
    int lead;

    flat_world(tile(80, 80), st);   /* just to read the sight radius on this ground */
    r = world_sight_radius(&g_w, st);
    lead = tile(30, 30 - (r - 1));
    flat_world(lead, st);
    run(1);
    check(g_s.pawn[1].found != 0u, "found alive: the leader sees it at once");
    {
        chron_event_t tail[8];
        int           n = chron_tail(CHRON, tail, 8);
        int           i;
        int           got = 0;
        ent_key_t     leader_key   = ent_key_make(chron_run_ordinal(), g_s.pawn[0].id);
        ent_key_t     stranger_key = ent_key_make(chron_run_ordinal(), g_s.pawn[1].id);

        for (i = 0; i < n; ++i) {
            if (tail[i].type != (uint8_t)EV_STRANGER_FOUND_ALIVE) { continue; }
            check(ent_key_eq(chron_key_for(tail[i].actor), leader_key),
                  "found alive: names the finder");
            check(ent_key_eq(chron_key_for(tail[i].target), stranger_key),
                  "found alive: and the stranger");
            check(tail[i].place == (uint16_t)st, "found alive: and where");
            got = 1;
        }
        check(got != 0,
              "found alive: recorded even though the leader found it himself "
              "and no shout went out");
    }
}

/* ---- the three fixed worlds, nobody rallying ------------------------- */

#define PROBE_DAYS 5

static const char *const NEED_NAME[NEED_COUNT] = { "hunger", "cold", "exhaustion", "thirst" };

static void probe(uint32_t seed, int island, const char *chron_path, int *died, int *lived)
{
    int      home;
    int      p;
    uint32_t t;
    uint32_t died_at[SIM_MAX_PAWNS];
    uint32_t drank_at[SIM_MAX_PAWNS];
    uint16_t thirst0[SIM_MAX_PAWNS];

    arena_reset();
    check(world_init(&g_w, seed), "probe: world allocates");
    overworld_generate(&g_w.over, seed);
    home = (island >= 0) ? island : (int)overworld_drop(&g_w.over, seed);
    overworld_know_from(&g_w.over, (uint16_t)home, 0u);
    check(world_set_site(&g_w, &g_w.over.site[home],
                         &g_w.over.region[g_w.over.place[home].region]) == SITE_OK,
          "probe: the island is a site");
    check(conn_init() && path_init() && chron_init(), "probe: subsystems allocate");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_w);
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, chron_path), "probe: sim_init");
    sim_set_leader(&g_s, 0);
    (void)memset(died_at, 0, sizeof died_at);
    (void)memset(drank_at, 0, sizeof drank_at);
    for (p = 0; p < SIM_MAX_PAWNS; ++p) { thirst0[p] = g_s.pawn[p].need[NEED_THIRST]; }
    for (t = 0; t < (uint32_t)(PROBE_DAYS * SIM_DAY_TICKS); ++t) {
        sim_profile_t prof;

        (void)memset(&prof, 0, sizeof prof);
        sim_tick(&g_s, &g_w, &prof);
        drain();
        for (p = 1; p < g_s.pawn_n; ++p) {
            if ((g_s.pawn[p].alive == 0u) && (died_at[p] == 0u)) { died_at[p] = g_s.tick; }
            if ((drank_at[p] == 0u) && (g_s.pawn[p].need[NEED_THIRST] > thirst0[p])) {
                drank_at[p] = g_s.tick;
            }
            thirst0[p] = g_s.pawn[p].need[NEED_THIRST];
        }
    }
    (void)printf("    strangers: seed %u island %d temp %u, %d days unrallied:"
                 " drinks %u meals %u forages %u fells %u fires %u\n",
                 (unsigned)seed, home, (unsigned)g_w.site.temperature, PROBE_DAYS,
                 (unsigned)g_s.stranger_drinks, (unsigned)g_s.stranger_meals,
                 (unsigned)g_s.stranger_forages, (unsigned)g_s.stranger_fells,
                 (unsigned)g_s.stranger_fires);
    for (p = 1; p < g_s.pawn_n; ++p) {
        const pawn_t *pw = &g_s.pawn[p];

        if (pw->alive != 0u) {
            (*lived)++;
            (void)printf("    strangers:   pawn %d ALIVE at %d,%d  first drink %u  needs %u/%u/%u/%u"
                         "  fire %s\n", p, (int)(pw->tile % WORLD_W),
                         (int)(pw->tile / WORLD_W), (unsigned)drank_at[p],
                         (unsigned)pw->need[0] / 10u, (unsigned)pw->need[1] / 10u,
                         (unsigned)pw->need[2] / 10u, (unsigned)pw->need[3] / 10u,
                         (pw->sfire_fuel > 0u) ? "lit" : "none");
        } else {
            int k = sim_pawn_death_need(&g_s, p);

            (*died)++;
            (void)printf("    strangers:   pawn %d DIED at tick %u (day %u) of %s at %d,%d"
                         "  first drink %u\n",
                         p, (unsigned)died_at[p], (unsigned)(died_at[p] / SIM_DAY_TICKS),
                         (k >= 0) ? NEED_NAME[k] : "the sea",
                         (int)(pw->tile % WORLD_W), (int)(pw->tile / WORLD_W),
                         (unsigned)drank_at[p]);
        }
    }
}

/* ---- the band: seeds 1-20 must mostly kill their strangers -------- */

/* MOST STRANGERS LEFT HERE ARE MEANT TO DIE; a measurement found 90% of
 * home-island strangers surviving five unrallied days, the opposite.
 * `SIM_STRANGER_SEARCH_R` (sim.h) was turned down until seeds 1-20 landed in
 * this band -- see that constant's comment for the sweep. This band is the
 * regression gate: it is what stops a later, unrelated change (a faster path,
 * a wider sight radius, a kinder forage yield) from quietly making strangers
 * hard to kill again without anyone noticing. TUNE, in the sense that both
 * numbers are a design choice and not a law of the sim. */
#define BAND_SEEDS      20u  /* seeds 1-20: the sweep the sim.h comment measures */
#define BAND_MIN_PCT    30   /* Falsifier: passing under this means something is
                              * killing strangers outright, not through search,
                              * knowledge and foraging as intended. */
#define BAND_MAX_PCT    40   /* Falsifier: passing at or above this is the old ~90%
                              * again -- a live stranger should be the relief, not
                              * the rule. */
/* Bounded, not nproc()-shaped: a fixed number of children makes the sweep's
 * wall time predictable rather than a guess at the machine running it, and
 * `make check` budgets around two minutes for the whole gate. */
#define BAND_CONC        8u

/* The sweep itself is skipped under ASan/UBSan (main(), below) -- keeping
 * these unbuilt there too rather than merely uncalled, so an instrumented
 * build never carries dead fork/exec plumbing -Wunused would otherwise catch. */
#if !defined(__SANITIZE_ADDRESS__)

typedef struct {
    pid_t pid;
    int   rfd;
    int   used;
} band_slot_t;

/* One seed, run as a fresh child of this same binary (`test_strangers SEED`,
 * documented below main): a clean address space per world rather than
 * trusting this file's globals (g_w, g_s, the chronicle's own statics) to
 * reset cleanly twenty times over inside one process. */
static void band_spawn(uint32_t seed, const char *self, band_slot_t *slot)
{
    int  fds[2];
    char seedbuf[16];
    char *cargv[3];

    slot->used = 0;
    if (pipe(fds) != 0) { return; }
    (void)snprintf(seedbuf, sizeof seedbuf, "%u", seed);
    (void)fflush(NULL);   /* nothing buffered from this process re-appears in the child */
    slot->pid = fork();
    if (slot->pid < 0) {
        (void)close(fds[0]);
        (void)close(fds[1]);
        return;
    }
    if (slot->pid == 0) {
        (void)close(fds[0]);
        if (dup2(fds[1], STDOUT_FILENO) < 0) { _exit(127); }
        (void)close(fds[1]);
        cargv[0] = (char *)self;
        cargv[1] = seedbuf;
        cargv[2] = NULL;
        (void)execv(self, cargv);
        _exit(127);   /* exec failed */
    }
    (void)close(fds[1]);
    slot->rfd  = fds[0];
    slot->used = 1;
}

/* Reads one child dry, waits for it, and folds its "N of M died unrallied
 * within 5 days" line into the running totals. */
static void band_reap(band_slot_t *slot, int *died, int *lived, int *any_fail)
{
    char        buf[4096];
    size_t      len = 0;
    ssize_t     got;
    int         status = 0;
    int         d = 0;
    int         m = 0;
    const char *line;

    for (;;) {
        if (len >= sizeof buf - 1u) { break; }
        got = read(slot->rfd, buf + len, (sizeof buf) - 1u - len);
        if (got <= 0) { break; }
        len += (size_t)got;
    }
    buf[len] = '\0';
    (void)close(slot->rfd);
    (void)waitpid(slot->pid, &status, 0);
    if (!WIFEXITED(status) || (WEXITSTATUS(status) != 0)) { *any_fail = 1; }
    /* "died unrallied within" appears only on the one-line summary main()
     * prints last -- the per-world and per-pawn lines above it say
     * "unrallied:" and "DIED at tick", never this phrase. Back up from it to
     * the start of that line so the leading "strangers: " lines up. */
    line = strstr(buf, "died unrallied within");
    if (line != NULL) {
        while ((line > buf) && (line[-1] != '\n')) { line--; }
    }
    if ((line == NULL) ||
        (sscanf(line, " strangers: %d of %d died unrallied within", &d, &m) != 2)) {
        *any_fail = 1;
        return;
    }
    *died  += d;
    *lived += (m - d);
}

static void band_sweep(const char *self, int *died, int *lived, int *any_fail)
{
    band_slot_t slots[BAND_CONC];
    uint32_t    i;
    uint32_t    seed;

    for (i = 0u; i < BAND_CONC; ++i) { slots[i].used = 0; }
    *died = 0;
    *lived = 0;
    *any_fail = 0;
    for (seed = 1u; seed <= BAND_SEEDS; ++seed) {
        band_slot_t *slot = &slots[(seed - 1u) % BAND_CONC];

        if (slot->used) { band_reap(slot, died, lived, any_fail); }
        band_spawn(seed, self, slot);
        if (!slot->used) { *any_fail = 1; }
    }
    for (i = 0u; i < BAND_CONC; ++i) {
        if (slots[i].used) { band_reap(&slots[i], died, lived, any_fail); }
    }
}

#endif /* !defined(__SANITIZE_ADDRESS__) */

/* `test_strangers SEED` probes that seed's default island alone, one per
 * process for a clean world (how the seeds 1-20 figure in sim.h was taken,
 * and how the band sweep above spawns its twenty children):
 * for s in $(seq 20); do build/host/test_strangers $s; done */
int main(int argc, char **argv)
{
    int died = 0;
    int lived = 0;

    if (argc > 1) {
        char chron_path[64];
        uint32_t seed = (uint32_t)strtoul(argv[1], NULL, 10);

        /* A path per seed: concurrent siblings (band_spawn) must not share
         * one chronicle file to flush into. */
        (void)snprintf(chron_path, sizeof chron_path, "build/test_strangers_%u.chron", seed);
        probe(seed, -1, chron_path, &died, &lived);
        (void)printf("    strangers: %d of %d died unrallied within %d days\n",
                     died, died + lived, PROBE_DAYS);
        return (fails > 0) ? 1 : 0;
    }
    (void)printf("  test_strangers\n");
    t_drinks();
    t_forages();
    t_forages_watched();
    t_fire_and_rally();
    t_fire_watched();
    t_fire_is_night_work_fire();
    t_drinks_before_bed();
    t_stranger_night_drink();
    t_stranger_dusk_drink();
    t_dies_and_is_found();
    t_found_alive_chron();
    probe(7u, -1, CHRON, &died, &lived);
    probe(27u, -1, CHRON, &died, &lived);
    probe(7u, 0, CHRON, &died, &lived);
    (void)printf("    strangers: %d of %d died unrallied within %d days\n",
                 died, died + lived, PROBE_DAYS);
#if defined(__SANITIZE_ADDRESS__)
    /* The band below is a statistics gate, not a memory-safety one: `test`
     * (plain, twenty seeds forked) already runs it. Under ASan/UBSan each of
     * those five-day worlds costs 2-3x, and twenty of them serially would
     * make this one binary the long pole of `make check`'s ~2 minute budget
     *. Skipped here; the mechanisms above still run instrumented. */
    (void)printf("    band: skipped under ASan/UBSan (see the plain build)\n");
#else
    {
        int band_died  = 0;
        int band_lived = 0;
        int band_fail  = 0;
        int band_total;
        int band_pct;

        band_sweep(argv[0], &band_died, &band_lived, &band_fail);
        band_total = band_died + band_lived;
        band_pct   = (band_total > 0) ? ((band_lived * 100) / band_total) : -1;
        (void)printf("    band: %d of %d strangers survived five unrallied days"
                     " across seeds 1-%u (%d%%)\n",
                     band_lived, band_total, (unsigned)BAND_SEEDS, band_pct);
        check(band_fail == 0, "band: all twenty seeds probed cleanly");
        check(band_total > 0, "band: the sweep produced somebody to count");
        if (band_total > 0) {
            check((band_pct >= BAND_MIN_PCT) && (band_pct <= BAND_MAX_PCT),
                  "band: 30-40% of seeds 1-20 survive five unrallied days");
        }
    }
#endif
    if (fails > 0) {
        (void)printf("  test_strangers: %d failed\n", fails);
        return 1;
    }
    return 0;
}
