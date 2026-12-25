/* The flood as heard from the leader. See flood.h.
 *
 * The front is the ground the water will take next: a dry tile beside water
 * that the tide can enter at the next band up. While the tide rises that
 * edge creeps in, channel first, so its nearest point is where the roar
 * comes from. A steep shore has no front even with water against it, which
 * keeps the roar to ground that is actually about to go under.
 *
 * Each front point also carries whether the water reaches it up a CHANNEL or
 * across open ground, because that is what decides whether the flood can be
 * heard at all (alerts.c).
 *
 * Cost: one pass over a (2R+1)^2 square, a byte compare per tile and four
 * neighbour reads for dry tiles only; the can-water-enter test (a band
 * lookup) runs only on dry tiles that touch water. Measured on the host over
 * two 20000-tick harness runs: 22 us a scan, 5.5 us a frame at one scan in
 * four. Classifying costs about 2 us of that -- it is four more band lookups,
 * but only on the handful of tiles that survive the nearest-points sort. */

#include "flood.h"

#include <string.h>

#include "game.h"
#include "tide.h"

#define CREEK_WET_MAX 2   /* a flip with this few wet neighbours is a channel */
/* How channel-like the ground a front is entering is, 0..100. The carve's
 * own marks (`world.chan`) are the first answer; where it did not cut, banks
 * are the second -- sides the water cannot get into at this line, so the
 * flow is held to a lane. They must be OPPOSITE each other: one bank is the
 * slope every flat has on its landward edge, and two in a corner is a
 * pocket. North and south, or east and west, is a gully. */
#define CHAN_CARVED    100 /* TUNE */
#define CHAN_BANKED    60  /* TUNE: a gully the carve did not make */
#define WIN_SIDE ((2 * FLOOD_RADIUS) + 1)
#define WIN_CELLS (WIN_SIDE * WIN_SIDE)
#define LVL_DRY 0xFFu

static uint8_t  s_prev[WORLD_CELLS];   /* water at the last scan, inside s_win */
static int      s_win[4];              /* last scan's c0, r0, c1, r1; c0 > c1: none */
static uint8_t  s_wl_last;
static int8_t   s_dir_last;
static uint32_t s_step_phase;          /* phase of the last band step up; 0 none */
static int      s_step_ticks;
static uint8_t  s_lvl[WIN_CELLS];      /* look-ahead: band steps until wet */
static uint16_t s_q[WIN_CELLS];        /* ...and the wet tiles it spreads from */
static uint8_t  s_keep[WIN_CELLS];     /* queue entry still borders dry ground */
static int      s_ahead_key = -1;      /* where and at what line it was filled */
static int      s_ahead_sweep;
static flood_view_t s_ahead;           /* ...and what it found */

void flood_reset(void)
{
    (void)memset(s_prev, 0, sizeof s_prev);
    s_win[0] = 1;
    s_win[2] = 0;
    s_wl_last = g_world.tide.waterline;
    s_dir_last = g_world.tide.dir;
    s_step_phase = 0u;
    s_step_ticks = 0;
    s_ahead_key = -1;
}

static int is_water(int i)
{
    return (g_world.wet[i] != 0u) || (g_world.kind[i] == (uint8_t)K_SEA);
}

static int octile(int dx, int dy)
{
    int ax = (dx < 0) ? -dx : dx;
    int ay = (dy < 0) ? -dy : dy;

    return ((ax > ay) ? ax : ay) + (((ax < ay) ? ax : ay) / 2);
}

/* How fast the water is climbing, from when the band steps land. The first
 * step of a rise comes one interval after the cycle's low (phase 0), so it
 * measures the interval too. */
static void track_steps(void)
{
    const tide_t *t = &g_world.tide;

    if ((t->dir > 0) && (s_dir_last <= 0)) {   /* a new rise */
        s_step_phase = 0u;
        s_step_ticks = 0;
    }
    if (t->waterline > s_wl_last) {
        if (t->phase > s_step_phase) {
            s_step_ticks = (int)(t->phase - s_step_phase);
        }
        s_step_phase = t->phase;
    }
    s_wl_last = t->waterline;
    s_dir_last = t->dir;
}

static int tide_rising(void)
{
    return (g_world.tide.dir > 0) || (g_world.tide.sweeping != 0u);
}

/* Dry, touching water, and the water can get in at the next band up. */
static int front_at(int i, uint8_t next)
{
    int wn;

    if (is_water(i) != 0) { return 0; }
    wn = is_water(i - 1) | is_water(i + 1) | is_water(i - WORLD_W) |
         is_water(i + WORLD_W);
    return (wn != 0) && (tide_water_can_enter(&g_world, i, next) != 0);
}

static int inner_tile(int i)
{
    int c = i % WORLD_W;
    int r = i / WORLD_W;

    return (c >= 1) && (c < WORLD_W - 1) && (r >= 1) && (r < WORLD_H - 1);
}

int flood_is_front(int tile)
{
    if (!tide_rising() || !inner_tile(tile)) { return 0; }
    return front_at(tile, (uint8_t)(g_world.tide.waterline + 1u));
}

unsigned flood_foam_sides(int tile)
{
    static const int OFF[4] = { -WORLD_W, 1, WORLD_W, -1 };
    unsigned sides = 0u;
    int      d;

    if (!tide_rising() || !inner_tile(tile) || (is_water(tile) == 0)) { return 0u; }
    for (d = 0; d < 4; ++d) {
        if (flood_is_front(tile + OFF[d])) { sides |= 1u << d; }
    }
    return sides;
}

/* The FLOOD_POINTS nearest front points, sorted by distance. */
typedef struct {
    int d[FLOOD_POINTS];
    int dx[FLOOD_POINTS];
    int dy[FLOOD_POINTS];
    int tile[FLOOD_POINTS];
    int chan[FLOOD_POINTS];
    int n;
} pts_t;

static void keep_point(pts_t *p, int d, int dx, int dy, int tile, int chan)
{
    int k = p->n;

    if ((k == FLOOD_POINTS) && (d >= p->d[k - 1])) { return; }
    if (k < FLOOD_POINTS) { p->n++; } else { k--; }
    while ((k > 0) && (p->d[k - 1] > d)) {
        p->d[k] = p->d[k - 1];
        p->dx[k] = p->dx[k - 1];
        p->dy[k] = p->dy[k - 1];
        p->tile[k] = p->tile[k - 1];
        p->chan[k] = p->chan[k - 1];
        k--;
    }
    p->d[k] = d;
    p->dx[k] = dx;
    p->dy[k] = dy;
    p->tile[k] = tile;
    p->chan[k] = chan;
}

/* Is the water taking this tile rushing, or spreading? `line` is the band it
 * comes in at. Only called on inner tiles, so the four neighbour reads are
 * in bounds. */
static int chan_score(int i, uint8_t line)
{
    /* Paired: north/south, then east/west. */
    static const int OFF[4] = { -WORLD_W, WORLD_W, -1, 1 };
    int bank[4];
    int d;

    if ((g_world.chan != NULL) && (g_world.chan[i] != 0u)) { return CHAN_CARVED; }
    for (d = 0; d < 4; ++d) {
        int ni = i + OFF[d];

        bank[d] = (is_water(ni) == 0) &&
                  (tide_water_can_enter(&g_world, ni, line) == 0);
    }
    return ((bank[0] && bank[1]) || (bank[2] && bank[3])) ? CHAN_BANKED : 0;
}

/* When does ground near him go under? The water at waterline + k fills
 * everything it can reach through tiles below that line, so step k's new
 * ground is a flood fill from the water, one band higher each pass. Only
 * inside the scan window: water that would come round from outside it is
 * missed, which errs quiet. The tide's own schedule says when each step
 * lands, so the roar can build on time-to-arrival, not on distance. */
static void look_ahead(flood_view_t *out, int c0, int r0, int c1, int r1, int lc, int lr)
{
    static const int DC[4] = { -1, 1, 0, 0 };
    static const int DR[4] = { 0, 0, -1, 1 };
    const int w = c1 - c0 + 1;
    const int h = r1 - r0 + 1;
    int       qn = 0;
    int       k;
    int       r;
    int       key = (((lr * WORLD_W) + lc) * 256) + (int)g_world.tide.waterline;

    /* The fill only changes when the water or he moves: between band steps,
     * standing still, only the clock does. */
    if ((key == s_ahead_key) && (g_world.tide.sweeping == 0u) && (s_ahead_sweep == 0)) {
        for (k = 0; k <= FLOOD_AHEAD; ++k) {
            uint32_t eta = (k == 0) ? 0u
                         : tide_ticks_to_cover(&g_world, (uint16_t)(g_world.tide.waterline + k - 1));

            out->ahead_d[k] = s_ahead.ahead_d[k];
            out->ahead_dx[k] = s_ahead.ahead_dx[k];
            out->ahead_dy[k] = s_ahead.ahead_dy[k];
            out->ahead_chan[k] = s_ahead.ahead_chan[k];
            out->ahead_tile[k] = s_ahead.ahead_tile[k];
            out->ahead_eta[k] = ((s_ahead.ahead_eta[k] < 0) || (eta > site_half_ticks(&g_world.site)))
                                    ? -1 : (int)eta;
            if ((out->ahead_d[k] >= 0) && (out->ahead_d[k] <= FLOOD_ARRIVE) &&
                (out->ahead_eta[k] >= 0) && (out->arrive_eta < 0)) {
                out->arrive_eta = out->ahead_eta[k];
            }
        }
        if ((out->shore_d >= 0) && (out->shore_d <= FLOOD_ARRIVE)) { out->arrive_eta = 0; }
        return;
    }
    s_ahead_key = key;
    s_ahead_sweep = (int)g_world.tide.sweeping;

    for (r = 0; r < h; ++r) {
        int c;

        for (c = 0; c < w; ++c) {
            s_lvl[(r * w) + c] = (is_water(world_idx(c0 + c, r0 + r)) != 0) ? 0u : LVL_DRY;
        }
    }
    /* Spread only from water with dry ground beside it: open sea is most of
     * the window and can reach nothing new. */
    for (r = 0; r < h; ++r) {
        int c;

        for (c = 0; c < w; ++c) {
            int wi = (r * w) + c;

            if (s_lvl[wi] != 0u) { continue; }
            if (((c > 0) && (s_lvl[wi - 1] != 0u)) || ((c < w - 1) && (s_lvl[wi + 1] != 0u)) ||
                ((r > 0) && (s_lvl[wi - w] != 0u)) || ((r < h - 1) && (s_lvl[wi + w] != 0u))) {
                s_q[qn++] = (uint16_t)wi;
            }
        }
    }
    for (k = 0; k <= FLOOD_AHEAD; ++k) {
        pts_t    p;
        int      q;
        uint32_t eta = (k == 0) ? 0u
                     : tide_ticks_to_cover(&g_world, (uint16_t)(g_world.tide.waterline + k - 1));
        uint8_t  line = (uint8_t)(g_world.tide.waterline + (unsigned)k);

        p.n = 0;
        out->ahead_d[k] = -1;
        out->ahead_eta[k] = -1;
        out->ahead_dx[k] = 0;
        out->ahead_dy[k] = 0;
        out->ahead_chan[k] = 0;
        out->ahead_tile[k] = -1;
        /* Not this rise: the line turns first. */
        if (eta > site_half_ticks(&g_world.site)) { break; }
        out->ahead_eta[k] = (int)eta;
        /* Every tile queued is wet by step k; spread from them. The queue
         * grows behind the cursor, so one pass is the whole fill. A tile
         * stays queued for the next band only if dry ground it could not
         * enter still borders it, so after the first pass this is the
         * shoreline, not the sea. */
        for (q = 0; q < qn; ++q) {
            int wi = (int)s_q[q];
            int cr = wi / w;
            int cc = wi % w;
            int d;

            s_keep[q] = 0u;
            for (d = 0; d < 4; ++d) {
                int nc = cc + DC[d];
                int nr = cr + DR[d];
                int ni;
                int dd;
                int wt;

                if ((nc < 0) || (nc >= w) || (nr < 0) || (nr >= h)) { continue; }
                ni = (nr * w) + nc;
                if (s_lvl[ni] != LVL_DRY) { continue; }
                wt = world_idx(c0 + nc, r0 + nr);
                if (tide_water_can_enter(&g_world, wt, line) == 0) {
                    s_keep[q] = 1u;
                    continue;
                }
                s_lvl[ni] = (uint8_t)k;
                s_q[qn++] = (uint16_t)ni;
                dd = octile(c0 + nc - lc, r0 + nr - lr);
                /* Classifying costs four band lookups, so only the tiles
                 * that will survive the sort pay for it. */
                if ((p.n < FLOOD_POINTS) || (dd < p.d[FLOOD_POINTS - 1])) {
                    keep_point(&p, dd, c0 + nc - lc, r0 + nr - lr, wt,
                               chan_score(wt, line));
                }
            }
        }
        {
            int kept = 0;

            for (q = 0; q < qn; ++q) {
                if (s_keep[q] != 0u) { s_q[kept++] = s_q[q]; }
            }
            qn = kept;
        }
        if (p.n > 0) {
            int j;
            int cs = 0;

            out->ahead_d[k] = p.d[0];
            out->ahead_tile[k] = p.tile[0];
            for (j = 0; j < p.n; ++j) {
                out->ahead_dx[k] += p.dx[j];
                out->ahead_dy[k] += p.dy[j];
                cs += p.chan[j];
            }
            /* The mean over the nearest few, not the single nearest: one
             * tile flickers between channel and flat as the front creeps. */
            out->ahead_chan[k] = cs / p.n;
            if ((p.d[0] <= FLOOD_ARRIVE) && (out->arrive_eta < 0)) {
                out->arrive_eta = (int)eta;
            }
        }
    }
    s_ahead = *out;
    /* Already there: he is standing in it or right beside it. */
    if ((out->shore_d >= 0) && (out->shore_d <= FLOOD_ARRIVE)) { out->arrive_eta = 0; }
}

void flood_scan(flood_view_t *out)
{
    pts_t   p;
    int     lt;
    int     lc;
    int     lr;
    int     c0, r0, c1, r1;
    int     r;
    int     k;
    uint8_t next;

    p.n = 0;
    track_steps();
    /* A front in flight is water arriving even when the clock has just
     * turned: the last band step of a rise lands at the turn itself. */
    out->rising = ((g_world.tide.dir > 0) || (g_world.tide.sweeping != 0u)) ? 1 : 0;
    out->front_d = -1;
    out->front_dx = 0;
    out->front_dy = 0;
    out->front_n = 0;
    out->shore_d = -1;
    out->flooded = 0;
    out->creek_tile = -1;
    out->creek_d = 0;
    out->step_ticks = s_step_ticks;
    out->arrive_eta = -1;
    for (k = 0; k <= FLOOD_AHEAD; ++k) {
        out->ahead_d[k] = -1;
        out->ahead_eta[k] = -1;
        out->ahead_dx[k] = 0;
        out->ahead_dy[k] = 0;
        out->ahead_chan[k] = 0;
        out->ahead_tile[k] = -1;
    }
    if ((g_sim.leader < 0) || (g_sim.leader >= g_sim.pawn_n)) {
        s_win[0] = 1;
        s_win[2] = 0;
        return;
    }
    lt = (int)g_sim.pawn[g_sim.leader].tile;
    lc = lt % WORLD_W;
    lr = lt / WORLD_W;
    /* One in from the map edge, so every neighbour read is in bounds. */
    c0 = (lc - FLOOD_RADIUS < 1) ? 1 : lc - FLOOD_RADIUS;
    r0 = (lr - FLOOD_RADIUS < 1) ? 1 : lr - FLOOD_RADIUS;
    c1 = (lc + FLOOD_RADIUS > WORLD_W - 2) ? WORLD_W - 2 : lc + FLOOD_RADIUS;
    r1 = (lr + FLOOD_RADIUS > WORLD_H - 2) ? WORLD_H - 2 : lr + FLOOD_RADIUS;
    next = (uint8_t)(g_world.tide.waterline + 1u);
    if (is_water(lt) != 0) { out->shore_d = 0; }

    for (r = r0; r <= r1; ++r) {
        int row_seen = (r >= s_win[1]) && (r <= s_win[3]);
        int c;

        for (c = c0; c <= c1; ++c) {
            int i   = world_idx(c, r);
            int w   = is_water(i);
            int was = s_prev[i];
            int d;
            int wn;

            s_prev[i] = (uint8_t)w;
            if (w != 0) {
                /* Went under since the last look: only counts where we
                 * looked last time, or walking would read as flooding. */
                if ((was == 0) && (out->rising != 0) && (row_seen != 0) &&
                    (c >= s_win[0]) && (c <= s_win[2])) {
                    out->flooded++;
                    wn = is_water(i - 1) + is_water(i + 1) + is_water(i - WORLD_W) +
                         is_water(i + WORLD_W);
                    d = octile(c - lc, r - lr);
                    if ((wn <= CREEK_WET_MAX) &&
                        ((out->creek_tile < 0) || (d < out->creek_d))) {
                        out->creek_tile = i;
                        out->creek_d = d;
                    }
                }
                continue;
            }
            wn = is_water(i - 1) | is_water(i + 1) | is_water(i - WORLD_W) |
                 is_water(i + WORLD_W);
            if (wn == 0) { continue; }
            d = octile(c - lc, r - lr);
            if ((out->shore_d < 0) || (d < out->shore_d)) { out->shore_d = d; }
            if ((out->rising != 0) && ((p.n < FLOOD_POINTS) || (d < p.d[p.n - 1])) &&
                (front_at(i, next) != 0)) {
                keep_point(&p, d, c - lc, r - lr, i, chan_score(i, next));
            }
        }
    }
    s_win[0] = c0;
    s_win[1] = r0;
    s_win[2] = c1;
    s_win[3] = r1;
    if (out->rising != 0) { look_ahead(out, c0, r0, c1, r1, lc, lr); }
    if (p.n > 0) {
        out->front_d = p.d[0];
        out->front_n = p.n;
        for (k = 0; k < p.n; ++k) {
            out->front_dx += p.dx[k];
            out->front_dy += p.dy[k];
        }
    }
}
