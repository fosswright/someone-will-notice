#ifndef TW_CORE_ARENA_H
#define TW_CORE_ARENA_H

#include <stddef.h>

/* Bump allocator over a STATIC buffer. Spec 11.1 rule 3 says one arena at
 * startup and nothing after; this goes one step further and has no allocator
 * underneath it at all.
 *
 * The difference matters. With malloc, OOM is prevented by discipline. With a
 * static buffer, OOM is unrepresentable -- the size is fixed at link time and
 * shows up in the binary's BSS, where size(1) can read it, rather than in a
 * runtime that might fail on a device with 71 MiB and a swap file on the SD
 * card. */

/* 512 KiB -> 1 MiB, AND THE REASON IS MEASURABLE.
 *
 * Per-colonist knowledge (`vis.c`) is 129.5 KiB per world against the 9.8 KiB
 * the one shared fog bitmap cost. `test_save.c` holds THREE worlds at once, so
 * the arena's worst case went from roughly 380 KiB to roughly 750 KiB and the
 * old ceiling would have failed `vis_create` -- which returns NULL and refuses
 * to start, so it would have failed loudly rather than quietly. It is still
 * ONE static buffer sized at link time, so OOM is still unrepresentable; the
 * extra half-megabyte is 0.7% of the device's 71 MiB. */
#define ARENA_BYTES ((size_t)1024u * (size_t)1024u)

void   arena_reset(void);
void  *arena_alloc(size_t bytes, size_t align);
size_t arena_used(void);
size_t arena_capacity(void);

#endif /* TW_CORE_ARENA_H */
