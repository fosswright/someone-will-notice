#ifndef TW_CORE_VIEW_H
#define TW_CORE_VIEW_H

/* ONE AXIS OF THE CAMERA'S FOLLOW, AS A PURE FUNCTION.
 *
 * IT LIVES IN `core/` SO IT CAN BE TESTED. The tests assert arithmetic --
 * the view origin advances by at most one SOURCE pixel per frame while a body
 * is sliding -- and `main.c` is not linked into any test, because the render
 * path is not in the host build. A camera rule that could only be checked by
 * looking at it would leave an arithmetic claim to the eye.
 *
 * NO GLOBALS, NO FRAMEBUFFER, NO TILES. Everything is SOURCE PIXELS on one
 * axis, so the caller owns the unit conversion and this owns the rule.
 *
 *   origin  where the view starts now
 *   target  the point being followed -- the DRAWN body, not its logical tile
 *   span    the view's width on this axis
 *   dead    the deadzone: how close to the edge the target may come before
 *           the view moves at all. This is the loose edge-scroll camera,
 *           chosen over a centred one, expressed in pixels rather than
 *           tiles -- the same camera, not a new one.
 *   min     the SMALLEST legal origin. Normally 0. It goes NEGATIVE where a
 *           drawn sprite is taller than its own cell: the leader is 16x32
 *           and his head is drawn one full cell ABOVE his tile, so at world row
 *           0 it lands off the top of the panel and is clipped. Letting the
 *           view sit one cell OUTSIDE the world makes room for the overhang.
 *
 *           NO CALLER PASSES A NEGATIVE min TODAY, AND THAT IS DELIBERATE.
 *           The out-of-world allowance was REPLACED by the overhead band,
 *           which reserves the space on the PANEL instead; the call sites in
 *           `main.c` pass the band. THE PARAMETER IS STILL CORRECT AND
 *           GENERAL; ITS EXAMPLE IS SPENT.
 *   max     the largest legal origin, so the view never leaves the world
 *
 * Returns the new origin, clamped into [min, max]. */
int view_follow_axis(int origin, int target, int span, int dead,
                     int min, int max);

/* WHICH OF ITS TWO TILES A SLIDING BODY IS MOSTLY OVER.
 *
 * A pawn is drawn BETWEEN `prev_tile` and `tile`, and `move_wait`
 * counts DOWN from `move_span` across that slide. So more than half remaining
 * means the sprite is still mostly over the tile it LEFT.
 *
 * IT EXISTS AS A FUNCTION FOR THE SAME REASON `view_follow_axis` DOES: it is
 * an arithmetic claim about WHEN the tint changes, and `main.c` is not linked
 * into any test. Whether the result reads better is for the eye.
 *
 * Returns non-zero when the body has passed the midpoint and belongs to its
 * DESTINATION tile; zero while it still belongs to the one it came from. A
 * pawn with no step in flight (`span` 0) belongs to its destination. */
int view_slide_arrived(unsigned move_wait, unsigned move_span);

/* WHERE THE WORLD FIELD LANDS ON THE PANEL, AS PURE ARITHMETIC.
 *
 * IT IS HERE FOR THE REASON `view_follow_axis` IS HERE: `vis_w`, `vis_h`,
 * `view_x0`, `view_y0`, `cell_px` and `cell_py` are static in `main.c` and
 * reachable by nothing, so the layout was argued rather than measured.
 *
 * `main.c` CALLS THIS RATHER THAN KEEPING ITS OWN COPY. A second copy of the
 * arithmetic would be a parallel-copy defect planted inside the instrument
 * built to measure a defect -- and a drifted instrument reports about a screen
 * the game does not draw.
 *
 * THE PANEL DIMENSIONS ARE PARAMETERS BECAUSE `core/` CANNOT SEE THEM.
 * `SCREEN_COLS` and `TILE_W` live in `src/render/tiles.h`, which is not in the
 * isolated build. Passing them in is what keeps this testable, and it makes the
 * arithmetic explicit rather than implicit in two constants.
 *
 *   screen_w/h   the panel, in screen pixels
 *   tile_w/h     one tile in SOURCE pixels
 *   scale        screen pixels per source pixel (`g_scale`)
 *   band_cells   cells reserved at the top for tall sprites
 *
 * Returns through `out`: the field's top-left on the panel and how many whole
 * cells it spans. EVERYTHING HERE SCALES WITH `scale` EXCEPT WHAT THE CALLER
 * PASSES IN, which is the property the layout depends on. */
typedef struct {
    int x0;     /* left edge of the field on the panel, screen px */
    int y0;     /* top edge of the field on the panel, screen px */
    int cols;   /* whole cells across */
    int rows;   /* whole cells down */
    int draw_cols; /* cells to draw so the panel is covered at any scroll */
    int w;      /* cols * tile_w * scale -- covered width, screen px */
    int h;      /* rows * tile_h * scale -- covered height, screen px */
} view_field_t;

void view_field(int screen_w, int screen_h, int tile_w, int tile_h,
                int scale, int band_cells, view_field_t *out);

/* WHICH PANEL PIXELS THE DRAWN CELLS ACTUALLY REACH, near edge and
 * far edge, for a camera at a SUB-TILE offset.
 *
 * `view_field` answers where the field sits. THIS answers what the draw loop
 * covers, and they are different questions -- the loop draws `cols + 1` columns
 * starting at the tile the origin falls inside, so the FAR edge gets an extra
 * column and the NEAR edge gets a partial one hanging off the panel.
 *
 * The sub-tile scroll offset is not dropped at the near edge, but the near
 * margin can still go unpainted, because the extra column is added at ONE END.
 *
 *   sub_px   the camera origin's offset INSIDE its tile, 0 .. tile_w-1
 *
 * Returns through `out`: the first drawn pixel and the last, on the panel. The
 * caller compares them to the painted margins. NOTHING HERE KNOWS ABOUT BLACK. */
typedef struct {
    int first_px;   /* left edge of the first drawn column, panel px (may be < 0) */
    int last_px;    /* one past the right edge of the last drawn column */
} view_span_t;

void view_span(int screen_w, int tile_w, int scale, int cols, int x0,
               int sub_px, view_span_t *out);

#endif /* TW_CORE_VIEW_H */
