#include <stddef.h>
#include <stdio.h>   /* the sprite atlas loader; nothing else here does I/O */
#include <string.h>

#include "sprite_ids.h"
#include "tiles.h"

static void fill_block(fb_t *fb, int x0, int y0, int scale, uint32_t colour);

/* One source pixel becomes a scale x scale block, clipped once rather than
 * per pixel. */
static void fill_block(fb_t *fb, int x0, int y0, int scale, uint32_t colour)
{
    int xa = (x0 < 0) ? 0 : x0;
    int xb = ((x0 + scale) > fb->w) ? fb->w : (x0 + scale);
    int ya = (y0 < 0) ? 0 : y0;
    int yb = ((y0 + scale) > fb->h) ? fb->h : (y0 + scale);
    int y;

    for (y = ya; y < yb; ++y) {
        uint32_t *row = fb->pixels + ((ptrdiff_t)y * fb->pitch);
        int       x;

        for (x = xa; x < xb; ++x) { row[x] = colour; }
    }
}

void tiles_draw(fb_t *fb, int x0, int y0, const uint8_t *glyph,
                uint32_t fg, uint32_t bg, int scale)
{
    int ty;

    if ((fb == NULL) || (glyph == NULL)) { return; }
    if (scale < 1)                       { return; }
    if ((x0 >= fb->w) || (y0 >= fb->h))  { return; }

    for (ty = 0; ty < TILE_H; ++ty) {
        int tx;

        for (tx = 0; tx < TILE_W; ++tx) {
            unsigned int bits  = (unsigned int)glyph[ty];
            unsigned int shift = (unsigned int)(7 - tx);

            fill_block(fb, x0 + (tx * scale), y0 + (ty * scale), scale,
                       (((bits >> shift) & 1u) != 0u) ? fg : bg);
        }
    }
}

/* FOREGROUND-ONLY GLYPH BLIT: set bits draw, clear bits leave the
 * framebuffer alone -- the transparent-background form tiles_draw cannot
 * be, because its bg parameter always writes. Exists for glyph overlays on
 * SPRITE cells (the ore pile is the first): the sprite is the background,
 * and a box behind the glyph would erase it. */
void tiles_draw_over(fb_t *fb, int x0, int y0, const uint8_t *glyph,
                     uint32_t fg, int scale)
{
    int ty;

    if ((fb == NULL) || (glyph == NULL)) { return; }
    if (scale < 1)                       { return; }
    if ((x0 >= fb->w) || (y0 >= fb->h))  { return; }

    for (ty = 0; ty < TILE_H; ++ty) {
        int tx;

        for (tx = 0; tx < TILE_W; ++tx) {
            unsigned int bits  = (unsigned int)glyph[ty];
            unsigned int shift = (unsigned int)(7 - tx);

            if (((bits >> shift) & 1u) != 0u) {
                fill_block(fb, x0 + (tx * scale), y0 + (ty * scale), scale, fg);
            }
        }
    }
}

/* Per-channel source-over at constant alpha. Split out for the same
 * complexity-limit reason as fill_block. */
static uint32_t blend_px(uint32_t dst, uint32_t src, unsigned a)
{
    unsigned ia = 256u - a;
    unsigned r  = ((((src >> 16) & 0xFFu) * a) + (((dst >> 16) & 0xFFu) * ia)) >> 8;
    unsigned g  = ((((src >> 8)  & 0xFFu) * a) + (((dst >> 8)  & 0xFFu) * ia)) >> 8;
    unsigned b  = (((src & 0xFFu) * a) + ((dst & 0xFFu) * ia)) >> 8;

    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void blend_block(fb_t *fb, int x0, int y0, int scale, uint32_t colour,
                        unsigned alpha)
{
    int sy;

    for (sy = 0; sy < scale; ++sy) {
        int py = y0 + sy;
        int sx;

        if ((py < 0) || (py >= fb->h)) { continue; }
        for (sx = 0; sx < scale; ++sx) {
            int px = x0 + sx;
            int at;

            if ((px < 0) || (px >= fb->w)) { continue; }
            at = (py * fb->pitch) + px;
            fb->pixels[at] = blend_px(fb->pixels[at], colour, alpha);
        }
    }
}

void tiles_draw_blend(fb_t *fb, int x0, int y0, const uint8_t *glyph,
                      uint32_t fg, uint32_t bg, int scale, unsigned alpha)
{
    int ty;

    if ((fb == NULL) || (glyph == NULL)) { return; }
    if (scale < 1)                       { return; }
    if ((x0 >= fb->w) || (y0 >= fb->h))  { return; }
    if (alpha > 255u)                    { alpha = 255u; }

    for (ty = 0; ty < TILE_H; ++ty) {
        int tx;

        for (tx = 0; tx < TILE_W; ++tx) {
            unsigned int bits  = (unsigned int)glyph[ty];
            unsigned int shift = (unsigned int)(7 - tx);

            blend_block(fb, x0 + (tx * scale), y0 + (ty * scale), scale,
                        (((bits >> shift) & 1u) != 0u) ? fg : bg, alpha);
        }
    }
}

/* ---- 16x16 sprite atlas -------------------------------------------------
 *
 * File format (tools/pack2bin.py): "TW16", u16le count, u16le PALETTE ENTRY
 * COUNT, that many u32le ARGB palette entries, then count x 256
 * palette-index bytes.
 *
 * THE PALETTE SIZE COMES FROM THE FILE. It used to be a 32 that three
 * readers each kept their own copy of -- here, pack2bin.py and bellbench.py --
 * which had to agree by hand across a Python/C boundary no header can span.
 * ZERO MEANS 32: every atlas written before the field had a meaning carries a
 * zero there, so the old size is correct by absence rather than by migration
 * (the same shape as the fall flag and the bell used). Bytes are
 * assembled manually so the reader has no endianness of its own. A short or
 * garbled file loads as zero sprites -- absence and damage are the same
 * safe state, and the caller reports the count it got. */

#define SPR_MAX   2048  /* the u16 count allows more; 512 KB. The work animations took it past 256, the poses past 512, the colonist looks near 1024 */
#define SPR_SIDE  16
#define SPR_BYTES 256
#define SPR_TRANSPARENT 31u
/* The index byte bounds the table at 256. Index 31 stays transparent
 * however large the table grows -- the slot is pinned, and the table grows
 * AROUND it, so 256 entries is 255 colours and one hole. */
#define SPR_PAL_MAX     256u
#define SPR_PAL_LEGACY  32u

static uint32_t g_spr_pal[SPR_PAL_MAX];
/* THE WET TABLE IS SIZED FROM THE SAME PLACE AND FILLED TO THE SAME COUNT.
 * Leaving it at 32 while the master grows does not fail -- it leaves every new
 * colour unshifted while the old ones shift correctly, so a submerged pawn in
 * a new hue draws almost right. 16.5d, and it fails by looking plausible. */

static uint32_t g_spr_pal_wet[SPR_WET_LEVELS][SPR_PAL_MAX];
/* The damp family: the ground's OWN colours, darkened. See tiles.h. */
static uint32_t g_spr_pal_damp[SPR_WET_LEVELS][SPR_PAL_MAX];
/* THE NIGHT FAMILIES, one per step below daylight, derived from the
 * three day tables above. Level 0 IS the day table, so these hold 1..N. */
static uint32_t g_spr_pal_night[SPR_NIGHT_LEVELS][SPR_PAL_MAX];
static uint32_t g_spr_pal_wet_night[SPR_NIGHT_LEVELS][SPR_WET_LEVELS][SPR_PAL_MAX];
static uint32_t g_spr_pal_damp_night[SPR_NIGHT_LEVELS][SPR_WET_LEVELS][SPR_PAL_MAX];
static unsigned g_night = 0u;
static unsigned g_spr_pal_n = SPR_PAL_LEGACY;
static uint8_t  g_spr_px[SPR_MAX][SPR_BYTES];
/* Bit y set: source row y has no transparent pixel, so a scaled copy of it
 * can be replicated down with memcpy instead of re-walked. */
static uint16_t g_spr_opaque[SPR_MAX];
/* Per source row, the first and one past the last painted column (equal:
 * the row is empty). The ground's edge pieces and overlays are a few
 * pixels in a transparent cell, and walking all 256 of them for each was
 * most of the new ground's draw cost. */
static uint8_t  g_spr_span[SPR_MAX][SPR_SIDE][2];
/* The first and one past the last painted row: an edge piece or a glint is
 * a row or two in a transparent cell, and the empty rows cost more than
 * the painted ones. */
static uint8_t  g_spr_rows[SPR_MAX][2];
static int      g_spr_n = 0;
/* Bumped whenever the atlas or a palette changes: empties the expanded-
 * sprite cache (see expanded()). */
static uint32_t g_pal_gen = 1u;   /* bumped whenever a palette changes */

int tiles_sprites_load(const char *path)
{
    FILE   *f;
    uint8_t head[8];
    uint8_t palbuf[SPR_PAL_MAX * 4u];
    int     count;
    int     i;

    g_spr_n = 0;
    g_pal_gen++;
    f = fopen(path, "rb");
    if (f == NULL) { return 0; }
    if (fread(head, 1, sizeof head, f) != sizeof head ||
        head[0] != 'T' || head[1] != 'W' || head[2] != '1' || head[3] != '6') {
        (void)fclose(f);
        return 0;
    }
    count = (int)head[4] | ((int)head[5] << 8);
    if (count > SPR_MAX) { count = SPR_MAX; }
    /* THE SIZE OF THE BLOCK ON DISK, NOT THE NUMBER OF COLOURS IN USE. The
     * packer pads to its table size, so occupied-count and block-size differ
     * whenever the table is not full -- and using the former shorts this read
     * by the padding and decodes every sprite as garbage. The packer wrote 31
     * here once, for one build, for exactly that reason. */
    g_spr_pal_n = (unsigned)head[6] | ((unsigned)head[7] << 8);
    if (g_spr_pal_n == 0u)           { g_spr_pal_n = SPR_PAL_LEGACY; }
    if (g_spr_pal_n > SPR_PAL_MAX)   { (void)fclose(f); return 0; }
    if (fread(palbuf, 1, (size_t)g_spr_pal_n * 4u, f)
        != ((size_t)g_spr_pal_n * 4u)) {
        (void)fclose(f);
        return 0;
    }
    for (i = 0; i < (int)g_spr_pal_n; ++i) {
        const uint8_t *e = &palbuf[(ptrdiff_t)i * 4];

        g_spr_pal[i] = (uint32_t)e[0] | ((uint32_t)e[1] << 8)
                       | ((uint32_t)e[2] << 16) | ((uint32_t)e[3] << 24);
    }
    for (i = 0; i < count; ++i) {
        if (fread(g_spr_px[i], 1, SPR_BYTES, f) != SPR_BYTES) {
            (void)fclose(f);
            g_spr_n = 0;   /* a truncated atlas is no atlas */
            return 0;
        }
    }
    (void)fclose(f);
    for (i = 0; i < count; ++i) {
        int y;
        int r0 = SPR_SIDE;
        int r1 = 0;

        g_spr_opaque[i] = 0u;
        for (y = 0; y < SPR_SIDE; ++y) {
            int x;
            int hole = 0;

            int lo = SPR_SIDE;
            int hi = 0;

            for (x = 0; x < SPR_SIDE; ++x) {
                if (g_spr_px[i][(y * SPR_SIDE) + x] == SPR_TRANSPARENT) {
                    hole = 1;
                } else {
                    if (x < lo) { lo = x; }
                    hi = x + 1;
                }
            }
            if (hi == 0) { lo = 0; }
            g_spr_span[i][y][0] = (uint8_t)lo;
            g_spr_span[i][y][1] = (uint8_t)hi;
            if (hi != 0) {
                if (y < r0) { r0 = y; }
                r1 = y + 1;
            }
            if (hole == 0) { g_spr_opaque[i] = (uint16_t)(g_spr_opaque[i] | (1u << y)); }
        }
        if (r1 == 0) { r0 = 0; }
        g_spr_rows[i][0] = (uint8_t)r0;
        g_spr_rows[i][1] = (uint8_t)r1;
    }
    g_spr_n = count;
    return g_spr_n;
}

int tiles_sprites_count(void)
{
    return g_spr_n;
}

/* The older colours' damp: a darkening toward black at the top level,
 * in 1/256ths removed, scaled down the levels, so damp ground looks like a darker
 * version of itself. Only colours no wave has redrawn use
 * it; the guide's colours take DAMP_IDX. */
#define LEGACY_DAMP_MIX 96u   /* TUNE */

static uint32_t legacy_damp(uint32_t c, unsigned lv)
{
    unsigned a  = (LEGACY_DAMP_MIX * (lv + 1u)) / SPR_WET_LEVELS;
    unsigned ia = 256u - a;
    unsigned r  = (((c >> 16) & 0xFFu) * ia) >> 8;
    unsigned g  = (((c >> 8) & 0xFFu) * ia) >> 8;
    unsigned b  = ((c & 0xFFu) * ia) >> 8;

    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

/* THE TABLES COME FROM THE ART (tools/groundart.py via sprite_ids.h), so a
 * colour and what water, damp and night do to it cannot drift apart. */
static const uint8_t  k_wet_idx[SPR_WET_LEVELS][PAL_SLOTS]     = WET_IDX;
static const uint8_t  k_damp_idx[SPR_WET_LEVELS][PAL_SLOTS]    = DAMP_IDX;
static const uint32_t k_night_rgb[SPR_NIGHT_LEVELS][PAL_SLOTS] = NIGHT_RGB;
static const uint8_t  k_plant[PLANT_KINDS][PAL_SLOTS]          = PLANT_REMAP;

static uint8_t g_plant_tab[PLANT_KINDS][SPR_PAL_MAX];

void tiles_sprites_ramps_build(void)
{
    unsigned lv;
    int      k;

    g_pal_gen++;
    for (k = 0; k < PLANT_KINDS; ++k) {
        int i;

        for (i = 0; i < (int)SPR_PAL_MAX; ++i) {
            g_plant_tab[k][i] = (i < PAL_SLOTS) ? k_plant[k][i] : (uint8_t)i;
        }
    }
    for (lv = 0u; lv < SPR_WET_LEVELS; ++lv) {
        int i;

        for (i = 0; i < (int)g_spr_pal_n; ++i) {
            if (i >= PAL_SLOTS) {   /* an atlas newer than this build's tables */
                g_spr_pal_wet[lv][i]  = g_spr_pal[i];
                g_spr_pal_damp[lv][i] = legacy_damp(g_spr_pal[i], lv);
                continue;
            }
            g_spr_pal_wet[lv][i] = g_spr_pal[k_wet_idx[lv][i]];
            g_spr_pal_damp[lv][i] = (k_damp_idx[lv][i] == 255u)
                                    ? legacy_damp(g_spr_pal[i], lv)
                                    : g_spr_pal[k_damp_idx[lv][i]];
        }
    }
}

/* THE LOOK REMAP. pack2bin writes which palette entries a
 * colonist varies by (skin, hair, shirt, trousers) and, per variant, the
 * palette members they become. The art decides the colours; this only
 * builds the index tables. */
static const uint8_t k_look_slot[LOOK_SLOTS] = LOOK_SLOT_IDX;
static const uint8_t k_look_row[LOOK_ROWS][LOOK_SLOTS] = LOOK_TABLE;

static unsigned g_look_n;
static uint8_t  g_look_remap[LOOK_ROWS][SPR_PAL_MAX];

int tiles_sprites_look_variants(unsigned n)
{
    unsigned v;

    g_look_n = 0u;
    g_pal_gen++;
    if (n == 0u) { return 1; }
    if (n > LOOK_ROWS) { return 0; }
    for (v = 0u; v < n; ++v) {
        unsigned i;

        for (i = 0u; i < SPR_PAL_MAX; ++i) { g_look_remap[v][i] = (uint8_t)i; }
        for (i = 0u; i < LOOK_SLOTS; ++i) {
            g_look_remap[v][k_look_slot[i]] = k_look_row[v][i];
        }
    }
    g_look_n = n;
    return 1;
}

/* THE ONE DRAW BODY, WITH AN OPTIONAL INDEX REMAP.
 *
 * `tiles_draw_sprite_ex` AND `tiles_draw_sprite_look` ARE THE SAME FUNCTION
 * WITH AND WITHOUT A TABLE, rather than two loops that must agree. A second
 * copy of the blit is the parallel-copy defect (16.5d), and it would be a copy
 * of the one place every sprite in the game goes through. */
static void draw_sprite_remap(fb_t *fb, int x0, int y0, int idx, int scale,
                              int rows, int wet, const uint8_t *remap);

void tiles_draw_sprite_look(fb_t *fb, int x0, int y0, int idx, int scale,
                            int rows, int wet, unsigned v)
{
    /* NO VARIANTS BUILT, OR A VARIANT OUT OF RANGE, DRAWS THE SHIPPED COLOURS.
     * That is the uniform colony -- the state before this milestone -- and it
     * is the right answer rather than an error: a rendering hint must not blank
     * or recolour a sprite by being wrong. */
    if ((g_look_n == 0u) || (v >= g_look_n)) {
        draw_sprite_remap(fb, x0, y0, idx, scale, rows, wet, NULL);
        return;
    }
    draw_sprite_remap(fb, x0, y0, idx, scale, rows, wet, g_look_remap[v]);
}

void tiles_draw_sprite_ex(fb_t *fb, int x0, int y0, int idx, int scale,
                          int rows, int wet)
{
    draw_sprite_remap(fb, x0, y0, idx, scale, rows, wet, NULL);
}

/* HOW FAR A NIGHT STEP DARKENS AND DESATURATES, at the deepest step,
 * in 1/256ths removed. TUNE, and the two numbers are separate because they do
 * different jobs: the DARKENING is what makes it night, the DESATURATION is
 * what keeps it from looking like a colour filter -- colour vision fails at
 * low light and the picture should say so.
 *
 * `[NO RULE OF THUMB EXISTS AND THE RESEARCH SAYS SO.]` Nothing published
 * gives a threshold for how far a 2D game may darken, and the games that got
 * it wrong all got it wrong the same way -- they darkened until the player's
 * DISPLAY became the variable (Valheim, Project Zomboid). The one measured
 * number that bears on it is ours: this panel separates 6-8 brightness steps
 * and blacks are lifted by ambient light. So the floor is set at a third of
 * daylight rather than at black, and it is chosen to be LOOKED AT on the
 * device rather than argued here.
 *
 * FALSIFIES IF: the tide edge cannot be found at the far zoom on a moonless
 * night (too dark -- and the tide not caring is the thing a player must be
 * able to see); or if a full-moon night is indistinguishable from dusk. */
#define NIGHT_DARK_MAX   168u   /* TUNE */
#define NIGHT_DESAT_MAX  160u   /* TUNE */

/* One palette entry, taken `lv` steps into the night. Integer, and the luma
 * weights are the usual sRGB ones scaled to 256. */
static uint32_t night_shade(uint32_t c, unsigned lv)
{
    unsigned amt  = (lv * 256u) / SPR_NIGHT_LEVELS;
    unsigned keep = 256u - ((amt * NIGHT_DARK_MAX) >> 8);
    unsigned sat  = 256u - ((amt * NIGHT_DESAT_MAX) >> 8);
    unsigned r    = (c >> 16) & 0xFFu;
    unsigned g    = (c >> 8) & 0xFFu;
    unsigned b    = c & 0xFFu;
    unsigned luma = ((r * 54u) + (g * 183u) + (b * 19u)) >> 8;

    r = (((r * sat) + (luma * (256u - sat))) >> 8);
    g = (((g * sat) + (luma * (256u - sat))) >> 8);
    b = (((b * sat) + (luma * (256u - sat))) >> 8);
    r = (r * keep) >> 8;
    g = (g * keep) >> 8;
    b = (b * keep) >> 8;
    return (c & 0xFF000000u) | (r << 16) | (g << 8) | b;
}

/* A palette slot at night level lv (1..): the guide's colours from their
 * ramp table, the older ones darkened and desaturated as before. */
static uint32_t night_of(int i, unsigned lv)
{
    if ((i < PAL_SLOTS) && (k_night_rgb[lv - 1u][i] != 0u)) {
        return k_night_rgb[lv - 1u][i];
    }
    return night_shade(g_spr_pal[i], lv);
}

void tiles_sprites_night_build(void)
{
    unsigned lv;

    g_pal_gen++;
    for (lv = 0u; lv < SPR_NIGHT_LEVELS; ++lv) {
        unsigned wl;
        int      i;

        for (i = 0; i < (int)g_spr_pal_n; ++i) {
            g_spr_pal_night[lv][i] = night_of(i, lv + 1u);
        }
        for (wl = 0u; wl < SPR_WET_LEVELS; ++wl) {
            for (i = 0; i < (int)g_spr_pal_n; ++i) {
                int w = (i < PAL_SLOTS) ? (int)k_wet_idx[wl][i] : i;
                int d = (i < PAL_SLOTS) ? (int)k_damp_idx[wl][i] : 255;

                /* every wet entry is a slot, so its night is that slot's */
                g_spr_pal_wet_night[lv][wl][i] = night_of(w, lv + 1u);
                g_spr_pal_damp_night[lv][wl][i] = (d != 255)
                    ? night_of(d, lv + 1u)
                    : night_shade(g_spr_pal_damp[wl][i], lv + 1u);
            }
        }
    }
}

static int g_plant = -1;

void tiles_sprites_plants(int kind)
{
    g_plant = ((kind >= 0) && (kind < PLANT_KINDS)) ? kind : -1;
}

static const uint32_t *wet_palette(int wet);

uint32_t tiles_pal_colour(int slot)
{
    if ((slot < 0) || (slot >= (int)g_spr_pal_n)) { return 0xFF000000u; }
    return wet_palette(0)[slot];
}

void tiles_sprites_night(unsigned level)
{
    g_night = (level > SPR_NIGHT_LEVELS) ? SPR_NIGHT_LEVELS : level;
}

uint32_t tiles_night_colour(uint32_t c)
{
    return (g_night == 0u) ? c : night_shade(c, g_night);
}

/* The palette a signed wet level selects (tiles.h), at the night level in
 * force. CLAMPED at both ends rather than refused: a level is a rendering hint
 * and a wrong one must not blank a sprite. */
static const uint32_t *wet_palette(int wet)
{
    unsigned n = g_night;

    if (wet > (int)SPR_WET_LEVELS)  { wet = (int)SPR_WET_LEVELS; }
    if (wet < -(int)SPR_WET_LEVELS) { wet = -(int)SPR_WET_LEVELS; }
    if (n == 0u) {
        if (wet > 0) { return g_spr_pal_wet[wet - 1]; }
        if (wet < 0) { return g_spr_pal_damp[(-wet) - 1]; }
        return g_spr_pal;
    }
    if (wet > 0) { return g_spr_pal_wet_night[n - 1u][wet - 1]; }
    if (wet < 0) { return g_spr_pal_damp_night[n - 1u][(-wet) - 1]; }
    return g_spr_pal_night[n - 1u];
}

/* Hole-free sprites already looked up in a palette, 32 bits a pixel, so the
 * ground (most of the screen) is row copies rather than a lookup a pixel.
 * Direct-mapped by (sprite, palette); a palette rebuild empties it. */
/* THE CACHE GREW BECAUSE NIGHT MULTIPLIED ITS KEY SPACE BY FIVE,
 * and this is the one real engineering cost of the ramp.
 *
 * `XC_PALS` was 13 (dry, six wet, six damp); with a night dimension it is 65,
 * and the far zoom draws about 1,300 cells a frame. A direct-mapped cache
 * whose working set has outgrown it does NOT draw a wrong picture -- it misses
 * every lookup and re-expands 256 pixels each time, which shows up as a frame
 * rate and nowhere else. 64 slots would also have collided pathologically:
 * `idx * 65` is congruent to `idx` modulo 64, so every sprite would have
 * mapped to the same slot as itself at a different night level.
 *
 * 256 SLOTS, AND 65 IS COPRIME WITH 256, so the multiplier spreads instead of
 * folding. 256 KiB against the device's 128 MiB.
 *
 * `[AND THE CLIFF WAS MEASURED FOR AND NOT FOUND -- SAID PLAINLY, because a
 *   precaution reported as a fix is how a wrong belief survives.]`
 * `--bench 600 --bench-at 8000` draws 1,244 cached lookups a frame at the far
 * zoom and misses FOUR of 746,879 at night -- and it misses the same four with
 * `XC_SLOTS` put back to 64. The working set of distinct (sprite, palette)
 * pairs on one screen is far under 64 even with night on it, so the thrash the
 * research predicted does not happen in anything measurable here. Far-zoom
 * draw time goes 440 us by day to 470 at night, and that 7% is the per-cell
 * `sim_dark_at` call, not the cache.
 *
 * IT IS STILL 256, for one reason that a measurement cannot retire: at 64,
 * `idx * 65` is congruent to `idx` modulo 64, so sprite N at night level 1 and
 * sprite N+1 at level 0 map to the SAME SLOT BY CONSTRUCTION. No frame I drew
 * had a working set big enough to feel it; none of them proves the absence of
 * one that would, and the fix costs 192 KiB. `tiles_cache_stats` is how the
 * next person checks rather than assumes. */
#define XC_SLOTS 256
#define XC_PALS  (((2 * (int)SPR_WET_LEVELS) + 1) * ((int)SPR_NIGHT_LEVELS + 1))

static uint32_t g_xc_px[XC_SLOTS][SPR_BYTES];
static int16_t  g_xc_idx[XC_SLOTS];
static int16_t  g_xc_pal[XC_SLOTS];
static uint32_t g_xc_gen[XC_SLOTS];
static unsigned long g_xc_hit;
static unsigned long g_xc_miss;

void tiles_cache_stats(unsigned long *hits, unsigned long *misses)
{
    if (hits != NULL)   { *hits = g_xc_hit; }
    if (misses != NULL) { *misses = g_xc_miss; }
}

void tiles_cache_stats_reset(void)
{
    g_xc_hit = 0uL;
    g_xc_miss = 0uL;
}

static const uint32_t *expanded(int idx, int pal_id, const uint32_t *pal)
{
    int slot = ((idx * XC_PALS) + pal_id) % XC_SLOTS;
    int i;

    if ((g_xc_gen[slot] == g_pal_gen) && (g_xc_idx[slot] == idx) &&
        (g_xc_pal[slot] == pal_id)) {
        g_xc_hit++;
        return g_xc_px[slot];
    }
    g_xc_miss++;
    for (i = 0; i < SPR_BYTES; ++i) { g_xc_px[slot][i] = pal[g_spr_px[idx][i]]; }
    g_xc_idx[slot] = (int16_t)idx;
    g_xc_pal[slot] = (int16_t)pal_id;
    g_xc_gen[slot] = g_pal_gen;
    return g_xc_px[slot];
}

/* THE ONE SPRITE BLIT. Source rows [src_y0, src_y0 + rows) of sprite `idx`
 * to (x0, y0), each source pixel a scale x scale block. Clipped once per
 * call, not per pixel: this runs for every cell on screen, 1300 of them at
 * the far zoom, and the device has a fraction of this host's speed. Each
 * source row is written into its first screen row; the other scale - 1
 * rows are a memcpy of it when the source row has no holes, else the same
 * walk again. TRANSPARENCY IS TESTED BEFORE THE REMAP, so index 31 stays
 * the hole however the table is built. */
static void blit_rows(fb_t *fb, int x0, int y0, int idx, int scale, int src_y0,
                      int rows, int wet, const uint8_t *remap)
{
    const uint32_t *pal = wet_palette(wet);
    const uint32_t *xc  = NULL;
    int sx0 = 0;
    int sx1 = SPR_SIDE;
    int xa;
    int xb;
    int y;
    int y_end;

    /* Source columns with any part on screen. */
    if (x0 < 0)                           { sx0 = (-x0) / scale; }
    if ((x0 + (SPR_SIDE * scale)) > fb->w) { sx1 = (fb->w - x0 + scale - 1) / scale; }
    if (sx1 > SPR_SIDE) { sx1 = SPR_SIDE; }
    if (sx0 >= sx1)     { return; }
    xa = x0 + (sx0 * scale);
    xb = x0 + (sx1 * scale);
    if (xa < 0)     { xa = 0; }
    if (xb > fb->w) { xb = fb->w; }
    if ((remap == NULL) && (g_plant >= 0)) { remap = g_plant_tab[g_plant]; }
    if ((g_spr_opaque[idx] == 0xFFFFu) && (remap == NULL)) {
        int w = wet;

        if (w > (int)SPR_WET_LEVELS)  { w = (int)SPR_WET_LEVELS; }
        if (w < -(int)SPR_WET_LEVELS) { w = -(int)SPR_WET_LEVELS; }
        /* THE KEY CARRIES THE NIGHT LEVEL, or two cells at different levels
         * would share an entry and the fire's light would leak across the
         * map. The wet/damp part is 0..12; night multiplies it up. */
        xc = expanded(idx,
                      (int)(g_night * (unsigned)((2 * SPR_WET_LEVELS) + 1u))
                      + w + (int)SPR_WET_LEVELS, pal);
    }

    /* only the painted rows */
    y     = (int)g_spr_rows[idx][0] - src_y0;
    y_end = (int)g_spr_rows[idx][1] - src_y0;
    if (y < 0)        { y = 0; }
    if (y_end > rows) { y_end = rows; }
    for (; y < y_end; ++y) {
        const uint8_t *src = g_spr_px[idx] + ((src_y0 + y) * SPR_SIDE);
        int            ya  = y0 + (y * scale);
        int            yb  = ya + scale;
        int            opaque = (g_spr_opaque[idx] & (1u << (src_y0 + y))) != 0u;
        int            px0 = sx0;
        int            px1 = sx1;
        int            dy;

        /* only the painted columns of a row with holes */
        if (opaque == 0) {
            if (g_spr_span[idx][src_y0 + y][0] > px0) { px0 = g_spr_span[idx][src_y0 + y][0]; }
            if (g_spr_span[idx][src_y0 + y][1] < px1) { px1 = g_spr_span[idx][src_y0 + y][1]; }
            if (px0 >= px1) { continue; }
        }
        if (ya < 0)     { ya = 0; }
        if (yb > fb->h) { yb = fb->h; }
        for (dy = ya; dy < yb; ++dy) {
            uint32_t *row = fb->pixels + ((ptrdiff_t)dy * fb->pitch);
            int       x;

            if ((dy > ya) && (opaque != 0)) {
                const uint32_t *first = fb->pixels + ((ptrdiff_t)ya * fb->pitch);

                (void)memcpy(row + xa, first + xa, (size_t)(xb - xa) * sizeof *row);
                continue;
            }
            if ((opaque != 0) && (remap == NULL)) {
                /* No holes, no remap: a straight palette expansion, the
                 * ground's case and most of the screen. */
                uint32_t *d = row + xa;
                int       k;

                if ((scale == 1) && (xc != NULL)) {
                    (void)memcpy(d, xc + ((src_y0 + y) * SPR_SIDE) + sx0,
                                 (size_t)(sx1 - sx0) * sizeof *d);
                    continue;
                }
                if (scale == 1) {
                    for (x = sx0; x < sx1; ++x) { *d++ = pal[src[x]]; }
                    continue;
                }
                x = sx0;
                if (x0 + (x * scale) < xa) {   /* a block cut by the left edge */
                    for (k = x0 + (x * scale); k < (x0 + ((x + 1) * scale)); ++k) {
                        if (k >= xa) { *d++ = pal[src[x]]; }
                    }
                    x++;
                }
                for (; (x < sx1) && ((x0 + ((x + 1) * scale)) <= xb); ++x) {
                    uint32_t c = pal[src[x]];

                    for (k = 0; k < scale; ++k) { *d++ = c; }
                }
                if (x < sx1) {                  /* ... and by the right edge */
                    uint32_t c = pal[src[x]];

                    while (d < (row + xb)) { *d++ = c; }
                }
                continue;
            }
            if (scale == 1) {
                for (x = px0; x < px1; ++x) {
                    uint8_t v = src[x];

                    if (v == SPR_TRANSPARENT) { continue; }
                    row[x0 + x] = pal[(remap != NULL) ? remap[v] : v];
                }
                continue;
            }
            for (x = px0; x < px1; ++x) {
                uint8_t  v = src[x];
                uint32_t c;
                int      pa;
                int      pb;
                int      p;

                if (v == SPR_TRANSPARENT) { continue; }
                c  = pal[(remap != NULL) ? remap[v] : v];
                pa = x0 + (x * scale);
                pb = pa + scale;
                if (pa < xa) { pa = xa; }
                if (pb > xb) { pb = xb; }
                for (p = pa; p < pb; ++p) { row[p] = c; }
            }
        }
    }
}

static void draw_sprite_remap(fb_t *fb, int x0, int y0, int idx, int scale,
                              int rows, int wet, const uint8_t *remap)
{
    if ((fb == NULL) || (idx < 0) || (idx >= g_spr_n)) { return; }
    if (scale < 1) { return; }
    if (rows > SPR_SIDE) { rows = SPR_SIDE; }
    if (rows <= 0) { return; }
    blit_rows(fb, x0, y0, idx, scale, 0, rows, wet, remap);
}

void tiles_draw_sprite(fb_t *fb, int x0, int y0, int idx, int scale)
{
    tiles_draw_sprite_ex(fb, x0, y0, idx, scale, SPR_SIDE, 0);
}

void tiles_draw_sprite_slice(fb_t *fb, int x0, int y0, int idx, int scale,
                             int src_y0, int src_rows, int wet)
{
    if ((fb == NULL) || (idx < 0) || (idx >= g_spr_n)) { return; }
    if (scale < 1) { return; }
    if (src_y0 < 0) { src_y0 = 0; }
    if (src_y0 >= SPR_SIDE) { return; }
    if (src_rows > (SPR_SIDE - src_y0)) { src_rows = SPR_SIDE - src_y0; }
    if (src_rows <= 0) { return; }
    blit_rows(fb, x0, y0, idx, scale, src_y0, src_rows, wet, NULL);
}
