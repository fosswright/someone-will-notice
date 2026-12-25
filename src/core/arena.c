#include <stdint.h>

#include "arena.h"

static uint8_t g_arena[ARENA_BYTES];
static size_t  g_used;

void arena_reset(void)
{
    g_used = 0u;
}

/* Returns NULL rather than aborting. A caller that ignores it is a defect,
 * and a caller that handles it can refuse to
 * start, which is better than dying halfway through init. */
void *arena_alloc(size_t bytes, size_t align)
{
    size_t base = g_used;
    size_t pad;

    if ((align == 0u) || ((align & (align - 1u)) != 0u)) { return NULL; }
    pad = (align - (base & (align - 1u))) & (align - 1u);
    if ((base + pad) < base)                    { return NULL; }
    base += pad;
    if ((base + bytes) < base)                  { return NULL; }
    if ((base + bytes) > ARENA_BYTES)           { return NULL; }

    g_used = base + bytes;
    return &g_arena[base];
}

size_t arena_used(void)
{
    return g_used;
}

size_t arena_capacity(void)
{
    return ARENA_BYTES;
}
