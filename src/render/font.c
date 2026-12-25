/* Built-in font renderer.
 *
 * The glyph table's bit convention is the same as the tile format's: MSB is
 * the leftmost pixel. One convention for both means the tile
 * blitter and this share a mental model, and a bug in one is recognisable in
 * the other. */

#include <string.h>

#include "font.h"
#include "font_builtin.h"

#define FONT_ADV 6   /* 5px glyph + 1px gap; the cell is 8 wide, see below */

static const uint8_t *glyph_for(char ch);
static void           fill_cell(fb_t *fb, int x0, int y0, int scale, uint32_t ink);

static void fill_cell(fb_t *fb, int x0, int y0, int scale, uint32_t ink)
{
    int sy;

    for (sy = 0; sy < scale; ++sy) {
        int py = y0 + sy;
        int sx;

        if ((py < 0) || (py >= fb->h)) { continue; }
        for (sx = 0; sx < scale; ++sx) {
            int px = x0 + sx;

            if ((px < 0) || (px >= fb->w)) { continue; }
            fb->pixels[(py * fb->pitch) + px] = ink;
        }
    }
}

/* Lowercase folds to uppercase: the table stops at '_' because a debug HUD
 * does not need descenders, and 45-odd glyphs was the budget. */
static const uint8_t *glyph_for(char ch)
{
    int code = (int)(unsigned char)ch;

    if ((code >= 'a') && (code <= 'z')) { code -= 32; }
    if ((code < FONT_FIRST_CH) || (code > FONT_LAST_CH)) { code = '?'; }
    return FONT_8X8[code - FONT_FIRST_CH];
}

rect_t font_draw_over(fb_t *fb, int x, int y, const char *str,
                      uint32_t fg, int scale)
{
    rect_t touched = { 0, 0, 0, 0 };
    int    pen = x;
    size_t idx;
    size_t len;

    if ((fb == NULL) || (str == NULL)) { return touched; }
    len = strlen(str);

    touched.x = x;
    touched.y = y;
    touched.w = (int)len * FONT_ADV * scale;
    touched.h = FONT_CELL_H * scale;

    for (idx = 0u; idx < len; ++idx) {
        const uint8_t *rows = glyph_for(str[idx]);
        int            row;

        for (row = 0; row < FONT_CELL_H; ++row) {
            int col;

            for (col = 0; col < FONT_ADV; ++col) {
                unsigned int bits  = (unsigned int)rows[row];
                unsigned int shift = (unsigned int)(7 - col);

                if (((bits >> shift) & 1u) == 0u) { continue; }
                fill_cell(fb, pen + (col * scale), y + (row * scale), scale, fg);
            }
        }
        pen += FONT_ADV * scale;
    }
    return touched;
}

rect_t font_draw(fb_t *fb, int x, int y, const char *str,
                 uint32_t fg, uint32_t bg, int scale)
{
    rect_t touched = { 0, 0, 0, 0 };
    int    pen = x;
    size_t idx;
    size_t len;

    if ((fb == NULL) || (str == NULL)) { return touched; }
    len = strlen(str);

    touched.x = x;
    touched.y = y;
    touched.w = (int)len * FONT_ADV * scale;
    touched.h = FONT_CELL_H * scale;

    for (idx = 0u; idx < len; ++idx) {
        const uint8_t *rows = glyph_for(str[idx]);
        int            row;

        for (row = 0; row < FONT_CELL_H; ++row) {
            int col;

            for (col = 0; col < FONT_ADV; ++col) {
                unsigned int bits  = (unsigned int)rows[row];
                unsigned int shift = (unsigned int)(7 - col);
                uint32_t     ink   = (((bits >> shift) & 1u) != 0u) ? fg : bg;

                fill_cell(fb, pen + (col * scale), y + (row * scale), scale, ink);
            }
        }
        pen += FONT_ADV * scale;
    }
    return touched;
}
