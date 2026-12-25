/* NEW PEOPLE ARRIVING.
 *
 * The founders are one drop; the sending goes on. Once a day, at dawn,
 * the island rolls whether anyone new comes. The odds are the WORLD's rule
 * (the senders' schedule, not this island's weather); the roll is the RUN's,
 * from its own stream keyed on the seed, the island and the day, so it moves
 * no other draw and a save needs only the wait. Where they land is chance
 * alone: the senders do not look, so the colony's island is as likely as
 * any, and nothing here reads the colony, not even a lone survivor.
 *
 * Feeds: the roster (a new unfound stranger), the chronicle (only once
 * the colony learns of them). Fed by: the day clock, the season (the landing
 * season is quiet), the site's dry ground. Slots: new rows in
 * SIM_ARRIVALS; a storm-season weight for wreckage; origins dealt to
 * newcomers; the colony's assent to a stranger. */

#include <string.h>

#include "sim.h"

/* THE ARRIVALS TABLE. Founders and the first drop's wakers are the run's
 * start and not rows; drifters (needs travel) and the born (needs age) are
 * later rows. The wreck survivor is never rolled here: it comes only with
 * a crashed ship's wreckage (wreck.c), at the strandline, alive at this
 * row's odds. */
const sim_arrival_row_t SIM_ARRIVALS[SIM_ARRIVE_KIND_COUNT] = {
    /* name            where                      min max built weight alive */
    { "founders",      SIM_ARRIVE_AT_DRY_GROUND,  0u, 0u, 0u,   0u,    1000u },
    /* 1-3, never more than the founders (CHOSEN). */
    { "fresh drop",    SIM_ARRIVE_AT_DRY_GROUND,  1u, 3u, 1u,   1000u, 1000u },
    { "wreck survivor", SIM_ARRIVE_AT_STRANDLINE, 1u, 1u, 0u,   0u,    100u  }
};

/* The stream's sequence. worldgen is 54, grades 79; this is its own. */
#define ARRIVAL_RNG_SEQ 131uLL

static void arrival_stream(rng_t *r, uint32_t seed, uint16_t island, uint32_t day)
{
    rng_seed(r, ((uint64_t)day << 32) | (uint64_t)seed,
             ARRIVAL_RNG_SEQ + ((uint64_t)island << 8));
}

uint32_t sim_arrival_odds(uint32_t run_day, uint32_t wait)
{
    uint32_t pm;

    if (run_day < SIM_SEASON_DAYS) { return 0u; }   /* the landing season */
    if (wait >= (1000u / SIM_ARRIVAL_ODDS_STEP) + 1u) { return 1000u; }
    pm = wait * SIM_ARRIVAL_ODDS_STEP;
    return (pm > 1000u) ? 1000u : pm;
}

/* The roll off an open stream, leaving it positioned for placement. */
static int roll_on(rng_t *r, uint32_t run_day, uint32_t wait, int *people)
{
    uint32_t odds = sim_arrival_odds(run_day, wait);
    uint32_t total = 0u;
    uint32_t pick;
    int      k;
    const sim_arrival_row_t *row;

    *people = 0;
    if (odds == 0u)                      { return SIM_ARRIVE_NONE; }
    if (rng_below(r, 1000u) >= odds)     { return SIM_ARRIVE_NONE; }
    for (k = 1; k < (int)SIM_ARRIVE_KIND_COUNT; ++k) {
        if (SIM_ARRIVALS[k].built != 0u) { total += SIM_ARRIVALS[k].weight; }
    }
    if (total == 0u) { return SIM_ARRIVE_NONE; }
    pick = rng_below(r, total);
    for (k = 1; k < (int)SIM_ARRIVE_KIND_COUNT; ++k) {
        if (SIM_ARRIVALS[k].built == 0u)     { continue; }
        if (pick < SIM_ARRIVALS[k].weight)   { break; }
        pick -= SIM_ARRIVALS[k].weight;
    }
    if (k >= (int)SIM_ARRIVE_KIND_COUNT) { return SIM_ARRIVE_NONE; }
    row = &SIM_ARRIVALS[k];
    *people = (int)row->batch_min +
              (int)rng_below(r, (uint32_t)(row->batch_max - row->batch_min) + 1u);
    return k;
}

int sim_arrival_roll(uint32_t seed, uint16_t island, uint32_t run_day,
                     uint32_t wait, int *people)
{
    rng_t r;

    arrival_stream(&r, seed, island, run_day);
    return roll_on(&r, run_day, wait, people);
}

static int cheb(int32_t a, int32_t b)
{
    int dc = ((int)a % WORLD_W) - ((int)b % WORLD_W);
    int dr = ((int)a / WORLD_W) - ((int)b / WORLD_W);

    if (dc < 0) { dc = -dc; }
    if (dr < 0) { dr = -dr; }
    return (dc > dr) ? dc : dr;
}

/* Dry ground a newcomer can wake on: open floor above the spring high
 * (`high`), nobody on it, and `sep` from the rest of its batch. */
static int landable(const sim_t *sim, const world_t *world, int i, int high,
                    const int32_t *batch, int nb, int sep)
{
    int p;

    if (world->kind[i] != (uint8_t)K_FLOOR)   { return 0; }
    if (!world_is_walkable(world, i))         { return 0; }
    if (high && ((unsigned)world_band(world, i) < (unsigned)world->site.tide_bands + 1u)) {
        return 0;
    }
    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim->pawn[p].tile == (int32_t)i) { return 0; }
    }
    for (p = 0; p < nb; ++p) {
        if (cheb(batch[p], (int32_t)i) < sep) { return 0; }
    }
    return 1;
}

/* A tile by chance alone among the landable ones; -1 if there are none.
 * Relaxes the scatter, then the height, as the founders' ladder does. */
static int32_t land_tile(const sim_t *sim, const world_t *world, rng_t *r,
                         const int32_t *batch, int nb)
{
    static const int LADDER[3][2] = { { 1, SIM_ARRIVAL_SCATTER }, { 1, 1 }, { 0, 1 } };
    int step;

    for (step = 0; step < 3; ++step) {
        int      high = LADDER[step][0];
        int      sep  = LADDER[step][1];
        uint32_t n = 0u;
        uint32_t pick;
        int      i;

        for (i = 0; i < WORLD_CELLS; ++i) {
            if (landable(sim, world, i, high, batch, nb, sep)) { n++; }
        }
        if (n == 0u) { continue; }
        pick = rng_below(r, n);
        for (i = 0; i < WORLD_CELLS; ++i) {
            if (!landable(sim, world, i, high, batch, nb, sep)) { continue; }
            if (pick == 0u) { return (int32_t)i; }
            pick--;
        }
    }
    return -1;
}

void sim_arrival_tick(sim_t *sim, world_t *world)
{
    uint32_t day;
    int32_t  batch[8];
    rng_t    r;
    int      kind;
    int      people;
    int      k;

    if ((sim->tick == 0u) || ((sim->tick % SIM_DAY_TICKS) != 0u)) { return; }
    day = sim->tick / SIM_DAY_TICKS;
    if (day < SIM_SEASON_DAYS) { return; }   /* the clock starts after landing */
    if (sim->arr_wait < 0xFFFFu) { sim->arr_wait++; }
    arrival_stream(&r, world->seed, world->over.home, day);
    kind = roll_on(&r, day, sim->arr_wait, &people);
    if (kind == SIM_ARRIVE_NONE) { return; }
    sim->arr_wait = 0u;
    sim->arr_count++;
    if (people > (int)(sizeof batch / sizeof batch[0])) {
        people = (int)(sizeof batch / sizeof batch[0]);
    }
    for (k = 0; k < people; ++k) {
        int32_t t = land_tile(sim, world, &r, batch, k);
        int     p;

        p = (t < 0) ? -1 : sim_wake_pawn(sim, world, t);
        if (p < 0) { sim->arr_unhoused++; batch[k] = -1; continue; }
        batch[k] = t;
        sim->pawn[p].arrived = (uint8_t)kind;
    }
}

int sim_pawn_arrival(const sim_t *sim, int p)
{
    if ((p < 0) || (p >= SIM_MAX_PAWNS)) { return SIM_ARRIVE_NONE; }
    return (int)(sim->pawn[p].arrived & SIM_ARRIVE_KIND_MASK);
}

int sim_arrival_unlearned(const sim_t *sim, int p)
{
    if ((p < 0) || (p >= SIM_MAX_PAWNS)) { return 0; }
    return (sim_pawn_arrival(sim, p) != SIM_ARRIVE_NONE) &&
           ((sim->pawn[p].arrived & SIM_ARRIVE_LEARNED) == 0u);
}

void sim_arrival_learn(sim_t *sim, int p, int who)
{
    chron_event_t ev;

    if (!sim_arrival_unlearned(sim, p)) { return; }
    sim->pawn[p].arrived = (uint8_t)(sim->pawn[p].arrived | SIM_ARRIVE_LEARNED);
    (void)memset(&ev, 0, sizeof ev);
    ev.tick      = sim->tick;
    ev.type      = (uint8_t)EV_ARRIVED;
    ev.magnitude = (int16_t)sim_pawn_arrival(sim, p);
    ev.place     = (uint16_t)sim->pawn[p].wake_tile;
    ev.actor     = chron_ref_for(ent_key_make(chron_run_ordinal(), sim->pawn[p].id));
    if ((who >= 0) && (who < SIM_MAX_PAWNS)) {
        ev.target = chron_ref_for(ent_key_make(chron_run_ordinal(), sim->pawn[who].id));
    }
    chron_record(&ev, sim->chron_path);
    sim->events++;
}
