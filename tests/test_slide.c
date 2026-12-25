/* THE INPUTS TO MOVEMENT SMOOTHING.
 *
 * WHAT THIS FILE IS NOT: a test of `pawn_slide`. That function is static in
 * `main.c`, in the render path that is excluded from the host build, so
 * nothing here can link it. Whether the slide LOOKS like walking is seen on
 * the device or not at all.
 *
 * WHAT IT IS: the invariants `pawn_slide` TRUSTS, asserted where they are
 * produced. `prev_tile` and `move_span` are presentation state that the
 * simulation writes and never reads -- which is exactly the shape that rots
 * silently, because no simulation behaviour depends on them being
 * right. If they go wrong, the only symptom is a drawing nobody can check
 * automatically: a pawn streaking across the map from a stale tile. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "scenario.h"
#include "sim.h"
#include "world.h"
#include "worldgen.h"

static int fails;

static void check(int cond, const char *what);

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

/* Every living pawn's hint, checked at one tick. Returns the number of hints
 * seen and records the worst findings through its out-params. */
typedef struct {
    int steps;
    int far;
    int dry_span;
    int wet_span;
    int wait_over;
} hint_scan_t;

static void scan_hints(const sim_t *s, const world_t *w, hint_scan_t *out);

static void scan_hints(const sim_t *s, const world_t *w, hint_scan_t *out)
{
    int i;

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        const pawn_t *p = &s->pawn[i];
        int dcol;
        int drow;

        if (p->alive == 0u)          { continue; }
        if (p->move_span == 0u)      { continue; }
        if (p->prev_tile == p->tile) { continue; }
        out->steps++;
        dcol = ((int)p->prev_tile % WORLD_W) - ((int)p->tile % WORLD_W);
        drow = ((int)p->prev_tile / WORLD_W) - ((int)p->tile / WORLD_W);
        /* THE ONE THAT MATTERS. A step is to a NEIGHBOUR; anything else drawn
         * as a slide is a streak across the map. */
        if ((dcol < -1) || (dcol > 1) || (drow < -1) || (drow > 1)) { out->far++; }
        /* The span must be able to serve the wait it was set from, or the
         * ratio the renderer computes exceeds 1 and the pawn is drawn BEHIND
         * the tile it came from. */
        if (p->move_wait > p->move_span) { out->wait_over++; }
        if (world_water_depth(w, (int)p->tile) != 0u) {
            if ((int)p->move_span > out->wet_span) { out->wet_span = (int)p->move_span; }
        } else {
            if ((int)p->move_span > out->dry_span) { out->dry_span = (int)p->move_span; }
        }
    }
}

/* Every living pawn's hint says "I have not moved". */
static int no_step_in_flight(const sim_t *s);

static int no_step_in_flight(const sim_t *s)
{
    int i;

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        if (s->pawn[i].prev_tile != s->pawn[i].tile) { return 0; }
        if (s->pawn[i].move_span != 0u)              { return 0; }
    }
    return 1;
}

int main(void)
{
    static world_t w;
    static sim_t   s;
    sim_profile_t  prof;
    uint32_t       t;
    int            i;
    int            steps_seen = 0;
    int            dry_span = 0;
    int            wet_span = 0;
    hint_scan_t    scan;

    (void)printf("test_slide (item 6): the inputs movement smoothing trusts\n");
    (void)memset(&prof, 0, sizeof prof);
    (void)memset(&scan, 0, sizeof scan);
    arena_reset();
    if (!world_init(&w, 1234u)) { (void)printf("    FAIL: world_init\n"); return 1; }
    if (!conn_init() || !path_init() || !chron_init()) {
        (void)printf("    FAIL: subsystem init\n");
        return 1;
    }
    worldgen_build(&w);
    conn_rebuild(&w);
    if (!sim_init(&s, &w, NULL)) { (void)printf("    FAIL: sim_init\n"); return 1; }
    (void)scenario_standing_designate(&w, &s);
    {
        int stk = 0;
        int reach = scenario_standing_stockpile(&w, &s, &stk);
        (void)printf("      stockpile given: %d tiles, reachable by %d of %d pawns\n",
                     stk, reach, s.pawn_n);
    }

    /* A PAWN THAT HAS NEVER MOVED MUST NOT CLAIM A STEP. Zero would be tile
     * 0, a real corner of the map, and every pawn would be drawn sliding in
     * from it on the first frame. */
    check(no_step_in_flight(&s), "a fresh pawn has no step in flight");

    /* At least 3000 ticks, and on until someone has waded: colonists keep
     * out of the water the coming tide will close, so the first wading step
     * can come a tide or so later. */
    for (t = 0u; (t < 3000u) ||
                 ((scan.wet_span <= (SIM_MOVE_TICKS - 1)) && (t < 12000u)); ++t) {
        sim_tick(&s, &w, &prof);
        scan_hints(&s, &w, &scan);
    }
    steps_seen = scan.steps;
    dry_span   = scan.dry_span;
    wet_span   = scan.wet_span;
    check(scan.wait_over == 0,
          "move_wait never exceeds the span it was granted");

    (void)printf("      %d step-hints observed; dry span %d, wading span %d\n",
                 steps_seen, dry_span, wet_span);
    check(steps_seen > 0,
          "PRECONDITION: pawns actually stepped -- an empty run would pass "
          "every assertion below without reaching one");
    check(scan.far == 0,
          "EVERY step hint is to a NEIGHBOUR -- a non-adjacent one draws a "
          "pawn streaking across the map");
    check(dry_span == (SIM_MOVE_TICKS - 1),
          "a dry step is granted the plain movement span");
    /* THE WATER TAX IS VISIBLE IN THE DENOMINATOR, which is the whole reason
     * the span is stored rather than assumed constant: dividing by a fixed
     * SIM_MOVE_TICKS would slide a wading pawn at dry-land speed and then snap
     * it, hiding the tax in the one place a player would SEE it. */
    check(wet_span > dry_span,
          "a WADING step is granted a longer span than a dry one");

    /* A LOAD LEAVES NO STALE HINT. The colony block does not carry these
     * fields, so the loader must reset them -- otherwise the first frame after
     * a load streaks every pawn from wherever the previous world left it. */
    check(save_write(&w, &s, "build/test_slide.bin", 9u) == SAVE_OK, "saves");
    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        s.pawn[i].prev_tile = 0;      /* a real tile, and far from anyone */
        s.pawn[i].move_span = 200u;
    }
    check(save_read(&w, &s, "build/test_slide.bin", NULL) == SAVE_OK, "loads");
    check(no_step_in_flight(&s),
          "a LOAD clears the drawing hint rather than leaving a stale tile to "
          "slide from");

    if (fails != 0) { (void)printf("  test_slide: %d failed\n", fails); return 1; }
    (void)printf("  test_slide: OK -- %d hints, all adjacent, wading %d vs dry "
                 "%d\n", steps_seen, wet_span, dry_span);
    return 0;
}
