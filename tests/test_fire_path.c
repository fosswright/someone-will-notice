/* Colonists do not walk through a burning fire when a way round exists, and
 * still cross one that sits in the only way through.
 *
 * The arena is carved by hand (a floor box in the middle of whatever worldgen
 * made) so "a way round" and "no way round" are constructed, not hoped for. */

#include <stdio.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "sim.h"
#include "world.h"
#include "worldgen.h"

#define TEST_CHRON_PATH "build/host/test_fire_path.chron"
#define BOX_C 40
#define BOX_R 40
#define BOX_W 9
#define BOX_H 5

static sim_profile_t g_prof;

static int fail(const char *what)
{
    (void)printf("    FAIL: %s\n", what);
    return 1;
}

/* A floor box with walls all round it; `open_rows` says which rows stay floor
 * (all of them for a field, only the middle one for a corridor). */
static void carve(world_t *w, int corridor_only)
{
    int c;
    int r;

    for (r = BOX_R - 1; r <= BOX_R + BOX_H; ++r) {
        for (c = BOX_C - 1; c <= BOX_C + BOX_W; ++c) {
            int idx = world_idx(c, r);
            int in  = (c >= BOX_C) && (c < BOX_C + BOX_W) && (r >= BOX_R) && (r < BOX_R + BOX_H);

            if (in && corridor_only && (r != (BOX_R + 2))) { in = 0; }
            w->kind[idx] = (uint8_t)(in ? K_FLOOR : K_WALL);
        }
    }
}

static int on_path(const path_t *p, int tile)
{
    int i;

    for (i = 0; i < p->len; ++i) { if (p->step[i] == tile) { return 1; } }
    return 0;
}

static int check_paths(world_t *w)
{
    static path_t p;
    int mid_r = BOX_R + 2;
    int a = world_idx(BOX_C, mid_r);
    int b = world_idx(BOX_C + BOX_W - 1, mid_r);
    int32_t fire = (int32_t)world_idx(BOX_C + 4, mid_r);

    carve(w, 0);
    path_set_fires(&fire, 1);
    if (!path_find(w, a, b, &p)) { return fail("open field: no path"); }
    if (on_path(&p, (int)fire))  { return fail("open field: route crosses the fire"); }
    if (p.len != (BOX_W - 1) + 2) { return fail("open field: detour is not the short one"); }

    carve(w, 1);
    if (!path_find(w, a, b, &p)) { return fail("corridor: fire stranded the route"); }
    if (!on_path(&p, (int)fire)) { return fail("corridor: route does not cross the fire"); }
    if (p.len != (BOX_W - 1)) { return fail("corridor: wrong length"); }

    path_set_fires(&fire, 0);
    carve(w, 0);
    if (!path_find(w, a, b, &p) || (p.len != (BOX_W - 1))) { return fail("no fire: not straight"); }
    return 0;
}

/* A fire lit after the route was drawn: the pawn turns off it. */
static int check_lit_mid_route(sim_t *sim, world_t *w)
{
    int     mid_r = BOX_R + 2;
    int     t;
    int     c;
    pawn_t *pw = &sim->pawn[1];

    carve(w, 0);
    pw->tile = (int32_t)world_idx(BOX_C, mid_r);
    pw->prev_tile = pw->tile;
    pw->move_wait = 0u;
    pw->step = 0;
    pw->path.len = BOX_W - 1;
    for (c = 1; c < BOX_W; ++c) { pw->path.step[c - 1] = (int32_t)world_idx(BOX_C + c, mid_r); }
    sim->fire.tile = (int32_t)world_idx(BOX_C + 4, mid_r);
    sim->fire.fuel = 5000u;
    for (t = 0; t < 120; ++t) {
        sim_tick(sim, w, &g_prof);
        if (pw->tile == sim->fire.tile) { return fail("mid-route: pawn stepped onto the fire"); }
        if (pw->path.len == 0) { break; }
    }
    return 0;
}

int main(void)
{
    static world_t world;
    static sim_t   sim;
    int            rc;

    arena_reset();
    if (!world_init(&world, 1234u)) { return fail("world_init"); }
    if (!conn_init() || !path_init() || !chron_init()) { return fail("conn/path init"); }
    worldgen_build(&world);
    conn_rebuild(&world);
    if (!sim_init(&sim, &world, TEST_CHRON_PATH)) { return fail("sim_init"); }

    rc = check_paths(&world);
    if (rc == 0) { rc = check_lit_mid_route(&sim, &world); }
    if (rc == 0) { (void)printf("test_fire_path: OK\n"); }
    return rc;
}
