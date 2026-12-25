/* THE NIGHT'S STORY.
 *
 * After dark, at a lit fire, the leader may sit down with one person, and
 * they tell the next of the SIM_TALE_NIGHTS parts of where they came from.
 * One person a night: with two at the fire he chooses, and the one not chosen
 * may not see another. The words are the game layer's (content/text.md
 * section 14, by origin); this file holds who will talk, and when.
 *
 * TALK COMES AFTER THE DAY'S SURVIVAL: with one of the first of us
 * still out there nobody sits, and somebody parched, starving or dead on
 * their feet says so instead. The day's work is what buys the evening.
 *
 * ALONE AT THE FIRE the leader has a story too: with nobody else up he may sit
 * by himself, and it is the next part of his own. It is the night's one, it
 * waits for nobody who is lost, and no record is made, since nobody heard it.
 *
 * Nothing here moves by itself. A run where nobody sits is the run it was. */

#include <string.h>

#include "chron.h"
#include "sim.h"

static uint16_t night_of(const sim_t *sim)
{
    return (uint16_t)(((sim->tick + SIM_DAY_TICKS - SIM_SUNSET_TICK) / SIM_DAY_TICKS) + 1u);
}

static int up_at_the_fire(const sim_t *sim, int p)
{
    const pawn_t *pw = &sim->pawn[p];

    return (pw->alive != 0u) && (pw->joined != 0u) &&
           (pw->need_act != (uint8_t)NEED_ACT_SLEEP) && sim_at_fire(sim, pw->tile);
}

static int alone_at_the_fire(const sim_t *sim)
{
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        if ((p != sim->leader) && up_at_the_fire(sim, p)) { return 0; }
    }
    return 1;
}

static int one_missing(const sim_t *sim)
{
    int p;

    for (p = 0; (p < SIM_COLONY_PAWNS) && (p < sim->pawn_n); ++p) {
        if ((sim->pawn[p].alive != 0u) && (sim->pawn[p].joined == 0u)) { return 1; }
    }
    return 0;
}

int sim_tale_state(const sim_t *sim, const world_t *world, int p)
{
    const pawn_t *pw;

    if ((p < 0) || (p >= sim->pawn_n) || (sim->leader < 0) ||
        (sim->run_over != 0u) || (sim_is_fireside_hours(sim) == 0) ||
        !up_at_the_fire(sim, p) || !up_at_the_fire(sim, sim->leader)) {
        return TALE_NONE;
    }
    if ((p == sim->leader) && (alone_at_the_fire(sim) == 0)) { return TALE_NONE; }
    if (sim->tale[p] >= (uint8_t)SIM_TALE_NIGHTS) { return TALE_ALL_TOLD; }
    if (sim->tale_night == night_of(sim))         { return TALE_TOLD_TONIGHT; }
    if (sim_storm_blowing(world))                 { return TALE_STORM; }
    if ((p != sim->leader) && (one_missing(sim) != 0))                         { return TALE_MISSING; }
    pw = &sim->pawn[p];
    if (pw->need[NEED_THIRST] < (uint16_t)SIM_NEED_LOW) { return TALE_THIRSTY; }
    if (pw->need[NEED_HUNGER] < (uint16_t)SIM_NEED_LOW) { return TALE_HUNGRY; }
    if (pw->need[NEED_REST]   < (uint16_t)SIM_NEED_LOW) { return TALE_TIRED; }
    return TALE_OPEN;
}

int sim_tale_tell(sim_t *sim, const world_t *world, int p)
{
    chron_event_t ev;
    int           part;

    if (sim_tale_state(sim, world, p) != TALE_OPEN) { return -1; }
    part = (int)sim->tale[p];
    sim->tale[p]    = (uint8_t)(part + 1);
    sim->tale_night = night_of(sim);
    if (p == sim->leader) { return part; }
    (void)memset(&ev, 0, sizeof ev);
    ev.tick      = sim->tick;
    ev.type      = (uint8_t)EV_TALE;
    ev.magnitude = (int16_t)part;
    ev.place     = (uint16_t)sim->pawn[p].tile;
    ev.actor     = chron_ref_for(ent_key_make(chron_run_ordinal(), sim->pawn[p].id));
    ev.target    = chron_ref_for(ent_key_make(chron_run_ordinal(), sim->pawn[sim->leader].id));
    chron_record(&ev, sim->chron_path);
    return part;
}
