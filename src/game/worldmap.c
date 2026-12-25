/* THE CHART -- the world map screen. See worldmap.h for the data contract.
 *
 * Drawn as a chart the colony is filling in, not as a view from above: laid
 * paper, a neatline, a rose, pen coastlines, and hatched water where nobody
 * has been. Everything is generated from a handful of numbers -- there is no
 * map art and there are no map sprites, because a 30-60 island world cannot
 * afford either and a drawn chart does not want them.
 *
 * WHAT THE CHART MAY SAY, AND THAT IS THE WHOLE OF THE RULE. Nothing on this screen is
 * stated before the colony has grounds for it. An island appears once it has
 * been GLIMPSED and is then a smudge with no name and no detail; it is redrawn
 * finer and named once it has been SKETCHED from high ground -- every third
 * spoke at a glimpse, every second at a sketch, every one when walked, so what
 * you saw across the water was a rough shape and finding out changes it.
 *
 * AND THE ISLAND THEY WOKE ON IS NOT SURVEYED. It is drawn PER TILE from the
 * fog the colony actually holds, so it fills in as they walk and it goes
 * back out when the last person who had been somewhere dies. Its name, its
 * shore, its creeks, what grows on it and what its water does are five
 * separate earnings with five separate gates, and until each is met the
 * cartouche SAYS SO IN WORDS rather than leaving a blank -- a blank reads as
 * "there is nothing there", which is the one thing the colony has not earned
 * the right to say.
 *
 * THE TIDE IS DRAWN, NOT TABULATED, and it is drawn TWICE over.
 *   - The GAUGE is how much: a bar with a fixed ceiling and a tick every two
 *     metres, so a 1.6 m tide and an 11 m one are told apart across the whole
 *     world without reading either number.
 *   - The TRACE is what shape: one day of water, so two even humps, one hump,
 *     or two unequal ones. It follows the same metres-per-pixel scale as the
 *     gauge down to a floor, below which shape would be lost to rounding.
 * Both belong to the SEA rather than the island, which is why the chart
 * carries the sea's range beside its name: the tide of a place the colony has
 * not landed on is knowable from the water it sits in.
 *
 * COST. The chart is redrawn only when something changes (g_dirty) -- the sim
 * ticks on behind it, so without that it would repaint 300k procedural pixels
 * sixty times a second on a Cortex-A7 to show the same picture. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "font.h"
#include "game.h"
#include "names.h"
#include "worldgen.h"
#include "worldmap.h"
#include "art.h"

/* --- the sheet ------------------------------------------------------------ */

/* The sheet sits SHEET_IN in from the screen's edge, so the title, the tally
 * and the hints are clear of the bezel; the paper runs on under it. */
#define SHEET_IN  8      /* TUNE */
#define MAP_X0    (SHEET_IN + 4)   /* the neatline's inside edge */
#define MAP_X1    (639 - SHEET_IN - 4)
#define BAND_Y0   (SHEET_IN + 4)   /* the chart's top margin: title and the tally */
#define BAND_Y1   (BAND_Y0 + 21)
#define SEA_Y0    (BAND_Y1 + 1)    /* the water */
#define SEA_Y1    337
#define CART_Y0   342    /* the cartouche: what the cursor is on */
#define CART_Y1   445
#define HINT_Y    450

#define SEA_W     (MAP_X1 - MAP_X0 + 1)
#define SEA_H     (SEA_Y1 - SEA_Y0 + 1)

/* The charted/uncharted mask, one byte per MASK_CELL square. Coarse on
 * purpose: the ragged edge between charted and uncharted is drawn at this
 * grain, which is what makes it look like the limit of a wash rather than a
 * circle. */
#define MASK_CELL 4
#define MASK_W    ((SEA_W + MASK_CELL - 1) / MASK_CELL)
#define MASK_H    ((SEA_H + MASK_CELL - 1) / MASK_CELL)

enum { CH_NONE = 0, CH_EDGE = 1, CH_FULL = 2 };

static uint8_t g_mask[MASK_W * MASK_H];

/* --- the ink ----------------------------------------------------------------
 * Every colour is a named member of the style guide's palette, from the
 * screens' table (tools/uiart.py), so the chart cannot drift from the art. The chart's job is to
 * separate four surfaces at arm's length -- charted water, uncharted water,
 * land, and the cursor -- so those four are the ones held furthest apart. */

#define INK        UI_CHART_INK       /* the neatline and strong marks */
#define PEN        UI_CHART_PEN       /* everything drawn by hand */
#define PEN_DIM    UI_CHART_PEN_DIM   /* second-weight pen */
#define PAPER      UI_CHART_PAPER     /* the margins and the cartouche */
#define PAPER_DK   UI_CHART_PAPER_DK  /* the paper's tooth */
#define SEA_PAPER  UI_CHART_SEA       /* charted water */
#define SEA_TOOTH  UI_CHART_SEA_DK    /* its tooth */
#define VOID_PAPER UI_CHART_VOID      /* water nobody has charted */
#define VOID_DEEP  UI_CHART_VOID_DK   /* the cross-stroke in the hatching */
#define VOID_HATCH UI_CHART_VOID_HATCH /* the hatching over it */
#define LAND       UI_CHART_LAND      /* charted land */
#define LAND_BANK  UI_CHART_LAND_BANK /* the shore band inside the coastline */
#define GHOST      UI_CHART_PAPER_DK  /* a shape seen and not visited */
#define GHOST_INK  UI_CHART_PEN       /* its broken outline */
#define SHOAL      UI_CHART_SEA_DK    /* the dotted shallows round a charted coast */
#define HOME_INK   UI_CHART_HOME      /* reserved for the colony */
#define CURSOR_INK UI_CHART_CURSOR    /* reserved for the cursor */
#define DIM_INK    UI_CHART_HINT_DIM  /* a hint for a button that would do nothing */

/* --- small integer helpers -------------------------------------------------- */

static uint32_t hash32(uint32_t v)
{
    v ^= v >> 16;
    v *= 0x7FEB352Du;
    v ^= v >> 15;
    v *= 0x846CA68Bu;
    v ^= v >> 16;
    return v;
}

static int iabs(int v) { return (v < 0) ? -v : v; }

/* --- the world's shapes ------------------------------------------------------
 * An island is a star-shaped polygon about its centre: WMAP_SPOKES radii, each
 * the mean radius pushed in or out by its own seed, then smoothed once so the
 * coast undulates instead of bristling. Cheap, and it is the same trick the
 * site generator will use at a different scale. */

#define WMAP_SPOKES 24

static const int16_t SPOKE_X[WMAP_SPOKES] = {
      256,   247,   222,   181,   128,    66,     0,   -66,
     -128,  -181,  -222,  -247,  -256,  -247,  -222,  -181,
     -128,   -66,     0,    66,   128,   181,   222,   247,
};
static const int16_t SPOKE_Y[WMAP_SPOKES] = {
        0,    66,   128,   181,   222,   247,   256,   247,
      222,   181,   128,    66,     0,   -66,  -128,  -181,
     -222,  -247,  -256,  -247,  -222,  -181,  -128,   -66,
};

/* One day of tide at 64 samples, amplitude +-100. */
static const int16_t COS64[64] = {
     100,  100,   98,   96,   92,   88,   83,   77,
      71,   63,   56,   47,   38,   29,   20,   10,
       0,  -10,  -20,  -29,  -38,  -47,  -56,  -63,
     -71,  -77,  -83,  -88,  -92,  -96,  -98, -100,
    -100, -100,  -98,  -96,  -92,  -88,  -83,  -77,
     -71,  -63,  -56,  -47,  -38,  -29,  -20,  -10,
       0,   10,   20,   29,   38,   47,   56,   63,
      71,   77,   83,   88,   92,   96,   98,  100,
};

/* The water level at sample `t` of a day, -100..100, for a regime.
 * MIXED is the sum of a semidiurnal and a quarter-cycle-lagged diurnal
 * component, which is how the real inequality arises: it comes out with two
 * unequal highs AND two unequal lows rather than a drawn cartoon of one. */
static int tide_sample(int regime, int t)
{
    int semi = COS64[(t * 2) & 63];
    int diur = COS64[t & 63];

    if (regime == WMAP_DIURNAL)  { return diur; }
    if (regime == WMAP_MIXED) {
        int v = ((semi * 70) + (COS64[(t + 8) & 63] * 30)) / 100;

        return (v * 110) / 100;   /* back up to a peak of 100: range means range */
    }
    return semi;
}

/* --- world to chart ---------------------------------------------------------- */

static int chart_x(int wx) { return MAP_X0 + ((wx * SEA_W) / WMAP_WORLD_W); }
static int chart_y(int wy) { return SEA_Y0 + ((wy * SEA_H) / WMAP_WORLD_H); }
static int chart_r(int wr) { return (wr * SEA_W) / WMAP_WORLD_W; }

/* --- pixels ------------------------------------------------------------------ */

static void put(fb_t *fb, int x, int y, uint32_t c)
{
    if ((x < 0) || (y < 0) || (x >= fb->w) || (y >= fb->h)) { return; }
    fb->pixels[(y * fb->pitch) + x] = c;
}

/* Clipped to the water: the chart's drawing must not spill into the margins. */
static void put_sea(fb_t *fb, int x, int y, uint32_t c)
{
    if ((x < MAP_X0) || (x > MAP_X1) || (y < SEA_Y0) || (y > SEA_Y1)) { return; }
    fb->pixels[(y * fb->pitch) + x] = c;
}

/* `dash` 0 draws solid; otherwise one pixel in `dash` is left out, which is
 * how a sighted coast is told from a charted one without a second colour. */
static void line_sea(fb_t *fb, int x0, int y0, int x1, int y1, uint32_t c, int dash)
{
    int dx = iabs(x1 - x0);
    int dy = -iabs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    int n = 0;
    int guard = (dx - dy) + 2;

    while (guard-- > 0) {
        int e2;

        if ((dash == 0) || (((n / 3) % dash) != 0)) { put_sea(fb, x0, y0, c); }
        n++;
        if ((x0 == x1) && (y0 == y1)) { break; }
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void rect_fill(fb_t *fb, int x0, int y0, int x1, int y1, uint32_t c)
{
    int y;

    for (y = y0; y <= y1; ++y) {
        int x;

        if ((y < 0) || (y >= fb->h)) { continue; }
        for (x = x0; x <= x1; ++x) {
            if ((x < 0) || (x >= fb->w)) { continue; }
            fb->pixels[(y * fb->pitch) + x] = c;
        }
    }
}

static void rect_line(fb_t *fb, int x0, int y0, int x1, int y1, uint32_t c)
{
    int i;

    for (i = x0; i <= x1; ++i) { put(fb, i, y0, c); put(fb, i, y1, c); }
    for (i = y0; i <= y1; ++i) { put(fb, x0, i, c); put(fb, x1, i, c); }
}

/* --- the state the screen holds ---------------------------------------------- */

static const wmap_world_t *g_w;
static int g_cur = -1;      /* island under the cursor, -1 = none visible */
static int g_chosen = -1;
static int g_dirty = 1;

/* --- island outlines ---------------------------------------------------------- */

/* Fill `rad` with this island's coastal radii in pixels. A sighted island is
 * built from every third spoke, held flat between them: a silhouette across
 * water has no detail in it, and pretending otherwise would be the chart
 * lying. */
static void island_radii(const wmap_island_t *is, int rad[WMAP_SPOKES])
{
    int base = chart_r(is->radius);
    int raw[WMAP_SPOKES];
    /* HOW FINE THE COAST IS DRAWN IS HOW WELL IT IS KNOWN: every spoke when
     * it has been walked, every second from a sketch, every third from a
     * smudge over the horizon. */
    int step = (is->know >= WMAP_CHARTED) ? 1
               : ((is->know == WMAP_SKETCHED) ? 2 : 3);
    int k;

    if (base < 3) { base = 3; }
    for (k = 0; k < WMAP_SPOKES; ++k) {
        int anchor = (k / step) * step;
        uint32_t h = hash32(is->shape_seed + ((uint32_t)anchor * 2654435761u));

        raw[k] = (base * (66 + (int)(h % 62u))) / 100;   /* 0.66x .. 1.27x */
    }
    /* One smoothing pass: a coast undulates, it does not bristle. */
    for (k = 0; k < WMAP_SPOKES; ++k) {
        int a = raw[(k + WMAP_SPOKES - 1) % WMAP_SPOKES];
        int b = raw[k];
        int c = raw[(k + 1) % WMAP_SPOKES];

        rad[k] = ((a + c) + (b * 2)) / 4;
    }
}

static void island_poly(const wmap_island_t *is, int scale_pct,
                        int vx[WMAP_SPOKES], int vy[WMAP_SPOKES])
{
    int rad[WMAP_SPOKES];
    int cx = chart_x(is->x);
    int cy = chart_y(is->y);
    int k;

    island_radii(is, rad);
    for (k = 0; k < WMAP_SPOKES; ++k) {
        int r = (rad[k] * scale_pct) / 100;

        vx[k] = cx + ((SPOKE_X[k] * r) / 256);
        vy[k] = cy + ((SPOKE_Y[k] * r) / 256);
    }
}

/* Scanline spans of a star-shaped polygon, gathered by walking its edges. */
#define SPAN_MAX 128
static int16_t g_span_lo[SPAN_MAX];
static int16_t g_span_hi[SPAN_MAX];

static void poly_spans(const int vx[WMAP_SPOKES], const int vy[WMAP_SPOKES],
                       int *out_y0, int *out_y1)
{
    int y0 = vy[0];
    int y1 = vy[0];
    int k;

    for (k = 1; k < WMAP_SPOKES; ++k) {
        if (vy[k] < y0) { y0 = vy[k]; }
        if (vy[k] > y1) { y1 = vy[k]; }
    }
    if ((y1 - y0) >= SPAN_MAX) { y1 = (y0 + SPAN_MAX) - 1; }
    for (k = 0; k <= (y1 - y0); ++k) {
        g_span_lo[k] = 0x7FFF;
        g_span_hi[k] = -0x7FFF;
    }
    for (k = 0; k < WMAP_SPOKES; ++k) {
        int j = (k + 1) % WMAP_SPOKES;
        int steps = iabs(vy[j] - vy[k]);
        int s;

        for (s = 0; s <= steps; ++s) {
            int y = (steps == 0) ? vy[k]
                                 : (vy[k] + (((vy[j] - vy[k]) * s) / steps));
            int x = (steps == 0) ? vx[k]
                                 : (vx[k] + (((vx[j] - vx[k]) * s) / steps));
            int i = y - y0;

            if ((i < 0) || (i >= SPAN_MAX)) { continue; }
            if (x < g_span_lo[i]) { g_span_lo[i] = (int16_t)x; }
            if (x > g_span_hi[i]) { g_span_hi[i] = (int16_t)x; }
            if (steps == 0) {
                if (vx[j] < g_span_lo[i]) { g_span_lo[i] = (int16_t)vx[j]; }
                if (vx[j] > g_span_hi[i]) { g_span_hi[i] = (int16_t)vx[j]; }
            }
        }
    }
    *out_y0 = y0;
    *out_y1 = y1;
}

/* `dither` 0 fills solid; 2 fills every other pixel, for a shape the colony
 * has only seen. */
static void poly_fill(fb_t *fb, const int vx[WMAP_SPOKES], const int vy[WMAP_SPOKES],
                      uint32_t c, int dither)
{
    int y0;
    int y1;
    int y;

    poly_spans(vx, vy, &y0, &y1);
    for (y = y0; y <= y1; ++y) {
        int i = y - y0;
        int x;

        if (g_span_lo[i] > g_span_hi[i]) { continue; }
        for (x = g_span_lo[i]; x <= g_span_hi[i]; ++x) {
            if ((dither > 0) && ((((x / 2) + (y / 2)) % dither) != 0)) { continue; }
            put_sea(fb, x, y, c);
        }
    }
}

static void poly_edge(fb_t *fb, const int vx[WMAP_SPOKES], const int vy[WMAP_SPOKES],
                      uint32_t c, int dash)
{
    int k;

    for (k = 0; k < WMAP_SPOKES; ++k) {
        int j = (k + 1) % WMAP_SPOKES;

        line_sea(fb, vx[k], vy[k], vx[j], vy[j], c, dash);
    }
}

/* --- the charted/uncharted mask ------------------------------------------------
 * A disc of charted water around every island the colony has charted, with a
 * lumpy edge: the noise is looked up in 8-pixel patches rather than per cell,
 * so the limit reads as a hand-drawn boundary and not as speckle. */
static void mask_build(void)
{
    int by;

    (void)memset(g_mask, CH_NONE, sizeof g_mask);
    for (by = 0; by < MASK_H; ++by) {
        int py = SEA_Y0 + (by * MASK_CELL) + (MASK_CELL / 2);
        int bx;

        for (bx = 0; bx < MASK_W; ++bx) {
            int px = MAP_X0 + (bx * MASK_CELL) + (MASK_CELL / 2);
            int best = CH_NONE;
            int i;

            for (i = 0; i < g_w->n_islands; ++i) {
                const wmap_island_t *is = &g_w->islands[i];
                int r;
                int dx;
                int dy;
                int d2;
                int jit;

                /* CHARTED WATER, NOT A CHARTED ISLAND. The home island's wash
                 * is the water the colony can SEE from the ground it holds,
                 * and the island under it is not charted at all. */
                if (is->charted_r == 0u) { continue; }
                r = chart_r(is->charted_r);
                if (r <= 0) { continue; }
                dx = px - chart_x(is->x);
                dy = py - chart_y(is->y);
                if ((iabs(dx) > (r + 8)) || (iabs(dy) > (r + 8))) { continue; }
                jit = (int)(hash32(is->shape_seed ^ (uint32_t)((bx / 2) * 73)
                                   ^ (uint32_t)((by / 2) * 9173)) % 21u) - 10;
                r += (r * jit) / 100;
                d2 = (dx * dx) + (dy * dy);
                if (d2 <= ((r - 7) * (r - 7))) { best = CH_FULL; }
                else if ((d2 <= (r * r)) && (best < CH_EDGE)) { best = CH_EDGE; }
                if (best == CH_FULL) { break; }
            }
            g_mask[(by * MASK_W) + bx] = (uint8_t)best;
        }
    }
}

/* --- the water ------------------------------------------------------------------ */

static void draw_water(fb_t *fb)
{
    int y;

    for (y = SEA_Y0; y <= SEA_Y1; ++y) {
        int by = (y - SEA_Y0) / MASK_CELL;
        int x;

        for (x = MAP_X0; x <= MAP_X1; ++x) {
            int bx = (x - MAP_X0) / MASK_CELL;
            int m = (int)g_mask[(by * MASK_W) + bx];
            uint32_t c;

            /* The limit of the survey is a dithered band, alternating block by
             * block: the wash runs out, it does not stop at a line. */
            if ((m == CH_EDGE) && (((bx + by) & 1) == 0)) { m = CH_FULL; }

            if (m == CH_FULL) {
                c = ((((x * 5) + (y * 3)) & 31) == 0) ? SEA_TOOTH : SEA_PAPER;
            } else {
                c = VOID_PAPER;
                /* Uncharted water is HATCHED, never blank: blank would read as
                 * "there is nothing here", and the colony has not earned that.
                 * Two strokes at different weights, and the heavy one is broken
                 * -- an unbroken rule would read as machine-ruled shading. */
                if (((x + y) & 7) == 0) {
                    c = ((((x / 3) + (y / 5)) % 7) == 0) ? VOID_PAPER : VOID_HATCH;
                } else if (((x - y) & 7) == 0) {
                    c = VOID_DEEP;
                }
            }
            fb->pixels[(y * fb->pitch) + x] = c;
        }
    }
}

/* Rhumb lines from the rose, as a chart has them: sixteen faint dotted rays
 * across the whole sheet. They cost a Bresenham walk each and they are the
 * cheapest thing on the screen that says "chart" rather than "map". */
static void draw_rhumbs(fb_t *fb, int cx, int cy)
{
    static const int DX[16] = { 256, 237, 181,  98,   0, -98, -181, -237,
                               -256, -237, -181, -98,  0,  98,  181,  237 };
    static const int DY[16] = {   0,  98,  181, 237, 256, 237,  181,   98,
                                  0, -98, -181, -237, -256, -237, -181, -98 };
    int k;

    for (k = 0; k < 16; ++k) {
        int t;

        for (t = 26; t < 900; t += 5) {
            int x = cx + ((DX[k] * t) / 256);
            int y = cy + ((DY[k] * t) / 256);

            if ((x < MAP_X0) && (y < SEA_Y0)) { break; }
            put_sea(fb, x, y, PEN_DIM);
        }
    }
}

/* --- the rose --------------------------------------------------------------------
 * Four long points and four short, drawn as filled triangles from their
 * midlines, with the cardinal letters set outside. Generated: eight lines and
 * a loop, no sprite. */
static void draw_rose(fb_t *fb, int cx, int cy, int r)
{

    static const int DX[8] = {  0,  1,  1,  1,  0, -1, -1, -1 };
    static const int DY[8] = { -1, -1,  0,  1,  1,  1,  0, -1 };
    int k;
    int i;

    for (k = 0; k < 8; ++k) {
        int len = ((k & 1) == 0) ? r : ((r * 52) / 100);
        int tipx = cx + (DX[k] * len);
        int tipy = cy + (DY[k] * len);
        int w = (len * 22) / 100;
        int px = -DY[k] * w;
        int py = DX[k] * w;

        /* Two edges from the tip to either shoulder; the point is left open,
         * which is how the classic rose is drawn. */
        line_sea(fb, tipx, tipy, cx + px, cy + py, PEN, 0);
        line_sea(fb, tipx, tipy, cx - px, cy - py, PEN, 0);
    }
    for (i = 0; i < r; ++i) {
        /* A dotted meridian through the rose, north up. */
        if ((i & 3) == 0) { put_sea(fb, cx, cy - i, PEN); }
    }
}

/* The four letters go on after the islands, each on a scrap of paper: an
 * island can reach the rose's west arm, and a letter under land is no letter. */
static void draw_rose_letters(fb_t *fb, int cx, int cy, int r)
{
    static const char *const L[4] = { "N", "E", "S", "W" };
    int lx[4];
    int ly[4];
    int k;

    lx[0] = cx - 2;           ly[0] = (cy - r) - 11;
    lx[1] = (cx + r) + 4;     ly[1] = cy - 7;
    lx[2] = cx - 2;           ly[2] = (cy + r) + 4;
    lx[3] = (cx - r) - 14;    ly[3] = cy - 7;
    for (k = 0; k < 4; ++k) {
        rect_fill(fb, lx[k] - 1, ly[k] - 1, lx[k] + 10, ly[k] + 14, PAPER);
        (void)font_draw_over(fb, lx[k], ly[k], L[k], (k == 0) ? INK : PEN, 2);
    }
}

/* --- the tide trace ----------------------------------------------------------------
 * `px_per_m` is shared by every trace on the screen, so height means the same
 * thing wherever it is read -- but with a FLOOR. Drawn strictly to scale, a
 * 1.6 m tide is two pixels and its SHAPE disappears, and the shape is the part
 * that matters: one hump a day or two, and whether the two are even. The floor
 * costs the small end of the magnitude reading, which the gauge beside it
 * carries anyway, and buys back the regime at every range. */
#define WMAP_TRACE_MIN_HALF 6   /* TUNE: the amplitude below which shape is lost */
static void draw_tide_trace(fb_t *fb, int x, int y_mid, int w, int px_per_m,
                            int range_cm, int regime, uint32_t ink, int staff)
{
    int half = ((range_cm * px_per_m) / 200);
    int prev;
    int i;

    if (half < WMAP_TRACE_MIN_HALF) { half = WMAP_TRACE_MIN_HALF; }
    prev = y_mid - ((tide_sample(regime, 0) * half) / 100);
    /* The datum: mean water, dotted, so the trace has something to swing about. */
    for (i = 0; i < w; i += 3) { put(fb, x + i, y_mid, ink); }

    for (i = 0; i < w; ++i) {
        int t = (i * 64) / w;
        int v = y_mid - ((tide_sample(regime, t) * half) / 100);
        int a = (v < prev) ? v : prev;
        int b = (v < prev) ? prev : v;
        int yy;

        for (yy = a; yy <= b; ++yy) { put(fb, x + i, yy, ink); }
        prev = v;
    }
    if (staff != 0) {
        /* A metre staff at the left, one tick per metre on the same scale. A
         * small tide is a couple of ticks you can count; a great one is a
         * block, and that is the reading. */
        int m;

        for (m = 0; m <= (range_cm / 100); ++m) {
            int yy = (y_mid + half) - (m * px_per_m);

            put(fb, x - 4, yy, ink);
            put(fb, x - 3, yy, ink);
        }
        for (i = (y_mid - half); i <= (y_mid + half); ++i) { put(fb, x - 5, i, ink); }
    }
}

/* THE RANGE GAUGE. A bar of fixed height with a fixed ceiling, the island's
 * range filled in from the bottom and a tick every WMAP_GAUGE_STEP_M. The
 * trace alone cannot carry magnitude at this size -- a 1.6 m tide drawn to
 * scale is four pixels and reads as "no tide at all" rather than "a small
 * one". The gauge gives the small tide something to be small AGAINST, which is
 * the whole difficulty with showing range without a table of numbers. */
#define WMAP_GAUGE_CEIL_M   12   /* TUNE: above the largest range on Earth (11.7 m) */
#define WMAP_GAUGE_STEP_M   2    /* TUNE */
#define WMAP_GAUGE_H        42   /* TUNE: pixels for the whole ceiling */

static void draw_range_gauge(fb_t *fb, int x, int y_bot, int range_cm)
{
    int fill = (range_cm * WMAP_GAUGE_H) / (WMAP_GAUGE_CEIL_M * 100);
    int m;
    int k;

    if (fill < 2) { fill = 2; }
    if (fill > WMAP_GAUGE_H) { fill = WMAP_GAUGE_H; }
    rect_line(fb, x, y_bot - WMAP_GAUGE_H, x + 9, y_bot, PEN);
    rect_fill(fb, x + 1, y_bot - fill, x + 8, y_bot - 1, INK);
    for (m = WMAP_GAUGE_STEP_M; m < WMAP_GAUGE_CEIL_M; m += WMAP_GAUGE_STEP_M) {
        int yy = y_bot - ((m * WMAP_GAUGE_H) / WMAP_GAUGE_CEIL_M);

        for (k = 11; k <= 18; ++k) { put(fb, x + k, yy, INK); }
    }
}

static const char *regime_words(int regime)
{
    if (regime == WMAP_DIURNAL) { return "ONE TIDE A DAY"; }
    if (regime == WMAP_MIXED)   { return "TWO, ONE HIGHER"; }
    return "TWO EVEN TIDES";
}

static const char *coast_words(int coast)
{
    static const char *const W[WMAP_COAST_COUNT] = {
        "LOW SANDS", "MARSH AND CREEK", "CLIFFS AND ROCKS",
        "DROWNED HILLS", "REEF AND SHOAL"
    };

    return W[(coast < WMAP_COAST_COUNT) ? coast : 0];
}

/* THE RESOURCE LINE SAYS HOW MUCH, NOT ONLY WHETHER, and it says it in two
 * groups rather than by tagging each word.
 *
 * `WOOD CLAY(LITTLE) REED STONE` was the first shape and it OVERRAN THE COLUMN
 * -- seen, not reasoned: the cartouche draws through `cart_line`, which crops
 * to the island column, and the line came out `...CLAY(LITTLE) RE`. Two
 * qualifiers would have cropped three words. Grouping keeps the worst case
 * (two scarce, two plentiful) at 28 characters against about 33, and it reads
 * like a person: what is here, and what there is little of.
 *
 * `WMAP_SCARCE_*` shares the `WMAP_RES_*` bit values, checked below, so one
 * mask serves both questions. */
static void res_line(char *out, size_t cap, const wmap_island_t *is)
{
    static const char *const NAME[4] = { "WOOD", "CLAY", "REED", "STONE" };
    unsigned bit;
    int      i;
    int      any = 0;

    out[0] = '\0';
    for (i = 0, bit = WMAP_RES_WOOD; i < 4; ++i, bit <<= 1) {
        if (((is->resources & bit) == 0u) || ((is->scarce & bit) != 0u)) { continue; }
        if (any != 0) { (void)strncat(out, " ", cap - strlen(out) - 1u); }
        (void)strncat(out, NAME[i], cap - strlen(out) - 1u);
        any = 1;
    }
    if (is->scarce == 0u) {
        if (any == 0) { (void)strncat(out, "NOTHING WE KNOW OF", cap - 1u); }
        return;
    }
    (void)strncat(out, (any != 0) ? "  LITTLE " : "LITTLE ", cap - strlen(out) - 1u);
    any = 0;
    for (i = 0, bit = WMAP_RES_WOOD; i < 4; ++i, bit <<= 1) {
        if ((is->scarce & bit) == 0u) { continue; }
        if (any != 0) { (void)strncat(out, " ", cap - strlen(out) - 1u); }
        (void)strncat(out, NAME[i], cap - strlen(out) - 1u);
        any = 1;
    }
}

static uint8_t scarce_of(const site_t *s)
{
    unsigned r = 0u;
    unsigned b;

    for (b = (unsigned)SITE_RES_WOOD; b <= (unsigned)SITE_RES_STONE; b <<= 1) {
        if (worldgen_yield(s, (uint8_t)b) == WORLDGEN_YIELD_LITTLE) { r |= b; }
    }
    return (uint8_t)r;
}

/* "4M" / "11M" -- whole metres, and a half where it matters below 3 m. */
static void range_words(char *buf, size_t cap, int range_cm)
{
    if (range_cm < 300) {
        (void)snprintf(buf, cap, "%d.%dM", range_cm / 100, (range_cm % 100) / 10);
    } else {
        (void)snprintf(buf, cap, "%dM", (range_cm + 50) / 100);
    }
}

/* --- islands ------------------------------------------------------------------------ */

/* The height of a sea's two-line label block. Declared here because the island
 * names must know what the sea names took. */
#define LABEL_H 32

/* --- THE ISLAND THEY WOKE ON, DRAWN FROM THE FOG --------------------
 *
 * NOT THE STAR POLYGON. Every other island on the sheet is a shape generated
 * from a seed, because a shape seen across water is all anybody has. This one
 * is the site's OWN GROUND, cell by cell, and only the cells the colony holds
 * -- so it is not a silhouette that appears, it is a sketch that grows, and
 * the two do not look alike. Where the colony has nothing, nothing is drawn
 * and the hatched water shows through: the chart does not guess at the rest of
 * the island from the part it has.
 *
 * THE COASTLINE IS THE EDGE OF WHAT IS KNOWN, not the edge of the island. A
 * pen stroke goes wherever known ground meets water or meets fog, so the line
 * round a half-walked island closes across the middle of it -- which is what a
 * surveyor's unfinished sheet actually looks like and is the honest picture. */
static int sketch_at(const wmap_home_t *h, int gx, int gy)
{
    if ((gx < 0) || (gy < 0) || (gx >= WMAP_SKETCH_N) || (gy >= WMAP_SKETCH_N)) {
        return (int)WMAP_G_UNKNOWN;
    }
    return (int)h->cell[(gy * WMAP_SKETCH_N) + gx];
}

/* A COASTLINE IS DRAWN WHERE THEY HAVE SEEN THE SEA MEET THE LAND, and only
 * there. The first build inked every edge of the known region, including the
 * one facing the fog, and the result was a solid island with a closed outline
 * -- a colony four days ashore looked exactly like one that had walked the
 * whole coast, which is the one thing this screen is for. Ground that runs off
 * into fog now simply STOPS, unruled, the way an unfinished survey does. */
static int sketch_shore(const wmap_home_t *h, int gx, int gy)
{
    return ((sketch_at(h, gx - 1, gy) == (int)WMAP_G_WATER) ||
            (sketch_at(h, gx + 1, gy) == (int)WMAP_G_WATER) ||
            (sketch_at(h, gx, gy - 1) == (int)WMAP_G_WATER) ||
            (sketch_at(h, gx, gy + 1) == (int)WMAP_G_WATER)) ? 1 : 0;
}

static void draw_home_sketch(fb_t *fb, int i)
{
    const wmap_island_t *is = &g_w->islands[i];
    const wmap_home_t   *h  = &g_w->home;
    int cx = chart_x(is->x);
    int cy = chart_y(is->y);
    int r  = chart_r(is->radius);
    int side;
    int py;

    if (r < 3) { r = 3; }
    side = (2 * r) + 1;
    for (py = cy - r; py <= (cy + r); ++py) {
        int gy = ((py - (cy - r)) * WMAP_SKETCH_N) / side;
        int px;

        for (px = cx - r; px <= (cx + r); ++px) {
            int gx = ((px - (cx - r)) * WMAP_SKETCH_N) / side;
            int g  = (int)h->cell[(gy * WMAP_SKETCH_N) + gx];

            if (g <= (int)WMAP_G_WATER) { continue; }   /* fog, or open water */
            if (sketch_shore(h, gx, gy) != 0) { put_sea(fb, px, py, PEN); continue; }
            put_sea(fb, px, py, (g == (int)WMAP_G_LAND) ? LAND : LAND_BANK);
        }
    }
}

/* --- AND THE SAME SKETCH BIG ENOUGH TO READ ------------------------------
 *
 * `[SEEN, NOT REASONED.]` The sheet holds the whole world at one scale and
 * must keep doing so -- a chart that reframed itself would make "we found
 * something" look like "everything moved" -- and at that scale an island is
 * TWENTY PIXELS ACROSS. The first build drew the fog there and it was a blob:
 * you could not tell a colony four days ashore from one that had walked the
 * whole coast, which is the one thing the screen exists to show.
 *
 * SO THE HOME ISLAND GETS AN INSET, which is what a chart does and not an
 * invention: a plan of the home ground at its own larger scale, boxed and
 * ruled in a corner of the sheet. It is a LITTLE CHART, hatched where the
 * colony has nothing exactly as the big one is, so the fog reads the same way
 * in both. It appears only when there is a colony to have fog.
 *
 * IT TAKES ITS CORNER BY DISTANCE FROM THE ISLAND IT DESCRIBES, and never the
 * rose's, so it never lands on the thing it is a magnification of. */
#define INSET_CELL  2                                  /* pixels per sketch cell */
#define INSET_PAD   5
#define INSET_MIN_W ((WMAP_SKETCH_N * INSET_CELL) + (INSET_PAD * 2))
#define INSET_H     (INSET_MIN_W + 16)                 /* room for a 2x title */

static int g_inset_x = -1;
static int g_inset_y;
static int g_inset_w = INSET_MIN_W;   /* widens to hold the title at 2x */

static const char *inset_title(int home_i)
{
    return (g_w->home.named != 0) ? g_w->islands[home_i].name : "THIS SHORE";
}

static int inset_clashes(int x, int y, int w, int h)
{
    if (g_inset_x < 0)                       { return 0; }
    if ((x + w) < (g_inset_x - 4))           { return 0; }
    if (x > ((g_inset_x + g_inset_w) + 4))     { return 0; }
    if ((y + h) < (g_inset_y - 4))           { return 0; }
    if (y > ((g_inset_y + INSET_H) + 4))     { return 0; }
    return 1;
}

static uint32_t sketch_ink(const wmap_home_t *h, int gx, int gy, int px, int py)
{
    int g = (int)h->cell[(gy * WMAP_SKETCH_N) + gx];

    if (g == (int)WMAP_G_UNKNOWN) {
        /* The same hatching the sheet's uncharted water carries, so fog looks
         * like fog at both scales. */
        if (((px + py) & 7) == 0) { return VOID_HATCH; }
        if (((px - py) & 7) == 0) { return VOID_DEEP; }
        return VOID_PAPER;
    }
    if (g == (int)WMAP_G_WATER) { return SEA_PAPER; }
    if (sketch_shore(h, gx, gy) != 0) { return PEN; }
    return (g == (int)WMAP_G_LAND) ? LAND : LAND_BANK;
}

static void place_inset(int home_i)
{
    int CX[3];
    static const int CY[3] = { SEA_Y0 + 6, SEA_Y1 - 5 - INSET_H,
                               SEA_Y1 - 5 - INSET_H };
    int hx = (home_i >= 0) ? chart_x(g_w->islands[home_i].x) : (MAP_X0 + SEA_W / 2);
    int hy = (home_i >= 0) ? chart_y(g_w->islands[home_i].y) : (SEA_Y0 + SEA_H / 2);
    long best = -1L;
    int  k;

    g_inset_w = ((int)strlen(inset_title(home_i)) * 12) - 1 + (INSET_PAD * 2);
    if (g_inset_w < INSET_MIN_W) { g_inset_w = INSET_MIN_W; }
    CX[0] = UI_SAFE;
    CX[1] = UI_SAFE;
    CX[2] = (639 - UI_SAFE) - g_inset_w;
    /* Three corners, not four: the rose owns the fourth. */
    g_inset_x = CX[0];
    g_inset_y = CY[0];
    for (k = 0; k < 3; ++k) {
        long dx = (long)((CX[k] + (g_inset_w / 2)) - hx);
        long dy = (long)((CY[k] + (INSET_H / 2)) - hy);
        long d2 = (dx * dx) + (dy * dy);

        if (d2 > best) { best = d2; g_inset_x = CX[k]; g_inset_y = CY[k]; }
    }
}

static void draw_home_inset(fb_t *fb, int home_i)
{
    const wmap_home_t   *h  = &g_w->home;
    const char          *title = inset_title(home_i);
    int x0 = g_inset_x + ((g_inset_w - (WMAP_SKETCH_N * INSET_CELL)) / 2);
    int y0 = g_inset_y + INSET_PAD + 16;
    int gy;

    rect_fill(fb, g_inset_x, g_inset_y, g_inset_x + g_inset_w, g_inset_y + INSET_H,
              PAPER);
    rect_line(fb, g_inset_x, g_inset_y, g_inset_x + g_inset_w, g_inset_y + INSET_H,
              INK);
    rect_line(fb, g_inset_x + 2, g_inset_y + 2, (g_inset_x + g_inset_w) - 2,
              (g_inset_y + INSET_H) - 2, PEN);
    (void)font_draw(fb, g_inset_x + INSET_PAD, g_inset_y + 5, title,
                    (h->named != 0) ? HOME_INK : PEN, PAPER, 2);
    for (gy = 0; gy < WMAP_SKETCH_N; ++gy) {
        int gx;

        for (gx = 0; gx < WMAP_SKETCH_N; ++gx) {
            int dy;

            for (dy = 0; dy < INSET_CELL; ++dy) {
                int dx;

                for (dx = 0; dx < INSET_CELL; ++dx) {
                    int px = x0 + (gx * INSET_CELL) + dx;
                    int py = y0 + (gy * INSET_CELL) + dy;

                    put(fb, px, py, sketch_ink(h, gx, gy, px, py));
                }
            }
        }
    }
}

static void draw_island(fb_t *fb, int i)
{
    const wmap_island_t *is = &g_w->islands[i];
    int vx[WMAP_SPOKES];
    int vy[WMAP_SPOKES];
    int cy = chart_y(is->y);

    if ((is->home != 0) && (g_w->home.have != 0)) {
        draw_home_sketch(fb, i);
        return;
    }
    if (is->know == WMAP_UNKNOWN) { return; }

    if (is->know <= WMAP_SKETCHED) {
        /* Seen, not visited: a ghost and a broken outline. No shore, no shoal
         * -- the colony has none of that. A GLIMPSE is dithered away to half
         * and broken every third pixel; a SKETCH is solid and nearly ruled,
         * because at that range it is a shape rather than a rumour. */
        int dither = (is->know == WMAP_SKETCHED) ? 0 : 2;
        int dash   = (is->know == WMAP_SKETCHED) ? 6 : 3;

        island_poly(is, 100, vx, vy);
        poly_fill(fb, vx, vy, GHOST, dither);
        poly_edge(fb, vx, vy, GHOST_INK, dash);
        return;
    }

    /* The shallows first, as a chart's depth contour: dotted, outside the
     * coast, and only round an island the colony has actually surveyed. */
    island_poly(is, 124, vx, vy);
    poly_edge(fb, vx, vy, SHOAL, 4);
    island_poly(is, 100, vx, vy);
    poly_fill(fb, vx, vy, LAND_BANK, 0);
    poly_edge(fb, vx, vy, PEN, 0);
    island_poly(is, 80, vx, vy);
    poly_fill(fb, vx, vy, LAND, 0);

    (void)cy;
}

/* The island names, drawn after everything else on the sheet. A name that a
 * sea's label or the cursor had crossed would be the one thing on the chart
 * the player cannot re-derive from the picture.
 *
 * AND AN ISLAND'S NAME YIELDS TO A SEA'S, which is new with the generator and
 * is a crowding problem the placeholder could not produce. The sea labels are
 * placed first, against every charted island; with forty islands charted --
 * which is exactly what the landing chart is -- the search runs out of clear
 * water and a sea's name lands where it must. The island names are drawn after
 * it, so without this they overprint the one label that names the water.
 *
 * TRIED BELOW, THEN ABOVE, THEN WITHHELD. Below is the chart's habit; above is
 * the same distance the other way and costs nothing to read; and a name the
 * screen cannot fit is left off rather than printed through another, because
 * the cartouche names whatever the cursor is on and a crossed-out name names
 * nothing. */
/* The rose's patch of sheet, which a label must not land on. */
static int g_rose_x;
static int g_rose_y;
static int g_rose_r;

static int g_seal_x[WMAP_MAX_SEAS];
static int g_seal_y[WMAP_MAX_SEAS];
static int g_seal_w[WMAP_MAX_SEAS];
static int g_seal_n;

/* WHAT A NAME AT 2X COSTS, AND WHAT IT BUYS.
 *
 * A name at 1x was 0.8 mm tall on the Miyoo and could not be read. At 2x a
 * name is 12 px a letter, and 43 of them cannot all stand on one sheet without
 * crossing each other or the shapes. So the chart names the island under the
 * cursor, the colony's own island, and the few nearest the cursor, each
 * placed where it crosses nothing; the rest are left unnamed until the cursor
 * comes near them. The cartouche below still names whatever the cursor is on,
 * and the note on the sheet says the others are held back. */
#define NAME_NEAR  5    /* TUNE: neighbours named besides the cursor and home */
#define NAME_H     14   /* a 2x line */
#define NAME_MAX   (NAME_NEAR + 2)

static int g_nm_x[NAME_MAX + 1];
static int g_nm_y[NAME_MAX + 1];
static int g_nm_w[NAME_MAX + 1];
static int g_nm_n;

static int boxes_meet(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh)
{
    return ((ax < (bx + bw)) && (bx < (ax + aw)) &&
            (ay < (by + bh)) && (by < (ay + ah))) ? 1 : 0;
}

/* Would a plate at x,y (w by h, margins included) cross anything drawn?
 * `skip` is the island the plate belongs to, whose own shape it hangs beside. */
static int plate_clashes(int x, int y, int w, int h, int skip, int strict)
{
    int k;

    if ((x < UI_SAFE) || ((x + w) > (639 - UI_SAFE))) { return 1; }
    if ((y < (SEA_Y0 + 2)) || ((y + h) > (SEA_Y1 - 2))) { return 1; }
    if (inset_clashes(x, y, w, h) != 0) { return 1; }
    if (boxes_meet(x, y, w, h, (g_rose_x - g_rose_r) - 18, (g_rose_y - g_rose_r) - 18,
                   (g_rose_r * 2) + 36, (g_rose_r * 2) + 36) != 0) { return 1; }
    for (k = 0; (strict != 0) && (k < g_seal_n); ++k) {
        if (boxes_meet(x, y, w, h, g_seal_x[k] - 7, g_seal_y[k] - 5,
                       g_seal_w[k] + 13, LABEL_H + 6) != 0) { return 1; }
    }
    for (k = 0; k < g_nm_n; ++k) {
        if (boxes_meet(x, y, w, h, g_nm_x[k] - 2, g_nm_y[k] - 1,
                       g_nm_w[k] + 4, NAME_H + 2) != 0) { return 1; }
    }
    for (k = 0; k < g_w->n_islands; ++k) {
        const wmap_island_t *o = &g_w->islands[k];
        int r;

        if ((k == skip) || ((o->know < WMAP_SKETCHED) && (o->home == 0u))) { continue; }
        r = chart_r(o->radius) + ((k == g_cur) ? 12 : 3);
        if (o->home != 0u) { r += 16; }   /* the ring and the pennant */
        if (boxes_meet(x, y, w, h, chart_x(o->x) - r, chart_y(o->y) - r,
                       r * 2, r * 2) != 0) { return 1; }
    }
    return 0;
}

static int name_wanted(int i)
{
    const wmap_island_t *is = &g_w->islands[i];

    return ((is->know >= WMAP_SKETCHED) && (is->name[0] != '\0')) ? 1 : 0;
}

/* THE NEAREST CLEAR PLACE TO THE ISLAND, ON A GRID. A neighbour's name may
 * stand only just off its shape (a name far from what it names is a name for
 * the wrong island); the cursor's may reach further (`far`) when nothing
 * nearer will do, because it must appear. */
static int name_place(int i, int strict, int far)
{
    const wmap_island_t *is = &g_w->islands[i];
    int  w    = ((int)strlen(is->name) * 12) - 1;
    int  cx   = chart_x(is->x);
    int  cy   = chart_y(is->y);
    int  keep = chart_r(is->radius) + ((i == g_cur) ? 13 : 4) + ((is->home != 0u) ? 8 : 0);
    int  reach_x = keep + (w / 2) + ((far != 0) ? 60 : 14);
    int  reach_y = keep + (NAME_H / 2) + ((far != 0) ? 44 : 10);
    long best = -1L;
    int  bx = 0;
    int  by = 0;
    int  x;
    int  y;

    for (y = (cy - reach_y) - (NAME_H / 2); y <= ((cy + reach_y) - (NAME_H / 2)); y += 2) {
        for (x = (cx - reach_x) - (w / 2); x <= ((cx + reach_x) - (w / 2)); x += 3) {
            long dx = (long)((x + (w / 2)) - cx);
            long dy = (long)((y + (NAME_H / 2)) - cy);
            long d2 = (dx * dx) + (dy * dy);

            if ((best >= 0L) && (d2 >= best)) { continue; }
            if (boxes_meet(x - 2, y - 1, w + 4, NAME_H + 2, cx - keep, cy - keep,
                           keep * 2, keep * 2) != 0) { continue; }
            if (plate_clashes(x - 2, y - 1, w + 4, NAME_H + 2, i, strict) != 0) { continue; }
            best = d2; bx = x; by = y;
        }
    }
    if (best < 0L) { return 0; }
    g_nm_x[g_nm_n] = bx;
    g_nm_y[g_nm_n] = by;
    g_nm_w[g_nm_n] = w;
    g_nm_n++;
    return 1;
}

/* The note that some names are held back: a plate on clear water, tried in
 * the long form first, then the short one. Scanned bottom-up so it settles
 * near the cartouche, where the eye already is. */
static void draw_names_note(fb_t *fb)
{
    static const char *const T[3] = { "NAMES: NEAR THE CURSOR", "NAMES NEAR CURSOR",
                                      "NEAR NAMES ONLY" };
    int t;

    for (t = 0; t < 3; ++t) {
        int w = ((int)strlen(T[t]) * 12) - 1;
        int y;

        for (y = (SEA_Y1 - 4) - NAME_H; y >= (SEA_Y0 + 4); y -= 6) {
            int x;

            for (x = UI_SAFE + 4; (x + w) <= ((639 - UI_SAFE) - 4); x += 8) {
                if (plate_clashes(x - 2, y - 1, w + 4, NAME_H + 2, -1, 1) != 0) { continue; }
                rect_fill(fb, x - 2, y - 1, (x + w) + 1, y + NAME_H, PAPER);
                (void)font_draw_over(fb, x, y, T[t], PEN_DIM, 2);
                return;
            }
        }
    }
}

/* `1` when every island the chart could name has a name on it. */
static int draw_island_names(fb_t *fb)
{
    int order[WMAP_MAX_ISLANDS];
    long dist[WMAP_MAX_ISLANDS];
    int n = 0;
    int placed_near = 0;
    int wanted = 0;
    int i;
    int j;

    g_nm_n = 0;
    for (i = 0; i < g_w->n_islands; ++i) {
        long dx;
        long dy;

        if (name_wanted(i) == 0) { continue; }
        wanted++;
        if ((g_cur >= 0) && (i != g_cur)) {
            dx = (long)(chart_x(g_w->islands[i].x) - chart_x(g_w->islands[g_cur].x));
            dy = (long)(chart_y(g_w->islands[i].y) - chart_y(g_w->islands[g_cur].y));
            dist[i] = (dx * dx) + (dy * dy) + 1L;
        } else {
            dist[i] = 0L;
        }
        /* The cursor's own island first, the colony's next, then by distance. */
        if (g_w->islands[i].home != 0u) { dist[i] = (dist[i] > 0L) ? 1L : 0L; }
        for (j = n; (j > 0) && (dist[order[j - 1]] > dist[i]); --j) { order[j] = order[j - 1]; }
        order[j] = i;
        n++;
    }
    for (j = 0; j < n; ++j) {
        i = order[j];
        if ((i != g_cur) && (g_w->islands[i].home == 0u)) {
            if (placed_near >= NAME_NEAR) { break; }
        }
        /* The name under the cursor must appear, and beside its own island:
         * if the clear water round it is all taken, it may stand over a sea's
         * note, which comes back the moment the cursor moves on. */
        if ((name_place(i, 1, 0) != 0) ||
            ((i == g_cur) && ((name_place(i, 0, 0) != 0) || (name_place(i, 0, 1) != 0)))) {
            const wmap_island_t *is = &g_w->islands[i];
            int k = g_nm_n - 1;

            rect_fill(fb, g_nm_x[k] - 2, g_nm_y[k] - 1, (g_nm_x[k] + g_nm_w[k]) + 1,
                      g_nm_y[k] + NAME_H, PAPER);
            (void)font_draw_over(fb, g_nm_x[k], g_nm_y[k], is->name, (is->home != 0) ? HOME_INK : INK, 2);
            if ((i != g_cur) && (is->home == 0u)) { placed_near++; }
        }
    }
    return (g_nm_n >= wanted) ? 1 : 0;
}

/* The colony's own island: a staff and a pennant, in the one colour on the
 * chart that means "you". */
static void draw_home_mark(fb_t *fb, int i)
{
    const wmap_island_t *is = &g_w->islands[i];
    int x = chart_x(is->x);
    int y = chart_y(is->y);
    int r = chart_r(is->radius) + 5;
    int k;

    /* A ring of pen dots round the whole island rather than a pin stuck in it:
     * this is the island the colony is ON, and a pin would cover the shape. */
    for (k = 0; k < WMAP_SPOKES; ++k) {
        int px = x + ((SPOKE_X[k] * r) / 256);
        int py = y + ((SPOKE_Y[k] * r) / 256);

        put_sea(fb, px, py, HOME_INK);
        put_sea(fb, px + 1, py, HOME_INK);
        put_sea(fb, px, py + 1, HOME_INK);
        put_sea(fb, px + 1, py + 1, HOME_INK);
    }
    /* And a small pennant on a staff, off the shape to the upper right. */
    for (k = 0; k < 11; ++k) { put_sea(fb, x + r, (y - r) - k, INK); }
    for (k = 0; k < 5; ++k) {
        int j;

        for (j = 1; j <= (5 - k); ++j) {
            put_sea(fb, x + r + j, ((y - r) - 10) + k, HOME_INK);
        }
    }
}

/* Brackets, not a box: the cursor has to be found instantly at arm's length
 * without hiding the shape it is on. */
static void draw_reticle(fb_t *fb, int i)
{
    const wmap_island_t *is = &g_w->islands[i];
    int x = chart_x(is->x);
    int y = chart_y(is->y);
    int r = chart_r(is->radius) + 9;
    int arm;
    int k;
    int d;

    if (r < 16) { r = 16; }
    arm = r / 2;
    if (arm > 14) { arm = 14; }
    /* Three pixels thick, the outer and inner ones dark: yellow alone
     * disappears against charted water, which is the one surface the cursor
     * spends most of its time over. */
    for (d = -1; d <= 1; ++d) {
        uint32_t c = (d == 0) ? CURSOR_INK : INK;
        int rr = r + d;

        for (k = 0; k <= arm; ++k) {
            put_sea(fb, x - rr + k, y - rr, c);
            put_sea(fb, x - rr, y - rr + k, c);
            put_sea(fb, x + rr - k, y - rr, c);
            put_sea(fb, x + rr, y - rr + k, c);
            put_sea(fb, x - rr + k, y + rr, c);
            put_sea(fb, x - rr, y + rr - k, c);
            put_sea(fb, x + rr - k, y + rr, c);
            put_sea(fb, x + rr, y + rr - k, c);
        }
    }
}

/* --- seas -----------------------------------------------------------------------------
 * A sea is named only where the colony has charted some of it. The label goes
 * at a spot chosen by search -- the middle of the sea's charted islands, then
 * pushed off anything it would cover -- because a label that lands on an
 * island hides the one thing on the chart the player came to look at. If no
 * clear spot exists, the sea goes unlabelled: crowding is a real answer.
 *
 * The RANGE rides with the name, because range belongs to the sea and
 * putting it here is what stops the player having to visit an island to learn
 * what its neighbours' water does. The regime and the trace are in the
 * cartouche, where there is room to draw them properly. */

/* `gap` is the water kept clear round each shape; -1 stops the shapes being
 * considered at all, the last resort when the sheet is too full for a sea's
 * note (it then covers a little of an island rather than go unnamed). */
static int label_clear(const int *lx, const int *ly, const int *lw, int n,
                       int x, int y, int w, int gap)
{
    int i;

    if ((x < (UI_SAFE + 6)) || ((x + w) > ((639 - UI_SAFE) - 6))) { return 0; }
    if ((y < (SEA_Y0 + 4)) || ((y + LABEL_H) > (SEA_Y1 - 4))) { return 0; }
    if (boxes_meet(x, y, w, LABEL_H, (g_rose_x - g_rose_r) - 18, (g_rose_y - g_rose_r) - 18,
                   (g_rose_r * 2) + 36, (g_rose_r * 2) + 36) != 0) {
        return 0;
    }
    /* THE INSET IS A PANEL ON THE SHEET and a name under it would be a name
     * nobody can read, which is worse than a sea that goes unlabelled. */
    if (inset_clashes(x, y, w, LABEL_H) != 0) { return 0; }
    for (i = 0; (gap >= 0) && (i < g_w->n_islands); ++i) {
        const wmap_island_t *is = &g_w->islands[i];
        int r;
        int ix;
        int iy;

        /* A sea's name may pass over a smudge nobody has been near -- there
         * is nothing drawn there to hide. It may not cover a shape the colony
         * has drawn, and it may certainly not cover their own island. */
        if ((is->know < WMAP_SKETCHED) && (is->home == 0u)) { continue; }
        r = chart_r(is->radius) + gap;
        ix = chart_x(is->x);
        iy = chart_y(is->y);
        if (is->home != 0) { r += 14; }   /* its pennant stands above the coast */
        if ((ix + r) < x) { continue; }
        if ((ix - r) > (x + w)) { continue; }
        if ((iy + r) < y) { continue; }
        if ((iy - r) > (y + LABEL_H)) { continue; }
        return 0;
    }
    for (i = 0; i < n; ++i) {
        if (((lx[i] + lw[i] + 8) < x) || ((lx[i] - 8) > (x + w))) { continue; }
        if (((ly[i] + LABEL_H + 8) < y) || ((ly[i] - 8) > (y + LABEL_H))) { continue; }
        return 0;
    }
    return 1;
}

/* A graded dither of `PAPER` over whatever is there: solid in the middle,
 * thinning to nothing at the edges, so the patch has no border to notice. */
static void wash_rect(fb_t *fb, int x0, int y0, int x1, int y1)
{
    int y;

    for (y = y0; y <= y1; ++y) {
        int dy = ((y - y0) < (y1 - y)) ? (y - y0) : (y1 - y);
        int x;

        for (x = x0; x <= x1; ++x) {
            int dx = ((x - x0) < (x1 - x)) ? (x - x0) : (x1 - x);
            int d = (dx < dy) ? dx : dy;
            int keep;

            if (d >= 5)      { keep = 1; }
            else if (d >= 3) { keep = (((x + y) & 3) != 0); }
            else if (d >= 1) { keep = (((x + y) & 1) == 0); }
            else             { keep = (((x + (y * 2)) & 7) == 0); }
            if (keep != 0) { put_sea(fb, x, y, PAPER); }
        }
    }
}

static void draw_sea_notes(fb_t *fb)
{
    int lx[WMAP_MAX_SEAS];
    int ly[WMAP_MAX_SEAS];
    int lw[WMAP_MAX_SEAS];
    int n = 0;
    int s;

    g_seal_n = 0;
    for (s = 0; s < g_w->n_seas; ++s) {
        const wmap_sea_t *sea = &g_w->seas[s];
        char buf[32];
        char line[64];
        int  sx = 0;
        int  sy = 0;
        int  cnt = 0;
        int  w;
        int  put_x = -1;
        int  put_y = 0;
        int  i;

        /* A SEA IS NAMED ONLY WHERE THE COLONY HAS A PLACE IN IT. Their own
         * water gets a name when their own island does; water they have only
         * looked across is water they cannot name, however many shapes they
         * can draw in it. The landing chart has charted islands and so names
         * everything, which is what an embark screen is for. */
        for (i = 0; i < g_w->n_islands; ++i) {
            int shown = (g_w->islands[i].know == WMAP_CHARTED) ||
                        ((g_w->islands[i].home != 0u) && (g_w->home.named != 0u));

            if ((g_w->islands[i].sea != (uint8_t)s) || (shown == 0)) { continue; }
            sx += chart_x(g_w->islands[i].x);
            sy += chart_y(g_w->islands[i].y);
            cnt++;
        }
        if (cnt == 0) { continue; }
        sx /= cnt;
        sy /= cnt;
        w = ((int)strlen(sea->name) * 12) - 1;
        /* AND THE RANGE RIDES WITH THE NAME ONLY ONCE IT IS KNOWN. A sea's spring range is learned by watching its water for
         * a long time; before that the line under the name says how far
         * they have got, and at the bottom of the ladder there is no line
         * at all. */
        line[0] = '\0';
        if (g_w->choosing != 0) {
            /* The panel below gives it for the island picked, and a second
             * line here covered islands he could pick. */
        } else if (g_w->home.tide_stage >= (uint8_t)WMAP_TIDE_SEA) {
            range_words(buf, sizeof buf, (int)sea->range_cm);
            (void)snprintf(line, sizeof line, "HIGHEST TIDE %s", buf);
        } else if (g_w->home.tide_stage >= (uint8_t)WMAP_TIDE_HIGHEST) {
            range_words(buf, sizeof buf, (int)g_w->home.tide_seen_cm);
            (void)snprintf(line, sizeof line, "HIGHEST SEEN %s SO FAR", buf);
        }
        if ((line[0] != '\0') && ((((int)strlen(line) * 12) - 1) > w)) {
            w = ((int)strlen(line) * 12) - 1;
        }

        /* Rings outward from the centroid until something fits. Bounded, and
         * it never gives up: a sea the colony has been to is named even if the
         * name has to sit somewhere awkward. Silence would read as "we have
         * not been here", which would be a lie. */
        /* THE SEARCH RUNS FURTHER THAN IT USED TO (14 rings, 182 px). At the
         * placeholder's 38 islands with five charted it always found a spot
         * inside that; a generated world with forty charted ones -- which is
         * what the landing chart is -- crowded it out and the fallback put
         * names across islands. 28 rings is 364 px, most of the sheet's
         * height, and it costs a loop nobody sees. */
        {
            /* THE SEARCH IS A GRID NOW, NEAREST CLEAR SPOT TO THE MIDDLE OF
             * THE SEA'S ISLANDS. Two lines at 2x are 30 px tall and up to 263
             * wide, and eight directions per ring stepped over every gap that
             * would hold one. */
            static const int GAP[3] = { 8, 1, -1 };
            int  pass;

            for (pass = 0; (pass < 3) && (put_x < 0); ++pass) {
                long best = -1L;
                int  gx;
                int  gy;

                for (gy = SEA_Y0 + 4; gy <= (SEA_Y1 - 4 - LABEL_H); gy += 6) {
                    for (gx = UI_SAFE + 6; (gx + w) <= ((639 - UI_SAFE) - 6); gx += 8) {
                        long dx = (long)((gx + (w / 2)) - sx);
                        long dy = (long)((gy + (LABEL_H / 2)) - sy);
                        long d2 = (dx * dx) + (dy * dy);

                        if ((best >= 0L) && (d2 >= best)) { continue; }
                        if (label_clear(lx, ly, lw, n, gx, gy, w, GAP[pass]) == 0) { continue; }
                        best = d2; put_x = gx; put_y = gy;
                    }
                }
            }
        }
        if (put_x < 0) {
            put_x = sx - (w / 2);
            put_y = (sy - (LABEL_H / 2)) - 40;
            if (put_x < (UI_SAFE + 6)) { put_x = UI_SAFE + 6; }
            if ((put_x + w) > ((639 - UI_SAFE) - 6)) { put_x = ((639 - UI_SAFE) - 6) - w; }
            if (put_y < (SEA_Y0 + 4)) { put_y = SEA_Y0 + 4; }
        }

        lx[n] = put_x; ly[n] = put_y; lw[n] = w; n++;
        /* Kept for the island names, which are drawn after these and must not
         * cross them. */
        if (g_seal_n < WMAP_MAX_SEAS) {
            g_seal_x[g_seal_n] = put_x;
            g_seal_y[g_seal_n] = put_y;
            g_seal_w[g_seal_n] = w;
            g_seal_n++;
        }

        /* The island under the cursor, and room for its name, are never
         * covered: its sea is named in the panel. */
        if (g_w->choosing != 0) {
            const wmap_island_t *is = &g_w->islands[g_cur];
            int r = chart_r(is->radius) + 13;

            if (boxes_meet(put_x - 7, put_y - 5, w + 14, LABEL_H + 6,
                           chart_x(is->x) - (r + 70), chart_y(is->y) - (r + 8),
                           (r + 70) * 2, (r + 8) * 2) != 0) { continue; }
        }

        /* A wash of clean paper under the name rather than an outline round
         * it: over hatching an outlined glyph loses its counters and stops
         * being a letter, and a hard plate would read as a box stuck on the
         * chart. The wash is dithered and fades at its own edges, so it reads
         * as paper showing through. */
        {
            wash_rect(fb, put_x - 7, put_y - 5, put_x + w + 6,
                      put_y + ((line[0] != '\0') ? LABEL_H : 14) + 1);
            (void)font_draw_over(fb, put_x, put_y, sea->name, PEN, 2);
            if (line[0] != '\0') {
                (void)font_draw_over(fb, put_x, put_y + 16, line, PEN, 2);
            }
        }
    }
}

/* --- the margins --------------------------------------------------------------------- */

/* The neatline: a heavy rule, a hairline, and a ladder between them. Cheap,
 * and it is the single strongest signal that this is a chart. */
static void draw_neatline(fb_t *fb)
{
    int i;

    const int o = SHEET_IN;

    rect_line(fb, o, o, fb->w - 1 - o, fb->h - 1 - o, INK);
    rect_line(fb, o + 1, o + 1, fb->w - 2 - o, fb->h - 2 - o, INK);
    rect_line(fb, o + 3, o + 3, fb->w - 4 - o, fb->h - 4 - o, INK);
    for (i = o + 4; i < (fb->w - 4 - o); ++i) {
        uint32_t c = (((i / 8) & 1) == 0) ? INK : PAPER;

        put(fb, i, o + 2, c);
        put(fb, i, fb->h - 3 - o, c);
    }
    for (i = o + 4; i < (fb->h - 4 - o); ++i) {
        uint32_t c = (((i / 8) & 1) == 0) ? INK : PAPER;

        put(fb, o + 2, i, c);
        put(fb, fb->w - 3 - o, i, c);
    }
}

static void draw_band(fb_t *fb)
{
    char buf[64];
    int drawn    = 0;
    int glimpsed = 0;
    int i;

    rect_fill(fb, MAP_X0, BAND_Y0, MAP_X1, BAND_Y1, PAPER);
    for (i = 0; i < g_w->n_islands; ++i) {
        if (g_w->islands[i].know >= WMAP_SKETCHED)      { drawn++; }
        else if (g_w->islands[i].know == WMAP_GLIMPSED) { glimpsed++; }
    }
    (void)font_draw(fb, MAP_X0 + 8, BAND_Y0 + 4, "THE CHART", INK, PAPER, 2);
    /* The world's seed, in the gap between the title and the tally. */
    (void)snprintf(buf, sizeof buf, "SEED %u", (unsigned)g_w->seed);
    (void)font_draw(fb, MAP_X0 + 136, BAND_Y0 + 4, buf, PEN, PAPER, 2);
    /* Never "3 OF 41": the colony does not know how many islands there are.
     * And the two words are the two rungs of the knowledge ladder, not a survey's
     * progress bar: a smudge is not a partly-finished drawing.
     *
     * THE LANDING CHART COUNTS DIFFERENTLY BECAUSE IT IS A DIFFERENT CLAIM.
     * Before the colony exists the whole world is charted, and "50 SKETCHED
     * 0 GLIMPSED" reads as a survey nine tenths done rather than as a world
     * being chosen from. */
    if (g_w->choosing != 0) {
        (void)snprintf(buf, sizeof buf, "%d ISLANDS   %d SEAS",
                       g_w->n_islands, g_w->n_seas);
    } else {
        (void)snprintf(buf, sizeof buf, "%d SKETCHED   %d GLIMPSED",
                       drawn, glimpsed);
    }
    (void)font_draw(fb, MAP_X1 - 8 - (((int)strlen(buf) * 12) - 1), BAND_Y0 + 4,
                    buf, PEN, PAPER, 2);
    for (i = MAP_X0; i <= MAP_X1; ++i) { put(fb, i, BAND_Y1, INK); }
}

/* --- the cartouche --------------------------------------------------------------------
 * What the cursor is on, at a size that reads at arm's length. It is a panel
 * on the chart, ruled like a chart's title block, not a HUD laid over it.
 *
 * The left column is the island, the right the tide. Every line on the left
 * goes through cart_line, which TRUNCATES to the column: the generator names
 * the islands and the seas, and a long one must crop rather than run into the
 * tide block, where it would be read as part of it. */

#define CART_TX   (MAP_X0 + 12)
#define CART_BX   (MAP_X1 - 200)          /* the tide block's left edge */
#define CART_TEXT_W ((CART_BX - 14) - CART_TX)

static void cart_text(fb_t *fb, int y, const char *s, uint32_t ink, int scale,
                      int maxw)
{
    char cut[64];
    int  fit = maxw / (6 * scale);
    int  i;

    if (fit <= 0) { return; }
    if (fit > (int)(sizeof cut - 1)) { fit = (int)(sizeof cut - 1); }
    /* Copied a character at a time rather than with snprintf: the truncation
     * is the POINT here, and the compiler is right to warn about the other
     * kind. */
    for (i = 0; (i < fit) && (s[i] != '\0'); ++i) { cut[i] = s[i]; }
    cut[i] = '\0';
    (void)font_draw(fb, CART_TX, y, cut, ink, PAPER, scale);
}

/* The island column, which stops short of the tide block. */
static void cart_line(fb_t *fb, int y, const char *s, uint32_t ink, int scale)
{
    cart_text(fb, y, s, ink, scale, CART_TEXT_W);
}

/* The whole panel, for the states that draw no tide block. */
#define CART_WIDE_W ((MAP_X1 - 8) - CART_TX)

/* WHAT THEY HAVE FOUND, WHICH IS NOT WHAT IS THERE.
 *
 * `res_line` above lists what an island HOLDS and is the landing chart's
 * reading, scarcity and all. This lists what the colony has actually turned
 * up, out of the colony's memory, and it carries no scarcity: how much clay an island
 * has is a judgement about ground you have not dug yet, and a colony four days
 * ashore has not earned it. An empty list says NOTHING FOUND YET and not
 * "nothing here", because those are different claims and only one of them is
 * theirs to make. */
static void found_line(char *out, size_t cap, unsigned found)
{
    static const char *const NAME[4] = { "WOOD", "CLAY", "REED", "STONE" };
    unsigned bit;
    int      i;
    int      any = 0;

    out[0] = '\0';
    for (i = 0, bit = WMAP_RES_WOOD; i < 4; ++i, bit <<= 1) {
        if ((found & bit) == 0u) { continue; }
        /* "FOUND" AND NOT "WE HAVE FOUND": the column crops at 33 characters
         * at this size and all four names with the longer opening came out
         * `... REED STON`. Seen on the screen, not reasoned. */
        if (any == 0) { (void)strncat(out, "FOUND  ", cap - 1u); }
        else          { (void)strncat(out, " ", cap - strlen(out) - 1u); }
        (void)strncat(out, NAME[i], cap - strlen(out) - 1u);
        any = 1;
    }
    if (any == 0) { (void)strncat(out, "WE HAVE FOUND NOTHING YET", cap - 1u); }

}

/* THE TIDE BLOCK, AND IT IS THE TIDE-LEARNING LADDER DRAWN.
 *
 * The art is unchanged -- the gauge is how much, the trace is what shape, the
 * words are the plain answer -- and WHICH OF THE THREE APPEARS is the whole
 * change. A colony that has watched nothing gets a sentence saying so; one
 * that has watched the water move gets a datum and no curve; one that has read
 * the rhythm gets the CURVE at no stated size, because the shape of the day is
 * knowable long before the height of it; one that has seen a high water gets
 * the gauge filled to THAT and marked SO FAR; and only the colony
 * that has learned the sea gets the range.
 *
 * `h` is NULL where there is no colony -- the landing chart -- and then the
 * whole block shows, which is what an embark screen is. */
static void draw_tide_block(fb_t *fb, const wmap_sea_t *sea, const wmap_home_t *h)
{
    int  bx    = CART_BX;
    int  stage = (h != NULL) ? (int)h->tide_stage : (int)WMAP_TIDE_SEA;
    int  shown_cm;
    char buf[32];
    int  y;

    for (y = CART_Y0 + 6; y <= (CART_Y1 - 6); ++y) { put(fb, bx - 12, y, PEN); }
    (void)font_draw(fb, bx, CART_Y0 + 7, "THE TIDE HERE", PEN, PAPER, 2);

    if (stage <= (int)WMAP_TIDE_NONE) {
        (void)font_draw(fb, bx, CART_Y0 + 34, "NOT YET", INK, PAPER, 2);
        (void)font_draw(fb, bx, CART_Y0 + 58, "KNOWN", INK, PAPER, 2);
        return;
    }
    if (stage == (int)WMAP_TIDE_MOVES) {
        /* The datum and nothing on it: they know the water is not still. */
        for (y = 0; y < 150; y += 3) { put(fb, bx + y, CART_Y0 + 43, INK); }
        (void)font_draw(fb, bx, CART_Y1 - 22, "IN, THEN OUT", INK, PAPER, 2);
        return;
    }
    shown_cm = (stage >= (int)WMAP_TIDE_SEA) ? (int)sea->range_cm
                                             : (int)h->tide_seen_cm;
    /* AT `RHYTHM` THE TRACE IS DRAWN TO NO SCALE AT ALL: passing 0 puts it on
     * `WMAP_TRACE_MIN_HALF`, the amplitude the curve is drawn at when its size
     * is not the reading. That is exactly this rung -- the shape without the
     * height -- so the floor that was a concession to small tides is the thing
     * that makes the stage drawable. */
    if (stage == (int)WMAP_TIDE_RHYTHM) { shown_cm = 0; }
    if (stage >= (int)WMAP_TIDE_HIGHEST) {
        draw_range_gauge(fb, bx, CART_Y0 + 64, shown_cm);
        range_words(buf, sizeof buf, shown_cm);
        (void)font_draw(fb, bx + 140, CART_Y0 + 32, buf, INK, PAPER, 2);
        if (stage < (int)WMAP_TIDE_SEA) {
            (void)font_draw(fb, bx + 124, CART_Y0 + 52, "SO FAR", PEN, PAPER, 2);
        }
    }
    draw_tide_trace(fb, bx + 24, CART_Y0 + 43, 108, 3, shown_cm,
                    (int)sea->regime, INK, 0);
    (void)font_draw(fb, bx, CART_Y1 - 22, regime_words((int)sea->regime),
                    INK, PAPER, 2);
}

/* THE ISLAND THEY WOKE ON. Five gates, five lines, and every one of them says
 * something when it is shut. */
static void draw_home_card(fb_t *fb, const wmap_island_t *is,
                           const wmap_sea_t *sea, const wmap_home_t *h)
{
    char buf[96];
    int  ty = CART_Y0 + 5;
    int  p  = 19;   /* five 2x rows: the note under the name is one of them */

    if (h->named != 0) {
        cart_line(fb, ty, is->name, INK, 2);
        cart_line(fb, ty + p, "THE COLONY IS HERE", HOME_INK, 2);
        (void)snprintf(buf, sizeof buf, "IN %s", sea->name);
    } else {
        /* NO NAME, AND THE SHAPE STANDS WITHOUT ONE. The colony
         * names what it knows; a beach and a treeline is not a place yet. */
        cart_line(fb, ty, "THIS SHORE", INK, 2);
        cart_line(fb, ty + p, "WE HAVE NOT NAMED IT", HOME_INK, 2);
        (void)snprintf(buf, sizeof buf, "ON A SEA WITH NO NAME YET");
    }
    cart_line(fb, ty + (p * 2), buf, PEN, 2);

    if (h->coast_seen != 0) {
        static const char *const CREEK[3] = { "NO CREEK SEEN", "A FEW CREEKS",
                                              "MANY CREEKS" };
        int n = (h->creeks_seen < 3u) ? (int)h->creeks_seen : 2;

        (void)snprintf(buf, sizeof buf, "%s, %s", coast_words((int)is->coast),
                       CREEK[n]);
    } else {
        (void)snprintf(buf, sizeof buf, "WE HAVE NOT WALKED THE SHORE");
    }
    cart_line(fb, ty + (p * 3), buf, PEN, 2);

    found_line(buf, sizeof buf, (unsigned)h->found);
    cart_line(fb, ty + (p * 4), buf, PEN, 2);
}

static void draw_cartouche(fb_t *fb)
{
    const wmap_island_t *is = (g_cur >= 0) ? &g_w->islands[g_cur] : NULL;
    const wmap_sea_t    *sea = NULL;
    const wmap_home_t   *h = (g_w->home.have != 0) ? &g_w->home : NULL;
    char buf[96];   /* the resource line can carry four words and a qualifier */
    int  ty = CART_Y0 + 8;

    rect_fill(fb, MAP_X0, CART_Y0, MAP_X1, CART_Y1, PAPER);
    rect_line(fb, MAP_X0, CART_Y0, MAP_X1, CART_Y1, INK);
    rect_line(fb, MAP_X0 + 3, CART_Y0 + 3, MAP_X1 - 3, CART_Y1 - 3, PEN);

    if (is == NULL) {
        cart_text(fb, ty, "UNCHARTED WATER", INK, 2, CART_WIDE_W);
        cart_text(fb, ty + 28, "NO ONE HAS BEEN THIS WAY.", PEN, 2, CART_WIDE_W);
        return;
    }
    sea = &g_w->seas[is->sea];

    /* THE ISLAND THEY ARE ON IS ITS OWN CASE, because it is the only one they
     * can learn a piece at a time. */
    if ((is->home != 0u) && (h != NULL)) {
        draw_home_card(fb, is, sea, h);
        draw_tide_block(fb, sea, h);
        return;
    }

    if (is->know == WMAP_GLIMPSED) {
        cart_text(fb, ty, "A SHAPE ON THE WATER", INK, 2, CART_WIDE_W);
        cart_text(fb, ty + 28, "SEEN FROM OUR SHORE. NO ONE HAS BEEN.",
                  PEN, 2, CART_WIDE_W);
        cart_text(fb, ty + 50, "NO NAME.  NO TIDE.  NO LANDING KNOWN.",
                  PEN, 2, CART_WIDE_W);
        cart_text(fb, ty + 76, "THE SHAPE IS A GUESS FROM HERE.",
                  PEN, 1, CART_WIDE_W);
        return;
    }
    if (is->know == WMAP_SKETCHED) {
        /* IT HAS A SHAPE AND NOTHING ELSE. It used to carry a name
         * here, and a name is the one thing a colony that has never been
         * cannot have: nobody has told them what it is called. */
        cart_text(fb, ty, "A SHAPE WE HAVE DRAWN", INK, 2, CART_WIDE_W);
        cart_text(fb, ty + 28, "DRAWN FROM OUR OWN HIGH GROUND.",
                  PEN, 2, CART_WIDE_W);
        cart_text(fb, ty + 50, "NO NAME. NO ONE HAS BEEN.",
                  PEN, 2, CART_WIDE_W);
        cart_text(fb, ty + 76, "WE DON'T KNOW ITS TIDES YET.",
                  PEN, 1, CART_WIDE_W);
        return;
    }

    /* Charted: walked, or the landing chart, where there is no colony yet. */
    /* The colony's island carries a note under its name, so it takes five
     * rows at 20 where the others take four at 22-26. */
    {
        static const char *const CREEK[3] = { "NO CREEK", "A FEW CREEKS", "MANY CREEKS" };
        int n = (is->creeks < 3u) ? (int)is->creeks : 2;
        int y_in;
        int y_coast;
        int y_res;

        cart_line(fb, (is->home != 0) ? (CART_Y0 + 5) : ty, is->name, INK, 2);
        if (is->home != 0) {
            cart_line(fb, CART_Y0 + 24, (g_w->choosing != 0) ? "YOU WOULD WAKE HERE"
                                                            : "THE COLONY IS HERE",
                      HOME_INK, 2);
            y_in = CART_Y0 + 43; y_coast = CART_Y0 + 62; y_res = CART_Y0 + 81;
        } else {
            y_in = ty + 26; y_coast = ty + 48; y_res = ty + 70;
        }
        (void)snprintf(buf, sizeof buf, "IN %s", sea->name);
        cart_line(fb, y_in, buf, PEN, 2);
        /* THE CREEKS MOVED UP BESIDE THE COAST so the resources get a line of
         * their own. "DROWNED HILLS, A FEW CREEKS" is 27 characters against the
         * column's 33; the resource line needs all of its own. */
        (void)snprintf(buf, sizeof buf, "%s, %s", coast_words((int)is->coast),
                       CREEK[n]);
        cart_line(fb, y_coast, buf, PEN, 2);
        res_line(buf, sizeof buf, is);
        cart_line(fb, y_res, buf, PEN, 2);
    }
    draw_tide_block(fb, sea, h);
}

static void draw_hints(fb_t *fb)
{
    const char *right = keys_text("B  BACK");
    /* A only does anything on an island the colony has charted, so the hint
     * goes dim on anything else rather than promising a landing the colony
     * could not plan. */
    int can_land = (g_cur >= 0) && (g_w->islands[g_cur].know == WMAP_CHARTED) &&
                   (g_w->islands[g_cur].unfit == 0u);
    int picked   = (g_chosen >= 0) && (g_chosen == g_cur);

    rect_fill(fb, MAP_X0, HINT_Y - 2, MAP_X1, HINT_Y + 14, PAPER);
    (void)font_draw(fb, MAP_X0 + 12, HINT_Y, keys_text("D-PAD  LOOK ABOUT"), PEN, PAPER, 2);
    /* A LANDS THE COLONY, AND ONLY BEFORE THERE IS ONE. Read in play, the
     * chart is a chart and A does nothing; promising a landing there would be
     * the hint lying about a button. */
    if (g_w->choosing == 0) {
        (void)font_draw(fb, MAP_X1 - 12 - (((int)strlen(right) * 12) - 1), HINT_Y,
                        right, PEN, PAPER, 2);
        return;
    }
    if (picked != 0) {
        (void)font_draw(fb, MAP_X0 + 240, HINT_Y, keys_text("A  YES, WAKE HERE"),
                        HOME_INK, PAPER, 2);
    } else {
        const char *a = ((g_cur >= 0) && (g_w->islands[g_cur].unfit != 0u))
                        ? "A  NO CAMP HERE" : "A  WAKE HERE";

        (void)font_draw(fb, MAP_X0 + 240, HINT_Y, keys_text(a),
                        (can_land != 0) ? INK : DIM_INK, PAPER, 2);
    }
    (void)font_draw(fb, MAP_X1 - 12 - (((int)strlen(right) * 12) - 1), HINT_Y,
                    right, PEN, PAPER, 2);
}

/* --- the screen ------------------------------------------------------------------- */

void wmap_draw(fb_t *fb)
{
    int i;

    if ((g_w == NULL) || (g_dirty == 0)) { return; }
    g_dirty = 0;

    rect_fill(fb, 0, 0, fb->w - 1, fb->h - 1, PAPER);
    draw_water(fb);
    g_rose_x = MAP_X1 - 52;
    g_rose_y = SEA_Y0 + 54;
    g_rose_r = 32;
    draw_rhumbs(fb, g_rose_x, g_rose_y);
    draw_rose(fb, g_rose_x, g_rose_y, g_rose_r);
    for (i = 0; i < g_w->n_islands; ++i) { draw_island(fb, i); }
    draw_rose_letters(fb, g_rose_x, g_rose_y, g_rose_r);
    for (i = 0; i < g_w->n_islands; ++i) {
        if ((g_w->islands[i].home != 0) &&
            (g_w->islands[i].know != WMAP_UNKNOWN)) { draw_home_mark(fb, i); }
    }
    if (g_cur >= 0) { draw_reticle(fb, g_cur); }
    /* THE HOME ISLAND AT A SCALE THAT CAN BE READ, before the labels, which
     * are placed knowing where it is. */
    g_inset_x = -1;
    if (g_w->home.have != 0) {
        int hi = -1;

        for (i = 0; i < g_w->n_islands; ++i) {
            if (g_w->islands[i].home != 0u) { hi = i; }
        }
        if (hi >= 0) { place_inset(hi); draw_home_inset(fb, hi); }
    }
    /* A sea's name is allowed over a shape nobody has visited, and must not be
     * broken by one -- so it goes after the shapes. */
    draw_sea_notes(fb);
    if (draw_island_names(fb) == 0) { draw_names_note(fb); }
    draw_band(fb);
    draw_cartouche(fb);
    draw_hints(fb);
    draw_neatline(fb);
}

/* --- input ---------------------------------------------------------------------------
 * The cursor hops between the things the colony can see, in the direction
 * pressed. A free pixel cursor was the other option and is wrong for a D-pad:
 * the islands are twenty pixels across and there is nothing to find in the
 * water between them. */
static int nearest_in_dir(int from, int dx, int dy)
{
    int best = -1;
    long best_cost = 0L;
    int fx = (from >= 0) ? chart_x(g_w->islands[from].x) : (MAP_X0 + (SEA_W / 2));
    int fy = (from >= 0) ? chart_y(g_w->islands[from].y) : (SEA_Y0 + (SEA_H / 2));
    int i;

    for (i = 0; i < g_w->n_islands; ++i) {
        int ax;
        int ay;
        long along;
        long across;
        long cost;

        if (i == from) { continue; }
        if (g_w->islands[i].know == WMAP_UNKNOWN) { continue; }
        ax = chart_x(g_w->islands[i].x) - fx;
        ay = chart_y(g_w->islands[i].y) - fy;
        along  = (long)((ax * dx) + (ay * dy));
        across = (long)iabs((ax * dy) - (ay * dx));
        if (along <= 0L) { continue; }
        /* Weighted so a thing straight ahead beats a nearer thing off to the
         * side, which is what a player pressing RIGHT means. */
        cost = along + (across * 3L);
        if ((best < 0) || (cost < best_cost)) { best = i; best_cost = cost; }
    }
    return best;
}

void wmap_open(const wmap_world_t *w)
{
    int i;

    g_w = w;
    g_chosen = -1;
    g_cur = -1;
    for (i = 0; i < w->n_islands; ++i) {
        if ((w->islands[i].home != 0) && (w->islands[i].know != WMAP_UNKNOWN)) {
            g_cur = i;
        }
    }
    if (g_cur < 0) {
        for (i = 0; i < w->n_islands; ++i) {
            if (w->islands[i].know != WMAP_UNKNOWN) { g_cur = i; break; }
        }
    }
    mask_build();
    g_dirty = 1;
    g_mode = MODE_WORLDMAP;
    /* Printed so a screenshot script can be authored against a named island
     * rather than against a count of D-pad presses. */
    if (w->home.have != 0) {
        (void)printf("chart: home known %d%% named %d found %02x coast %d "
                     "creeks %d eye %u.%um tide-stage %d seen %ucm cycles %u\n",
                     w->home.known_pct, (int)w->home.named,
                     (unsigned)w->home.found, (int)w->home.coast_seen,
                     (int)w->home.creeks_seen,
                     (unsigned)(w->home.eye_dm / 10u),
                     (unsigned)(w->home.eye_dm % 10u),
                     (int)w->home.tide_stage, (unsigned)w->home.tide_seen_cm,
                     (unsigned)w->home.cycles);
    }
    for (i = 0; i < w->n_islands; ++i) {
        if (w->islands[i].know < WMAP_SKETCHED) { continue; }
        (void)printf("chart: %2d %-14s %-12s %ucm %s%s\n", i, w->islands[i].name,
                     w->seas[w->islands[i].sea].name,
                     (unsigned)w->seas[w->islands[i].sea].range_cm,
                     (w->islands[i].home != 0) ? "HOME" : "",
                     (w->islands[i].unfit != 0u) ? " NO-CAMP" : "");
    }
}

int wmap_chosen(void) { return g_chosen; }

int wmap_input(uint32_t edge)
{
    int dx = 0;
    int dy = 0;

    if (g_w == NULL) { g_mode = MODE_MAP; return 1; }
    if ((edge & TW_BTN_B) != 0u) { g_mode = MODE_MAP; return 1; }
    if ((edge & TW_BTN_LEFT)  != 0u) { dx = -1; }
    if ((edge & TW_BTN_RIGHT) != 0u) { dx = 1; }
    if ((edge & TW_BTN_UP)    != 0u) { dy = -1; }
    if ((edge & TW_BTN_DOWN)  != 0u) { dy = 1; }
    if ((dx != 0) || (dy != 0)) {
        int next = nearest_in_dir(g_cur, dx, dy);

        if (next >= 0) { g_cur = next; g_dirty = 1; }
    }
    if (((edge & TW_BTN_A) != 0u) && (g_cur >= 0)) {
        if (g_w->islands[g_cur].unfit != 0u) {
            (void)printf("chart: island %d cannot hold a camp\n", g_cur);
        } else if (g_w->islands[g_cur].know == WMAP_CHARTED) {
            g_chosen = g_cur;
            (void)printf("chart: chose island %d (%s)\n", g_cur,
                         g_w->islands[g_cur].name);
        } else {
            (void)printf("chart: island %d is not charted\n", g_cur);
        }
        g_dirty = 1;
    }
    return 1;
}


/* --- the world, projected onto the chart --------------------------------------
 *
 * EVERY FIELD HERE IS READ OR DERIVED FROM `overworld_t`, and that is the whole
 * point of the function: the chart is a READING of the world record, so the two
 * cannot disagree about where an island is or what its water does. The
 * placeholder archipelago that used to live here -- 38 islands from a hash, in
 * four hand-named seas -- is deleted rather than kept as a fallback, because a
 * fallback world is a world that gets drawn when something has gone wrong and
 * looks exactly like one that has not.
 *
 * THE NAMES ARE NOT STORED ANYWHERE. `name_island` and `name_sea` are functions
 * of the seeds the generator handed out, so the save carries no strings and the
 * same island is the same name in every session.
 *
 * THE COORDINATE SPACES ARE THE SAME SPACE, checked rather than converted: the
 * sim's sheet and the chart's sheet are one set of numbers, stated twice
 * because neither header may include the other's world. */
typedef char tw_wmap_sheet_check[((WMAP_WORLD_W == OVERWORLD_MAP_W) &&
                                  (WMAP_WORLD_H == OVERWORLD_MAP_H)) ? 1 : -1];
/* The knowledge and regime enums are mirrored on both sides of the seam for the
 * same reason, so a reordering on either side stops the build rather than
 * drawing the wrong tide against the right name. */
typedef char tw_wmap_know_check[((WMAP_UNKNOWN  == (int)OVERWORLD_UNKNOWN) &&
                                 (WMAP_GLIMPSED == (int)OVERWORLD_GLIMPSED) &&
                                 (WMAP_SKETCHED == (int)OVERWORLD_SKETCHED) &&
                                 (WMAP_CHARTED  == (int)OVERWORLD_CHARTED)) ? 1 : -1];
typedef char tw_wmap_regime_check[
    ((WMAP_SEMIDIURNAL == (int)SITE_TIDE_SEMIDIURNAL) &&
     (WMAP_DIURNAL     == (int)SITE_TIDE_DIURNAL) &&
     (WMAP_MIXED       == (int)SITE_TIDE_MIXED)) ? 1 : -1];
typedef char tw_wmap_res_check[((WMAP_RES_WOOD == SITE_RES_WOOD) &&
                                (WMAP_RES_CLAY == SITE_RES_CLAY) &&
                                (WMAP_RES_REED == SITE_RES_REED) &&
                                (WMAP_RES_STONE == SITE_RES_STONE) &&
                                (WMAP_SCARCE_WOOD == WMAP_RES_WOOD) &&
                                (WMAP_SCARCE_CLAY == WMAP_RES_CLAY) &&
                                (WMAP_SCARCE_REED == WMAP_RES_REED) &&
                                (WMAP_SCARCE_STONE == WMAP_RES_STONE)) ? 1 : -1];
/* And the chart's island array must hold every island a world can have. */
typedef char tw_wmap_islands_check[
    (WMAP_MAX_ISLANDS >= (int)OVERWORLD_ISLANDS_MAX) ? 1 : -1];
typedef char tw_wmap_seas_check[(WMAP_MAX_SEAS >= (int)OVERWORLD_SEAS_MAX) ? 1 : -1];

/* HOW THE SHORE READS FROM THE WATER, in one word-pair. A cascade rather than a
 * table, because the answers are not independent: what MADE the island decides
 * first (a ria is drowned hills, a cay is reef), then how much vertical it has,
 * and only then which forcing works the shore. That is the derivation chain the
 * research asks for -- later answers computed from earlier ones so they agree
 * -- rather than five independent lookups that can contradict each other. */
static uint8_t coast_of(const site_t *s, const region_t *sea)
{
    site_basin_region_t b = site_basin_region(s);

    if (sea->origin == (uint8_t)REGION_ORIGIN_CORAL)          { return WMAP_COAST_REEF; }
    if (sea->origin == (uint8_t)REGION_ORIGIN_DROWNED_VALLEY) { return WMAP_COAST_DROWNED; }
    if (site_relief_level(s) == SITE_RELIEF_HIGH)             { return WMAP_COAST_CLIFFS; }
    if (sea->origin == (uint8_t)REGION_ORIGIN_GLACIAL)        { return WMAP_COAST_CLIFFS; }
    if ((b == SITE_BASIN_WAVE) || (b == SITE_BASIN_RIVER_WAVE) ||
        (b == SITE_BASIN_WAVE_TIDE)) {
        return WMAP_COAST_SANDS;
    }
    return WMAP_COAST_MARSH;
}

/* HOW MUCH CREEK, from the channel count the ternary already derives. Three
 * bands because that is what the cartouche has room to say, and the thresholds
 * are read off `site_channels`' own range (4 at no river, 12 at all river). */
#define WMAP_CREEK_FEW_MIN   6   /* TUNE */
#define WMAP_CREEK_MANY_MIN  9   /* TUNE */

static uint8_t creeks_of(const site_t *s)
{
    uint16_t n = site_channels(s);

    if (n >= (uint16_t)WMAP_CREEK_MANY_MIN) { return 2u; }
    if (n >= (uint16_t)WMAP_CREEK_FEW_MIN)  { return 1u; }
    return 0u;
}

/* HOW FAR OUT THE COLONY HAS SURVEYED, round an island it has charted. It is
 * the island's own sighting reach -- what you can see from its high ground is
 * what you can chart from its shore -- so the wash on the chart is the same
 * quantity the colony's visibility rule uses, not a second number that would drift
 * from it. */
static uint16_t charted_reach(const overworld_t *o, int i)
{
    return (uint16_t)(o->place[i].radius + overworld_sight_reach(&o->site[i]));
}

void wmap_mark_unfit(wmap_world_t *w, const overworld_t *o, world_t *scratch)
{
    int i;

    for (i = 0; (i < (int)o->site_n) && (i < w->n_islands); ++i) {
        arena_reset();
        w->islands[i].unfit = 1u;
        if (!worldgen_island(scratch, o, i)) { continue; }
        if (worldgen_floor_met(scratch) != 0) { w->islands[i].unfit = 0u; }
    }
}

void wmap_fill(wmap_world_t *w, const overworld_t *o, int reveal)
{
    int i;

    (void)memset(w, 0, sizeof *w);
    w->seed      = o->seed;
    w->choosing  = (reveal != 0) ? 1 : 0;
    w->n_seas    = (int)o->region_n;
    w->n_islands = (int)o->site_n;
    for (i = 0; i < w->n_seas; ++i) {
        const region_t *r = &o->region[i];

        name_sea(r->seed, w->seas[i].name, (size_t)WMAP_NAME_MAX);
        w->seas[i].range_cm = (uint16_t)((unsigned)r->tide_range_m * 100u);
        w->seas[i].regime   = r->tide_type;
        w->seas[i].x        = (int16_t)o->region_x[i];
        w->seas[i].y        = (int16_t)o->region_y[i];
    }
    for (i = 0; i < w->n_islands; ++i) {
        const site_t   *s  = &o->site[i];
        wmap_island_t  *is = &w->islands[i];
        const region_t *sea = &o->region[o->place[i].region];

        is->x          = (int16_t)o->place[i].x;
        is->y          = (int16_t)o->place[i].y;
        is->radius     = o->place[i].radius;
        is->shape_seed = s->seed;
        is->sea        = o->place[i].region;
        is->home       = (i == (int)o->home) ? 1u : 0u;
        is->know       = (reveal != 0) ? (uint8_t)WMAP_CHARTED : o->know[i];
        is->coast      = coast_of(s, sea);
        is->creeks     = creeks_of(s);
        is->resources  = worldgen_resources(s);
        is->scarce     = scarce_of(s);
        /* A NAME AND CHARTED WATER ARE BOTH EARNED AT `CHARTED`, WHICH
         * IS "WE HAVE BEEN THERE". The name used to come at `SKETCHED` -- a
         * shape drawn from our own high ground -- and that was a bug found on the
         * device: an island nobody has set foot on arrived
         * labelled, because the label is a function of the seed. Nobody has
         * told the colony anything. A shape you can draw is still a shape you
         * cannot name.
         *
         * IN A RUN THIS NAMES NOTHING, and that is correct for now: travel is
         * not built, so no island ever reaches `CHARTED` while a colony is
         * playing. The landing chart passes `reveal`, which charts everything,
         * and keeps its names -- it is the player choosing a drop, not the
         * colony's own record. */
        if (is->know >= (uint8_t)WMAP_CHARTED) {
            name_island(s->seed, is->name, (size_t)WMAP_NAME_MAX);
        }
        if (is->know == (uint8_t)WMAP_CHARTED) {
            is->charted_r = charted_reach(o, i);
        }
    }
}

/* ==========================================================================
 * WHAT THE COLONY ACTUALLY KNOWS
 *
 * `wmap_fill` above is a reading of the RECORD -- the world as the generator
 * made it. Everything below is a reading of the COLONY, and it only ever takes
 * away. The two are separate functions because they answer separate questions
 * and because the landing chart needs the first without the second: there is
 * no colony yet when the player picks where to put ashore.
 *
 * IT READS THROUGH `vis.h` AND NOTHING ELSE. The fog is the union over living
 * joined colonists plus the record, so this inherits the fog's fading for free: a
 * death that leaves nobody who knew a stretch of shore takes that shore off
 * the chart, and a death that leaves nobody who climbed the hill shortens the
 * horizon and can drop a neighbouring island from sketched to glimpsed or off
 * the sheet. Nothing here had to implement any of that.
 * ========================================================================== */

/* THE HEIGHT A TILE IS, AT THE CHART'S FOUR ANSWERS.
 *
 * HEIGHT IS READ FROM THE WORLD AND NOT FROM THE COLONY'S MEMORY, and the distinction
 * is worth the line. The memory covers what CHANGES under a colonist's feet --
 * kind, prop, designation, wetness -- and a hill's height is not one of them,
 * so remembering it would be a second copy of a constant. What can be wrong or
 * can go away is whether they know the tile at all, and that is `vis_seen`,
 * which gates every caller below. */
static uint8_t ground_of(const world_t *world, int tile)
{
    switch (site_hydro_zone(&world->site, world_band(world, tile))) {
    case SITE_HYDRO_DRY:       return (uint8_t)WMAP_G_LAND;
    case SITE_HYDRO_PERMANENT: return (uint8_t)WMAP_G_WATER;
    default:                   return (uint8_t)WMAP_G_FLATS;
    }
}

/* HOW HIGH THE COLONY HAS GOT is `sim_colony_eye_dm` -- the highest ground in
 * the colony's map, in tenths of a metre (its relief). It was this
 * file's until the chart's knowledge went into the saved world: the SIM
 * raises `overworld_t.know` off the same eye, and a second copy here would be
 * a second answer to one question.
 *
 * FALSIFIER, kept with the caller rather than lost with the move: if the
 * highest ground a colony ever holds is the ground it woke on, the eye is
 * `OW_SIGHT_BASE` with extra arithmetic and the "improve when seen from
 * higher ground" rule never fires. Watched across a run in the report. */

/* --- the gates on the home island's own card ---------------------------- */

/* A PLACE IS NAMED WHEN IT IS KNOWN, and the share that counts as known is
 * `SIM_HOME_NAME_PCT` -- in `sim.h`, because the SIM is what raises the name
 * into the saved world now and the threshold has to be one number. */

/* AND THE SHORE IS DESCRIBED ONCE ENOUGH OF IT HAS BEEN WALKED. Two clauses,
 * because either alone was seen to be wrong on the first morning: a stretch of
 * intertidal ground long enough to have a character (the same length on a big
 * island as on a small one), AND a fair share of the place, so that seven
 * people waking scattered on one do not between them "walk the shore" before
 * anybody has taken a step. At 60 tiles alone the chart called the coast on
 * tick 2. */
#define WMAP_COAST_MIN_TILES 120  /* TUNE */
#define WMAP_COAST_MIN_PCT    15  /* TUNE */

/* "MANY CREEKS" rather than "A FEW", as a share of the ground they hold that
 * carries a channel mark. Their own map's reading, not the site's count: the
 * colony cannot know how many creeks it has not walked up. */
#define WMAP_CREEK_MANY_PCT  10   /* TUNE */

/* The play area folds into the sketch this many tiles to a cell. It has to
 * fold WHOLE: a cell size that left a strip over would draw a coast where the
 * island simply ran off the end of the grid. */
#define SKETCH_STEP ((WORLD_PLAY_W + WMAP_SKETCH_N - 1) / WMAP_SKETCH_N)
typedef char tw_wmap_sketch_check[
    (((SKETCH_STEP * WMAP_SKETCH_N) >= WORLD_PLAY_W) &&
     ((SKETCH_STEP * WMAP_SKETCH_N) >= WORLD_PLAY_H)) ? 1 : -1];

static void learn_tile(wmap_home_t *h, const world_t *world, int tile, int g,
                       int *flats, int *chan, int *ground)
{
    tw_memcell_t m = world_memory(world, tile);

    if (g != (int)WMAP_G_WATER) { (*ground)++; }
    if (g == (int)WMAP_G_FLATS) { (*flats)++; }
    if ((world->chan != NULL) && (world->chan[tile] != 0u)) { (*chan)++; }
    /* WHAT THEY FOUND, OUT OF THE COLONY'S MEMORY AND NOT OUT OF THE WORLD: a bed
     * they have dug out still reads as clay until somebody looks again, which
     * is intended, and it is also the truth about a colony's knowledge of
     * its own ground. */
    if ((m.prop == (uint8_t)PROP_TREE) || (m.prop == (uint8_t)PROP_STUMP)) {
        h->found |= (uint8_t)WMAP_RES_WOOD;
    }
    if ((m.kind == (uint8_t)K_VEIN) || (m.prop == (uint8_t)PROP_PIT) ||
        (m.prop == (uint8_t)PROP_PIT_SILTING)) {
        h->found |= (uint8_t)WMAP_RES_CLAY;
    }
    if ((m.prop == (uint8_t)PROP_REEDS) || (m.prop == (uint8_t)PROP_REEDS_CUT)) {
        h->found |= (uint8_t)WMAP_RES_REED;
    }
    /* ROCK ONLY ON DRY GROUND. `K_WALL` is also what a levee crest is made of
     * down in the marsh, and a levee is not a quarry (rock on high ground
     * is QUARRIED). */
    if ((m.kind == (uint8_t)K_WALL) && (g == (int)WMAP_G_LAND)) {
        h->found |= (uint8_t)WMAP_RES_STONE;
    }
}

static void learn_home(wmap_home_t *h, const world_t *world)
{
    int flats      = 0;
    int chan       = 0;
    int ground     = 0;
    int cy;

    (void)memset(h, 0, sizeof *h);
    for (cy = 0; cy < WMAP_SKETCH_N; ++cy) {
        int cx;

        for (cx = 0; cx < WMAP_SKETCH_N; ++cx) {
            int best = (int)WMAP_G_UNKNOWN;
            int dy;

            for (dy = 0; dy < SKETCH_STEP; ++dy) {
                int row = WORLD_MARGIN + (cy * SKETCH_STEP) + dy;
                int dx;

                if (row >= (WORLD_MARGIN + WORLD_PLAY_H)) { break; }
                for (dx = 0; dx < SKETCH_STEP; ++dx) {
                    int col = WORLD_MARGIN + (cx * SKETCH_STEP) + dx;
                    int tile;
                    int g;

                    if (col >= (WORLD_MARGIN + WORLD_PLAY_W)) { break; }
                    tile = (row * WORLD_W) + col;
                    g = (int)ground_of(world, tile);
                    if (!vis_seen(world->vis, tile, TW_VIEWER_COLONY)) { continue; }
                    learn_tile(h, world, tile, g, &flats, &chan, &ground);
                    if (g > best) { best = g; }
                }
            }
            h->cell[(cy * WMAP_SKETCH_N) + cx] = (uint8_t)best;
        }
    }
    /* THE SHARE IS THE SIM'S NUMBER AND THE NAME IS THE RECORD'S.
     * `sim_home_known_pct` counts the same land this fold does and is what
     * the sim raises the name off; two counts of one thing would be two
     * answers. The NAME is then not a reading at all -- it is
     * `overworld_t.know[home]`, raised once by the sim and saved, so a death
     * that takes the share back below the threshold leaves it standing. */
    h->known_pct  = sim_home_known_pct(world);
    h->named      = (world->over.know[world->over.home] >= (uint8_t)OVERWORLD_SKETCHED)
                        ? 1u : 0u;
    /* SETTLED, AND THIS IS WHERE IT WAS OPEN. A drowning took one
     * colony from 31% of its island to 19% and the cartouche went back to
     * reading THIS SHORE: the whole colony forgot what it calls home because
     * one person died. A latch was built here and taken out again, because the
     * only place this file could keep one was a static in the screen, which
     * made the name depend on whether the player had opened the chart before
     * the death. It went where this comment said it belonged -- `know[home]`,
     * raised by the SIM, saved, with its moment in the chronicle. The chart is a record from the first
     * day, so its escape from fading is that record. */
    h->coast_seen = ((flats >= WMAP_COAST_MIN_TILES) &&
                     (h->known_pct >= WMAP_COAST_MIN_PCT)) ? 1u : 0u;
    if (chan > 0) {
        int pct = (chan * 100) / ((ground > 0) ? ground : 1);

        h->creeks_seen = (pct >= WMAP_CREEK_MANY_PCT) ? 2u : 1u;
    }
    h->have = 1u;
}

/* --- HOW MUCH OF THE TIDE THEY HAVE READ ---------------------------
 *
 * THE STUB IS GONE. What stood here counted TIDE CYCLES off the tide's own
 * clock, which is ground truth wearing the colony's knowledge's name -- it
 * ran whether or not anybody was there to see it, and its own comment said
 * it must not outlive the accessors it was waiting for.
 * They have landed: `sim_tide_stage` and `sim_high_water_mark` are what the
 * colony WATCHED, and this file now reads them and adds nothing.
 *
 * TWO LADDERS, ONE MAPPING, because they are not the same ladder and should
 * not pretend to be. The sim's bottom rung is NOTHING; the chart splits that
 * into "the chart says nothing" and "it comes and it goes", which is a colony
 * that has watched water without yet being able to say a pattern. Everything
 * above maps one to one. */
static uint8_t home_tide_stage(const sim_t *sim)
{
    switch (sim_tide_stage(sim)) {
    case SIM_TIDE_RHYTHM:  return (uint8_t)WMAP_TIDE_RHYTHM;
    case SIM_TIDE_MARK:    return (uint8_t)WMAP_TIDE_HIGHEST;
    case SIM_TIDE_LEARNED: return (uint8_t)WMAP_TIDE_SEA;
    default: break;
    }
    return (sim_high_water_mark(sim) > 0u) ? (uint8_t)WMAP_TIDE_MOVES
                                           : (uint8_t)WMAP_TIDE_NONE;
}

/* THE VERTICAL THE COLONY HAS WATCHED, one scalar in centimetres: the
 * high-water mark's band as a share of the tidal frame. Under-reads for a
 * colony that has only watched neaps, which is by construction
 * and the interesting half.
 *
 * THE BOTTOM OF THE FRAME IS ASSUMED. The mark
 * is measured from band 0, so this is the range a colony would state if it had
 * seen the water at its lowest. A watched LOW mark is a second scalar nobody
 * has asked for yet; when it exists this becomes high minus low and nothing
 * else here changes. */
static uint16_t home_tide_seen_cm(const sim_t *sim, const world_t *world)
{
    const site_t *s     = &world->site;
    unsigned      full  = (unsigned)s->tide_range_m * 100u;
    unsigned      bands = (s->tide_bands > 0u) ? (unsigned)s->tide_bands : 1u;
    unsigned      mark  = (unsigned)sim_high_water_mark(sim);

    if (mark > bands) { mark = bands; }
    return (uint16_t)((mark * full) / bands);
}

void wmap_learn(wmap_world_t *w, const world_t *world)
{
    const overworld_t *o    = &world->over;
    uint16_t           eye;
    int                home;
    int                i;

    /* THE LANDING CHART IS NOT A COLONY'S CHART. Nobody has woken yet, so
     * there is nothing to know and nothing to take away. */
    if (w->choosing != 0) { return; }

    eye  = sim_colony_eye_dm(world);
    home = (int)o->home;
    learn_home(&w->home, world);
    w->home.eye_dm       = eye;
    w->home.cycles       = world->tide.cycle;
    w->home.tide_stage   = home_tide_stage(&g_sim);
    w->home.tide_seen_cm = home_tide_seen_cm(&g_sim, world);

    for (i = 0; (i < w->n_islands) && (i < (int)o->site_n); ++i) {
        wmap_island_t *is = &w->islands[i];

        is->name[0]   = '\0';
        is->charted_r = 0u;
        if (i == home) {
            /* THE ONE ISLAND THAT IS NOT KNOWN AS A SHAPE. Its picture comes
             * from the sketch; this byte only decides whether the sheet may
             * write a name on it and what the tally calls it. */
            is->know = (uint8_t)((w->home.named != 0) ? WMAP_SKETCHED : WMAP_GLIMPSED);
            /* AND THE WATER THEY HAVE CHARTED IS THE WATER THEY CAN SEE, out
             * to the horizon from the highest ground they hold -- so the wash
             * widens as they climb and narrows when the climber dies. */
            is->charted_r = (uint16_t)((unsigned)o->place[i].radius +
                                       (unsigned)overworld_eye_reach_dm(eye));
        } else {
            /* THE RECORD, NOT A FRESH SIGHTING. The sim
             * raises `know[i]` to the best the colony's eye has ever reached
             * and never lowers it, so a shape resolved from the ridge is still
             * resolved after the climber dies and after a reload. This used to
             * be `overworld_quality_from` called here, off the eye of the
             * moment, which made the improvement a property of who was alive
             * when you opened the chart and put none of it in the file. */
            is->know = o->know[i];
        }
        /* THE SAME RULE AS `wmap_fill`, WHICH IS WHERE IT WAS ONLY HALF MADE.
         * This pass rewrites every island's know and name after the fill, so
         * naming at SKETCHED here put a seed's name on a shape drawn from the
         * ridge. Another island's name is earned by going there; home's is the
         * byte the colony's assent raises, and nothing else. */
        if ((i == home) ? (w->home.named != 0u)
                        : (is->know >= (uint8_t)WMAP_CHARTED)) {
            name_island(o->site[i].seed, is->name, (size_t)WMAP_NAME_MAX);
        }
    }
}
