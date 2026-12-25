#include <string.h>

#include "rng.h"
#include "rockshore.h"
#include "site.h"

/* The shore runs along one edge, so the along-shore axis is as long as the
 * map is wide whichever edge it is. */
typedef char tw_rockshore_square[(WORLD_W == WORLD_H) ? 1 : -1];

#define RS_EDGE  WORLD_W

static uint32_t rs_hash(uint32_t key, uint32_t salt, int a, int b)
{
    uint32_t h = key ^ (salt * 0x27D4EB2Fu) ^ ((uint32_t)a * 0x9E3779B1u)
                 ^ ((uint32_t)b * 0x85EBCA77u);

    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

/* A value in [-amp, amp] at a lattice point. */
static int rs_val(uint32_t key, uint32_t salt, int a, int b, int amp)
{
    if (amp <= 0) { return 0; }
    return (int)(rs_hash(key, salt, a, b) % (uint32_t)((2 * amp) + 1)) - amp;
}

/* Slow noise: lattice values every `cell` tiles, blended linearly, so a line
 * or a band edge wanders rather than jitters. */
static int rs_noise1(uint32_t key, uint32_t salt, int x, int cell, int amp)
{
    int i = x / cell;
    int f = x % cell;

    return ((rs_val(key, salt, i, 0, amp) * (cell - f)) +
            (rs_val(key, salt, i + 1, 0, amp) * f)) / cell;
}

static int rs_noise2(uint32_t key, uint32_t salt, int x, int y, int cell, int amp)
{
    int i  = x / cell;
    int j  = y / cell;
    int fx = x % cell;
    int fy = y % cell;
    int top = (rs_val(key, salt, i, j, amp) * (cell - fx)) +
              (rs_val(key, salt, i + 1, j, amp) * fx);
    int bot = (rs_val(key, salt, i, j + 1, amp) * (cell - fx)) +
              (rs_val(key, salt, i + 1, j + 1, amp) * fx);

    return ((top * (cell - fy)) + (bot * fy)) / (cell * cell);
}

static int rs_abs(int v) { return (v < 0) ? -v : v; }

void rockshore_ud(const rockshore_plan_t *plan, int idx, int *u, int *d)
{
    int col = idx % WORLD_W;
    int row = idx / WORLD_W;

    switch ((int)plan->side) {
    case 0:  *u = col; *d = row;                 break;
    case 1:  *u = col; *d = (WORLD_H - 1) - row; break;
    case 2:  *u = row; *d = col;                 break;
    default: *u = row; *d = (WORLD_W - 1) - col; break;
    }
}

/* Limit a per-u profile to one tile of change per step, both ways, so the
 * cliff line is continuous and a pawn cannot slip between two of its tiles. */
static void rs_slew16(int16_t *v)
{
    int u;

    for (u = 1; u < RS_EDGE; ++u) {
        if (v[u] > (v[u - 1] + 1)) { v[u] = (int16_t)(v[u - 1] + 1); }
        if (v[u] < (v[u - 1] - 1)) { v[u] = (int16_t)(v[u - 1] - 1); }
    }
    for (u = RS_EDGE - 2; u >= 0; --u) {
        if (v[u] > (v[u + 1] + 1)) { v[u] = (int16_t)(v[u + 1] + 1); }
        if (v[u] < (v[u + 1] - 1)) { v[u] = (int16_t)(v[u + 1] - 1); }
    }
}

/* THE GULLIES FOLLOW THE ROCK'S GRAIN BUT NO TWO ARE ALIKE. Real platforms
 * are scoured along bedding and
 * joints, so the gullies share a direction, but their spacing bunches and
 * spreads, the grain itself swings round the bay, and each one wanders,
 * tapers as it climbs and sometimes forks. Nothing here is ruled: no two
 * gaps, lines or lengths are drawn the same. */
static void rs_plan_gullies(const rockshore_params_t *p, rockshore_plan_t *out,
                            rng_t *rng)
{
    int reach_max = (int)p->width_max + 1;
    int gu;

    out->grain = (int8_t)((int)rng_below(rng, 11u) - 5);
    out->sweep = (int8_t)((int)rng_below(rng, 7u) - 3);
    out->gully_n = 0u;
    gu = -24 + (int)rng_below(rng, (uint32_t)p->gully_gap_min + 1u);
    while ((gu < (RS_EDGE + 24)) && (out->gully_n < (uint8_t)ROCKSHORE_MAX_GULLIES)) {
        int g     = (int)out->gully_n;
        int slope = (int)out->grain + (((int)out->sweep * (gu - (RS_EDGE / 2))) / (RS_EDGE / 2))
                    + (int)rng_below(rng, 5u) - 2;
        int top   = gu + ((slope * reach_max) / 16);
        int reach = 35 + (int)rng_below(rng, 80u);
        int wide  = (rng_below(rng, 3u) == 0u) ? 2 : 1;   /* most are narrow slots */
        int fork  = ((int)rng_below(rng, 100u) < (int)p->gully_fork)
                    ? (30 + (int)rng_below(rng, 41u)) : 0;
        int fturn = 6 + (int)rng_below(rng, 5u);
        int flen  = 4 + (int)rng_below(rng, 7u);

        if (rng_below(rng, 2u) != 0u) { fturn = -fturn; }
        /* Keep only a gully whose line crosses the map somewhere. */
        if (((gu >= 0) || (top >= 0)) && ((gu < RS_EDGE) || (top < RS_EDGE))) {
            out->g_u0[g]     = (int16_t)gu;
            out->g_slope[g]  = (int8_t)slope;
            out->g_reach[g]  = (uint8_t)reach;
            out->g_wide[g]   = (uint8_t)wide;
            out->g_fork[g]   = (uint8_t)fork;
            out->g_fslope[g] = (int8_t)(slope + fturn);
            out->g_flen[g]   = (uint8_t)flen;
            out->gully_n++;
        }
        gu += (int)p->gully_gap_min + (int)rng_below(rng, (uint32_t)p->gully_gap_span + 1u);
    }
}

void rockshore_plan(const world_t *w, const rockshore_params_t *p,
                    rockshore_plan_t *out)
{
    rng_t    rng;
    unsigned range = (unsigned)w->site.tide_range_m;
    int      span  = (int)p->width_max - (int)p->width_min;
    int      want;
    int      cove_len;
    int      c;
    int      u;

    (void)memset(out, 0, sizeof *out);
    /* The world seed and the island's own: every island of a world is built
     * from the world seed, so the island's seed is what tells two apart. */
    out->key = w->seed ^ (w->site.seed * 0x9E3779B1u);
    rng_seed(&rng, (uint64_t)out->key, 240uLL);
    out->side = (uint8_t)rng_below(&rng, 4u);

    /* THE PLATFORM WIDTH FOLLOWS THE SITE'S TIDE RANGE: bigger tides
     * give a wider platform, inside the params' bounds. */
    if (range < 1u) { range = 1u; }
    if (range > SITE_TIDE_RANGE_MAX_M) { range = SITE_TIDE_RANGE_MAX_M; }
    out->width = (uint8_t)((int)p->width_min +
                           (((int)range - 1) * span) / ((int)SITE_TIDE_RANGE_MAX_M - 1));

    /* How far a cove's sand reaches down the plain platform to mid tide. */
    {
        int top = (int)w->site.tide_bands;
        int mid = ((int)w->site.neap_floor_band + (int)w->site.neap_high_band) / 2;

        cove_len = (top > 0) ? (((int)out->width * (top - mid)) / top) : 0;
    }
    want = (int)p->coves_min +
           (int)rng_below(&rng, (uint32_t)((int)p->coves_max - (int)p->coves_min + 1));
    if (want > ROCKSHORE_MAX_COVES) { want = ROCKSHORE_MAX_COVES; }
    for (c = 0; c < want; ++c) {
        int t;

        for (t = 0; t < 12; ++t) {
            int half = (int)p->cove_half_min +
                       (int)rng_below(&rng, (uint32_t)p->cove_half_span + 1u);
            int room;
            int cu;
            int k;
            int ok = 1;

            /* A POCKET COVE IS WIDER THAN IT IS LONG: at least half as wide
             * as the reach down to mid tide, or a big tide draws it out
             * into a sandy lane. */
            if (half < ((cove_len + 1) / 2)) { half = (cove_len + 1) / 2; }
            if (half > ROCKSHORE_COVE_HALF_MAX) { half = ROCKSHORE_COVE_HALF_MAX; }
            room = WORLD_MARGIN + half + (2 * (int)p->headland) + 4;
            cu   = room + (int)rng_below(&rng, (uint32_t)(RS_EDGE - (2 * room)));
            for (k = 0; k < (int)out->cove_n; ++k) {
                int gap = half + (int)out->cove_half[k] + (4 * (int)p->headland) + 6;

                if (rs_abs(cu - (int)out->cove_u[k]) < gap) { ok = 0; }
            }
            if (ok == 0) { continue; }
            out->cove_u[out->cove_n]    = (int16_t)cu;
            out->cove_half[out->cove_n] = (uint8_t)half;
            out->cove_n++;
            break;
        }
    }

    for (u = 0; u < RS_EDGE; ++u) {
        int f   = (int)out->width + rs_noise1(out->key, 1u, u, 12, (int)p->wander);
        int bw  = 1 + rs_abs(rs_noise1(out->key, 2u, u, 6, (int)p->boulder_max));
        int cov = -1;
        int k;

        for (k = 0; k < (int)out->cove_n; ++k) {
            int du   = rs_abs(u - (int)out->cove_u[k]);
            int half = (int)out->cove_half[k];
            int hl   = (int)p->headland;

            if (du < half) {
                /* The bay: the cliff line bends back into the land. */
                f  += ((int)p->cove_bite * ((half * half) - (du * du))) / (half * half);
                cov = k;
            } else if ((hl > 0) && (du < (half + (2 * hl)))) {
                /* The headlands either side of it jut out, rounded; boulders
                 * pile under them. */
                int x = du - half - hl;

                f  -= (hl * ((hl * hl) - (x * x)) + ((hl * hl) / 2)) / (hl * hl);
                bw += 1;
            }
        }
        if (f < (int)p->width_min) { f = (int)p->width_min; }
        if (f > (int)p->width_max) { f = (int)p->width_max; }
        if (bw > (int)p->boulder_max) { bw = (int)p->boulder_max; }
        out->foot[u]    = (int16_t)(ROCKSHORE_SEA_ROWS + f);
        out->boulder[u] = (uint8_t)((cov >= 0) ? 0 : bw);
        out->cliff[u]   = (uint8_t)((cov >= 0) ? 0 : p->cliff_wide);
        out->cove_at[u] = (int8_t)cov;
    }
    rs_slew16(out->foot);
    rs_plan_gullies(p, out, &rng);
}

static int rs_units(const world_t *w)
{
    int units = (int)site_band_units(&w->site);

    return (units < 1) ? 1 : units;
}

/* The platform's own surface: a ramp from the sea's edge to the spring high
 * at the foot, with a slow wobble so no band edge is ruled straight. */
static int rs_base_h(const world_t *w, const rockshore_plan_t *plan, int u, int d)
{
    int units  = rs_units(w);
    int tide_h = (int)w->site.tide_bands * units;
    int run    = (int)plan->foot[u] - ROCKSHORE_SEA_ROWS;
    int h;

    if (run < 1) { run = 1; }
    h = (tide_h * (d - ROCKSHORE_SEA_ROWS)) / run
        + rs_noise2(plan->key, 4u, u, d, 7, (2 * units) / 3);
    if (h < 0) { h = 0; }
    if (h > (tide_h + units - 1)) { h = tide_h + units - 1; }
    return h;
}

static int rs_base_band(const world_t *w, const rockshore_plan_t *plan, int u, int d)
{
    return rs_base_h(w, plan, u, d) / rs_units(w);
}

/* Gully `g`'s centre line at depth d, in 16ths of a tile along the shore:
 * its own straight line plus a slow wander, each gully on its own rhythm. */
static int rs_gully_centre(const rockshore_params_t *p, const rockshore_plan_t *plan,
                           int g, int d)
{
    int run = d - ROCKSHORE_SEA_ROWS;

    if (run < 0) { run = 0; }
    return ((int)plan->g_u0[g] * 16) + 8 + ((int)plan->g_slope[g] * run)
           + rs_noise1(plan->key, 20u + (uint32_t)g, run, 5 + (g & 3),
                       (int)p->gully_bend * 16);
}

/* Does a line through centres c0 (the row before) and c1 cover the tile at
 * x (its centre, 16ths)? The row's span joins the two centres, so a gully
 * that steps sideways stays joined edge to edge and the tide can run up it. */
static int rs_covers(int x, int c0, int c1, int wide)
{
    int lo   = (c0 < c1) ? c0 : c1;
    int hi   = (c0 < c1) ? c1 : c0;
    int half = wide * 8;

    return ((x >= (lo - half)) && (x < (hi + half))) ? 1 : 0;
}

/* A GULLY at (u, d): its depth in bands, or 0. `geo` says a gully that runs
 * all the way to the cliff covers this tile, where it cuts a geo. */
static int rs_gully_depth(const rockshore_params_t *p, const rockshore_plan_t *plan,
                          int u, int d, int *geo)
{
    int x    = (u * 16) + 8;
    int run  = (int)plan->foot[u] - ROCKSHORE_SEA_ROWS;
    int best = 0;
    int g;

    *geo = 0;
    if (d < ROCKSHORE_SEA_ROWS) { return 0; }
    for (g = 0; g < (int)plan->gully_n; ++g) {
        int reach = (int)plan->g_reach[g];
        int end   = ROCKSHORE_SEA_ROWS + ((run * reach) / 100);
        int len   = end - ROCKSHORE_SEA_ROWS;
        int frac;
        int c1;
        int wide;
        int dep;

        if (len < 1) { len = 1; }
        if ((reach < 100) && (d >= end)) {
            /* past its head: only its branch can reach here */
        } else {
            c1 = rs_gully_centre(p, plan, g, d);
            frac = ((d - ROCKSHORE_SEA_ROWS) * 100) / len;
            /* IT TAPERS AS IT CLIMBS: wide and deep at the sea, a crack
             * near its head. */
            wide = (frac < 45) ? (int)plan->g_wide[g] : 1;
            if (rs_covers(x, rs_gully_centre(p, plan, g, d - 1), c1, wide) != 0) {
                dep = (frac < ((wide > 1) ? 45 : 25)) ? 2 : 1;
                if (reach >= 100) { *geo = 1; }
                if (dep > best) { best = dep; }
            }
        }
        /* ONE BRANCH, splitting off landward at an angle and dying out. */
        if ((plan->g_fork[g] != 0u) && (best == 0) && (d < (int)plan->foot[u])) {
            int fd = ROCKSHORE_SEA_ROWS + ((len * (int)plan->g_fork[g]) / 100);
            int k  = d - fd;

            if ((k > 0) && (k <= (int)plan->g_flen[g])) {
                int base = rs_gully_centre(p, plan, g, fd);
                int f0   = base + ((int)plan->g_fslope[g] * (k - 1));
                int f1   = base + ((int)plan->g_fslope[g] * k);

                if (rs_covers(x, f0, f1, 1) != 0) { best = 1; }
            }
        }
    }
    return best;
}

static int rs_in_cove_sand(const world_t *w, const rockshore_plan_t *plan, int u, int d)
{
    int k;

    for (k = 0; k < (int)plan->cove_n; ++k) {
        int cu   = (int)plan->cove_u[k];
        int half = (int)plan->cove_half[k];
        int du   = u - cu;
        int top  = (int)plan->foot[cu];
        /* DOWN FROM THE CLIFF LINE TO MID TIDE: the sand's seaward
         * reach at the cove's middle is where the ramp crosses mid tide. */
        int mid  = ((int)w->site.neap_floor_band + (int)w->site.neap_high_band) / 2;
        int len  = ((top - ROCKSHORE_SEA_ROWS) * ((int)w->site.tide_bands - mid))
                   / (((int)w->site.tide_bands > 0) ? (int)w->site.tide_bands : 1);
        int dd   = top - d;

        if (len < 2) { len = 2; }
        if ((dd < 0) || (rs_abs(du) >= half)) { continue; }
        if (((du * du) * (len * len)) + ((dd * dd) * (half * half)) <=
            ((half * half) * (len * len))) {
            return 1;
        }
    }
    return 0;
}

static int rs_pool_seed(const rockshore_params_t *p, const rockshore_plan_t *plan,
                        int idx, int boost)
{
    uint32_t h = rs_hash(plan->key, 10u, idx, 0);

    return ((int)(h % 1000u) < ((int)p->pool_per_mille * boost)) ? 1 : 0;
}

void rockshore_zones(const world_t *w, const rockshore_params_t *p,
                     const rockshore_plan_t *plan, uint8_t *zone)
{
    static uint8_t near_gully[WORLD_CELLS];
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        int u;
        int d;
        int foot;
        int z;
        int geo = 0;

        rockshore_ud(plan, i, &u, &d);
        foot = (int)plan->foot[u];
        if (d < ROCKSHORE_SEA_ROWS) {
            z = RS_SEA;
        } else if (d < foot) {
            z = rs_in_cove_sand(w, plan, u, d) ? RS_COVE
                : ((rs_gully_depth(p, plan, u, d, &geo) > 0) ? RS_GULLY : RS_PLATFORM);
        } else if (plan->cove_at[u] >= 0) {
            z = RS_LAND;
        } else if (d < (foot + (int)plan->boulder[u])) {
            z = RS_BOULDER;
        } else if (d < (foot + (int)plan->boulder[u] + (int)plan->cliff[u])) {
            z = RS_CLIFF;
        } else {
            z = RS_LAND;
        }
        /* A GEO: a gully that reaches the cliff runs on through the boulders
         * and cuts one tile into the cliff, which is two thick, so rock still
         * stands behind it. */
        if ((z == RS_BOULDER) || (z == RS_CLIFF)) {
            (void)rs_gully_depth(p, plan, u, d, &geo);
            if ((geo != 0) && (d < (foot + (int)plan->boulder[u] + 1))) { z = RS_GULLY; }
        }
        zone[i] = (uint8_t)z;
    }

    /* POOLS: small hollows in the weed bands, thicker where gullies are. */
    (void)memset(near_gully, 0, sizeof near_gully);
    for (i = 0; i < WORLD_CELLS; ++i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;

        if (zone[i] != (uint8_t)RS_GULLY) { continue; }
        if (col > 0)             { near_gully[i - 1] = 1u; }
        if (col < (WORLD_W - 1)) { near_gully[i + 1] = 1u; }
        if (row > 0)             { near_gully[i - WORLD_W] = 1u; }
        if (row < (WORLD_H - 1)) { near_gully[i + WORLD_W] = 1u; }
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;
        int u;
        int d;
        int pool;

        if (zone[i] != (uint8_t)RS_PLATFORM) { continue; }
        rockshore_ud(plan, i, &u, &d);
        if (rs_base_band(w, plan, u, d) >= (int)w->site.neap_high_band) { continue; }
        pool = rs_pool_seed(p, plan, i, (near_gully[i] != 0u) ? 4 : 1);
        /* A pool runs on a tile or two to the east or south of its first. */
        if ((pool == 0) && (col > 0) && (near_gully[i - 1] == 0u) &&
            (rs_pool_seed(p, plan, i - 1, 1) != 0) &&
            ((rs_hash(plan->key, 11u, i - 1, 0) & 1u) != 0u)) {
            pool = 1;
        }
        if ((pool == 0) && (row > 0) && (near_gully[i - WORLD_W] == 0u) &&
            (rs_pool_seed(p, plan, i - WORLD_W, 1) != 0) &&
            ((rs_hash(plan->key, 11u, i - WORLD_W, 0) & 2u) != 0u)) {
            pool = 1;
        }
        if (pool != 0) { zone[i] = (uint8_t)RS_POOL; }
    }

    /* THE CLIFF IS SEALED. Land behind it that touches the shore anywhere but
     * a cove becomes cliff, so the only ways down are the coves. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;
        int u;
        int d;
        int k;

        if (zone[i] != (uint8_t)RS_LAND) { continue; }
        rockshore_ud(plan, i, &u, &d);
        if (plan->cove_at[u] >= 0) { continue; }
        for (k = 0; k < 4; ++k) {
            int nc = col + ((k == 2) ? -1 : ((k == 3) ? 1 : 0));
            int nr = row + ((k == 0) ? -1 : ((k == 1) ? 1 : 0));
            uint8_t nz;

            if ((nc < 0) || (nr < 0) || (nc >= WORLD_W) || (nr >= WORLD_H)) { continue; }
            nz = zone[world_idx(nc, nr)];
            if ((nz != (uint8_t)RS_LAND) && (nz != (uint8_t)RS_SEA) &&
                (nz != (uint8_t)RS_CLIFF)) {
                zone[i] = (uint8_t)RS_CLIFF;
                break;
            }
        }
    }
}

void rockshore_shape(world_t *w, const rockshore_params_t *p,
                     const rockshore_plan_t *plan, const uint8_t *zone,
                     int16_t *h, int land_top)
{
    int units  = rs_units(w);
    int tide_h = (int)w->site.tide_bands * units;
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        int u;
        int d;
        int v = (int)h[i];

        rockshore_ud(plan, i, &u, &d);
        switch ((int)zone[i]) {
        case RS_SEA:
            v = 0;
            w->kind[i] = (uint8_t)K_SEA;
            break;
        case RS_PLATFORM:
        case RS_COVE:
            v = rs_base_h(w, plan, u, d);
            break;
        case RS_POOL:
            v = rs_base_h(w, plan, u, d) - units;
            break;
        case RS_GULLY: {
            int geo;
            int depth = rs_gully_depth(p, plan, u, d, &geo);
            int top   = (d < (int)plan->foot[u]) ? rs_base_h(w, plan, u, d) : tide_h;

            v = top - (((depth < 1) ? 1 : depth) * units);
            break;
        }
        case RS_BOULDER:
            /* Just above the spring high: storms reach it, tides do not. */
            v = tide_h + (units / 2);
            break;
        case RS_CLIFF:
            if (v < land_top) { v = land_top; }
            break;
        default:
            /* A cove's backshore climbs from the spring high to the land. */
            if ((plan->cove_at[u] >= 0) && (d >= (int)plan->foot[u])) {
                int beach = tide_h + ((d - (int)plan->foot[u] + 1) * units);

                if (beach < v) { v = beach; }
            }
            break;
        }
        if (v < 0) { v = 0; }
        h[i] = (int16_t)v;
    }
}

void rockshore_kinds(world_t *w, const uint8_t *zone)
{
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        switch ((int)zone[i]) {
        case RS_CLIFF:
            w->kind[i] = (uint8_t)K_WALL;
            break;
        case RS_PLATFORM:
        case RS_COVE:
        case RS_GULLY:
        case RS_POOL:
        case RS_BOULDER:
            w->kind[i] = (uint8_t)K_FLOOR;
            break;
        default:
            break;
        }
    }
}

void rockshore_ground(world_t *w, const rockshore_params_t *p,
                      const rockshore_plan_t *plan, const uint8_t *zone)
{
    int i;

    (void)p;
    for (i = 0; i < WORLD_CELLS; ++i) {
        uint8_t g = (uint8_t)GROUND_OPEN;

        switch ((int)zone[i]) {
        case RS_PLATFORM: {
            int u;
            int d;

            /* THE WEED IS WHAT MAKES ROCK SLICK: the high shore, bared
             * every tide and covered only by the higher ones, is bare rock. */
            rockshore_ud(plan, i, &u, &d);
            g = (rs_base_band(w, plan, u, d) >= (int)w->site.neap_high_band)
                ? (uint8_t)GROUND_ROCK : (uint8_t)GROUND_SLICK;
            break;
        }
        case RS_GULLY:   g = (uint8_t)GROUND_GULLY;   break;
        case RS_POOL:    g = (uint8_t)GROUND_POOL;    break;
        case RS_BOULDER: g = (uint8_t)GROUND_BOULDER; break;
        case RS_CLIFF:   g = (uint8_t)GROUND_CLIFF;   break;
        default:         break;
        }
        if (w->kind[i] == (uint8_t)K_SEA) { g = (uint8_t)GROUND_OPEN; }
        w->ground[i] = g;
    }
}
