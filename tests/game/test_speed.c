/* THE PLAYER'S SPEEDS ARE 1x, 2x AND 4x. 16x GOES.
 *
 * 16x was too fast to steer by; 2 and 4 are the useful range. `global_keys` is
 * the only place a button reaches `g_speed` (input.c), so this asserts the X
 * cycle a player can actually press never lands anywhere but {1, 2, 4} -- and
 * that `g_speed_max` (the dev-only fast-forward's ceiling, lifted only by
 * `--dev-fast-forward` in main.c, never by a key) stays at 4 unless raised. */

#include <stdio.h>

#include "firstday.h"
#include "game.h"
#include "sim.h"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)fprintf(stderr, "    FAIL: %s\n", what); fails++; }
}

/* One X press, edge-triggered the way a real frame reports it. */
static void press_x(void)
{
    (void)global_keys(TW_BTN_X);
}

static void t_player_cycle(void)
{
    int seen[8];
    int i;

    check(g_speed_max == 4, "speed: the player's ceiling is 4x until a dev flag lifts it");

    g_speed = 1;
    for (i = 0; i < 8; ++i) {
        press_x();
        seen[i] = g_speed;
    }
    /* 1 -> 2 -> 4 -> 1 -> 2 -> 4 -> 1 -> 2, twice round the cycle. */
    check(seen[0] == 2, "speed: X from 1x goes to 2x");
    check(seen[1] == 4, "speed: X from 2x goes to 4x");
    check(seen[2] == 1, "speed: X from 4x wraps to 1x (16x is unreachable)");
    check(seen[3] == 2, "speed: the cycle repeats: 1x -> 2x");
    check(seen[4] == 4, "speed: the cycle repeats: 2x -> 4x");
    check(seen[5] == 1, "speed: the cycle repeats: 4x -> 1x");
    for (i = 0; i < 8; ++i) {
        check((seen[i] == 1) || (seen[i] == 2) || (seen[i] == 4),
              "speed: every player-reached value is 1, 2 or 4 -- never 16");
    }
}

/* `g_speed_max` is what the dev-only fast-forward raises (main.c, behind
 * `--dev-fast-forward`); no button does. With it raised, the same X cycle
 * gains the one extra step and still returns to 1x. */
/* The first day is capped at 2x while its line is up, and the cycle is
 * whole again once it is gone. */
static void t_first_day_cap(void)
{
    g_speed_max = 4;
    g_sim.tick  = 0u;
    firstday_reset();
    check(firstday_goal() >= 0, "speed cap: the first-day line is up on a new world");
    g_speed = 1;
    press_x(); check(g_speed == 2, "speed cap: X from 1x goes to 2x");
    press_x(); check(g_speed == 1, "speed cap: X from 2x wraps to 1x while the line is up");
    g_sim.tick = SIM_DAY_TICKS;
    (void)firstday_frame();
    check(firstday_goal() < 0, "speed cap: the second dawn ends the line");
    g_speed = 1;
    press_x(); press_x();
    check(g_speed == 4, "speed cap: the whole cycle is back once the line is gone");
    g_sim.tick = 0u;
}

/* A loaded game reads the goals already met back off the colony: with a fire
 * lit and a camp begun, the first drink leaves the others as the goal, not
 * the fire. */
static void t_first_day_resume(void)
{
    pawn_t *pw = &g_sim.pawn[0];

    g_sim.tick = 0u;
    g_sim.leader = 0;
    g_sim.fire_ever = 1u;
    g_sim.camp.state = (uint8_t)CAMP_BLUEPRINT;
    firstday_resume();
    check(firstday_goal() == 0, "resume: water is still the goal when no seep was seen");
    pw->alive = 1u;
    pw->need_act = (uint8_t)NEED_ACT_DRINK;
    pw->need_tile = pw->tile;
    (void)firstday_frame();
    check(firstday_goal() == 2, "resume: the fire and the camp stay met, the others are next");
    pw->alive = 0u;
    pw->need_act = 0u;
    g_sim.fire_ever = 0u;
    g_sim.camp.state = (uint8_t)CAMP_NONE;
    firstday_reset();
    g_sim.tick = SIM_DAY_TICKS;
    (void)firstday_frame();
    g_sim.tick = 0u;
}

static void t_dev_ceiling_lifted(void)
{
    g_speed_max = 16;
    g_speed     = 1;
    press_x(); check(g_speed == 2,  "speed: dev ceiling: 1x -> 2x unchanged");
    press_x(); check(g_speed == 4,  "speed: dev ceiling: 2x -> 4x unchanged");
    press_x(); check(g_speed == 16, "speed: dev ceiling: 4x -> 16x only once it is raised");
    press_x(); check(g_speed == 1,  "speed: dev ceiling: 16x wraps back to 1x");
    g_speed_max = 4;   /* leave globals as the player would find them */
}

int main(void)
{
    (void)fprintf(stderr, "  test_speed\n");
    /* The player's cycle is asserted with the first-day line gone; the cap
     * while it is up has its own case. */
    g_sim.tick = SIM_DAY_TICKS;
    (void)firstday_frame();
    t_player_cycle();
    t_first_day_cap();
    t_first_day_resume();
    t_dev_ceiling_lifted();
    if (fails != 0) {
        (void)fprintf(stderr, "  test_speed: %d failed\n", fails);
        return 1;
    }
    return 0;
}
