#ifndef TW_SIM_PATH_H
#define TW_SIM_PATH_H

#include <stdbool.h>
#include <stdint.h>

#include "world.h"

#define PATH_CELLS_MAX 512

typedef struct {
    int32_t step[PATH_CELLS_MAX];
    int     len;
} path_t;

bool path_init(void);

/* A* over the 96x96 grid.
 *
 * THE COMPARATOR IS A STRICT TOTAL ORDER: lower f, then lower h, then lower
 * tile index. Tile index is total -- no two distinct tiles share one -- so the
 * frontier ordering is fully determined by the data and the heap
 * implementation cannot influence which node is expanded. Changing the heap
 * must not change a single path.
 *
 * A binary heap's behaviour on equal keys otherwise depends on insertion
 * sequence and sift details, and two builds can both be correct A* while
 * expanding different nodes. That is the shape of a cross-build
 * mismatch: each build self-consistent, the two disagreeing.
 *
 * Returns false if unreachable or if the path exceeds PATH_CELLS_MAX. Callers are
 * expected to have asked conn_reachable() first -- this will otherwise explore
 * the whole region before failing. */
bool path_find(const world_t *world, int from_idx, int to_idx, path_t *out);

/* Burning fires are not walls but they are dear: A* pays PATH_FIRE_COST extra to
 * step on one, so a route around wins whenever it exists and a fire in a
 * one-tile gap is still crossed. The sim republishes the list every tick. */
#define PATH_FIRE_MAX  8
#define PATH_FIRE_COST 64u /* TUNE: longer than any detour worth taking */

void path_set_fires(const int32_t *tiles, int n);
bool path_fire_at(int tile);

uint32_t path_calls(void);
uint32_t path_nodes_expanded(void);
void     path_reset_counters(void);

#endif /* TW_SIM_PATH_H */
