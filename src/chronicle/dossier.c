#include <string.h>

#include "deed.h"
#include "dossier.h"

/* Which events are worth remembering, and how much. Pawn memory is weighted by
 * significance and recency (decay weights), so a dossier is not the
 * last N lines filtered by name -- that would be reformatting, which is the
 * thing the gate is asking about. */
static const int SIGNIFICANCE[EV_COUNT] = {
    0,   /* EV_NONE */
    3,   /* DESIGNATION_DONE */
    5,   /* SEAM_EXHAUSTED */
    6,   /* FIRST_JOB      -- a beginning is memorable */
    4,   /* YIELDED */
    5,   /* PERSEVERED */
    7,   /* ABANDONED      -- giving up sticks */
    8,   /* MILESTONE */
    2    /* LONG_HAUL */
};

/* The seven mining epithet axes are retired: they measured the player and the seed, not the person. */

static void gather_memory(const char *path, dossier_t *out, int n_out);
static void select_memory(const char *path, ent_ref_t ref, dossier_t *out);

/* ONE forward pass, folding into a caller-owned per-pawn tally: counts by
 * event type, and every deed the pawn did. Nothing is ranked. */
static void tally(const char *path, dossier_t *out, int n_out)
{
    chron_cursor_t cur;
    chron_event_t  ev;
    chron_filter_t filter;

    (void)memset(&filter, 0, sizeof filter);
    if (!chron_cursor_open(&cur, path, &filter)) { return; }
    while (chron_cursor_next(&cur, &ev)) {
        int a = (int)ev.actor.v;   /* a ref is unsigned; only the upper bound matters */

        if ((a < n_out) && (ev.type < (uint8_t)EV_COUNT)) {
            out[a].by_type[ev.type]++;
            out[a].n_events++;
            /* The cursor has always delivered magnitude and this pass has
             * always thrown it away. Summing it costs one add and makes
             * quality-per-attempt expressible; see dossier.h for why nothing
             * reads it yet. */
            out[a].mag_by_type[ev.type] += (int32_t)ev.magnitude;
            if (deed_of(ev.type) >= 0) { out[a].deeds[deed_of(ev.type)]++; }
        }
    }
    chron_cursor_close(&cur);
}

/* Per-pawn memory: a filtered pass, keeping the highest-weighted events.
 * Weight is significance scaled by recency, so an old milestone can outrank a
 * recent walk to work -- which is the difference between memory and a log. */
/* ONE ref's memory pass. Extracted from gather_memory so that the weight
 * formula has ONE definition -- dossier_build_one needs the same selection and
 * a second copy of it would be a parallel copy that drifts, as
 * world_is_place's two copies once did.
 *
 * NOTE FOR WHOEVER REPAIRS THE WEIGHT: the formula below is the one
 * known to EXPIRE. `SIGNIFICANCE` is 0-8 so its term is bounded at 800,
 * while `ev.tick / 100` is unbounded -- at tick 80,000 recency overturns the
 * entire significance range and memory becomes pure recency, which was the
 * expected negative outcome. The comment on gather_memory says
 * "significance SCALED by recency"; this ADDS. Known and deliberately not
 * changed. */
static void select_memory(const char *path, ent_ref_t ref, dossier_t *out)
{
    chron_cursor_t cur;
    chron_event_t  ev;
    chron_filter_t filter;
    int            weights[DOSSIER_MEMORY];
    int            k;

    for (k = 0; k < DOSSIER_MEMORY; ++k) { weights[k] = -1; }

    (void)memset(&filter, 0, sizeof filter);
    filter.has_ref = 1;
    filter.ref = ref;
    if (!chron_cursor_open(&cur, path, &filter)) { return; }
    while (chron_cursor_next(&cur, &ev)) {
        int w = SIGNIFICANCE[ev.type] * 100;
        int worst = 0;

        w += (int)(ev.tick / 100u);   /* recency, coarse and monotonic */
        for (k = 1; k < DOSSIER_MEMORY; ++k) {
            if (weights[k] < weights[worst]) { worst = k; }
        }
        if (w > weights[worst]) {
            weights[worst] = w;
            out->memory[worst] = ev;
        }
    }
    chron_cursor_close(&cur);

    out->n_memory = 0;
    for (k = 0; k < DOSSIER_MEMORY; ++k) {
        if (weights[k] >= 0) { out->n_memory++; }
    }
}

static void gather_memory(const char *path, dossier_t *out, int n_out)
{
    int i;

    /* FROM 1: slot 0 is the reserved none ref and asking for its memory
     * is asking "what does nobody remember". It is not harmless to leave in --
     * a filter for ref 0 matches every event whose target is unset, which is
     * nearly all of them, and this loop was the last caller still asking. */
    for (i = 1; i < n_out; ++i) {
        ent_ref_t ref;

        if (out[i].n_events == 0u) { continue; }
        /* THE INDEX IS THE REF HERE, and that is a property of this loop
         * rather than of pawns: dossier[] is indexed BY REF throughout
         * (`tally` folds into out[ev.actor.v]), so walking i is walking the
         * ref table. It is NOT the pawn index -- refs are interned in
         * first-emit order, so a pawn that never emits never gets one and
         * every later pawn shifts down. dossier_build_one takes an
         * ent_ref_t precisely so that a caller holding a pawn index cannot
         * pass it here: the type is a struct for this. */
        ref.v = (uint16_t)i;
        select_memory(path, ref, &out[i]);
    }
}

void dossier_build_all(const char *path, dossier_t *out, int n_out)
{
    int i;

    for (i = 0; i < n_out; ++i) { (void)memset(&out[i], 0, sizeof out[i]); }
    tally(path, out, n_out);
    gather_memory(path, out, n_out);
}

void dossier_build_one(const char *path, ent_ref_t ref, dossier_t *out)
{
    (void)memset(out, 0, sizeof *out);
    select_memory(path, ref, out);
}
