/* HOW FAR THE FLATS ARE FROM SAFETY, AND WHAT DECIDES IT.
 *
 * The regression to guard is a sentence: "no tile the tide covers is more
 * than SEVEN tiles from ground the spring tide never reaches". That is the
 * whole of the tide's pressure, and it was first measured over eight worlds by
 * hand. This is the instrument that measures it over thousands, and -- the part that matters for a FIX rather than a
 * finding -- reports it BROKEN DOWN BY SITE CHARACTER, so the question
 * "what actually controls it" has an answer with numbers on it.
 *
 * THE TWO SETS, and they are the sim's own predicates rather than a second
 * description of them:
 *
 *   SAFETY   `sim_spring_reaches` is `band < tide_bands`, so safe ground is
 *            `band >= tide_bands`. That is what the warning bell walks to,
 *            what the camp rule refuses to build below, and what the
 *            harness's `home()` heads for.
 *   DANGER   walkable ground the spring high floods, taken through
 *            `tide_water_reaches` so a pocket the sea cannot FLOW onto is not
 *            counted. The DEEP subset adds `WORLD_WATER_BLOCKS_AT` bands of
 *            cover ("two bands over his head") -- the depth that actually
 *            kills.
 *
 * THE DISTANCE IS A BFS OVER GROUND AT LOW WATER, four-directional, from every
 * safe tile at once: the retreat walks home over ground, and what the flood
 * takes first is the low ground it is walking off. A danger tile with no walk
 * to safety at all reads UNREACHABLE and is counted apart -- that is a
 * different island from a far one.
 *
 *   flatsprobe [islands] [seed0]           one line per island, plus summaries
 *   flatsprobe --summary [n] [seed0]       the summaries only
 *   flatsprobe --deep [n] [seed0]          the drownable subset drives the cuts
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "overworld.h"
#include "site.h"
#include "tide.h"
#include "world.h"
#include "worldgen.h"

/* THE TARGET: flats ground far
 * enough from safety that a colonist working there can be cut off and drowned
 * while the player watches. Fifteen tiles is about one step of an ordinary
 * site's tide at a walk, there and no back. */
#define FAR_TILES 15

static world_t     g_world;
static overworld_t g_over;
static int32_t     g_q[WORLD_CELLS];
static int32_t     g_d[WORLD_CELLS];
static uint8_t     g_wet[WORLD_CELLS];
static int16_t     g_dc[WORLD_CELLS];

/* Distance from the nearest SAFE tile to every walkable tile, over walkable
 * ground. Multi-source, so one pass answers every danger tile. */
static void safety_field(const world_t *w)
{
    int head = 0;
    int tail = 0;
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        g_d[i] = -1;
        if (!world_is_walkable(w, i)) { continue; }
        if (world_band(w, i) < (uint16_t)w->site.tide_bands) { continue; }
        g_d[i] = 0;
        g_q[tail] = (int32_t)i;
        tail++;
    }
    while (head < tail) {
        int idx = (int)g_q[head];
        int col = idx % WORLD_W;
        int row = idx / WORLD_W;
        int k;

        head++;
        for (k = 0; k < 4; ++k) {
            int nc = col + ((k == 2) ? -1 : ((k == 3) ? 1 : 0));
            int nr = row + ((k == 0) ? -1 : ((k == 1) ? 1 : 0));
            int n;

            if ((nc < 0) || (nr < 0) || (nc >= WORLD_W) || (nr >= WORLD_H)) { continue; }
            n = world_idx(nc, nr);
            if (g_d[n] >= 0)               { continue; }
            if (!world_is_walkable(w, n))  { continue; }
            g_d[n] = g_d[idx] + 1;
            g_q[tail] = (int32_t)n;
            tail++;
        }
    }
}

/* Tiles of land within TW_LEVEE_R of a creek, as a share of land: the levee's
 * own footprint, which is the hypothesis this probe exists to test. */
static void chan_distance(const world_t *w)
{
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        g_dc[i] = (w->chan[i] != 0u) ? (int16_t)0 : (int16_t)30000;
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;
        int up  = (row > 0) ? (g_dc[i - WORLD_W] + 1) : 30000;
        int lf  = (col > 0) ? (g_dc[i - 1] + 1) : 30000;

        if (up < g_dc[i]) { g_dc[i] = (int16_t)up; }
        if (lf < g_dc[i]) { g_dc[i] = (int16_t)lf; }
    }
    for (i = WORLD_CELLS - 1; i >= 0; --i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;
        int dn  = (row < (WORLD_H - 1)) ? (g_dc[i + WORLD_W] + 1) : 30000;
        int rt  = (col < (WORLD_W - 1)) ? (g_dc[i + 1] + 1) : 30000;

        if (dn < g_dc[i]) { g_dc[i] = (int16_t)dn; }
        if (rt < g_dc[i]) { g_dc[i] = (int16_t)rt; }
    }
}

typedef struct {
    int n_cover;     /* walkable ground the spring high floods */
    int n_deep;      /* ... two bands under it: the drowning depth */
    int n_far;       /* cover tiles FAR_TILES or more from safety */
    int n_deep_far;
    int unreach;     /* cover tiles with no walk to safety at all */
    int d_max;
    int d_p50;
    int d_p90;
    int n_chan;
    int n_land;
    int levee;       /* land within TW_LEVEE_R of a creek */
} flats_t;

static int g_hist[512];

static int pct(int total, int want_pct)
{
    int seen = 0;
    int need = (total * want_pct) / 100;
    int b;

    for (b = 0; b < 512; ++b) {
        seen += g_hist[b];
        if (seen > need) { return b; }
    }
    return 511;
}

static void measure(const world_t *w, flats_t *f)
{
    int i;

    (void)memset(f, 0, sizeof *f);
    (void)memset(g_hist, 0, sizeof g_hist);
    safety_field(w);
    chan_distance(w);
    tide_water_reaches(w, (uint8_t)w->site.tide_bands, g_wet);
    for (i = 0; i < WORLD_CELLS; ++i) {
        uint16_t band;
        int      deep;
        int      d;

        if (w->kind[i] == (uint8_t)K_SEA) { continue; }
        f->n_land++;
        if (w->chan[i] != 0u)             { f->n_chan++; }
        if (g_dc[i] < TW_LEVEE_R)         { f->levee++; }
        if (!world_is_walkable(w, i))     { continue; }
        band = world_band(w, i);
        if (band >= (uint16_t)w->site.tide_bands) { continue; }
        if (g_wet[i] == 0u)                       { continue; }
        f->n_cover++;
        deep = (((unsigned)band + WORLD_WATER_BLOCKS_AT) <=
                (unsigned)w->site.tide_bands) ? 1 : 0;
        if (deep != 0) { f->n_deep++; }
        d = (int)g_d[i];
        if (d < 0) { f->unreach++; continue; }
        if (d > 511) { d = 511; }
        g_hist[d]++;
        if (d > f->d_max) { f->d_max = d; }
        if (d >= FAR_TILES) {
            f->n_far++;
            if (deep != 0) { f->n_deep_far++; }
        }
    }
    {
        int n = f->n_cover - f->unreach;

        f->d_p50 = (n > 0) ? pct(n, 50) : 0;
        f->d_p90 = (n > 0) ? pct(n, 90) : 0;
    }
}

/* ---- the summaries ------------------------------------------------------ */

typedef struct {
    const char *name;
    int         islands;
    int         dangerous;   /* islands with a cover tile FAR_TILES+ out */
    long        d_max_sum;
    int         d_max_worst;
    long        far_sum;
    long        cover_sum;
} group_t;

static void group_add(group_t *g, const flats_t *f)
{
    g->islands++;
    if (f->n_far > 0) { g->dangerous++; }
    g->d_max_sum += f->d_max;
    if (f->d_max > g->d_max_worst) { g->d_max_worst = f->d_max; }
    g->far_sum   += f->n_far;
    g->cover_sum += f->n_cover;
}

static void group_print(const group_t *g)
{
    if (g->islands == 0) {
        (void)printf("  %-18s      -\n", g->name);
        return;
    }
    (void)printf("  %-18s %6d %8d (%3d%%) %8ld %6d %10ld %9ld\n",
                 g->name, g->islands, g->dangerous,
                 (g->dangerous * 100) / g->islands,
                 g->d_max_sum / g->islands, g->d_max_worst,
                 g->cover_sum / g->islands, g->far_sum / g->islands);
}

static void group_head(const char *what)
{
    (void)printf("%s\n  %-18s %6s %8s %6s %8s %6s %10s %9s\n", what,
                 "group", "islands", "dangerous", "", "mean max",
                 "worst", "mean cover", "mean far");
}

#define G_RELIEF 3
#define G_RANGE  4
#define G_BASIN  SITE_BASIN_COUNT
#define G_LEVEE  4
#define G_CHAN   4

static group_t g_relief[G_RELIEF];
static group_t g_range[G_RANGE];
static group_t g_basin[G_BASIN];
static group_t g_levee[G_LEVEE];
static group_t g_chan[G_CHAN];
static group_t g_all;

static const char *const RELIEF_NAME[G_RELIEF] = { "flat", "low", "high" };
static const char *const RANGE_NAME[G_RANGE] = {
    "micro 1-2m", "meso 3-4m", "macro 5-6m", "hyper 7m+"
};
static const char *const LEVEE_NAME[G_LEVEE] = {
    "levee <25%", "levee 25-50%", "levee 50-75%", "levee 75%+"
};
static const char *const CHAN_NAME[G_CHAN] = {
    "creek <2%", "creek 2-4%", "creek 4-6%", "creek 6%+"
};

static int range_bucket(unsigned m)
{
    if (m <= 2u) { return 0; }
    if (m <= 4u) { return 1; }
    if (m <= 6u) { return 2; }
    return 3;
}

static int share_bucket(int part, int whole, int step_pct, int n)
{
    int b = (whole > 0) ? (((part * 100) / whole) / step_pct) : 0;

    return (b >= n) ? (n - 1) : b;
}

static void groups_init(void)
{
    int i;

    (void)memset(g_relief, 0, sizeof g_relief);
    (void)memset(g_range, 0, sizeof g_range);
    (void)memset(g_basin, 0, sizeof g_basin);
    (void)memset(g_levee, 0, sizeof g_levee);
    (void)memset(g_chan, 0, sizeof g_chan);
    (void)memset(&g_all, 0, sizeof g_all);
    g_all.name = "ALL";
    for (i = 0; i < G_RELIEF; ++i) { g_relief[i].name = RELIEF_NAME[i]; }
    for (i = 0; i < G_RANGE; ++i)  { g_range[i].name  = RANGE_NAME[i]; }
    for (i = 0; i < G_BASIN; ++i)  {
        g_basin[i].name = site_basin_name((site_basin_region_t)i);
    }
    for (i = 0; i < G_LEVEE; ++i)  { g_levee[i].name  = LEVEE_NAME[i]; }
    for (i = 0; i < G_CHAN; ++i)   { g_chan[i].name   = CHAN_NAME[i]; }
}

int main(int argc, char **argv)
{
    int      want    = 200;
    uint32_t seed0   = 1u;
    int      verbose = 1;
    int      drops   = 0;
    int      argi    = 1;
    int      done    = 0;
    uint32_t seed;
    int      i;

    if ((argi < argc) && (strcmp(argv[argi], "--summary") == 0)) { verbose = 0; argi++; }
    /* ONLY THE ISLAND THE GAME WOULD ACTUALLY GIVE YOU. A third of all
     * islands being dangerous is worth nothing if the default drop steers
     * around every one of them. */
    if ((argi < argc) && (strcmp(argv[argi], "--drops") == 0))   { drops = 1; argi++; }
    if (argi < argc) { want  = (int)strtol(argv[argi++], NULL, 10); }
    if (argi < argc) { seed0 = (uint32_t)strtoul(argv[argi++], NULL, 10); }
    if ((want < 1) || (want > 100000)) { want = 200; }
    groups_init();

    if (verbose != 0) {
        (void)printf("world island relief  range bands units basin          "
                     "land chan%% levee%% cover deep  dmax d50 d90  far deepfar unreach\n");
    }
    for (seed = seed0; done < want; ++seed) {
        int isl;

        int isl0 = 0;
        int isln;

        overworld_generate(&g_over, seed);
        isln = (int)g_over.site_n;
        if (drops != 0) {
            isl0 = (int)overworld_drop(&g_over, seed);
            isln = isl0 + 1;
        }
        for (isl = isl0; (isl < isln) && (done < want); ++isl) {
            const site_t   *s  = &g_over.site[isl];
            const region_t *rg = &g_over.region[g_over.place[isl].region];
            flats_t f;

            arena_reset();
            if (!world_init(&g_world, s->seed)) { (void)printf("arena\n"); return 1; }
            if (world_set_site(&g_world, s, rg) != SITE_OK) { continue; }
            worldgen_build(&g_world);
            measure(&g_world, &f);

            group_add(&g_all, &f);
            group_add(&g_relief[(int)site_relief_level(s)], &f);
            group_add(&g_range[range_bucket((unsigned)s->tide_range_m)], &f);
            group_add(&g_basin[(int)site_basin_region(s)], &f);
            group_add(&g_levee[share_bucket(f.levee, f.n_land, 25, G_LEVEE)], &f);
            group_add(&g_chan[share_bucket(f.n_chan, f.n_land, 2, G_CHAN)], &f);

            if (verbose != 0) {
                (void)printf("%5u %6d %6u %6u %5u %5u %-14s %5d %5d %6d "
                             "%5d %4d %5d %3d %3d %4d %6d %7d\n",
                             seed, isl, (unsigned)s->relief_m,
                             (unsigned)s->tide_range_m,
                             (unsigned)world_band_count(&g_world),
                             (unsigned)site_band_units(s),
                             site_basin_name(site_basin_region(s)),
                             f.n_land,
                             (f.n_land > 0) ? ((f.n_chan * 100) / f.n_land) : 0,
                             (f.n_land > 0) ? ((f.levee * 100) / f.n_land) : 0,
                             f.n_cover, f.n_deep, f.d_max, f.d_p50, f.d_p90,
                             f.n_far, f.n_deep_far, f.unreach);
            }
            done++;
        }
    }

    (void)printf("\n%d islands from seeds %u.., FAR is %d tiles\n",
                 done, seed0, FAR_TILES);
    group_head("\nall");
    group_print(&g_all);
    group_head("\nby relief");
    for (i = 0; i < G_RELIEF; ++i) { group_print(&g_relief[i]); }
    group_head("\nby tidal range");
    for (i = 0; i < G_RANGE; ++i)  { group_print(&g_range[i]); }
    group_head("\nby basin");
    for (i = 0; i < G_BASIN; ++i)  { group_print(&g_basin[i]); }
    group_head("\nby levee coverage");
    for (i = 0; i < G_LEVEE; ++i)  { group_print(&g_levee[i]); }
    group_head("\nby creek density");
    for (i = 0; i < G_CHAN; ++i)   { group_print(&g_chan[i]); }
    return 0;
}
