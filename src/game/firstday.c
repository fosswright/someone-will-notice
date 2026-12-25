/* The first day's standing line (firstday.h). */

#include <stdio.h>

#include "firstday.h"
#include "game.h"
#include "text_table.h"

typedef char tw_firstday_lines[(TXT_GOAL_N == FIRSTDAY_GOALS) ? 1 : -1];

#define FD_ALL    ((1u << FIRSTDAY_GOALS) - 1u)
#define FD_UNSEEN (-2)   /* nothing printed since the reset */
#define FD_HELD   (-3)   /* the camp is next but BUILD CAMP is not offered yet */

static unsigned s_met;              /* a bit per goal met */
static int      s_gone;
static int      s_shown = FD_UNSEEN;

void firstday_reset(void)
{
    s_met   = 0u;
    s_gone  = 0;
    s_shown = FD_UNSEEN;
}

/* A loaded game: the goals are not in the save, so they are read back off
 * the colony. The first drink leaves no record; a leader who has seen a seep
 * is taken to have found water. */
void firstday_resume(void)
{
    int k;

    firstday_reset();
    if (g_sim.fire_ever != 0u)                       { s_met |= 1u << FD_FIRE; }
    if (g_sim.camp.state != (uint8_t)CAMP_NONE)      { s_met |= 1u << FD_CAMP; }
    if (sim_colony_found(&g_sim) > 1)                { s_met |= 1u << FD_OTHERS; }
    if (g_sim.leader >= 0) {
        for (k = 0; k < (int)g_world.seep_n; ++k) {
            if (vis_seen(g_world.vis, (int)g_world.seep[k], TW_VIEWER_PAWN(g_sim.leader))) {
                s_met |= 1u << FD_DRINK;
                break;
            }
        }
    }
}

void firstday_event(int kind)
{
    if (kind == (int)SEV_FIRE_LIT)            { s_met |= 1u << FD_FIRE; }
    else if (kind == (int)SEV_CAMP_BEGUN)     { s_met |= 1u << FD_CAMP; }
    else if ((kind == (int)SEV_FOUND_STRANGER) ||
             (kind == (int)SEV_RALLIED))      { s_met |= 1u << FD_OTHERS; }
}

void firstday_drank(void)
{
    s_met |= 1u << FD_DRINK;
}

/* The same test as the dev log's "drink pawn": at the water, drinking. */
static int leader_drinking(void)
{
    const pawn_t *pw;

    if (g_sim.leader < 0) { return 0; }
    pw = &g_sim.pawn[g_sim.leader];
    return (pw->alive != 0u) && (pw->need_act == (uint8_t)NEED_ACT_DRINK) &&
           (pw->tile == pw->need_tile);
}

int firstday_goal(void)
{
    int k;

    if (s_gone != 0) { return -1; }
    for (k = 0; k < FIRSTDAY_GOALS; ++k) {
        if ((s_met & (1u << (unsigned)k)) == 0u) { return k; }
    }
    return -1;
}

/* The goal on the plate: the camp's goal waits for the gate, so the line
 * never asks for a verb the menu does not offer. */
static int firstday_shown(void)
{
    int k = firstday_goal();

    if ((k == FD_CAMP) && !sim_camp_gate_open(&g_sim)) { return FD_HELD; }
    return k;
}

const char *firstday_line(void)
{
    int k = firstday_shown();

    return (k >= 0) ? TXT_GOAL[k] : NULL;
}

int firstday_frame(void)
{
    int now;

    if (s_gone == 0) {
        if (leader_drinking()) { s_met |= 1u << FD_DRINK; }
        if ((s_met == FD_ALL) || (g_sim.tick >= FIRSTDAY_END_TICK)) { s_gone = 1; }
    }
    now = firstday_shown();
    if (now == s_shown) { return 0; }
    if (now == FD_HELD) {
        (void)printf("firstday: camp held for the gate at tick %u\n", (unsigned)g_sim.tick);
    } else if (now < 0) {
        (void)printf("firstday: done at tick %u\n", (unsigned)g_sim.tick);
    } else {
        (void)printf("firstday: %d of %d at tick %u\n", now + 1, FIRSTDAY_GOALS,
                     (unsigned)g_sim.tick);
    }
    s_shown = now;
    return 1;
}
