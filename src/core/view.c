#include "view.h"

int view_follow_axis(int origin, int target, int span, int dead,
                     int min, int max)
{
    /* THE TARGET PUSHES THE VIEW ONLY WHEN IT REACHES THE DEADZONE EDGE, which
     * is what makes this an edge-scroll rather than a centred camera. Inside
     * the deadzone the view does not move at all, and that is the property
     * wanted: a camera not centred on the character, because then movement
     * actually reads. */
    if (target < (origin + dead))            { origin = target - dead; }
    if (target >= ((origin + span) - dead))  { origin = (target - span) + dead; }
    /* THE WORLD EDGE. Here the camera CORRECTLY stops while the body walks on,
     * so the target legitimately leaves the deadzone -- which is why the
     * measured walk is required to stay clear of the clamp. A test that walks
     * into it and asserts the deadzone held would fail correct code.
     *
     * `min` IS NOT ALWAYS ZERO. See the header: a sprite drawn taller than its
     * own cell needs the view to sit outside the world, or its overhang falls
     * off the panel. */
    if (origin < min) { origin = min; }
    if (origin > max) { origin = max; }
    return origin;
}

int view_slide_arrived(unsigned move_wait, unsigned move_span)
{
    if (move_span == 0u) { return 1; }
    return ((move_wait * 2u) > move_span) ? 0 : 1;
}

void view_field(int screen_w, int screen_h, int tile_w, int tile_h,
                int scale, int band_cells, view_field_t *out)
{
    /* THE SAME FOUR LINES `main.c` USED TO HOLD, MOVED RATHER THAN COPIED.
     * `vis_w` = SCREEN_COLS / g_scale, in CELLS, where SCREEN_COLS counts
     * 8-pixel columns -- so `screen_w / tile_w` is that count and the division
     * by scale is the same one. */
    out->cols = (screen_w / tile_w) / scale;
    out->rows = ((screen_h / tile_h) / scale) - band_cells;
    out->w    = out->cols * tile_w * scale;
    out->h    = out->rows * tile_h * scale;
    /* FROM THE PANEL'S LEFT EDGE, PUSHED DOWN VERTICALLY. Where the cells
     * don't divide the panel the last one is cut by the right edge: a field
     * centred between two margins showed a black strip down the left. */
    out->x0 = 0;
    out->draw_cols = ((screen_w + (tile_w * scale) - 1) / (tile_w * scale)) + 1;
    out->y0 = band_cells * tile_h * scale;
}

void view_span(int screen_w, int tile_w, int scale, int cols, int x0,
               int sub_px, view_span_t *out)
{
    (void)screen_w;
    /* THE DRAW LOOP'S OWN ARITHMETIC. `cell_px(col)` is
     * `view_x0() + ((col * TILE_W - g_vpx) * g_scale)`, and the loop runs from
     * the tile the origin sits in for `cols` columns -- `vis_w_draw`. */
    out->first_px = x0 - (sub_px * scale);
    out->last_px  = x0 + (((cols * tile_w) - sub_px) * scale);
}
