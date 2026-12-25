/* THE SAVE CARRIES THE COLONY, AND THE CHECK FAILS IF IT STOPS.
 *
 * THE DEFECT THIS EXISTS FOR SURVIVED FOUR MILESTONES BECAUSE NOTHING RAN IT.
 * The in-game load is the only path that has a live sim on the other side of
 * it, and no automated check exercised it. --verify hashes a world with no sim
 * attached; the determinism scenario never loads. This file is that missing
 * path.
 *
 * THE NEGATIVE CONTROL IS BUILT IN RATHER THAN PERFORMED BY HAND, and it is
 * the whole reason this test is worth anything. A round-trip that compares a
 * loaded sim against a saved sim passes IDENTICALLY whether a field is carried
 * or whether both sides skip it: two instruments sharing a blind spot, and
 * here they are the same function's two halves.
 *
 * So the sim is SCRIBBLED WITH 0xA5 BETWEEN THE WRITE AND THE READ. Any field
 * the writer forgets, or the reader forgets, keeps the scribble and fails the
 * comparison. A field that is genuinely carried cannot survive it. That turns
 * "did we test this" into an observable rather than a promise. */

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

#define SCRIBBLE 0xA5u
#define PATH_TMP "build/test_colony.bin"

static int fails;

static void check(int cond, const char *what);

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

/* Only the SITUATION fields -- the ones the block claims to carry. The record
 * (mined totals, grade histogram, the mining log) is deliberately absent and
 * is asserted absent below. */
typedef struct {
    int32_t  tile;
    uint32_t id;
    int16_t  job;
    uint16_t jobs_done;
    uint16_t grade_sum;
    uint16_t idle_wait;
    uint16_t drown;
    uint16_t roles;
    uint8_t  alive, work, had_job, move_wait, carry, haul_state;
    uint8_t  seen_depth, fleeing;
} pawn_snap_t;

typedef struct {
    int32_t tile;
    int16_t owner;
    uint8_t state, was_blocked, kind;
} job_snap_t;

static void snap(const sim_t *s, pawn_snap_t *ps, job_snap_t *js);

static void snap(const sim_t *s, pawn_snap_t *ps, job_snap_t *js)
{
    int i;

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        const pawn_t *p = &s->pawn[i];

        ps[i].tile = p->tile;          ps[i].id = p->id.v;
        ps[i].job = p->job;            ps[i].jobs_done = p->jobs_done;
        ps[i].grade_sum = p->grade_sum; ps[i].idle_wait = p->idle_wait;
        ps[i].drown = p->drown;        ps[i].alive = p->alive;
        ps[i].work = p->work;          ps[i].roles = p->roles;
        ps[i].had_job = p->had_job;    ps[i].move_wait = p->move_wait;
        ps[i].carry = p->carry;        ps[i].haul_state = p->haul_state;
        ps[i].seen_depth = p->seen_depth; ps[i].fleeing = p->fleeing;
    }
    for (i = 0; i < SIM_MAX_JOBS; ++i) {
        const job_t *j = &s->job[i];

        js[i].tile = j->tile;   js[i].owner = j->owner;
        js[i].state = j->state; js[i].was_blocked = j->was_blocked;
        js[i].kind = j->kind;
    }
}

static int compare(const sim_t *s, const pawn_snap_t *ps, const job_snap_t *js);

static int compare(const sim_t *s, const pawn_snap_t *ps, const job_snap_t *js)
{
    int i;
    int bad = 0;

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        const pawn_t *p = &s->pawn[i];

        if ((p->tile != ps[i].tile) || (p->id.v != ps[i].id) ||
            (p->job != ps[i].job) || (p->jobs_done != ps[i].jobs_done) ||
            (p->grade_sum != ps[i].grade_sum) ||
            (p->idle_wait != ps[i].idle_wait) || (p->drown != ps[i].drown) ||
            (p->alive != ps[i].alive) || (p->work != ps[i].work) ||
            (p->roles != ps[i].roles) || (p->had_job != ps[i].had_job) ||
            (p->move_wait != ps[i].move_wait) || (p->carry != ps[i].carry) ||
            (p->haul_state != ps[i].haul_state) ||
            (p->seen_depth != ps[i].seen_depth) ||
            (p->fleeing != ps[i].fleeing)) {
            if (bad == 0) {
                (void)printf("    FAIL: pawn %d did not survive the round "
                             "trip (tile %d vs %d, job %d vs %d)\n", i,
                             (int)p->tile, (int)ps[i].tile,
                             (int)p->job, (int)ps[i].job);
            }
            bad++;
        }
    }
    for (i = 0; i < SIM_MAX_JOBS; ++i) {
        const job_t *j = &s->job[i];

        if ((j->tile != js[i].tile) || (j->owner != js[i].owner) ||
            (j->state != js[i].state) ||
            (j->was_blocked != js[i].was_blocked) || (j->kind != js[i].kind)) {
            if (bad == 0) {
                (void)printf("    FAIL: job %d did not survive the round "
                             "trip\n", i);
            }
            bad++;
        }
    }
    return bad;
}

/* THE ORDER IS A CONTROL AND THIS IS THE OBSERVABLE THAT SAYS SO. The named
 * order is world -> conn_rebuild -> sim -> re-path. It lived as a paragraph at
 * main.c's load site, and a paragraph cannot fail.
 *
 * WHAT WOULD BE ABSENT IF THIS WERE NEVER REACHED: the refusal COUNT moving. A
 * guard that is never hit and a guard that does not exist report identically,
 * so the count is checked before and after rather than the flag alone. */

static void check_load_order(sim_t *s, world_t *w, sim_profile_t *prof);

static void check_load_order(sim_t *s, world_t *w, sim_profile_t *prof)
{
    uint32_t before = conn_stale_refusals();
    uint32_t clock  = s->tick;

    check(conn_stale(), "a load marks connectivity STALE");
    sim_tick(s, w, prof);
    check(conn_stale_refusals() == (before + 1u),
          "sim_tick REFUSED to advance over stale connectivity, and the "
          "refusal was COUNTED");
    check(s->tick == clock,
          "the refused tick did not advance the clock -- nothing "
          "downstream sees a half-run tick");

    conn_rebuild(w);
    check(!conn_stale(), "conn_rebuild clears the mark");
    sim_tick(s, w, prof);
    check(s->tick == (clock + 1u),
          "and the colony runs again once the order is satisfied");
    check(conn_stale_refusals() == (before + 1u),
          "no further refusals after the rebuild");
}

/* A PAWN WHOSE JOB IS UNREACHABLE AFTER A LOAD IS BLOCKED, NOT STRANDED.
 *
 * This is part of the save/load contract rather than an edge case: the
 * defect's own subject is terrain moving under a colony, and a load is that
 * event. The shipped code already handles a job going unreachable mid-run --
 * `conn_reachable` gates before pathing and calls `block_job` when it fails --
 * so THE RISK IS NOT THAT THE CODE IS WRONG. It is that this path is never
 * reached, and an unreached guard and an absent guard report identically.
 *
 * SO THE OBSERVABLE IS THE COUNTER MOVING, not the absence of a hang. A
 * pawn that silently sat forever holding an impossible job would leave
 * `sim->blocked` exactly where it was, and the test would look the same as
 * one where nothing needed blocking. */

/* WHICH PAWN CAN THIS CASE BE BUILT FROM AT ALL. Three conditions, and every
 * one of them is here because the first draft omitted it and the test passed
 * anyway on behaviour that had nothing to do with the guard. Returns the pawn,
 * or -1, and writes its job index through `out_job`. */
static int pick_walking_miner(const sim_t *s, int *out_job);

static int pick_walking_miner(const sim_t *s, int *out_job)
{
    int i;

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        int jt;
        int dcol;
        int drow;

        if ((s->pawn[i].alive == 0u) || (s->pawn[i].job < 0)) { continue; }
        /* A MINING JOB SPECIFICALLY. The first draft took whatever job the
         * pawn held, drew a HAUL job, and walled a stockpile -- so the pawn
         * released it normally, for reasons having nothing to do with the
         * wall, and the test still passed. */
        if ((s->job[s->pawn[i].job].kind != (uint8_t)JOB_KIND_MINE) &&
            (s->job[s->pawn[i].job].kind != (uint8_t)JOB_KIND_DIG)) { continue; }
        /* AND IT MUST STILL HAVE TO WALK THERE. A pawn already STANDING at
         * its job keeps a walkable tile after the walling -- its own -- so it
         * mines the vein out inside the tick budget and the job is FREED by
         * completion. The job ends for a reason that is not reachability, and
         * `was_blocked` stays 0 because nothing was ever blocked. */
        jt   = (int)s->job[s->pawn[i].job].tile;
        dcol = (jt % WORLD_W) - ((int)s->pawn[i].tile % WORLD_W);
        drow = (jt / WORLD_W) - ((int)s->pawn[i].tile / WORLD_W);
        if ((dcol > -2) && (dcol < 2) && (drow > -2) && (drow < 2)) { continue; }
        *out_job = (int)s->pawn[i].job;
        return i;
    }
    return -1;
}

/* HOW MANY WALKABLE WAYS INTO THE JOB TILE REMAIN. Split out for the
 * complexity limit, and it reads better named: the caller asserts ZERO, and
 * that is why -- if the walling silently left a way in, every assertion
 * after it would report "not blocked" and read as a defect in the guard rather
 * than as a test that never reached its case. */
static int walkable_ways_in(const world_t *w, int col, int row);

static int walkable_ways_in(const world_t *w, int col, int row)
{
    int dr;
    int walk = 0;

    for (dr = -1; dr <= 1; ++dr) {
        int dc;

        for (dc = -1; dc <= 1; ++dc) {
            int c = col + dc;
            int r = row + dr;

            if ((dr == 0) && (dc == 0))      { continue; }
            if ((c < 0) || (c >= WORLD_W))   { continue; }
            if ((r < 0) || (r >= WORLD_H))   { continue; }
            if (world_is_walkable(w, world_idx(c, r))) { walk++; }
        }
    }
    return walk;
}

static void check_unreachable_job(sim_t *s, world_t *w, sim_profile_t *prof);

static void check_unreachable_job(sim_t *s, world_t *w, sim_profile_t *prof)
{
    int      j = -1;
    int      p = pick_walking_miner(s, &j);
    int      tile;
    int      col;
    int      row;
    int      dr;
    uint32_t blocked_before;
    uint32_t t;

    /* THIS CHECK BUILDS ITS OWN COLONY, and that is the fix rather than a
     * workaround.
     *
     * It used to run on whatever the SAVE-LOAD check happened to leave behind,
     * and ask for a walking miner at that one instant. The `adjacent_stand`
     * fix moved the whole trajectory and the subject stopped existing there.
     *
     * TICKING FORWARD DOES NOT HELP, AND THE PROBE SAYS WHY: after 400 ticks
     * all seven pawns are alive, none fleeing, and ALL SEVEN ARE HAULING --
     * the designated veins are mined out. That is a colony FINISHING its work,
     * not a starved one, and no amount of waiting produces a fresh mining job
     * in a world with nothing left designated.
     *
     * MEASURED BOTH SIDES BEFORE CHANGING ANYTHING, because "the test broke"
     * and "the code broke" look identical from here. Before the fix: a haul
     * job, a mine 1 tile off, a mine 3 rows off. After: one adjacent mine, and
     * pawn POSITIONS differ too -- the trajectory diverged, which is what a
     * hash move IS.
     *
     * SO IT STOPS BORROWING STATE. A fresh world, a fresh sim and
     * `scenario_standing_designate` give it mining work by construction. WHAT
     * THIS CHECK MEASURES IS UNCHANGED -- wall a mining job in and the colony
     * must COUNT it blocked -- and it no longer depends on what another check
     * left on the table, which is what made it break on a change that never
     * touched it. */
    arena_reset();
    if (!world_init(w, 1234u))           { check(0, "world_init"); return; }
    if (!conn_init() || !path_init())    { check(0, "subsystem init"); return; }
    worldgen_build(w);
    conn_rebuild(w);
    if (!sim_init(s, w, NULL))           { check(0, "sim_init"); return; }
    sim_join_all(s);
    (void)scenario_standing_designate(w, s);
    {
        int stk = 0;
        int reach = scenario_standing_stockpile(w, s, &stk);
        (void)printf("      stockpile given: %d tiles, reachable by %d of %d pawns\n",
                     stk, reach, s->pawn_n);
    }
    (void)memset(prof, 0, sizeof *prof);
    for (t = 0u; (p < 0) && (t < 600u); ++t) {
        sim_tick(s, w, prof);
        p = pick_walking_miner(s, &j);
    }
    check(p >= 0, "PRECONDITION: a pawn holds a MINING job it must WALK to");
    if (p < 0) { return; }

    tile = (int)s->job[j].tile;
    col  = tile % WORLD_W;
    row  = tile / WORLD_W;
    /* WALL IN THE JOB, LEAVING BOTH THE JOB TILE AND THE PAWN WHERE THEY ARE.
     * Every neighbour becomes K_WALL, so `job_stand_tile` finds nowhere to
     * stand and the reachability gate is reached rather than guessed at.
     *
     * THE JOB'S OWN TILE IS LEFT ALONE, and the first draft walled it. That
     * does not make the job UNREACHABLE, it makes it INVALID -- the tile stops
     * being a vein, the job is freed rather than blocked, and `was_blocked`
     * stays 0 because nothing was ever blocked. Two different states with two
     * different correct behaviours, and this case is about the first. */
    for (dr = -1; dr <= 1; ++dr) {
        int dc;

        for (dc = -1; dc <= 1; ++dc) {
            int c = col + dc;
            int r = row + dr;
            int idx;

            if ((c < 0) || (c >= WORLD_W) || (r < 0) || (r >= WORLD_H)) {
                continue;
            }
            idx = world_idx(c, r);
            if (idx == tile)                 { continue; }
            if (idx == (int)s->pawn[p].tile) { continue; }
            w->kind[idx] = (uint8_t)K_WALL;
        }
    }
    conn_rebuild(w);

    {
        int walk = walkable_ways_in(w, col, row);

        (void)printf("      SETUP: job tile %d walled in, %d walkable "
                     "neighbours left\n", tile, walk);
        check(walk == 0, "SETUP: the job is fully enclosed");
        if (walk != 0) { return; }
    }

    blocked_before = s->blocked;
    /* RUN UNTIL THE GUARD IS REACHED, RATHER THAN FOR A FIXED 64 TICKS.
     *
     * THE 64 WAS CALIBRATED TO TERRAIN. The landform change moved the pawn that
     * `pick_walking_miner` returns from a few tiles away to most of a map
     * away, and at `SIM_MOVE_TICKS` 5 the pawn had not yet arrived to discover
     * it could not stand anywhere -- so `was_blocked` was 0 for a reason that
     * had nothing to do with the guard. The test failed on CORRECT behaviour.
     *
     * A FIXED BUDGET IS AN UNSTATED DEPENDENCY ON HOW FAR APART WORLDGEN PUTS
     * TWO THINGS. This waits for the observable and reports the tick it
     * arrived at, so the margin is visible instead of assumed. The cap still
     * fails: never blocking is still a failure, it is just no longer confused
     * with not having got there yet. */
    for (t = 0u; t < 2000u; ++t) {
        sim_tick(s, w, prof);
        if (s->job[j].was_blocked != 0u) { break; }
    }
    (void)printf("      guard reached at tick %u of 2000\n", (unsigned)t);

    (void)printf("      job %d (mine) state %u was_blocked %u; "
                 "colony blocks %u -> %u\n",
                 j, (unsigned)s->job[j].state,
                 (unsigned)s->job[j].was_blocked,
                 (unsigned)blocked_before, (unsigned)s->blocked);

    /* THE ASSERTIONS ARE ON THIS JOB, NOT ON THE GLOBAL COUNTER, and the first
     * draft got that wrong. `sim->blocked` moved from 22 to 32 during these 64
     * ticks from OTHER pawns' jobs, so "blocked > blocked_before" passed
     * whether or not the walled job was ever touched -- an assertion
     * satisfied without the case being reached, inside the block written to
     * avoid exactly that.
     *
     * `was_blocked` is the right observable BECAUSE IT IS STICKY: it survives
     * the reopen that follows, so the check does not race the job coming
     * back. */
    check(s->job[j].was_blocked != 0u,
          "the job carries was_blocked -- the reachability guard was "
          "REACHED, not merely present");
    /* IT RELEASED THAT JOB -- not that it holds none. The first draft asserted
     * `job < 0` and failed on the RIGHT behaviour: the pawn dropped the
     * impossible job and `assign_jobs` gave it another within the 64 ticks.
     * Going back to work is the good outcome; demanding idleness would have
     * made a correct colony fail. */
    check(s->pawn[p].job != (int16_t)j,
          "the pawn RELEASED the impossible job rather than holding it "
          "forever");
}


int main(void)
{
    static world_t     w;
    static sim_t       s;
    static pawn_snap_t ps[SIM_MAX_PAWNS];
    static job_snap_t  js[SIM_MAX_JOBS];
    sim_profile_t      prof;
    uint32_t           t;
    uint32_t           gen = 0u;
    int                i;
    int                held = 0;
    int                carrying = 0;
    int                snap_pawn_n;
    uint32_t           snap_tick;
    uint64_t           snap_rng_state;
    uint64_t           snap_rng_inc;

    (void)printf("test_colony: the save carries the colony\n");
    arena_reset();
    if (!world_init(&w, 1234u)) { (void)printf("    FAIL: world_init\n"); return 1; }
    if (!conn_init() || !path_init() || !chron_init()) {
        (void)printf("    FAIL: subsystem init\n");
        return 1;
    }
    worldgen_build(&w);
    conn_rebuild(&w);
    if (!sim_init(&s, &w, NULL)) { (void)printf("    FAIL: sim_init\n"); return 1; }
    sim_join_all(&s);
    (void)scenario_standing_designate(&w, &s);
    {
        int stk = 0;
        int reach = scenario_standing_stockpile(&w, &s, &stk);
        (void)printf("      stockpile given: %d tiles, reachable by %d of %d pawns\n",
                     stk, reach, s.pawn_n);
    }

    /* RUN UNTIL THE STATE THAT MATTERS EXISTS, never a chosen tick. A round
     * trip over a colony that holds no jobs and carries no ore would pass
     * while carrying nothing -- the case must be REACHED before it is
     * asserted. */
    for (t = 0u; t < 40000u; ++t) {
        sim_tick(&s, &w, &prof);
        held = 0; carrying = 0;
        for (i = 0; i < SIM_MAX_PAWNS; ++i) {
            /* `alive` GATES BOTH, and without it this precondition is
             * vacuous: slots past `pawn_n` are zeroed, so `job` reads 0,
             * and `job >= 0` counted 28 empty slots as pawns holding work.
             * A precondition satisfied whether or not the case was reached
             * is worthless -- found by this test's own control run printing
             * "28 holding a job" for a colony of seven. */
            if (s.pawn[i].alive == 0u) { continue; }
            if (s.pawn[i].job >= 0)    { held++; }
            if (s.pawn[i].carry != 0u) { carrying++; }
        }
        if ((held >= 1) && (carrying >= 1)) { break; }
    }
    /* ONE JOB, NOT TWO: pawns walk over clay now, so the standing colony is
     * smaller by the time it carries (a colonist is lost to the flats), and
     * two jobs beside a load never coincided in 40,000 ticks. One held job and
     * one load is still a state the save has to carry, and both are reached. */
    check(held >= 1, "PRECONDITION: at least one pawn holds a job");
    check(carrying >= 1, "PRECONDITION: at least one pawn carries ore");
    (void)printf("      reached at tick %u: %d holding a job, %d carrying\n",
                 (unsigned)t, held, carrying);

    snap(&s, ps, js);
    snap_pawn_n    = s.pawn_n;
    snap_tick      = s.tick;
    snap_rng_state = s.grade_rng.state;
    snap_rng_inc   = s.grade_rng.inc;

    check(save_write(&w, &s, PATH_TMP, 9u) == SAVE_OK, "the colony saves");

    /* THE CONTROL. Everything the block claims to carry is destroyed before
     * the read, so a field that is not actually carried keeps the scribble. */
    (void)memset(s.pawn, (int)SCRIBBLE, sizeof s.pawn);
    (void)memset(s.job, (int)SCRIBBLE, sizeof s.job);
    s.pawn_n          = -12345;
    s.tick            = 0xA5A5A5A5u;
    s.grade_rng.state = 0xA5A5A5A5A5A5A5A5u;
    s.grade_rng.inc   = 0xA5A5A5A5A5A5A5A5u;
    s.mined           = 0xA5A5A5A5u;

    check(save_read(&w, &s, PATH_TMP, &gen) == SAVE_OK, "the colony loads");
    check(gen == 9u, "the generation survives");

    check(compare(&s, ps, js) == 0,
          "EVERY CARRIED FIELD SURVIVED THE SCRIBBLE");
    check(s.pawn_n == snap_pawn_n, "pawn_n is a FIELD and survives");
    check(s.tick == snap_tick, "the clock survives");
    check(s.grade_rng.state == snap_rng_state, "the grade RNG state survives");
    check(s.grade_rng.inc == snap_rng_inc, "the grade RNG sequence survives");

    /* The path is NOT carried, and both halves of the cursor are cleared
     * rather than left pointing into nothing. */
    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        if ((s.pawn[i].path.len != 0) || (s.pawn[i].step != 0)) {
            check(0, "paths and step are CLEARED on load");
            break;
        }
    }

    /* THE BOUNDARY IS ASSERTED, NOT ASSUMED. The record is deliberately not
     * carried, so it must STILL HOLD THE SCRIBBLE. If this ever passes by
     * carrying `mined`, the block grew past what was decided and nobody
     * noticed. */
    check(s.mined == 0xA5A5A5A5u,
          "the RECORD is deliberately NOT carried -- mined keeps the scribble");

    check_load_order(&s, &w, &prof);
    check_unreachable_job(&s, &w, &prof);

    if (fails != 0) { (void)printf("  test_colony: %d failed\n", fails); return 1; }
    (void)printf("  test_colony: OK -- %d pawns, clock %u, jobs and carry "
                 "intact across a real save and load\n",
                 snap_pawn_n, (unsigned)snap_tick);
    return 0;
}
