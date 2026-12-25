#include "tide.h"

#include <string.h>

#include "save.h"
#include "world.h"

static void seed_candidates(tide_t *tide, const world_t *world);
static void push(tide_t *tide, int idx);
static int  step_waterline(tide_t *tide, world_t *world);
static int  claim_around(const tide_t *tide, world_t *world, int idx,
                         uint16_t *got, uint32_t *n_got);
static int  advance_front(tide_t *tide, world_t *world);
static uint8_t target_waterline(const world_t *world);
static uint8_t cycle_high(const world_t *world, uint32_t cycle);
static int  reach_from(const world_t *world, uint8_t waterline, uint8_t *out,
                       int32_t *stack, int top);

/* CAN WATER OCCUPY THIS TILE AT THIS WATERLINE? THE RULE, IN ONE FUNCTION.
 *
 * Submerged means below the waterline AND reachable from open water,
 * and rock is what breaks reachability: walls, dikes, and closed sluice
 * gates break it, so a sealed room stays dry below the line.
 *
 * BOTH CALLERS GO THROUGH HERE, and they did not at first. `claim_around`
 * carried its own copy while `tide_water_reaches` carried another, and the
 * two were separated within an hour of being written: with the rock test
 * deleted from the tide only, the pre-check still reported the
 * pocket SEALED while the tide flooded it. That is `terrain.c` and `tide.c`
 * disagreeing about what water does, reproduced inside one file.
 *
 * Reachability itself is NOT here -- that is the caller's traversal. This is
 * the per-tile predicate the traversal consults. */
int tide_water_can_enter(const world_t *world, int idx, uint8_t waterline)
{
    if (world->kind[idx] == (uint8_t)K_WALL)        { return 0; }
    if (world->kind[idx] == (uint8_t)K_CONSTRUCTED) { return 0; }
    if (world_band(world, idx) >= waterline)              { return 0; }
    return 1;
}

/* The front's seed set: every tile ALREADY submerged, plus open water itself.
 *
 * K_SEA is the boundary condition. Without it a rising tide on a dry map has
 * nothing to spread from and the first sweep would claim nothing, which
 * would pass a count of ticks while submerging zero tiles. */
static void seed_candidates(tide_t *tide, const world_t *world)
{
    int i;

    tide->candidate_n = 0u;
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((world->wet[i] != 0u) || (world->kind[i] == (uint8_t)K_SEA)) {
            push(tide, i);
        }
    }
}

static void push(tide_t *tide, int idx)
{
    if (tide->candidate_n < (uint32_t)WORLD_CELLS) {
        tide->candidates[tide->candidate_n] = (uint16_t)idx;
        tide->candidate_n++;
    }
}

/* LITTLE-ENDIAN BYTE BY BYTE, not a struct copy. A struct write would put
 * padding and host byte order into the file, and the two platforms are ARM and
 * x86 -- which is the divergence a cross-platform check exists to catch,
 * arriving through the save instead. */
static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* SCHEMA 7's SCALAR BLOCK, 24 bytes. Bytes 8..15 keep their schema-6
 * meaning (sweeps, candidate_n) so the 6->7 migration moves nothing that
 * already has a home; byte 4..7 is the PHASE where it was the per-step
 * clock -- both are "ticks into the current unit" and the unit grew from a
 * band step to a cycle; 16..19 is the cycle counter, new; 20..23
 * reserved zero. */
size_t tide_store(const tide_t *tide, uint8_t *out)
{
    uint32_t i;

    out[0] = tide->waterline;
    out[1] = (uint8_t)tide->dir;
    out[2] = tide->sweeping;
    /* RESERVED HERE, WRITTEN BY save_write: byte 3 is the world's fall flag
     * (schema 6). The fall is world state, not tide state,
     * so the tide zeroes the byte and the save layer owns its meaning --
     * two writers at one offset, ordered, each saying why. */
    out[3] = 0u;
    put32(&out[4], tide->phase);
    put32(&out[8], tide->sweeps);
    put32(&out[12], tide->candidate_n);
    put32(&out[16], tide->cycle);
    /* BYTE 20 IS THE EDGE'S WAIT, out of the word that was reserved
     * zero. No schema bump: zero is what every file written before this holds
     * and zero is a legal value -- "the edge may move now". Bytes 21..22 are
     * the moon and are written by `save_write` over this zero. */
    out[20] = tide->edge_wait;
    out[21] = 0u;
    out[22] = 0u;
    out[23] = 0u;
    for (i = 0u; i < tide->candidate_n; ++i) {
        out[SAVE_TIDE_SCALARS + (i * 2u)]      = (uint8_t)(tide->candidates[i] & 0xFFu);
        out[SAVE_TIDE_SCALARS + (i * 2u) + 1u] = (uint8_t)(tide->candidates[i] >> 8);
    }
    return (size_t)SAVE_TIDE_SCALARS + ((size_t)tide->candidate_n * 2u);
}

int tide_load(tide_t *tide, const site_t *site, const uint8_t *in, size_t avail)
{
    uint32_t n;
    uint32_t i;

    if (avail < (size_t)SAVE_TIDE_SCALARS) { return 0; }
    n = get32(&in[12]);
    /* THE LENGTH IS CHECKED AGAINST WHAT IS THERE, not trusted. A slice
     * claiming more entries than the file holds would read past the payload,
     * and a corrupt or truncated save is exactly where that arrives. */
    if (n > (uint32_t)WORLD_CELLS) { return 0; }
    if (avail < ((size_t)SAVE_TIDE_SCALARS + ((size_t)n * 2u))) { return 0; }

    (void)memset(tide, 0, sizeof *tide);
    tide->waterline   = in[0];
    tide->dir         = (int8_t)in[1];
    tide->sweeping    = in[2];
    tide->phase       = get32(&in[4]);
    tide->sweeps      = get32(&in[8]);
    tide->candidate_n = n;
    tide->cycle       = get32(&in[16]);
    tide->edge_wait   = in[20];
    if (tide->edge_wait >= (uint8_t)TIDE_EDGE_TICKS) { tide->edge_wait = 0u; }
    /* A phase at or past the cycle length cannot be produced by tide_tick
     * and would put target_waterline out of its derivation's domain. A
     * corrupt or hand-edited file is refused here, same as a bad length. */
    if (tide->phase >= (uint32_t)site->cycle_ticks) { return 0; }
    for (i = 0u; i < n; ++i) {
        tide->candidates[i] = (uint16_t)((uint16_t)in[SAVE_TIDE_SCALARS + (i * 2u)] |
                              (uint16_t)((uint16_t)in[SAVE_TIDE_SCALARS + (i * 2u) + 1u] << 8));
    }
    return 1;
}

/* THE WATER AS IT STANDS AT THE FIRST DAWN. The moon is new at tick 0 and the
 * phase is already part-way through cycle 0, so that cycle began before the run
 * and holds the new moon: every run still opens inside a spring, and the marks
 * and the moon need no special case. The flood is laid in whole, the state the
 * front would have left, because nobody was there to watch it arrive. */
void tide_init(world_t *world)
{
    uint32_t start = site_tide_start_phase(&world->site);
    int      i;

    (void)memset(&world->tide, 0, sizeof world->tide);
    world->tide.dir = 1;
    if (start == 0u) { return; }
    world->tide.phase = start;
    world->tide.dir   = (start < site_half_ticks(&world->site)) ? 1 : -1;
    world->tide.waterline = target_waterline(world);
    tide_water_reaches(world, world->tide.waterline, world->wet);
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (world->kind[i] == (uint8_t)K_SEA) { world->wet[i] = 0u; }
    }
}

/* THE TWO MARK FUNCTIONS LIVE IN `site.c`.
 *
 * `site_cycle_low` and `site_cycle_high` are pure functions of a RECORD and a
 * cycle number, which lets the gauge, the generator and a test ask the same
 * question the water answers without a running tide, and keeps MIXED's
 * diurnal inequality in one place.
 *
 * Spring lows drop to 0 and spring highs reach the ceiling; ordinary cycles
 * run between the neap marks; the split is binary rather than a gradual
 * envelope, with the same seam for one later. The reasoning for the exact
 * cycle counter, the occasional zone, and why a `sweeps / (2 * ceiling)`
 * proxy was wrong is in `site.c` with the constants it is about. */

/* WHERE THE WATERLINE BELONGS AT THIS PHASE.
 *
 * A cycle starts at its own low, reaches high at half the cycle, and falls
 * to the NEXT cycle's low by the wrap. Band steps are spread evenly across
 * each half, so the step interval is `site_half_ticks` / amplitude -- THE RATE
 * IS DERIVED FROM AMPLITUDE: a spring half spans more bands in the same
 * authored half-period, so its water is FASTER, not slower. (Authoring
 * ticks-per-band would make the bigger tide take longer, which is backwards
 * against the physics.)
 *
 * Integer floor keeps this a staircase: the target advances one band at a
 * time and tide_tick steps toward it one band per sweep. At phase == the
 * half, both halves' formulas give `high`, so there is no gap at
 * the turn; the dwell at each mark is the natural one step interval. */
/* IT TAKES THE WORLD, not the site and the tide. Which marks a
 * cycle runs between depends on the MOON, and the moon is world-scoped -- a
 * site cannot answer "is this a spring" on its own, and the signature
 * says so rather than leaving a caller to remember. */
/* A CYCLE'S HIGH WATER: the moon's, unless a storm holds that cycle higher.
 * Every reader of a high goes through here, so none can miss a surge. */
static uint8_t cycle_high(const world_t *world, uint32_t cycle)
{
    uint8_t high = site_cycle_high(&world->site, cycle, world_moon_at_cycle(world, cycle));

    if ((world->tide.surge_high > high) && (cycle == world->tide.surge_cycle)) {
        high = world->tide.surge_high;
    }
    return high;
}

static uint8_t target_waterline(const world_t *world)
{
    const site_t *site     = &world->site;
    const tide_t *tide     = &world->tide;
    uint32_t  moon_now  = world_moon_at_cycle(world, tide->cycle);
    uint32_t  moon_next = world_moon_at_cycle(world, tide->cycle + 1u);
    uint8_t  low_now  = site_cycle_low(site, tide->cycle, moon_now);
    uint8_t  low_next = site_cycle_low(site, tide->cycle + 1u, moon_next);
    uint8_t  high     = cycle_high(world, tide->cycle);
    uint32_t half     = site_half_ticks(site);

    if (tide->phase <= half) {
        uint32_t rise = (uint32_t)(high - low_now);
        return (uint8_t)((uint32_t)low_now + ((tide->phase * rise) / half));
    }
    {
        uint32_t fall = (uint32_t)(high - low_next);
        return (uint8_t)((uint32_t)high -
                         (((tide->phase - half) * fall) / half));
    }
}

/* One band toward where the schedule says the water belongs. Returns non-zero
 * if this tick completed a sweep -- which a falling step does immediately,
 * having no front.
 *
 * Called only while no front is advancing. A band step landing on top of a
 * front still in flight would leave two in the air and make "one rebuild per
 * sweep" undefined -- so a due step WAITS for the front to empty, and the
 * schedule self-corrects: the target is derived from phase, not from a
 * per-step clock, so a held step is taken on the first clear tick rather
 * than sliding every step after it. `TIDE_EDGE_TICKS`' "too slow" falsifier
 * names the breach from the other side, and `advance_front` drops its pacing
 * the moment a step is due, so the front can never delay the line at all. */
uint8_t tide_high_waterline(const world_t *world)
{
    return cycle_high(world, world->tide.cycle);
}

uint32_t tide_ticks_to_rise(const world_t *world)
{
    const tide_t *tide = &world->tide;
    uint32_t      half = site_half_ticks(&world->site);
    uint32_t      moon = world_moon_at_cycle(world, tide->cycle);
    uint32_t      low  = (uint32_t)site_cycle_low(&world->site, tide->cycle, moon);
    uint32_t      high = (uint32_t)cycle_high(world, tide->cycle);
    uint32_t      want = (uint32_t)tide->waterline + 1u;
    uint32_t      at;

    if ((tide->phase >= half) || (want > high) || (high <= low)) {
        return 0xFFFFFFFFu;
    }
    if (want <= low) { return 0u; }
    /* target_waterline reaches `want` at the first phase with
     * phase * rise >= (want - low) * HALF. */
    at = (((want - low) * half) + (high - low) - 1u) / (high - low);
    return (at > tide->phase) ? (at - tide->phase) : 0u;
}

uint8_t tide_next_high(const world_t *world)
{
    const tide_t *tide = &world->tide;

    return (tide->phase < site_half_ticks(&world->site))
               ? cycle_high(world, tide->cycle)
               : cycle_high(world, tide->cycle + 1u);
}

uint32_t tide_ticks_to_cover(const world_t *world, uint16_t band)
{
    const tide_t *tide  = &world->tide;
    uint32_t      want  = (uint32_t)band + 1u;
    uint32_t      half  = site_half_ticks(&world->site);
    uint32_t      cyc   = (uint32_t)world->site.cycle_ticks;
    /* LOOKING A WHOLE SPRING PERIOD AHEAD, which on a MIXED site is also long
     * enough to see past the lesser of the day's two cycles: the greater one
     * within the period reaches any band a spring reaches. */
    uint32_t      ahead = (uint32_t)world->site.spring_period + 1u;
    uint32_t      c;

    if ((uint32_t)tide->waterline >= want) { return 0u; }
    for (c = 0u; c < ahead; ++c) {
        uint32_t moon = world_moon_at_cycle(world, tide->cycle + c);
        uint32_t low  = (uint32_t)site_cycle_low(&world->site, tide->cycle + c, moon);
        uint32_t high = (uint32_t)cycle_high(world, tide->cycle + c);
        uint32_t at   = 0u;

        if ((want > high) || (high <= low)) { continue; }
        if (want > low) {
            at = (((want - low) * half) + (high - low) - 1u) / (high - low);
        }
        if (c == 0u) {
            if (tide->phase >= half) { continue; }
            return (at > tide->phase) ? (at - tide->phase) : 0u;
        }
        return (cyc - tide->phase) + ((c - 1u) * cyc) + at;
    }
    return 0xFFFFFFFFu;
}

static int step_waterline(tide_t *tide, world_t *world)
{
    uint8_t target = target_waterline(world);
    int     i;

    if (tide->waterline < target) {
        tide->waterline++;
        seed_candidates(tide, world);
        tide->sweeping = 1u;
        return 0;
    }
    if (tide->waterline == target) { return 0; }

    /* A FALLING TIDE DRAINS WHAT THE LINE NO LONGER COVERS, and it is not a
     * front. Water leaving is not water arriving: a tile above the line is dry
     * because nothing holds it up, which is a per-tile predicate with no
     * adjacency in it. A falling tide submerges nothing, so it is not a
     * front.
     *
     * It still costs a rebuild -- draining changes walkability exactly as
     * submerging does -- so it is a sweep and takes the same single call,
     * UNCONDITIONALLY. The rebuild count must equal the number of
     * SWEEPS, not the number of tiles whose state changed, so making the
     * call conditional on a change would break that identity. */
    tide->waterline--;
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((world->wet[i] != 0u) && (world_band(world, i) >= tide->waterline)) {
            world->wet[i] = 0u;
        }
    }
    tide->sweeps++;
    return 1;
}

/* Claim what this frontier tile can reach. Returns non-zero if the tile still
 * has claimable ground beside it and should stay on the frontier. */
static int claim_around(const tide_t *tide, world_t *world, int idx,
                        uint16_t *got, uint32_t *n_got)
{
    int row = idx / WORLD_W;
    int col = idx % WORLD_W;
    int nbr[4];
    int d;
    int kept = 0;

    /* Same guarded form as conn.c's flood fill, deliberately: this is the same
     * traversal over the same connectivity -- room enclosure and tide
     * propagation are one algorithm over one data set. */
    nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
    nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
    nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
    nbr[3] = (col > 0)             ? (idx - 1)       : -1;

    for (d = 0; d < 4; ++d) {
        int nidx = nbr[d];

        if (nidx < 0)                              { continue; }
        if (world->wet[nidx] != 0u)                { continue; }
        if (world->kind[nidx] == (uint8_t)K_SEA)   { continue; }
        /* ROCK STOPS WATER. A tile is submerged if its band is below the
         * waterline AND it is reachable from open water; walls, dikes, and
         * closed sluice gates break reachability, so a sealed room stays dry
         * below the line. Without this test the flood crosses solid rock and
         * no sealed room can stay dry.
         *
         * K_WALL and K_CONSTRUCTED only, matching `terrain.c`'s `is_rock`, so
         * the implementation and the offline analysis tools model water the
         * same way. K_VEIN and K_RUBBLE
         * are NOT rock here: a vein is a converted floor tile (worldgen.c
         * grows them through K_FLOOR), so water reaches ore the same way it
         * reaches the ground the ore sits in. */
        if (tide_water_can_enter(world, nidx, tide->waterline) == 0) { continue; }
        if (*n_got >= (uint32_t)WORLD_CELLS) { kept = 1; break; }

        world->wet[nidx] = 1u;
        /* CLAIMED TILES GO TO A SEPARATE BUFFER, NEVER INTO `front` HERE.
         *
         * Writing them straight into `tide->candidates[write]`
         * while advance_front is still READING that array from `read`, with
         * write starting at 0, lets the first frontier tile processed
         * overwrite the seeds queued behind it. The queue destroys itself
         * mid-pass, yet it still spreads, so it looks like it works while
         * reachable veins are left dry with no error anywhere.
         *
         * Bounded by WORLD_CELLS -- the buffer is a whole RING rather
         * than a per-tick quota, and the append still happens after the
         * frontier has been compacted, which is the part that matters. */
        got[*n_got] = (uint16_t)nidx;
        (*n_got)++;
        kept = 1;
    }
    return kept;
}

/* THE FRONT ADVANCES, rate limited, so a tile can only be claimed once one of
 * its 4-neighbours is already water. Criterion 2's second clause holds BY
 * CONSTRUCTION rather than by a check: there is no path here that submerges a
 * tile away from the boundary. */
static int advance_front(tide_t *tide, world_t *world)
{
    /* ONE RING'S CLAIMS. A file static rather than a stack frame because a
     * ring is up to WORLD_CELLS entries and this runs on a 32 MB handheld;
     * `tide_water_reaches` keeps its traversal stack the same way. It holds
     * nothing between calls. */
    static uint16_t got[WORLD_CELLS];
    uint32_t n_got = 0u;
    uint32_t read = 0u;
    uint32_t write = 0u;
    uint32_t g;

    /* THE EDGE WAITS BETWEEN TILES, AND THAT WAIT IS THE TIDE'S
     * SPEED. `TIDE_EDGE_TICKS` says how long one tile of ground takes; the
     * pass below then claims EVERY tile the water can enter, which is one
     * whole ring, so the line moves a tile everywhere at once rather than
     * running along the shore in queue order.
     *
     * THE PACING NEVER COSTS THE TIDE ITS SCHEDULE, and that is the rule
     * rather than a safeguard. A due band step WAITS for the front to empty
     * (`step_waterline`'s own comment), so a front that cannot keep up would
     * hold the waterline back -- and the period is AUTHORED while the
     * rate is what derives, so a front allowed to delay the line would invert
     * that. The moment `target_waterline` wants a band the line has not
     * reached, the pacing is dropped and the front runs flat out.
     *
     * ON THE ISLANDS MEASURED IT NEVER FIRES: the widest spring sweep on the
     * drop islands of seeds 7, 27 and 7:0 takes 281 ticks against a 375-tick
     * band step. Where it does fire the pop comes back on that island, which
     * is `TIDE_EDGE_TICKS`' "too slow" falsifier arriving where it can be
     * seen rather than as a cycle quietly drifting everywhere. */
    if (tide->edge_wait > 0u) {
        if (target_waterline(world) <= tide->waterline) {
            tide->edge_wait--;
            return 0;
        }
        tide->edge_wait = 0u;
    }

    /* COMPACTION IS SAFE BECAUSE write <= read ALWAYS: each frontier entry
     * read produces at most one entry written back. Newly claimed tiles are
     * held in `got` and appended after this loop, so nothing writes ahead of
     * the read cursor and the queue cannot overwrite itself. */
    while (read < tide->candidate_n) {
        int idx = (int)tide->candidates[read];

        if (claim_around(tide, world, idx, got, &n_got) != 0) {
            tide->candidates[write] = (uint16_t)idx;
            write++;
        }
        read++;
    }

    /* Newly wet tiles join BEHIND everything already queued. Breadth-first,
     * so the order tiles submerge in is distance from open water rather than
     * index order, which the learnable flood order rests on. */
    for (g = 0u; (g < n_got) && (write < (uint32_t)WORLD_CELLS); ++g) {
        tide->candidates[write] = got[g];
        write++;
    }
    tide->candidate_n = write;

    if (tide->candidate_n != 0u) {
        tide->edge_wait = (uint8_t)(TIDE_EDGE_TICKS - 1u);
        return 0;
    }
    tide->sweeping = 0u;
    tide->sweeps++;
    return 1;
}

/* One tile's worth of the flood above. Split out for the complexity limit,
 * the same reason observe_tick and claim_around are their own functions.
 * Returns the new stack top. */
static int reach_from(const world_t *world, uint8_t waterline, uint8_t *out,
                      int32_t *stack, int top)
{
    int idx = stack[top];
    int row = idx / WORLD_W;
    int col = idx % WORLD_W;
    int nbr[4];
    int d;

    nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
    nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
    nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
    nbr[3] = (col > 0)             ? (idx - 1)       : -1;

    for (d = 0; d < 4; ++d) {
        int nidx = nbr[d];

        if (nidx < 0)                                    { continue; }
        if (out[nidx] != 0u)                                  { continue; }
        if (tide_water_can_enter(world, nidx, waterline) == 0)     { continue; }
        out[nidx] = 1u;
        stack[top] = nidx;
        top++;
    }
    return top;
}

void tide_water_reaches(const world_t *world, uint8_t waterline, uint8_t *out)
{
    static int32_t stack[WORLD_CELLS];
    int            top = 0;
    int            i;

    (void)memset(out, 0, (size_t)WORLD_CELLS);
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (world->kind[i] == (uint8_t)K_SEA) {
            out[i] = 1u;
            stack[top] = i;
            top++;
        }
    }
    while (top > 0) {
        top--;
        top = reach_from(world, waterline, out, stack, top);
    }
}

/* SURFACE MOISTURE, SOURCE AND SINK.
 *
 * THE SOURCE IS ALREADY MAINTAINED AND COSTS ONE ARRAY READ. `world_water_depth`
 * is `wet[i] && waterline > band[i]`, and `wet[]` IS the flood fill, kept
 * incrementally by the sweep below. No second reachability pass exists or is
 * needed.
 *
 * AND THAT RETIRES AN EARLIER FINDING RATHER THAN CONTRADICTING IT. `wet[]`
 * cannot be read for damp, because the falling tide
 * CLEARS it in the drain path and the history would be erased where damp looks
 * for it. That holds for a render trick that had to reconstruct history it did
 * not store.
 * A moisture quantity IS the history, so `wet[]` is asked only in the present
 * tense: is this tile submerged NOW, the one question it answers correctly.
 *
 * THE SINK IS ONE PASS EVERY `MOISTURE_DRY_TICKS`, NOT A PER-TILE TIMER. A
 * timer per tile would be a second array and a second thing to save. */
static void moisture_tick(world_t *world);

static void moisture_tick(world_t *world)
{
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        if (world_water_state(world, i) != WATER_DRY) {
            world->moisture[i] = (uint8_t)MOISTURE_MAX;
        }
    }
    /* THE SINK IS PER TILE THROUGH `moisture_retention`, WHICH IS THE
     * SCAFFOLDING AND NOT A REFACTOR WAITING TO HAPPEN.
     *
     * The pass shape is unchanged -- one sweep, a counter, no per-tile timer --
     * and the only new thing is a LOOKUP inside it. What stripes today is the
     * INPUT (one rate for every tile) and not the loop, so sub-band relief
     * lands by changing what the accessor returns.
     *
     * THE PHASE IS COMPARED PER TILE rather than gating the whole pass, because
     * two tiles with different retention must step at different moments -- a
     * single `% MOISTURE_DRY_TICKS` gate would dry the whole map in lockstep
     * however varied the rates became, which is the stripe with extra steps. */
    world->moisture_phase++;
    for (i = 0; i < WORLD_CELLS; ++i) {
        uint32_t hold;

        if (world->moisture[i] == 0u) { continue; }
        hold = moisture_retention(world, i);
        if (hold == 0u)                                  { continue; }
        if ((world->moisture_phase % hold) != 0u)        { continue; }
        world->moisture[i]--;
    }
}

int tide_tick(world_t *world)
{
    tide_t *tide = &world->tide;
    int     done;

    if (tide->sweeping == 0u) {
        done = step_waterline(tide, world);
    } else {
        done = advance_front(tide, world);
    }

    /* SOURCE AND SINK EVERY TICK, before the phase work below -- a tile
     * submerged this tick is saturated this tick. */
    moisture_tick(world);

    /* THE PERIOD IS AUTHORED: the phase advances EVERY tick, front in
     * flight or not. If the clock paused while a front flew, every rising
     * step would pay its period PLUS the flight time and the
     * cycle length would emerge (6,138 ticks, measured, against nothing
     * authored). Now the cycle is exactly the site's `cycle_ticks` by
     * construction and what the flight time costs is a step taken late,
     * corrected at the next tick. */
    tide->phase++;
    if (tide->phase >= (uint32_t)world->site.cycle_ticks) {
        tide->phase = 0u;
        tide->cycle++;
        if (tide->cycle > tide->surge_cycle) {
            tide->surge_high  = 0u;
            tide->surge_cycle = 0u;
        }
    }
    /* THE MOON ADVANCES HERE AND NOWHERE ELSE, for the reason the
     * phase does: one writer, once a tick, front in flight or not. It is the
     * same clock the spring rhythm and the night's light are both read off,
     * so a second advance would be two moons. */
    world->moon++;
    if (world->moon >= (uint32_t)WORLD_MOON_TICKS) { world->moon = 0u; }
    tide->dir = (tide->phase < site_half_ticks(&world->site)) ? 1 : -1;
    return done;
}
