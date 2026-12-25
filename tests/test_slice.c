/* FIRST TIDE -- the slice's sim mechanics: scattered start, strangers and the
 * rally, chopping and mining into wood and stone, the camp's check, supply,
 * build and refuge, the run-ending leader death, the goal, and the events the
 * game hears. Most cases run on a FLAT world -- generated, then levelled to
 * one dry band above the spring high and cleared -- so a case's geometry is
 * the case's own and not a seed's. */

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

/* Events seen since the last reset, counted by kind, with the last of each. */
static uint32_t    g_seen[SEV_KIND_COUNT];
static sim_event_t g_last[SEV_KIND_COUNT];

static void seen_reset(void)
{
    sim_event_t e;

    while (sim_events_pop(&g_s.bus, &e)) { (void)0; }
    (void)memset(g_seen, 0, sizeof g_seen);
    (void)memset(g_last, 0, sizeof g_last);
}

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

/* HOLD EVERY NEED FULL WHILE A LONG CASE RUNS. Thirst empties in two
 * thirds of a day and kills a quarter of a day later, so any case that has to
 * last past the goal spring (15,000 ticks) is otherwise a case about whether
 * the colony found water. Opt-in, and only the cases whose subject is the TIDE
 * turn it on; the needs have their own file. */
static int g_hold_needs;

static void hold_needs(void)
{
    int i;
    int k;

    if (g_hold_needs == 0) { return; }
    for (i = 0; i < g_s.pawn_n; ++i) {
        for (k = 0; k < NEED_COUNT; ++k) {
            g_s.pawn[i].need[k] = (uint16_t)SIM_NEED_MAX;
        }
    }
}

static void run(int ticks)
{
    sim_profile_t prof;
    int           t;

    (void)memset(&prof, 0, sizeof prof);
    for (t = 0; t < ticks; ++t) {
        hold_needs();
        sim_tick(&g_s, &g_w, &prof);
        drain();
    }
}

#define FLAT_BAND 10u   /* above the site's spring high (8): never wet */

static int tile(int col, int row) { return world_idx(col, row); }

static int cheb(int a, int b)
{
    int dc = abs((a % WORLD_W) - (b % WORLD_W));
    int dr = abs((a / WORLD_W) - (b / WORLD_W));

    return (dc > dr) ? dc : dr;
}

/* A levelled world with pawns on `at[0..n)` (at[0] becomes pawn 0). */
static void flat_world(const int *at, int n)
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

        g_w.kind[i]  = (uint8_t)(margin ? K_SEA : K_FLOOR);
        g_w.desig[i] = DESIG_NONE;
        g_w.ore[i]   = 0u;
        g_w.wood[i]  = 0u;
        g_w.prop[i]  = (uint8_t)PROP_NONE;
        g_w.wet[i]   = 0u;
        world_set_band(&g_w, i, FLAT_BAND);
    }
    g_w.spawn_n = 0u;
    {

        vis_clear(g_w.vis);   /* worldgen revealed ITS leader's spawn */
    }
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
    /* sim_init takes K_PAWN tiles in index order when there is no spawn list;
     * the cases below list their pawns in index order so at[i] is pawn i. */
    seen_reset();
}

/* ---- 1. the scattered start --------------------------------------------- */

static void t_scatter(uint32_t seed)
{
    int  p;
    int  q;
    int  minsep = 1 << 20;
    char buf[160];

    arena_reset();
    check(world_init(&g_w, seed), "scatter: world allocates");
    check(conn_init() && path_init() && chron_init(), "scatter: subsystems");
    worldgen_build(&g_w);
    conn_rebuild(&g_w);
    (void)sim_init(&g_s, &g_w, NULL);

    /* THREE WAKE, THE LEADER AMONG THEM. It was seven, and the
     * count is `SIM_COLONY_PAWNS` rather than a literal so this assertion
     * follows the colony instead of pinning it. */
    (void)snprintf(buf, sizeof buf, "scatter %u: the colony of %d wakes",
                   (unsigned)seed, SIM_COLONY_PAWNS);
    check(g_s.pawn_n == SIM_COLONY_PAWNS, buf);
    check(g_s.pawn[0].joined == 1u, "scatter: pawn 0, the leader-to-be, is joined");
    for (p = 0; p < g_s.pawn_n; ++p) {
        int t = (int)g_s.pawn[p].tile;

        (void)snprintf(buf, sizeof buf, "scatter %u: pawn %d wakes above the spring high",
                       (unsigned)seed, p);
        check(world_band(&g_w, t) > (uint16_t)g_w.site.tide_bands, buf);
        (void)snprintf(buf, sizeof buf, "scatter %u: pawn %d is reachable from the leader",
                       (unsigned)seed, p);
        check(conn_reachable((int)g_s.pawn[0].tile, t), buf);
        check(g_s.pawn[p].wake_tile == (int32_t)t, "scatter: wake tile recorded");
        if (p > 0) {
            check(g_s.pawn[p].joined == 0u, "scatter: the others wake as strangers");
            (void)snprintf(buf, sizeof buf, "scatter %u: stranger %d starts unseen",
                           (unsigned)seed, p);
            check(!vis_seen(g_w.vis, t, TW_VIEWER_COLONY), buf);
        }
        for (q = 0; q < p; ++q) {
            int d = cheb(t, (int)g_s.pawn[q].tile);

            if (d < minsep) { minsep = d; }
        }
    }
    check(vis_seen(g_w.vis, (int)g_s.pawn[0].tile, TW_VIEWER_COLONY),
          "scatter: the leader's own ground is seen");
    /* The placer's first two tiers keep 16, then 8, tiles apart. */
    (void)snprintf(buf, sizeof buf, "scatter %u: every two wake spots >= 8 apart (min %d)",
                   (unsigned)seed, minsep);
    check(minsep >= 8, buf);
    (void)printf("    scatter seed %u: min separation %d tiles\n", (unsigned)seed, minsep);
}

/* ---- 2. strangers: no work, no bell, but they flee water ------------------ */

static void t_stranger(void)
{
    int at[2];
    int vein;
    int stranger_home;
    int c;
    int r;

    at[0] = tile(8, 8);   /* beyond a stranger's call */
    at[1] = tile(40, 40);
    flat_world(at, 2);
    sim_set_leader(&g_s, 0);
    stranger_home = at[1];
    vein = tile(42, 40);
    g_w.kind[vein] = (uint8_t)K_VEIN;
    conn_rebuild(&g_w);
    check(sim_designate(&g_s, &g_w, vein, DESIG_DIG) == 1, "stranger: clay bed designated");
    /* A marked refuge far off, and the bell rung. */
    for (r = 20; r <= 22; ++r) {
        for (c = 70; c <= 72; ++c) {
            (void)sim_designate(&g_s, &g_w, tile(c, r), DESIG_REFUGE);
        }
    }
    g_w.recall = 1u;
    run(600);
    check(g_s.pawn[1].job < 0, "stranger: never given a job");
    check(g_w.kind[vein] == (uint8_t)K_VEIN, "stranger: the vein beside it is untouched");
    check(cheb((int)g_s.pawn[1].tile, stranger_home) <= SIM_STRANGER_MILL_R,
          "stranger: stays near where it woke (ignores the bell)");
    check(!vis_seen(g_w.vis, stranger_home, TW_VIEWER_COLONY) &&
              !vis_seen(g_w.vis, (int)g_s.pawn[1].tile, TW_VIEWER_COLONY),
          "stranger: its eyes do not lift the colony's fog");

    /* THE INSTINCT: a low shelf around it, water rising at its feet. */
    g_s.pawn[1].tile = (int32_t)tile(30, 30);
    g_s.pawn[1].path.len = 0;
    for (c = 29; c <= 35; ++c) {
        for (r = 29; r <= 31; ++r) {
            int t3 = tile(c, r);

            g_w.kind[t3] = (uint8_t)((r == 30) ? K_FLOOR : K_WALL);
            world_set_band(&g_w, t3, (c >= 34) ? FLAT_BAND : 6u);
        }
    }
    g_w.kind[tile(29, 30)] = (uint8_t)K_WALL;
    g_w.kind[tile(35, 30)] = (uint8_t)K_WALL;
    conn_rebuild(&g_w);
    g_w.recall = 0u;
    g_w.tide.cycle = 0u;
    g_w.tide.phase = 2329u;
    g_w.tide.waterline = 6u;
    g_w.tide.sweeping = 0u;
    run(1);
    seen_reset();
    g_w.tide.phase = 2718u;
    g_w.tide.waterline = 7u;
    for (c = 30; c <= 33; ++c) { g_w.wet[tile(c, 30)] = 1u; }
    run(1);
    check(g_s.pawn[1].fleeing == 1u, "stranger: rising water at its feet sends it running");
    check(g_seen[SEV_WATER_AT_FEET] >= 1u, "event: WATER_AT_FEET while the tide rises");
    check(g_last[SEV_WATER_AT_FEET].pawn == 1, "event: WATER_AT_FEET names the pawn");
    run(80);
    check(g_s.pawn[1].alive == 1u, "stranger: lives");
    check(world_band(&g_w, (int)g_s.pawn[1].tile) >= FLAT_BAND,
          "stranger: reached dry ground");
}

/* A stranger goes on with its own life while the leader is about, or the
 * player only ever comes across one standing idle, and stops only once he is
 * close enough to speak to. Returns how many times pawn 1 changed tile. */
static int moves_over(int ticks)
{
    int     n = 0;
    int     t;
    int32_t last = g_s.pawn[1].tile;

    for (t = 0; t < ticks; ++t) {
        g_s.pawn[0].need[NEED_THIRST] = (uint16_t)SIM_NEED_MAX;   /* or he goes to drink */
        g_s.pawn[0].need[NEED_HUNGER] = (uint16_t)SIM_NEED_MAX;
        run(1);
        if (g_s.pawn[1].tile != last) { n++; last = g_s.pawn[1].tile; }
    }
    return n;
}

static void t_stranger_still(void)
{
    int at[2];

    at[0] = tile(10, 10);
    at[1] = tile(40, 40);
    flat_world(at, 2);
    sim_set_leader(&g_s, 0);
    check(moves_over(2400) > 0, "unstopped: a stranger mills while the leader is away");
    g_s.pawn[0].tile = (int32_t)((int)g_s.pawn[1].tile + 3);
    g_s.pawn[0].path.len = 0;
    check(moves_over(2400) > 0, "unstopped: and goes on milling with the leader 3 tiles off");
    g_s.pawn[0].tile = (int32_t)((int)g_s.pawn[1].tile + SIM_STRANGER_HEED_R + 1);
    g_s.pawn[0].path.len = 0;
    check(moves_over(2400) > 0, "unstopped: and with him just too far to speak to");
    g_s.pawn[0].tile = (int32_t)((int)g_s.pawn[1].tile + SIM_STRANGER_HEED_R);
    g_s.pawn[0].path.len = 0;
    check(moves_over(2400) == 0, "unstopped: but turns to him once he is close enough to speak to");
    g_s.pawn[0].tile = (int32_t)tile(10, 10);
    g_s.pawn[0].path.len = 0;
    check(moves_over(2400) > 0, "unstopped: and goes back to its day when he leaves");
}

/* A stranger that milled somewhere and stopped must be drawn where it
 * stands. move_wait freezes when a path ends, and the renderer once slid by
 * it, so every idle stranger was drawn a tile back along its last step --
 * in front of the leader while really a tile further on, so pressing A on
 * them did nothing. slide_left is the drawing hint. */
static void t_idle_slide(void)
{
    int at[2];
    int t;
    int moved = 0;
    int frozen = 0;
    int bad = 0;
    int still = 0;
    int32_t was;

    at[0] = tile(10, 10);
    at[1] = tile(40, 40);
    flat_world(at, 2);
    sim_set_leader(&g_s, 0);
    was = g_s.pawn[1].tile;
    for (t = 0; t < 3000; ++t) {
        run(1);
        if (g_s.pawn[1].tile != was) { moved++; still = 0; was = g_s.pawn[1].tile; }
        else                         { still++; }
        if ((still > (int)g_s.pawn[1].move_span) && (g_s.pawn[1].path.len == 0)) {
            if (g_s.pawn[1].move_wait != 0u) { frozen++; }
            if (g_s.pawn[1].slide_left != 0u) { bad++; }
        }
    }
    check(moved > 0, "idle slide: the stranger milled");
    check(frozen > 0, "idle slide: move_wait froze after a walk (the case under test)");
    check(bad == 0, "idle slide: an idle stranger has no slide left, so it is drawn on its tile");
}

/* ---- 3. the rally ------------------------------------------------------- */

static void t_rally(void)
{
    int at[2];
    int past;

    at[0] = tile(10, 10);
    at[1] = tile(15, 10);
    flat_world(at, 2);
    check(!sim_can_rally(&g_s, 1), "rally: no leader, no rally");
    sim_set_leader(&g_s, 0);
    check(!sim_can_rally(&g_s, 1), "rally: five tiles is too far");
    check(!sim_rally(&g_s, &g_w, 1), "rally: refused from afar");
    g_s.pawn[1].tile = (int32_t)tile(10, 13);
    check(!sim_can_rally(&g_s, 1), "rally: three tiles is too far");
    g_s.pawn[1].tile = (int32_t)tile(10, 12);   /* two below: drawn touching */
    check(sim_can_rally(&g_s, 1), "rally: two tiles below he can be rallied");
    g_s.pawn[1].tile = (int32_t)tile(11, 11);   /* diagonal neighbour */
    g_s.pawn[1].path.len = 0;
    check(sim_pawn_at(&g_s, tile(11, 11)) == 1, "rally: sim_pawn_at finds him");
    check(sim_can_rally(&g_s, 1), "rally: within one tile he can be rallied");
    check(!sim_can_rally(&g_s, 0), "rally: the leader cannot rally himself");
    /* THE PROBE TILE IS DERIVED FROM THE SIGHT RADIUS RATHER THAN
     * WRITTEN DOWN, and that is what the per-colonist change forced. It used
     * to be a literal that worked because NOTHING was visible before the first
     * tick; `sim_init` now gives every colonist its own view of where it woke,
     * so the leader standing one tile away already sees a good deal. Taken at
     * the stranger's corner, `past` is exactly on the edge of HIS sight and
     * one tile outside the leader's -- the relationship the assertion always
     * meant, now stated instead of assumed. */
    past = tile(11 + world_sight_radius(&g_w, tile(11, 11)),
                11 + world_sight_radius(&g_w, tile(11, 11)));
    check(!vis_seen(g_w.vis, past, TW_VIEWER_COLONY),
          "rally: before, the ground past him is not the colony's");
    check(sim_rally(&g_s, &g_w, 1), "rally: accepted");
    drain();
    check(g_s.pawn[1].joined == 1u, "rally: he has joined");
    check(g_seen[SEV_RALLIED] == 1u, "event: RALLIED pushed once");
    check(g_last[SEV_RALLIED].pawn == 1, "event: RALLIED names the newcomer");
    check(!sim_can_rally(&g_s, 1), "rally: a joined colonist is not rallied twice");
    check(vis_seen(g_w.vis, past, TW_VIEWER_COLONY),
          "rally: what he sees is the colony's now");
}

/* ---- 4. chop -> wood -> stockpile, by the leader and by a colonist -------- */

static void t_chop(void)
{
    int at[2];
    int tree;
    int tree2;
    int t;
    int saw_wood_carry = 0;

    at[0] = tile(20, 20);
    at[1] = tile(22, 22);
    flat_world(at, 2);
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    tree = tile(21, 20);
    tree2 = tile(26, 22);
    g_w.prop[tree] = (uint8_t)PROP_TREE;
    g_w.prop[tree2] = (uint8_t)PROP_TREE;
    (void)sim_designate(&g_s, &g_w, tile(20, 26), DESIG_STOCK);
    (void)sim_designate(&g_s, &g_w, tile(21, 26), DESIG_STOCK);

    check(sim_player_job_kind(&g_s, &g_w, tree) == JOB_KIND_CHOP,
          "chop: a tree offers CHOP");
    check(sim_player_job(&g_s, &g_w, tree) == PLAYER_JOB_OK, "chop: the leader takes it");
    {
        int pct = -1;
        int seen_mid = 0;
        int last = 0;
        int rising = 1;

        for (t = 0; (t < (int)(SIM_CHOP_WORK * SIM_CHOP_BLOW_EVERY) + 200) &&
                    (g_w.prop[tree] == (uint8_t)PROP_TREE); ++t) {
            run(1);
            if (sim_leader_work(&g_s, &g_w, &pct) == JOB_KIND_CHOP) {
                if ((pct > 0) && (pct < 100)) { seen_mid = 1; }
                if (pct < last) { rising = 0; }
                last = pct;
            }
        }
        check(seen_mid && rising, "chop: his progress shows, and only rises");
        check(sim_leader_work(&g_s, &g_w, &pct) < 0, "chop: no progress once it's down");
    }
    check(g_w.prop[tree] == (uint8_t)PROP_STUMP, "chop: the tree became a stump");
    check(g_s.first_wood == 1u, "chop: the colony's first wood");
    check(g_seen[SEV_FIRST_WOOD] == 1u, "event: FIRST_WOOD");
    check(g_seen[SEV_WORK_HIT] >= 1u, "event: WORK_HIT while chopping");
    check(g_last[SEV_WORK_HIT].other == (int16_t)JOB_KIND_CHOP,
          "event: WORK_HIT carries the job kind");
    /* Nobody hauls for the leader, so his own yield goes into his hands
     * rather than onto the floor for a colonist to fetch. */
    check(sim_pawn_carry_kind(&g_s, 0) == (uint8_t)ITEM_WOOD,
          "chop: the wood he felled is in his own hands");
    check(g_s.pawn[0].carry == (uint8_t)SIM_CHOP_YIELD, "chop: all three of it");
    check(g_w.wood[g_s.pawn[0].tile] == 0u, "chop: and none left at his feet");
    check(g_s.pawn[0].job < 0, "chop: his work is done");

    check(sim_designate(&g_s, &g_w, tree2, DESIG_CHOP) == 1, "chop: designate a tree");
    check(sim_designate(&g_s, &g_w, tile(30, 30), DESIG_CHOP) == 0,
          "chop: bare ground cannot be designated for chopping");
    for (t = 0; t < 1500; ++t) {
        run(1);
        if (sim_pawn_carry_kind(&g_s, 1) == (uint8_t)ITEM_WOOD) { saw_wood_carry = 1; }
    }
    check(g_w.prop[tree2] == (uint8_t)PROP_STUMP, "chop: the colonist felled the other");
    check(saw_wood_carry, "haul: the carried kind reads WOOD");
    check(sim_colony_stock(&g_s, &g_w, ITEM_WOOD) == SIM_CHOP_YIELD,
          "haul: the colonist's wood reached the stockpile");
    check(g_s.pawn[0].carry == (uint8_t)SIM_CHOP_YIELD,
          "haul: and the leader's armful is still his -- no hauler comes for "
          "what is in his hands");
    check(sim_colony_stock(&g_s, &g_w, ITEM_STONE) == 0u, "haul: and no stone");
}

/* ---- 5. dig -> clay ------------------------------------------------------ */

static void t_mine(void)
{
    int at[2];
    int k;
    int saw_clay_carry = 0;
    int t;

    at[0] = tile(20, 20);
    at[1] = tile(22, 22);
    flat_world(at, 2);
    sim_join_all(&g_s);
    for (k = 0; k < 6; ++k) {
        int v = tile(30 + k, 20);

        g_w.kind[v] = (uint8_t)K_VEIN;
    }
    conn_rebuild(&g_w);
    check(sim_designate(&g_s, &g_w, tile(30, 20), DESIG_MINE) == 0,
          "dig: a clay bed is not QUARRY work");
    for (k = 0; k < 6; ++k) {
        check(sim_designate(&g_s, &g_w, tile(30 + k, 20), DESIG_DIG) == 1,
              "dig: clay bed designated");
    }
    (void)sim_designate(&g_s, &g_w, tile(25, 25), DESIG_STOCK);
    (void)sim_designate(&g_s, &g_w, tile(26, 25), DESIG_STOCK);
    for (t = 0; t < 3000; ++t) {
        run(1);
        if ((sim_pawn_carry_kind(&g_s, 0) == (uint8_t)ITEM_CLAY) ||
            (sim_pawn_carry_kind(&g_s, 1) == (uint8_t)ITEM_CLAY)) {
            saw_clay_carry = 1;
        }
    }
    check(g_s.mined > 0u, "dig: clay was dug");
    check(g_s.first_clay == 1u, "dig: the colony's first clay");
    check(g_seen[SEV_FIRST_CLAY] == 1u, "event: FIRST_CLAY");
    check(saw_clay_carry, "haul: the carried kind reads CLAY");
    check(sim_colony_stock(&g_s, &g_w, ITEM_CLAY) == g_s.mined,
          "haul: every clay reached the stockpile");
    check(sim_colony_stock(&g_s, &g_w, ITEM_STONE) == 0u, "haul: and no stone");
    check((g_w.kind[tile(30, 20)] == (uint8_t)K_FLOOR) &&
              (g_w.prop[tile(30, 20)] == (uint8_t)PROP_PIT),
          "dig: a dug bed is a pit");
}

/* ---- 5b. clay in the flats, reeds by the creeks, no stone down there ------ */

/* Every clay bed worldgen places lies in the bands every tide uncovers and a
 * neap high covers, reeds grow in the springs-only marsh, rock is high, and a
 * typical seed has plenty of both. */
static void t_veins_low(uint32_t seed)
{
    static uint8_t wet[WORLD_CELLS];
    int  i;
    int  veins = 0;
    int  outside = 0;
    int  reeds = 0;
    int  reeds_out = 0;
    int  low_rock = 0;
    char buf[128];

    arena_reset();
    check(world_init(&g_w, seed), "clay: world allocates");
    check(conn_init() && path_init() && chron_init(), "clay: subsystems");
    worldgen_build(&g_w);
    tide_water_reaches(&g_w, g_w.site.neap_high_band, wet);
    for (i = 0; i < WORLD_CELLS; ++i) {
        uint16_t b = world_band(&g_w, i);

        if (g_w.kind[i] == (uint8_t)K_VEIN) {
            veins++;
            if ((b < (uint16_t)g_w.site.neap_floor_band) ||
                (b >= (uint16_t)g_w.site.neap_high_band) ||
                (wet[i] == 0u)) {
                outside++;
            }
        }
        if (g_w.prop[i] == (uint8_t)PROP_REEDS) {
            reeds++;
            if ((b < (uint16_t)g_w.site.neap_high_band) ||
                (b >= (uint16_t)g_w.site.tide_bands)) {
                reeds_out++;
            }
        }
        if ((g_w.kind[i] == (uint8_t)K_WALL) && (b < (uint16_t)g_w.site.tide_bands)) {
            low_rock++;
        }
    }
    (void)snprintf(buf, sizeof buf,
                   "clay %u: %d beds (%d outside bands 3-5), %d reeds (%d outside 6-7), %d low rock",
                   (unsigned)seed, veins, outside, reeds, reeds_out, low_rock);
    check((outside == 0) && (reeds_out == 0) && (low_rock == 0), buf);
    check((veins >= 30) && (reeds >= 30), buf);
    (void)printf("    %s\n", buf);
}

/* Three colonists and a stockpile; `n` tiles of `kind` marked in a row at
 * `band`. Returns what was dug or quarried after `ticks`. */
static uint32_t stone_after(uint8_t kind, uint16_t band, int n, int ticks)
{
    int at[3];
    int k;

    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    at[2] = tile(24, 20);
    flat_world(at, 3);
    sim_join_all(&g_s);
    for (k = 0; k < n; ++k) {
        int v = tile(20 + k, 24);

        g_w.kind[v] = kind;
        world_set_band(&g_w, v, band);   /* a pit in dry ground: never wet */
    }
    conn_rebuild(&g_w);
    for (k = 0; k < n; ++k) {
        (void)sim_designate(&g_s, &g_w, tile(20 + k, 24),
                            (kind == (uint8_t)K_VEIN) ? DESIG_DIG : DESIG_MINE);
    }
    for (k = 0; k < 6; ++k) {
        (void)sim_designate(&g_s, &g_w, tile(20 + k, 18), DESIG_STOCK);
    }
    run(ticks);
    return g_s.mined;
}

static void t_stone_ground(void)
{
    uint32_t low;
    uint32_t high;

    /* Work is slow and shown (1x is 20 ticks a second): a stone from rock
     * in 30 to 45 s, a clay bed's 3 in about the same, a tree in 20 to 30 s,
     * reeds in 10 to 20 s. */
    check((SIM_ROCK_WORK * SIM_ROCK_BLOW_EVERY >= 600u) &&
          (SIM_ROCK_WORK * SIM_ROCK_BLOW_EVERY <= 900u), "tuning: rock is 30-45 s a stone");
    check(((unsigned)SIM_MINE_WORK * SIM_VEIN_BLOW_EVERY >= 600u) &&
          ((unsigned)SIM_MINE_WORK * SIM_VEIN_BLOW_EVERY <= 900u), "tuning: a clay bed is 30-45 s");
    check((SIM_CUT_WORK * SIM_CUT_BLOW_EVERY >= 200u) &&
          (SIM_CUT_WORK * SIM_CUT_BLOW_EVERY <= 400u), "tuning: reeds are 10-20 s");
    check((SIM_CHOP_WORK * SIM_CHOP_BLOW_EVERY >= 400u) &&
          (SIM_CHOP_WORK * SIM_CHOP_BLOW_EVERY <= 600u), "tuning: a tree is 20-30 s");
    check(stone_after((uint8_t)K_VEIN, 4u, 1,
                      (int)((unsigned)SIM_MINE_WORK * SIM_VEIN_BLOW_EVERY) + 400) == SIM_DIG_CLAY,
          "clay: a clay bed yields 3");
    check(stone_after((uint8_t)K_WALL, FLAT_BAND, 1,
                      (int)(SIM_ROCK_WORK * SIM_ROCK_BLOW_EVERY) + 200) == SIM_ROCK_STONE,
          "stone: rock on high ground yields 1");
    check(stone_after((uint8_t)K_WALL, FLAT_BAND, 1,
                      (int)(SIM_ROCK_WORK * SIM_ROCK_BLOW_EVERY) - 10) == 0u,
          "stone: rock takes SIM_ROCK_WORK blows, SIM_ROCK_BLOW_EVERY ticks apart");
    /* A clay bed under water waits for the ebb: nobody digs it, the leader
     * is told why, and it is dug once the water is off it. */
    {
        int at[2];
        int vein = tile(21, 24);
        int t;

        at[0] = tile(20, 20);
        at[1] = tile(22, 20);
        flat_world(at, 2);
        sim_set_leader(&g_s, 0);
        sim_join_all(&g_s);
        g_w.kind[vein] = (uint8_t)K_VEIN;
        world_set_band(&g_w, vein, 0u);
        g_w.wet[vein] = 1u;
        conn_rebuild(&g_w);
        g_s.pawn[0].tile = (int32_t)tile(21, 23);
        g_s.pawn[0].path.len = 0;
        check(sim_player_job(&g_s, &g_w, vein) == PLAYER_JOB_UNDER_WATER,
              "clay: the leader is told the bed is under water");
        check(sim_designate(&g_s, &g_w, vein, DESIG_DIG) == 1, "clay: a drowned bed can be marked");
        run(300);
        check((g_w.kind[vein] == (uint8_t)K_VEIN) && (g_s.mined == 0u),
              "clay: nobody digs a bed under water");
        g_w.wet[vein] = 0u;   /* the ebb: the tide's next sweep reopens the job */
        for (t = 0; (t < 1500) && (g_w.kind[vein] == (uint8_t)K_VEIN); ++t) { run(1); }
        check(g_s.mined == SIM_DIG_CLAY, "clay: dug once the water is off it");
    }
    /* The flats are worth the trip by yield, and rock is slow but no trap:
     * fifteen clay beds against fifteen rock, three colonists, the same time. */
    low  = stone_after((uint8_t)K_VEIN, 4u, 15, 2400);
    high = stone_after((uint8_t)K_WALL, FLAT_BAND, 15, 2400);
    (void)printf("    dug: flats clay %u, high ground stone %u, in 2400 ticks\n",
                 (unsigned)low, (unsigned)high);
    check(low >= 2u * high, "clay: the flats give at least twice what rock does");
    check(high >= 3u, "stone: rock still gives stone at a steady rate");
}

/* ---- 5c. the camp says what it is waiting for --------------------------- */

static uint32_t g_need[ITEM_KINDS];

static void need_run(int ticks)
{
    sim_profile_t prof;
    sim_event_t   e;
    int           t;

    (void)memset(&prof, 0, sizeof prof);
    (void)memset(g_need, 0, sizeof g_need);
    for (t = 0; t < ticks; ++t) {
        sim_tick(&g_s, &g_w, &prof);
        while (sim_events_pop(&g_s.bus, &e)) {
            if ((e.kind == (uint8_t)SEV_NEED_MATERIAL) && (e.other > 0) &&
                (e.other < ITEM_KINDS)) {
                g_need[e.other]++;
                check((e.pawn >= 0) && (g_s.pawn[e.pawn].joined != 0u),
                      "need: a joined colonist says it");
            }
        }
    }
}

static void t_need_material(void)
{
    int at[3];
    int tree = tile(30, 30);
    int vein = tile(34, 30);
    int reed = tile(38, 30);
    int k;

    check(SIM_CHOP_YIELD == 3u, "tuning: a tree gives 3 wood");
    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    at[2] = tile(24, 20);
    flat_world(at, 3);
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    need_run((int)SIM_NEED_TELL_EVERY * 2);
    check((g_need[ITEM_WOOD] == 0u) && (g_need[ITEM_STONE] == 0u) &&
              (g_need[ITEM_CLAY] == 0u) && (g_need[ITEM_REED] == 0u),
          "need: silent while there is no camp");
    check(sim_place_camp(&g_s, &g_w, tile(40, 40)), "need: camp placed");
    need_run((int)SIM_NEED_TELL_EVERY);
    for (k = ITEM_NONE + 1; k < ITEM_KINDS; ++k) {
        if (ITEM_IS_FOOD(k)) { continue; }   /* food is eaten, not built with */
        check(g_need[k] == 1u,
              "need: nothing marked, nothing stocked -- every material is called for, once a check");
    }
    /* Open ground: each mark is taken and still being worked when the call
     * is checked (a tree is 480 ticks, a bed 704, reeds 320). */
    g_w.prop[tree] = (uint8_t)PROP_TREE;
    check(sim_designate(&g_s, &g_w, tree, DESIG_CHOP) == 1, "need: a tree marked");
    need_run((int)SIM_NEED_TELL_EVERY);
    check((g_need[ITEM_WOOD] == 0u) && (g_need[ITEM_STONE] == 1u),
          "need: a marked tree quiets the call for wood, not for stone");
    g_w.kind[vein] = (uint8_t)K_VEIN;
    world_set_band(&g_w, vein, 4u);
    g_w.prop[reed] = (uint8_t)PROP_REEDS;
    conn_rebuild(&g_w);
    check(sim_designate(&g_s, &g_w, vein, DESIG_DIG) == 1, "need: a clay bed marked");
    check(sim_designate(&g_s, &g_w, reed, DESIG_CUT) == 1, "need: reeds marked");
    need_run((int)SIM_NEED_TELL_EVERY);
    check((g_need[ITEM_CLAY] == 0u) && (g_need[ITEM_REED] == 0u) && (g_need[ITEM_STONE] == 1u),
          "need: marked clay and reeds quiet their calls");
    /* Stone comes from rock now: a marked rock quiets the call. */
    g_w.kind[tile(36, 34)] = (uint8_t)K_WALL;
    conn_rebuild(&g_w);
    check(sim_designate(&g_s, &g_w, tile(36, 34), DESIG_MINE) == 1, "need: a rock marked");
    need_run((int)SIM_NEED_TELL_EVERY);
    check(g_need[ITEM_STONE] == 0u, "need: a marked rock quiets the call for stone");
    (void)sim_designate(&g_s, &g_w, tree, DESIG_NONE);
    (void)sim_designate(&g_s, &g_w, tile(20, 26), DESIG_STOCK);
    g_w.wood[tile(20, 26)] = (uint8_t)SIM_CAMP_WOOD;   /* enough in stock */
    need_run((int)SIM_NEED_TELL_EVERY);
    check(g_need[ITEM_WOOD] == 0u, "need: enough wood in stock is no shortage");
}

/* ---- 5d. rock is the last resort ------------------------------------------ */

/* A colonist beside a marked rock takes a marked tree further off first, and
 * carries its wood to the stockpile before going back to the rock. */
static void t_rock_last(void)
{
    int at[2];
    int rock = tile(23, 20);
    int tree = tile(34, 20);
    int t;
    int rock_first = 0;
    int wood_in_before_rock = 0;

    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    flat_world(at, 2);
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    g_w.kind[rock] = (uint8_t)K_WALL;
    g_w.prop[tree] = (uint8_t)PROP_TREE;
    conn_rebuild(&g_w);
    (void)sim_designate(&g_s, &g_w, tile(22, 16), DESIG_STOCK);
    check(sim_designate(&g_s, &g_w, rock, DESIG_MINE) == 1, "rock last: rock marked");
    check(sim_designate(&g_s, &g_w, tree, DESIG_CHOP) == 1, "rock last: tree marked");
    run(20);
    check((g_s.pawn[1].job >= 0) && (g_s.job[g_s.pawn[1].job].tile == (int32_t)tree),
          "rock last: the tree is taken before the rock beside him");
    for (t = 0; t < 4000; ++t) {
        run(1);
        if ((g_w.kind[rock] == (uint8_t)K_WALL) &&
            (sim_colony_stock(&g_s, &g_w, ITEM_WOOD) == SIM_CHOP_YIELD)) {
            wood_in_before_rock = 1;
        }
        if ((g_w.kind[rock] != (uint8_t)K_WALL) &&
            (g_w.prop[tree] == (uint8_t)PROP_TREE)) {
            rock_first = 1;
        }
    }
    check(!rock_first, "rock last: the rock is not broken before the tree falls");
    check(wood_in_before_rock, "rock last: the wood is stocked before the rock is broken");
    check(g_w.kind[rock] != (uint8_t)K_WALL, "rock last: and then the rock is broken");
}

/* ---- 5e. the flats are worked from the flats side --------------------------- */

static void t_flats_stand(void)
{
    int at[2];
    int vein = tile(30, 30);
    int bank = tile(30, 29);
    int low  = tile(30, 31);
    int t;
    int worked_low = 0;
    int worked_bank = 0;

    at[0] = tile(20, 20);
    at[1] = tile(30, 25);
    flat_world(at, 2);
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    g_w.kind[vein] = (uint8_t)K_VEIN;
    world_set_band(&g_w, vein, 4u);
    world_set_band(&g_w, low, 3u);        /* lower ground on the far side, dry */
    g_w.kind[tile(29, 30)] = (uint8_t)K_WALL;
    g_w.kind[tile(31, 30)] = (uint8_t)K_WALL;
    conn_rebuild(&g_w);
    check(sim_designate(&g_s, &g_w, vein, DESIG_DIG) == 1, "flats side: clay bed marked");
    for (t = 0; t < 600; ++t) {
        int pct;

        run(1);
        if (sim_pawn_work(&g_s, &g_w, 1, &pct) == JOB_KIND_DIG) {
            if (g_s.pawn[1].tile == (int32_t)low)  { worked_low = 1; }
            if (g_s.pawn[1].tile == (int32_t)bank) { worked_bank = 1; }
        }
    }
    check(worked_low && !worked_bank,
          "flats side: the colonist walks round to dig from the low side, not the bank");
    /* The leader digs from where he faces it. */
    g_w.kind[tile(40, 30)] = (uint8_t)K_VEIN;
    world_set_band(&g_w, tile(40, 30), 4u);
    world_set_band(&g_w, tile(40, 31), 3u);
    conn_rebuild(&g_w);
    g_s.pawn[0].tile = (int32_t)tile(40, 29);
    g_s.pawn[0].path.len = 0;
    check(sim_player_job(&g_s, &g_w, tile(40, 30)) == PLAYER_JOB_OK,
          "flats side: the leader takes one");
    run(60);
    check(g_s.pawn[0].tile == (int32_t)tile(40, 29),
          "flats side: the leader stays where he stood");
}

/* ---- 5f. the flats are out -------------------------------------------------- */

/* On a real island the shout comes once per low, when the ebb reaches the
 * neap floor with the clay beds dry: every tide, since the clay lies between
 * the neap floor and the neap high. */
static void t_flats_out(uint32_t seed)
{
    sim_profile_t prof;
    sim_event_t   e;
    uint32_t      when[8];
    int           n = 0;
    int           ok_tile = 1;
    int           t;
    char          buf[160];

    arena_reset();
    check(world_init(&g_w, seed), "flats out: world allocates");
    check(conn_init() && path_init() && chron_init(), "flats out: subsystems");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_w);
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, NULL), "flats out: sim_init");
    sim_set_leader(&g_s, 0);
    (void)memset(&prof, 0, sizeof prof);
    for (t = 0; t < 25000; ++t) {
        /* Kept fed and rested: this is about the tide, not the leader's needs. */
        g_s.pawn[0].need[NEED_HUNGER] = (uint16_t)SIM_NEED_MAX;
        g_s.pawn[0].need[NEED_WARMTH] = (uint16_t)SIM_NEED_MAX;
        g_s.pawn[0].need[NEED_REST]   = (uint16_t)SIM_NEED_MAX;
        g_s.pawn[0].need[NEED_THIRST]   = (uint16_t)SIM_NEED_MAX;
        sim_tick(&g_s, &g_w, &prof);
        while (sim_events_pop(&g_s.bus, &e)) {
            if (e.kind != (uint8_t)SEV_FLATS_OUT) { continue; }
            if (n < 8) { when[n] = e.tick; }
            n++;
            if ((e.tile < 0) || (g_w.kind[e.tile] != (uint8_t)K_VEIN) ||
                (g_w.wet[e.tile] != 0u) || (e.pawn != (int16_t)g_s.leader)) {
                ok_tile = 0;
            }
        }
    }
    (void)snprintf(buf, sizeof buf, "flats out %u: %d shouts, at ticks %u %u %u %u",
                   (unsigned)seed, n, (unsigned)((n > 0) ? when[0] : 0u),
                   (unsigned)((n > 1) ? when[1] : 0u), (unsigned)((n > 2) ? when[2] : 0u),
                   (unsigned)((n > 3) ? when[3] : 0u));
    (void)printf("    %s\n", buf);
    check(n == 4, buf);
    /* RE-AUTHORED. The windows moved because the spring rhythm
     * did: springs used to land on every second cycle and now land where the
     * moon's syzygies do (cycles 0, 3, 6 at this site), so the ebbs that
     * uncover the flats fall at different ticks. Four shouts, one per low, is
     * the claim; the ticks are the measurement and they are stated as such. */
    check((n >= 4) && (when[0] > 6100u) && (when[0] <= 6300u) &&
              (when[1] > 12300u) && (when[1] <= 12500u) &&
              (when[2] > 17000u) && (when[2] <= 17200u) &&
              (when[3] > 24700u) && (when[3] <= 24900u),
          "flats out: one on every low, as the ebb reaches the neap floor");
    check(ok_tile, "flats out: it names a dry clay bed, said by the leader alone");
}

/* ---- 5g. a colonist who sees a stranger calls out -------------------------- */

static void t_found_stranger(void)
{
    int at[4];
    int r;
    int far_c;

    at[0] = tile(20, 20);
    at[1] = tile(60, 60);
    flat_world(at, 1);   /* to read the sight radius on this ground */
    r = world_sight_radius(&g_w, tile(60, 60));
    far_c = 60 + r - 1;
    at[1] = tile(20 + r - 1, 22);      /* a stranger the leader can see */
    at[2] = tile(60, 60);
    at[3] = tile(far_c, 60);           /* a stranger only pawn 2 can see */
    flat_world(at, 4);
    sim_set_leader(&g_s, 0);
    g_s.pawn[2].joined = 1u;
    run(1);
    check(g_s.pawn[1].found == 1u, "found: a stranger the leader sees is found");
    check(g_s.pawn[3].found == 1u, "found: so is one a colonist sees");
    check(g_seen[SEV_FOUND_STRANGER] == 2u,
          "found: the colonist calls out, and the leader is told of his own");
    check((g_last[SEV_FOUND_STRANGER].pawn == 2) && (g_last[SEV_FOUND_STRANGER].other == 3) &&
              (g_last[SEV_FOUND_STRANGER].tile == (int32_t)at[3]),
          "found: finder, stranger and the stranger's tile");
    check(vis_seen(g_w.vis, tile(far_c + SIM_STRANGER_MILL_R, 60 + SIM_STRANGER_MILL_R),
                   TW_VIEWER_COLONY),
          "found: the ground the stranger mills on is revealed");
    run(1000);
    check(g_seen[SEV_FOUND_STRANGER] == 2u, "found: once per stranger");
}

/* ---- 6. where a camp may stand ------------------------------------------ */

static void t_camp_check(void)
{
    int at[2];
    int c = tile(30, 30);

    at[0] = tile(30, 29);          /* the leader, inside the 3x3 */
    at[1] = tile(50, 50);
    flat_world(at, 2);
    sim_set_leader(&g_s, 0);
    check(sim_camp_check(&g_s, &g_w, c) == CAMP_OK, "camp: open dry ground is OK");
    check(sim_camp_check(&g_s, &g_w, tile(WORLD_MARGIN, 30)) == CAMP_ERR_OFFMAP,
          "camp: the map's edge is OFFMAP");
    check(sim_camp_check(&g_s, &g_w, -5) == CAMP_ERR_OFFMAP, "camp: no tile is OFFMAP");

    /* THE REFUSAL IS WHAT THE COLONY KNOWS, AND BOTH HALVES
     * MATTER. A colony that has watched no high water has no idea the springs
     * come up here, so it will let the camp stand on ground one of them
     * covers; once it has a mark, the same ground is refused. */
    world_set_band(&g_w, tile(31, 31), 3u);
    check(sim_camp_check(&g_s, &g_w, c) == CAMP_OK,
          "camp: a colony that has watched nothing is refused nowhere");
    g_s.hw_mark = g_w.site.tide_bands;
    check(sim_camp_check(&g_s, &g_w, c) == CAMP_ERR_TOO_WET,
          "camp: one tile below the watched spring high is TOO_WET");
    /* And the margin: a whole 3x3 AT the mark is still refused, because the
     * mark is where the water came to and not where it is safe to sleep. */
    world_set_band(&g_w, tile(31, 31), (uint16_t)g_w.site.tide_bands);
    check(sim_camp_check(&g_s, &g_w, c) == CAMP_ERR_TOO_WET,
          "camp: ground AT the mark is refused: safe is the mark plus a margin");
    world_set_band(&g_w, tile(31, 31), FLAT_BAND);
    check(sim_camp_check(&g_s, &g_w, c) == CAMP_OK,
          "camp: a band above the mark is where it may stand");
    g_s.hw_mark = 0u;

    g_w.prop[tile(29, 31)] = (uint8_t)PROP_TREE;
    check(sim_camp_check(&g_s, &g_w, c) == CAMP_ERR_BLOCKED, "camp: a tree BLOCKS");
    g_w.prop[tile(29, 31)] = (uint8_t)PROP_NONE;
    g_w.kind[tile(31, 29)] = (uint8_t)K_WALL;
    check(sim_camp_check(&g_s, &g_w, c) == CAMP_ERR_BLOCKED, "camp: rock BLOCKS");
    g_w.kind[tile(31, 29)] = (uint8_t)K_FLOOR;
    g_s.pawn[1].tile = (int32_t)tile(31, 30);
    check(sim_camp_check(&g_s, &g_w, c) == CAMP_ERR_BLOCKED,
          "camp: someone else standing there BLOCKS");
    g_s.pawn[1].tile = (int32_t)tile(50, 50);
    g_w.wood[tile(29, 29)] = 1u;
    check(sim_camp_check(&g_s, &g_w, c) == CAMP_ERR_BLOCKED, "camp: a pile BLOCKS");
    g_w.wood[tile(29, 29)] = 0u;

    check(sim_place_camp(&g_s, &g_w, c), "camp: placed");
    drain();
    check(g_seen[SEV_CAMP_BEGUN] == 1u, "event: CAMP_BEGUN");
    check(g_last[SEV_CAMP_BEGUN].tile == (int32_t)c, "event: CAMP_BEGUN at the centre");
    check(g_s.camp.centre == (int32_t)c, "camp: centre stored");
    check(sim_camp_check(&g_s, &g_w, tile(60, 60)) == CAMP_ERR_ALREADY,
          "camp: a second is ALREADY");
    check(!sim_place_camp(&g_s, &g_w, tile(60, 60)), "camp: and is refused");
    check(sim_is_camp_tile(&g_s, tile(31, 31)) && !sim_is_camp_tile(&g_s, tile(32, 31)),
          "camp: the 3x3 is the camp");

    /* The leader works it himself only once it is supplied. */
    check(sim_player_job_kind(&g_s, &g_w, c) == JOB_KIND_BUILD,
          "camp: a blueprint tile offers BUILD");
    check(sim_player_job(&g_s, &g_w, c) == PLAYER_JOB_NEEDS_MATERIAL,
          "camp: unsupplied, BUILD is refused with a reason");
    g_s.camp.have[ITEM_WOOD]  = (uint8_t)SIM_CAMP_WOOD;
    g_s.camp.have[ITEM_STONE] = (uint8_t)SIM_CAMP_STONE;
    g_s.camp.have[ITEM_CLAY]  = (uint8_t)SIM_CAMP_CLAY;
    check(!sim_camp_supplied(&g_s), "camp: not supplied without its reed");
    g_s.camp.have[ITEM_REED]  = (uint8_t)SIM_CAMP_REED;
    check(sim_camp_supplied(&g_s), "camp: supplied");
    check(sim_player_job(&g_s, &g_w, c) == PLAYER_JOB_OK, "camp: he builds");
    run(40);
    check(g_s.camp.progress >= 30u, "camp: his work advances the build");
    check(g_last[SEV_WORK_HIT].other == (int16_t)JOB_KIND_BUILD,
          "event: WORK_HIT while building");
}

/* ---- 7. supply, build, refuge, and the bell ------------------------------ */

static void t_camp_build(void)
{
    int at[3];
    int c = tile(40, 30);
    int stock_w = tile(30, 40);
    int stock_s = tile(31, 40);
    int stock_c = tile(32, 40);
    int stock_r = tile(33, 40);
    int p;
    int t;
    int on_camp = 0;

    at[0] = tile(28, 38);
    at[1] = tile(33, 42);
    at[2] = tile(35, 44);
    flat_world(at, 3);
    sim_join_all(&g_s);
    (void)sim_designate(&g_s, &g_w, stock_w, DESIG_STOCK);
    (void)sim_designate(&g_s, &g_w, stock_s, DESIG_STOCK);
    (void)sim_designate(&g_s, &g_w, stock_c, DESIG_STOCK);
    (void)sim_designate(&g_s, &g_w, stock_r, DESIG_STOCK);
    g_w.wood[stock_w] = (uint8_t)(SIM_CAMP_WOOD + 3u);    /* more than the camp needs */
    g_w.ore[stock_s]  = (uint8_t)(SIM_CAMP_STONE + 2u);
    g_w.clay[stock_c] = (uint8_t)SIM_CAMP_CLAY;
    g_w.reed[stock_r] = (uint8_t)(SIM_CAMP_REED + 1u);
    check(sim_place_camp(&g_s, &g_w, c), "build: camp placed");
    for (t = 0; (t < 6000) && (g_s.camp.state != (uint8_t)CAMP_DONE); ++t) { run(1); }
    check(g_s.camp.state == (uint8_t)CAMP_DONE, "build: the camp was finished");
    check(g_s.camp.have[ITEM_WOOD] == (uint8_t)SIM_CAMP_WOOD, "build: all the wood went in");
    check(g_s.camp.have[ITEM_STONE] == (uint8_t)SIM_CAMP_STONE, "build: all the stone went in");
    check((g_s.camp.have[ITEM_CLAY] == (uint8_t)SIM_CAMP_CLAY) &&
              (g_s.camp.have[ITEM_REED] == (uint8_t)SIM_CAMP_REED),
          "build: all the clay and reed went in");
    check(sim_colony_stock(&g_s, &g_w, ITEM_REED) == 1u,
          "build: the spare reed stayed in stock");
    check(g_s.camp.progress >= (uint16_t)SIM_CAMP_BUILD_WORK, "build: the work was done");
    check(sim_colony_stock(&g_s, &g_w, ITEM_WOOD) == 3u,
          "build: the rest of the wood stayed in stock");
    check(sim_colony_stock(&g_s, &g_w, ITEM_STONE) == 2u,
          "build: the rest of the stone stayed in stock");
    check(g_seen[SEV_CAMP_DONE] == 1u, "event: CAMP_DONE");
    check(g_w.desig[c] == DESIG_REFUGE, "build: the camp is a refuge");
    check(sim_refuge_interior(&g_w, c) && sim_refuge_interior(&g_w, tile(39, 29)),
          "build: all of the 3x3 is refuge interior");
    for (t = 0; t < SIM_MAX_JOBS; ++t) {
        if (g_s.job[t].state == (uint8_t)JOB_FREE) { continue; }
        check(g_s.job[t].kind != (uint8_t)JOB_KIND_BUILD, "build: no build job outlives it");
    }

    /* THE BELL SENDS THEM HOME: scatter them, ring, and the tide is rising. */
    g_s.pawn[0].tile = (int32_t)tile(10, 60);
    g_s.pawn[1].tile = (int32_t)tile(70, 70);
    g_s.pawn[2].tile = (int32_t)tile(60, 10);
    for (p = 0; p < 3; ++p) { g_s.pawn[p].path.len = 0; g_s.pawn[p].job = -1; }
    g_w.tide.phase = 100u;
    g_w.recall = 1u;
    run(700);
    for (p = 0; p < 3; ++p) {
        if (sim_is_camp_tile(&g_s, g_s.pawn[p].tile)) { on_camp++; }
    }
    check(on_camp == 3, "bell: the colony went to the camp");
    check(g_seen[SEV_HIGH_GROUND] == 3u, "event: HIGH_GROUND once per pawn");
}

/* ---- 8. the lone leader's death ends the run; the drowning is heard ------- */

static void t_leader_death(void)
{
    int at[2];
    int home;
    int c;
    int r;

    at[0] = tile(20, 20);
    at[1] = tile(60, 60);
    flat_world(at, 2);
    sim_set_leader(&g_s, 0);
    home = at[0];
    for (r = 19; r <= 21; ++r) {
        for (c = 19; c <= 21; ++c) {
            g_w.kind[tile(c, r)] = (uint8_t)K_WALL;
        }
    }
    g_w.kind[home] = (uint8_t)K_FLOOR;
    world_set_band(&g_w, home, 0u);
    g_w.wet[home] = 1u;
    conn_rebuild(&g_w);
    g_w.tide.cycle = 0u;
    g_w.tide.phase = 3105u;       /* the spring high, held a while */
    g_w.tide.waterline = g_w.site.tide_bands;
    g_w.tide.sweeping = 0u;
    run(SIM_DROWN_TICKS + 20u);
    check(g_s.pawn[0].alive == 0u, "death: the leader drowned");
    check(g_s.run_over == (uint8_t)SIM_RUN_COLONY_FELL,
          "death: the run is over -- an unfound stranger is not the colony");
    check(g_w.fall == 0u, "death: the island has not fallen -- the stranger lives on");
    check(g_s.leader == 0, "death: nobody found to lead, so nobody does");
    check(g_seen[SEV_LEADER_DIED] == 1u, "event: LEADER_DIED");
    check(g_seen[SEV_DROWNED] == 1u, "event: DROWNED");
    check(g_last[SEV_DROWNED].other == (int16_t)g_w.site.tide_bands,
          "event: DROWNED carries the metres under");
    check(g_seen[SEV_CUT_OFF] == 1u, "event: CUT_OFF, once");
    check(g_last[SEV_CUT_OFF].pawn == 0, "event: CUT_OFF names him");
}

/* ---- 8b. the other shouts: a full stockpile, a splash, the colony's fall --- */

static void t_more_events(void)
{
    int at[2];
    int stock = tile(30, 30);
    int wet   = tile(21, 20);
    int t;
    int c;
    int r;

    at[0] = tile(20, 20);
    at[1] = tile(40, 40);
    flat_world(at, 2);
    sim_join_all(&g_s);
    sim_set_leader(&g_s, 0);
    (void)sim_designate(&g_s, &g_w, stock, DESIG_STOCK);
    g_w.ore[stock] = (uint8_t)SIM_STOCK_PER_TILE;
    g_s.pawn[1].carry      = 3u;
    g_s.pawn[1].carry_kind = (uint8_t)ITEM_WOOD;
    g_s.pawn[1].haul_state = (uint8_t)HAUL_TO_STOCK;
    run(30);
    check(g_s.pawn[1].haul_state == (uint8_t)HAUL_WAITING, "full: the hauler waits");
    check(g_seen[SEV_STOCKPILE_FULL] == 1u, "event: STOCKPILE_FULL, once per wait");

    /* A SPLASH: the leader steps east from dry ground into standing water. */
    world_set_band(&g_w, wet, (unsigned)g_w.site.tide_bands - 1u);
    g_w.wet[wet] = 1u;
    g_w.tide.cycle = 0u;
    g_w.tide.phase = 3105u;
    g_w.tide.waterline = g_w.site.tide_bands;
    g_w.tide.sweeping = 0u;
    conn_rebuild(&g_w);
    for (t = 0; (t < 40) && (g_s.pawn[0].tile != (int32_t)wet); ++t) {
        sim_leader_hold(&g_s, 1, 0);
        run(1);
    }
    sim_leader_hold(&g_s, 0, 0);
    check(g_s.pawn[0].tile == (int32_t)wet, "splash: he walked into the water");
    check(g_seen[SEV_SPLASH] >= 1u, "event: SPLASH on the dry-to-water step");
    check(g_last[SEV_SPLASH].pawn == 0, "event: SPLASH names him");

    /* THE FALL: both walled into a drowning pit. */
    for (t = 0; t < 2; ++t) {
        int home = (t == 0) ? tile(60, 20) : tile(60, 30);

        for (r = -1; r <= 1; ++r) {
            for (c = -1; c <= 1; ++c) {
                g_w.kind[home + (r * WORLD_W) + c] = (uint8_t)K_WALL;
            }
        }
        g_w.kind[home] = (uint8_t)K_FLOOR;
        world_set_band(&g_w, home, 0u);
        g_w.wet[home] = 1u;
        g_s.pawn[t].tile = (int32_t)home;
        g_s.pawn[t].path.len = 0;
        g_s.pawn[t].job = -1;
        g_s.pawn[t].haul_state = (uint8_t)HAUL_NONE;
        g_s.pawn[t].carry = 0u;
    }
    conn_rebuild(&g_w);
    run(SIM_DROWN_TICKS + 20u);
    check((g_s.pawn[0].alive == 0u) && (g_s.pawn[1].alive == 0u), "fall: both drowned");
    check(g_w.fall == 1u, "fall: the colony fell");
    check(g_seen[SEV_COLONY_FELL] == 1u, "event: COLONY_FELL, once");
    check(g_s.run_over != (uint8_t)SIM_RUN_ON, "fall: the run is over");
}

/* ---- 9. the tide's events and the goal ----------------------------------- */

static void t_tide_and_goal(int with_camp, int with_colonist)
{
    int at[4];
    int t;
    uint32_t high_at = 0u;
    uint32_t turn_at = 0u;
    sim_tide_gauge_t g;

    /* Four, so that with everyone joined the goal's "everyone found" is met
     * and a case that leaves one out has somebody to leave out. */
    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    at[2] = tile(24, 20);
    at[3] = tile(26, 20);
    flat_world(at, 4);
    g_hold_needs = 1;   /* this case is about the TIDE and the goal */
    sim_set_leader(&g_s, 0);
    if (with_colonist != 0) { sim_join_all(&g_s); }
    if (with_camp != 0) {
        check(sim_place_camp(&g_s, &g_w, tile(40, 40)), "goal: camp placed");
        g_s.camp.state = (uint8_t)CAMP_DONE;
    }
    sim_tide_gauge(&g_w, &g);
    check(g.rising && (g.ticks_to_high == site_half_ticks(&g_w.site)) &&
              g.next_is_spring &&
              (g.ticks_to_spring == site_half_ticks(&g_w.site)),
          "gauge: at the start the next high is a spring, half a cycle off");
    check(sim_first_spring_high_tick(&g_w) == site_half_ticks(&g_w.site),
          "goal: the first spring high is half a cycle in");
    /* The first band given back comes ~600 ticks after the high (8 -> 3 over
     * half a cycle), so run a little past that. */
    for (t = 0; t < (int)site_half_ticks(&g_w.site) + 800; ++t) {
        uint32_t h0 = g_seen[SEV_HIGH_TIDE];
        uint32_t r0 = g_seen[SEV_TIDE_TURNING];

        run(1);
        if ((g_seen[SEV_HIGH_TIDE] != h0) && (high_at == 0u)) { high_at = g_s.tick; }
        if ((g_seen[SEV_TIDE_TURNING] != r0) && (turn_at == 0u)) { turn_at = g_s.tick; }
    }
    check(high_at == sim_first_spring_high_tick(&g_w), "event: HIGH_TIDE at the first spring high");
    check(g_last[SEV_HIGH_TIDE].other == 1, "event: HIGH_TIDE says it was a spring");
    check((turn_at > high_at), "event: TIDE_TURNING after the high");
    check(g_seen[SEV_TIDE_TURNING] == 1u, "event: TIDE_TURNING once per high");
    check(g_s.spring_highs == 1u, "goal: one spring high passed");
    sim_tide_gauge(&g_w, &g);
    check(!g.rising && !g.next_is_spring, "gauge: falling, and the next high is a neap");
    /* The first spring high is the early scare: it never counts. */
    check(g_s.goal == 0u, "goal: never met at the first spring high");
    check(g_seen[SEV_SPRING_SURVIVED] == 0u, "event: no SPRING_SURVIVED at the first spring high");
    /* The neap high between the two springs is no spring. */
    run((int)(sim_goal_spring_tick(&g_w) - g_s.tick) - 10);
    check(g_s.spring_highs == 1u, "goal: no spring high between the first and the goal spring");
    check(g_s.goal == 0u, "goal: not met before the goal spring");
    run(20);
    check(g_s.spring_highs == 2u, "goal: the second spring high passed");
    /* The second spring is cycle 3, not cycle 2. */
    check(sim_goal_spring_tick(&g_w) == 21735u, "goal: the goal spring is at tick 21735");
    if ((with_camp != 0) && (with_colonist != 0)) {
        check(g_s.goal == 1u, "goal: camp standing, leader and colonist alive -- met");
        check(g_seen[SEV_SPRING_SURVIVED] == 1u, "event: SPRING_SURVIVED");
        check(g_last[SEV_SPRING_SURVIVED].tick == sim_goal_spring_tick(&g_w),
              "event: SPRING_SURVIVED at the goal spring's high");
    } else {
        check(g_s.goal == 0u, "goal: not met without the camp and a colonist");
        check(g_seen[SEV_SPRING_SURVIVED] == 0u, "event: no SPRING_SURVIVED");
    }
    g_hold_needs = 0;
}

/* ---- the three regimes, RUN ---------------------------------------------
 *
 * WHAT THIS IS FOR, AND WHY THE MARKS ALONE WOULD NOT DO. `test_site` asserts
 * that `site_cycle_low` and `site_cycle_high` answer differently for the three
 * regimes; that is a statement about a lookup. THE CLAIM HERE IS ABOUT THE
 * WATER: one high per cycle was once STRUCTURAL in `tide.c`, so the only
 * proof that diurnal and mixed are expressible is to run the tide over a day
 * and count what the waterline actually did.
 *
 * SPRING PERIOD 4 THROUGHOUT, and that is the control rather than a detail.
 * At a period of 2 every other cycle is a spring, so a day's two
 * highs differ by the SPRING-NEAP envelope whatever the regime is -- and a
 * test comparing them would report "unequal" for a semidiurnal site and prove
 * nothing. Cycles 1, 2 and 3 of a period-4 site are all neaps, so the only
 * thing that can make two adjacent highs differ is the DIURNAL INEQUALITY,
 * which is exactly the quantity under test. */
static void tide_peaks(int ticks, int *n_peaks, int *first_high, int *second_high,
                       int *first_low, int *second_low)
{
    int prev  = (int)g_w.tide.waterline;
    int rising = 0;
    int t;
    int lows[4];
    int highs[4];
    int nh = 0;
    int nl = 0;
    int trough = prev;

    for (t = 0; t < ticks; ++t) {
        int now;

        (void)tide_tick(&g_w);
        now = (int)g_w.tide.waterline;
        if (now > prev) {
            if ((rising == 0) && (nl < 4)) { lows[nl] = trough; nl++; }
            rising = 1;
        } else if (now < prev) {
            if ((rising != 0) && (nh < 4)) { highs[nh] = prev; nh++; }
            rising = 0;
            trough = now;
        } else {
            if (rising == 0) { trough = (now < trough) ? now : trough; }
        }
        prev = now;
    }
    *n_peaks    = nh;
    *first_high  = (nh > 0) ? highs[0] : -1;
    *second_high = (nh > 1) ? highs[1] : -1;
    *first_low   = (nl > 0) ? lows[0] : -1;
    *second_low  = (nl > 1) ? lows[1] : -1;
}

static void regime_run(const char *name, uint8_t type, uint16_t cycle,
                       int *peaks, int *h1, int *h2, int *l1, int *l2)
{
    char buf[128];

    g_w.site.tide_type     = type;
    g_w.site.cycle_ticks   = cycle;
    g_w.site.spring_period = site_spring_period(&g_w.site);
    (void)snprintf(buf, sizeof buf, "regime %s: a legal site", name);
    check(site_check(&g_w.site) == SITE_OK, buf);
    tide_init(&g_w);
    (void)memset(g_w.wet, 0, (size_t)WORLD_CELLS);
    /* START AT CYCLE 1, past the spring, so every cycle the run sees is a
     * neap and the envelope is held still.
     *
     * AND WARM UP ONE WHOLE CYCLE BEFORE MEASURING. `tide_init` puts the
     * waterline at 0 and a neap cycle's low is above it, so the first thing
     * the water does is climb out of a state no schedule produced -- and the
     * first "low" recorded would be that artefact, not a mark. IT PASSED THE
     * MIXED ASSERTION FOR THE WRONG REASON before this line existed: 0 then 3
     * is two unequal lows on ANY regime. */
    g_w.tide.cycle = 1u;
    /* AND THE MOON PARKED SO NO SYZYGY FALLS IN WHAT IS MEASURED: every cycle
     * the warm-up and the day touch ends by the half-month or the month. */
    {
        uint32_t need = (uint32_t)cycle * (2u + ((SIM_DAY_TICKS - 1u) / (uint32_t)cycle));

        g_w.moon = ((need <= (uint32_t)WORLD_MOON_HALF) ? (uint32_t)WORLD_MOON_HALF
                                                        : (uint32_t)WORLD_MOON_TICKS) - need;
    }
    tide_peaks((int)cycle, peaks, h1, h2, l1, l2);
    tide_peaks((int)SIM_DAY_TICKS, peaks, h1, h2, l1, l2);
}

static void t_regimes(void)
{
    int peaks;
    int h1;
    int h2;
    int l1;
    int l2;
    int semi_h1;
    int semi_h2;

    arena_reset();
    check(world_init(&g_w, 1234u), "regime: world allocates");
    check(conn_init() && path_init() && chron_init(), "regime: subsystems");
    worldgen_build(&g_w);
    conn_rebuild(&g_w);

    regime_run("semidiurnal", (uint8_t)SITE_TIDE_SEMIDIURNAL, 6210u,
               &peaks, &h1, &h2, &l1, &l2);
    (void)printf("    semidiurnal: %d highs in a day, %d then %d; lows %d then %d\n",
                 peaks, h1, h2, l1, l2);
    check(peaks == 2, "regime: SEMIDIURNAL gives two highs a day");
    check((h1 > 0) && (h1 == h2), "regime: ... of the same size");
    check((l1 >= 0) && (l1 == l2), "regime: ... and two lows of the same depth");
    semi_h1 = h1;
    semi_h2 = h2;

    regime_run("diurnal", (uint8_t)SITE_TIDE_DIURNAL, 12420u,
               &peaks, &h1, &h2, &l1, &l2);
    (void)printf("    diurnal: %d high in a day, %d; low %d\n", peaks, h1, l1);
    check(peaks == 1, "regime: DIURNAL gives ONE high a day -- what tide.c could not express");
    check(h1 == semi_h1, "regime: ... reaching the same mark, over twice the time");

    regime_run("mixed", (uint8_t)SITE_TIDE_MIXED, 6210u,
               &peaks, &h1, &h2, &l1, &l2);
    (void)printf("    mixed: %d highs in a day, %d then %d; lows %d then %d\n",
                 peaks, h1, h2, l1, l2);
    check(peaks == 2, "regime: MIXED gives two highs a day");
    check((h1 >= 0) && (h2 >= 0) && (h1 != h2),
          "regime: ... of UNEQUAL size -- the diurnal inequality");
    check((l1 >= 0) && (l2 >= 0) && (l1 != l2),
          "regime: and two UNEQUAL lows, so one of the day's two is the good one");
    check((semi_h1 == semi_h2) && (h1 != h2),
          "regime: the control -- the same marks and envelope, only the regime differs");
}

/* ---- the colony learns the sea BY WATCHING -------------------------
 *
 * THE CONTROL LIVES HERE AND THE LADDER LIVES IN `test_tide.c`. This world is
 * levelled at FLAT_BAND, above the spring high, so the water never reaches
 * anything and nobody can ever watch a tide. Under the old clock-based unlock
 * this colony unlocked the gauge at tick 30000 like any other; now it never
 * does, and that difference is the whole point. */

static void t_sea_learned(void)
{
    int at[2];

    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    flat_world(at, 2);
    sim_set_leader(&g_s, 0);
    check(sim_tide_stage(&g_s) == SIM_TIDE_NOTHING,
          "sea: a colony that has watched nothing knows nothing");
    g_s.tick = 29000u;                 /* past the old unlock tick */
    run(2000);
    check(!sim_sea_learned(&g_s, &g_w),
          "sea: the clock alone no longer teaches the sea (retired)");
    check(g_seen[SEV_SEA_LEARNED] == 0u,
          "sea: ... and says nothing it has not earned");
    check(sim_tide_stage(&g_s) == SIM_TIDE_NOTHING,
          "sea: no water in sight, no stage");
    check(sim_high_water_mark(&g_s) == 0u,
          "sea: and no high-water mark to warn from");
}

/* ---- 10. the slice's state survives a save ------------------------------ */

static void t_save(void)
{
    int at[3];
    int c = tile(40, 40);
    uint32_t gen = 0u;

    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    at[2] = tile(24, 20);
    flat_world(at, 3);
    sim_set_leader(&g_s, 0);
    g_s.pawn[1].tile = (int32_t)tile(21, 21);
    check(sim_rally(&g_s, &g_w, 1), "save: one rallied");
    g_s.pawn[1].tile = (int32_t)tile(22, 20);
    check(sim_place_camp(&g_s, &g_w, c), "save: camp placed");
    g_s.camp.have[ITEM_WOOD] = 5u;
    g_s.camp.progress = 7u;
    g_s.pawn[2].carry = 3u;
    g_s.pawn[2].carry_kind = (uint8_t)ITEM_WOOD;
    g_w.prop[tile(50, 50)] = (uint8_t)PROP_STUMP;
    g_w.wood[tile(51, 50)] = 9u;
    g_s.first_wood = 1u;
    g_s.flats_told = 1u;
    g_s.pawn[2].found = 1u;
    check(save_write(&g_w, &g_s, "build/test_slice.sav", 3u) == SAVE_OK, "save: written");

    /* Corrupt everything the block should restore. */
    (void)memset(&g_s.camp, 0, sizeof g_s.camp);
    g_s.pawn[1].joined = 0u;
    g_s.pawn[2].joined = 1u;
    g_s.pawn[2].carry_kind = (uint8_t)ITEM_STONE;
    g_s.pawn[2].wake_tile = -7;
    g_w.prop[tile(50, 50)] = (uint8_t)PROP_TREE;
    g_w.wood[tile(51, 50)] = 0u;
    g_s.first_wood = 0u;
    g_s.flats_told = 0u;
    g_s.pawn[2].found = 0u;
    check(save_read(&g_w, &g_s, "build/test_slice.sav", &gen) == SAVE_OK, "save: read");
    conn_rebuild(&g_w);
    check((g_s.camp.centre == (int32_t)c) && (g_s.camp.state == (uint8_t)CAMP_BLUEPRINT) &&
              (g_s.camp.have[ITEM_WOOD] == 5u) && (g_s.camp.progress == 7u),
          "save: the camp round-trips");
    check((g_s.pawn[0].joined == 1u) && (g_s.pawn[1].joined == 1u) &&
              (g_s.pawn[2].joined == 0u),
          "save: who has joined round-trips");
    check(g_s.pawn[2].carry_kind == (uint8_t)ITEM_WOOD, "save: the carried kind round-trips");
    check(g_s.pawn[2].wake_tile == (int32_t)at[2], "save: the wake tile round-trips");
    check(g_w.prop[tile(50, 50)] == (uint8_t)PROP_STUMP, "save: the prop layer round-trips");
    check(g_w.wood[tile(51, 50)] == 9u, "save: the wood layer round-trips");
    check(g_s.first_wood == 1u, "save: the first-wood flag round-trips");
    check(g_s.flats_told == 1u, "save: this low's FLATS_OUT round-trips");
    check(g_s.pawn[2].found == 1u, "save: a found stranger stays found");
}

int main(void)
{
    (void)printf("  test_slice (First Tide)\n");
    t_scatter(1234u);
    t_scatter(7u);
    t_scatter(99u);
    t_stranger();
    t_stranger_still();
    t_idle_slide();
    t_rally();
    t_chop();
    t_mine();
    t_veins_low(218u);
    t_veins_low(1234u);
    t_veins_low(77u);
    t_stone_ground();
    t_need_material();
    t_rock_last();
    t_flats_stand();
    t_flats_out(218u);
    t_flats_out(77u);
    t_found_stranger();
    t_camp_check();
    t_camp_build();
    t_leader_death();
    t_more_events();
    t_tide_and_goal(1, 1);
    t_tide_and_goal(1, 0);
    t_tide_and_goal(0, 1);
    t_regimes();
    t_sea_learned();
    t_save();
    if (fails != 0) {
        (void)printf("  test_slice: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_slice: OK\n");
    return 0;
}
