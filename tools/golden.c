/* THE STORED HASH PER WORLD. Each world the playtests played is built as the
 * game builds it and run GOLDEN_TICKS with no input; one line per world. The
 * gate diffs this against tests/golden.txt, so any change to what the sim
 * does shows up as a changed hash. It says THAT something moved, not what:
 * regenerating is `make golden`, and the diff is reviewed like code. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "overworld.h"
#include "path.h"
#include "sim.h"
#include "site.h"
#include "world.h"
#include "worldgen.h"

/* One full day: dusk, the evening, the sleep block and the forced wake. */
#define GOLDEN_TICKS 12000u

static world_t g_w;
static sim_t   g_s;

static const struct { uint32_t seed; int island; } WORLDS[] = {
    { 7u, -1 },    /* first_tide, relay, fire */
    { 27u, -1 },   /* way_home, drown */
    { 7u, 0 },     /* mixed_coast */
    { 218u, -1 },  /* rally, the shot smoke */
};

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
    if (!sim_init(&g_s, &g_w, "build/golden.chron")) { return 0; }
    sim_set_leader(&g_s, 0);
    return 1;
}

int main(void)
{
    size_t k;

    for (k = 0; k < sizeof WORLDS / sizeof WORLDS[0]; ++k) {
        sim_profile_t prof;
        sim_event_t   e;

        if (!build(WORLDS[k].seed, WORLDS[k].island)) {
            (void)printf("golden: seed %u island %d did not build\n",
                         (unsigned)WORLDS[k].seed, WORLDS[k].island);
            return 1;
        }
        while (g_s.tick < GOLDEN_TICKS) {
            (void)memset(&prof, 0, sizeof prof);
            sim_tick(&g_s, &g_w, &prof);
            while (sim_events_pop(&g_s.bus, &e)) { }
        }
        (void)printf("seed %u island %d ticks %u sim %08X world %08X\n",
                     (unsigned)WORLDS[k].seed, WORLDS[k].island,
                     (unsigned)GOLDEN_TICKS, (unsigned)sim_hash(&g_s, &g_w),
                     (unsigned)world_hash(&g_w));
    }
    return 0;
}
