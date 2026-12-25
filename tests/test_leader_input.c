/* A REPORTED INPUT DEFECT, MADE INTO AN INSTRUMENT.
 *
 * The report: the previous directional input seems stored and is not
 * overridden until the second press.
 *
 * THE MECHANISM IT POINTS AT: `leader_walk` asks for a new step ONLY when
 * the previous path is spent -- `if (step >= path.len && dir != 0)`. The held
 * direction is read AT THAT INSTANT and at no other. So a press that begins
 * and ends between two step boundaries is never seen at all, and the player
 * presses again.
 *
 * A STEP IS SIM_MOVE_TICKS TICKS ON DRY GROUND AND SIM_MOVE_TICKS x
 * SIM_WATER_MOVE_MULT IN STANDING WATER. At 20 ticks/sec that is a quarter of
 * a second dry and THREE QUARTERS wading -- and the wading case is the one a
 * player meets at the shoreline this game is about.
 *
 * THIS DEFECT IS ONE `make check` COULD HAVE CAUGHT. It needs no screen: it is
 * entirely a question of when the sim reads a value. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "sim.h"
#include "world.h"
#include "worldgen.h"

static int fails;

static void check(int cond, const char *what);

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

/* Hold a direction for `hold` ticks, then release and run `after` more.
 * Returns the tile the leader ended on. */
static int32_t press(sim_t *s, world_t *w, int dc, int dr, int hold, int after)
{
    sim_profile_t prof;
    int t;

    (void)memset(&prof, 0, sizeof prof);
    for (t = 0; t < hold; ++t) {
        sim_leader_hold(s, dc, dr);
        sim_tick(s, w, &prof);
    }
    for (t = 0; t < after; ++t) {
        sim_leader_hold(s, 0, 0);
        sim_tick(s, w, &prof);
    }
    return s->pawn[s->leader].tile;
}

/* THE FRAME-ACCURATE CASE, AND IT IS THE ONLY SHAPE THAT CAUGHT THE
 * DEFECT HE REPORTED THREE TIMES.
 *
 * Every case above calls hold-then-tick, once per tick. The game does
 * neither: it runs at 60 Hz with a tick every third frame, and it TICKS
 * BEFORE READING INPUT (`main.c` :3224 then :3245). Under that cadence a
 * step is committed into the path as soon as the previous one is spent,
 * and then sits for four more ticks before being TAKEN -- during which the
 * player can press anything, and the committed step did not care.
 *
 * Frame-accurate tracing is what identified it: `dcol=1` with east held,
 * at the tick that moved him NORTH, because the path still held
 * `len=1 step=0` from the north he had let go of.
 *
 * FOUR EARLIER TESTS PASSED OVER THIS. They were not wrong, they were the
 * wrong SHAPE -- the harness modelled a loop the game does not run. That
 * is the narrowness that mattered, and it was in the harness rather than
 * in the coverage. */
static void frame_accurate(sim_t *s, world_t *w, int leader);

static void frame_accurate(sim_t *s, world_t *w, int leader)
{
        sim_profile_t prof;
    int           f;
    int32_t       at_release = -1;

    (void)memset(&prof, 0, sizeof prof);
    for (f = 0; f < 200; ++f) {
        int dc = 0;
        int dr = 0;

        if (f < 60)       { dr = -1; }   /* hold NORTH */
        else if (f == 60) { dc = 0; }    /* release for one frame */
        else              { dc = 1; }    /* then hold EAST */

        if ((f % 3) == 0) { sim_tick(s, w, &prof); }  /* TICK FIRST */
        sim_leader_hold(s, dc, dr);                    /* input AFTER */
        if (f == 60) { at_release = s->pawn[leader].tile; }
        if ((f > 60) && (f < 90) && (at_release >= 0)) {
            int drow = ((int)s->pawn[leader].tile / WORLD_W)
                     - ((int)at_release / WORLD_W);

            if (drow != 0) {
                (void)printf("      frame %d: moved %d row(s) after the "
                             "release -- stale direction\n", f, drow);
                check(0, "NO STEP IN THE RELEASED DIRECTION under the "
                         "game's own frame order -- his 'it takes the "
                         "previous input, does that, and then goes the "
                         "direction that I pressed'");
                break;
            }
        }
    }
    (void)printf("      frame-accurate: released NORTH, held EAST, "
                 "ended col %+d row %+d\n",
                 ((int)s->pawn[leader].tile % WORLD_W)
                     - ((int)at_release % WORLD_W),
                 ((int)s->pawn[leader].tile / WORLD_W)
                     - ((int)at_release / WORLD_W));
}


/* FOUR-DIRECTIONAL, LAST PRESS WINS -- AND THE INPUTS PASS THROUGH
 * THE OVERLAP, WHICH IS THE PART THE OLD HARNESS COULD NOT DO.
 *
 * Every turn below rolls from one direction to the next THROUGH the
 * both-held frames a physical rocker produces. A test that inserts a clean
 * neutral frame between two directions verifies a motion no thumb performs.
 */

/* No diagonal may ever be TAKEN, and none may ever be FACED. Called after
 * every poll in the sweep -- the facing half matters on its own because the
 * reticle and the action menu both read it, and a corner reticle was half of
 * what the device reported. */
static void check_single_axis(const sim_t *s, int *diag_face);

static void check_single_axis(const sim_t *s, int *diag_face)
{
    if ((s->leader_face_dcol != 0) && (s->leader_face_drow != 0)) { (*diag_face)++; }
}

/* Roll from SOUTH to EAST through `overlap` both-held frames, starting the
 * roll at frame `start` so the turn lands at every phase of the step cycle.
 * Returns the number of DIAGONAL steps taken. */
static int roll_once(sim_t *s, world_t *w, int leader, int start, int overlap,
                     int *diag_face, int *steps);

static int roll_once(sim_t *s, world_t *w, int leader, int start, int overlap,
                     int *diag_face, int *steps)
{
    sim_profile_t prof;
    int           f;
    int           diag = 0;

    (void)memset(&prof, 0, sizeof prof);
    for (f = 0; f < (start + overlap + 30); ++f) {
        int32_t before = s->pawn[leader].tile;
        uint8_t dirs;

        if (f < start)                { dirs = (uint8_t)SIM_DIR_DOWN; }
        else if (f < (start + overlap)) {
            dirs = (uint8_t)(SIM_DIR_DOWN | SIM_DIR_RIGHT);   /* THE ROCKER */
        } else                        { dirs = (uint8_t)SIM_DIR_RIGHT; }

        if ((f % 3) == 0) { sim_tick(s, w, &prof); }   /* the game's order */
        if (s->pawn[leader].tile != before) {
            int dcol = ((int)s->pawn[leader].tile % WORLD_W)
                     - ((int)before % WORLD_W);
            int drow = ((int)s->pawn[leader].tile / WORLD_W)
                     - ((int)before / WORLD_W);

            (*steps)++;
            if ((dcol != 0) && (drow != 0)) { diag++; }
        }
        sim_leader_buttons(s, dirs);
        check_single_axis(s, diag_face);
    }
    return diag;
}

/* A TILE THE ROLL CAN ACTUALLY WALK OUT OF, re-derived for EVERY shape rather
 * than once. The tide moves walkability under a long sweep, so a home chosen
 * at the start can be underwater by the end -- and a wedged leader takes no
 * diagonal steps, which would pass the sweep for the wrong reason. */
static int open_tile(const world_t *w);

static int open_tile(const world_t *w)
{
    int t;

    for (t = 0; t < (WORLD_W * WORLD_H); ++t) {
        int col = t % WORLD_W;
        int row = t / WORLD_W;

        if (((col + 1) >= WORLD_W) || ((row + 1) >= WORLD_H)) { continue; }
        if (!world_is_walkable(w, t))                          { continue; }
        if (!world_is_walkable(w, world_idx(col + 1, row)))     { continue; }
        if (!world_is_walkable(w, world_idx(col, row + 1)))     { continue; }
        if (!world_is_walkable(w, world_idx(col + 1, row + 1))) { continue; }
        return t;
    }
    return -1;
}

/* THE SWEEP. Before the fix this shape took a diagonal step in 78 of 180 cases
 * -- 43%, phase-dependent, which is why the same thumb motion behaved
 * differently each time. */
static void no_diagonal_sweep(sim_t *s, world_t *w, int leader);

static void no_diagonal_sweep(sim_t *s, world_t *w, int leader)
{
    int start;
    int overlap;
    int diag = 0;
    int diag_face = 0;
    int shapes = 0;
    int steps = 0;

    for (start = 0; start < (SIM_MOVE_TICKS * 3); ++start) {
        for (overlap = 1; overlap <= 8; ++overlap) {
            int home = open_tile(w);

            if (home < 0) { continue; }
            s->pawn[leader].tile      = (int32_t)home;
            s->pawn[leader].prev_tile = (int32_t)home;
            s->pawn[leader].path.len  = 0;
            s->pawn[leader].step      = 0;
            s->pawn[leader].move_wait = 0u;
            s->leader_dirs_prev       = 0u;
            s->leader_dcol            = 0;
            s->leader_drow            = 0;
            diag += roll_once(s, w, leader, start, overlap, &diag_face, &steps);
            shapes++;
        }
    }
    (void)printf("      %d roll shapes through the both-held overlap: "
                 "%d steps, %d diagonal, %d diagonal facings\n",
                 shapes, steps, diag, diag_face);
    /* THE CONTROL, AND WITHOUT IT THE ASSERT BELOW IS FREE. "No
     * diagonal step" is also true of a leader who never moved at all -- a
     * pawn wedged against unwalkable ground would pass this sweep in silence.
     * The count must show he was actually walking while not walking
     * diagonally. */
    check(steps >= shapes,
          "PRECONDITION: the sweep actually WALKED him -- at least one step "
          "per roll shape, so 'no diagonal' is not vacuous");
    check(diag == 0, "NO DIAGONAL STEP from any roll phase -- the game is "
                     "four-directional");
    check(diag_face == 0, "NO DIAGONAL FACING from any roll phase -- the "
                          "reticle cannot sit on a corner");
}

/* THE STALL, AND IT IS THE BEST REGRESSION CASE THIS FRONT PRODUCED: a named
 * seed, a named tile, and a failure that is TOTAL rather than subtle.
 *
 * Seed 1234, tile 1: EAST walkable, SOUTH walkable, SOUTH-EAST NOT. Holding
 * both aimed at the blocked corner, `leader_set_step` refused it, no path was
 * ever set, `move_wait` never started -- and he stood still FOREVER with the
 * reticle on a corner he had not chosen. Both individual directions were
 * legal the whole time. */
static void blocked_corner(sim_t *s, world_t *w, int leader);

static void blocked_corner(sim_t *s, world_t *w, int leader)
{
    sim_profile_t prof;
    int           t;
    int           tile = -1;
    int32_t       from;

    for (t = 0; t < (WORLD_W * WORLD_H); ++t) {
        int col = t % WORLD_W;
        int row = t / WORLD_W;

        if (((col + 1) >= WORLD_W) || ((row + 1) >= WORLD_H)) { continue; }
        if (!world_is_walkable(w, t))                          { continue; }
        if (!world_is_walkable(w, world_idx(col + 1, row)))     { continue; }
        if (!world_is_walkable(w, world_idx(col, row + 1)))     { continue; }
        if (world_is_walkable(w, world_idx(col + 1, row + 1)))  { continue; }
        tile = t;
        break;
    }
    /* PRECONDITION, NOT AN ASSUMPTION. The tide moves walkability, so the
     * corner is SOUGHT rather than hard-coded -- but if no such tile exists
     * the case is vacuous and must say so rather than pass. */
    check(tile >= 0, "PRECONDITION: a tile with both cardinals walkable and "
                     "the corner between them blocked");
    if (tile < 0) { return; }

    (void)memset(&prof, 0, sizeof prof);
    s->pawn[leader].tile      = (int32_t)tile;
    s->pawn[leader].prev_tile = (int32_t)tile;
    s->pawn[leader].path.len  = 0;
    s->pawn[leader].step      = 0;
    s->pawn[leader].move_wait = 0u;
    s->leader_dirs_prev       = 0u;
    s->leader_dcol            = 0;
    s->leader_drow            = 0;
    from = s->pawn[leader].tile;

    for (t = 0; t < 60; ++t) {
        if ((t % 3) == 0) { sim_tick(s, w, &prof); }
        sim_leader_buttons(s, (uint8_t)(SIM_DIR_DOWN | SIM_DIR_RIGHT));
    }
    (void)printf("      blocked corner at tile %d: %d -> %d over 60 frames\n",
                 tile, (int)from, (int)s->pawn[leader].tile);
    check(s->pawn[leader].tile != from,
          "A BLOCKED CORNER DOES NOT FREEZE HIM -- two legal cardinals held "
          "together must move him, not stand him still forever");
    check((s->leader_face_dcol == 0) || (s->leader_face_drow == 0),
          "AND THE RETICLE IS NOT ON THE CORNER");
}

/* THREE THINGS THE RULE LEAVES OPEN, pinned so a later edit cannot
 * quietly choose differently. These are pure input resolution -- no ticks. */
static void resolution_rules(sim_t *s);

static void resolution_rules(sim_t *s)
{
    (void)printf("      resolution: same-frame tie, release fallback, "
                 "opposing pair\n");
    /* SAME-FRAME TIE -> N, E, S, W. Both arrive in one poll, so "last"
     * has no meaning and the answer must be absolute. */
    s->leader_dirs_prev = 0u;
    s->leader_dcol = 0;
    s->leader_drow = 0;
    sim_leader_buttons(s, (uint8_t)(SIM_DIR_UP | SIM_DIR_RIGHT));
    check((s->leader_drow == -1) && (s->leader_dcol == 0),
          "SAME-FRAME TIE resolves to the fixed order: N before E");

    /* RELEASE FALLBACK -- the winner goes, another is still down, and he must
     * keep walking rather than stop with a button pressed. */
    s->leader_dirs_prev = 0u;
    s->leader_dcol = 0;
    s->leader_drow = 0;
    sim_leader_buttons(s, (uint8_t)SIM_DIR_UP);                       /* hold N */
    sim_leader_buttons(s, (uint8_t)(SIM_DIR_UP | SIM_DIR_RIGHT));     /* roll E */
    check((s->leader_dcol == 1) && (s->leader_drow == 0),
          "THE FRESH PRESS WINS: rolling onto EAST turns him east at once");
    sim_leader_buttons(s, (uint8_t)SIM_DIR_UP);                       /* drop E */
    check((s->leader_drow == -1) && (s->leader_dcol == 0),
          "RELEASE FALLBACK: releasing the winner with NORTH still down "
          "returns him to north rather than stopping him");

    /* TRUE OPPOSING PAIRS resolve by the SAME rule, not a special case. */
    s->leader_dirs_prev = 0u;
    s->leader_dcol = 0;
    s->leader_drow = 0;
    sim_leader_buttons(s, (uint8_t)SIM_DIR_LEFT);
    sim_leader_buttons(s, (uint8_t)(SIM_DIR_LEFT | SIM_DIR_RIGHT));
    check(s->leader_dcol == 1,
          "OPPOSING PAIR: the later press (RIGHT) wins over held LEFT");
    sim_leader_buttons(s, (uint8_t)SIM_DIR_LEFT);
    check(s->leader_dcol == -1,
          "OPPOSING PAIR: releasing RIGHT falls back to the still-held LEFT");
}


/* A RELEASED DIRECTION MUST NOT BUY ONE MORE TILE.
 *
 * The same input-lag report came back a fourth time, and the rocker fix did
 * not touch it: with any other button combination the input still seems one
 * button press behind.
 *
 * IT FIRES ONLY ON A GAP. Rolling never releases, so the re-aim branch owns
 * that case; LIFTING OFF and pressing again is what reaches the release
 * branch. And it is invisible when the two directions match -- the surviving
 * step is the one the player wanted. */

/* A tile with a clear run of five north AND five east, so neither leg can
 * wedge. A wall one square north makes "no extra north step" true
 * for the wrong reason -- that is exactly how the first version of this trace
 * reported a clean pass for broken code. */
static int clear_run_tile(const world_t *w);

static int clear_run_tile(const world_t *w)
{
    int t;

    for (t = 0; t < (WORLD_W * WORLD_H); ++t) {
        int col = t % WORLD_W;
        int row = t / WORLD_W;
        int k;
        int ok = 1;

        if (((col + 6) >= WORLD_W) || (row < 6))  { continue; }
        if (!world_is_walkable(w, t))             { continue; }
        for (k = 1; k <= 5; ++k) {
            if (!world_is_walkable(w, world_idx(col, row - k))) { ok = 0; break; }
            if (!world_is_walkable(w, world_idx(col + k, row))) { ok = 0; break; }
        }
        if (ok != 0) { return t; }
    }
    return -1;
}

static void put_at(sim_t *s, int leader, int tile);

static void put_at(sim_t *s, int leader, int tile)
{
    s->pawn[leader].tile      = (int32_t)tile;
    s->pawn[leader].prev_tile = (int32_t)tile;
    s->pawn[leader].path.len  = 0;
    s->pawn[leader].step      = 0;
    s->pawn[leader].move_wait = 0u;
    s->leader_dirs_prev       = 0u;
    s->leader_dcol            = 0;
    s->leader_drow            = 0;
    s->leader_tap_dcol        = 0;
    s->leader_tap_drow        = 0;
    s->leader_prev_dcol       = 0;
    s->leader_prev_drow       = 0;
}

/* Hold NORTH, lift off for `gap` frames, then hold EAST. Reports how many
 * NORTH steps were taken while nothing was held, and how many were taken
 * BEFORE the release (the control). */
static void lift_then_press(sim_t *s, world_t *w, int leader, int gap);

static void lift_then_press(sim_t *s, world_t *w, int leader, int gap)
{
    sim_profile_t prof;
    int           home = clear_run_tile(w);
    int           f;
    int           north_before = 0;
    int           north_unheld = 0;
    const int     UPF = 31;

    check(home >= 0, "PRECONDITION: a tile with a clear run north and east");
    if (home < 0) { return; }
    put_at(s, leader, home);
    (void)memset(&prof, 0, sizeof prof);

    for (f = 0; f < (UPF + gap + 40); ++f) {
        int32_t before = s->pawn[leader].tile;
        uint8_t dirs;

        if (f < UPF)              { dirs = (uint8_t)SIM_DIR_UP; }
        else if (f < (UPF + gap)) { dirs = 0u; }
        else                      { dirs = (uint8_t)SIM_DIR_RIGHT; }

        if ((f % 3) == 0) { sim_tick(s, w, &prof); }
        if (s->pawn[leader].tile != before) {
            int drow = ((int)s->pawn[leader].tile / WORLD_W)
                     - ((int)before / WORLD_W);

            if (drow != 0) {
                if (f < UPF) { north_before++; }
                /* A north step on a tick that saw NOTHING held is the defect:
                 * a step the player had already let go of. */
                else if ((s->leader_dcol == 0) && (s->leader_drow == 0)) {
                    north_unheld++;
                }
            }
        }
        sim_leader_buttons(s, dirs);
    }
    (void)printf("      lift-then-press (gap %d): %d north steps while held, "
                 "%d after the release\n", gap, north_before, north_unheld);
    /* THE CONTROL. "No north step after the release" is also true of
     * a leader who never walked north at all. */
    check(north_before > 0,
          "PRECONDITION: he actually WALKED north before letting go");
    check(north_unheld == 0,
          "A RELEASED DIRECTION BUYS NO FURTHER TILE -- his 'the input still "
          "seems one button press behind'");
}

/* THE OTHER HALF OF THE CHOICE, PINNED SO THE FIX CANNOT QUIETLY EAT IT.
 *
 * Cancel-on-release and the tap latch pull opposite ways. THE ANSWER TAKEN: a
 * press that was never ACTED ON still buys exactly one step. So the latch is
 * spent when a step is TAKEN rather than when one is committed, and a tap
 * that lands mid-step survives the cancel.
 *
 * THIS IS NOT PIVOT-ON-THE-SPOT AND MUST NOT BE READ AS IT. The leader can
 * be meant to pivot without walking; that is NOT built here. From a
 * standstill `move_wait` is zero, so a tap commits and TAKES its step on the
 * same tick -- he moves, and there is no window in which he turns instead.
 * Pivot needs a deliberate short-press rule and is its own change. */
static void tap_still_buys_a_step(sim_t *s, world_t *w, int leader);

static void tap_still_buys_a_step(sim_t *s, world_t *w, int leader)
{
    sim_profile_t prof;
    int           home = clear_run_tile(w);
    int           f;
    int           col_at_tap = -1;

    if (home < 0) { return; }
    put_at(s, leader, home);
    (void)memset(&prof, 0, sizeof prof);

    /* THE DISCRIMINATING WINDOW IS PATH-SPENT-BUT-RECOVERING, and the first
     * version of this test missed it entirely. Tapping while a step is still
     * PENDING goes through the re-aim branch, which never touched the latch in
     * either version -- so that test passed whether the latch was spent at
     * commit or at take, and proved nothing about the rule it named.
     *
     * Here: one north step is TAKEN (frames 0-2), which leaves the path spent
     * and `move_wait` running. The EAST tap then lands on the spent-path
     * branch -- the one that used to clear the latch on commit -- and is
     * released before `move_wait` expires, so cancel-on-release discards the
     * committed step. Only a latch that SURVIVED the commit can still deliver
     * the press. */
    for (f = 0; f < 40; ++f) {
        uint8_t dirs = 0u;

        if (f < 3)                    { dirs = (uint8_t)SIM_DIR_UP; }
        else if ((f >= 6) && (f < 9)) { dirs = (uint8_t)SIM_DIR_RIGHT; }
        if ((f % 3) == 0) { sim_tick(s, w, &prof); }
        if (f == 6) { col_at_tap = (int)s->pawn[leader].tile % WORLD_W; }
        sim_leader_buttons(s, dirs);
    }
    check(col_at_tap >= 0, "PRECONDITION: the tap window was reached");
    (void)printf("      tap EAST during recovery, released early: col %d -> %d\n",
                 col_at_tap, (int)s->pawn[leader].tile % WORLD_W);
    check(((int)s->pawn[leader].tile % WORLD_W) == (col_at_tap + 1),
          "A TAP THAT WAS NEVER ACTED ON STILL BUYS EXACTLY ONE STEP -- "
          "cancel-on-release must not eat the latch");
}

/* GAME SPEED, AND WHAT IT MUST NOT CHANGE.
 *
 * THIS TEST USED TO ASSERT THE OPPOSITE AND IT IS REPLACED RATHER THAN
 * RELAXED. It read "HE WALKS AT THE SAME REAL-TIME PACE AT 1x AND 16x", which
 * was true and was the defect: the tide runs in GAME time, so a body paced by
 * real time meets a different sea at every setting of the speed knob.
 * The pace is consistent per tick instead, so the property under test
 * is now the same ground per TICK.
 *
 * THE HOLD IS COUNTED IN TICKS, NOT FRAMES, which is the whole point: a batch
 * is `speed` ticks and lands every third frame, so `3 * TICKS / speed` frames
 * buys exactly `TICKS` ticks at any speed. `TICKS` is 16 -- four steps of
 * `SIM_MOVE_TICKS`, inside the five-tile clear run `clear_run_tile` promises
 * -- and it divides by 1, 4 and 16 so no run is rounded.
 *
 * A TAP IS STILL EXACTLY ONE STEP AT ANY SPEED, and that survives the change
 * for a different reason than it used to: the latch is spent on the step it
 * buys, so nothing is held afterwards to buy a second. */
#define SPEED_TICKS 16

static int speed_run(sim_t *s, world_t *w, int leader, int home, int speed,
                     int hold_ticks);

static int speed_run(sim_t *s, world_t *w, int leader, int home, int speed,
                     int hold_ticks)
{
    sim_profile_t prof;
    int           f;
    /* THE FIRST BATCH LANDS BEFORE ANY BUTTON HAS BEEN SET -- this loop ticks
     * and then reads the buttons, as the game does -- so the run is one frame
     * of batch longer than the ticks it is counting. */
    int           frames = (hold_ticks > 0)
                               ? (3 + ((3 * hold_ticks) / speed)) : 12;
    int           hold   = (hold_ticks > 0) ? frames : 1;

    put_at(s, leader, home);
    (void)memset(&prof, 0, sizeof prof);
    for (f = 0; f < frames; ++f) {
        if ((f % 3) == 0) {
            int k;

            for (k = 0; k < speed; ++k) { sim_tick(s, w, &prof); }
        }
        sim_leader_buttons(s, (f < hold) ? (uint8_t)SIM_DIR_RIGHT : 0u);
    }
    return ((int)s->pawn[leader].tile % WORLD_W) - (home % WORLD_W);
}

static void speed_is_game_time(sim_t *s, world_t *w, int leader);

static void speed_is_game_time(sim_t *s, world_t *w, int leader)
{
    int home = clear_run_tile(w);
    int tap16;
    int hold1;
    int hold4;
    int hold16;

    check(home >= 0, "PRECONDITION: a tile with a clear run east");
    if (home < 0) { return; }
    tap16  = speed_run(s, w, leader, home, 16, 0);
    hold1  = speed_run(s, w, leader, home, 1, SPEED_TICKS);
    hold4  = speed_run(s, w, leader, home, 4, SPEED_TICKS);
    hold16 = speed_run(s, w, leader, home, 16, SPEED_TICKS);
    (void)printf("      speed: tap at 16x %d col(s); %d ticks held walks "
                 "%d at 1x, %d at 4x, %d at 16x\n",
                 tap16, SPEED_TICKS, hold1, hold4, hold16);
    check(tap16 == 1, "A ONE-FRAME TAP IS ONE STEP AT ANY SPEED");
    check(hold1 > 1, "PRECONDITION: the hold walks him");
    check((hold1 == hold4) && (hold1 == hold16),
          "HE COVERS THE SAME GROUND PER TICK AT 1x, 4x AND 16x");
}

/* THE BELL DOES NOT HOLD THE LEADER.
 *
 * A CONTROLLED COMPARISON RATHER THAN A BEFORE-AND-AFTER, AND THE REASON IS
 * THAT THE FIRST MEASUREMENT OF THIS WAS CONFOUNDED. It drove the leader east
 * for 200 ticks, then rang the bell and drove him east again FROM WHERE HE HAD
 * STOPPED -- which was against an obstacle. Zero movement in the second phase
 * was read as the bell holding him, and the bell happened to be holding him,
 * so a broken method produced the right answer and nothing said otherwise.
 *
 * IT WAS CAUGHT ONLY BECAUSE THE FIX APPEARED NOT TO WORK: with the leader
 * exempted he still moved zero, because he was still against the same wall.
 *
 * SO THIS TEST BUILDS A FRESH WORLD PER TRIAL, STARTS FROM THE SAME TILE, AND
 * VARIES ONE THING: whether the bell is ringing. Three directions, because one
 * direction can be walled and prove nothing -- which is the defect above,
 * generalised into the harness that replaces it.
 *
 * IT CANNOT PASS VACUOUSLY: each direction asserts the SILENT run
 * actually moved before comparing, so a trial that was blocked anyway is a
 * failure rather than a match. */
/* Open ground round a tile, so every direction from it is a step and not
 * whatever rock or clay the seed put beside a wake spot. */
static void open_round(world_t *w, int32_t tile)
{
    int c0 = (int)tile % WORLD_W;
    int r0 = (int)tile / WORLD_W;
    int dr;

    for (dr = -6; dr <= 6; ++dr) {
        int dc;

        for (dc = -6; dc <= 6; ++dc) {
            int c = c0 + dc;
            int r = r0 + dr;

            if ((c < WORLD_MARGIN) || (r < WORLD_MARGIN) ||
                (c >= WORLD_W - WORLD_MARGIN) || (r >= WORLD_H - WORLD_MARGIN)) {
                continue;
            }
            w->kind[world_idx(c, r)] = (uint8_t)K_FLOOR;
        }
    }
    conn_rebuild(w);
}

/* A leader must not walk through fire. He once
 * walked onto the loose fire's tile like any other. Held toward a burning fire
 * he stops beside it; with the fire out the same hold walks him on. */
static void no_walking_into_fire(sim_t *s, world_t *w, int leader);

static void no_walking_into_fire(sim_t *s, world_t *w, int leader)
{
    int32_t from;
    int32_t fire;
    int32_t got;
    int     other;

    open_round(w, s->pawn[leader].tile);
    /* Nobody else on the two tiles east of him: this is about the fire. */
    for (other = 0; other < s->pawn_n; ++other) {
        if (other != leader) { s->pawn[other].alive = 0u; }
    }
    press(s, w, 0, 0, 0, SIM_MOVE_TICKS * 2);
    from = s->pawn[leader].tile;
    fire = from + 1;
    s->fire.tile = fire;
    s->fire.fuel = 1000u;
    got = press(s, w, 1, 0, SIM_MOVE_TICKS * 4, SIM_MOVE_TICKS);
    check(sim_fire_tile(s) == fire, "fire: PRECONDITION -- it is still burning");
    check(got == from, "FIRE: HELD TOWARD A BURNING FIRE, HE STOPS BESIDE IT");

    s->fire.fuel = 0u;
    got = press(s, w, 1, 0, SIM_MOVE_TICKS * 4, SIM_MOVE_TICKS);
    check(got != from, "fire: with the fire out, the same hold walks him on");
}

static void bell_does_not_hold_the_leader(void);

static void bell_does_not_hold_the_leader(void)
{
    static const uint8_t DIRS[3] = { (uint8_t)SIM_DIR_RIGHT,
                                     (uint8_t)SIM_DIR_LEFT,
                                     (uint8_t)SIM_DIR_UP };
    static const char *NAMES[3] = { "east", "west", "north" };
    int d;

    for (d = 0; d < 3; ++d) {
        int32_t moved[2];
        int     ring;

        for (ring = 0; ring < 2; ++ring) {
            static world_t lw;
            static sim_t   ls;
            sim_profile_t  prof;
            int32_t        from;
            int            i;

            (void)memset(&prof, 0, sizeof prof);
            arena_reset();
            if (!world_init(&lw, 1234u))                       { return; }
            if (!conn_init() || !path_init() || !chron_init()) { return; }
            worldgen_build(&lw);
            conn_rebuild(&lw);
            (void)sim_init(&ls, &lw, "/dev/null");
            sim_set_leader(&ls, 0);
            open_round(&lw, ls.pawn[0].tile);
            if (ring != 0) {
                lw.recall = 1u;
                for (i = 0; i < 60; ++i) { sim_tick(&ls, &lw, &prof); }
            }
            from = ls.pawn[0].tile;
            for (i = 0; i < 120; ++i) {
                sim_leader_buttons(&ls, DIRS[d]);
                sim_tick(&ls, &lw, &prof);
            }
            moved[ring] = ls.pawn[0].tile - from;
        }
        (void)printf("      %-6s bell silent %+5d   bell ringing %+5d\n",
                     NAMES[d], (int)moved[0], (int)moved[1]);
        check(moved[0] != 0,
              "the control moved at all -- a walled direction proves nothing");
        check(moved[0] == moved[1],
              "the bell does not hold the leader: driven the same distance "
              "ringing as silent");
    }
}

int main(void)
{
    static world_t w;
    static sim_t   s;
    int            leader;
    int32_t        start;
    int32_t        got;

    (void)printf("test_leader_input: a press shorter than a step must not "
                 "vanish\n");
    arena_reset();
    if (!world_init(&w, 1234u)) { (void)printf("    FAIL: world_init\n"); return 1; }
    if (!conn_init() || !path_init() || !chron_init()) {
        (void)printf("    FAIL: init\n"); return 1;
    }
    worldgen_build(&w);
    conn_rebuild(&w);
    if (!sim_init(&s, &w, NULL)) { (void)printf("    FAIL: sim_init\n"); return 1; }
    for (leader = 0; leader < SIM_MAX_PAWNS; ++leader) {
        if (s.pawn[leader].alive != 0u) { break; }
    }
    check(leader < SIM_MAX_PAWNS, "PRECONDITION: a pawn to drive");
    if (leader >= SIM_MAX_PAWNS) { return 1; }
    sim_set_leader(&s, leader);
    open_round(&w, s.pawn[leader].tile);

    /* A LONG HOLD MOVES HIM -- the control that proves the short hold below is
     * testing input timing and not a wall, a refusal, or a dead direction. */
    start = s.pawn[leader].tile;
    got   = press(&s, &w, 1, 0, SIM_MOVE_TICKS * 3, 0);
    (void)printf("      held %d ticks: tile %d -> %d\n",
                 SIM_MOVE_TICKS * 3, (int)start, (int)got);
    check(got != start, "PRECONDITION: a HELD direction does move him");

    /* THE PHASE IS THE WHOLE TEST, AND THE FIRST DRAFT MISSED IT. A tap that
     * lands exactly ON a step boundary is honoured -- `leader_walk` looks on
     * that tick. The device case is a tap that lands MID-step, when the
     * function does not look at all. A test that does not control the phase
     * passes for the wrong reason, which is what the first draft did.
     *
     * So: hold EAST long enough to be mid-step, then tap SOUTH and release
     * inside the same step. The east step must finish -- that is correct grid
     * movement -- and the SOUTH TAP MUST NOT BE LOST. */
    {
        sim_profile_t prof;
        int32_t       before_tap;
        int           t;
        int           row_before;
        int           row_after;

        (void)memset(&prof, 0, sizeof prof);
        /* Land squarely mid-step: one tick creates and takes the step, so two
         * more leave `move_wait` above zero with the path unspent. */
        for (t = 0; t < 3; ++t) { sim_leader_hold(&s, 1, 0); sim_tick(&s, &w, &prof); }
        check(s.pawn[leader].move_wait > 0u,
              "PRECONDITION: the tap lands MID-STEP, not on a boundary");
        before_tap = s.pawn[leader].tile;
        row_before = (int)before_tap / WORLD_W;

        /* The tap: two ticks held, then gone. */
        for (t = 0; t < 2; ++t) { sim_leader_hold(&s, 0, 1); sim_tick(&s, &w, &prof); }
        for (t = 0; t < SIM_MOVE_TICKS * 4; ++t) {
            sim_leader_hold(&s, 0, 0);
            sim_tick(&s, &w, &prof);
        }
        row_after = (int)s.pawn[leader].tile / WORLD_W;
        (void)printf("      mid-step tap SOUTH: row %d -> %d (tile %d -> %d)\n",
                     row_before, row_after, (int)before_tap,
                     (int)s.pawn[leader].tile);
        /* ROW, not tile: the east step in flight legitimately changes the
         * column, and asserting on the tile would conflate the two. */
        check(row_after != row_before,
              "A MID-STEP TAP IS NOT LOST -- his 'the previous directional "
              "input is stored and doesn't get overridden until the second "
              "press'");
    }

    /* THE CASE THE FIRST FIX DID NOT COVER, AND IT IS THE ONE A PLAYER MEETS
     * CONSTANTLY: RELEASING after a sustained hold.
     *
     * `sim_leader_hold` re-latches on EVERY tick a direction is down, so the
     * last tick of a long hold leaves the latch armed. Release, and the next
     * boundary spends it -- ONE EXTRA STEP the player did not ask for, every
     * single time they let go. A tap gains a step; a release gains one too,
     * and only the first was intended. */
    {
        sim_profile_t prof;
        int32_t       at_release;
        int           t;

        (void)memset(&prof, 0, sizeof prof);
        /* Settle: no direction, run the current path out. */
        for (t = 0; t < SIM_MOVE_TICKS * 4; ++t) {
            sim_leader_hold(&s, 0, 0);
            sim_tick(&s, &w, &prof);
        }
        /* A sustained hold WEST, ending on a boundary-agnostic tick. */
        for (t = 0; t < SIM_MOVE_TICKS * 3; ++t) {
            sim_leader_hold(&s, -1, 0);
            sim_tick(&s, &w, &prof);
        }
        at_release = s.pawn[leader].tile;
        /* Let go. Nothing further should happen. */
        for (t = 0; t < SIM_MOVE_TICKS * 4; ++t) {
            sim_leader_hold(&s, 0, 0);
            sim_tick(&s, &w, &prof);
        }
        (void)printf("      released after a sustained hold: tile %d -> %d\n",
                     (int)at_release, (int)s.pawn[leader].tile);
        check(s.pawn[leader].tile == at_release,
              "RELEASING DOES NOT BUY AN EXTRA STEP -- a latch armed by the "
              "hold itself would overshoot every time the player lets go");
    }

    /* ORDERING: A LATCHED DIRECTION MUST NOT OUTRANK ONE UNDER HIS THUMB.
     *
     * A player's report after the latch went in: "I press up. The character goes up.
     * If press right the character will go up first and then right." The
     * reading that fits it is a latched UP being spent at the boundary even
     * though RIGHT is held at that instant -- a queue of one.
     *
     * Latch NORTH by tapping it mid-step, then hold EAST across the boundary.
     * The next step must be EAST. "Last input priority" means the most recent
     * input wins, and a direction held at the moment of the read IS the most
     * recent input. */
    {
        sim_profile_t prof;
        int           t;
        int           row_at_boundary;
        int           col_at_boundary;

        (void)memset(&prof, 0, sizeof prof);
        for (t = 0; t < SIM_MOVE_TICKS * 4; ++t) {
            sim_leader_hold(&s, 0, 0);
            sim_tick(&s, &w, &prof);
        }
        /* Get mid-step going WEST, so there is a step in flight to hide a tap
         * behind -- the same phase control the tap case needs. */
        for (t = 0; t < 3; ++t) { sim_leader_hold(&s, -1, 0); sim_tick(&s, &w, &prof); }
        check(s.pawn[leader].move_wait > 0u,
              "PRECONDITION: mid-step before the tap");
        /* Tap NORTH and let go -- this is what gets latched. */
        sim_leader_hold(&s, 0, -1); sim_tick(&s, &w, &prof);
        sim_leader_hold(&s, 0, 0);  sim_tick(&s, &w, &prof);
        /* Now HOLD EAST across the boundary and beyond. */
        row_at_boundary = (int)s.pawn[leader].tile / WORLD_W;
        col_at_boundary = (int)s.pawn[leader].tile % WORLD_W;
        for (t = 0; t < SIM_MOVE_TICKS * 2; ++t) {
            sim_leader_hold(&s, 1, 0);
            sim_tick(&s, &w, &prof);
        }
        (void)printf("      latched NORTH then held EAST: (col %d,row %d) -> "
                     "(col %d,row %d)\n", col_at_boundary, row_at_boundary,
                     (int)s.pawn[leader].tile % WORLD_W,
                     (int)s.pawn[leader].tile / WORLD_W);
        check(((int)s.pawn[leader].tile / WORLD_W) == row_at_boundary,
              "A HELD DIRECTION OUTRANKS A LATCHED ONE -- no stale north step "
              "before the east he is actually pressing");
    }

    /* THE GAME'S OWN FRAME ORDER, WHICH EVERY TEST ABOVE GETS WRONG.
     *
     * `main.c`'s loop TICKS FIRST and reads input AFTERWARDS: `sim_tick`, then
     * `global_keys`, then `dispatch_mode`. So a tick consumes the direction that
     * was written on the PREVIOUS frame, and a tick landing on a step boundary
     * commits a full step in the OLD direction before the new one is ever
     * stored.
     *
     * The observed symptom: choosing a new direction even after waiting for the
     * character to finish its previous movement takes the previous input,
     * does that, and then goes the new direction. ONE extra tile, FROM A
     * STANDSTILL, with nothing in flight.
     *
     * EVERY OTHER CASE IN THIS FILE CALLS hold-THEN-tick, WHICH IS THE ORDER
     * THE GAME DOES NOT USE. That is why they all pass while the device fails
     * -- the harness modelled the fix rather than the code. A test's
     * conditions were narrower than the defect, and the narrowness was in the
     * harness's shape rather than its coverage. */
    {
        sim_profile_t prof;
        int           t;
        int           r0;
        int           c0;

        (void)memset(&prof, 0, sizeof prof);
        /* Settle completely: no direction, nothing in flight. */
        for (t = 0; t < SIM_MOVE_TICKS * 4; ++t) {
            sim_tick(&s, &w, &prof);
            sim_leader_hold(&s, 0, 0);
        }
        /* Walk NORTH to a standstill, the game's way round. */
        for (t = 0; t < SIM_MOVE_TICKS * 3; ++t) {
            sim_tick(&s, &w, &prof);
            sim_leader_hold(&s, 0, -1);
        }
        for (t = 0; t < SIM_MOVE_TICKS * 4; ++t) {
            sim_tick(&s, &w, &prof);
            sim_leader_hold(&s, 0, 0);
        }
        r0 = (int)s.pawn[leader].tile / WORLD_W;
        c0 = (int)s.pawn[leader].tile % WORLD_W;
        /* Now press EAST and hold it. The FIRST step must be east. */
        for (t = 0; t < SIM_MOVE_TICKS * 2; ++t) {
            sim_tick(&s, &w, &prof);
            sim_leader_hold(&s, 1, 0);
        }
        (void)printf("      game order, standstill then EAST: (col %d,row %d) "
                     "-> (col %d,row %d)\n", c0, r0,
                     (int)s.pawn[leader].tile % WORLD_W,
                     (int)s.pawn[leader].tile / WORLD_W);
        check(((int)s.pawn[leader].tile / WORLD_W) == r0,
              "NO STALE STEP IN THE OLD DIRECTION -- his 'it takes the "
              "previous input, does that, and then goes the direction I "
              "pressed'");
    }

    /* THE ESTABLISHED RULE, AND WE BROKE IT: "when a key is released, it is
     * removed from the queue."
     *
     * A directional buffer in a grid game tracks the most recent button HELD
     * DOWN -- present tense. Ours remembered the most recent direction EVER
     * SEEN, which is a different quantity and the one that can fire from a
     * standstill. A tap that was never read must still be caught, so the rule
     * is: RELEASE CLEARS THE LATCH UNLESS THE LATCH WAS NEVER SPENT.
     *
     * His sequence, in the game's own frame order and with NO long settle --
     * the closest thing to what his thumbs do. */
    {
        sim_profile_t prof;
        int           t;
        int           r0;

        (void)memset(&prof, 0, sizeof prof);
        for (t = 0; t < SIM_MOVE_TICKS * 4; ++t) {
            sim_tick(&s, &w, &prof); sim_leader_hold(&s, 0, 0);
        }
        /* Hold NORTH long enough that it is unquestionably SPENT. */
        for (t = 0; t < SIM_MOVE_TICKS * 2; ++t) {
            sim_tick(&s, &w, &prof); sim_leader_hold(&s, 0, -1);
        }
        /* Release for a single frame -- not a settle -- then press EAST. */
        sim_tick(&s, &w, &prof); sim_leader_hold(&s, 0, 0);
        r0 = (int)s.pawn[leader].tile / WORLD_W;
        for (t = 0; t < SIM_MOVE_TICKS * 2; ++t) {
            sim_tick(&s, &w, &prof); sim_leader_hold(&s, 1, 0);
        }
        (void)printf("      release then EAST (no settle): row %d -> %d\n",
                     r0, (int)s.pawn[leader].tile / WORLD_W);
        check(((int)s.pawn[leader].tile / WORLD_W) == r0,
              "A SPENT DIRECTION LEAVES THE BUFFER ON RELEASE -- no extra "
              "north step after letting go");
    }

    frame_accurate(&s, &w, leader);

    /* The sweep runs LAST because it walks him a long way
     * and repositions nothing; every case above wants his own start. */
    resolution_rules(&s);
    blocked_corner(&s, &w, leader);
    lift_then_press(&s, &w, leader, 2);
    lift_then_press(&s, &w, leader, 9);
    tap_still_buys_a_step(&s, &w, leader);
    speed_is_game_time(&s, &w, leader);
    no_diagonal_sweep(&s, &w, leader);
    no_walking_into_fire(&s, &w, leader);
    bell_does_not_hold_the_leader();

    if (fails != 0) { (void)printf("  test_leader_input: %d failed\n", fails); return 1; }
    (void)printf("  test_leader_input: OK\n");
    return 0;
}
