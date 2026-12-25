/* DOES THE COLONY GO BACK TO WORK AFTER A LOAD?
 *
 * `test_colony` proves every carried FIELD survives a save and load, with a
 * 0xA5 scribble so a field neither side carries cannot pass. THAT IS A CLAIM
 * ABOUT STATE. It says nothing about what the colony DOES with that state
 * afterwards, and it stops exactly one step short: a pawn whose fields all
 * survive perfectly can still sit forever if nothing picks it up.
 *
 * The device raised the question. After loading a save taken while the colony
 * was working, the pawns who had completed their mining job appeared to do
 * nothing, while the others who had not reached the vein yet picked it back
 * up.
 *
 * HOW IT RESOLVED, KEPT BECAUSE IT IS THE POINT. There was NO DEFECT. Two
 * independent instruments said so: the chronicle off the card fired
 * EV_DESIGNATION_DONE twice AFTER the load -- the work ran out, more was
 * designated, it ran out again -- and this file, reproducing the scenario,
 * passes. Work was still designated at the moment of the load; the
 * observation was about a moment after it ran out. Both true, minutes
 * apart, different instants.
 *
 * THE TEST IS KEPT ANYWAY, AND THAT IS NOT SENTIMENT. The gap it closes was
 * real and predated the false alarm: nothing here asserted that the colony
 * RESUMES, only that its fields survive.
 *
 * AND THE FIRST VERSION OF THIS FILE REPORTED A DEFECT IN A WORKING COLONY.
 * It asserted `mined > mined_at_save` with the baseline taken BEFORE the save.
 * But `mined` is the RECORD and is deliberately not carried, so it resets on
 * load -- the assertion compared 2 against 140 and failed.
 *
 * > A BASELINE THAT DOES NOT SURVIVE THE OPERATION UNDER TEST CANNOT MEASURE
 * > IT. The baseline is taken AFTER the load below, and that sentence is the
 * > transferable part.
 *
 * SEPARATING THE COLONY BY ITS STATE AT SAVE TIME turns "some pawns did
 * nothing" into "the transition out of a completed job does not survive a
 * load, and the in-flight case does", which is a diagnosis rather than a
 * symptom. This file is that scenario, headless. */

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

#define PATH_TMP "build/test_resume.bin"

static int fails;

static void check(int cond, const char *what);

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

static int designated(const world_t *w);

static int designated(const world_t *w)
{
    int i;
    int n = 0;

    for (i = 0; i < WORLD_CELLS; ++i) {
        if (w->desig[i] == (uint8_t)DESIG_MINE) { n++; }
    }
    return n;
}

static int completed_and_carrying(const sim_t *s);

static int completed_and_carrying(const sim_t *s)
{
    int i;
    int n = 0;

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        if (s->pawn[i].alive == 0u)     { continue; }
        if (s->pawn[i].jobs_done == 0u) { continue; }
        if (s->pawn[i].carry == 0u)     { continue; }
        n++;
    }
    return n;
}

int main(void)
{
    static world_t w;
    static sim_t   s;
    sim_profile_t  prof;
    uint32_t       t;
    uint32_t       mined_at_save;
    int            desig_at_save;
    int            finished;
    int            walking;
    int            i;

    (void)printf("test_resume: the colony must go back to WORK after a load\n");
    (void)memset(&prof, 0, sizeof prof);
    arena_reset();
    if (!world_init(&w, 1234u)) { (void)printf("    FAIL: world_init\n"); return 1; }
    if (!conn_init() || !path_init() || !chron_init()) {
        (void)printf("    FAIL: init\n"); return 1;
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

    /* HIS EXACT SCENARIO, REACHED BY ASSERTION: at least one pawn that has
     * COMPLETED a job and is carrying ore, at least one still WALKING to one,
     * and work still designated for both to go back to. */
    for (t = 0u; t < 40000u; ++t) {
        sim_tick(&s, &w, &prof);
        finished = completed_and_carrying(&s);
        walking  = 0;
        for (i = 0; i < SIM_MAX_PAWNS; ++i) {
            if ((s.pawn[i].alive != 0u) && (s.pawn[i].job >= 0) &&
                (s.pawn[i].work == 0u)) {
                walking++;
            }
        }
        if ((finished >= 1) && (walking >= 1) && (designated(&w) > 0)) { break; }
    }
    desig_at_save = designated(&w);
    (void)printf("      at save, tick %u: %d finished-and-carrying, %d walking "
                 "to a job, %d tiles still designated\n",
                 (unsigned)t, finished, walking, desig_at_save);
    check(finished >= 1, "PRECONDITION: a pawn has COMPLETED a job and carries ore");
    check(walking >= 1, "PRECONDITION: a pawn is still walking to one");
    check(desig_at_save > 0, "PRECONDITION: work remains designated -- without "
                             "it, idling is correct and the test is vacuous");
    if ((finished < 1) || (walking < 1) || (desig_at_save == 0)) { return 1; }

    check(save_write(&w, &s, PATH_TMP, 9u) == SAVE_OK, "saves");
    /* Destroy the running colony so nothing survives in memory. */
    (void)memset(s.pawn, 0xA5, sizeof s.pawn);
    (void)memset(s.job, 0xA5, sizeof s.job);
    s.mined = 0u;
    check(save_read(&w, &s, PATH_TMP, NULL) == SAVE_OK, "loads");
    conn_rebuild(&w);   /* what main.c does, and what the load guard demands */
    /* THE BASELINE IS TAKEN AFTER THE LOAD, NOT BEFORE, AND THE FIRST DRAFT
     * GOT THAT WRONG. `mined` is the RECORD and is deliberately not carried,
     * so it resets on load -- and comparing the
     * post-load count against the pre-save one asserted 2 > 140 and reported a
     * defect in a colony that was working perfectly well. A baseline that does
     * not survive the operation under test cannot measure it. */
    mined_at_save = s.mined;

    /* NOW LET IT RUN. This is the step test_colony does not take. */
    /* A WHOLE DAY, NOT 4500 TICKS, AND THE REASON IS THE TIDE AND NOT THE
     * LOAD. The clay beds lie under the water the colony was saved rising
     * into, so the window in which mining is even possible is set by when
     * they come out again. With the colony at three the scenario
     * reaches its precondition at a different tick -- tick 1099, earlier than
     * seven people did -- and 4500 ticks from there lands inside the covered
     * stretch, so the test read a working colony as a broken one. A day is
     * long enough to contain the window whenever the save falls in the cycle,
     * which is the property worth having: this test is about the LOAD, and it
     * should not be re-timed every time something moves the save's tick. */
    /* 24,000 TICKS, NOT 12,000. Quarrying is closed after dark (3 lux at
     * two metres shows no worksite), so half of any one day is no longer time
     * this colony can mine in. The claim is unchanged -- the colony goes back
     * to WORK after a load -- and what moved is how long it takes to show it.
     * Two days is the smallest window that holds a whole daylight wherever in
     * the cycle the save happens to fall, which is the property the 12,000
     * was chosen for in the first place. */
    for (t = 0u; t < 24000u; ++t) { sim_tick(&s, &w, &prof); }

    (void)printf("      after load + 24000 ticks: mined %u -> %u, designated "
                 "%d -> %d\n", (unsigned)mined_at_save, (unsigned)s.mined,
                 desig_at_save, designated(&w));

    /* THE OBSERVABLE IS PROGRESS, NOT STATE. A colony whose every field
     * survived and which then does nothing is exactly the defect. */
    check(s.mined > mined_at_save,
          "THE COLONY MINED SOMETHING AFTER THE LOAD -- fields surviving is "
          "not the same claim as work resuming");
    check(designated(&w) < desig_at_save,
          "AND A DESIGNATION WAS CONSUMED -- work the player asked for got "
          "done, which is the thing he was watching for");

    if (fails != 0) { (void)printf("  test_resume: %d failed\n", fails); return 1; }
    (void)printf("  test_resume: OK\n");
    return 0;
}
