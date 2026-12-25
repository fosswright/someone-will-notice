#include "arena.h"
#include "conn.h"
#include "path.h"

#define HEAP_MAX (WORLD_CELLS + 1)

typedef struct {
    uint16_t f;
    uint16_t h;
    int32_t  idx;
} node_t;

static node_t   *g_heap;
static uint16_t *g_g;
static int32_t  *g_came;
static uint8_t  *g_seen;
static int       g_heap_n;
static uint32_t  g_calls;
static uint32_t  g_expanded;
static int32_t   g_fire[PATH_FIRE_MAX];
static int       g_fire_n;

void path_set_fires(const int32_t *tiles, int n)
{
    int i;

    g_fire_n = 0;
    for (i = 0; (i < n) && (g_fire_n < PATH_FIRE_MAX); ++i) {
        if (tiles[i] >= 0) { g_fire[g_fire_n++] = tiles[i]; }
    }
}

bool path_fire_at(int tile)
{
    int i;

    for (i = 0; i < g_fire_n; ++i) {
        if (g_fire[i] == (int32_t)tile) { return true; }
    }
    return false;
}

static int  node_less(const node_t *a, const node_t *b);
static void heap_push(node_t n);
static node_t heap_pop(void);
static uint16_t manhattan(int a, int b);

bool path_init(void)
{
    g_heap = (node_t *)arena_alloc((size_t)HEAP_MAX * sizeof(node_t), 4u);
    g_g    = (uint16_t *)arena_alloc((size_t)WORLD_CELLS * sizeof(uint16_t), 4u);
    g_came = (int32_t *)arena_alloc((size_t)WORLD_CELLS * sizeof(int32_t), 4u);
    g_seen = (uint8_t *)arena_alloc((size_t)WORLD_CELLS, 4u);
    return (g_heap != NULL) && (g_g != NULL) && (g_came != NULL) && (g_seen != NULL);
}

/* The total order. No two distinct nodes can compare equal, because idx is
 * unique per tile. */
static int node_less(const node_t *a, const node_t *b)
{
    if (a->f != b->f) { return (a->f < b->f) ? 1 : 0; }
    if (a->h != b->h) { return (a->h < b->h) ? 1 : 0; }
    return (a->idx < b->idx) ? 1 : 0;
}

static void heap_push(node_t n)
{
    int i;

    if (g_heap_n >= HEAP_MAX) { return; }
    i = g_heap_n;
    g_heap[i] = n;
    g_heap_n++;

    while (i > 0) {
        int parent = (i - 1) / 2;

        if (node_less(&g_heap[i], &g_heap[parent]) == 0) { break; }
        {
            node_t tmp = g_heap[parent];

            g_heap[parent] = g_heap[i];
            g_heap[i] = tmp;
        }
        i = parent;
    }
}

static node_t heap_pop(void)
{
    node_t top = g_heap[0];
    int    i = 0;

    g_heap_n--;
    g_heap[0] = g_heap[g_heap_n];

    for (;;) {
        int l = (2 * i) + 1;
        int r = l + 1;
        int best = i;

        if ((l < g_heap_n) && (node_less(&g_heap[l], &g_heap[best]) != 0)) { best = l; }
        if ((r < g_heap_n) && (node_less(&g_heap[r], &g_heap[best]) != 0)) { best = r; }
        if (best == i) { break; }
        {
            node_t tmp = g_heap[best];

            g_heap[best] = g_heap[i];
            g_heap[i] = tmp;
        }
        i = best;
    }
    return top;
}

static uint16_t manhattan(int a, int b)
{
    int ax = a % WORLD_W;
    int ay = a / WORLD_W;
    int bx = b % WORLD_W;
    int by = b / WORLD_W;
    int dx = (ax > bx) ? (ax - bx) : (bx - ax);
    int dy = (ay > by) ? (ay - by) : (by - ay);

    return (uint16_t)(dx + dy);
}

static bool reconstruct(int from_idx, int to_idx, path_t *out);
static void relax(const world_t *world, int idx, int row, int col, int to_idx);

/* FIXED expansion order: N, E, S, W. It cannot change the answer while the
 * comparator is total -- it changes the sequence of pushes, and a later
 * comparator change would make that observable. Split out for the complexity
 * limit. */
static void relax(const world_t *world, int idx, int row, int col, int to_idx)
{
    int nbr[4];
    int n;

    nbr[0] = (row > 0) ? (idx - WORLD_W) : -1;
    nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1) : -1;
    nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
    nbr[3] = (col > 0) ? (idx - 1) : -1;

    for (n = 0; n < 4; ++n) {
        uint16_t tentative;

        if (nbr[n] < 0)                    { continue; }
        if (!conn_walkable(world, nbr[n])) { continue; }
        tentative = (uint16_t)(g_g[idx] + 1u + (path_fire_at(nbr[n]) ? PATH_FIRE_COST : 0u));
        if (tentative >= g_g[nbr[n]])      { continue; }

        g_g[nbr[n]] = tentative;
        g_came[nbr[n]] = (int32_t)idx;
        {
            node_t next;

            next.h = manhattan(nbr[n], to_idx);
            next.f = (uint16_t)(tentative + next.h);
            next.idx = (int32_t)nbr[n];
            heap_push(next);
        }
    }
}

static bool reconstruct(int from_idx, int to_idx, path_t *out)
{
    int32_t chain[PATH_CELLS_MAX];
    int     n = 0;
    int32_t cur = (int32_t)to_idx;
    int     i;

    while (cur != (int32_t)from_idx) {
        if (n >= PATH_CELLS_MAX) { return false; }
        chain[n] = cur;
        n++;
        cur = g_came[cur];
        if (cur < 0) { return false; }
    }
    for (i = 0; i < n; ++i) { out->step[i] = chain[n - 1 - i]; }
    out->len = n;
    return true;
}

bool path_find(const world_t *world, int from_idx, int to_idx, path_t *out)
{
    int i;

    g_calls++;
    out->len = 0;
    if ((from_idx < 0) || (to_idx < 0))               { return false; }
    if ((from_idx >= WORLD_CELLS) || (to_idx >= WORLD_CELLS)) { return false; }
    if (from_idx == to_idx)                           { return true; }

    for (i = 0; i < WORLD_CELLS; ++i) {
        g_g[i] = 0xFFFFu;
        g_came[i] = -1;
        g_seen[i] = 0u;
    }
    g_heap_n = 0;
    g_g[from_idx] = 0u;
    {
        node_t start;

        start.h = manhattan(from_idx, to_idx);
        start.f = start.h;
        start.idx = (int32_t)from_idx;
        heap_push(start);
    }

    while (g_heap_n > 0) {
        node_t cur = heap_pop();
        int    idx = (int)cur.idx;
        int    row = idx / WORLD_W;
        int    col = idx % WORLD_W;
        if (g_seen[idx] != 0u) { continue; }
        g_seen[idx] = 1u;
        g_expanded++;
        if (idx == to_idx) { return reconstruct(from_idx, to_idx, out); }

        relax(world, idx, row, col, to_idx);
    }
    return false;
}

uint32_t path_calls(void) { return g_calls; }
uint32_t path_nodes_expanded(void) { return g_expanded; }
void path_reset_counters(void) { g_calls = 0u; g_expanded = 0u; }
