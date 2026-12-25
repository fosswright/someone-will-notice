/* A SAVE TAKEN MID-RUN MUST NOT CHANGE THE RUN.
 *
 * Run a playtest world straight to tick N with no input. Then build it again,
 * run to about N/2, save, build a fresh world, load, and run on to N. The two
 * must end on the same hash, and two loads of one save must run on alike.
 * State the save does not carry, or carries wrong, shows up here as a
 * divergence, on a real generated island rather than a fixture.
 *
 * THE SAVE IS TAKEN WHEN NOBODY IS MID-WALK. The save does not carry paths
 * (see save.h): a walker re-plans on load and may take another route,
 * which is by design, not hidden state. Seed 27 at tick 6,000
 * diverges on the first tick after the load for exactly that reason. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "overworld.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "site.h"
#include "world.h"
#include "worldgen.h"

#define SAVE_TMP  "build/test_saveload.sav"
#define CHRON     "build/test_saveload.chron"
#define RUN_TICKS 12000u   /* one day: the save lands at dusk, the load runs the night */
#define STILL_WAIT 2000u   /* how long past N/2 to look for a tick with nobody walking */

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

static world_t g_w;
static sim_t   g_s;

/* The world as the game's `world_start` builds it for (seed, island). */
static int build(uint32_t seed, int island)
{
    int home;

    arena_reset();
    if (!world_init(&g_w, seed)) { return 0; }
    overworld_generate(&g_w.over, seed);
    home = (island >= 0) ? island : (int)overworld_drop(&g_w.over, seed);
    overworld_know_from(&g_w.over, (uint16_t)home, 0u);
    if (world_set_site(&g_w, &g_w.over.site[home],
                       &g_w.over.region[g_w.over.place[home].region]) != SITE_OK) {
        return 0;
    }
    if (!conn_init() || !path_init() || !chron_init()) { return 0; }
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_w);
    conn_rebuild(&g_w);
    if (!sim_init(&g_s, &g_w, CHRON)) { return 0; }
    sim_set_leader(&g_s, 0);
    return 1;
}

static void run_to(uint32_t tick)
{
    sim_profile_t prof;
    sim_event_t   e;

    while (g_s.tick < tick) {
        (void)memset(&prof, 0, sizeof prof);
        sim_tick(&g_s, &g_w, &prof);
        while (sim_events_pop(&g_s.bus, &e)) { }
    }
}

static void one(uint32_t seed, int island)
{
    uint32_t straight;
    uint32_t at_save;
    uint32_t at_load;
    uint32_t resumed;
    uint32_t again;
    uint32_t saved_at;
    int      walking = 1;
    int      p;
    char     what[96];

    check(build(seed, island), "build: the world starts");
    run_to(RUN_TICKS);
    straight = sim_hash(&g_s, &g_w);

    check(build(seed, island), "build: again");
    run_to(RUN_TICKS / 2u);
    while ((walking != 0) && (g_s.tick < (RUN_TICKS / 2u) + STILL_WAIT)) {
        walking = 0;
        for (p = 0; p < g_s.pawn_n; ++p) {
            if ((g_s.pawn[p].alive != 0u) && (g_s.pawn[p].path.len > 0)) { walking++; }
        }
        if (walking != 0) { run_to(g_s.tick + 1u); }
    }
    check(walking == 0, "PRECONDITION: a tick with nobody mid-walk to save on");
    at_save = sim_hash(&g_s, &g_w);
    saved_at = g_s.tick;
    check(save_write(&g_w, &g_s, SAVE_TMP, 1u) == SAVE_OK, "save: written mid-run");

    check(build(seed, island), "build: a fresh world to load into");
    check(save_read(&g_w, &g_s, SAVE_TMP, NULL) == SAVE_OK, "load: read back");
    conn_rebuild(&g_w);
    at_load = sim_hash(&g_s, &g_w);
    run_to(RUN_TICKS);
    resumed = sim_hash(&g_s, &g_w);

    check(build(seed, island), "build: a second world to load into");
    check(save_read(&g_w, &g_s, SAVE_TMP, NULL) == SAVE_OK, "load: read back again");
    conn_rebuild(&g_w);
    run_to(RUN_TICKS);
    again = sim_hash(&g_s, &g_w);

    (void)printf("    saveload: seed %u island %d  at save %08X load %08X  "
                 "saved at %u  tick %u straight %08X resumed %08X again %08X\n",
                 (unsigned)seed, island, (unsigned)at_save, (unsigned)at_load,
                 (unsigned)saved_at, (unsigned)RUN_TICKS, (unsigned)straight,
                 (unsigned)resumed, (unsigned)again);
    (void)snprintf(what, sizeof what, "seed %u island %d: the load is the state saved",
                   (unsigned)seed, island);
    check(at_save == at_load, what);
    (void)snprintf(what, sizeof what, "seed %u island %d: a load runs on the same way twice",
                   (unsigned)seed, island);
    check(resumed == again, what);
    (void)snprintf(what, sizeof what, "seed %u island %d: a mid-run save changes nothing",
                   (unsigned)seed, island);
    check(straight == resumed, what);
}

/* AN OLD SAVE KEEPS ITS OLD TIDE. A colony saved before the tide drifted holds
 * a site whose cycle is 6,000 and a run that began at low water at tick 0. That
 * record is what the water reads, so the file goes on playing the tide it was
 * written under: same turns, same springs, same goal, and a save and load in
 * the middle changes nothing. */
#define OLD_CYCLE 6000u

static int build_old(uint32_t seed, int island)
{
    if (!build(seed, island)) { return 0; }
    g_w.site.cycle_ticks     = (uint16_t)OLD_CYCLE;
    g_w.site.spring_period   = site_spring_period(&g_w.site);
    g_w.region.cycle_ticks   = (uint16_t)OLD_CYCLE;
    g_w.region.spring_period = g_w.site.spring_period;
    (void)memset(&g_w.tide, 0, sizeof g_w.tide);
    g_w.tide.dir = 1;
    (void)memset(g_w.wet, 0, (size_t)WORLD_CELLS);
    g_w.moon = 0u;
    g_s.spring_highs = 0u;
    return 1;
}

static void old_tide(uint32_t seed, int island)
{
    uint32_t straight;
    uint32_t resumed;

    check(build_old(seed, island), "old tide: the world starts");
    run_to(26000u);
    straight = sim_hash(&g_s, &g_w);
    check((g_w.tide.cycle == 4u) && (g_w.tide.phase == 2000u),
          "old tide: 6,000 ticks a cycle, from low water at tick 0");
    check(g_s.spring_highs == 2u, "old tide: the springs at cycles 0 and 3");

    check(build_old(seed, island), "old tide: again");
    run_to(13000u);
    check(save_write(&g_w, &g_s, SAVE_TMP, 1u) == SAVE_OK, "old tide: saved");
    check(build(seed, island), "old tide: a fresh, drifting world to load into");
    check(g_w.site.cycle_ticks == (uint16_t)6210u, "old tide: today's own site drifts");
    check(save_read(&g_w, &g_s, SAVE_TMP, NULL) == SAVE_OK, "old tide: loaded");
    conn_rebuild(&g_w);
    check((g_w.site.cycle_ticks == (uint16_t)OLD_CYCLE) &&
              (g_w.region.cycle_ticks == (uint16_t)OLD_CYCLE),
          "old tide: the file's cycle is the one in force");
    check((g_w.tide.cycle == 2u) && (g_w.tide.phase == 1000u),
          "old tide: its place in the cycle is the one it saved");
    check(sim_first_spring_high_tick(&g_w) == 3000u, "old tide: first spring high at 3,000");
    check(sim_goal_spring_tick(&g_w) == 21000u, "old tide: the goal spring at 21,000");
    run_to(26000u);
    resumed = sim_hash(&g_s, &g_w);
    (void)printf("    old tide: seed %u island %d straight %08X resumed %08X\n",
                 (unsigned)seed, island, (unsigned)straight, (unsigned)resumed);
    check(straight == resumed, "old tide: the load plays on as the run would have");
    check((g_w.tide.cycle == 4u) && (g_w.tide.phase == 2000u), "old tide: and still on 6,000");
}

int main(void)
{
    (void)printf("  test_saveload\n");
    one(7u, -1);
    one(27u, -1);
    one(7u, 0);
    old_tide(7u, -1);
    old_tide(27u, -1);
    if (fails != 0) {
        (void)printf("  test_saveload: %d failed\n", fails);
        return 1;
    }
    return 0;
}
