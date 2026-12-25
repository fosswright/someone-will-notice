/* Sim -> game event feed (the "shout" bus).
 *
 * The sim pushes events as they happen; the game drains them once per frame
 * and decides what the leader hears (earshot), what is shown, what sounds.
 * The sim knows nothing about hearing, text or audio. Integer-only; not saved
 * (events are transient; anything durable goes to the chronicle).
 *
 * CONTRACT shared by the sim, alerts and UI engineers. Add kinds at the end;
 * never renumber.
 */
#ifndef TW_EVENTS_H
#define TW_EVENTS_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    SEV_NONE = 0,
    SEV_WATER_AT_FEET,   /* pawn: water reached my tile while the tide rises */
    SEV_CUT_OFF,         /* pawn: no dry path to safe ground (critical) */
    SEV_DROWNED,         /* pawn died; other = metres under (critical) */
    SEV_STOCKPILE_FULL,  /* pawn: tried to haul, no room */
    SEV_CAMP_BEGUN,      /* blueprint placed; tile = camp centre */
    SEV_CAMP_DONE,       /* camp finished; tile = camp centre; pawn = finisher or -1 */
    SEV_TIDE_TURNING,    /* high water passed, now falling; pawn = -1 */
    SEV_HIGH_GROUND,     /* pawn reached safe ground after the bell */
    SEV_RALLIED,         /* pawn joined the colony (was a stranger) */
    SEV_FIRST_WOOD,      /* pawn produced the colony's first wood */
    SEV_FIRST_STONE,     /* pawn produced the colony's first stone */
    SEV_LEADER_DIED,     /* pawn = leader index at death; SEV_SUCCEEDED follows if anyone is left */
    SEV_COLONY_FELL,     /* every found person dead: the run is over */
    SEV_SPRING_SURVIVED, /* slice goal reached */
    SEV_SPLASH,          /* pawn stepped from dry into water (audio only) */
    SEV_WORK_HIT,        /* pawn struck work; other = job kind (audio only) */
    SEV_HIGH_TIDE,       /* high water reached; pawn = -1 (autosave hook) */
    SEV_SEA_LEARNED,     /* the colony has learned the sea: the tide gauge shows; pawn = leader */
    SEV_NEED_MATERIAL,   /* the camp waits on a material nobody is getting; other = ITEM_* */
    SEV_FLATS_OUT,       /* the ebb gives back the clay beds; tile = one near the leader, other = count */
    SEV_FOUND_STRANGER,  /* pawn = the colonist who saw them, other = stranger index, tile = stranger's tile */
    SEV_WAY_HOME_CLOSING,/* the rising tide will cut this pawn's way home at its next step; other = ticks to it */
    SEV_SEA_TOOK,        /* flooded ground lost items to the sea; other = ITEM_*, tile = where, pawn = nearest colonist */
    SEV_FIRST_CLAY,      /* the colony's first clay; other = amount */
    SEV_FIRST_REED,      /* the colony's first reed; other = amount */
    SEV_NEED_LOW,        /* pawn: a need is low (below SIM_NEED_LOW); other = NEED_* */
    SEV_NEED_FAILING,    /* pawn: a need is empty; it dies if it stays so; other = NEED_* */
    SEV_DIED_OF_NEED,    /* pawn died of an empty need; other = NEED_* (critical) */
    SEV_DISCOVERED,      /* a find went into the record; tile = where, other = 1 if hearsay */
    /* the colony learned one more thing about the tide by watching it.
     * other = the SIM_TIDE_* stage just reached. SEV_SEA_LEARNED above is
     * still pushed for the last stage, so nothing that listened for it
     * stopped hearing it. */
    SEV_TIDE_LEARNED,
    /* a watched high water beat the mark. The mark is provisional
     * and this is the sea saying so. other = the new mark's band. */
    SEV_MARK_BEATEN,
    /* The tide pole. tile = where it stands.
     * POLE_BEGUN  the blueprint was sited.
     * POLE_UP     it stands; the colony can read the water now.
     * POLE_LOST   the sea took it, and the reading is gone with it. */
    SEV_POLE_BEGUN,
    SEV_POLE_UP,
    SEV_POLE_LOST,
    /* The colony knows enough of the island it woke on to name it.
     * Once per run; tile = where the leader stood. */
    SEV_SHORE_NAMED,
    /* THE FIRE. tile = where it burns.
     * FIRE_LIT      a fire was lit; the colony has warmth and a hot meal.
     * FIRE_OUT      its wood ran out.
     * FIRE_DROWNED  the water reached it. */
    SEV_FIRE_LIT,
    SEV_FIRE_OUT,
    SEV_FIRE_DROWNED,
    /* TALK AT THE FIRE: pawn = who spoke, other = the line
     * (the text table, in order); tile = where they sat. A REPLY
     * is the one answer, from somebody else at the fire, to that same line. */
    SEV_FIRE_REMARK,
    SEV_FIRE_REPLY,
    /* THE LEADER DIED AND SOMEONE ELSE LEADS NOW. pawn = the new
     * leader, other = the one who died, tile = where the new leader stands. */
    SEV_SUCCEEDED,
    /* THE HEARTH ASKS FOR ITSELF: it holds under SIM_HEARTH_LOW_WOOD,
     * no tree is marked and no wood is to hand or coming. pawn = who says it,
     * other = ITEM_WOOD. Repeated every SIM_NEED_TELL_EVERY while that holds. */
    SEV_HEARTH_LOW,
    /* The colony has watched long enough to notice that high water drifts
     * against the day. Once per run; never where the cycle divides the day.
     * tile = where the leader stood. */
    SEV_TIDE_LATER,
    /* THE WINDBREAK. tile = the camp's centre; pawn = who began or finished it.
     * SCREEN_WANTED is a colonist seeing the wind at the hearth. */
    SEV_SCREEN_WANTED,
    SEV_SCREEN_BEGUN,
    SEV_SCREEN_UP,
    /* THE STORM. SIGN is a colonist reading the evening before one, other =
     * which sign; BLOWS the wind's start; FIRE_OUT a fire it put out, other =
     * 1 for the camp's; PASSED the first light after it, other = the living. */
    SEV_STORM_SIGN,
    SEV_STORM_BLOWS,
    SEV_STORM_FIRE_OUT,
    SEV_STORM_PASSED,
    /* After dark, or at waking, a colonist is still far from camp. pawn = who,
     * tile = where they are, other = how many more are, on the first; -1 on the rest. */
    SEV_NOT_BACK,
    SEV_KIND_COUNT
} sim_event_kind_t;

typedef struct {
    uint32_t tick;   /* sim tick it happened on */
    int32_t  tile;   /* world tile index where it happened, -1 if none */
    int16_t  pawn;   /* pawn index, -1 if none */
    int16_t  other;  /* kind-specific (see above) */
    uint8_t  kind;   /* sim_event_kind_t */
} sim_event_t;

#define SIM_EVENT_CAP 64  /* ring; oldest dropped on overflow */

typedef struct {
    sim_event_t ev[SIM_EVENT_CAP];
    uint32_t    head;   /* next write */
    uint32_t    tail;   /* next read */
    uint32_t    dropped;
} sim_events_t;

/* Implemented in src/sim/events.c by the sim engineer. */
void sim_events_reset(sim_events_t *q);
void sim_events_push(sim_events_t *q, uint32_t tick, uint8_t kind,
                     int16_t pawn, int32_t tile, int16_t other);
bool sim_events_pop(sim_events_t *q, sim_event_t *out);

#endif
