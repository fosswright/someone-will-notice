/* THE EXPLORE ORDER, AND THE WAIT THAT STOPS THE YO-YO.
 *
 * An explorer resumes exploring after fleeing, but a wait is built in so the
 * yo-yo does not happen: explore, tide rises, flee, safe ground, wait, then
 * decide from what the tide is doing whether to keep fleeing or resume.
 *
 * THIS CRITERION GETS A REAL HARNESS AND THE OTHER EXPLORE CHECKS DID NOT.
 * Those were written against `main.c`, which is in none of `ISO_SRC`, so no
 * test can reach them. `sim.c` IS in `ISO_SRC`, so the rule here is exercised
 * rather than grepped. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "sim.h"
#include "tide.h"
#include "world.h"
#include "worldgen.h"

static int fails;

static int fail(const char *what);

static int fail(const char *what)
{
    (void)printf("    FAIL: %s\n", what);
    fails++;
    return 1;
}

/* THE DECIDE-STEP ANSWERS THE TIDE AND NOTHING ELSE TODAY.
 *
 * BOTH DIRECTIONS ARE ASSERTED, and that is the point rather than thoroughness:
 * a test that only checked the rising case would pass on a function that
 * ALWAYS holds, which is a colony that explores once and never again. */
static int c5_decide_reads_the_tide(void)
{
    static world_t w;

    arena_reset();
    if (!world_init(&w, 1234u)) { return fail("world_init"); }
    worldgen_build(&w);
    tide_init(&w);

    w.tide.dir = 1;
    if (sim_explore_decide(&w, 0, NULL) != 0) {
        return fail("resumed while the tide was still RISING -- that is "
                    "the yo-yo");
    }
    w.tide.dir = -1;
    if (sim_explore_decide(&w, 0, NULL) == 0) {
        return fail("held while the tide was FALLING -- an order that "
                    "never resumes is not a suspended order, it is a "
                    "cancelled one");
    }
    (void)printf("      decide holds while rising, resumes while falling\n");
    return 0;
}

/* THE ORDER IS RE-ISSUABLE, AND `EXPLORE_DONE` IS WHY THIS CAN FAIL.
 *
 * A returned colonist is left in a TERMINAL state so it stops rather than
 * walking out forever. Nothing but a new order lifts it -- so if issuing ever
 * stops clearing state, the second EXPLORE moves nobody who answered the first
 * AND LOOKS EXACTLY LIKE THE BUTTON NOT WORKING. That is the failure this
 * asserts against, and it is not hypothetical: the first version of the state
 * machine returned pawns to `EXPLORE_NONE` and looped them home forever. */
static int c5_reissue_clears_a_finished_order(void)
{
    static sim_t s;
    int i;

    (void)memset(&s, 0, sizeof s);
    s.pawn[0].explore_state = (uint8_t)EXPLORE_DONE;
    s.pawn[1].explore_state = (uint8_t)EXPLORE_OUT;

    /* THE NEGATIVE CONTROL: before the order, DONE is genuinely terminal. If
     * this read NONE already, the assertion below would pass without the
     * order having done anything. */
    if (s.pawn[0].explore_state != (uint8_t)EXPLORE_DONE) {
        return fail("the fixture did not hold a finished pawn -- the "
                    "re-issue assertion below would prove nothing");
    }
    if (s.explore != 0u) {
        return fail("the order was already set before it was issued");
    }

    sim_explore_order(&s);

    if (s.explore == 0u) {
        return fail("issuing the order did not set it");
    }
    for (i = 0; i < 2; ++i) {
        if (s.pawn[i].explore_state != (uint8_t)EXPLORE_NONE) {
            return fail("issuing did not clear a pawn's explore state -- "
                        "a colonist that answered the first order will not "
                        "answer the second");
        }
    }
    (void)printf("      re-issuing clears a finished order\n");
    return 0;
}

/* AN EXPLORER IS ONLY SENT WHERE HE CAN WALK. Explore stopped working after
 * the rally command. The picker ranked
 * frontier furthest-first with no reachability test, so it favoured ground
 * seen across water; an unreachable pick has no path, so the colonist stood
 * and re-picked the same tile every repick. Before the fix, seed 1 sent
 * explorers to unreachable tiles 21 times in 55 picks over 3,000 ticks. */
#define WALK_TICKS 3000

static int explore_picks_are_walkable(void)
{
    static world_t   w;
    static sim_t     s;
    sim_profile_t    prof;
    uint16_t         last_wait[SIM_MAX_PAWNS];
    int              picks = 0;
    int              bad   = 0;
    int              t;

    arena_reset();
    if (!world_init(&w, 1u)) { return fail("walk: world_init"); }
    if (!conn_init() || !path_init() || !chron_init()) {
        return fail("walk: conn/path/chron did not allocate");
    }
    worldgen_build(&w);
    conn_rebuild(&w);
    if (!sim_init(&s, &w, NULL)) { return fail("walk: sim_init"); }
    sim_join_all(&s);
    sim_set_leader(&s, 0);
    sim_explore_order(&s);
    (void)memset(&prof, 0, sizeof prof);
    (void)memset(last_wait, 0, sizeof last_wait);

    for (t = 0; t < WALK_TICKS; ++t) {
        int p;

        sim_tick(&s, &w, &prof);
        for (p = 1; p < s.pawn_n; ++p) {
            const pawn_t *pw = &s.pawn[p];

            /* A repick resets idle_wait upward; that is the moment to ask. */
            if ((pw->alive != 0u) && (pw->idle_wait > last_wait[p]) &&
                (pw->explore_state == (uint8_t)EXPLORE_OUT) &&
                (pw->idle_dst >= 0)) {
                picks++;
                if (!conn_reachable((int)pw->tile, (int)pw->idle_dst)) { bad++; }
            }
            last_wait[p] = pw->idle_wait;
        }
    }
    if (picks == 0) {
        return fail("walk: no explorer picked anywhere -- the check below "
                    "would prove nothing");
    }
    if (bad != 0) {
        (void)printf("      walk: %d of %d picks unreachable\n", bad, picks);
        return fail("walk: an explorer was sent to ground he cannot reach, "
                    "and stands there re-picking it");
    }
    (void)printf("      walk: %d explore picks, every one reachable\n", picks);
    return 0;
}

/* THE ORDER IS FOR THE DAY, AND SOMEBODY SAYS WHO ISN'T BACK. An order left
 * standing sent an idle man across a channel two days later, where he was cut
 * off and died of thirst without a word to the player. */
static int order_ends_at_sunset(void)
{
    static world_t w;
    static sim_t   s;
    sim_profile_t  prof;
    sim_event_t    ev;
    int            told_far  = 0;
    int            told_near = 0;
    int32_t        far_tile  = -1;
    int            i;

    arena_reset();
    if (!world_init(&w, 1u)) { return fail("sunset: world_init"); }
    if (!conn_init() || !path_init() || !chron_init()) {
        return fail("sunset: conn/path/chron did not allocate");
    }
    worldgen_build(&w);
    conn_rebuild(&w);
    if (!sim_init(&s, &w, NULL)) { return fail("sunset: sim_init"); }
    sim_join_all(&s);
    sim_set_leader(&s, 0);
    sim_explore_order(&s);
    (void)memset(&prof, 0, sizeof prof);

    s.tick = (uint32_t)(SIM_SUNSET_TICK - 2);
    sim_tick(&s, &w, &prof);
    if (s.explore == 0u) { return fail("sunset: the order ended before the sun went down"); }
    for (i = 0; i < 3; ++i) { sim_tick(&s, &w, &prof); }
    if (s.explore != 0u) { return fail("sunset: the explore order outlived the day"); }

    /* One stands with the leader, one is put far off. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        int32_t l  = s.pawn[0].tile;
        int     dc = (i % WORLD_W) - (int)(l % WORLD_W);
        int     dr = (i / WORLD_W) - (int)(l / WORLD_W);

        if (((dc * dc) > 1600) && ((dr * dr) < 1600) && world_is_walkable(&w, i)) {
            far_tile = (int32_t)i;
            break;
        }
    }
    if (far_tile < 0) { return fail("sunset: no far tile to stand somebody on"); }
    s.pawn[1].tile = s.pawn[0].tile;
    s.pawn[2].tile = far_tile;
    s.pawn[2].path.len = 0;
    while (sim_events_pop(&s.bus, &ev)) { }
    s.tick = (uint32_t)(SIM_SUNSET_TICK + SIM_NOT_BACK_AFTER - 2);
    for (i = 0; i < 4; ++i) { sim_tick(&s, &w, &prof); }
    while (sim_events_pop(&s.bus, &ev)) {
        if (ev.kind != (uint8_t)SEV_NOT_BACK) { continue; }
        if (ev.pawn == 2) { told_far++; } else { told_near++; }
    }
    if (told_far != 1)  { return fail("sunset: nobody said who wasn't back"); }
    if (told_near != 0) { return fail("sunset: somebody at the fire was called missing"); }
    (void)printf("      the order ends at sunset; the missing one is named once\n");
    return 0;
}

int main(void)
{
    (void)printf("test_explore: the explore order and its wait\n");
    (void)c5_decide_reads_the_tide();
    (void)c5_reissue_clears_a_finished_order();
    (void)explore_picks_are_walkable();
    (void)order_ends_at_sunset();
    if (fails != 0) {
        (void)printf("  test_explore: %d FAILED\n", fails);
        return 1;
    }
    (void)printf("  test_explore: OK\n");
    return 0;
}
