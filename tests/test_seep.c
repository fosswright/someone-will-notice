/* A SEEP THE SEA GETS INTO, AND WHETHER IT EVER DOES.
 *
 * The whole tension is that the nearest water may be the water you cannot
 * drink -- a seep one band below the spring high, spoiled by the sea for
 * `SIM_SEEP_CLEAR_TIDES` (2) high tides after it leaves. That
 * tension was once unreachable on dry land: `seeps_at_high_water` sampled the
 * seep at the exact tick `world->tide.dir` turns, and the tide model puts the
 * waterline one tick BEHIND that turn for the top band -- `target_waterline`
 * reaches the spring high exactly at the turn, and `step_waterline` reads the
 * phase before it advances, so the rise to the top band starts the tick
 * AFTER the turn already sampled dry. A seep at that band was never wet at
 * the one instant anybody asked.
 *
 * THIS FILE BUILDS THAT EXACT INSTANT ON PURPOSE. A short corridor at band
 * `tide_bands - 1` runs from the open sea to one tile, far enough in that the
 * flood front (`TIDE_EDGE_TICKS` a tile) takes real ticks to arrive, and
 * close enough that it always arrives before the band empties again. Case 1
 * demonstrates the race the old code lost: dry at the turn, wet a dozen
 * ticks later. Case 2 covers spoiling and clearing together -- spoiled once
 * touched, clear two high tides on, and a seep above the spring high never
 * touched at all. Case 3 is the regression: a save landing inside the race
 * must not forget the touch. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "site.h"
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

static void run(int ticks)
{
    sim_profile_t prof;
    int           t;

    (void)memset(&prof, 0, sizeof prof);
    for (t = 0; t < ticks; ++t) {
        sim_tick(&g_s, &g_w, &prof);
    }
}

static int tile(int col, int row) { return world_idx(col, row); }

/* The shipped marks (`site.c`): neap floor 3, neap high 6, spring high 8. */
#define TOP_BAND      7u   /* one below the spring high (8): the spoiling window */
#define SAFE_BAND     9u   /* one above the spring high: the clear floor */
#define DRY_BAND     20u   /* the rest of the island: never wet at all */
#define CH_ROW       50
#define CH_C0         2    /* first interior column, against the sea margin */
#define CH_LEN       10    /* tiles the front must cross to reach the seep */
#define SEEP_COL     (CH_C0 + CH_LEN - 1)
#define TEST_CYCLE   ((uint16_t)SITE_CYCLE_TICKS_MIN)

/* A flat island, dry everywhere, with ONE CORRIDOR at `TOP_BAND` running
 * inland from the open sea at row `CH_ROW` to the seep at its far end. */
static void seep_world(void)
{
    int i;
    int c;

    arena_reset();
    check(world_init(&g_w, 9001u), "seep: world allocates");
    check(conn_init() && path_init() && chron_init(), "seep: subsystems allocate");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_w);
    g_w.site.cycle_ticks    = TEST_CYCLE;
    g_w.site.tide_type      = (uint8_t)SITE_TIDE_SEMIDIURNAL;
    g_w.site.spring_period  = site_spring_period(&g_w.site);
    check(site_check(&g_w.site) == SITE_OK, "seep: the shortened site is still a place");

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
        g_w.strand[i]   = 0u;
        g_w.prop[i]     = (uint8_t)PROP_NONE;
        g_w.wet[i]      = 0u;
        world_set_band(&g_w, i, DRY_BAND);
    }
    for (c = CH_C0; c < CH_C0 + CH_LEN; ++c) {
        world_set_band(&g_w, tile(c, CH_ROW), TOP_BAND);
    }
    g_w.spawn_n = 0u;
    vis_clear(g_w.vis);

    /* THE SEEP, AT THE CORRIDOR'S FAR END -- the tile the front reaches
     * last, so this case is about the arrival, not the departure. */
    g_w.seep_n           = 1u;
    g_w.seep[0]           = (int32_t)tile(SEEP_COL, CH_ROW);
    g_w.seep_spoil[0]     = 0u;
    g_w.seep_touched[0]   = 0u;

    g_w.kind[tile(WORLD_MARGIN + 1, WORLD_MARGIN + 1)] = (uint8_t)K_PAWN;
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, NULL), "seep: sim_init");
    sim_set_leader(&g_s, 0);
    g_s.pawn[0].tile      = (int32_t)tile(WORLD_MARGIN + 1, WORLD_MARGIN + 1);
    g_s.pawn[0].wake_tile = g_s.pawn[0].tile;
    tide_init(&g_w);
}

static int seep_tile(void) { return tile(SEEP_COL, CH_ROW); }

/* ---- 1. THE RACE: dry at the turn, wet on the ticks around it ----------- */

static void t_race(void)
{
    int saw_wet = 0;
    int saw_dry_after = 0;
    int t;

    seep_world();
    check(g_w.tide.dir == 1, "race: starts rising");

    /* Run to the exact tick the tide turns -- the instant the old check
     * sampled and nothing else. */
    run(1500);
    check(g_w.tide.dir == -1, "race: the turn has happened");
    check(world_water_depth(&g_w, seep_tile()) == 0u,
          "RACE: at the turn itself the seep is dry -- the old check's blind spot");
    check(g_w.seep_touched[0] == 0u, "race: nothing has touched it yet either");

    /* The front needs CH_LEN-1 layers at TIDE_EDGE_TICKS apiece to reach the
     * far end once the top band opens (measured: tick 1583), and the band
     * holds until the schedule calls for the next one down (measured: tick
     * 1801, an unpaced instant drain). 350 ticks clears both with room. */
    for (t = 0; t < 350; ++t) {
        run(1);
        if (world_water_depth(&g_w, seep_tile()) != 0u) { saw_wet = 1; }
        if ((saw_wet != 0) && (world_water_depth(&g_w, seep_tile()) == 0u)) {
            saw_dry_after = 1;
        }
    }
    check(saw_wet != 0, "RACE: the front does reach it before the band empties");
    check(saw_dry_after != 0, "race: and the ebb (unpaced) drains it again just as fast");
    check(g_w.seep_touched[0] != 0u,
          "RACE: the touch survived the ebb -- this is what the earlier version lacked");
    (void)printf("    race: dry at the turn (tick 1500), wet within 350 ticks, "
                 "touched=%u after\n", (unsigned)g_w.seep_touched[0]);
}

/* ---- 2. spoiled once touched, clear two high tides on -------------------- */

static void t_spoil_and_clear(void)
{
    seep_world();
    check(sim_seep_drinkable(&g_w, 0), "spoil: drinkable at the start");

    /* The first spring high (tick 1500) touches it during the plateau but
     * cannot spoil it until the NEXT high water consumes the touch -- that
     * next high is tick 4500, a full TEST_CYCLE on. */
    run(3000);
    check(g_w.seep_spoil[0] == 0u,
          "spoil: not yet -- the touch has not met a high-water check");
    check(g_w.seep_touched[0] != 0u, "spoil: but the touch is held, waiting");

    run(1500);   /* tick 4500: the second high water, and the touch is spent */
    check(g_w.seep_spoil[0] == (uint8_t)SIM_SEEP_CLEAR_TIDES,
          "SPOILED -- the sea reached it, even though the turn itself was dry");
    check(!sim_seep_drinkable(&g_w, 0), "and undrinkable while it is");
    check(g_w.seep_touched[0] == 0u, "spoil: the touch is consumed, not carried again");

    run(3000);   /* tick 7500: a third high, no spring in between (period 7) */
    check(g_w.seep_spoil[0] == 1u, "spoil: one high tide of salt gone");
    check(!sim_seep_drinkable(&g_w, 0), "spoil: still short of clear");

    run(3000);   /* tick 10500: the fourth high */
    check(g_w.seep_spoil[0] == 0u,
          "CLEAR -- two high tides after the water left, as specified");
    check(sim_seep_drinkable(&g_w, 0), "and drinkable again");
    (void)printf("    spoil: set at tick 4500, clear at tick 10500 -- two high "
                 "tides, as specified\n");
}

/* A SEEP ABOVE THE SPRING HIGH IS NEVER TOUCHED AT ALL. Same island,
 * the seep moved one band clear of the top of the corridor's reach. */
static void t_floor_seep_never_spoils(void)
{
    int t;

    seep_world();
    world_set_band(&g_w, seep_tile(), SAFE_BAND);
    conn_rebuild(&g_w);
    check(sim_seep_drinkable(&g_w, 0), "floor: drinkable at the start");

    for (t = 0; t < 4; ++t) { run(3000); }   /* four high tides, one a spring */
    check(g_w.seep_spoil[0] == 0u,
          "a seep above the spring high is never spoiled");
    check(g_w.seep_touched[0] == 0u, "floor: and never even touched");
    check(sim_seep_drinkable(&g_w, 0), "the floor's water stays reliable");
}

/* ---- 3. regression: a save must not forget the touch -------------------- */

static void t_save_mid_race(void)
{
    uint32_t h0;
    uint32_t gen = 0u;

    seep_world();
    run(1500);                       /* the turn: dry, untouched */
    run(90);                         /* measured: wet from tick 1583 to 1800 */
    check(world_water_depth(&g_w, seep_tile()) != 0u,
          "save: PRECONDITION -- caught wet, mid-race");
    h0 = sim_hash(&g_s, &g_w);
    check(save_write(&g_w, &g_s, "build/test_seep.sav", 1u) == SAVE_OK,
          "save: written mid-race");

    g_w.seep_touched[0] = 0u;   /* corrupted, so the read below has to fix it */
    check(save_read(&g_w, &g_s, "build/test_seep.sav", &gen) == SAVE_OK,
          "save: read back");
    conn_rebuild(&g_w);
    check(g_w.seep_touched[0] != 0u,
          "the touch survives the save -- it rides seep_spoil's spare bit");
    check(sim_hash(&g_s, &g_w) == h0, "save: the hash is the same colony");

    run(2910);   /* to tick 4500: the high water that spends the touch */
    check(g_w.seep_spoil[0] == (uint8_t)SIM_SEEP_CLEAR_TIDES,
          "a colony resumed mid-race still spoils on schedule");
    (void)remove("build/test_seep.sav");
}

int main(void)
{
    (void)printf(":: the seep the sea gets into\n");
    t_race();
    t_spoil_and_clear();
    t_floor_seep_never_spoils();
    t_save_mid_race();
    if (fails != 0) { (void)printf("    %d FAILED\n", fails); return 1; }
    (void)printf("    ok\n");
    return 0;
}
