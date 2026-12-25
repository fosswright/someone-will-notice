#ifndef TW_WORKSND_H
#define TW_WORKSND_H

#include <stdint.h>

#include "sfx.h"

/* Work heard from a crowd. Several colonists working near the leader must
 * sound like a busy site, not a machine gun, so strokes are not all played:
 *   - his own work is always heard (with a floor on the gap, for 16x);
 *   - of the others, only the nearest WORK_NEAREST are heard stroke by
 *     stroke, and a kind of work (chop, dig, cut, mine, build) sounds at
 *     most once per 0.6-1.0 s between them all, jittered;
 *   - everyone else working in earshot feeds one soft distant-work bed whose
 *     level grows with how many (as a square root, so six are not three
 *     times as loud as two) and falls off with distance.
 * The game reports every stroke; this decides what is heard. */

#define WORK_NEAREST 2   /* TUNE: colonists heard stroke by stroke */
#define WORK_RANGE   12  /* TUNE: tiles; strokes further off are not heard at all */

/* Forget everyone (new or loaded world). */
void worksnd_reset(void);

/* A stroke of work: `who` is any stable id >= 0 for the worker, `id` the
 * sound of the work and `vol` its volume beside him, (dx, dy) tiles from
 * the listener, `own` non-zero for the listener's own work. `may_play` 0
 * counts the worker as busy without sounding the stroke. Returns 1 if the
 * stroke was played. */
int worksnd_hit(int who, sfx_id id, int vol, int dx, int dy, int own, int may_play,
                uint32_t now_ms);

/* Once per frame: the distant-work bed from the workers not heard one by
 * one. */
void worksnd_frame(uint32_t now_ms);

/* Busy workers in earshot, and the bed's level 0..100 (for logs, tests). */
int worksnd_busy(void);
int worksnd_bed_level(void);

#endif /* TW_WORKSND_H */
