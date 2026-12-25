/* WHAT A GENERATED ISLAND ACTUALLY YIELDS, AND HOW FAR IT IS FROM THE WAKE.
 *
 * The chunk-overworld deferral says resource density does not scale with the
 * site; this is the instrument that says so in numbers rather than in one
 * played seed. It generates worlds, builds every island's map through the
 * shipped `worldgen_build`, and reports per-resource tile counts and the walk
 * from the leader's wake spot to the nearest of each.
 *
 * THE WALK IS A BFS OVER WALKABLE GROUND AT LOW WATER, four-directional, which
 * is the pathing's own connectivity. Water is not an obstacle in it because at
 * the site's own low the flats are ground -- the whole point of clay being in
 * the covered zone. A resource with no walk from the wake reads UNREACHABLE,
 * and that is a different failure from having none at all.
 *
 *   resprobe [islands] [seed0]       one line per island, plus a summary
 *   resprobe --summary [n] [seed0]   the summary only
 *   resprobe --floor [n] [seed0]     islands that fail the playability floor
 *   resprobe --kelp [n] [seed0]      kelp-shelf islands only: slick rock,
 *                                    earshot and the camp test
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "overworld.h"
#include "site.h"
#include "world.h"
#include "worldgen.h"

#define RES_N 6
enum { R_CLAY = 0, R_REED, R_WOOD, R_STONE, R_COCKLE, R_SAMPHIRE };
static const char *const RES_NAME[RES_N] = {
    "clay", "reed", "wood", "stone", "cockle", "samphire"
};

static world_t     g_world;
static overworld_t g_over;
static int32_t     g_q[WORLD_CELLS];
static int32_t     g_d[WORLD_CELLS];

static int is_res(const world_t *w, int i, int r)
{
    switch (r) {
    case R_CLAY:     return (w->kind[i] == (uint8_t)K_VEIN);
    case R_REED:     return (w->prop[i] == (uint8_t)PROP_REEDS);
    case R_WOOD:     return (w->prop[i] == (uint8_t)PROP_TREE);
    case R_STONE:    return (w->kind[i] == (uint8_t)K_WALL);
    case R_COCKLE:   return (w->prop[i] == (uint8_t)PROP_COCKLES);
    default:         return (w->prop[i] == (uint8_t)PROP_SAMPHIRE);
    }
}

/* Distance in steps from the leader's wake spot to every walkable tile.
 * A resource tile is not itself walkable (clay and rock are worked from
 * beside them), so the reported distance is to the nearest walkable
 * NEIGHBOUR of the resource, which is where a colonist stands to work it. */
static void walk_field(const world_t *w)
{
    int head = 0;
    int tail = 0;
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) { g_d[i] = -1; }
    if (w->spawn_n == 0u) { return; }
    g_d[w->spawn[0]] = 0;
    g_q[tail++] = w->spawn[0];
    while (head < tail) {
        int idx = (int)g_q[head++];
        int col = idx % WORLD_W;
        int row = idx / WORLD_W;
        int k;

        for (k = 0; k < 4; ++k) {
            int nc = col + ((k == 2) ? -1 : ((k == 3) ? 1 : 0));
            int nr = row + ((k == 0) ? -1 : ((k == 1) ? 1 : 0));
            int n;

            if ((nc < 0) || (nr < 0) || (nc >= WORLD_W) || (nr >= WORLD_H)) { continue; }
            n = world_idx(nc, nr);
            if (g_d[n] >= 0) { continue; }
            if (!world_is_walkable(w, n)) { continue; }
            g_d[n] = g_d[idx] + 1;
            g_q[tail++] = n;
        }
    }
}

/* The walk to the nearest tile of `r`: to the tile itself when it can be
 * stood on, otherwise to the best walkable neighbour. -1 when none is
 * reachable, -2 when the island holds none at all. */
static int nearest(const world_t *w, int r, int *count)
{
    int best = -1;
    int n    = 0;
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        int here = -1;
        int k;

        if (!is_res(w, i, r)) { continue; }
        n++;
        if (g_d[i] >= 0) { here = g_d[i]; }
        for (k = 0; k < 4; ++k) {
            int col = (i % WORLD_W) + ((k == 2) ? -1 : ((k == 3) ? 1 : 0));
            int row = (i / WORLD_W) + ((k == 0) ? -1 : ((k == 1) ? 1 : 0));
            int d;

            if ((col < 0) || (row < 0) || (col >= WORLD_W) || (row >= WORLD_H)) { continue; }
            d = (int)g_d[world_idx(col, row)];
            if ((d >= 0) && ((here < 0) || (d < here))) { here = d; }
        }
        if ((here >= 0) && ((best < 0) || (here < best))) { best = here; }
    }
    *count = n;
    return (n == 0) ? -2 : best;
}

/* Tiles that QUALIFY for each resource by ground alone -- the denominator the
 * density is a fraction of. Clay: floor in the covered zone. Reed: floor in
 * the occasional zone. Wood: floor in the prop window. Stone needs none (it
 * is the ground itself). */
static void qualify(const world_t *w, int *q_clay, int *q_reed, int *q_wood)
{
    worldgen_bands_t b;
    int i;

    worldgen_bands(w, &b);
    *q_clay = 0;
    *q_reed = 0;
    *q_wood = 0;
    for (i = 0; i < WORLD_CELLS; ++i) {
        uint16_t band = world_band(w, i);

        if (w->kind[i] == (uint8_t)K_SEA)  { continue; }
        if (w->kind[i] == (uint8_t)K_WALL) { continue; }
        if ((band >= b.clay_lo) && (band <= b.clay_hi)) { (*q_clay)++; }
        if ((band >= b.reed_lo) && (band <= b.reed_hi)) { (*q_reed)++; }
        if ((band > (uint16_t)w->site.tide_bands) &&
            (band < worldgen_rock_band(&w->site))) { (*q_wood)++; }
    }
}

int main(int argc, char **argv)
{
    int      want    = 200;
    uint32_t seed0   = 1u;
    int      verbose = 1;
    int      floor_only = 0;
    int      kelp_only = 0;
    int      kelp_met = 0;
    long     scanned = 0;
    int      argi    = 1;
    int      done    = 0;
    uint32_t seed;
    long     total[RES_N];
    long     total_d[RES_N];
    int      have_d[RES_N];
    int      min_c[RES_N];
    int      max_c[RES_N];
    int      zero[RES_N];
    int      unreach[RES_N];
    int      fails = 0;
    int      fail_bill = 0;
    int      fail_reach = 0;
    int      r;

    if ((argi < argc) && (strcmp(argv[argi], "--summary") == 0)) { verbose = 0; argi++; }
    if ((argi < argc) && (strcmp(argv[argi], "--floor") == 0))   { verbose = 0; floor_only = 1; argi++; }
    if ((argi < argc) && (strcmp(argv[argi], "--kelp") == 0))    { verbose = 0; kelp_only = 1; argi++; }
    if (argi < argc) { want  = (int)strtol(argv[argi++], NULL, 10); }
    if (argi < argc) { seed0 = (uint32_t)strtoul(argv[argi++], NULL, 10); }
    if ((want < 1) || (want > 100000)) { want = 200; }

    for (r = 0; r < RES_N; ++r) {
        total[r] = 0; total_d[r] = 0; have_d[r] = 0;
        min_c[r] = 1 << 30; max_c[r] = 0; zero[r] = 0; unreach[r] = 0;
    }
    if (verbose != 0) {
        (void)printf("world island relief range bands units floor high rock chan "
                     "land maxb regime  qclay qreed qwood  "
                     "clay reed wood stone cockle samph  dclay dreed dwood dstone\n");
    }
    for (seed = seed0; done < want; ++seed) {
        int isl;

        overworld_generate(&g_over, seed);
        for (isl = 0; (isl < (int)g_over.site_n) && (done < want); ++isl) {
            const site_t   *s = &g_over.site[isl];
            const region_t *rg = &g_over.region[g_over.place[isl].region];
            int c[RES_N];
            int d[RES_N];
            int qc;
            int qr;
            int qw;
            int nmax = 0;

            scanned++;
            if ((kelp_only != 0) && !site_kelp_shelf(s)) { continue; }
            arena_reset();
            if (!world_init(&g_world, s->seed)) { (void)printf("arena\n"); return 1; }
            if (world_set_site(&g_world, s, rg) != SITE_OK) { continue; }
            worldgen_build(&g_world);
            if (kelp_only != 0) {
                int slick = 0;
                int land  = 0;
                int met   = worldgen_floor_met(&g_world);
                int j;

                for (j = 0; j < WORLD_CELLS; ++j) {
                    if (world_slick_rock(&g_world, j)) { slick++; }
                    if (g_world.kind[j] != (uint8_t)K_SEA) { land++; }
                }
                if (met != 0) { kelp_met++; }
                (void)printf("kelp seed %u island %d relief %u range %u origin %s"
                             " slick %d of %d land  earshot %d  camp %s\n",
                             seed, isl, (unsigned)s->relief_m,
                             (unsigned)s->tide_range_m,
                             region_origin_name((region_origin_t)rg->origin),
                             slick, land, site_earshot(s),
                             (met != 0) ? "MET" : "FAILS");
            }
            walk_field(&g_world);
            qualify(&g_world, &qc, &qr, &qw);
            for (r = 0; r < RES_N; ++r) {
                d[r] = nearest(&g_world, r, &c[r]);
                total[r] += c[r];
                if (c[r] == 0)      { zero[r]++; }
                if (c[r] < min_c[r]) { min_c[r] = c[r]; }
                if (c[r] > max_c[r]) { max_c[r] = c[r]; }
                if (d[r] == -1)     { unreach[r]++; }
                if (d[r] >= 0)      { total_d[r] += d[r]; have_d[r]++; }
            }
            if (verbose != 0) {
                int nchan = 0;
                int nland = 0;
                int j;

                for (j = 0; j < WORLD_CELLS; ++j) {
                    if (g_world.chan[j] != 0u) { nchan++; }
                    if (g_world.kind[j] != (uint8_t)K_SEA) { nland++; }
                    if ((g_world.kind[j] != (uint8_t)K_SEA) &&
                        ((int)world_band(&g_world, j) > nmax)) {
                        nmax = (int)world_band(&g_world, j);
                    }
                }
                (void)printf("%5u %6d %6u %5u %5u %5u %5u %4u %4u %4d %4d %4d %6u  "
                             "%5d %5d %5d  "
                             "%4d %4d %4d %5d %6d %5d  %5d %5d %5d %6d\n",
                             seed, isl, (unsigned)s->relief_m,
                             (unsigned)s->tide_range_m,
                             (unsigned)world_band_count(&g_world),
                             (unsigned)site_band_units(s),
                             (unsigned)s->neap_floor_band,
                             (unsigned)s->neap_high_band,
                             (unsigned)worldgen_rock_band(s),
                             nchan, nland, nmax, (unsigned)s->tide_type,
                             qc, qr, qw,
                             c[R_CLAY], c[R_REED], c[R_WOOD], c[R_STONE],
                             c[R_COCKLE], c[R_SAMPHIRE],
                             d[R_CLAY], d[R_REED], d[R_WOOD], d[R_STONE]);
            }
            {
                /* THE FLOOR, BOTH CLAUSES. The bill in tiles: 4 trees at 3 wood
                 * each, 3 beds at 3 clay, 3 stands at 3 reed, 3 rock faces at
                 * one stone. Then the reach, read from the generator rather
                 * than recomputed here. */
                static const int need[RES_N] = { 3, 3, 4, 3, 0, 0 };
                uint16_t reach = 0u;
                uint16_t worst = 0u;
                int      short_of = 0;

                worldgen_floor_report(&reach, &worst);
                for (r = 0; r < 4; ++r) {
                    if ((c[r] < need[r]) || (d[r] < 0)) { short_of = 1; }
                }
                if (short_of != 0)   { fail_bill++; }
                if (worst > reach)   { fail_reach++; }
                if ((short_of != 0) || (worst > reach)) {
                    fails++;
                    if (floor_only != 0) {
                        (void)printf("FAIL seed %u island %d relief %u range %u"
                                     " bands %u  clay %d/%d reed %d/%d wood %d/%d"
                                     " stone %d/%d  reach %u worst %u\n",
                                     seed, isl, (unsigned)s->relief_m,
                                     (unsigned)s->tide_range_m,
                                     (unsigned)world_band_count(&g_world),
                                     c[R_CLAY], d[R_CLAY], c[R_REED], d[R_REED],
                                     c[R_WOOD], d[R_WOOD], c[R_STONE], d[R_STONE],
                                     (unsigned)reach, (unsigned)worst);
                    }
                }
            }
            done++;
        }
    }
    (void)printf("\n%d islands from seeds %u.. (%ld scanned)\n", done, seed0, scanned);
    if (kelp_only != 0) {
        (void)printf("kelp: %d of %d kelp-shelf islands meet the camp test\n",
                     kelp_met, done);
    }
    (void)printf("resource     total    mean    min    max  none  unreachable  mean walk\n");
    for (r = 0; r < RES_N; ++r) {
        (void)printf("%-10s %8ld %7ld %6d %6d %5d %12d %10ld\n",
                     RES_NAME[r], total[r], total[r] / (long)done,
                     min_c[r], max_c[r], zero[r], unreach[r],
                     (have_d[r] > 0) ? (total_d[r] / (long)have_d[r]) : -1L);
    }
    (void)printf("floor: %d of %d islands fail -- %d short of the bill, "
                 "%d out of reach of it\n", fails, done, fail_bill, fail_reach);
    return 0;
}
