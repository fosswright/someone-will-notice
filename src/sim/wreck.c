/* WRECKAGE: MADE THINGS THE SEA RARELY BRINGS IN.
 *
 * Natural wrack is the rule (driftwood, weed). Rarely, something made comes
 * ashore: from an earlier colony that failed, or from a drop ship that
 * crashed at sea. Once a day, at dawn, the island rolls whether a wreck is
 * on its way; the next high tide brings it in at the strandline. The odds
 * are the WORLD's (the world's past, the senders' carelessness); the ground
 * it lands on is the SITE's (its strandline); the roll and the pieces are
 * the RUN's, from their own stream, so nothing else moves.
 *
 * A piece is found when a colonist comes within sight of it; then the
 * chronicle writes it, and it becomes the fire's topic. It is never picked
 * up and never counts as stock: it carries meaning, not use.
 *
 * Feeds: the chronicle (EV_WRECKAGE), the fire's talk (the last found piece),
 * the roster (rarely, a survivor of a crashed ship wakes as a stranger).
 * Fed by: the day clock, the tide's high-water turn, the site's strandline.
 * Slots: technology rows (a kind with a step of know-how, `tech`); a
 * storm-season weight on the odds; a site weight for how exposed a coast is
 * to the open sea; the name on a tag and the stencilled word from `mark`;
 * rites for a body. */

#include <string.h>

#include "chron.h"
#include "sim.h"
#include "sim_slice.h"
#include "tide.h"

/* THE SOURCES. A crashed ship can bring someone ashore alive, rarely: the
 * arrivals table's wreck-survivor row says how rarely. An old colony's
 * people are long dead; it brings only what they made. */
const sim_wreck_source_row_t SIM_WRECK_SOURCES[SIM_WRECK_SRC_COUNT] = {
    /* name              weight min max survivor */
    { "none",            0u,    0u, 0u, (uint8_t)SIM_ARRIVE_NONE },
    { "a failed colony", 1u,    1u, 2u, (uint8_t)SIM_ARRIVE_NONE },
    { "a drop ship",     1u,    1u, 3u, (uint8_t)SIM_ARRIVE_WRECK_SURVIVOR }
};

#define FROM_COLONY (1u << SIM_WRECK_SRC_COLONY)
#define FROM_SHIP   (1u << SIM_WRECK_SRC_SHIP)

/* THE KINDS. Weights are CHOSEN: a ship's wreck is mostly bodies and
 * wreckage; a colony's, what lasts in the sea. */
const sim_wreck_kind_row_t SIM_WRECK_KINDS[SIM_WRECK_KIND_COUNT] = {
    /* name            sources                  tech weight */
    { "nothing",       0u,                      0u,  0u },
    { "a name tag",    FROM_SHIP,               0u,  3u },
    { "a shoe",        FROM_SHIP | FROM_COLONY, 0u,  3u },
    { "a crate part",  FROM_SHIP,               0u,  3u },
    { "a body",        FROM_SHIP,               0u,  4u },
    { "a tally post",  FROM_COLONY,             0u,  3u }
};

/* The streams' sequences: the dawn roll and the landing. Arrivals is 131. */
#define WRECK_RNG_SEQ 137uLL
#define LAND_RNG_SEQ  139uLL

static void wreck_stream(rng_t *r, uint32_t seed, uint16_t island, uint32_t key,
                         uint64_t seq)
{
    rng_seed(r, ((uint64_t)key << 32) | (uint64_t)seed, seq + ((uint64_t)island << 8));
}

uint32_t sim_wreck_odds(uint32_t run_day, uint32_t wait)
{
    if (run_day < SIM_WRECK_QUIET_DAYS)                    { return 0u; }
    if (wait >= (1000u / SIM_WRECK_ODDS_STEP) + 1u)        { return 1000u; }
    return (wait * SIM_WRECK_ODDS_STEP > 1000u) ? 1000u : wait * SIM_WRECK_ODDS_STEP;
}

int sim_wreck_roll(uint32_t seed, uint16_t island, uint32_t run_day, uint32_t wait)
{
    rng_t    r;
    uint32_t odds = sim_wreck_odds(run_day, wait);
    uint32_t total = 0u;
    uint32_t pick;
    int      s;

    if (odds == 0u) { return SIM_WRECK_SRC_NONE; }
    wreck_stream(&r, seed, island, run_day, WRECK_RNG_SEQ);
    if (rng_below(&r, 1000u) >= odds) { return SIM_WRECK_SRC_NONE; }
    for (s = 1; s < (int)SIM_WRECK_SRC_COUNT; ++s) { total += SIM_WRECK_SOURCES[s].weight; }
    if (total == 0u) { return SIM_WRECK_SRC_NONE; }
    pick = rng_below(&r, total);
    for (s = 1; s < (int)SIM_WRECK_SRC_COUNT; ++s) {
        if (pick < SIM_WRECK_SOURCES[s].weight) { return s; }
        pick -= SIM_WRECK_SOURCES[s].weight;
    }
    return SIM_WRECK_SRC_NONE;
}

static int pick_kind(rng_t *r, int source)
{
    uint32_t total = 0u;
    uint32_t pick;
    int      k;

    for (k = 1; k < (int)SIM_WRECK_KIND_COUNT; ++k) {
        if ((SIM_WRECK_KINDS[k].sources & (1u << source)) != 0u) {
            total += SIM_WRECK_KINDS[k].weight;
        }
    }
    if (total == 0u) { return SIM_WRECK_NONE; }
    pick = rng_below(r, total);
    for (k = 1; k < (int)SIM_WRECK_KIND_COUNT; ++k) {
        if ((SIM_WRECK_KINDS[k].sources & (1u << source)) == 0u) { continue; }
        if (pick < SIM_WRECK_KINDS[k].weight) { return k; }
        pick -= SIM_WRECK_KINDS[k].weight;
    }
    return SIM_WRECK_NONE;
}

static int cheb(int32_t a, int32_t b)
{
    int dc = ((int)a % WORLD_W) - ((int)b % WORLD_W);
    int dr = ((int)a / WORLD_W) - ((int)b / WORLD_W);

    if (dc < 0) { dc = -dc; }
    if (dr < 0) { dr = -dr; }
    return (dc > dr) ? dc : dr;
}

int sim_wreck_at(const sim_t *sim, int32_t tile)
{
    int k;

    for (k = 0; k < SIM_WRECK_MAX; ++k) {
        if ((sim->wreck[k].state != 0u) && (sim->wreck[k].tile == tile)) { return k; }
    }
    return -1;
}

int sim_wreck_last_found(const sim_t *sim)
{
    int best = -1;
    int k;

    for (k = 0; k < SIM_WRECK_MAX; ++k) {
        if (sim->wreck[k].state != SIM_WRECK_FOUND) { continue; }
        if ((best < 0) || (sim->wreck[k].found_tick >= sim->wreck[best].found_tick)) { best = k; }
    }
    return best;
}

/* The strandline the way the driftwood reads it: the band the high reached,
 * `up` bands above it when that is all rock and cliff. Open ground with
 * nothing on it, and `sep` from the wreck's other pieces; within `spread`
 * of `near` when there is one. */
static int landable(const sim_t *sim, const world_t *world, int i, unsigned band,
                    int32_t near, const int32_t *placed, int np)
{
    int p;

    if ((unsigned)world_band(world, i) != band)          { return 0; }
    if (!world_is_walkable(world, i))                    { return 0; }
    if (world->prop[i] != (uint8_t)PROP_NONE)            { return 0; }
    if (world->desig[i] != DESIG_NONE)                   { return 0; }
    if (world_items_all(world, i) != 0u)                 { return 0; }
    if (sim_is_camp_tile(sim, (int32_t)i))               { return 0; }
    if (sim_pawn_at(sim, (int32_t)i) >= 0)               { return 0; }
    if (sim_wreck_at(sim, (int32_t)i) >= 0)              { return 0; }
    if ((near >= 0) && (cheb(near, (int32_t)i) > SIM_WRECK_SPREAD)) { return 0; }
    for (p = 0; p < np; ++p) {
        if (cheb(placed[p], (int32_t)i) < SIM_WRECK_SEP) { return 0; }
    }
    return 1;
}

/* A strandline tile by chance alone, the first piece anywhere on the island
 * and the rest near it; -1 if there is none. Up to two bands above the line
 * when the line itself has no open ground. */
static int32_t land_tile(const sim_t *sim, const world_t *world, rng_t *r,
                         int32_t near, const int32_t *placed, int np)
{
    unsigned high = (unsigned)tide_high_waterline(world);
    unsigned up;

    for (up = 0u; up < 3u; ++up) {
        uint32_t n = 0u;
        uint32_t pick;
        int      i;

        for (i = 0; i < WORLD_CELLS; ++i) {
            if (landable(sim, world, i, high + up, near, placed, np)) { n++; }
        }
        if (n == 0u) { continue; }
        pick = rng_below(r, n);
        for (i = 0; i < WORLD_CELLS; ++i) {
            if (!landable(sim, world, i, high + up, near, placed, np)) { continue; }
            if (pick == 0u) { return (int32_t)i; }
            pick--;
        }
    }
    return -1;
}

/* A free slot; else the longest-found piece gives its place up (the record
 * keeps it); else the oldest still lying. */
static int free_slot(const sim_t *sim)
{
    int best = -1;
    int k;

    for (k = 0; k < SIM_WRECK_MAX; ++k) {
        if (sim->wreck[k].state == 0u) { return k; }
    }
    for (k = 0; k < SIM_WRECK_MAX; ++k) {
        if (sim->wreck[k].state != SIM_WRECK_FOUND) { continue; }
        if ((best < 0) || (sim->wreck[k].found_tick < sim->wreck[best].found_tick)) { best = k; }
    }
    if (best >= 0) { return best; }
    for (k = 0; k < SIM_WRECK_MAX; ++k) {
        if ((best < 0) || (sim->wreck[k].land_tick < sim->wreck[best].land_tick)) { best = k; }
    }
    return best;
}

void sim_wreck_land(sim_t *sim, world_t *world)
{
    const sim_wreck_source_row_t *src;
    int32_t placed[8];
    rng_t   r;
    int     source = (int)sim->wreck_pending;
    int     n;
    int     np = 0;
    int     k;

    if ((source <= 0) || (source >= (int)SIM_WRECK_SRC_COUNT)) { sim->wreck_pending = 0u; return; }
    if (sim->run_over != (uint8_t)SIM_RUN_ON) { return; }
    sim->wreck_pending = 0u;
    src = &SIM_WRECK_SOURCES[source];
    wreck_stream(&r, world->seed, world->over.home, sim->tick, LAND_RNG_SEQ);
    n = (int)src->pieces_min +
        (int)rng_below(&r, (uint32_t)(src->pieces_max - src->pieces_min) + 1u);
    if (n > (int)(sizeof placed / sizeof placed[0]) - 1) {
        n = (int)(sizeof placed / sizeof placed[0]) - 1;
    }
    for (k = 0; k < n; ++k) {
        int     kind = pick_kind(&r, source);
        uint16_t mark = (uint16_t)rng_below(&r, 0x10000u);
        int32_t t = land_tile(sim, world, &r, (np > 0) ? placed[0] : -1, placed, np);
        int     slot;

        if ((t < 0) || (kind == SIM_WRECK_NONE)) { sim->wreck_lost++; continue; }
        slot = free_slot(sim);
        (void)memset(&sim->wreck[slot], 0, sizeof sim->wreck[slot]);
        sim->wreck[slot].tile      = t;
        sim->wreck[slot].land_tick = sim->tick;
        sim->wreck[slot].mark      = mark;
        sim->wreck[slot].kind      = (uint8_t)kind;
        sim->wreck[slot].source    = (uint8_t)source;
        sim->wreck[slot].state     = (uint8_t)SIM_WRECK_LYING;
        placed[np++] = t;
    }
    /* RARELY, SOMEONE ALIVE: the survivor row's own odds, on the same
     * stream, waking as a stranger at the line beside what came with them. */
    if ((src->survivor != (uint8_t)SIM_ARRIVE_NONE) &&
        (rng_below(&r, 1000u) < SIM_ARRIVALS[src->survivor].alive_pm)) {
        int32_t t = land_tile(sim, world, &r, (np > 0) ? placed[0] : -1, placed, np);
        int     p = (t < 0) ? -1 : sim_wake_pawn(sim, world, t);

        if (p < 0) {
            sim->arr_unhoused++;
        } else {
            sim->pawn[p].arrived = src->survivor;
            if (sim->arr_count < 0xFFFFu) { sim->arr_count++; }
        }
    }
}

/* A piece is found by sight, by a living colonist; the leader first when
 * he is one of those who see it. */
static void wreck_found(sim_t *sim, world_t *world)
{
    int k;

    if (sim->run_over != (uint8_t)SIM_RUN_ON) { return; }
    for (k = 0; k < SIM_WRECK_MAX; ++k) {
        sim_wreck_piece_t *pc = &sim->wreck[k];
        int                finder = -1;
        int                f;

        if (pc->state != SIM_WRECK_LYING) { continue; }
        for (f = 0; f < sim->pawn_n; ++f) {
            const pawn_t *fw = &sim->pawn[f];

            if ((fw->alive == 0u) || (fw->joined == 0u))       { continue; }
            if ((fw->tile < 0) || (fw->tile >= WORLD_CELLS))    { continue; }
            if (cheb(fw->tile, pc->tile) > world_sight_radius(world, (int)fw->tile)) { continue; }
            if (f == sim->leader) { finder = f; break; }
            if (finder < 0)       { finder = f; }
        }
        if (finder < 0) { continue; }
        pc->state      = (uint8_t)SIM_WRECK_FOUND;
        pc->found_tick = sim->tick;
        sim_chron(sim, (uint8_t)EV_WRECKAGE, finder, -1, pc->tile, (int16_t)pc->kind);
    }
}

void sim_wreck_tick(sim_t *sim, world_t *world)
{
    wreck_found(sim, world);
    if ((sim->tick == 0u) || ((sim->tick % SIM_DAY_TICKS) != 0u)) { return; }
    if (sim->wreck_pending != 0u) { return; }   /* one at sea at a time */
    {
        uint32_t day = sim->tick / SIM_DAY_TICKS;
        int      source;

        if (day < SIM_WRECK_QUIET_DAYS) { return; }
        if (sim->wreck_wait < 0xFFFFu) { sim->wreck_wait++; }
        source = sim_wreck_roll(world->seed, world->over.home, day, sim->wreck_wait);
        if (source == SIM_WRECK_SRC_NONE) { return; }
        sim->wreck_wait    = 0u;
        if (sim->wreck_count < 0xFFFFu) { sim->wreck_count++; }
        sim->wreck_pending = (uint8_t)source;
    }
}
