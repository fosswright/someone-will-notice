/* PLAYER-DRIVEN MOVEMENT GOES THROUGH THE SAME PATH AS AI MOVEMENT.
 *
 * THE OBSERVATION IS NOT "the leader moved". A leader that moves is what the
 * cheap wrong implementation produces too -- write `pawn->tile` from the input
 * handler and he moves beautifully, at one tile per tick, over deep water,
 * forever. `main.c` already moves a CURSOR that way, which is the nearest
 * pattern to copy and the reason this is a criterion rather than an assumption.
 *
 * THE OBSERVABLE IS THE COST OF A STEP: five ticks on dry ground and fifteen in
 * standing water, which are SIM_MOVE_TICKS and SIM_MOVE_TICKS *
 * SIM_WATER_MOVE_MULT. Those numbers are not this test's to choose -- it reads
 * them from the headers, so a change to the constants moves the expectation
 * with the behaviour instead of leaving a stale literal that fails for the
 * wrong reason.
 *
 * WHAT WOULD BE ABSENT IF THE CASE WERE NEVER REACHED: the tick counts
 * themselves. "He arrived" fills in identically whether the movement clock ran
 * or was bypassed, so arrival is never the assertion -- the COST is. And the
 * water half asserts its own precondition: if the tile ahead is not standing
 * water when the measurement starts, the run is reported FAILED rather than
 * passed on a dry number that happens to look right. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "scenario.h"
#include "sim.h"
#include "world.h"
#include "worldgen.h"

#define TEST_CHRON_PATH "build/host/test_leader.chron"
#define STEP_CAP 400   /* generous; a step costs 15 ticks at the worst */

/* sim_tick dereferences its profile unconditionally, so this is a real struct
 * rather than NULL. Nothing here reads it -- it exists to be written into. */
static sim_profile_t g_prof;

static int fail(const char *what)
{
    (void)printf("    FAIL: %s\n", what);
    return 1;
}

/* Ticks the simulation until the leader's tile changes, and returns the number
 * of ticks that took. Returns -1 if he never moved inside the cap -- which is a
 * FAILED RUN and not a large number. */
static int ticks_per_step(sim_t *sim, world_t *world)
{
    int32_t from = sim->pawn[sim->leader].tile;
    int     t;

    for (t = 1; t <= STEP_CAP; ++t) {
        sim_tick(sim, world, &g_prof);
        if (sim->pawn[sim->leader].tile != from) { return t; }
    }
    return -1;
}

/* A walkable neighbour of `tile` whose water depth is exactly `want`, or -1.
 * Cardinal only, because that is the whole of what sim_leader_hold can ask
 * for. */
static int neighbour_at_depth(const world_t *world, int32_t tile, uint8_t want)
{
    static const int DC[4] = { 1, -1, 0, 0 };
    static const int DR[4] = { 0, 0, 1, -1 };
    int col = (int)tile % WORLD_W;
    int row = (int)tile / WORLD_W;
    int i;

    for (i = 0; i < 4; ++i) {
        int nc = col + DC[i];
        int nr = row + DR[i];
        int idx;

        if ((nc < 0) || (nc >= WORLD_W) || (nr < 0) || (nr >= WORLD_H)) {
            continue;
        }
        idx = world_idx(nc, nr);
        if (!world_is_walkable(world, idx))                { continue; }
        if (world_water_depth(world, idx) != want)         { continue; }
        return idx;
    }
    return -1;
}

/* THE CASE IS CONSTRUCTED, NOT WAITED FOR.
 *
 * IT TICKED UNTIL A PAWN HAPPENED TO STAND BESIDE STANDING WATER, and that
 * worked because the camp and the water were incidentally close: at a fixed
 * sixteen bands the tide reached band 8 of 16 -- 43% of the vertical -- and
 * `TW_SPAWN_BAND` put the camp just above it. THE TWO WERE NEIGHBOURS BY
 * ARITHMETIC ACCIDENT.
 *
 * WITH A PER-SITE BAND COUNT THE TIDE REACHES 8 OF 105 -- 8% -- so the wet
 * ground is a thin coastal strip and the camp is placed with no relation to it.
 * The scan ran its whole cap and reported FAILED RUN, correctly: the scenario
 * could no longer produce its own precondition.
 *
 * SO IT TICKS THE TIDE FIRST AND THEN PLACES A PAWN AT THE FRONTIER THE TIDE
 * ACTUALLY MADE. Nothing is faked -- the water is the real tide's, the tile is
 * one the real flood reached, and the pawn is moved BEFORE the sim runs so no
 * movement clock is mid-step. Same repair as the bell arena's water supply:
 * AUTHOR the condition the scenario needs instead of inheriting it from where
 * the world happens to put things.
 *
 * AND IT LEAVES THE CAMP QUESTION ALONE. Whether the colony should START on
 * high ground is a design question, and a test is not the place to answer
 * it. */
static int find_wet_frontier(sim_t *sim, world_t *world, int cap)
{
    int t;
    int i;

    for (t = 0; t < cap; ++t) {
        int p;

        for (p = 0; p < sim->pawn_n; ++p) {
            int wet;

            if (sim->pawn[p].alive == 0u) { continue; }
            wet = neighbour_at_depth(world, sim->pawn[p].tile, 1u);
            if (wet >= 0) {
                sim_set_leader(sim, p);
                return wet;
            }
        }
        /* A dry standable tile with a standing-water neighbour, anywhere the
         * tide has actually reached. First in index order, so it is
         * deterministic. */
        for (i = 0; i < WORLD_CELLS; ++i) {
            int wet;

            if (!world_is_walkable(world, i))      { continue; }
            if (world_water_depth(world, i) != 0u) { continue; }
            wet = neighbour_at_depth(world, (int32_t)i, 1u);
            if (wet < 0)                           { continue; }
            (void)printf("      the tide made a frontier at tile %d; pawn 0 "
                         "placed there (tick %d)\n", i, t);
            sim->pawn[0].tile      = (int32_t)i;
            sim->pawn[0].prev_tile = (int32_t)i;
            sim->pawn[0].path.len  = 0;
            sim->pawn[0].step      = 0;
            sim->pawn[0].move_wait = 0u;
            sim_set_leader(sim, 0);
            return wet;
        }
        sim_tick(sim, world, &g_prof);
    }
    return -1;
}

/* Holds toward `target`, measures the step, and REPORTS WHETHER HE LANDED ON IT.
 *
 * The landing check is not belt-and-braces -- it is the whole reason this
 * function exists. sim_leader_hold takes a DIRECTION, and clamp_dir turns any
 * delta into one of nine. So a target that is no longer adjacent still yields a
 * legal step, to a DIFFERENT tile, and the measurement comes back a confident
 * number for a case that was never reached. That is exactly what the first
 * draft of this test did -- it measured a dry tile and reported it against the
 * water expectation.
 *
 * IT USED TO FAIL THE RUN HERE AND THAT WAS TOO EARLY.
 * Landing elsewhere has two causes and only one of them is a defect: the
 * movement clock could be wrong, OR THE WORLD COULD HAVE MOVED UNDER THE
 * MEASUREMENT -- the water instinct takes the leader when the tide crosses his
 * own tile, and it walks him out of the order he was given. The second is not
 * a failure of anything this file measures, so it is now REPORTED to the
 * caller and retried rather than declared.
 *
 * Returns the tick cost, `STEP_DISRUPTED` if he went somewhere else, or -1 if
 * he never moved inside the cap. */
#define STEP_DISRUPTED (-2)

static int step_to(sim_t *sim, world_t *world, int target)
{
    int32_t from = sim->pawn[sim->leader].tile;
    int     got;

    sim_leader_hold(sim, (target % WORLD_W) - ((int)from % WORLD_W),
                    (target / WORLD_W) - ((int)from / WORLD_W));
    got = ticks_per_step(sim, world);
    if ((int)sim->pawn[sim->leader].tile != target) { return STEP_DISRUPTED; }
    return got;
}

/* THE TAX IS CHARGED FOR OCCUPYING WATER, NOT FOR ENTERING IT -- and getting
 * that backwards is what the first version of this test did.
 *
 * `advance_along_path` moves the moment `move_wait` reaches zero and THEN sets
 * `move_wait` from the depth of the tile it has just entered. So the wait is
 * served while STANDING on that tile, and the cost of a step is decided by the
 * ground under the pawn when the step BEGINS, not by the ground it is heading
 * for. Measured naively -- ticks until the tile changes -- the two numbers come
 * out swapped by one step: stepping INTO water bills at the dry rate and the
 * step OUT of it bills at the water rate.
 *
 * Both readings produce 15 ticks per tile for a pawn crossing a stretch of
 * water, so the aggregate the design cares about is unaffected. It is the
 * per-step attribution that differs, and a test measuring one while claiming
 * the other is a wrong instrument that passes. */

/* ONE ATTEMPT. Returns 1 if the pair of steps was measured, 0 if the tide moved
 * under it, and -1 if the movement clock itself is wrong. */
static int wade_once(sim_t *sim, world_t *world)
{
    int wet;
    int dry;
    int got;

    /* WAIT FOR THE OBSERVABLE, RATHER THAN READING SPAWN.
     *
     * This read the leader's spawn tile directly and failed as FAILED RUN once
     * the landform put spawn somewhere that is not beside standing water at
     * tick 0. THE PRECONDITION WAS AN UNSTATED DEPENDENCY ON WORLDGEN: what is
     * measured is the wading tax, and nothing about it concerns where the
     * colony starts.
     *
     * THE WATERLINE IS PART OF THE PRECONDITION TOO.
     * "Dry beside standing water" was never enough. The water instinct fires on
     * water RISING at a pawn's own feet, so a frontier the tide is in the act
     * of crossing gives a leader who is taken by instinct three ticks into a
     * measured step. That is what the seven-metre tide exposed: at thirteen
     * height units per band the water arrived slowly enough that the shoreline
     * held still for the fifteen ticks this needs, and at five it does not.
     * THE OLD PRECONDITION WAS BEING HELD UP BY THE BAND SIZE.
     *
     * So it waits for a frontier the water is NOT CURRENTLY CLIMBING. Nothing
     * is frozen and no rule is suspended -- the ebb is the shipped tide's own,
     * and instinct stays armed throughout; the scenario simply stops being
     * asked at the one moment it cannot answer.
     *
     * THE TICK COMES FIRST, AND THE FIRST DRAFT HAD IT THE OTHER WAY. It
     * seeded `was` from the CURRENT waterline and tested before ticking, so on
     * the opening iteration `waterline <= was` compared a value with itself and
     * was true of a tick nobody had watched. THE GUARD PASSED WITHOUT AN
     * OBSERVATION. A comparison across time needs two samples and the loop must
     * have taken both. */
    {
        uint8_t  was = world->tide.waterline;
        unsigned t;
        int      ready = 0;

        for (t = 0u; t < 3000u; ++t) {
            int lt;

            sim_tick(sim, world, &g_prof);
            lt = (int)sim->pawn[sim->leader].tile;
            if ((world->tide.waterline <= was)
                && (sim->pawn[sim->leader].fleeing == 0u)
                && (world_water_depth(world, lt) == 0u)
                && (neighbour_at_depth(world, (int32_t)lt, 1u) >= 0)) {
                ready = 1;
                break;
            }
            was = world->tide.waterline;
        }
        if (ready == 0) { return 0; }
        (void)printf("      leader stands dry beside water at tick %u, "
                     "waterline %u and not climbing\n",
                     t, (unsigned)world->tide.waterline);
    }

    wet = neighbour_at_depth(world, sim->pawn[sim->leader].tile, 1u);
    if (wet < 0) { return 0; }

    /* THE FIRST STEP FROM REST BILLS 1 TICK AND IS NOT THE QUANTITY THIS TEST
     * NAMES. `advance_along_path` PAYS FIRST AND CHARGES AFTER:
     *
     *     if (move_wait > 0) { move_wait--; return; }
     *     ...
     *     move_wait = (depth ? COST_WET : COST_DRY) - 1;
     *     tile = next;
     *
     * so the step lands on the tick where `move_wait` is already zero, and the
     * cost is then stored as COST-1. THE INTERVAL BETWEEN CONSECUTIVE STEPS IS
     * COST; a step measured from a resting pawn is 1.
     *
     * THIS COST ME THREE WRONG REPAIRS AND THEY ARE WORTH RECORDING, because
     * each looked like a setup fix and all three were the same mistake: I
     * hand-placed the leader with `move_wait` 0 and billed 1; pre-set
     * `move_wait` to SIM_MOVE_TICKS and billed 6; let the tide bring the case
     * and, with the pawn at rest, billed 1 again. AT THAT POINT I WAS TUNING A
     * CLOCK UNTIL A NUMBER APPEARED rather than asking what the number meant.
     *
     * SO THE ENTRY STEP IS TAKEN AND DISCARDED. It is not thrown away for
     * convenience: it is what puts the leader in water with a full wading wait
     * charged, which is the state the criterion is about. */
    got = step_to(sim, world, wet);
    if (got == STEP_DISRUPTED) { return 0; }
    if (got < 0) { return 0; }
    (void)printf("      dry -> wet, priming: %d ticks (PRIMING STEP, not "
                 "asserted)\n", got);

    if (world_water_depth(world, (int)sim->pawn[sim->leader].tile) != 1u) {
        return 0;
    }
    dry = neighbour_at_depth(world, sim->pawn[sim->leader].tile, 0u);
    if (dry < 0) { return 0; }

    /* THE MEASUREMENT THE CRITERION IS ABOUT. The wait now being served was
     * charged from the depth of the tile the leader ENTERED, so this interval
     * -- entering water to leaving it -- is the wading rate.
     *
     * THE COST IS THE ONLY THING THAT CAN FAIL THE RUN FROM HERE. Everything
     * above returns 0 and is retried, because everything above is a question
     * about whether the case was set up; this is the answer. */
    got = step_to(sim, world, dry);
    if (got == STEP_DISRUPTED) { return 0; }
    if (got < 0) { return 0; }
    (void)printf("      wading interval: %d ticks (expected %d)\n",
                 got, SIM_MOVE_TICKS * (int)SIM_WATER_MOVE_MULT);
    if (got != (SIM_MOVE_TICKS * (int)SIM_WATER_MOVE_MULT)) {
        (void)fail("the step did not cost what the movement clock charges "
                   "-- the player is not on the same path as the colony");
        return -1;
    }
    return 1;
}

/* A DRY-INTERVAL COMPARISON IS NOT ASSERTED HERE, AND THE REASON IS THE
 * SAME ONE THE SPAWN-TILE REPAIR WAS ABOUT. Measuring it needs TWO consecutive
 * dry steps, which needs two dry tiles in a line from a shoreline tile -- and
 * the first attempt at it failed as "no dry neighbour to step to" on the
 * tile the leader wades back to, because that tile is a shore. That is a
 * demand on terrain, which is exactly the coupling that repair removed;
 * adding it back to make two numbers look comparable would trade the
 * criterion for a tidier printout. THE CRITERION IS THE WADING TAX. */
#define WADE_ATTEMPTS 12

static int check_wading_tax(sim_t *sim, world_t *world)
{
    int attempt;
    int measured  = 0;   /* THE PRESENCE COUNT */
    int discarded = 0;

    /* THE COUNT IS BESIDE THE ASSERTION AND IT IS NOT DECORATION.
     *
     * Retrying makes a new way to pass badly: a loop that never sets the case
     * up reaches the end having asserted nothing, and "the cost was never
     * wrong" is true of a run in which no cost was ever measured. THAT IS THE
     * WEDGED PAWN, one level up -- an absence that holds because the subject
     * never acted. So the observable is a POSITIVE COUNT of completed
     * measurements, and zero is a FAILED RUN however many attempts were
     * spent. */
    for (attempt = 0; (attempt < WADE_ATTEMPTS) && (measured == 0); ++attempt) {
        int rc = wade_once(sim, world);

        if (rc < 0)  { return 1; }
        if (rc == 0) { discarded++; continue; }
        measured++;
    }
    if (measured == 0) {
        (void)printf("      DIAG %d attempts, all discarded before the cost "
                     "was measured; leader tile %d depth %u fleeing %u, "
                     "waterline %u\n",
                     discarded, (int)sim->pawn[sim->leader].tile,
                     (unsigned)world_water_depth(
                         world, (int)sim->pawn[sim->leader].tile),
                     (unsigned)sim->pawn[sim->leader].fleeing,
                     (unsigned)world->tide.waterline);
        return fail("the wading tax was never measured -- FAILED RUN, the "
                    "case was never reached");
    }
    (void)printf("      wading tax measured %d time(s); %d attempt(s) "
                 "discarded because the tide moved under the measurement\n",
                 measured, discarded);
    return 0;
}

static int check_no_assigned_work(sim_t *sim, world_t *world)
{
    int t;
    int jobs = 0;

    /* THE SHARED HELPER, NOT A SECOND COPY OF THE SAME LOOP. This file had its
     * own index-order designation of 40 veins; `scenario_standing_designate`
     * is the identical walk to 80 and is what `test_colony` and
     * `test_integration` already use. Two copies of "give the colony mining
     * work" drift, and once the landform moved every vein the copies stopped
     * agreeing about whether the work was REACHABLE. */
    jobs = scenario_standing_designate(world, sim);
    if (jobs == 0) {
        return fail("no veins to designate -- FAILED RUN, the case was never "
                    "reached");
    }
    /* Well past assign_jobs' ten-tick cadence, so "he took no job" is a result
     * rather than a window. */
    for (t = 0; t < 120; ++t) { sim_tick(sim, world, &g_prof); }
    (void)printf("      %d jobs designated; leader job = %d\n",
                 jobs, (int)sim->pawn[sim->leader].job);
    if (sim->pawn[sim->leader].job >= 0) {
        return fail("the job system assigned the leader work -- it will fight "
                    "the player for his path");
    }
    return 0;
}

/* TAKING CONTROL OF A PAWN WHO HOLDS A JOB MUST FREE THAT JOB.
 *
 * THE DEFECT THIS CATCHES IS PERMANENT AND SILENT: assign_jobs SKIPS the
 * leader, so a job still owned at the moment of handover is never worked and
 * never reassigned -- it sits owned by a pawn who will not do it for the rest
 * of the run. Nothing else in the suite would notice; the colony simply has
 * one less job and no error anywhere.
 *
 * THE PRECONDITION IS THE WHOLE TEST. "The leader has no job" is true even if
 * the release never happens, because he might never have held one. So this
 * asserts a pawn ACTUALLY HELD a job first, and reports a FAILED RUN rather
 * than a pass if none did. */
/* WHY NOBODY TOOK A JOB, WHICH IS A DIFFERENT QUESTION FROM WHETHER ANYONE
 * DID. Split out for the complexity limit and it reads better named: the
 * failure message says the case was never reached, and this says WHY -- the
 * colony can be alive and willing with every job on the far side of water.
 * MEASURED once at 0 of 80 reachable, which is a world finding rather than a
 * test one. */
static void report_why_no_job(const sim_t *sim);

static void report_why_no_job(const sim_t *sim)
{
    int p2;
    int alive = 0;
    int open_jobs = 0;
    int reach = 0;
    int p0 = -1;

    for (p2 = 0; p2 < sim->pawn_n; ++p2) {
        if (sim->pawn[p2].alive == 0u) { continue; }
        alive++;
        if (p0 < 0) { p0 = (int)sim->pawn[p2].tile; }
    }
    for (p2 = 0; p2 < SIM_MAX_JOBS; ++p2) {
        if (sim->job[p2].state == 0u) { continue; }
        open_jobs++;
        if ((p0 >= 0) && conn_reachable(p0, (int)sim->job[p2].tile)) { reach++; }
    }
    (void)printf("      DIAG alive %d of %d, open jobs %d, reachable from "
                 "pawn tile %d: %d, leader %d\n",
                 alive, sim->pawn_n, open_jobs, p0, reach, sim->leader);
}

static int check_handover_frees_the_job(sim_t *sim, world_t *world)
{
    int t;
    int held = -1;
    int j;

    /* A FRESH WORLD AND SIM. THIS CHECK STOPS BORROWING STATE, the same
     * lesson as `test_colony`'s blocked-job check.
     *
     * By the time this ran it inherited a world the tide had been advancing for
     * well over four hundred ticks -- `find_wet_frontier` ticks until water
     * reaches a pawn, and the wading measurement ticks on from there. MEASURED
     * at that point: 7 pawns alive, 80 jobs designated, and ZERO of them
     * reachable from the colony. The check reported "the case was never
     * reached", which was true and had nothing to do with handover.
     *
     * THAT ZERO IS A FINDING ABOUT THE WORLD AND IS REPORTED AS ONE, not
     * silenced here: under the landform the rock sits where the regional term
     * is highest, and a colony that has been walking a rising tide for four
     * hundred ticks can end up with no route to any of it. Whether that is
     * acceptable is a design question, not this file's.
     *
     * WHAT THIS FILE OWES IS A HANDOVER TEST THAT MEASURES HANDOVER. */
    arena_reset();
    if (!world_init(world, 1234u))  { return fail("world_init -- FAILED RUN"); }
    worldgen_build(world);
    conn_rebuild(world);
    if (!sim_init(sim, world, NULL)) { return fail("sim_init -- FAILED RUN"); }
    (void)scenario_standing_designate(world, sim);
    {
        int stk = 0;
        int reach = scenario_standing_stockpile(world, sim, &stk);
        (void)printf("      stockpile given: %d tiles, reachable by %d of %d pawns\n",
                     stk, reach, sim->pawn_n);
    }

    sim_set_leader(sim, -1);          /* everyone back on the job system */
    /* WAIT FOR THE OBSERVABLE AND REPORT THE TICK, RATHER THAN A FIXED 200.
     *
     * The 200 was calibrated to where the OLD generator put pawns relative to
     * veins, and to how far the tide had got by the time this check ran. The
     * landform changed both, and nobody took a job inside the budget -- so the
     * test reported "the case was never reached" for a colony that was working
     * perfectly well, just later.
     *
     * A FIXED BUDGET IS AN UNSTATED DEPENDENCY ON WORLDGEN AND ON WHAT RAN
     * BEFORE IT. The cap still fails -- never taking a job is still a failure
     * -- it is simply no longer confused with not having got there yet. This
     * is the same repair `test_colony`'s blocked-job check took, for the same
     * reason. */
    for (t = 0; (t < 3000) && (held < 0); ++t) {
        int p;

        sim_tick(sim, world, &g_prof);
        for (p = 0; p < sim->pawn_n; ++p) {
            if (sim->pawn[p].job >= 0) { held = p; break; }
        }
    }
    if (held < 0) {
        report_why_no_job(sim);
        return fail("no pawn ever took a job -- FAILED RUN, the case was "
                    "never reached");
    }
    j = (int)sim->pawn[held].job;
    (void)printf("      pawn %d held job %d at tick %d of 3000; taking control "
                 "of him\n", held, j, t);

    sim_set_leader(sim, held);
    if (sim->pawn[held].job >= 0) {
        return fail("the new leader still holds his job -- assign_jobs skips "
                    "him, so it is stranded for the rest of the run");
    }
    if (sim->job[j].owner >= 0) {
        return fail("the job still names an owner -- it is owned by a pawn "
                    "who will never work it");
    }
    (void)printf("      after handover: pawn job %d, job owner %d\n",
                 (int)sim->pawn[held].job, (int)sim->job[j].owner);
    return 0;
}

int main(void)
{
    static world_t world;
    static sim_t   sim;
    int            wet;
    int            rc = 0;

    arena_reset();
    if (!world_init(&world, 1234u)) {
        return fail("world_init refused -- the arena did not allocate");
    }
    /* conn, path and chron each allocate from the arena and each is a separate
     * call -- scenario.c does the same four in a row. Missing one does not
     * fail loudly; conn_rebuild writes through a null and the process dies in
     * a function that looks unrelated to the omission. */
    if (!conn_init() || !path_init() || !chron_init()) {
        return fail("conn/path/chron did not allocate -- FAILED RUN");
    }
    worldgen_build(&world);
    conn_rebuild(&world);
    if (!sim_init(&sim, &world, TEST_CHRON_PATH)) {
        return fail("sim_init refused -- FAILED RUN");
    }

    /* THE DEFAULT IS NOBODY, and the headless scenario rests on it: it
     * never sets a leader, so every branch this file exercises is unreached
     * there and the determinism hashes do not move. */
    if (sim.leader != -1) {
        return fail("a fresh sim has a leader -- stability rests on -1");
    }

    /* Find a pawn standing beside standing water, and make him the leader.
     * Doing it by ticking the tide keeps the arena the shipped generator's
     * rather than a sculpted one, which can satisfy its criterion by accident. */
    wet = find_wet_frontier(&sim, &world, 3000);
    if (wet < 0) {
        return fail("the tide never put standing water beside a pawn -- "
                    "FAILED RUN");
    }
    (void)printf("test_leader: leader = pawn %d\n", sim.leader);

    /* Both steps in one function, in one place, because the second must begin
     * where the first ended -- splitting them is what let a stale target
     * survive into a measurement. */
    rc |= check_wading_tax(&sim, &world);
    rc |= check_no_assigned_work(&sim, &world);
    rc |= check_handover_frees_the_job(&sim, &world);

    if (rc == 0) {
        (void)printf("test_leader: OK -- the player's body is on the same "
                     "movement clock as the colony\n");
    }
    return rc;
}
