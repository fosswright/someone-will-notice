/* SUCCESSION AND THE END OF THE RUN. When the leader dies and others of the
 * colony live, the one longest in the colony leads and play goes on; the run
 * ends only when every found person is dead, whoever else still lives.
 * Deaths are of cold, with no fire, on a levelled world. */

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
#include "vis.h"
#include "world.h"
#include "worldgen.h"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

#define CHRON     "build/test_succession.chron"
#define SAV       "build/test_succession.sav"
#define FLAT_BAND 10u

static world_t     g_w;
static sim_t       g_s;
static uint32_t    g_seen[SEV_KIND_COUNT];
static sim_event_t g_last[SEV_KIND_COUNT];
/* Who is to die of cold; every other need, and everyone else, is held
 * full so nobody dies of anything else. */
static int         g_dying[8];

static void run(int ticks)
{
    sim_profile_t prof;
    sim_event_t   e;
    int           t;
    int           i;
    int           k;

    (void)memset(&prof, 0, sizeof prof);
    for (t = 0; t < ticks; ++t) {
        for (i = 0; i < g_s.pawn_n; ++i) {
            for (k = 0; k < NEED_COUNT; ++k) {
                if ((g_dying[i] != 0) && (k == NEED_WARMTH)) { continue; }
                g_s.pawn[i].need[k] = (uint16_t)SIM_NEED_MAX;
            }
        }
        sim_tick(&g_s, &g_w, &prof);
        while (sim_events_pop(&g_s.bus, &e)) {
            if (e.kind < (uint8_t)SEV_KIND_COUNT) { g_seen[e.kind]++; g_last[e.kind] = e; }
        }
    }
}

/* Run until pawn `p` is dead; bounded well past the cold's clock. */
static void kill(int p)
{
    int t;

    g_dying[p] = 1;
    g_s.pawn[p].need[NEED_WARMTH] = 0u;
    for (t = 0; (t < 40000) && (g_s.pawn[p].alive != 0u); ++t) { run(1); }
    g_dying[p] = 0;
    run(2);
}

static int chron_count(uint8_t type)
{
    chron_event_t ev[64];
    int           n = chron_tail(CHRON, ev, 64);
    int           i;
    int           c = 0;

    for (i = 0; i < n; ++i) {
        if (ev[i].type == type) { c++; }
    }
    return c;
}

/* A levelled world with pawns at `at[0..n)` (at[i] is pawn i); pawn 0 leads
 * and the rest wake as strangers. */
static void flat_world(const int *at, int n)
{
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

        g_w.kind[i]  = (uint8_t)(margin ? K_SEA : K_FLOOR);
        g_w.desig[i] = DESIG_NONE;
        g_w.ore[i]   = 0u;
        g_w.wood[i]  = 0u;
        g_w.prop[i]  = (uint8_t)PROP_NONE;
        g_w.wet[i]   = 0u;
        world_set_band(&g_w, i, FLAT_BAND);
    }
    g_w.spawn_n = 0u;
    vis_clear(g_w.vis);
    for (i = 0; i < n; ++i) { g_w.kind[at[i]] = (uint8_t)K_PAWN; }
    g_w.seep_n        = 1u;
    g_w.seep[0]       = (int32_t)world_idx(WORLD_W / 2, WORLD_H / 2);
    g_w.seep_spoil[0] = 0u;
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, CHRON), "flat: sim_init");
    sim_set_leader(&g_s, 0);
    (void)memset(g_seen, 0, sizeof g_seen);
    (void)memset(g_dying, 0, sizeof g_dying);
}

/* Rally stranger `p` as soon as it is within reach of the leader. */
static void rally(int p)
{
    int t;

    for (t = 0; (t < 4000) && !sim_can_rally(&g_s, p); ++t) { run(1); }
    check(sim_rally(&g_s, &g_w, p), "rally: joined");
}

/* ---- the leader dies, two live: the longest in the colony leads ---------- */

static void t_succession(void)
{
    int      at[3];
    int      was;
    uint32_t t2;
    uint32_t t1;

    at[0] = world_idx(40, 40);
    at[1] = world_idx(41, 40);
    at[2] = world_idx(40, 41);
    flat_world(at, 3);
    /* Pawn 2 joins first and pawn 1 later: the lower index is NOT the
     * longer-serving, so the pick is by tenure and not by index. */
    run(5);
    rally(2);
    t2 = g_s.pawn[2].joined_tick;
    run(200);
    rally(1);
    t1 = g_s.pawn[1].joined_tick;
    check(t2 < t1, "tenure: pawn 2 joined before pawn 1");
    check(g_s.pawn[0].joined_tick == 0u, "tenure: the leader is a founder");
    check(sim_successor(&g_s) == 2, "successor: the longest in the colony");

    /* Tenure survives a save. */
    check(save_write(&g_w, &g_s, SAV, 1u) == SAVE_OK, "save: written");
    g_s.pawn[1].joined_tick = 0u;
    g_s.pawn[2].joined_tick = 0u;
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "save: read");
    conn_rebuild(&g_w);   /* as the game does after a load */
    check((g_s.pawn[2].joined_tick == t2) && (g_s.pawn[1].joined_tick == t1),
          "save: when each joined comes back");
    (void)remove(SAV);

    (void)memset(g_seen, 0, sizeof g_seen);
    kill(0);
    check(g_s.pawn[0].alive == 0u, "death: the leader died");
    check(g_s.run_over == (uint8_t)SIM_RUN_ON, "death: the run goes on");
    check(g_w.fall == 0u, "death: the island has not fallen");
    check(g_s.leader == 2, "succession: the longest-serving leads");
    check(g_seen[SEV_LEADER_DIED] == 1u, "event: LEADER_DIED");
    check((g_seen[SEV_SUCCEEDED] == 1u) && (g_last[SEV_SUCCEEDED].pawn == 2) &&
          (g_last[SEV_SUCCEEDED].other == 0),
          "event: SUCCEEDED names who leads and who died");
    check(g_seen[SEV_COLONY_FELL] == 0u, "event: no fall");
    check((chron_count((uint8_t)EV_LEADER_DIED) == 1) &&
          (chron_count((uint8_t)EV_SUCCEEDED) == 1),
          "chronicle: the death and the succession are recorded");

    /* Play continues: the new leader walks where the player holds. */
    was = (int)g_s.pawn[2].tile;
    sim_leader_hold(&g_s, 1, 0);
    run(60);
    sim_leader_hold(&g_s, 0, 0);
    check((int)g_s.pawn[2].tile != was, "play: the new leader walks under the player");
    check(g_s.pawn[1].alive != 0u, "play: the other colonist lives on");

    /* A lone survivor simply takes over. */
    kill(2);
    check(g_s.run_over == (uint8_t)SIM_RUN_ON, "lone: the run goes on");
    check(g_s.leader == 1, "lone: the last one leads");
    check(chron_count((uint8_t)EV_SUCCEEDED) == 2, "lone: recorded");
}

/* ---- everyone found dies: the run ends, even with a stranger alive ------- */

static void t_all_die(void)
{
    int at[4];

    at[0] = world_idx(40, 40);
    at[1] = world_idx(41, 40);
    at[2] = world_idx(40, 41);
    at[3] = world_idx(90, 90);   /* a stranger nobody finds */
    flat_world(at, 4);
    run(5);
    rally(1);
    rally(2);
    check(g_s.pawn[3].joined == 0u, "all: pawn 3 is still a stranger");
    kill(1);
    kill(2);
    check(g_s.run_over == (uint8_t)SIM_RUN_ON, "all: the leader lives, the run goes on");
    check(sim_colony_living(&g_s) == 1, "all: one of the colony left");
    (void)memset(g_seen, 0, sizeof g_seen);
    kill(0);
    check(sim_successor(&g_s) < 0, "all: nobody found is left to lead");
    check(g_seen[SEV_SUCCEEDED] == 0u, "all: no succession");
    check(g_s.run_over == (uint8_t)SIM_RUN_COLONY_FELL, "all: the run is over");
    check(g_seen[SEV_COLONY_FELL] == 1u, "all: COLONY_FELL, once");
    check(g_s.pawn[3].alive != 0u, "all: the stranger still lives");
    check(g_w.fall == 0u, "all: and the island goes on around it");
}

/* ---- the leader and his heir die on one tick ----------------------
 * Same-tick deaths settle before succession: the heir is never named, the
 * lead goes to whoever is left, and with nobody left the run just ends. */
static void kill_together(int a, int b)
{
    int t;

    g_dying[a] = 1;
    g_dying[b] = 1;
    g_s.pawn[a].need[NEED_WARMTH] = 0u;
    g_s.pawn[b].need[NEED_WARMTH] = 0u;
    for (t = 0; (t < 40000) && ((g_s.pawn[a].alive != 0u) || (g_s.pawn[b].alive != 0u)); ++t) {
        run(1);
    }
    g_dying[a] = 0;
    g_dying[b] = 0;
    run(2);
}

static void t_heir_dies_too(void)
{
    int at[3];

    /* Two die together, one is left: the lead skips the dead heir. */
    at[0] = world_idx(40, 40);
    at[1] = world_idx(41, 40);
    at[2] = world_idx(40, 41);
    flat_world(at, 3);
    run(5);
    rally(1);
    run(50);
    rally(2);
    check(sim_successor(&g_s) == 1, "together: pawn 1 is the heir");
    (void)memset(g_seen, 0, sizeof g_seen);
    kill_together(0, 1);
    check((g_s.pawn[0].alive == 0u) && (g_s.pawn[1].alive == 0u),
          "together: the leader and the heir are dead");
    check(g_seen[SEV_SUCCEEDED] == 1u, "TOGETHER: one succession, not two");
    check(g_last[SEV_SUCCEEDED].pawn == 2, "TOGETHER: the dead heir is never named; pawn 2 leads");
    check(g_s.leader == 2, "together: and leads");
    check(chron_count((uint8_t)EV_SUCCEEDED) == 1, "together: one succession recorded");
    check(g_s.run_over == (uint8_t)SIM_RUN_ON, "together: the run goes on");

    /* The leader and his only colonist die together: no heir, the run ends. */
    flat_world(at, 3);
    run(5);
    rally(1);
    (void)memset(g_seen, 0, sizeof g_seen);
    kill_together(0, 1);
    check(g_seen[SEV_SUCCEEDED] == 0u, "ALONE TOGETHER: nobody is named to lead");
    check(chron_count((uint8_t)EV_SUCCEEDED) == 0, "alone together: no succession recorded");
    check(g_seen[SEV_LEADER_DIED] == 1u, "alone together: one LEADER_DIED");
    check(g_s.run_over == (uint8_t)SIM_RUN_COLONY_FELL, "ALONE TOGETHER: the run is over");
    check(g_seen[SEV_COLONY_FELL] == 1u, "alone together: COLONY_FELL, once");
}

int main(void)
{
    (void)printf("  test_succession (the lead passes on; the run ends with the colony)\n");
    t_succession();
    t_all_die();
    t_heir_dies_too();
    if (fails != 0) {
        (void)printf("  test_succession: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_succession: ok\n");
    return 0;
}
