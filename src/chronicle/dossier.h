#ifndef TW_CHRONICLE_DOSSIER_H
#define TW_CHRONICLE_DOSSIER_H

#include <stdint.h>

#include "chron.h"
#include "deed.h"

#define DOSSIER_MAX_PAWNS  32
#define DOSSIER_MEMORY     8    /* the panel fits 8 */

/* A pawn's memory is a VIEW over the chronicle, not a separate store: the
 * events are not copied into pawn state, they are selected from the ledger
 * each time the dossier is opened. Nothing here is persisted. */
typedef struct {
    chron_event_t memory[DOSSIER_MEMORY];
    int           n_memory;
    uint32_t      n_events;
    uint32_t      by_type[EV_COUNT];
    /* Summed `magnitude` per event type. INT32 BECAUSE `magnitude` IS SIGNED:
     * it is `int16_t` and a sum into an unsigned field would be wrong the
     * first time anything writes a negative, which nothing does today.
     *
     * DELIBERATELY UNREAD. No axis consults it, no bar is authored against it,
     * and no epithet changes because of it. That is the decision, not an
     * oversight -- recorded here for the same reason EV_EXCEPTIONAL_DIG's
     * magnitude is commented as deliberately zero.
     *
     * IT EXISTS SO A FUTURE AXIS CAN EXPRESS QUALITY PER ATTEMPT. No axis has an
     * authored rate yet because every bar compares a COUNT, and a count of completed work is a readout of how much
     * the player designated. The pieces of a rate now exist and this is the
     * last one: attempts are `by_type[EV_MILESTONE] * SIM_MILESTONE_EVERY`,
     * since the sampler fires once per that many digs, and the quality drawn
     * over them is the MILESTONE sum here. Both integers, so a ratio needs no
     * float and does not breach the determinism constraint.
     *
     * WHY NO AXIS YET, and it is not squeamishness: pawns hold 1-4 MILESTONE
     * records, so a ratio would rest on 10-40 attempts. A ratio over one
     * sample is not an "improbably sustained rate", and four
     * is thin. Authoring a bar against that would be authoring against the
     * sample size rather than against the mechanic. */
    int32_t       mag_by_type[EV_COUNT];
    /* Every deed this pawn did, a count per DEEDS entry. Kept, not ranked:
     * there is no title to choose between them. */
    uint32_t      deeds[DEED_MAX];
} dossier_t;

/* Builds dossiers for every ref in the run table, in ONE forward pass plus a
 * per-pawn memory pass. */
void dossier_build_all(const char *path, dossier_t *out, int n_out);

/* ONE ref's MEMORY, for a consumer that needs a single pawn's history and
 * cannot afford the colony's. Fills `memory` and `n_memory` and zeroes the
 * rest.
 *
 * WHAT IT DELIBERATELY DOES NOT FILL, so the name is not read wider than it
 * is: no tallies -- `by_type` and `mag_by_type` stay zero, because the fold
 * that needs this reads neither and a second copy of tally's fold would be a
 * duplicate to drift. No deeds either, for the same reason.
 *
 * IT TAKES AN ent_ref_t AND THAT IS THE POINT, not a convenience. `dossier[]`
 * is indexed by REF, and a ref is interned on first emit -- so ref order is
 * first-emit order and equals pawn order only while every pawn emits. A pawn
 * that never takes a job never emits EV_FIRST_JOB, never gets a ref, and every
 * later pawn shifts down one. That is not hypothetical: a pawn without the
 * MINER role gets no job (untested).
 *
 * `ent_ref_t` is a struct so it cannot be interchanged with an index.
 * Passing a pawn index here is therefore a COMPILE ERROR rather than a wrong
 * answer -- which is the point: prefer a failing build or a type
 * error to discipline. Resolve the ref with chron_ref_find(). */
void dossier_build_one(const char *path, ent_ref_t ref, dossier_t *out);

#endif /* TW_CHRONICLE_DOSSIER_H */
