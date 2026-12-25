#include "events.h"

void sim_events_reset(sim_events_t *q)
{
    q->head = 0;
    q->tail = 0;
    q->dropped = 0;
}

void sim_events_push(sim_events_t *q, uint32_t tick, uint8_t kind,
                     int16_t pawn, int32_t tile, int16_t other)
{
    if (q->head - q->tail >= SIM_EVENT_CAP) {  /* full: drop the oldest */
        q->tail++;
        q->dropped++;
    }
    sim_event_t *e = &q->ev[q->head % SIM_EVENT_CAP];
    e->tick = tick;
    e->kind = kind;
    e->pawn = pawn;
    e->tile = tile;
    e->other = other;
    q->head++;
}

bool sim_events_pop(sim_events_t *q, sim_event_t *out)
{
    if (q->tail == q->head)
        return false;
    *out = q->ev[q->tail % SIM_EVENT_CAP];
    q->tail++;
    return true;
}
