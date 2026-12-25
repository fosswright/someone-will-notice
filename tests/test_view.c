/* THE VIEW ORIGIN MOVES IN PIXELS, AND THE ARITHMETIC IS ASSERTED.
 *
 * The defect this pins: `g_vx`/`g_vy` were the origin IN TILES, so one follow
 * step moved the world TILE_W * g_scale = 48 screen pixels between two frames,
 * while the body it followed crossed a tile over FIFTEEN frames at about 3 px
 * each. The view jumped, as if the section being looked at had to load right
 * then and there.
 *
 * WHAT IS ASSERTED HERE IS ARITHMETIC AND NEEDS NO HUMAN ATTENTION. Whether
 * the result READS as smooth has no threshold and needs a person looking. */

#include <stdio.h>

#include "view.h"

#define TILE      8
#define SPAN      (13 * TILE)   /* the play field's 13 columns, in source px */
#define DEAD      (4 * TILE)    /* MARGIN 4, expressed in pixels */
#define WORLD_PX  (96 * TILE)
#define MAX_ORIGIN (WORLD_PX - SPAN)

static int fails;

static void check(int cond, const char *what);

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

/* `[ITEM 24]` WHICH PANEL PIXELS THE WORLD FIELD COVERS, AT BOTH ZOOMS.
 *
 * FOUR CANDIDATES HAVE BEEN ELIMINATED AND THERE IS NO LIVE HYPOTHESIS. This
 * does not propose a fifth. It reports the arithmetic that four sessions
 * argued about without being able to run, because it was static in `main.c`.
 *
 * HIS SYMPTOM: "it only comes from the top of the screen and the left of the
 * screen... I walked to the bottom of the map and it happens the whole way
 * down", and "It survives pressing L1. Still happens."
 *
 * WHAT IS PRINTED IS THE UNCOVERED MARGIN ON EACH EDGE AT EACH ZOOM. Nothing
 * is asserted about the cause. The one thing asserted is that the numbers are
 * REACHABLE -- if this test can compute them, the class of question is
 * measurable from now on, which is the whole point of the move. */
static void item24_report_the_margins(void)
{
    int scales[2];
    int i;

    scales[0] = 6;   /* the default view */
    scales[1] = 2;   /* the wide view, L1 */

    (void)printf("\n  item 24: uncovered panel margins, 640x480, band 1 cell\n");
    for (i = 0; i < 2; ++i) {
        view_field_t f;

        view_field(640, 480, TILE, TILE, scales[i], 1, &f);
        (void)printf("      scale %d: field %dx%d cells = %dx%d px at (%d,%d)"
                     " -- left %d right %d TOP %d bottom %d\n",
                     scales[i], f.cols, f.rows, f.w, f.h, f.x0, f.y0,
                     f.x0, 640 - (f.x0 + f.w), f.y0, 480 - (f.y0 + f.h));
    }
}

/* THE WORLD COVERS THE PANEL FROM EDGE TO EDGE, at every zoom and every
 * sub-tile scroll. The near view once left a black strip down the left. */
static int edges_covered(void)
{
    static const int scales[2] = { 6, 2 };   /* near, far */
    int bad = 0;
    int i;
    int sub;

    for (i = 0; i < 2; ++i) {
        view_field_t f;

        view_field(640, 480, TILE, TILE, scales[i], 0, &f);
        for (sub = 0; sub < TILE; ++sub) {
            view_span_t sp;

            view_span(640, TILE, scales[i], f.draw_cols, f.x0, sub, &sp);
            if ((sp.first_px > 0) || (sp.last_px < 640)) {
                (void)printf("  scale %d sub-tile %d: covered %d..%d\n",
                             scales[i], sub, sp.first_px, sp.last_px);
                bad++;
            }
        }
    }
    return bad;
}

int main(void)
{
    item24_report_the_margins();
    int origin = 0;
    int target;
    int start_origin;
    int worst_step = 0;
    int total_moved = 0;
    int outside_deadzone = 0;
    int clamped_frames = 0;

    (void)printf("test_view: the origin moves in pixels, and the\n"
                 "            tint follows the body\n");

    /* A LONG WALK EAST, ONE SOURCE PIXEL AT A TIME -- which is what a sliding
     * body does between frames. It starts inside the world and STOPS CLEAR OF
     * THE CLAMP, because at the world edge the camera correctly stops while
     * the body walks on and the target legitimately leaves the deadzone. That
     * must be a stated property of the walk, not an assumption. */
    origin = 0;
    target = DEAD;                 /* just inside the deadzone at the start */
    start_origin = origin;
    for (; target < (MAX_ORIGIN + DEAD) - TILE; ++target) {
        int before = origin;
        int step;

        origin = view_follow_axis(origin, target, SPAN, DEAD, 0, MAX_ORIGIN);
        step = (origin > before) ? (origin - before) : (before - origin);
        if (step > worst_step) { worst_step = step; }
        total_moved += step;

        if (origin >= MAX_ORIGIN) { clamped_frames++; continue; }
        /* AT the edge is HELD, not escaped. The push fires on `>=` and lands
         * the target exactly on `origin + SPAN - DEAD`, so counting that as
         * outside would fail the camera for doing its job. Outside means
         * STRICTLY beyond. */
        if ((target < (origin + DEAD)) ||
            (target > ((origin + SPAN) - DEAD))) {
            outside_deadzone++;
        }
    }

    (void)printf("      walk of %d px: worst single step %d px, origin moved "
                 "%d px, %d frames outside the deadzone, %d clamped\n",
                 target - DEAD, worst_step, total_moved, outside_deadzone,
                 clamped_frames);

    /* `[PRECONDITION -- NOT A CRITERION.]` It cannot fail while the deadzone
     * assertion below passes, GIVEN the walk was long enough, and that proviso
     * is its whole value: it does not test the camera, it tests that the walk
     * EXERCISED the camera. A short walk, or a start already at the clamp, and
     * the deadzone assertion passes having measured nothing. */
    check(total_moved > 0,
          "PRECONDITION: the walk MOVED the camera -- otherwise the deadzone "
          "result below measured nothing");
    check(total_moved > (SPAN / 2),
          "PRECONDITION: the camera moved a comparable distance to the body, "
          "not a token amount");
    check(clamped_frames == 0,
          "PRECONDITION: the measured walk stayed CLEAR OF THE WORLD-EDGE "
          "CLAMP -- at the clamp the camera correctly stops and the target "
          "leaves the deadzone by design, which is not a defect");

    /* THE STEP BOUND ITSELF. One SOURCE pixel is exactly `g_scale` screen
     * pixels, so a bound of 1 here is "at most g_scale screen pixels per
     * frame". It is a CEILING, not a target: the bound permits catch-up. */
    check(worst_step <= 1,
          "the origin advances by AT MOST ONE SOURCE PIXEL per frame -- "
          "the old tile-valued origin moved a whole TILE_W at once");

    check(edges_covered() == 0,
          "the world covers the panel edge to edge at both zooms and every "
          "sub-tile scroll");

    /* THE COUNTER-ASSERTION: the camera FOLLOWED. A frozen camera passes "it
     * never jumps" trivially and fails this. */
    check(outside_deadzone == 0,
          "the body stayed inside the deadzone for the whole walk -- a "
          "camera that never moved would let it reach the screen edge");

    /* AND THE CLAMP IS CORRECT BEHAVIOUR, ASSERTED SO NOBODY 'FIXES' IT. */
    {
        int o = MAX_ORIGIN;
        int t = WORLD_PX - 1;

        o = view_follow_axis(o, t, SPAN, DEAD, 0, MAX_ORIGIN);
        check(o == MAX_ORIGIN,
              "the world edge CLAMPS: the camera stops rather than showing "
              "past the map, even with the body still walking");
    }

    /* ---- THE TINT FOLLOWS THE BODY, NOT THE LOGICAL TILE ------
     *
     * The defect: the tint read the tile the pawn was sliding INTO, so
     * stepping into water turned him blue while he was still drawn over sand,
     * and stepping out kept him dry while drawn over water. Worst at the
     * 14-tick wading step, which is exactly where water is most visible.
     *
     * `move_wait` counts DOWN from `move_span`, so the FIRST half of a slide
     * has more than half remaining. Asserted at the boundary in both
     * directions, because a midpoint rule is exactly where an off-by-one
     * lives. */
    {
        unsigned span = 4u;   /* a dry step: SIM_MOVE_TICKS - 1 */

        check(view_slide_arrived(4u, span) == 0,
              "at the START of a step the body wears the tile it LEFT");
        check(view_slide_arrived(3u, span) == 0,
              "still the tile it left before the midpoint");
        check(view_slide_arrived(2u, span) == 1,
              "AT the midpoint it belongs to the tile it is arriving at");
        check(view_slide_arrived(0u, span) == 1,
              "at the END of a step it wears its destination");

        /* THE WADING STEP, where the defect was worst: 14 ticks, not 4. */
        check(view_slide_arrived(14u, 14u) == 0,
              "a WADING step starts on the tile it left too -- the case "
              "Q34 named as worst");
        check(view_slide_arrived(7u, 14u) == 1,
              "and crosses at its own midpoint, not at a fixed tick");

        /* A PAWN WITH NO STEP IN FLIGHT IS SIMPLY WHERE IT IS. Without this
         * the tint would consult a stale `prev_tile` on every standing pawn. */
        check(view_slide_arrived(0u, 0u) == 1,
              "a pawn not mid-step wears its own tile");
        check(view_slide_arrived(3u, 0u) == 1,
              "span 0 wins over a leftover wait -- no step, no slide");
    }

    /* ---- THE VIEW MAY SIT OUTSIDE THE WORLD SO TALL SPRITES FIT --
     *
     * The camera clamped so the view never left the world, and the LEADER is
     * drawn 16x32 with his head one full cell ABOVE his tile, so at world row 0
     * the head landed off the panel. The view may therefore extend past the
     * world edge. `min` carries it, and it is DERIVED from the tallest drawn
     * sprite rather than written as one tile. */
    {
        int over = (2 - 1) * TILE;   /* DRAW_TALLEST_CELLS - 1, in source px */
        int o;

        /* The body standing ON world row 0, with the old min of 0. */
        o = view_follow_axis(0, 0, SPAN, DEAD, 0, MAX_ORIGIN);
        check(o == 0,
              "PRECONDITION: with min 0 the view stops AT the world edge -- "
              "which is the behaviour that clipped his head");

        /* And with the overhang allowed. */
        o = view_follow_axis(0, 0, SPAN, DEAD, -over, MAX_ORIGIN);
        check(o == -over,
              "ITEM 19: the view sits one CELL outside the world so the "
              "overhang lands on the panel");
        check((0 - o) >= over,
              "ITEM 19: and the body's own tile is then at least the "
              "overhang's height from the top -- which is what makes room "
              "for a sprite drawn above its own cell");

        /* THE ALLOWANCE IS A FLOOR, NOT A DRIFT. It must not keep scrolling
         * outward as the body walks further along the edge. */
        o = view_follow_axis(-over, 0, SPAN, DEAD, -over, MAX_ORIGIN);
        check(o == -over,
              "ITEM 19: the out-of-world allowance is a LIMIT, not a slide -- "
              "the view does not keep drifting off the map");

        /* AND THE FAR EDGE IS UNTOUCHED: `max` still holds. Nothing about the
         * overhang loosens the other end. */
        o = view_follow_axis(MAX_ORIGIN, WORLD_PX, SPAN, DEAD, -over,
                             MAX_ORIGIN);
        check(o == MAX_ORIGIN,
              "ITEM 19: the FAR edge still clamps -- the overhang allowance "
              "is one-ended and does not loosen `max`");
    }

    (void)start_origin;
    if (fails != 0) { (void)printf("  test_view: %d failed\n", fails); return 1; }
    (void)printf("  test_view: OK\n");
    return 0;
}
