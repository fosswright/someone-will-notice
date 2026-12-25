#include "arena.h"
#include "conn.h"

static uint16_t *g_group;
static int32_t  *g_stack;
static uint32_t  g_rebuilds;

bool conn_init(void)
{
    /* THE COUNTER IS PER RUN. `g_rebuilds` is static and survived
     * process-wide, so a tool running two scenario lengths in one process
     * got the first run's rebuilds added into the second's total. Anything
     * that counts conn_rebuild calls over a run needs it reset per run. */
    g_rebuilds = 0u;
    g_group = (uint16_t *)arena_alloc((size_t)WORLD_CELLS * sizeof(uint16_t), 4u);
    g_stack = (int32_t *)arena_alloc((size_t)WORLD_CELLS * sizeof(int32_t), 4u);
    return (g_group != NULL) && (g_stack != NULL);
}

/* The body lives in `world_is_walkable` in world.h; this is a forwarder kept
 * because the name reads right where conn and path use it ("can a pawn stand
 * here"). There is one body either way. */
bool conn_walkable(const world_t *world, int idx)
{
    return world_is_walkable(world, idx);
}

/* Flood fill from each unlabelled walkable tile. Explicit stack, not
 * recursion, bounded by the world.
 *
 * Neighbours are pushed in a FIXED order for the same reason A* expands in a
 * fixed order: nothing here depends on it today, and a later change that made
 * it observable would be very hard to find. */
static void flood_from(const world_t *world, int start, uint16_t id);

/* Split out for the complexity limit. Neighbours are pushed in a FIXED order
 * for the same reason A* expands in one: nothing depends on it today, and a
 * later change that made it observable would be very hard to find. */
static void flood_from(const world_t *world, int start, uint16_t id)
{
    int top = 0;

    g_stack[top] = (int32_t)start;
    top++;
    g_group[start] = id;

    while (top > 0) {
        int cur;
        int row;
        int col;
        int nbr[4];
        int n;

        top--;
        cur = (int)g_stack[top];
        row = cur / WORLD_W;
        col = cur % WORLD_W;

        nbr[0] = (row > 0) ? (cur - WORLD_W) : -1;
        nbr[1] = (col < (WORLD_W - 1)) ? (cur + 1) : -1;
        nbr[2] = (row < (WORLD_H - 1)) ? (cur + WORLD_W) : -1;
        nbr[3] = (col > 0) ? (cur - 1) : -1;

        for (n = 0; n < 4; ++n) {
            if (nbr[n] < 0)                    { continue; }
            if (!conn_walkable(world, nbr[n])) { continue; }
            if (g_group[nbr[n]] != CONN_NONE)  { continue; }
            g_group[nbr[n]] = id;
            g_stack[top] = (int32_t)nbr[n];
            top++;
        }
    }
}

static bool     g_stale;
static uint32_t g_stale_refusals;

void conn_mark_stale(void) { g_stale = true; }
bool conn_stale(void)      { return g_stale; }

uint32_t conn_stale_refusals(void)
{
    return g_stale_refusals;
}

/* Counted here rather than in `sim_t` so nothing enters the simulation's own
 * state -- and therefore nothing can reach `sim_hash` by accident. */
void conn_note_stale_refusal(void)
{
    g_stale_refusals++;
}

void conn_rebuild(const world_t *world)
{
    g_stale = false;
    int      idx;
    uint16_t next_id = CONN_NONE;

    for (idx = 0; idx < WORLD_CELLS; ++idx) { g_group[idx] = CONN_NONE; }

    for (idx = 0; idx < WORLD_CELLS; ++idx) {
        if (!conn_walkable(world, idx))   { continue; }
        if (g_group[idx] != CONN_NONE)    { continue; }
        if (next_id == 0xFFFFu)           { break; }   /* bounded id space */
        next_id++;
        flood_from(world, idx, next_id);
    }
    g_rebuilds++;
}

static uint16_t conn_group(int idx);

static uint16_t conn_group(int idx)
{
    if ((idx < 0) || (idx >= WORLD_CELLS)) { return CONN_NONE; }
    return g_group[idx];
}

bool conn_reachable(int from_idx, int to_idx)
{
    uint16_t a = conn_group(from_idx);

    return (a != CONN_NONE) && (a == conn_group(to_idx));
}

uint32_t conn_rebuild_count(void)
{
    return g_rebuilds;
}
