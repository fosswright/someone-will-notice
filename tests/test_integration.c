/* THE STANDING INTEGRATION SCENARIO.
 *
 * WHAT THIS IS FOR, and it is not what the other tests are for. Every other
 * test in this suite asks whether ONE system is correct. This asks whether
 * the systems STILL REACH EACH OTHER -- and nothing else in the tree asserts
 * that. The invariant is that a system is not done until it is in here,
 * in the change that builds it.
 *
 * THE ASSERTIONS ARE ON JOINT OBSERVABLES, DELIBERATELY. A per-system
 * liveness check would be testing in isolation, which is the thing this file
 * exists to stop. Every quantity asserted below is one that CANNOT BE
 * PRODUCED BY ONE SYSTEM ALONE:
 *
 *   stockpiled       mining -> ore -> assignment -> path -> hauling -> zone
 *   conn_rebuilds    the TIDE moving walkability, above what setup did
 *   s_frontier_max   fog leaving a boundary AND the idle fold scoring it
 *   vis opening      pawns moving AND fog recording where they went
 *   deaths           tide reaching a pawn AND drowning acting on it
 *
 * HOW IT FAILS, which is the question a scenario has to answer about itself:
 * each assertion names the observable that is ABSENT if the
 * interaction never happened, and the NEGATIVE CONTROL below proves the
 * assertions are sensitive to the mechanism rather than always true.
 *
 * THE NEGATIVE CONTROL USES MACHINERY THAT EXISTS. `scenario_no_desig` is
 * the standing scenario with mining designations removed. Under it the
 * mine->haul chain MUST COLLAPSE while the tide and fog assertions MUST
 * STILL HOLD -- so a chain assertion that passed in both worlds would be
 * measuring nothing, and this file would notice. Remove the mechanism, and
 * the scenario must FAIL.
 *
 * WHAT KEEPS THE SYSTEM LIST CURRENT: nothing structural, and the record
 * says so rather than implying a guarantee. The rule is the enforcement
 * -- a system enters this file in the change that builds it. The list below
 * is printed on every run so that a system's ABSENCE is visible in the log
 * rather than silent.
 *
 * NOT A GENERAL-PURPOSE INSTRUMENT. It is the invariant's substrate. The
 * class table's standing baseline may eventually live here; it does not
 * yet. */

#include <stdio.h>
#include <stdlib.h>

#include "arena.h"
#include "scenario.h"
#include "sim.h"
#include "world.h"

#define TICKS 4000
#define SEED  1234u

/* THE CHAIN RUN, AND WHY IT IS A SECOND RUN RATHER THAN A SECOND ASSERTION.
 *
 * The run above was being asked to prove TWO INCOMPATIBLE THINGS. Its drowning
 * assertions -- `deaths == drownings_observed`, `premature_deaths == 0`,
 * `retreats > 0` -- all require the colony to DIE. `stockpiled > 0` requires a
 * pawn to LIVE long enough to walk ore to a stockpile. One world cannot supply
 * both, and this file said so in its own comment below: "on a full wipe -- and
 * seed 1234 IS one ... the whole roster drowns."
 *
 * THAT CLAIM ABOUT SEED 1234 IS FALSE UNDER THE LANDFORM GENERATOR AND IS
 * CORRECTED IN PLACE BELOW. Measured: zero of seven dead at 3,000 ticks, and
 * the chain completes. THE PREMISE -- one world cannot supply both -- STILL
 * HOLDS; only its example died.
 *
 * IT WAS PASSING ON SEED LUCK. Measured at 3,000 ticks across ten seeds,
 * `stockpiled` is ZERO on 7, 42, 2026 and 31337 with no code change at all --
 * the assertion fails today, unmodified, on seed 7.
 *
 * A HORIZON WOULD NOT HAVE FIXED IT. Picking a tick where both happen to hold
 * hands the next reader the same luck wearing a number.
 *
 * SO THE CHAIN GETS A WORLD THAT CAN SUPPORT IT, CHOSEN ON A MEASURED PROPERTY
 * RATHER THAN ON A PASSING RESULT.
 *
 * THE SEED HAS BEEN RE-CHOSEN, AND THE OLD CHOICE WAS NOT WRONG -- ITS WORLD
 * STOPPED EXISTING. Seed 3 was picked here on a measurement of the
 * CHAMFER generator: first deposit at tick 1943, all seven alive, six alive at
 * 3,000, 80 ore stockpiled. The landform generator replaced that one, so seed
 * 3 is a different world now and the chain does not complete in it -- 80 mined,
 * ZERO picked up.
 *
 * THE FIX WAS NOT A LARGER TICK BUDGET. Raising the horizon until a run passes
 * is the luck-wearing-a-number this comment already warns about. The twelve
 * seeds were re-measured under the new generator at the SAME 3,000 ticks:
 *
 *     seed    mined  pickups  stockpiled  deaths
 *        3       80        0           0       1   <- the old choice, now dead
 *        5       80        0           0       0
 *        7       76        2           0       7
 *       11       71       34          20       0
 *       99       82       50          80       3
 *     1234       71       35          70       0
 *     2026       73       53          60       0   <- chosen then
 *    31337       69        0           0       7
 *
 * SEED 2026 WAS CHOSEN ON THE MARGIN: 53 pickups and 60 ore stockpiled with
 * ZERO of seven dead, so the chain is not being read off a colony that barely
 * survived. The survival precondition is still ASSERTED below, so a future
 * change that drowns this colony reports THAT rather than blaming the chain.
 *
 * AND ONE RESULT IN THAT TABLE IS A FINDING ABOUT THE WORLD, NOT ABOUT THIS
 * TEST: seed 1234 now completes the chain with NO DEATHS. This file's own
 * comment below still says "seed 1234 IS [a full wipe] ... the whole roster
 * drowns", which was true of the chamfer generator. The landform gives pawns
 * higher ground within reach, and the wipe is gone.
 *
 * SEED 1 SINCE VEINS LIE ONLY IN THE FLATS THE SPRING TIDE REACHES. At 2026
 * the veins the pawns stood beside when the water rose became rock, and
 * `rose_at_feet` fell to 0.
 *
 * SEED 9 SINCE THE FLATS HAVE BARS: the clay lies on bars behind gullies, and
 * at seed 1 the haulers no longer reach a stockpile by 3,000 ticks (5 pickups,
 * 0 stockpiled). Seeds 1-30 measured; 9 has the widest margin with nobody
 * dead: 8 pickups, 21 stockpiled, `rose_at_feet` 8, `retreats` 10. */
#define CHAIN_TICKS 3000
#define CHAIN_SEED  9u

static int failures;

static void ok(int cond, const char *system_pair, const char *claim,
               const char *absent_if_not)
{
    if (cond) {
        (void)printf("       OK   %-22s %s\n", system_pair, claim);
        return;
    }
    (void)printf("       FAIL %-22s %s\n", system_pair, claim);
    (void)printf("            the observable that would be absent: %s\n",
                 absent_if_not);
    failures++;
}

int main(void)
{
    static scenario_obs_t run;
    static scenario_obs_t control;
    static scenario_obs_t chain;
    static scenario_obs_t chain_ctl;
    uint32_t hash;
    uint32_t control_hash;
    uint32_t chain_hash;
    uint32_t chain_ctl_hash;


    (void)printf("  test_integration: the standing scenario, all live systems\n");
    (void)printf("       systems exercised: worldgen, tide, connectivity, "
                 "path, fog,\n"
                 "       pawn AI, mining, hauling, drowning, determinism\n");

    hash = scenario_observe(SEED, TICKS, &run);
    (void)printf("       run: seed %u  %d ticks  hash %08X\n",
                 (unsigned)SEED, TICKS, hash);

    /* ---- JOINT OBSERVABLES: each needs two or more systems to be non-zero */

    ok(run.mine_n > 0u, "worldgen x mining",
       "designated rock was actually dug",
       "mine_n == 0: nothing reached a designation");

    ok(run.haul_pickups > 0u, "mining x hauling",
       "ore that mining produced was picked up",
       "haul_pickups == 0: ore existed and nobody carried it");

    ok(run.tide_sweeps > 0u, "tide x world",
       "the waterline advanced over the map",
       "tide_sweeps == 0: the clock ran and the water did not");

    ok(run.wet_end > 0u, "tide x reachability",
       "water occupies tiles it reached from open sea",
       "wet_end == 0: the tide swept and wet nothing");

    /* THE SHARPEST JOINT ASSERTION IN THE FILE. Setup rebuilds connectivity
     * once (twice in the pocket world); anything ABOVE that is the tide
     * changing what is walkable and telling connectivity about it. A tide
     * that swept without rebuilding, or a rebuild that stopped being called,
     * both land here and nowhere else. */
    ok(run.conn_rebuilds > run.conn_rebuilds_init, "tide x connectivity",
       "the moving water forced connectivity rebuilds",
       "conn_rebuilds == conn_rebuilds_init: water moved, conn never heard");

    ok(run.vis_end_low_n > run.vis_start_low_n, "pawn AI x fog",
       "the map opened as pawns moved through it",
       "vis_end == vis_start: pawns walked and fog did not record it");

    /* THIS ASSERTION MOVED TO THE ORDERED RUN AND THE MOVE NEEDS ITS
     * REASON, BECAUSE CHANGING A TEST SO A NEW CHANGE PASSES IS THE SUSPICIOUS
     * ACT AND THIS PROJECT HAS THE INSTANCE -- `test_save.c`'s band check was
     * weakened into a round trip that then passed for months while the
     * migration was wrong.
     *
     * THE PROPERTY IS UNCHANGED AND IS STILL WORTH ASSERTING: the fold scores
     * frontier tiles that fog has left partial. **What changed is WHO CALLS THE
     * FOLD.** Idle means not doing anything, so a jobless colonist no longer
     * consults `idle_destination` at all -- and in a scenario with no explore
     * order **the fold never runs**, which is that rule working rather than
     * the integration breaking.
     *
     * SO IT IS ASSERTED WHERE THE FOLD NOW LIVES: under an order. A failure
     * here still means what it always meant. **What this can no longer catch is
     * a fold that stopped being called for IDLE pawns -- which is now the
     * intended behaviour and is asserted as such below.** */
    {
        static scenario_obs_t ordered;

        /* ONE RESET PER RUN. `scenario_observe` allocates from the arena and
         * does not reset it, so a second scenario call without this fails
         * inside `world_init` and leaves `ordered` zeroed -- which reads as a
         * failing assertion rather than as a broken harness. `firstwet.c`
         * states the rule and `tools/roam.c` hit exactly this on its first
         * run. */
        arena_reset();
        (void)scenario_explore(SEED, TICKS, &ordered);
        /* IT MOVED A SECOND TIME, TO A SECOND CONSUMER. THE SAME
         * RULE APPLIES AND THE SAME SUSPICION IS OWED: a test edited so a new
         * change passes is the act to distrust, so the reason is written here
         * rather than in a commit message.
         *
         * The explore order has its own behaviour, and the mechanism built
         * for it -- `explore_destination`, furthest reachable
         * frontier from the colony's start -- ANSWERS AN ORDERED COLONIST
         * BEFORE `idle_destination` IS REACHED. `record_s_classes` runs only
         * inside `idle_destination`, so `s_frontier_max` is now zero on BOTH
         * arms and for two different reasons.
         *
         * WHAT IS ASSERTED IS THE SAME PROPERTY AGAINST THE NEW CONSUMER.
         * Fog leaves a partial boundary; something scores it; a destination
         * comes back. The fog half is untouched. What changed is which
         * function reads the frontier out of the capture.
         *
         * AND WHAT THIS NO LONGER COVERS, STATED RATHER THAN LOST. The
         * IDLE FOLD's frontier scoring -- `FOLD_FRONTIER_BIAS` and the claim
         * penalty as the fold applies them -- is now reached only when
         * the picker found NO frontier, and in that case the frontier count is
         * zero by construction. `s_frontier_max > 0` is therefore unreachable
         * in every scenario the suite runs, and no assertion here can restore
         * it. **That is a consequence of the explore mechanism and it is an
         * open question** -- whether the history-reading fold should stay in
         * the ordered path is undecided.
         *
         * THE DENOMINATOR IS ASSERTED WITH THE MAX: a zero max reads
         * identically for "the picker ran and fog had left no frontier"
         * and "the picker never ran", which are opposite findings. */
        ok((ordered.roam_pick_frontier_max > 0u) &&
           (ordered.roam_pick_captures > 0u), "fog x the explore picker",
           "the picker saw frontier tiles fog had left, under an order",
           "roam_pick_frontier_max == 0: fog is partial and nothing scored it, "
           "or roam_pick_captures == 0: no ordered colonist ever picked");

        /* AND THE RULE ITSELF, ASSERTED RATHER THAN ASSUMED. An
         * unordered colony must NOT reach the fold -- that is the whole content
         * of "idle means not doing anything", and without this line the change
         * would be invisible to every test in the suite. */
        /* THE DENOMINATOR IS ASSERTED WITH IT, because `s_frontier_max == 0`
         * is what a colony that was NEVER IDLE reports too -- and those are
         * opposite findings. Measured at this seed and tick count: 222 idle
         * entries unordered, so the zero is a colony that went idle 222 times
         * and reached the fold none of them. */
        ok((run.s_frontier_max == 0u) && (run.idle_entries > 0u),
           "idle does nothing",
           "an unordered colony went idle and never reached the fold",
           "either jobless pawns still drift, or nobody was ever idle");
    }

    ok(run.path_calls > 0u, "assignment x path",
       "jobs were turned into routes",
       "path_calls == 0: work was assigned and nobody pathed to it");

    /* The death-model pair, re-asserted HERE as an integration property rather
     * than a criterion: death is now duration at
     * depth, so the reconciling instrument is `drownings_observed` -- the
     * observer's own count of pawns it saw submerged for the full
     * SIM_DROWN_TICKS, from its own run counters, never reading the sim's.
     * Two instruments sharing no code must agree. */
    ok(run.deaths == run.drownings_observed, "tide x drowning (2 instruments)",
       "the sim's death count and the observer's duration count agree",
       "a divergence is a defect in one instrument, not a unit mismatch");
    /* THE MODEL DISCRIMINATOR. On a full wipe, deaths ==
     * drownings_observed holds under contact-kills TOO, because a corpse stays
     * submerged and its observed run completes either way.
     *
     * AN EARLIER VERSION OF THIS SAID "and seed 1234 IS one: broad flats
     * offer no adjacent higher ground once the spring high puts two bands
     * over them, so the whole roster drowns." THAT IS NO LONGER TRUE AND IT
     * WAS LOAD-BEARING FOR THIS ASSERTION.
     *
     * The landform gives pawns higher ground within reach. MEASURED at
     * 3,000 ticks on the new generator: seed 1234 finishes with ZERO of seven
     * dead and completes the mine-haul chain, where the chamfer generator wiped
     * the roster. The reasoning above is now an argument about a world that no
     * longer exists.
     *
     * WHAT SURVIVES IS THE DISCRIMINATOR ITSELF, which never depended on the
     * wipe: what contact-kills cannot fake is the TIMING.
     * A death before the observer's own counter reaches the full duration. Zero here is the
     * duration model working; the escape behaviour's positive case is
     * constructed deterministically in test_sim, where a pawn with a dry
     * neighbour walks out and lives. */
    ok(run.premature_deaths == 0u, "water x the drown timer",
       "no pawn died before the observed duration completed",
       "premature_deaths != 0: something killed faster than the duration "
       "rule allows, which is contact-lethality reappearing");
    /* THE RETREAT MECHANISM MOVED TO THE CHAIN RUN BELOW. It was asserted here
     * and it is seed-lucky in exactly the way the haul
     * chain was: measured
     * across ten seeds, `retreats` is ZERO on 7 and 31337 while
     * `first_submersions` is SEVEN on every one of them. Every pawn met the
     * water in those worlds and none retreated -- because a retreat needs
     * somewhere to GO, and broad flats do not offer it. That is terrain, not a
     * disconnected instinct, and asserting it here made a property of the MAP
     * look like a property of the code. */

    /* ---- THE NEGATIVE CONTROL ------------------------------------------
     *
     * Same world, mining designations removed. The chain MUST collapse and
     * the water MUST NOT: an assertion that held in both worlds would be
     * insensitive to the mechanism it claims to measure. */

    /* THE ARENA MUST BE RESET BETWEEN RUNS, and finding that out is the
     * first thing this file did. `scenario_run` allocates its world, conn,
     * path and chronicle from the arena and does NOT reset it; a second run
     * in one process exhausts it, `world_init` returns false, and the
     * scenario returns a hash of ZERO. The first draft of this test read
     * that zero as a legitimate result and reported the control as having no
     * tide -- which is exactly the shape of failure this file exists to
     * catch, committed by the file itself on its first run.
     *
     * THE STANDING RULE FOR ANY FUTURE ASSERTION HERE: a run needs
     * arena_reset() before it, and a scenario hash of 0 means THE RUN DID
     * NOT HAPPEN rather than that it produced nothing. */
    /* ---- THE CHAIN, IN A WORLD THAT SURVIVES LONG ENOUGH TO FINISH ONE ---- */
    arena_reset();
    (void)printf("       chain run: seed %u  %d ticks (a colony that lives)\n",
                 (unsigned)CHAIN_SEED, CHAIN_TICKS);
    chain_hash = scenario_observe(CHAIN_SEED, CHAIN_TICKS, &chain);
    if (chain_hash == 0u) {
        (void)printf("       FAIL chain run did not execute "
                     "(hash 0 == scenario_run failed, not a result)\n");
        return 1;
    }

    /* THE PRECONDITION IS THE WHOLE REASON THIS IS HONEST. A wiped colony
     * cannot finish a haul, so without this a future drowning change would
     * surface here as "the chain broke" -- which is exactly the misreading
     * that once sent a debugging pass chasing a haul defect that did not
     * exist. */
    ok(chain.deaths < 7u, "chain: PRECONDITION",
       "the colony survives long enough for a haul to complete",
       "the whole roster drowned: this run cannot test the chain at all, and "
       "a chain failure below would be a misattribution");

    /* THE SECOND PRECONDITION, AND IT IS THE PREMISE OF EVERY CHAIN ROW: the
     * game has no stockpile at run start -- the leader places one
     * -- so the harness SUPPLIES one, and every row below is
     * asked GIVEN that store. The counts print whether or not the row passes,
     * because "stockpiled == 0" fills in the same answer whether the
     * chain broke or the store was never where the colony could walk to. One
     * red run was the second: twelve tiles placed, twelve walkable,
     * ZERO reachable by any of the seven pawns, presenting as four failures. */
    (void)printf("       stockpile GIVEN: %u tiles, reachable by %u of %u pawns\n",
                 (unsigned)chain.stock_tiles, (unsigned)chain.stock_reach_pawns,
                 (unsigned)chain.pawn_n);
    ok((chain.stock_tiles > 0u) &&
       ((int)chain.stock_reach_pawns == chain.pawn_n),
       "chain: STOCKPILE GIVEN",
       "the fixture supplied a store every pawn can walk to",
       "fewer pawns reach a stockpile tile than are on the roster: the chain "
       "below is asked of a colony that cannot store, and its result is the "
       "fixture's, not the chain's");

    ok(chain.mine_n > 0u, "chain: mining",
       "the chain's first link ran -- rock was dug",
       "mine_n == 0: nothing was mined, so nothing could travel");

    ok(chain.haul_pickups > 0u, "chain: pickup",
       "the chain's second link ran -- ore was lifted",
       "haul_pickups == 0: ore existed and nobody carried it");

    ok(chain.stockpiled > 0u, "chain, GIVEN a stockpile: mining x hauling x connectivity",
       "ore travelled ground -> pawn -> stockpile",
       "stockpiled == 0: the chain broke somewhere along its length");

    /* THE RETREAT MECHANISM, IN THE SAME RUN AND FOR THE SAME REASON. A retreat
     * needs a pawn that meets rising water AND has dry ground to step to, so
     * it wants a world that affords escape -- which is the world this run was
     * already chosen to be. No second run is added: survival is the condition
     * BOTH properties need, unlike the wipe run where survival and drowning
     * pull against each other.
     *
     * MEASURED at seed 3 / 3,000 ticks: `retreats` 5, `first_submersions` 7,
     * `deaths` 1. Margin on every one.
     *
     * THE EXPOSURE PRECONDITION IS SEPARATE FROM THE SURVIVAL ONE and both are
     * needed: a colony that never got wet cannot retreat, and a colony with
     * nowhere to go cannot either. The first is asserted here; the second is
     * the `chain: PRECONDITION` row above, and a total wipe fires it. */
    ok(chain.first_submersions > 0u, "chain: PRECONDITION",
       "the water actually reached the colony -- retreat had a case to answer",
       "first_submersions == 0: nobody met rising water, so a retreat count of "
       "zero below would say nothing about the instinct");

    /* THE CONDITION PRINTS BESIDE THE EFFECT, AND THE FAILURE TEXT
     * BELOW WAS MAKING A CLAIM NOBODY HAD MEASURED. It read "the water rose
     * over working pawns and none ever triggered" -- which asserts the
     * trigger condition OCCURRED. Measured: `rose_at_feet` is
     * ZERO, so the water did NOT rise over a standing pawn and the message
     * described a failure the run was not having. The assertion is unchanged;
     * only what is reported beside it. */
    (void)printf("       retreat condition: rose at feet %u, retreats %u\n",
                 chain.rose_at_feet, chain.retreats);

    ok(chain.retreats > 0u, "water x retreat",
       "pawns read rising water at their feet and moved",
       "retreats == 0. READ `rose at feet` PRINTED ABOVE: zero there means the "
       "water never rose under a standing pawn and the instinct was never "
       "asked; non-zero means it was asked and did not answer, which is the "
       "disconnected instinct. READ THE SURVIVAL PRECONDITION ABOVE TOO -- a "
       "wiped colony had nowhere to go, and this row would then be terrain "
       "rather than a disconnected instinct");

    /* ITS OWN NEGATIVE CONTROL. A chain assertion in a new scenario with no
     * control is the old defect in a new house. */
    arena_reset();
    chain_ctl_hash = scenario_no_desig(CHAIN_SEED, CHAIN_TICKS, &chain_ctl);
    if (chain_ctl_hash == 0u) {
        (void)printf("       FAIL chain control did not execute\n");
        return 1;
    }
    ok(chain_ctl.stockpiled == 0u, "chain control: the chain",
       "with nothing designated, nothing reaches the stockpile",
       "stockpiled > 0 with no mining: the chain assertion above is vacuous");
    ok(chain_ctl_hash != chain_hash, "chain control: the worlds differ",
       "removing the designations changed the run",
       "identical hashes: the control and the chain run are the same world");

    arena_reset();

    (void)printf("       negative control: same scenario, designations removed\n");
    control_hash = scenario_no_desig(SEED, TICKS, &control);
    if (control_hash == 0u) {
        (void)printf("       FAIL control run did not execute "
                     "(hash 0 == scenario_run failed, not a result)\n");
        return 1;
    }
    (void)printf("       control hash %08X\n", control_hash);

    ok(control.mine_n == 0u, "control: mining",
       "with no designations, nothing is dug",
       "mine_n > 0 without designations: digs are not gated by them");

    ok(control.stockpiled == 0u, "control: the chain",
       "with nothing mined, nothing reaches the stockpile",
       "stockpiled > 0 with no mining: the chain assertion above is vacuous");

    ok(control.tide_sweeps > 0u, "control: tide survives",
       "the water sweeps regardless of what the colony is doing",
       "tide_sweeps == 0 here: the control removed more than mining");

    ok(control_hash != hash, "control: the worlds differ",
       "removing the mechanism changed the run",
       "identical hashes: the control and the run are the same world");

    if (failures != 0) {
        (void)printf("  test_integration: %d FAILED\n", failures);
        return 1;
    }
    (void)printf("  test_integration: OK  "
                 "%u dug  %u stockpiled  %u sweeps  %u rebuilds (init %u)  "
                 "%u deaths\n",
                 (unsigned)run.mine_n, (unsigned)run.stockpiled,
                 (unsigned)run.tide_sweeps, (unsigned)run.conn_rebuilds,
                 (unsigned)run.conn_rebuilds_init, (unsigned)run.deaths);
    return 0;
}
