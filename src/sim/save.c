#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "filesync.h"
#include "conn.h"
#include "save.h"
#include "site.h"

#include "tide.h"
#include "worldgen.h"
#include "chron.h"
#include "version.h"

/* VERSION DISPATCH DEPENDS ON LAYOUT, SO THE LAYOUT IS ASSERTED.
 *
 * read_header() reads a v1-sized block, checks the schema, and then reads the
 * v2 tail only if the schema says to. That works for exactly two reasons:
 *
 *   1. magic and save_schema sit at the same offset in both headers, so the
 *      schema can be read before the layout is known;
 *   2. v2's extra fields begin exactly where the v1 header ends, so the tail
 *      read lands on them.
 *
 * Both are invisible from either struct definition, and both are the kind of
 * thing that holds for two years and then does not. Division by zero at
 * compile time if either stops being true. */
enum {
    SAVE_MAGIC_OFFSET_FIXED =
        1 / (int)(offsetof(save_header_v1_t, magic) == offsetof(save_header_t, magic)),
    SAVE_SCHEMA_OFFSET_FIXED =
        1 / (int)(offsetof(save_header_v1_t, save_schema) ==
                  offsetof(save_header_t, save_schema)),
    SAVE_V2_TAIL_FOLLOWS_V1 =
        1 / (int)(sizeof(save_header_v1_t) == offsetof(save_header_t, run_ordinal))
};

#define FNV_OFFSET 2166136261u
#define FNV_PRIME  16777619u
/* Schema 3 adds the per-tile ore array. Each historical payload size is
 * NAMED rather than expressed as a multiple, because migrations assert on the
 * length they expect and a shared expression would silently move every one of
 * them when the current schema changes -- which is exactly what happened to
 * migrate_1_to_2's guard when this bump landed. */
#define PAYLOAD_BYTES_V2 ((size_t)WORLD_CELLS * 2u)
#define PAYLOAD_BYTES_V3 ((size_t)WORLD_CELLS * 3u)
/* THE ONE DEFINITION LIVES IN save.h so the test suite cannot carry a second
 * copy that drifts. See SAVE_PAYLOAD_BYTES there for what that cost twice. */
#define PAYLOAD_BYTES    SAVE_PAYLOAD_BYTES

/* Indexed by the version being migrated FROM. With one live schema there are
 * no entries; the table and the runner exist now because a chain cannot be
 * retrofitted onto code that assumed a single version, and retrofitting it
 * later means doing it under pressure with real saves at stake.
 *
 * Spec 11.2's permitted form for rule 9: a const table indexed by version,
 * initialised at compile time, never assigned at runtime. */
static save_result_t migrate_1_to_2(uint8_t *buf, size_t *len, size_t cap);
static save_result_t migrate_2_to_3(uint8_t *buf, size_t *len, size_t cap);
static save_result_t migrate_4_to_5(uint8_t *buf, size_t *len, size_t cap);

/* Schema 1 -> 2 changes the HEADER, not the payload: the run ordinal and the
 * entity-id counter were added, and the tile arrays are untouched. So this
 * step is an identity on the payload -- and it must still exist and run,
 * because a chain with a hole refuses rather than skipping.
 *
 * Worth recording as a limitation of the chain's shape: migrations operate on
 * the payload, and header evolution is handled separately by version dispatch
 * at read time. A future schema that changes BOTH must move both, and nothing
 * enforces that they agree. */
static save_result_t migrate_1_to_2(uint8_t *buf, size_t *len, size_t cap)
{
    (void)buf; (void)cap;
    /* The invariant is stated rather than assumed: after this step the payload
     * is still exactly the two tile arrays.
     *
     * ITS GUARD FIRED WHEN SCHEMA 3 LANDED, exactly as its original comment
     * predicted -- "a later step that changes the payload will fail loudly
     * here instead of quietly inheriting a wrong length". It was written
     * against PAYLOAD_BYTES, which then meant 2 x WORLD_CELLS and now means 3.
     * Repointed at PAYLOAD_BYTES_V2, which is what this step has always
     * produced: name the size this step ends at, not the current one. */
    if (*len != PAYLOAD_BYTES_V2) { return SAVE_ERR_MIGRATE; }
    *len = PAYLOAD_BYTES_V2;
    return SAVE_OK;
}

/* NOT AN IDENTITY -- the first migration that actually moves data. Schema 3
 * appends the per-tile ore array, so the payload GROWS by WORLD_CELLS and the
 * new region is zeroed: a world saved before ore existed had none lying on the
 * ground, and zero is the truthful value rather than a convenient one. */
static save_result_t migrate_2_to_3(uint8_t *buf, size_t *len, size_t cap)
{
    if (*len != PAYLOAD_BYTES_V2)  { return SAVE_ERR_MIGRATE; }
    if (cap < PAYLOAD_BYTES_V3)    { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[PAYLOAD_BYTES_V2], 0, PAYLOAD_BYTES_V3 - PAYLOAD_BYTES_V2);
    *len = PAYLOAD_BYTES_V3;
    return SAVE_OK;
}

/* THERE IS NO migrate_3_to_4, AND ITS ABSENCE IS THE DECISION.
 *
 * One was written and removed the same day. It filled the band array with
 * zeroes, and that is not a migration: a schema-3 save carries no elevation at
 * all, so the fill ASSERTS a value the file never held.
 *
 * THE OTHER HALF OF THE PAIR WAS `seen -> 1`, AND ITS SOUNDNESS EXPIRED. A
 * pre-fog world displayed everything, so every tile genuinely had been
 * observed -- under the definition of `observed` in force then. `observed` now
 * means A PAWN HAS BEEN THERE (union fog, revealed by presence), and under that
 * definition `seen -> 1` is a FABRICATION: those worlds' pawns had not been
 * everywhere. The sound half of the instructive pair became the other half,
 * and nothing in this file changed. There is no live `seen -> 1` fill to
 * correct, because the whole 3 -> 4 migration was removed, so the cost is a
 * comment.
 *
 * IT IS MORE INSTRUCTIVE NOW, NOT LESS. The same fill flipped from preserving
 * an implication to fabricating data because a DEFINITION MOVED SOMEWHERE
 * ELSE. A migration's soundness depends on what the old data MEANT, and
 * meanings are not carried in the file. The same rule applies to data as to
 * prose: no migration may assert a value the source never held. The output
 * would be structurally valid and semantically fabricated, and nothing
 * downstream can tell.
 *
 * THE TRAP IT REMOVES HAD A DELAYED TRIGGER, which is why refusing is worth a
 * broken load path. Before the tide, a uniformly band-0 world is harmless: no
 * tide, mining works, nothing looks wrong. WITH THE TIDE THAT SAVE FLOODS
 * ENTIRELY ON THE FIRST SWEEP, and it would read as the tide being broken
 * rather than as the save being fabricated.
 *
 * THE CHAIN AND ITS TABLE STAY. Refusing 3 -> 4 makes every earlier step
 * unreachable as a LOAD path -- a schema-1 save can now reach 3 and no
 * further -- but the machinery is exercised as a unit test over a buffer
 * instead, so the migration-chain discipline (which has caught real defects)
 * is not deleted along with the path. It is ready for 4 -> 5. */
/* 4 -> 5. THE TIDE ARRIVES: `wet` and the tide's own scalars.
 *
 * The test is whether a fill ASSERTS a value the file never held. Applied
 * here, with the sharper form -- is the resulting state
 * reachable FROM THIS FILE, rather than reachable in principle:
 *
 *   `wet` all zero          A schema-4 world has no tide, so nothing was ever
 *                           wet. The implication holds.
 *   `candidate_n` zero      No sweep in flight, because no tide.
 *   the tide's scalars      `tide_init`'s state -- waterline 0, rising, clock
 *                           0. NOT a value the file held, and the state EVERY
 *                           RUN BEGINS IN. Initialising a system the world
 *                           lacked is not inventing data it possessed, which
 *                           is what separates this from the band-0 fill.
 *
 * RE-CHECKED NOW THAT A NEW RUN STARTS PART-WAY THROUGH A CYCLE: the fill
 * stands. Every run of THAT era began at low water with a new moon, and this
 * writes that, not whatever `tide_init` does today.
 *
 * `seen` IS NOT TOUCHED HERE and that is deliberate. A schema-4 save carries a
 * fully-marked bitmap, because the generator OF THAT ERA marked the whole map.
 * That claim is about what schema-4 FILES hold, which is fixed forever; it
 * does not describe current code. Those bits meant
 * DISPLAYED; observed now means A PAWN HAS BEEN THERE. Carrying them
 * forward would assert pawns went everywhere, and
 * clearing them would assert pawns had not been where they had. The fill is
 * `world_reveal_spawns`, applied in `save_read` where a real `tw_vis_t` exists
 * rather than a serialised buffer, so it goes through the seam instead of
 * reaching past it. */
static save_result_t migrate_4_to_5(uint8_t *buf, size_t *len, size_t cap)
{
    size_t v5_fixed = SAVE_PAYLOAD_V5_FIXED;

    if (*len != PAYLOAD_BYTES)  { return SAVE_ERR_MIGRATE; }
    if (cap < v5_fixed)         { return SAVE_ERR_MIGRATE; }

    /* `seen` IS CLEARED HERE, and the fill is applied in save_read.
     *
     * WITHOUT THIS THE FILL IS A NO-OP. A schema-4 bitmap is FULLY MARKED --
     * the generator that WROTE those files marked the whole map; today's does
     * not -- and `world_reveal_spawns` only ADDS bits,
     * so marking the spawn footprint over an all-ones array changes nothing
     * and the decision to re-derive `seen` would have been silently skipped.
     * Found by writing the assertion that would prove the fill happened.
     *
     * Clearing is what makes the decision real: the old bits meant DISPLAYED,
     * observed now means A PAWN HAS BEEN THERE, and the only bits
     * the file justifies are the ones its own K_PAWN tiles imply. */
    (void)memset(&buf[(size_t)WORLD_CELLS * 4u], 0, (size_t)WORLD_CELLS);
    /* `wet` -- one WORLD_CELLS block of zeroes after the five v4 arrays. */
    (void)memset(&buf[PAYLOAD_BYTES], 0, (size_t)WORLD_CELLS);
    /* The tide's scalars, all zero except `dir`. THE BUFFER IS MUTATED rather
     * than merely grown: `dir = 1` is a byte this step writes, so a chain test
     * can tell "ran in order" from "ran at all". An all-zero fill could not. */
    (void)memset(&buf[(size_t)WORLD_CELLS * 6u], 0, SAVE_TIDE_SCALARS_V6);
    buf[((size_t)WORLD_CELLS * 6u) + 1u] = 1u;   /* dir = +1, rising */
    *len = v5_fixed;
    return SAVE_OK;
}

/* 5 -> 6. THE FALL FLAG ARRIVES IN A BYTE THE FILE ALREADY CARRIES.
 *
 * Schema 6 gives MEANING to byte 3 of the scalar block,
 * reserved ZERO in every schema-5 file -- and zero is the TRUE fall value
 * of every older world: no colony fell before falling existed. So this
 * step WRITES NOTHING. The first draft made it absent (the 3->4 NULL) and
 * the chain refused every v4 fixture: the 3->4 NULL is never TRAVERSED,
 * because SAVE_MIN_SCHEMA refuses v3 files before the chain runs --
 * absence-as-decision there means refusal, not skip, and borrowing the
 * pattern for a step on the LIVE path was wrong at the first test run.
 *
 * What keeps this from being an inert step in a migration's clothes: it
 * VALIDATES the reservation it is about to give meaning to. A v5 payload
 * with the byte nonzero was corrupt under v5's rules and would become a
 * silently-fallen world under v6's -- refused instead. The negative
 * control the chain rules want exists: corrupt the byte and this step
 * fails; delete the step and the corruption loads. */
static save_result_t migrate_5_to_6(uint8_t *buf, size_t *len, size_t cap);

/* The signature is the table's migrate_fn type, shared with steps that
 * mutate; a validating step cannot narrow it to const. First suppression in
 * the tree, and the reason is the type, not the tool being wrong.
 * The id moved constParameterPointer -> constParameterCallback when 6->7
 * joined the table (cppcheck reclassifies once it sees the table use);
 * an unmatched suppression is itself an error, so only the live id stays. */
/* cppcheck-suppress constParameterCallback */
static save_result_t migrate_5_to_6(uint8_t *buf, size_t *len, size_t cap)
{
    (void)cap;
    if (*len < SAVE_PAYLOAD_V5_FIXED)                 { return SAVE_ERR_MIGRATE; }
    if (buf[((size_t)WORLD_CELLS * 6u) + 3u] != 0u)   { return SAVE_ERR_MIGRATE; }
    return SAVE_OK;
}

/* 6 -> 7. THE CYCLE OBJECT ARRIVES: the scalar block grows
 * 16 -> 24, the per-step clock's slot becomes the cycle PHASE, and the cycle
 * counter is appended. Bytes 8..15 (sweeps, candidate_n) keep their offsets,
 * so the candidate slice is the only thing that moves.
 *
 * A MIGRATION MAY PRESERVE WHAT A FILE IMPLIES. IT MAY NOT INVENT WHAT A
 * FILE LACKS. What a schema-6 file implies:
 *
 *   - WHERE THE WATER IS AND WHICH WAY IT IS GOING -- waterline and dir,
 *     preserved verbatim. This is the file's strongest claim and the
 *     reconstruction is anchored to it.
 *   - HOW MANY CYCLES HAVE PASSED, under the file's own counting --
 *     sweeps / (2 * TIDE_CEILING_BAND), the expression the old code used.
 *     That count was the proxy the cycle object retired, but it is what the file
 *     IMPLIES; a better count is not in the file to preserve. [DERIVED]
 *   - A POSITION IN THE CYCLE for (waterline, dir) -- the phase at which
 *     the new schedule puts the waterline where the file says it is: the
 *     start of that band's step interval. The old clock's sub-step ticks
 *     are DROPPED rather than mapped -- the two models' step lengths
 *     differ, so no tick-for-tick mapping exists to preserve. [DERIVED]
 *
 * The reconstruction does not have to be exact to be safe: tide_tick steps
 * the waterline toward the phase-derived target one band per sweep, so an
 * off-by-a-step phase converges within ticks. What it must not do is
 * invent -- no field here holds a value the file's own state does not
 * imply through a stated derivation.
 *
 * If the file's waterline sits BELOW the reconstructed cycle's low mark
 * (a spring low draining toward 0, counted into a non-spring cycle by the
 * old proxy's drift), the cycle advances to the next spring: only a spring
 * cycle can hold that waterline under the new model, and the OBSERVED
 * waterline outranks the derived count -- the stronger implication wins. */
static save_result_t migrate_6_to_7(uint8_t *buf, size_t *len, size_t cap)
{
    size_t   sc = (size_t)WORLD_CELLS * 6u;
    uint32_t cand_n;
    uint32_t sweeps;
    uint32_t cycle;
    uint32_t phase;
    uint8_t  waterline;
    int8_t   dir;
    uint8_t  low;
    uint8_t  high;

    if (*len < SAVE_PAYLOAD_V5_FIXED)         { return SAVE_ERR_MIGRATE; }
    cand_n = (uint32_t)buf[sc + 12u] | ((uint32_t)buf[sc + 13u] << 8) |
             ((uint32_t)buf[sc + 14u] << 16) | ((uint32_t)buf[sc + 15u] << 24);
    if (cand_n > (uint32_t)WORLD_CELLS)       { return SAVE_ERR_MIGRATE; }
    if (*len != SAVE_PAYLOAD_V5_FIXED + ((size_t)cand_n * 2u)) {
        return SAVE_ERR_MIGRATE;
    }
    if (cap < (*len + 8u))                    { return SAVE_ERR_MIGRATE; }

    /* The candidate slice moves up 8 bytes; everything below it stays put. */
    (void)memmove(&buf[sc + (size_t)SAVE_TIDE_SCALARS],
                  &buf[sc + (size_t)SAVE_TIDE_SCALARS_V6],
                  (size_t)cand_n * 2u);

    waterline = buf[sc + 0u];
    dir       = (int8_t)buf[sc + 1u];
    sweeps    = (uint32_t)buf[sc + 8u] | ((uint32_t)buf[sc + 9u] << 8) |
                ((uint32_t)buf[sc + 10u] << 16) | ((uint32_t)buf[sc + 11u] << 24);

    /* THE FILE'S OWN NUMBERS, PINNED. Schema-6 files were written under a
     * fixed ceiling of band 7, and the old cycle expression divided sweeps
     * by 2 * that ceiling. Both are named here as V6_ constants because the
     * LIVE constants have since moved (TIDE_CEILING_BAND was raised to the
     * spring high) -- written against the live names, this derivation would
     * silently change what old files migrate to every time the tide's
     * placeholders are tuned, the same lesson as the 2->3 step arriving
     * through a formula instead of a length. */
#define V6_TIDE_CEILING 7u
/* `[AND NOW EVERY OTHER CONSTANT IN THIS MIGRATION IS PINNED TOO.]` The
 * paragraph above warned that writing this derivation against the LIVE names
 * would silently change what old files migrate to whenever the tide's
 * placeholders are tuned. Making them per-site FIELDS is the same hazard
 * with no upper bound: a v6
 * file would have been reconstructed against whatever site the loading session
 * happened to hold. These seven are the schema-7 geometry, frozen as history,
 * exactly as `SAVE_TIDE_SCALARS_V6` freezes a size. */
#define V7_CYCLE_TICKS   6000u
#define V7_HALF_TICKS    (V7_CYCLE_TICKS / 2u)
#define V7_CEILING_BAND     8u
#define V7_NEAP_HIGH        6u
#define V7_NEAP_FLOOR       3u
#define V7_SPRING_PERIOD    2u
    if (waterline > (uint8_t)V6_TIDE_CEILING) { return SAVE_ERR_MIGRATE; }
    cycle = sweeps / (2u * V6_TIDE_CEILING);

    /* Map the observed waterline into the CURRENT model's cycle geometry.
     * If it sits outside the derived cycle's range -- below a neap floor or
     * above a neap high, both possible because the old count was a drifting
     * proxy and the old ceiling was reached every cycle -- advance to the
     * next spring, whose full range holds any v6 waterline: the OBSERVED
     * mark outranks the derived count. */
    low  = ((cycle % (uint32_t)V7_SPRING_PERIOD) == 0u)
               ? 0u : (uint8_t)V7_NEAP_FLOOR;
    high = ((cycle % (uint32_t)V7_SPRING_PERIOD) == 0u)
               ? (uint8_t)V7_CEILING_BAND : (uint8_t)V7_NEAP_HIGH;
    if ((waterline < low) || (waterline > high)) {
        cycle = ((cycle / (uint32_t)V7_SPRING_PERIOD) + 1u) *
                (uint32_t)V7_SPRING_PERIOD;
        low  = 0u;
        high = (uint8_t)V7_CEILING_BAND;
    }

    if (dir > 0) {
        phase = ((uint32_t)(waterline - low) * V7_HALF_TICKS) /
                (uint32_t)(high - low);
    } else {
        uint8_t low_next = (((cycle + 1u) % (uint32_t)V7_SPRING_PERIOD) == 0u)
                               ? 0u : (uint8_t)V7_NEAP_FLOOR;
        uint8_t floor_b  = (low_next < waterline) ? low_next : waterline;

        phase = V7_HALF_TICKS +
                (((uint32_t)(high - waterline) * V7_HALF_TICKS) /
                 (uint32_t)(high - floor_b));
        if (phase >= V7_CYCLE_TICKS) { phase = V7_CYCLE_TICKS - 1u; }
    }

    buf[sc + 4u]  = (uint8_t)(phase & 0xFFu);
    buf[sc + 5u]  = (uint8_t)((phase >> 8) & 0xFFu);
    buf[sc + 6u]  = (uint8_t)((phase >> 16) & 0xFFu);
    buf[sc + 7u]  = (uint8_t)((phase >> 24) & 0xFFu);
    buf[sc + 16u] = (uint8_t)(cycle & 0xFFu);
    buf[sc + 17u] = (uint8_t)((cycle >> 8) & 0xFFu);
    buf[sc + 18u] = (uint8_t)((cycle >> 16) & 0xFFu);
    buf[sc + 19u] = (uint8_t)((cycle >> 24) & 0xFFu);
    buf[sc + 20u] = 0u;
    buf[sc + 21u] = 0u;
    buf[sc + 22u] = 0u;
    buf[sc + 23u] = 0u;

    *len += 8u;
    return SAVE_OK;
}


/* SCHEMA 7 -> 8: THE PER-PAWN RELEASE BANDS ARRIVE -- the first
 * per-pawn state ever to enter the save format.
 *
 * APPENDED AT THE END, NOT INSERTED BEFORE THE CANDIDATE QUEUE. The first draft
 * did insert, following `migrate_6_to_7`'s precedent, and it was wrong for a
 * reason only the write path shows: `tide_store` emits the scalars AND the
 * candidate slice in ONE call and returns their combined length. Inserting
 * between them means splitting that function, which is a much larger change
 * than this field is worth. Appending costs nothing -- the bands are the last
 * 32 bytes and `len - 32` locates them.
 *
 * IT MUTATES THE BUFFER, which a chain step must do and is
 * not a formality: an inert step cannot distinguish "ran in order" from "ran at
 * all". A chain that skipped this one produces a payload the loader rejects on
 * length.
 *
 * THE BANDS FILL WITH `RECALL_BAND_UNSET`, WHICH IS THE ONLY HONEST VALUE. A
 * schema-7 file carries no band data. ZERO WOULD BE A LIE that reads as "every
 * pawn's ground is band 0" -- a real band, and the lowest, so every pawn would
 * be held until the whole map cleared. UNSET says "not captured", which is what
 * is true.
 *
 * `[THE 4->5 LESSON, RESTATED]` One fill preserved an
 * implication and the other fabricated data. THIS ONE PRESERVES AN IMPLICATION:
 * a schema-7 file genuinely had no captured bands. */
static save_result_t migrate_7_to_8(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_7_to_8(uint8_t *buf, size_t *len, size_t cap)
{
    size_t   sc = (size_t)WORLD_CELLS * 6u;
    uint32_t cand_n;

    if (*len < SAVE_PAYLOAD_V7_FIXED) { return SAVE_ERR_MIGRATE; }
    cand_n = (uint32_t)buf[sc + 12u] | ((uint32_t)buf[sc + 13u] << 8) |
             ((uint32_t)buf[sc + 14u] << 16) | ((uint32_t)buf[sc + 15u] << 24);
    if (cand_n > (uint32_t)WORLD_CELLS) { return SAVE_ERR_MIGRATE; }
    if (*len != SAVE_PAYLOAD_V7_FIXED + ((size_t)cand_n * 2u)) {
        return SAVE_ERR_MIGRATE;
    }
    if (cap < (*len + (size_t)SAVE_RECALL_BANDS)) { return SAVE_ERR_MIGRATE; }

    (void)memset(&buf[*len], (int)RECALL_BAND_UNSET,
                 (size_t)SAVE_RECALL_BANDS);
    *len += (size_t)SAVE_RECALL_BANDS;
    return SAVE_OK;
}

/* ---------------------------------------------------------------------------
 * THE COLONY BLOCK (schema 9).
 *
 * FIELD BY FIELD, LITTLE-ENDIAN, NEVER A STRUCT COPY. A `memcpy` of `pawn_t`
 * would carry the compiler's padding into the file and two machines need not
 * agree on it -- a host/device divergence created BY the serialisation, when
 * determinism has to survive a load. */
static void put_u16(uint8_t *o, uint16_t v);
static void put_u32(uint8_t *o, uint32_t v);
static void put_u64(uint8_t *o, uint64_t v);
static uint16_t get_u16(const uint8_t *o);
static uint32_t get_u32(const uint8_t *o);
static uint64_t get_u64(const uint8_t *o);

static void put_u16(uint8_t *o, uint16_t v)
{
    o[0] = (uint8_t)(v & 0xFFu);
    o[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_u32(uint8_t *o, uint32_t v)
{
    o[0] = (uint8_t)(v & 0xFFu);
    o[1] = (uint8_t)((v >> 8) & 0xFFu);
    o[2] = (uint8_t)((v >> 16) & 0xFFu);
    o[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void put_u64(uint8_t *o, uint64_t v)
{
    put_u32(o, (uint32_t)(v & 0xFFFFFFFFu));
    put_u32(&o[4], (uint32_t)((v >> 32) & 0xFFFFFFFFu));
}

static uint16_t get_u16(const uint8_t *o)
{
    return (uint16_t)((uint16_t)o[0] | (uint16_t)((uint16_t)o[1] << 8));
}

static uint32_t get_u32(const uint8_t *o)
{
    return (uint32_t)o[0] | ((uint32_t)o[1] << 8)
         | ((uint32_t)o[2] << 16) | ((uint32_t)o[3] << 24);
}

static uint64_t get_u64(const uint8_t *o)
{
    return (uint64_t)get_u32(o) | ((uint64_t)get_u32(&o[4]) << 32);
}

static void colony_store(const sim_t *sim, uint8_t *out);
static int  colony_load(sim_t *sim, const uint8_t *in);

/* A NULL sim means THERE IS NO COLONY and the file says so: `pawn_n` 0, every
 * slot zeroed. That is a true statement about `--savestorm`'s world, which is
 * built by `worldgen_build` and never sees `sim_init`. It is NOT the same as
 * SAVE_PAWN_N_UNKNOWN, which means the file could not know -- see save.h. */
static void colony_store(const sim_t *sim, uint8_t *out)
{
    size_t base;
    int    i;

    (void)memset(out, 0, SAVE_COLONY_BYTES);
    if (sim == NULL) {
        put_u16(out, 0u);
        return;
    }
    put_u16(out, (uint16_t)sim->pawn_n);
    /* What was said at the fire: the night of the last remark, in the
     * head's reserved pair (zero in every older file: nothing said yet). */
    put_u16(&out[2], sim->talk_night);
    put_u32(&out[4], sim->tick);
    put_u64(&out[8], sim->grade_rng.state);
    put_u64(&out[16], sim->grade_rng.inc);

    base = (size_t)SAVE_COLONY_HEAD;
    for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
        const pawn_t *p = &sim->pawn[i];
        uint8_t      *o = &out[base + ((size_t)i * (size_t)SAVE_PAWN_BYTES)];

        put_u32(o, (uint32_t)p->tile);
        put_u32(&o[4], p->id.v);
        put_u16(&o[8], (uint16_t)p->job);
        put_u16(&o[10], p->jobs_done);
        put_u16(&o[12], p->grade_sum);
        put_u16(&o[14], p->idle_wait);
        put_u16(&o[16], p->drown);
        o[18] = p->alive;
        o[19] = p->work;
        o[20] = 0u;   /* retired: the roles are in the people block */
        o[21] = p->had_job;
        o[22] = p->move_wait;
        o[23] = p->carry;
        o[24] = p->haul_state;
        o[25] = p->seen_depth;
        o[26] = p->fleeing;
    }
    base += (size_t)SAVE_COLONY_PAWNS * (size_t)SAVE_PAWN_BYTES;
    for (i = 0; i < (int)SAVE_COLONY_JOBS; ++i) {
        const job_t *j = &sim->job[i];
        uint8_t     *o = &out[base + ((size_t)i * (size_t)SAVE_JOB_BYTES)];

        put_u32(o, (uint32_t)j->tile);
        put_u16(&o[4], (uint16_t)j->owner);
        o[6] = j->state;
        o[7] = j->was_blocked;
        o[8] = j->kind;
    }
}

/* Returns 1 if the colony was restored, 0 if the file said it does not know
 * and the caller must LEAVE THE RUNNING SIM ALONE. */
static int colony_load(sim_t *sim, const uint8_t *in)
{
    size_t   base;
    int      i;
    uint16_t n = get_u16(in);

    if (n == (uint16_t)SAVE_PAWN_N_UNKNOWN) { return 0; }

    sim->pawn_n          = (int)n;
    sim->talk_night      = get_u16(&in[2]);
    sim->tick            = get_u32(&in[4]);
    sim->grade_rng.state = get_u64(&in[8]);
    sim->grade_rng.inc   = get_u64(&in[16]);

    base = (size_t)SAVE_COLONY_HEAD;
    for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
        pawn_t        *p = &sim->pawn[i];
        const uint8_t *o = &in[base + ((size_t)i * (size_t)SAVE_PAWN_BYTES)];

        p->tile      = (int32_t)get_u32(o);
        p->id.v      = get_u32(&o[4]);
        p->job       = (int16_t)get_u16(&o[8]);
        p->jobs_done = get_u16(&o[10]);
        p->grade_sum = get_u16(&o[12]);
        p->idle_wait = get_u16(&o[14]);
        p->drown     = get_u16(&o[16]);
        p->alive      = o[18];
        p->work       = o[19];
        p->had_job    = o[21];
        p->move_wait  = o[22];
        p->carry      = o[23];
        p->haul_state = o[24];
        p->seen_depth = o[25];
        p->fleeing    = o[26];
        /* THE PATH IS NOT CARRIED (65,664 bytes for the roster), so it is
         * cleared and the pawn re-plans a route to the job it STILL HOLDS on
         * a later tick -- through `if (path.len == 0) path_find(...)`, which
         * the sim already does. `step` goes with it: a cursor
         * into a path that does not exist is not state. */
        p->path.len = 0;
        p->step     = 0;
        /* THE DRAWING HINT IS NOT IN THE FILE (sim.h says why), so
         * it is reset rather than left holding whatever was in memory. A
         * loaded pawn that kept a stale `prev_tile` would be drawn sliding in
         * from a tile it is not near -- a whole-map streak on the first frame
         * after a load, which is exactly the class of defect no automated
         * check can see. */
        p->prev_tile = p->tile;
        p->move_span = 0u;
        p->slide_left = 0u;
        p->walk_phase = 0u;
    }
    base += (size_t)SAVE_COLONY_PAWNS * (size_t)SAVE_PAWN_BYTES;
    for (i = 0; i < (int)SAVE_COLONY_JOBS; ++i) {
        job_t         *j = &sim->job[i];
        const uint8_t *o = &in[base + ((size_t)i * (size_t)SAVE_JOB_BYTES)];

        j->tile        = (int32_t)get_u32(o);
        j->owner       = (int16_t)get_u16(&o[4]);
        j->state       = o[6];
        j->was_blocked = o[7];
        j->kind        = o[8];
    }
    return 1;
}

/* SCHEMA 8 -> 9: APPEND A COLONY BLOCK THAT SAYS "I DO NOT KNOW".
 *
 * A schema-8 file has no colony in it; that is what makes it schema 8. So this
 * step has to produce a colony block from a file that never held one, and the
 * candidate answers are:
 *
 *   - an EMPTY colony (`pawn_n` 0). Honest about the file and DESTRUCTIVE in
 *     play: every older save would load with nobody in it. Today
 *     those files load and the colony keeps running -- wrongly, on replaced
 *     terrain. A misplaced colony
 *     becoming a DELETED colony is a worse outcome.
 *   - REFUSE pre-v9 files with a message.
 *   - keep TODAY'S behaviour.
 *
 * SYNTHESISING A COLONY IS NOT AVAILABLE: `sim_init` consumes every `K_PAWN`
 * tile into floor before
 * any save is written, so the spawn points are not in the file to recover.
 *
 * WHAT IS WRITTEN HERE IS THE THIRD, CHOSEN BECAUSE IT IS THE ONLY ONE THAT
 * DECIDES NOTHING. `SAVE_PAWN_N_UNKNOWN` makes the loader leave the running
 * sim alone, which is exactly what happens today -- no better, no worse, and
 * no user-visible behaviour invented at the keyboard. The other two are
 * CHANGES; this is the absence of one.
 *
 * WHY IT COULD NOT BE DEFERRED ENTIRELY: leaving this step NULL makes
 * `save_migrate_chain` refuse every pre-v9 file, which IS the second option
 * taken silently -- and it would have broken the v4, v6 and v8 fixture guards,
 * encoding "refuse old saves" as the expected behaviour of the test suite. */
static save_result_t migrate_8_to_9(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_8_to_9(uint8_t *buf, size_t *len, size_t cap)
{
    if ((*len + SAVE_COLONY_BYTES) > cap) { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[*len], 0, SAVE_COLONY_BYTES);
    put_u16(&buf[*len], (uint16_t)SAVE_PAWN_N_UNKNOWN);
    *len += SAVE_COLONY_BYTES;
    return SAVE_OK;
}

/* SCHEMA 9 -> 10: APPEND A DRY WORLD.
 *
 * ZERO IS NOT A PLACEHOLDER HERE, IT IS THE TRUTH. A schema-9 file was written
 * before surface moisture existed, so the ground it describes has no moisture
 * history -- and "no history" IS dry. There is no equivalent of
 * `SAVE_PAWN_N_UNKNOWN`, because a colony that might exist and a wetness that
 * definitely was not tracked are different kinds of absence.
 *
 * THE CONSEQUENCE, STATED: loading an older save shows dry ground even where
 * the tide is standing, until the next tick saturates it. One tick. */
static save_result_t migrate_9_to_10(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_9_to_10(uint8_t *buf, size_t *len, size_t cap)
{
    if ((*len + SAVE_MOISTURE_BYTES) > cap) { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[*len], 0, SAVE_MOISTURE_BYTES);
    *len += SAVE_MOISTURE_BYTES;
    return SAVE_OK;
}

/* SCHEMA 10 -> 11: THE HEIGHT FIELD, FROM THE BAND THE FILE HOLDS.
 *
 * AN OLDER SAVE HAS `band` 0..15 AND NOTHING FINER -- the sub-band information
 * never existed -- so this puts every tile exactly on a band boundary and a
 * MIGRATED WORLD HAS NO SUB-BAND RELIEF ANYWHERE. That is lossless with respect
 * to what the file held, and it is a BEHAVIOUR RATHER THAN A DEFECT: moisture
 * will not pool in a migrated world, and the local-relief seam stays empty for
 * those saves forever.
 *
 * `[THE SCALE COMES FROM THE LOADING SESSION'S SITE, NOT FROM THE FILE, AND
 *   THAT GAP IS INHERITED RATHER THAN INTRODUCED.]` `world_t` carries `site_t
 * site` and `save.c` serialises no part of it, so `save_read` leaves
 * `world->site` as whatever the loading session generated with. Today that is
 * safe by UNIFORMITY, not by derivation: `site_default()` is the only producer,
 * every saved world has `relief_m` 16 and every loader supplies the same 5.
 * REVISIT TRIGGER: an overworld that varies `relief_m`. The first save
 * written under one site and loaded under another converts at the wrong scale.
 *
 * IT APPENDS, SO IT IS A LENGTH CHANGE THE CHAIN CATCHES BY CONSTRUCTION --
 * unlike a same-size rescale, which would leave no witness but the schema
 * integer. */
static save_result_t migrate_10_to_11(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_10_to_11(uint8_t *buf, size_t *len, size_t cap)
{
    unsigned rise;
    int      i;
    site_t   site;

    if ((*len + SAVE_HEIGHT_BYTES) > cap) { return SAVE_ERR_MIGRATE; }
    /* REFUSE A PAYLOAD THAT HAS ALREADY BEEN THROUGH THIS STEP.
     *
     * THE LENGTH IS NOT A WITNESS HERE AND THE CONTROL PROVED IT. An appending
     * step is supposed to be caught by the length it adds -- that is the whole
     * argument for appending rather than rescaling in place. But
     * `SAVE_HEIGHT_BYTES` is `WORLD_CELLS * 2`, and so is the candidate-queue
     * slack in every `SAVE_PAYLOAD_V*_MAX`. A v11 payload relabelled v10 fits
     * a v10 cap EXACTLY, migrates a second time, and lands exactly on V11_MAX.
     * The sizes collide by construction, not by accident.
     *
     * SO THE STEP CARRIES ITS OWN WITNESS: it ZEROES the band slot when it
     * runs, and a real schema-10 world has land above band 0 -- the default
     * site's mean band is above 6. An all-zero band slot means either this step
     * has already run, or a world that was never generated.
     *
     * `[THE LIMIT, STATED.]` A `world_init` without a `worldgen_build` behind it
     * IS band 0 everywhere, and such a save would be refused here. That is a
     * degenerate file no fixture holds, and refusing it is the safer error --
     * but it is a refusal this check invents, and a successor meeting it should
     * see that it was known rather than discovered. */
    {
        int any = 0;
        int k;

        for (k = 0; (any == 0) && (k < WORLD_CELLS); ++k) {
            if (buf[((size_t)WORLD_CELLS * 3u) + (size_t)k] != 0u) { any = 1; }
        }
        if (any == 0) { return SAVE_ERR_MIGRATE; }
    }
    site_default(&site);
    /* THIS MUST USE `site_band_units`, NOT `site_rise_divisor`, because the
     * reader divides by `site_band_units`.
     *
     * A STORED BAND IS SCALED TO A HEIGHT HERE AND DERIVED BACK BY
     * `world_band`, which divides by `site_band_units` (`world.h`). Scaling by
     * a DIFFERENT divisor made the round trip inexact: at the default site 5
     * against 3, so **a v10 save loaded as a world 1.67x taller than the one
     * written** -- 7,860 of 9,216 tiles deriving a band the file did not
     * record, measured before the fix.
     *
     * AND IT WAS NOT ONLY A RESCALE. `world_band` clamps at
     * `site_band_count - 1`, so file bands 14 and 15 BOTH landed on 22 -- 956
     * tiles at two elevations merged into one, which a rescale can undo and a
     * collapse cannot.
     *
     * `world_band` moved onto `site_band_units` and this migration was not
     * moved with it -- ownership changed and the old copy stayed. `save.h`'s
     * own "steps per band" wording for the rise divisor dates from when it WAS
     * the band unit.
     *
     * WHY THE CHECK NEVER CAUGHT IT: `tests/test_save.c` compared the
     * stored height against `on_disk[i] * site_rise_divisor` -- **the same
     * number this line multiplied by** -- so it round-tripped and passed
     * whether the migration preserved the world or stretched it. A fixture is
     * history only once something INDEPENDENT has
     * validated it; round-tripping does not count. */
    rise = (unsigned)site_band_units(&site);
    for (i = 0; i < WORLD_CELLS; ++i) {
        unsigned band = buf[((size_t)WORLD_CELLS * 3u) + (size_t)i];

        put_u16(&buf[*len + ((size_t)i * 2u)], (uint16_t)(band * rise));
    }
    *len += SAVE_HEIGHT_BYTES;
    /* THE BAND SLOT IS RETIRED BY THIS STEP AND ZEROED HERE, so a migrated file
     * is byte-identical in that region to one written fresh at v11. Leaving the
     * old bands would make two v11 files differ over a field nothing reads --
     * a difference that would show up in a hash comparison and mean nothing. */
    (void)memset(&buf[(size_t)WORLD_CELLS * 3u], 0, (size_t)WORLD_CELLS);
    return SAVE_OK;
}

/* `[11 -> 12: THE PAYLOAD DOES NOT MOVE, AND THAT IS A PROPERTY TO STATE
 *   RATHER THAN A CONVENIENCE TO ENJOY.]`
 *
 * Schema 12 adds `world_w`/`world_h` to the HEADER. `read_header` fills them
 * before the chain ever runs, and an older file leaves them zero -- UNKNOWN --
 * which the size check treats as "does not say" rather than as a mismatch. So
 * there is nothing for this step to do to the buffer.
 *
 * Inert steps cannot distinguish "ran in order" from "ran at
 * all". THIS STEP IS INERT AND THEREFORE PROVES NOTHING ABOUT ORDERING. It is
 * here because the chain refuses a NULL entry, and it is written out rather
 * than left as a NULL-with-a-special-case so the runner keeps one rule.
 *
 * `migrate_1_to_2` is the precedent: 1 -> 2 also changed only the header. */
static save_result_t migrate_11_to_12(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_11_to_12(uint8_t *buf, size_t *len, size_t cap)
{
    (void)buf; (void)len; (void)cap;
    return SAVE_OK;
}

/* 12 -> 13: FIRST TIDE. The slice block, meaning "a pre-slice colony": no
 * camp, every pawn joined (it was one colony), anything carried is stone (the
 * only material there was), wake spots unknown (the loader uses where each
 * pawn stands), and props to be derived from the terrain on load -- exactly
 * what the renderer derived before props were stored. */
static save_result_t migrate_12_to_13(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_12_to_13(uint8_t *buf, size_t *len, size_t cap)
{
    uint8_t *o;
    int      i;

    if ((*len + SAVE_SLICE_BYTES) > cap) { return SAVE_ERR_MIGRATE; }
    o = &buf[*len];
    (void)memset(o, 0, SAVE_SLICE_BYTES);
    o[0] = (uint8_t)SAVE_SLICE_FLAG_DERIVE_PROPS;
    put_u32(&o[2], 0xFFFFFFFFu);
    /* A fallen colony's run is over; the fall flag sits in the scalar block. */
    if (buf[((size_t)WORLD_CELLS * 6u) + 3u] != 0u) {
        o[10] = (uint8_t)SIM_RUN_COLONY_FELL;
    }
    for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
        uint8_t *q = &o[SAVE_SLICE_HEAD + ((size_t)i * SAVE_SLICE_PAWN)];

        q[0] = 1u;                       /* joined */
        q[1] = (uint8_t)ITEM_STONE;      /* carry kind */
        put_u32(&q[8], 0xFFFFFFFFu);     /* wake tile unknown */
    }
    *len += SAVE_SLICE_BYTES;
    return SAVE_OK;
}

/* 13 -> 14: THE SHORE. Nothing dug, cut, drifted or warned yet, and the
 * flats' stone veins are clay beds now: a vein marked MINE is marked DIG. */
static save_result_t migrate_13_to_14(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_13_to_14(uint8_t *buf, size_t *len, size_t cap)
{
    int i;

    if ((*len + SAVE_SHORE_BYTES) > cap) { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[*len], 0, SAVE_SHORE_BYTES);
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((buf[i] == (uint8_t)K_VEIN) &&
            (buf[(size_t)WORLD_CELLS + (size_t)i] == (uint8_t)DESIG_MINE)) {
            buf[(size_t)WORLD_CELLS + (size_t)i] = (uint8_t)DESIG_DIG;
        }
    }
    *len += SAVE_SHORE_BYTES;
    return SAVE_OK;
}

/* 14 -> 15: the standing order for danger. Byte [5] of the shore head is
 * zero in every schema-14 file, and zero is EVERYONE HOME: nothing to write,
 * only the reserved byte to check. Like 5 -> 6. */
static save_result_t migrate_14_to_15(uint8_t *buf, size_t *len, size_t cap);

/* cppcheck-suppress constParameterCallback */
static save_result_t migrate_14_to_15(uint8_t *buf, size_t *len, size_t cap)
{
    (void)cap;
    if (*len < SAVE_PAYLOAD_V14_FIXED)                 { return SAVE_ERR_MIGRATE; }
    if (buf[*len - SAVE_SHORE_BYTES + 5u] != 0u)       { return SAVE_ERR_MIGRATE; }
    return SAVE_OK;
}

/* 15 -> 16: THE NEEDS. Everyone as fed, warm and rested as can be, nobody at
 * an errand, no food on the ground (the loader grows it), and a finished
 * camp's hearth lit as a new one would be. */
static save_result_t migrate_15_to_16(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_15_to_16(uint8_t *buf, size_t *len, size_t cap)
{
    uint8_t       *o;
    const uint8_t *slice;
    int            i;

    if (*len < SAVE_PAYLOAD_V14_FIXED)                 { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_NEEDS_BYTES) > cap)               { return SAVE_ERR_MIGRATE; }
    slice = &buf[*len - SAVE_SHORE_BYTES - SAVE_SLICE_BYTES];
    o = &buf[*len];
    (void)memset(o, 0, SAVE_NEEDS_BYTES);
    if (slice[1] == (uint8_t)CAMP_DONE) {
        put_u16(&o[0], (uint16_t)(SIM_HEARTH_START_WOOD * SIM_HEARTH_WOOD_TICKS));
    }
    for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
        uint8_t *q = &o[SAVE_NEEDS_HEAD + ((size_t)i * SAVE_NEEDS_PAWN)];
        int      k;

        for (k = 0; k < NEED_COUNT; ++k) {
            put_u16(&q[(size_t)k * 2u], (uint16_t)SIM_NEED_MAX);
        }
        put_u32(&q[12], 0xFFFFFFFFu);
    }
    *len += SAVE_NEEDS_BYTES;
    return SAVE_OK;
}

/* SCHEMA 17: the channel marks. A file written before them has none, and they
 * cannot be recovered from the terrain (see save.h), so the band is zeroed:
 * such a colony loads with no banks drawn rather than with another map's. */
static save_result_t migrate_16_to_17(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_16_to_17(uint8_t *buf, size_t *len, size_t cap)
{
    if (*len < SAVE_PAYLOAD_V16_FIXED)    { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_CHAN_BYTES) > cap)   { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[*len], 0, SAVE_CHAN_BYTES);
    *len += SAVE_CHAN_BYTES;
    return SAVE_OK;
}

/* SCHEMA 18: the site and the sea. A file written before them has no record of
 * either -- but it DOES imply one, and that is what makes this migration sound
 * rather than an invention.
 *
 * THE TEST, APPLIED: "a migration may preserve what a file implies; it may
 * not invent what a file lacks." Every schema-17 file was written by a build in
 * which the site was `site_default` and every tide mark was a compile-time
 * constant of exactly the values that default now carries -- `world.c` set it
 * on every world and nothing could change it (`site_default` was the only
 * producer). So today's values are not a guess about those
 * files: they are the only values those files could have had. That is the same
 * argument `migrate_4_to_5` won on `seen -> 1` and `band -> 0` lost on.
 *
 * `[AND IT IS THE LAST FILE FOR WHICH THAT IS TRUE.]` The moment the generator
 * lands, a schema-18 file carries its own site and this reasoning stops
 * applying to anything newer -- which is fine, because nothing newer will need
 * it. Written down because a successor extending this step to schema 19 would
 * be extending an argument that has expired. */
static save_result_t migrate_17_to_18(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_17_to_18(uint8_t *buf, size_t *len, size_t cap)
{
    site_t   s;
    region_t r;

    if (*len < SAVE_PAYLOAD_V17_FIXED)  { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_SITE_BYTES) > cap) { return SAVE_ERR_MIGRATE; }
    site_default(&s);
    region_default(&r);
    /* THE TIDE THAT FILE PLAYED, not today's default: its phase and cycle count
     * are ticks of a 6,000-tick tide. */
    s.cycle_ticks = (uint16_t)V7_CYCLE_TICKS;
    r.cycle_ticks = (uint16_t)V7_CYCLE_TICKS;
    s.spring_period = site_spring_period(&s);
    r.spring_period = s.spring_period;
    site_store(&s, &buf[*len]);
    region_store(&r, &buf[*len + (size_t)SITE_STORE_BYTES]);
    *len += SAVE_SITE_BYTES;
    return SAVE_OK;
}

/* SCHEMA 19: the world the island is one of. A schema-18 file has no record of
 * one -- and unlike the site, it does not IMPLY one either, which is the
 * distinction the test turns on.
 *
 * WHAT THE FILE DOES IMPLY IS A WORLD OF EXACTLY ONE ISLAND. Every schema-18
 * file was written by a build in which no generator existed: `site_default`
 * was the only producer, `world_init` set it on every world, and there was
 * nothing else out there to record. So "one sea, one island, the colony on it"
 * is not a guess about those files -- it is the whole world they had, and it
 * is what `overworld_default` says.
 *
 * `[AND IT IS BUILT FROM THE FILE'S OWN SITE, NOT FROM TODAY'S DEFAULT.]` The
 * pair in front of this block is what that save actually played, and a
 * migration that stamped `site_default` over it would quietly re-scale a world
 * whose site had been jittered -- the very defect schema 18 exists to prevent,
 * reintroduced by the step that follows it. The step reads the file's site and
 * sea back out and builds the one-island world around THEM.
 *
 * INVENTING FORTY ISLANDS WOULD BE THE OTHER THING THE TEST FORBIDS. A migrated save
 * has a one-island chart, which is true: that colony's world had one island. */
static save_result_t migrate_18_to_19(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_18_to_19(uint8_t *buf, size_t *len, size_t cap)
{
    static overworld_t o;   /* 12 KiB: not a stack frame on a handheld */
    site_t             s;
    region_t           r;
    size_t             site_at;

    if (*len < SAVE_PAYLOAD_V18_FIXED)       { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_OVERWORLD_BYTES) > cap) { return SAVE_ERR_MIGRATE; }
    site_at = *len - SAVE_SITE_BYTES;
    if (site_load(&s, &buf[site_at]) == 0)   { return SAVE_ERR_MIGRATE; }
    if (region_load(&r, &buf[site_at + (size_t)SITE_STORE_BYTES]) == 0) {
        return SAVE_ERR_MIGRATE;
    }
    overworld_default(&o);
    /* The file's own pair, over the default's -- see above. The seed and the
     * index the default wrote are kept: they are this world's identity, and
     * the site the file carries had them too. */
    s.seed        = o.site[0].seed;
    s.index       = 0u;
    r.seed        = o.region[0].seed;
    r.index       = 0u;
    r.site_n      = 1u;
    o.site[0]     = s;
    o.region[0]   = r;
    if (overworld_check(&o) != SITE_OK)      { return SAVE_ERR_MIGRATE; }
    overworld_store(&o, &buf[*len]);
    *len += SAVE_OVERWORLD_BYTES;
    return SAVE_OK;
}

/* SCHEMA 20: WHO KNOWS WHAT. A schema-19 file holds one shared fog bitmap and
 * no owners, so there is nobody to hand its knowledge to.
 *
 * SO IT BECOMES THE RECORD, AND THAT IS THE ONLY HONEST DESTINATION. `kept` is
 * ownerless knowledge by definition (what is written down outlives the
 * writer), and it is what
 * the old bitmap already behaved like: it never contracted, and no death ever
 * took anything out of it. Migrating it to `kept` reproduces the old file's
 * behaviour exactly -- that colony's map does not shrink when somebody dies,
 * because it never did.
 *
 * DEALING IT OUT AMONG THE LIVING WOULD BE AN INVENTION. The file
 * does not say who saw what; splitting it by proximity or by index would put a
 * fact in the save that was never in it, and the first death would then delete
 * ground the player had been looking at for an hour.
 *
 * `own` AND `told` COME OUT EMPTY, WHICH IS TRUE: nobody in that file has a
 * personal history of anywhere. They fill in from the first tick, because
 * presence marks every tick unconditionally.
 *
 * AND THE MEMORY BLOCK COMES OUT ZERO. A pre-20 file never recorded what
 * ground LOOKED like, only that it had been seen, so there is nothing to
 * restore. `save_read` fills it from the world for these files -- see
 * `world_refresh_memory`, which is the only claim they support. */
static save_result_t migrate_19_to_20(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_19_to_20(uint8_t *buf, size_t *len, size_t cap)
{
    size_t kept_at;
    size_t fog_at = (size_t)WORLD_CELLS * 4u;
    int    i;

    if (*len < SAVE_PAYLOAD_V19_FIXED)    { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_KNOW_BYTES) > cap)   { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[*len], 0, SAVE_KNOW_BYTES);
    /* `kept` sits after the two per-colonist planes. The offset is spelled the
     * way `vis_store` lays it out rather than as a number. */
    kept_at = *len + ((size_t)WORLD_MAX_PAWNS * 2u * TW_KNOW_BYTES);
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (buf[fog_at + (size_t)i] == 0u) { continue; }
        buf[kept_at + ((size_t)(unsigned)i >> 3)] |=
            (uint8_t)(1u << ((unsigned)i & 7u));
    }
    *len += SAVE_KNOW_BYTES;
    return SAVE_OK;
}

/* 20 -> 21: what the colony has watched of the tide and its tide pole.
 * Both take reserved bytes in heads that already exist and every
 * schema-20 file holds as zero -- stage NOTHING, no mark, no pole, which is
 * what such a colony has. Nothing to write, only the reserved bytes to check.
 * Like 5 -> 6 and 14 -> 15. */
static save_result_t migrate_20_to_21(uint8_t *buf, size_t *len, size_t cap);

/* cppcheck-suppress constParameterCallback */
static save_result_t migrate_20_to_21(uint8_t *buf, size_t *len, size_t cap)
{
    size_t slice_at;
    size_t needs_at;
    size_t i;

    (void)cap;
    if (*len < SAVE_PAYLOAD_V20_FIXED) { return SAVE_ERR_MIGRATE; }
    needs_at = *len - SAVE_KNOW_BYTES - SAVE_OVERWORLD_BYTES - SAVE_SITE_BYTES
               - SAVE_CHAN_BYTES - SAVE_NEEDS_BYTES;
    slice_at = needs_at - SAVE_SHORE_BYTES - SAVE_SLICE_BYTES;
    for (i = 19u; i < (size_t)SAVE_SLICE_HEAD; ++i) {
        if (buf[slice_at + i] != 0u) { return SAVE_ERR_MIGRATE; }
    }
    for (i = 12u; i <= 21u; ++i) {
        if (buf[needs_at + i] != 0u) { return SAVE_ERR_MIGRATE; }
    }
    return SAVE_OK;
}

/* 21 -> 22: THE FIRE. The needs head's bytes 22..31 are reserved zero in
 * every schema-21 file, and zero fuel is "no fire", which is what a colony
 * saved before fires had. Nothing to write, only the reserved bytes to check.
 * Like 5 -> 6, 14 -> 15 and 20 -> 21. */
static save_result_t migrate_21_to_22(uint8_t *buf, size_t *len, size_t cap);

/* cppcheck-suppress constParameterCallback */
static save_result_t migrate_21_to_22(uint8_t *buf, size_t *len, size_t cap)
{
    size_t needs_at;
    size_t i;

    (void)cap;
    if (*len < SAVE_PAYLOAD_V20_FIXED) { return SAVE_ERR_MIGRATE; }
    needs_at = *len - SAVE_KNOW_BYTES - SAVE_OVERWORLD_BYTES - SAVE_SITE_BYTES
               - SAVE_CHAN_BYTES - SAVE_NEEDS_BYTES;
    for (i = 22u; i < (size_t)SAVE_NEEDS_HEAD; ++i) {
        if (buf[needs_at + i] != 0u) { return SAVE_ERR_MIGRATE; }
    }
    return SAVE_OK;
}

/* 22 -> 23: THIRST AND THE SEEPS. Two writes, unlike its three
 * predecessors: a pre-23 file reads thirst as ZERO, which is a colony that
 * dies of it on the first tick, so everyone is given a full one -- 15 -> 16's
 * rule for the needs it introduced. The seep block is appended zeroed and the
 * LOADER lays fresh seeps when it reads a count of zero, which is what
 * `worldgen_reeds` does for a pre-reeds file. */
static save_result_t migrate_22_to_23(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_22_to_23(uint8_t *buf, size_t *len, size_t cap)
{
    size_t needs_at;
    int    i;

    if (*len < SAVE_PAYLOAD_V20_FIXED)       { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_SEEPS_BYTES) > cap)     { return SAVE_ERR_MIGRATE; }
    needs_at = *len - SAVE_KNOW_BYTES - SAVE_OVERWORLD_BYTES - SAVE_SITE_BYTES
               - SAVE_CHAN_BYTES - SAVE_NEEDS_BYTES;
    for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
        uint8_t *q = &buf[needs_at + SAVE_NEEDS_HEAD + ((size_t)i * SAVE_NEEDS_PAWN)];

        if ((q[18] != 0u) || (q[19] != 0u)) { return SAVE_ERR_MIGRATE; }
        put_u16(&q[18], (uint16_t)SIM_NEED_MAX);
    }
    (void)memset(&buf[*len], 0, SAVE_SEEPS_BYTES);
    *len += SAVE_SEEPS_BYTES;
    return SAVE_OK;
}

/* 23 -> 24: THE MOON. The tide's reserved word carries it in bytes
 * 21..22, zero in every schema-23 file -- and zero is NOT the honest reading
 * here, unlike `fall` and the bell. Zero is NEW MOON, and a colony saved on
 * day three did not wake to one: the moon has been running since tick 0.
 *
 * SO IT IS RECONSTRUCTED FROM THE CLOCK, which is exact. `world_init` starts
 * the moon at 0 and `tide_tick` advances it once a tick beside the phase, so
 * `tick % WORLD_MOON_TICKS` IS the moon -- no approximation and no drift.
 * 22 -> 23's rule (a need this schema introduced gets a true value rather than
 * a zero one) applied to a clock instead of a need.
 *
 * WHAT AN OLD SAVE DOES NOT GET BACK is its old spring rhythm, and that is
 * stated rather than hidden. Springs used to come every `spring_period` cycles
 * off a drawn number; they now come at the syzygies, so a loaded world's next
 * spring may fall on a different cycle from the one it was heading for. The
 * water itself is unmoved -- waterline, phase, cycle and the wet map are all
 * carried -- and the schema-7 note's argument holds: the tide steps toward a
 * target derived from phase, so a changed target converges within ticks rather
 * than teleporting. `site_load` re-derives the stale period (site.c).
 *
 * THE TICK LIVES IN THE COLONY BLOCK, so the offset walk is the tail order in
 * reverse: seeps, know, overworld, site, chan, needs, shore, slice, height,
 * moisture(+phase), colony. The FRONT half -- tide scalars then the candidate
 * queue then the recall bands -- is walked forward from `WORLD_CELLS * 6`,
 * which is where `tide_store` puts them. */
static save_result_t migrate_23_to_24(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_23_to_24(uint8_t *buf, size_t *len, size_t cap)
{
    size_t   tide_at = (size_t)WORLD_CELLS * 6u;
    size_t   colony_at;
    uint32_t cand;
    uint32_t tick;
    uint32_t moon;

    (void)cap;
    if (*len < SAVE_PAYLOAD_V23_FIXED) { return SAVE_ERR_MIGRATE; }
    if ((buf[tide_at + 21u] != 0u) || (buf[tide_at + 22u] != 0u)) {
        return SAVE_ERR_MIGRATE;
    }
    cand = get_u32(&buf[tide_at + 12u]);
    if (cand > (uint32_t)WORLD_CELLS) { return SAVE_ERR_MIGRATE; }
    colony_at = tide_at + (size_t)SAVE_TIDE_SCALARS + ((size_t)cand * 2u)
                + (size_t)SAVE_RECALL_BANDS;
    if ((colony_at + (size_t)SAVE_COLONY_BYTES) > *len) {
        return SAVE_ERR_MIGRATE;
    }
    /* A file with no colony in it (`--savestorm`) has no clock to read, and
     * new moon is then the only answer there is. */
    if (get_u16(&buf[colony_at]) == (uint16_t)SAVE_PAWN_N_UNKNOWN) {
        return SAVE_OK;
    }
    tick = get_u32(&buf[colony_at + 4u]);
    moon = tick % (uint32_t)WORLD_MOON_TICKS;
    buf[tide_at + 21u] = (uint8_t)(moon & 0xFFu);
    buf[tide_at + 22u] = (uint8_t)((moon >> 8) & 0xFFu);
    return SAVE_OK;
}

/* 24 -> 25: THE ROLES BYTE. Its bits were the mining game's eight names,
 * of which the sim read three: MINER (0x01) or BUILDER (0x04) took all labour,
 * HAULER (0x10) the carrying. Schema 25's bits are SIM_ROLES as it stood then:
 * the seven kinds of labour in bits 0..6 and carrying (then CARRIER, now
 * HAULER) in bit 7, written here as
 * literals because a migration describes one schema, not the current table.
 * The five names the sim never read carry nothing across. */
static save_result_t migrate_24_to_25(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_24_to_25(uint8_t *buf, size_t *len, size_t cap)
{
    size_t   tide_at = (size_t)WORLD_CELLS * 6u;
    size_t   colony_at;
    uint32_t cand;
    int      i;

    (void)cap;
    if (*len < SAVE_PAYLOAD_V23_FIXED) { return SAVE_ERR_MIGRATE; }
    cand = get_u32(&buf[tide_at + 12u]);
    if (cand > (uint32_t)WORLD_CELLS) { return SAVE_ERR_MIGRATE; }
    colony_at = tide_at + (size_t)SAVE_TIDE_SCALARS + ((size_t)cand * 2u)
                + (size_t)SAVE_RECALL_BANDS;
    if ((colony_at + (size_t)SAVE_COLONY_BYTES) > *len) {
        return SAVE_ERR_MIGRATE;
    }
    if (get_u16(&buf[colony_at]) == (uint16_t)SAVE_PAWN_N_UNKNOWN) {
        return SAVE_OK;
    }
    for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
        uint8_t *r = &buf[colony_at + (size_t)SAVE_COLONY_HEAD
                          + ((size_t)i * (size_t)SAVE_PAWN_BYTES) + 20u];
        uint8_t  was = *r;
        uint8_t  now = 0u;

        if ((was & 0x05u) != 0u) { now = (uint8_t)(now | 0x7Fu); }
        if ((was & 0x10u) != 0u) { now = (uint8_t)(now | 0x80u); }
        *r = now;
    }
    return SAVE_OK;
}

/* 25 -> 26: THE ROLES WIDEN. The pawn record's roles byte moves, bit for
 * bit, into the people block appended at the end as a u16; the byte is left
 * zero. Every schema-25 file predates belief, so every pawn gets it full. */
static save_result_t migrate_25_to_26(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_25_to_26(uint8_t *buf, size_t *len, size_t cap)
{
    size_t   tide_at = (size_t)WORLD_CELLS * 6u;
    size_t   colony_at;
    uint8_t *people;
    uint32_t cand;
    int      i;

    if (*len < SAVE_PAYLOAD_V23_FIXED)        { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_PEOPLE_BYTES) > cap)      { return SAVE_ERR_MIGRATE; }
    cand = get_u32(&buf[tide_at + 12u]);
    if (cand > (uint32_t)WORLD_CELLS) { return SAVE_ERR_MIGRATE; }
    colony_at = tide_at + (size_t)SAVE_TIDE_SCALARS + ((size_t)cand * 2u)
                + (size_t)SAVE_RECALL_BANDS;
    if ((colony_at + (size_t)SAVE_COLONY_BYTES) > *len) {
        return SAVE_ERR_MIGRATE;
    }
    people = &buf[*len];
    (void)memset(people, 0, SAVE_PEOPLE_BYTES);
    *len += SAVE_PEOPLE_BYTES;
    if (get_u16(&buf[colony_at]) == (uint16_t)SAVE_PAWN_N_UNKNOWN) {
        return SAVE_OK;
    }
    for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
        uint8_t *r = &buf[colony_at + (size_t)SAVE_COLONY_HEAD
                          + ((size_t)i * (size_t)SAVE_PAWN_BYTES) + 20u];
        uint8_t *q = &people[(size_t)i * SAVE_PEOPLE_PAWN];

        put_u16(&q[0], (uint16_t)*r);
        q[2] = (uint8_t)SIM_BELIEF_FULL;
        *r = 0u;
    }
    return SAVE_OK;
}

/* 26 -> 27: PRACTICE. Appended zeroed: every schema-26 colonist is green. */
static save_result_t migrate_26_to_27(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_26_to_27(uint8_t *buf, size_t *len, size_t cap)
{
    if (*len < SAVE_PAYLOAD_V26_FIXED)          { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_PRACTICE_BYTES) > cap)      { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[*len], 0, SAVE_PRACTICE_BYTES);
    *len += SAVE_PRACTICE_BYTES;
    return SAVE_OK;
}

/* 27 -> 28: THE EIGHT ROLES FOLD INTO FIVE ACTIVITIES. Schema 27's bits and
 * units were QUARRIER 5760, WOODCUTTER 3840, CLAY DIGGER 5632, REED CUTTER
 * 2560, RAKER 2560, GATHERER 1920, BUILDER 300, HAULER 1200; schema 28's are
 * DIG 5760, CUT 3840, GATHER 2560, BUILD 300, HAUL 1200. Literals, because a
 * migration describes two schemas, not the current table. A role bit sets its
 * activity's bit. Practice is scaled to the new unit, so a step reached stays
 * reached, and the activity keeps the highest of the roles folded into it. */
static save_result_t migrate_27_to_28(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_27_to_28(uint8_t *buf, size_t *len, size_t cap)
{
    static const uint8_t  TO[8]    = { 0u, 1u, 0u, 1u, 2u, 2u, 3u, 4u };
    static const uint16_t OLD_U[8] = { 5760u, 3840u, 5632u, 2560u,
                                       2560u, 1920u, 300u, 1200u };
    static const uint16_t NEW_U[5] = { 5760u, 3840u, 2560u, 300u, 1200u };
    uint8_t *people;
    uint8_t *prac;
    int      i;
    int      r;

    (void)cap;
    if (*len < SAVE_PAYLOAD_V27_FIXED) { return SAVE_ERR_MIGRATE; }
    prac   = &buf[*len - SAVE_PRACTICE_BYTES];
    people = &buf[*len - SAVE_PRACTICE_BYTES - SAVE_PEOPLE_BYTES];
    for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
        uint8_t *pp  = &people[(size_t)i * SAVE_PEOPLE_PAWN];
        uint8_t *q   = &prac[(size_t)i * SAVE_PRACTICE_PAWN];
        uint16_t was = get_u16(&pp[0]);
        uint16_t now = 0u;
        uint32_t best[5] = { 0u, 0u, 0u, 0u, 0u };

        for (r = 0; r < 8; ++r) {
            uint32_t to  = TO[r];
            uint32_t got = ((uint32_t)get_u16(&q[(size_t)r * 2u]) * NEW_U[to]) / OLD_U[r];

            if ((was & (uint16_t)(1u << (unsigned)r)) != 0u) {
                now = (uint16_t)(now | (1u << to));
            }
            if (got > best[to]) { best[to] = got; }
        }
        put_u16(&pp[0], now);
        for (r = 0; r < SIM_ROLE_MAX; ++r) {
            uint32_t v   = (r < 5) ? best[r] : 0u;
            uint32_t top = (r < 5) ? ((uint32_t)NEW_U[r] * SIM_PRAC_AT_3) : 0u;

            put_u16(&q[(size_t)r * 2u], (uint16_t)((v > top) ? top : v));
        }
    }
    return SAVE_OK;
}

/* 28 -> 29: TENURE. Appended zeroed: nobody recorded when anyone joined, so
 * all count as founders and succession falls to the lowest index. */
static save_result_t migrate_28_to_29(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_28_to_29(uint8_t *buf, size_t *len, size_t cap)
{
    if (*len < SAVE_PAYLOAD_V27_FIXED)       { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_TENURE_BYTES) > cap)    { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[*len], 0, SAVE_TENURE_BYTES);
    *len += SAVE_TENURE_BYTES;
    return SAVE_OK;
}

/* 29 -> 30: THE YEAR. Appended zeroed; the load reads the unset flag. */
static save_result_t migrate_29_to_30(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_29_to_30(uint8_t *buf, size_t *len, size_t cap)
{
    if (*len < SAVE_PAYLOAD_V29_FIXED)       { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_SEASON_BYTES) > cap)    { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[*len], 0, SAVE_SEASON_BYTES);
    *len += SAVE_SEASON_BYTES;
    return SAVE_OK;
}

/* 30 -> 31: THE ARRIVAL CLOCK. Appended zeroed; the load reads the unset flag. */
static save_result_t migrate_30_to_31(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_30_to_31(uint8_t *buf, size_t *len, size_t cap)
{
    if (*len < SAVE_PAYLOAD_V30_FIXED)       { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_ARRIVAL_BYTES) > cap)   { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[*len], 0, SAVE_ARRIVAL_BYTES);
    *len += SAVE_ARRIVAL_BYTES;
    return SAVE_OK;
}

/* 31 -> 32: WRECKAGE. Appended zeroed; the load reads the unset flag. */
static save_result_t migrate_31_to_32(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_31_to_32(uint8_t *buf, size_t *len, size_t cap)
{
    if (*len < SAVE_PAYLOAD_V31_FIXED)       { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_WRECK_BYTES) > cap)     { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[*len], 0, SAVE_WRECK_BYTES);
    *len += SAVE_WRECK_BYTES;
    return SAVE_OK;
}

/* 32 -> 33: THE FIRE'S FLAG takes wreckage's reserved byte 6, so the layout
 * does not move. A 32 file holds zero there; the load reads a fire still
 * burning as one that was lit. */
static save_result_t migrate_32_to_33(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_32_to_33(uint8_t *buf, size_t *len, size_t cap)
{
    (void)buf; (void)cap;
    if (*len < SAVE_PAYLOAD_V32_FIXED) { return SAVE_ERR_MIGRATE; }
    return SAVE_OK;
}

/* 33 -> 34: THE SHORT SPELL'S FLAG takes wreckage's last reserved byte, 7,
 * so the layout does not move. A 33 file holds zero there: the spell's line
 * is owed, as it would be had it never been said. */
static save_result_t migrate_33_to_34(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_33_to_34(uint8_t *buf, size_t *len, size_t cap)
{
    (void)buf; (void)cap;
    if (*len < SAVE_PAYLOAD_V32_FIXED) { return SAVE_ERR_MIGRATE; }
    return SAVE_OK;
}

/* 34 -> 35: THE WARNED CLIMB'S FLOOR takes each practice record's reserved
 * byte, 33, so the layout does not move. A 34 file holds zero there: no
 * floor, which is how a warned colonist walked home before. */
static save_result_t migrate_34_to_35(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_34_to_35(uint8_t *buf, size_t *len, size_t cap)
{
    (void)buf; (void)cap;
    if (*len < SAVE_PAYLOAD_V32_FIXED) { return SAVE_ERR_MIGRATE; }
    return SAVE_OK;
}

/* 35 -> 36: THE LATER-TIDE LINE'S FLAG takes the arrival head's reserved byte,
 * 1, so the layout does not move. A 35 file holds zero there: the line is owed,
 * and on a cycle that divides the day it stays owed for ever. */
static save_result_t migrate_35_to_36(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_35_to_36(uint8_t *buf, size_t *len, size_t cap)
{
    (void)buf; (void)cap;
    if (*len < SAVE_PAYLOAD_V32_FIXED) { return SAVE_ERR_MIGRATE; }
    return SAVE_OK;
}

/* 36 -> 37: THE STORMS, a block on the end. Zero is a colony no storm
 * has come for, and one past its first spring tide is given its storm at the
 * next high water like any other. */
static save_result_t migrate_36_to_37(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_36_to_37(uint8_t *buf, size_t *len, size_t cap)
{
    if (*len < SAVE_PAYLOAD_V32_FIXED)   { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_STORM_BYTES) > cap) { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[*len], 0, SAVE_STORM_BYTES);
    *len += SAVE_STORM_BYTES;
    return SAVE_OK;
}

/* 37 -> 38: THE NIGHT'S STORIES, a block on the end. Zero is a colony
 * nobody has told anything in, which is every colony before them. */
static save_result_t migrate_37_to_38(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_37_to_38(uint8_t *buf, size_t *len, size_t cap)
{
    if (*len < SAVE_PAYLOAD_V37_FIXED)  { return SAVE_ERR_MIGRATE; }
    if ((*len + SAVE_TALE_BYTES) > cap) { return SAVE_ERR_MIGRATE; }
    (void)memset(&buf[*len], 0, SAVE_TALE_BYTES);
    *len += SAVE_TALE_BYTES;
    return SAVE_OK;
}

/* 38 -> 39: THE FOOD A STORM TOOK, in four bytes the storms' block kept at
 * zero. Zero says it took none, which is all an older save can say. */
static save_result_t migrate_38_to_39(uint8_t *buf, size_t *len, size_t cap);

static save_result_t migrate_38_to_39(uint8_t *buf, size_t *len, size_t cap)
{
    (void)buf; (void)cap;
    if (*len < SAVE_PAYLOAD_V38_FIXED) { return SAVE_ERR_MIGRATE; }
    return SAVE_OK;
}

static const migrate_fn MIGRATIONS[39] = {
    NULL, migrate_1_to_2, migrate_2_to_3, NULL, migrate_4_to_5, migrate_5_to_6,
    migrate_6_to_7, migrate_7_to_8, migrate_8_to_9, migrate_9_to_10,
    migrate_10_to_11, migrate_11_to_12, migrate_12_to_13, migrate_13_to_14,
    migrate_14_to_15, migrate_15_to_16, migrate_16_to_17, migrate_17_to_18,
    migrate_18_to_19, migrate_19_to_20, migrate_20_to_21, migrate_21_to_22,
    migrate_22_to_23, migrate_23_to_24, migrate_24_to_25, migrate_25_to_26,
    migrate_26_to_27, migrate_27_to_28, migrate_28_to_29, migrate_29_to_30,
    migrate_30_to_31, migrate_31_to_32, migrate_32_to_33, migrate_33_to_34,
    migrate_34_to_35, migrate_35_to_36, migrate_36_to_37,
    migrate_37_to_38, migrate_38_to_39
};

static void needs_store(const world_t *world, const sim_t *sim, uint8_t *out)
{
    size_t base = SAVE_NEEDS_HEAD + ((size_t)SAVE_COLONY_PAWNS * SAVE_NEEDS_PAWN);
    int    i;

    (void)memset(out, 0, SAVE_NEEDS_BYTES);
    if (sim != NULL) {
        put_u16(&out[0], sim->camp.hearth);
        /* `[schema 21]` THE TIDE POLE, in bytes this head has always
         * reserved. It rides with the needs block rather than the shore one
         * only because the shore head has no room left: [8..27] there is the
         * sea's tally. Which head a field sits in is a fact about the FILE,
         * not about the field. */
        out[12] = sim->pole.state;
        out[13] = sim->pole.band;
        out[14] = sim->pole.have[ITEM_WOOD];
        out[15] = sim->pole.have[ITEM_STONE];
        put_u32(&out[16], (uint32_t)sim->pole.tile);
        /* `[schema 21]` This cycle's watch, beside the pole for the same
         * reason: the slice head's reserved run was full. */
        out[20] = sim->watch_seen;
        out[21] = sim->watch_high;
        /* `[schema 22]` The fire, in the head's last reserved run. */
        put_u32(&out[22], (uint32_t)sim->fire.tile);
        put_u16(&out[26], sim->fire.fuel);
        /* What the evenings have readied, and stable, in the
         * head's last unused bytes: every older file holds zero, which is
         * nothing readied and never stable. */
        out[2]  = sim->ready[FIRESIDE_FOOD];
        out[3]  = sim->ready[FIRESIDE_REED];
        out[28] = sim->ready[FIRESIDE_CLAY];
        out[29] = sim->stable_run;
        out[30] = sim->stable_reached;
        out[31] = sim->talk_said[4];
        for (i = ITEM_KINDS_V14; i < ITEM_KINDS; ++i) {
            put_u32(&out[4 + ((size_t)(i - ITEM_KINDS_V14) * 4u)], sim->sea_lost[i]);
        }
        for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
            const pawn_t *p = &sim->pawn[i];
            uint8_t      *q = &out[SAVE_NEEDS_HEAD + ((size_t)i * SAVE_NEEDS_PAWN)];
            int           k;

            /* The first three at k*2 where they have always been; THIRST in
              * the record's reserved tail (schema 23), because k*2 for a
              * fourth would land on `need_empty` at [6]. */
            for (k = 0; k < SAVE_NEEDS_V16_COUNT; ++k) {
                put_u16(&q[(size_t)k * 2u], p->need[k]);
            }
            put_u16(&q[18], p->need[NEED_THIRST]);
            put_u16(&q[6], p->need_empty);
            q[8] = p->need_act;
            q[9] = p->need_told;
            put_u16(&q[10], p->need_timer);
            put_u32(&q[12], (uint32_t)p->need_tile);
            q[16] = p->need_cooked;
            /* The evening's work in hand and the nights' sleep,
             * two bits each, in the record's unused byte. */
            q[17] = (uint8_t)((p->fside & 0x3u) | ((p->slept_now & 0x3u) << 2) |
                              ((p->slept_last & 0x3u) << 4));
        }
    }
    (void)memcpy(&out[base], world->cockle, (size_t)WORLD_CELLS);
    (void)memcpy(&out[base + (size_t)WORLD_CELLS], world->samphire, (size_t)WORLD_CELLS);
}

static void needs_load(world_t *world, sim_t *sim, int colony, const uint8_t *in)
{
    size_t base = SAVE_NEEDS_HEAD + ((size_t)SAVE_COLONY_PAWNS * SAVE_NEEDS_PAWN);
    int    i;

    (void)memcpy(world->cockle, &in[base], (size_t)WORLD_CELLS);
    (void)memcpy(world->samphire, &in[base + (size_t)WORLD_CELLS], (size_t)WORLD_CELLS);
    if ((sim == NULL) || (colony == 0)) { return; }
    sim->camp.hearth = get_u16(&in[0]);
    for (i = ITEM_KINDS_V14; i < ITEM_KINDS; ++i) {
        sim->sea_lost[i] = get_u32(&in[4 + ((size_t)(i - ITEM_KINDS_V14) * 4u)]);
    }
    /* `[schema 21]` The pole. A state the file cannot mean reads as no
     * pole, which is the safe answer: the colony builds another. */
    sim->pole.state = (in[12] <= (uint8_t)POLE_UP) ? in[12] : (uint8_t)POLE_NONE;
    sim->pole.band  = in[13];
    (void)memset(sim->pole.have, 0, sizeof sim->pole.have);
    sim->pole.have[ITEM_WOOD]  = in[14];
    sim->pole.have[ITEM_STONE] = in[15];
    sim->pole.tile  = (int32_t)get_u32(&in[16]);
    sim->watch_seen = in[20];
    sim->watch_high = in[21];
    /* `[schema 22]` The fire. No fuel is no fire, whatever the tile says:
     * a pre-22 file carries zeros here and zero fuel is the honest reading of
     * a colony that had none. */
    sim->fire.tile = (int32_t)get_u32(&in[22]);
    sim->fire.fuel = get_u16(&in[26]);
    (void)memset(sim->ready, 0, sizeof sim->ready);
    sim->ready[FIRESIDE_FOOD] = in[2];
    sim->ready[FIRESIDE_REED] = in[3];
    sim->ready[FIRESIDE_CLAY] = in[28];
    sim->stable_run     = in[29];
    sim->stable_reached = (in[30] != 0u) ? 1u : 0u;
    sim->talk_said[4]   = in[31];
    if ((sim->fire.fuel == 0u) || (sim->fire.tile < 0) ||
        (sim->fire.tile >= WORLD_CELLS)) {
        sim->fire.tile = -1;
        sim->fire.fuel = 0u;
    }
    if ((sim->pole.state == (uint8_t)POLE_NONE) ||
        (sim->pole.tile < 0) || (sim->pole.tile >= WORLD_CELLS)) {
        (void)memset(&sim->pole, 0, sizeof sim->pole);
        sim->pole.tile  = -1;
        sim->pole.state = (uint8_t)POLE_NONE;
    }
    for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
        pawn_t        *p = &sim->pawn[i];
        const uint8_t *q = &in[SAVE_NEEDS_HEAD + ((size_t)i * SAVE_NEEDS_PAWN)];
        int            k;

        for (k = 0; k < SAVE_NEEDS_V16_COUNT; ++k) {
            uint16_t v = get_u16(&q[(size_t)k * 2u]);

            p->need[k] = (v > (uint16_t)SIM_NEED_MAX) ? (uint16_t)SIM_NEED_MAX : v;
        }
        {
            uint16_t v = get_u16(&q[18]);

            p->need[NEED_THIRST] = (v > (uint16_t)SIM_NEED_MAX)
                                       ? (uint16_t)SIM_NEED_MAX : v;
        }
        p->need_empty  = get_u16(&q[6]);
        p->need_act    = (q[8] < (uint8_t)NEED_ACT_COUNT) ? q[8] : (uint8_t)NEED_ACT_NONE;
        p->need_told   = q[9];
        p->need_timer  = get_u16(&q[10]);
        p->need_tile   = (int32_t)get_u32(&q[12]);
        p->need_cooked = q[16];
        p->fside       = (uint8_t)(q[17] & 0x3u);
        p->slept_now   = (uint8_t)((q[17] >> 2) & 0x3u);
        p->slept_last  = (uint8_t)((q[17] >> 4) & 0x3u);
        if ((p->need_tile < 0) || (p->need_tile >= WORLD_CELLS)) {
            p->need_tile = -1;
            p->need_act  = (uint8_t)NEED_ACT_NONE;
        }
    }
}

static void shore_store(const world_t *world, const sim_t *sim, uint8_t *out)
{
    size_t base = SAVE_SHORE_HEAD + ((size_t)SAVE_COLONY_PAWNS * SAVE_SHORE_PAWN);
    int    i;

    (void)memset(out, 0, SAVE_SHORE_BYTES);
    if (sim != NULL) {
        out[0] = sim->first_clay;
        out[1] = sim->first_reed;
        out[2] = sim->sea_told;
        out[3] = sim->camp.have[ITEM_CLAY];
        out[4] = sim->camp.have[ITEM_REED];
        out[5] = sim->danger;
        /* The fireside's other bytes, in this head's unused tail: the last
         * line said + 1 and the stable lines said. Zero in older files. */
        out[6]  = sim->talk_last;
        out[28] = sim->talk_said[0];
        out[29] = sim->talk_said[1];
        out[30] = sim->talk_said[2];
        out[31] = sim->talk_said[3];
        /* Lines 65 on outgrew the four bytes above and the colony head's one:
         * the sixth rides the free byte at [7], the seventh the first pawn's
         * spare people byte (see there). Zero in older files. */
        out[7]  = sim->talk_said[5];
        for (i = 0; i < ITEM_KINDS_V14; ++i) {
            put_u32(&out[8 + ((size_t)i * 4u)], sim->sea_lost[i]);
        }
        for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
            uint8_t *q = &out[SAVE_SHORE_HEAD + ((size_t)i * SAVE_SHORE_PAWN)];

            q[0] = sim->pawn[i].home_told;
            q[1] = sim->pawn[i].homeward;
            /* ...and its ticks of fire, in this record's reserved pair. */
            if (sim->pawn[i].sfire_tile >= 0) { put_u16(&q[2], sim->pawn[i].sfire_fuel); }
        }
    }
    (void)memcpy(&out[base], world->clay, (size_t)WORLD_CELLS);
    (void)memcpy(&out[base + (size_t)WORLD_CELLS], world->reed, (size_t)WORLD_CELLS);
    (void)memcpy(&out[base + ((size_t)WORLD_CELLS * 2u)], world->regrow, (size_t)WORLD_CELLS);
    (void)memcpy(&out[base + ((size_t)WORLD_CELLS * 3u)], world->strand, (size_t)WORLD_CELLS);
}

static void shore_load(world_t *world, sim_t *sim, int colony, const uint8_t *in)
{
    size_t base = SAVE_SHORE_HEAD + ((size_t)SAVE_COLONY_PAWNS * SAVE_SHORE_PAWN);
    int    i;

    (void)memcpy(world->clay, &in[base], (size_t)WORLD_CELLS);
    (void)memcpy(world->reed, &in[base + (size_t)WORLD_CELLS], (size_t)WORLD_CELLS);
    (void)memcpy(world->regrow, &in[base + ((size_t)WORLD_CELLS * 2u)], (size_t)WORLD_CELLS);
    (void)memcpy(world->strand, &in[base + ((size_t)WORLD_CELLS * 3u)], (size_t)WORLD_CELLS);
    if ((sim == NULL) || (colony == 0)) { return; }
    sim->first_clay = in[0];
    sim->first_reed = in[1];
    sim->sea_told   = in[2];
    sim->camp.have[ITEM_CLAY] = in[3];
    sim->camp.have[ITEM_REED] = in[4];
    sim->danger = (in[5] < (uint8_t)SIM_DANGER_COUNT) ? in[5] : (uint8_t)SIM_DANGER_HOME;
    sim->talk_last    = (in[6] <= (uint8_t)SIM_TALK_LINES) ? in[6] : 0u;
    sim->talk_said[0] = in[28];
    sim->talk_said[1] = in[29];
    sim->talk_said[2] = in[30];
    sim->talk_said[3] = in[31];
    sim->talk_said[5] = in[7];
    for (i = 0; i < ITEM_KINDS_V14; ++i) {
        sim->sea_lost[i] = get_u32(&in[8 + ((size_t)i * 4u)]);
    }
    for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
        const uint8_t *q = &in[SAVE_SHORE_HEAD + ((size_t)i * SAVE_SHORE_PAWN)];

        sim->pawn[i].home_told = q[0];
        sim->pawn[i].homeward  = q[1];
        /* No fuel is no fire, whatever the tile says (the loose fire's rule). */
        sim->pawn[i].sfire_fuel = get_u16(&q[2]);
        if ((sim->pawn[i].sfire_fuel == 0u) || (sim->pawn[i].sfire_tile < 0) ||
            (sim->pawn[i].sfire_tile >= WORLD_CELLS)) {
            sim->pawn[i].sfire_fuel = 0u;
            sim->pawn[i].sfire_tile = -1;
        }
    }
    /* An older file's MINE job on a clay bed becomes DIG the first time a
     * pawn works it (step_pawn), so the load leaves jobs as written. */
}

static void slice_store(const world_t *world, const sim_t *sim, uint8_t *out)
{
    int i;

    (void)memset(out, 0, SAVE_SLICE_BYTES);
    put_u32(&out[2], 0xFFFFFFFFu);
    if (sim != NULL) {
        out[1] = sim->camp.state;
        put_u32(&out[2], (uint32_t)sim->camp.centre);
        out[6] = sim->camp.have[ITEM_STONE];
        out[7] = sim->camp.have[ITEM_WOOD];
        put_u16(&out[8], sim->camp.progress);
        out[10] = sim->run_over;
        out[11] = sim->goal;
        out[12] = sim->first_wood;
        out[13] = sim->first_stone;
        out[14] = sim->turn_pending;
        /* leader + 1, so the reserved zero every older file carries reads as
         * "no leader recorded". */
        if ((sim->leader >= 0) && (sim->leader < 255)) {
            out[15] = (uint8_t)(sim->leader + 1);
        }
        put_u16(&out[16], sim->spring_highs);
        out[18] = sim->flats_told;
        /* `[schema 21]` WHAT THE COLONY HAS WATCHED OF THE TIDE, in the
         * bytes this head has always reserved (save.h). */
        out[19] = sim->tide_stage;
        out[20] = sim->hw_mark;
        put_u16(&out[21], sim->tides_watched);
        put_u16(&out[23], sim->springs_watched);
        put_u16(&out[25], sim->days_watched);
        put_u32(&out[27], sim->watch_day);
        out[31] = (uint8_t)((sim->day_highs & 0x7Fu) |
                            ((sim->day_missed != 0u) ? 0x80u : 0u));
        for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
            const pawn_t *p = &sim->pawn[i];
            uint8_t      *q = &out[SAVE_SLICE_HEAD + ((size_t)i * SAVE_SLICE_PAWN)];

            q[0] = p->joined;
            q[1] = p->carry_kind;
            q[2] = p->cut_off;
            q[3] = p->high_ground;
            q[4] = p->full_told;
            q[5] = p->found;
            /* A stranger's fire's tile + 1 (0 = none), in this record's
             * reserved pair: every older file holds zero, which is no fire. */
            if ((p->sfire_fuel > 0u) && (p->sfire_tile >= 0)) {
                put_u16(&q[6], (uint16_t)(p->sfire_tile + 1));
            }
            put_u32(&q[8], (uint32_t)p->wake_tile);
            put_u32(&q[12], p->water_told);
        }
        for (i = 0; i < (int)SAVE_COLONY_JOBS; ++i) {
            out[SAVE_SLICE_HEAD + ((size_t)SAVE_COLONY_PAWNS * SAVE_SLICE_PAWN)
                + (size_t)i] = sim->job[i].item;
        }
    }
    {
        size_t base = SAVE_SLICE_HEAD + ((size_t)SAVE_COLONY_PAWNS * SAVE_SLICE_PAWN)
                      + (size_t)SAVE_COLONY_JOBS;

        (void)memcpy(&out[base], world->prop, (size_t)WORLD_CELLS);
        (void)memcpy(&out[base + (size_t)WORLD_CELLS], world->wood,
                     (size_t)WORLD_CELLS);
    }
}

/* `colony` says whether the colony block was loaded into `sim`; the per-pawn
 * half only means something if it was. */
static void slice_load(world_t *world, sim_t *sim, int colony, const uint8_t *in)
{
    size_t base = SAVE_SLICE_HEAD + ((size_t)SAVE_COLONY_PAWNS * SAVE_SLICE_PAWN)
                  + (size_t)SAVE_COLONY_JOBS;
    int    i;

    (void)memcpy(world->prop, &in[base], (size_t)WORLD_CELLS);
    (void)memcpy(world->wood, &in[base + (size_t)WORLD_CELLS], (size_t)WORLD_CELLS);
    if ((in[0] & (uint8_t)SAVE_SLICE_FLAG_DERIVE_PROPS) != 0u) {
        for (i = 0; i < WORLD_CELLS; ++i) {
            world->prop[i] = worldgen_prop_at(world, i);
        }
    }
    if ((sim == NULL) || (colony == 0)) { return; }
    sim->camp.state  = in[1];
    sim->camp.centre = (int32_t)get_u32(&in[2]);
    sim->camp.have[ITEM_NONE]  = 0u;
    sim->camp.have[ITEM_STONE] = in[6];
    sim->camp.have[ITEM_WOOD]  = in[7];
    sim->camp.progress = get_u16(&in[8]);
    sim->run_over     = in[10];
    sim->goal         = in[11];
    sim->first_wood   = in[12];
    sim->first_stone  = in[13];
    sim->turn_pending = in[14];
    sim->spring_highs = get_u16(&in[16]);
    sim->flats_told   = in[18];
    sim->tide_stage   = (in[19] < (uint8_t)SIM_TIDE_STAGE_COUNT)
                            ? in[19] : (uint8_t)SIM_TIDE_NOTHING;
    sim->hw_mark         = in[20];
    sim->tides_watched   = get_u16(&in[21]);
    sim->springs_watched = get_u16(&in[23]);
    sim->days_watched    = get_u16(&in[25]);
    sim->watch_day       = get_u32(&in[27]);
    sim->day_highs       = (uint8_t)(in[31] & 0x7Fu);
    sim->day_missed      = (uint8_t)((in[31] >> 7) & 1u);
    /* THE LEADER, restored as the index he was -- not re-picked, or a stranger
     * standing at pawn 0 could take the body. Set directly rather than through
     * sim_set_leader, which would release the work he was doing. The input
     * latches are the player's, not the save's, and start clear. */
    if ((in[15] != 0u) && ((int)in[15] - 1 < sim->pawn_n)) {
        sim->leader              = (int)in[15] - 1;
        sim->leader_dcol         = 0;
        sim->leader_drow         = 0;
        sim->leader_tap_dcol     = 0;
        sim->leader_tap_drow     = 0;
        sim->leader_prev_dcol    = 0;
        sim->leader_prev_drow    = 0;
        sim->leader_dirs_prev    = 0u;
        sim->leader_step_latched = 0u;
        sim->leader_face_dcol    = 0;
        sim->leader_face_drow    = 1;
    }
    if (sim->camp.state == (uint8_t)CAMP_NONE) { sim->camp.centre = -1; }
    for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
        pawn_t        *p = &sim->pawn[i];
        const uint8_t *q = &in[SAVE_SLICE_HEAD + ((size_t)i * SAVE_SLICE_PAWN)];

        p->joined      = q[0];
        p->carry_kind  = q[1];
        p->cut_off     = q[2];
        p->high_ground = q[3];
        p->full_told   = q[4];
        p->found       = q[5];
        p->sfire_tile  = (int32_t)get_u16(&q[6]) - 1;
        p->wake_tile   = (int32_t)get_u32(&q[8]);
        p->water_told  = get_u32(&q[12]);
        if (p->wake_tile < 0) { p->wake_tile = p->tile; }
    }
    for (i = 0; i < (int)SAVE_COLONY_JOBS; ++i) {
        sim->job[i].item = in[SAVE_SLICE_HEAD
                              + ((size_t)SAVE_COLONY_PAWNS * SAVE_SLICE_PAWN)
                              + (size_t)i];
    }
}

static uint32_t fnv(const uint8_t *data, size_t n);

static uint32_t fnv(const uint8_t *data, size_t n)
{
    uint32_t hash = FNV_OFFSET;
    size_t   i;

    for (i = 0u; i < n; ++i) {
        hash ^= (uint32_t)data[i];
        hash *= FNV_PRIME;
    }
    return hash;
}

/* THE HEADER AS IT IS WRITTEN, WHICH IS NOT `save_header_v1_t`.
 *
 * `save_header_v1_t` IS 40 BYTES AND EVERY FILE THIS BUILD STILL LOADS
 * CARRIES 48: schema 2 added `run_ordinal`, `_pad` and `next_entity_id`, and
 * `read_header` reads the v1 prefix and then extends. A probe seeking to the
 * payload with the v1 size lands EIGHT BYTES EARLY -- measured, not reasoned:
 * `save_v4.bin` is 46,128 bytes against a 46,080-byte payload. */
size_t save_header_bytes(uint32_t schema)
{
    if (schema >= 12u) { return sizeof(save_header_t); }
    if (schema >=  2u) { return sizeof(save_header_t)
                                - (sizeof(uint16_t) * 2u); }
    return sizeof(save_header_v1_t);
}

const char *save_strerror(save_result_t r)
{
    switch (r) {
    case SAVE_OK:            return "ok";
    case SAVE_ERR_IO:        return "io error";
    case SAVE_ERR_MAGIC:     return "not a save of this game";
    case SAVE_ERR_VERSION:   return "unknown save schema version";
    case SAVE_ERR_CHECKSUM:  return "checksum mismatch -- file is damaged";
    case SAVE_ERR_SHORT:     return "file is shorter than its header claims";
    case SAVE_ERR_TOO_OLD:   return "save predates the elevation band -- refused "
                                    "rather than filled in with invented terrain";
    case SAVE_ERR_WORLD_SIZE: return "save is from a different world size -- "
                                    "intact, and not a world this build holds";
    case SAVE_ERR_SITE:      return "save describes a site that cannot exist -- "
                                    "intact, and not a place this world could hold";
    default:                 return "migration failed";
    }
}

save_result_t save_migrate_chain(uint32_t from, uint32_t to,
                                 const migrate_fn *table, size_t table_n,
                                 uint8_t *buf, size_t *len, size_t cap)
{
    uint32_t v;

    if (from > to) { return SAVE_ERR_VERSION; }   /* a future build wrote it */

    /* One step at a time. Never from -> to directly, however adjacent the two
     * schemas look: a corrupting step compounds through every later migration,
     * and a per-step test starting from clean data never sees it. */
    for (v = from; v < to; ++v) {
        if (((size_t)v >= table_n) || (table[v] == NULL)) { return SAVE_ERR_MIGRATE; }
        {
            save_result_t r = table[v](buf, len, cap);

            if (r != SAVE_OK) { return r; }
        }
    }
    return SAVE_OK;
}

save_result_t save_write(const world_t *world, const sim_t *sim,
                         const char *path, uint32_t generation)
{

    char          tmp[256];
    save_header_t head;
    FILE         *fh;
    static uint8_t payload[SAVE_PAYLOAD_V38_MAX];
    size_t         used;

    (void)memcpy(payload, world->kind, (size_t)WORLD_CELLS);
    (void)memcpy(&payload[(size_t)WORLD_CELLS], world->desig, (size_t)WORLD_CELLS);
    (void)memcpy(&payload[(size_t)WORLD_CELLS * 2u], world->ore, (size_t)WORLD_CELLS);
    /* THE RETIRED BAND SLOT, ZEROED. See save.h: `band[]` is gone from
     * `world_t` and the slot is kept only so every `WORLD_CELLS * N` offset in
     * this file and in the chain stays put. */
    (void)memset(&payload[(size_t)WORLD_CELLS * 3u], 0, (size_t)WORLD_CELLS);
    /* THE OLD FOG SLOT, NOW DERIVED AND WRITE-ONLY. See save.h: the offsets
     * of everything after it are spelled `WORLD_CELLS * N`, so the slot stays;
     * `migrate_19_to_20` is its only reader and it reads pre-20 files. */
    vis_store_union(world->vis, &payload[(size_t)WORLD_CELLS * 4u]);
    (void)memcpy(&payload[(size_t)WORLD_CELLS * 5u], world->wet, (size_t)WORLD_CELLS);
    used = tide_store(&world->tide, &payload[(size_t)WORLD_CELLS * 6u]);
    used += (size_t)WORLD_CELLS * 6u;
    /* THE RELEASE BANDS, LAST (schema 8). After everything
     * `tide_store` emits -- scalars AND the candidate queue, which it writes in
     * the same call -- so this is a pure append and `len - 32` locates it.
     *
     * THE TWO CONSTANTS ARE CHECKED AGAINST EACH OTHER HERE rather than one
     * being written as the other. `SAVE_RECALL_BANDS` is a FILE FORMAT size and
     * is history; `WORLD_MAX_PAWNS` is a runtime bound the catalog's ROSTER node
     * has under review. If the roster is re-based, every schema-8 file already
     * written still holds 32 bands, and an expression would silently
     * re-interpret them. A refusal is the right answer to that divergence, and
     * SAVE_ERR_IO because a save that cannot represent the world it was handed
     * must refuse rather than persist a lie. */
    if ((size_t)WORLD_MAX_PAWNS != (size_t)SAVE_RECALL_BANDS) {
        return SAVE_ERR_IO;
    }
    (void)memcpy(&payload[used], world->recall_band,
                 (size_t)SAVE_RECALL_BANDS);
    used += (size_t)SAVE_RECALL_BANDS;
    /* THE COLONY, LAST (schema 9). After the bands, so every offset the
     * reader derives from the END of the payload keeps working with one more
     * subtraction rather than moving. The block is FIXED-SIZE for exactly that
     * reason: the candidate queue in front of it is the only variable part.
     *
     * THE SAME TWO-CONSTANT CHECK THE BANDS MAKE, for the same reason.
     * `SAVE_COLONY_PAWNS` is a FILE FORMAT size and is history;
     * `SIM_MAX_PAWNS` is a runtime bound the catalog has under review. If the
     * roster is re-based, every schema-9 file already written still holds 32
     * slots, and an expression would silently re-interpret them. */
    if (((size_t)SIM_MAX_PAWNS != (size_t)SAVE_COLONY_PAWNS) ||
        ((size_t)SIM_MAX_JOBS != (size_t)SAVE_COLONY_JOBS)) {
        return SAVE_ERR_IO;
    }
    colony_store(sim, &payload[used]);
    used += SAVE_COLONY_BYTES;
    /* SURFACE MOISTURE, LAST (schema 10). After the colony for the same
     * reason the colony went after the bands: every offset the reader derives
     * from the END keeps working with one more subtraction rather than moving,
     * and nothing derived from the FRONT is touched at all.
     *
     * THE PHASE RIDES WITH IT. The decay is one pass every MOISTURE_DRY_TICKS
     * and this counter is what says when. Dropping it would restart the cadence
     * on every load -- a small drift, but a save that carries a quantity and
     * not its clock is carrying half a thing. */
    (void)memcpy(&payload[used], world->moisture, (size_t)WORLD_CELLS);
    used += (size_t)WORLD_CELLS;
    put_u32(&payload[used], world->moisture_phase);
    used += 4u;
    /* THE HEIGHT FIELD, PER ELEMENT. See save.h for why this is not
     * a memcpy: it is the first per-tile array wider than a byte, and byte
     * order is a thing this project TESTS rather than assumes. */
    {
        int i;

        for (i = 0; i < WORLD_CELLS; ++i) {
            put_u16(&payload[used + ((size_t)i * 2u)], world->height[i]);
        }
        used += SAVE_HEIGHT_BYTES;
    }
    /* FIRST TIDE's block, last, for the same from-the-end reason. */
    slice_store(world, sim, &payload[used]);
    used += SAVE_SLICE_BYTES;
    shore_store(world, sim, &payload[used]);
    used += SAVE_SHORE_BYTES;
    needs_store(world, sim, &payload[used]);
    used += SAVE_NEEDS_BYTES;
    /* The channel marks, last: the renderer reads them, so a load without
     * them draws no banks (schema 17). */
    (void)memcpy(&payload[used], world->chan, SAVE_CHAN_BYTES);
    used += SAVE_CHAN_BYTES;
    /* THE SITE AND THE SEA, LAST (schema 18). Through each record's own
     * serialiser, so this file never learns a field order it would then have
     * to keep in step -- `tide_store`'s argument, and why `site_store` lives
     * in `site.c` beside the struct it describes. */
    site_store(&world->site, &payload[used]);
    region_store(&world->region, &payload[used + (size_t)SITE_STORE_BYTES]);
    used += SAVE_SITE_BYTES;
    /* THE ARCHIPELAGO, LAST (schema 19). The world persists with the
     * save: the island the colony woke on is in front of this block, and this
     * is the world it was one island of. */
    overworld_store(&world->over, &payload[used]);
    used += SAVE_OVERWORLD_BYTES;
    /* WHO KNOWS WHAT (schema 20), LAST. `vis_store` owns the layout;
     * this file owns only where the block starts and how long it is. */
    vis_store(world->vis, &payload[used]);
    used += SAVE_KNOW_BYTES;
    /* THE SEEPS, LAST (schema 23). Where the fresh water is, and how
     * much salt the sea has left in each one.
     *
     * `seep_spoil` NEVER USES BIT 0x80 -- it counts at most
     * `SIM_SEEP_CLEAR_TIDES` (2) -- so the within-tide `seep_touched` flag
     * rides there instead of costing this record a schema bump. Without it, a
     * save landing between a touch and the high water that would have
     * consumed it forgets the touch on load, and `test_saveload` catches the
     * straight-vs-resumed hashes disagreeing exactly there. */
    {
        int i;

        put_u32(&payload[used], (uint32_t)world->seep_n);
        for (i = 0; i < WORLD_MAX_SEEPS; ++i) {
            uint8_t *q = &payload[used + 4u + ((size_t)i * 5u)];
            uint8_t  spoil = (i < (int)world->seep_n) ? world->seep_spoil[i] : 0u;
            uint8_t  touched = (i < (int)world->seep_n) ? world->seep_touched[i] : 0u;

            put_u32(&q[0], (uint32_t)((i < (int)world->seep_n) ? world->seep[i] : -1));
            q[4] = (uint8_t)(spoil | ((touched != 0u) ? 0x80u : 0u));
        }
        used += SAVE_SEEPS_BYTES;
    }
    /* THE PEOPLE, LAST (schema 26): each pawn's roles and belief. */
    {
        int i;

        (void)memset(&payload[used], 0, SAVE_PEOPLE_BYTES);
        for (i = 0; (sim != NULL) && (i < (int)SAVE_COLONY_PAWNS); ++i) {
            uint8_t *q = &payload[used + ((size_t)i * SAVE_PEOPLE_PAWN)];

            put_u16(&q[0], sim->pawn[i].roles);
            q[2] = sim->pawn[i].belief;
        }
        /* Colony-wide, in the first pawn's spare byte: the last of the said bits. */
        payload[used + 3u] = (sim != NULL) ? sim->talk_said[6] : 0u;
        used += SAVE_PEOPLE_BYTES;
    }
    /* PRACTICE, LAST (schema 27). */
    {
        int i;
        int r;

        (void)memset(&payload[used], 0, SAVE_PRACTICE_BYTES);
        for (i = 0; (sim != NULL) && (i < (int)SAVE_COLONY_PAWNS); ++i) {
            uint8_t *q = &payload[used + ((size_t)i * SAVE_PRACTICE_PAWN)];

            for (r = 0; r < SIM_ROLE_MAX; ++r) {
                put_u16(&q[(size_t)r * 2u], sim->prac[i][r]);
            }
            q[(size_t)SIM_ROLE_MAX * 2u] = sim->pawn[i].prac_told;
            q[((size_t)SIM_ROLE_MAX * 2u) + 1u] = sim->pawn[i].home_floor;
        }
        used += SAVE_PRACTICE_BYTES;
    }
    /* TENURE, LAST (schema 29). */
    {
        int i;

        (void)memset(&payload[used], 0, SAVE_TENURE_BYTES);
        for (i = 0; (sim != NULL) && (i < (int)SAVE_COLONY_PAWNS); ++i) {
            put_u32(&payload[used + ((size_t)i * SAVE_TENURE_PAWN)],
                    sim->pawn[i].joined_tick);
        }
        used += SAVE_TENURE_BYTES;
    }
    /* THE YEAR, LAST (schema 30). */
    (void)memset(&payload[used], 0, SAVE_SEASON_BYTES);
    if (sim != NULL) {
        payload[used]      = 1u;
        payload[used + 1u] = sim->year_day0;
    }
    used += SAVE_SEASON_BYTES;
    /* THE ARRIVAL CLOCK, LAST (schema 31). */
    (void)memset(&payload[used], 0, SAVE_ARRIVAL_BYTES);
    if (sim != NULL) {
        int k;

        payload[used] = 1u;
        payload[used + 1u] = sim->tide_later_told;
        put_u16(&payload[used + 2u], sim->arr_wait);
        put_u16(&payload[used + 4u], sim->arr_count);
        for (k = 0; k < (int)SAVE_COLONY_PAWNS; ++k) {
            payload[used + SAVE_ARRIVAL_HEAD + (size_t)k] = sim->pawn[k].arrived;
        }
    }
    used += SAVE_ARRIVAL_BYTES;
    /* WRECKAGE, LAST (schema 32). */
    (void)memset(&payload[used], 0, SAVE_WRECK_BYTES);
    if (sim != NULL) {
        int k;

        payload[used]      = 1u;
        payload[used + 1u] = sim->wreck_pending;
        put_u16(&payload[used + 2u], sim->wreck_wait);
        put_u16(&payload[used + 4u], sim->wreck_count);
        payload[used + 6u] = sim->fire_ever;
        payload[used + 7u] = sim->talk_short_told;
        for (k = 0; k < SIM_WRECK_MAX; ++k) {
            const sim_wreck_piece_t *pc = &sim->wreck[k];
            uint8_t *o = &payload[used + SAVE_WRECK_HEAD + ((size_t)k * SAVE_WRECK_PIECE)];

            put_u32(&o[0], (uint32_t)pc->tile);
            put_u32(&o[4], pc->land_tick);
            put_u32(&o[8], pc->found_tick);
            put_u16(&o[12], pc->mark);
            o[14] = pc->kind;
            o[15] = (uint8_t)((((uint32_t)pc->source & 0x0Fu) << 4) | ((uint32_t)pc->state & 0x0Fu));
        }
    }
    used += SAVE_WRECK_BYTES;
    /* THE STORMS (schema 37). */
    (void)memset(&payload[used], 0, SAVE_STORM_BYTES);
    payload[used]      = 1u;
    payload[used + 1u] = world->tide.surge_high;
    put_u32(&payload[used + 4u], world->tide.surge_cycle);
    if (sim != NULL) {
        payload[used + 2u] = sim->storms_lived;
        payload[used + 3u] = sim->storm_mark;
        payload[used + 8u]  = sim->camp.screen;
        payload[used + 9u]  = sim->storm_on;
        payload[used + 10u] = sim->storm_mornings;
        payload[used + 11u] = sim->storm_fire_out;
        payload[used + 16u] = sim->card_owed;
        payload[used + 17u] = sim->speed_kept;
        put_u16(&payload[used + 12u], sim->storm_took[ITEM_WOOD]);
        put_u16(&payload[used + 14u], sim->storm_took[ITEM_REED]);
        put_u16(&payload[used + 18u], sim->storm_took[ITEM_COCKLES]);
        put_u16(&payload[used + 20u], sim->storm_took[ITEM_SAMPHIRE]);
    }
    used += SAVE_STORM_BYTES;
    /* THE NIGHT'S STORIES, LAST (schema 38). */
    (void)memset(&payload[used], 0, SAVE_TALE_BYTES);
    if (sim != NULL) {
        put_u16(&payload[used], sim->tale_night);
        (void)memcpy(&payload[used + 8u], sim->tale, sizeof sim->tale);
    }
    used += SAVE_TALE_BYTES;
    /* THE FALL FLAG RIDES THE SCALAR BLOCK'S RESERVED BYTE (schema 6).
     * tide_store zeroes byte 3 -- its own comment says for
     * whom -- and this write happens after, at a fixed offset the slice
     * never moves. */
    payload[((size_t)WORLD_CELLS * 6u) + 3u] = world->fall;
    /* THE BELL RIDES THE SCALAR BLOCK'S RESERVED WORD.
     * Same mechanism as the fall flag one line above, and the same reason:
     * `tide_store` writes `put32(&out[20], 0u)`, so bytes 20..23 are reserved
     * zero, and this write happens AFTER it at a fixed offset the candidate
     * slice never moves.
     *
     * NO SCHEMA BUMP. A pre-bell schema-7 file has byte 20 zero, which is the
     * true recall value of every file written before the bell existed -- so the
     * migration is ABSENCE, exactly the argument schema 6 made
     * for `fall`. The remaining three bytes of the word stay reserved. */
    payload[((size_t)WORLD_CELLS * 6u) + 20u] = world->recall;
    /* `[schema 24]` THE MOON RIDES THE SAME RESERVED WORD, bytes 21..22,
     * by the same mechanism and after the same zeroing. Two bytes because the
     * month is 42,000 ticks and fits; byte 23 stays reserved. */
    payload[((size_t)WORLD_CELLS * 6u) + 21u] =
        (uint8_t)(world->moon & 0xFFu);
    payload[((size_t)WORLD_CELLS * 6u) + 22u] =
        (uint8_t)((world->moon >> 8) & 0xFFu);

    /* THE ORDERING IS THE COST, NOT THE LAYERING -- and nothing enforced it
     * until this check. Both riders above are correct ONLY because they run
     * AFTER `tide_store` zeroed their bytes. Reorder these two statements, or
     * add a caller that runs `tide_store` last, and BOTH SILENTLY BECOME ZERO:
     * it compiles, the gate passes, and the symptom is a bell that forgets
     * itself across a load -- which reads as a game bug, not a serialisation
     * bug, and would be chased in the wrong file.
     *
     * That is DISCIPLINE, and the project's rule is to prefer a failing check to
     * discipline. One rider was tolerable; two, with a third expected, is a
     * pattern someone will extend without reading either comment.
     *
     * SO THE WRITE IS VERIFIED RATHER THAN TRUSTED. It costs two byte reads per
     * save and it fails AT THE MISTAKE rather than at a viewing three weeks
     * later. `fall` is guarded too: it has carried this exposure unguarded
     * since schema 6 and the second instance buys the guard the first did not.
     *
     * SAVE_ERR_IO rather than a silent write: a save that cannot represent the
     * world it was handed must refuse, not persist a lie.
     *
     * WHEN IT IS SILENT IT IS SILENT CORRECTLY, and that is worth stating
     * because it looks like 16.5b and is not. With `fall` and `recall` both
     * zero -- the common case -- a reordering writes zeros and then zeros them
     * again, so the bytes are RIGHT and there is no defect to catch. The guard
     * fires exactly when a reorder would corrupt: when a rider is non-zero.
     * Its silence is a correct answer rather than an unreached case. */
    if ((payload[((size_t)WORLD_CELLS * 6u) + 3u]  != world->fall) ||
        (payload[((size_t)WORLD_CELLS * 6u) + 20u] != world->recall) ||
        ((uint32_t)payload[((size_t)WORLD_CELLS * 6u) + 21u]
         | ((uint32_t)payload[((size_t)WORLD_CELLS * 6u) + 22u] << 8))
        != world->moon) {
        return SAVE_ERR_IO;
    }

    (void)memset(&head, 0, sizeof head);
    head.magic            = TW_MAGIC;
    head.save_schema      = TW_SAVE_SCHEMA;
    head.chronicle_schema = TW_CHRONICLE_SCHEMA;
    head.generation       = generation;
    head.payload_bytes    = (uint32_t)used;
    head.checksum         = fnv(payload, used);
    head.run_ordinal      = chron_run_ordinal();
    head.next_entity_id   = chron_next_id();
    /* `[SCHEMA 12]` THE WORLD'S SIZE, WRITTEN SO A LATER BUILD CAN SAY WHY IT
     * CANNOT READ THIS FILE RATHER THAN CALLING IT SHORT. */
    head.world_w          = (uint16_t)WORLD_W;
    head.world_h          = (uint16_t)WORLD_H;
    (void)snprintf(head.product, sizeof head.product, "%s", tw_product_version());

    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) {
        return SAVE_ERR_IO;
    }

    fh = fopen(tmp, "wb");
    if (fh == NULL) { return SAVE_ERR_IO; }
    if ((fwrite(&head, sizeof head, 1u, fh) != 1u) ||
        (fwrite(payload, used, 1u, fh) != 1u) ||
        (fflush(fh) != 0) ||
        (tw_file_sync(fh) != 0)) {
        (void)fclose(fh);
        return SAVE_ERR_IO;
    }
    if (fclose(fh) != 0)      { return SAVE_ERR_IO; }
    if (tw_file_replace(tmp, path) != 0) { return SAVE_ERR_IO; }
    return SAVE_OK;
}

static save_result_t read_header(FILE *fh, save_header_t *head);
static size_t        payload_bytes_for(uint32_t schema);

/* THE PAYLOAD SIZE OF A GIVEN SCHEMA, which is not always the current one.
 *
 * ADDED AT THE 2 -> 3 BUMP, and it fixes a defect that had been latent since
 * the chain was built. save_read() validated `payload_bytes`, read the
 * payload, and checksummed it using the CURRENT PAYLOAD_BYTES -- so a save
 * whose payload was a different size was rejected with SAVE_ERR_SHORT before
 * any migration could run.
 *
 * It never fired because 1 -> 2 changed only the header, so every schema so
 * far had an identical payload size and the current value happened to be
 * right for all of them. **The chain could not have migrated a size-changing
 * save**, which is the only kind of migration that does anything -- and
 * migrate_1_to_2's comment predicted the failure would surface in the
 * migration, when in fact it surfaces two checks earlier. */
/* THE VARIABLE CAP, PER SCHEMA. Split out of `save_read` for the complexity
 * limit and it reads better named: which maximum a file of a given version may
 * reach is a property of the FORMAT, not a branch in the middle of a loader. */
static size_t payload_cap_for(uint32_t schema);

static size_t payload_cap_for(uint32_t schema)
{
    /* 12 falls in here with 11: the payload did not move, only the header. */
    /* 15 falls in with 14: it gave meaning to a reserved byte. */
    /* 24 falls in with 23: the moon took two reserved bytes, not new ones. */
    /* 28 falls in with 27: the roles folded in place. */
    /* 33 falls in with 32: the fire's flag took a reserved byte. */
    /* 34 falls in with 32: the short spell's flag took the last one. */
    /* 35 falls in with 32: the warned floor took practice's reserved byte. */
    /* 36 falls in with 32: the later-tide flag took the arrival head's. */
    if (schema >= 38u) { return SAVE_PAYLOAD_V38_MAX; }
    if (schema >= 37u) { return SAVE_PAYLOAD_V37_MAX; }
    if (schema >= 32u) { return SAVE_PAYLOAD_V32_MAX; }
    if (schema >= 31u) { return SAVE_PAYLOAD_V31_MAX; }
    if (schema >= 30u) { return SAVE_PAYLOAD_V30_MAX; }
    if (schema >= 29u) { return SAVE_PAYLOAD_V29_MAX; }
    if (schema >= 27u) { return SAVE_PAYLOAD_V27_MAX; }
    if (schema >= 26u) { return SAVE_PAYLOAD_V26_MAX; }
    if (schema >= 23u) { return SAVE_PAYLOAD_V23_MAX; }
    /* 21 and 22 fall in with 20, on the same grounds. */
    if (schema >= 20u) { return SAVE_PAYLOAD_V20_MAX; }
    if (schema >= 19u) { return SAVE_PAYLOAD_V19_MAX; }
    if (schema >= 18u) { return SAVE_PAYLOAD_V18_MAX; }
    if (schema >= 17u) { return SAVE_PAYLOAD_V17_MAX; }
    if (schema >= 16u) { return SAVE_PAYLOAD_V16_MAX; }
    if (schema >= 14u) { return SAVE_PAYLOAD_V14_MAX; }
    if (schema >= 13u) { return SAVE_PAYLOAD_V13_MAX; }
    if (schema >= 11u) { return SAVE_PAYLOAD_V11_MAX; }
    if (schema >= 10u) { return SAVE_PAYLOAD_V10_MAX; }
    if (schema >=  9u) { return SAVE_PAYLOAD_V9_MAX; }
    if (schema >=  8u) { return SAVE_PAYLOAD_V8_MAX; }
    if (schema >=  7u) { return SAVE_PAYLOAD_V7_MAX; }
    return SAVE_PAYLOAD_V5_MAX;
}

static size_t payload_bytes_for(uint32_t schema)
{
    /* 1 and 2 share a payload size because 1 -> 2 changed only the header --
     * folded into one label rather than two identical arms, which the lint
     * reads as duplicated branches. */
    switch (schema) {
    case 1u:
    case 2u:  return PAYLOAD_BYTES_V2;
    case 3u:  return PAYLOAD_BYTES_V3;
    case 4u:  return PAYLOAD_BYTES;
    /* 5 and 6 share a layout: schema 6 gave MEANING to a byte 5 reserved,
     * and the size did not move. One label per the lint, like 1 and 2. */
    case 5u:
    case 6u:  return SAVE_PAYLOAD_V5_FIXED;
    case 7u:  return SAVE_PAYLOAD_V7_FIXED;
    case 9u:  return SAVE_PAYLOAD_V9_FIXED;
    case 10u: return SAVE_PAYLOAD_V10_FIXED;
    /* 11 AND 12 SHARE A PAYLOAD SIZE because 12 changed only the HEADER --
     * one label rather than two identical arms, exactly as 1 and 2 above. */
    case 11u:
    case 12u: return SAVE_PAYLOAD_V11_FIXED;
    case 13u: return SAVE_PAYLOAD_V13_FIXED;
    /* 14 and 15 share a layout: 15 gave meaning to a reserved byte. */
    case 14u:
    case 15u: return SAVE_PAYLOAD_V14_FIXED;
    case 16u: return SAVE_PAYLOAD_V16_FIXED;
    case 17u: return SAVE_PAYLOAD_V17_FIXED;
    case 18u: return SAVE_PAYLOAD_V18_FIXED;
    case 19u: return SAVE_PAYLOAD_V19_FIXED;
    /* 20, 21 and 22 share a layout: each gave meaning to reserved bytes. */
    case 20u:
    case 21u:
    case 22u: return SAVE_PAYLOAD_V21_FIXED;
    /* 23 appends the seeps; thirst rode a reserved tail, so only one block
     * moved the length. 24 rides one too: the moon took two bytes of the
     * tide's reserved word, so 23 and 24 share a layout. */
    case 23u:
    case 24u:
    case 25u: return SAVE_PAYLOAD_V23_FIXED;
    case 26u: return SAVE_PAYLOAD_V26_FIXED;
    /* 28 folded the roles in place: 27's layout. */
    case 27u:
    case 28u: return SAVE_PAYLOAD_V27_FIXED;
    case 29u: return SAVE_PAYLOAD_V29_FIXED;
    case 30u: return SAVE_PAYLOAD_V30_FIXED;
    case 31u: return SAVE_PAYLOAD_V31_FIXED;
    /* 33 to 36 gave meaning to reserved bytes: 32's layout. */
    case 32u:
    case 33u:
    case 34u:
    case 35u:
    case 36u: return SAVE_PAYLOAD_V32_FIXED;
    case 37u: return SAVE_PAYLOAD_V37_FIXED;
    case 38u:
    case 39u: return SAVE_PAYLOAD_V38_FIXED;
    case 8u:  return SAVE_PAYLOAD_V8_FIXED;
    default:  return 0u;
    }
}

/* DOES THIS FILE DESCRIBE A WORLD THIS BUILD HOLDS?
 *
 * ZERO IS UNKNOWN AND IS NOT A MISMATCH. Schema 11 and earlier state no size,
 * so `read_header`'s memset leaves both fields zero and this answers YES --
 * those files are still checked by length alone, which is the best that can be
 * done for a file that does not say.
 *
 * IT IS A FUNCTION RATHER THAN A CONDITION IN `save_read`, and the reason is
 * recorded so nobody reads intent into it: inline, it took that function's
 * cognitive complexity past the threshold and the gate went red. THE THRESHOLD
 * WAS NOT MOVED -- that is "move a constant until it passes", which this
 * project excludes by name. Same remedy as `worldgen`'s `place_one` split,
 * for the same cause. */
static bool world_size_matches(const save_header_t *head);

static bool world_size_matches(const save_header_t *head)
{
    if ((head->world_w == 0u) && (head->world_h == 0u)) { return true; }
    return (head->world_w == (uint16_t)WORLD_W) &&
           (head->world_h == (uint16_t)WORLD_H);
}

/* Version dispatch. A v1 header is 40 bytes and a v2 header is 48; the magic
 * and schema sit at the same offset in both, which is what makes dispatch
 * possible at all -- and is why those two fields must never move. */
static save_result_t read_header(FILE *fh, save_header_t *head)
{
    save_header_v1_t v1;

    if (fread(&v1, sizeof v1, 1u, fh) != 1u) { return SAVE_ERR_SHORT; }
    if (v1.magic != TW_MAGIC)                { return SAVE_ERR_MAGIC; }
    if (v1.save_schema > TW_SAVE_SCHEMA)     { return SAVE_ERR_VERSION; }

    (void)memset(head, 0, sizeof *head);
    head->magic            = v1.magic;
    head->save_schema      = v1.save_schema;
    head->chronicle_schema = v1.chronicle_schema;
    head->generation       = v1.generation;
    head->payload_bytes    = v1.payload_bytes;
    head->checksum         = v1.checksum;
    (void)memcpy(head->product, v1.product, sizeof head->product);

    if (v1.save_schema == 1u) {
        /* A Phase 1 save had no run ordinal BECAUSE THERE WAS ONE RUN. It is
         * colony #1 by definition. Its entity ids were never persisted, so the
         * counter restarts -- harmless, because Phase 1 chronicles were never
         * sealed and nothing cross-references them. */
        head->run_ordinal = 1u;
        head->next_entity_id = 1u;
        return SAVE_OK;
    }

    /* v2 and later: the remaining fields follow the v1 block. */
    if (fread(&head->run_ordinal,
              sizeof head->run_ordinal + sizeof head->_pad +
              sizeof head->next_entity_id, 1u, fh) != 1u) {
        return SAVE_ERR_SHORT;
    }
    /* `[SCHEMA 12]` A THIRD BLOCK, READ ONLY WHEN THE FILE SAYS IT IS THERE.
     *
     * THE SAME SHAPE AS THE v1/v2 DISPATCH ABOVE AND FOR THE SAME REASON: the
     * fields already on disk do not move, and a reader can tell how much
     * header there is before it knows the layout. `head` was memset to zero,
     * so an older file leaves `world_w`/`world_h` at zero -- UNKNOWN -- and
     * the size check below skips a file that never stated a size. */
    if (v1.save_schema >= 12u) {
        if (fread(&head->world_w,
                  sizeof head->world_w + sizeof head->world_h, 1u, fh) != 1u) {
            return SAVE_ERR_SHORT;
        }
    }
    return SAVE_OK;
}

save_result_t save_read(world_t *world, sim_t *sim,
                        const char *path, uint32_t *generation_out)
{

    save_header_t head;
    FILE         *fh = fopen(path, "rb");
    /* Sized for the CURRENT schema's MAXIMUM; an older save fills only its
     * prefix and the migration grows it. Static rather than automatic because
     * v5's cap is 73 KB and this runs on a handheld -- a stack frame that size
     * is a risk nobody would see until it was a crash on the device. */
    static uint8_t payload[SAVE_PAYLOAD_V38_MAX];
    size_t        len;   /* set from the FILE's schema below, not the current
                          * one -- see payload_bytes_for() */
    const uint8_t *slice;
    const uint8_t *shore;
    const uint8_t *needs;
    const uint8_t *chan;
    const uint8_t *site_b;
    const uint8_t *over_b;
    const uint8_t *know_b;
    const uint8_t *seeps_b;
    const uint8_t *people_b;
    const uint8_t *prac_b;
    const uint8_t *tenure_b;
    const uint8_t *season_b;
    const uint8_t *arrival_b;
    const uint8_t *wreck_b;
    const uint8_t *storm_b;
    const uint8_t *tale_b;
    int           colony = 0;

    if (fh == NULL) { return SAVE_ERR_IO; }
    {
        save_result_t r = read_header(fh, &head);

        if (r != SAVE_OK) { (void)fclose(fh); return r; }
    }
    if (head.chronicle_schema > TW_CHRONICLE_SCHEMA) {
        (void)fclose(fh);
        return SAVE_ERR_VERSION;
    }
    /* REFUSED, NOT MIGRATED. Reported rather than swallowed -- main.c
     * prints save_strerror, and a load that silently does nothing looks
     * identical to a load that worked on an unchanged world. */
    if (head.save_schema < SAVE_MIN_SCHEMA) {
        (void)fclose(fh);
        return SAVE_ERR_TOO_OLD;
    }
    /* `[SCHEMA 12]` THE WORLD SIZE, CHECKED BEFORE ANY LENGTH ARITHMETIC.
     *
     * IT MUST COME FIRST OR IT NEVER FIRES. Every `payload_bytes_for` value is
     * `WORLD_CELLS * N`, so a file from a differently sized world fails the
     * length compare below and returns SHORT -- the exact misreport this field
     * exists to end. Ordering is the whole mechanism. */
    if (!world_size_matches(&head)) {
        (void)fclose(fh);
        return SAVE_ERR_WORLD_SIZE;
    }
    {
        size_t on_disk = payload_bytes_for(head.save_schema);

        if (on_disk == 0u)                                   { (void)fclose(fh); return SAVE_ERR_VERSION; }
        /* SCHEMA 5 IS VARIABLE-LENGTH and the equality check cannot apply to
         * it. `payload_bytes_for` returns the FIXED part as a floor; the
         * header's own count is the length, bounded by the cap so a corrupt
         * header cannot make this read past the buffer. Earlier schemas keep
         * the exact check -- a v4 save whose length is not exactly v4's is
         * damaged, and that check has caught real truncation. */
        if (head.save_schema >= 5u) {
            /* The variable cap is PER SCHEMA: a v5/v6 file larger than its
             * own maximum is damaged even though the buffer (sized for v7)
             * could hold it. */
            size_t vmax;

            /* THE LADDER STOPPED AT 8 AND SCHEMAS 9 AND 10 RODE
             * ITS SLACK. `SAVE_PAYLOAD_V8_MAX` is V8_FIXED plus
             * `WORLD_CELLS * 2` for the candidate queue, and the colony and
             * moisture blocks both fit inside that slack -- so a v9 or v10 file
             * passed a cap computed for v8 and nobody noticed.
             *
             * HEIGHT DOES NOT FIT: 18,432 bytes is the whole of the slack, so a
             * v11 file was rejected as SHORT. The cap is now per schema all the
             * way up, which is what it always claimed to be -- its own comment
             * says "the variable cap is PER SCHEMA". */
            vmax = payload_cap_for(head.save_schema);

            if (head.payload_bytes < (uint32_t)on_disk)      { (void)fclose(fh); return SAVE_ERR_SHORT; }
            if (head.payload_bytes > (uint32_t)vmax)         { (void)fclose(fh); return SAVE_ERR_SHORT; }
            on_disk = (size_t)head.payload_bytes;
        } else if (head.payload_bytes != (uint32_t)on_disk)  { (void)fclose(fh); return SAVE_ERR_SHORT; }
        if (fread(payload, on_disk, 1u, fh) != 1u)           { (void)fclose(fh); return SAVE_ERR_SHORT; }
        (void)fclose(fh);
        if (fnv(payload, on_disk) != head.checksum)          { return SAVE_ERR_CHECKSUM; }
        len = on_disk;
    }

    {
        /* THE CAP IS `sizeof payload`, NOT A NAMED SCHEMA MAXIMUM, and that
         * is a repair rather than a tidy. It read `SAVE_PAYLOAD_V8_MAX` while
         * the buffer was `SAVE_PAYLOAD_V8_MAX`: two names that had to agree,
         * and at the schema-9 bump they stopped -- the buffer grew and the cap
         * did not, so `migrate_8_to_9` was refused for want of room it
         * actually had. It surfaced as ONE fixture failing (v6 fallen, whose
         * candidate queue is full at 9,216 entries) while every other fixture
         * passed, because only the largest file reached the old ceiling.
         *
         * THE CAP IS A PROPERTY OF THE BUFFER, so it is taken FROM the buffer
         * and there is no second value to drift (16.5d). */
        save_result_t r = save_migrate_chain(head.save_schema, TW_SAVE_SCHEMA,
                                             MIGRATIONS,
                                             sizeof MIGRATIONS / sizeof MIGRATIONS[0],
                                             payload, &len, sizeof payload);
        if (r != SAVE_OK) { return r; }
    }
    /* THE POST-CHAIN LENGTH IS CHECKED, AND THE CONTROL THAT ASKED
     * FOR THIS FOUND IT MISSING.
     *
     * Every length check above is against the FILE's claimed schema. Nothing
     * checked what the chain PRODUCED, so a payload that had already been
     * migrated and was relabelled to an older version ran the step a SECOND
     * TIME and was accepted -- because the height block is 18,432 bytes and
     * `SAVE_PAYLOAD_V10_MAX`'s candidate-queue slack is 18,432, so a v11
     * payload fits a v10 cap exactly. RODE THE SLACK, the same way schemas 9
     * and 10 rode v8's.
     *
     * A DOUBLE RUN IS THE HAZARD AN APPENDING STEP SURVIVES
     * AND A CONSTANT-LENGTH RESCALE DOES NOT. The append leaves a witness in
     * the length -- but only if someone reads it. This is that read. */
    if ((len < SAVE_PAYLOAD_V38_FIXED) || (len > SAVE_PAYLOAD_V38_MAX)) {
        return SAVE_ERR_SHORT;
    }
    /* THE NIGHT'S STORIES (schema 38) come off the end first, being the last. */
    tale_b = &payload[len - SAVE_TALE_BYTES];
    len   -= SAVE_TALE_BYTES;
    /* THE STORMS (schema 37) come off the end next. */
    storm_b = &payload[len - SAVE_STORM_BYTES];
    len    -= SAVE_STORM_BYTES;
    /* WRECKAGE (schema 32) comes off the end next. */
    wreck_b = &payload[len - SAVE_WRECK_BYTES];
    len    -= SAVE_WRECK_BYTES;
    /* THE ARRIVAL CLOCK (schema 31) comes off the end next. */
    arrival_b = &payload[len - SAVE_ARRIVAL_BYTES];
    len      -= SAVE_ARRIVAL_BYTES;
    /* THE YEAR (schema 30) comes off the end next. */
    season_b = &payload[len - SAVE_SEASON_BYTES];
    len     -= SAVE_SEASON_BYTES;
    /* TENURE (schema 29) comes off the end next. */
    tenure_b = &payload[len - SAVE_TENURE_BYTES];
    len     -= SAVE_TENURE_BYTES;
    /* PRACTICE (schema 27) comes off the end next. */
    prac_b = &payload[len - SAVE_PRACTICE_BYTES];
    len   -= SAVE_PRACTICE_BYTES;
    /* THE PEOPLE (schema 26) come off the end next. */
    people_b = &payload[len - SAVE_PEOPLE_BYTES];
    len     -= SAVE_PEOPLE_BYTES;
    /* `[schema 23]` THE SEEPS come off the end first, being the last
     * block written. A count of zero is a migrated file that never had any,
     * and the loader below lays fresh ones. */
    seeps_b = &payload[len - SAVE_SEEPS_BYTES];
    len    -= SAVE_SEEPS_BYTES;
    /* WHO KNOWS WHAT (schema 20) comes off the end first: it is the last block
     * written, so everything below reads the payload in front of it. */
    know_b = &payload[len - SAVE_KNOW_BYTES];
    len   -= SAVE_KNOW_BYTES;
    /* THE ARCHIPELAGO (schema 19) comes off the end first, because it is the
     * last block written and everything below reads the payload in front of it
     * -- the slice block's own note, one block further out again. */
    over_b = &payload[len - SAVE_OVERWORLD_BYTES];
    len   -= SAVE_OVERWORLD_BYTES;
    /* THE SITE AND THE SEA (schema 18) next. */
    site_b = &payload[len - SAVE_SITE_BYTES];
    len   -= SAVE_SITE_BYTES;
    chan = &payload[len - SAVE_CHAN_BYTES];
    len  -= SAVE_CHAN_BYTES;
    needs = &payload[len - SAVE_NEEDS_BYTES];
    len  -= SAVE_NEEDS_BYTES;
    /* The slice block is the tail; everything below reads the schema-12
     * payload in front of it, so it is set aside here. */
    shore = &payload[len - SAVE_SHORE_BYTES];
    len  -= SAVE_SHORE_BYTES;
    slice = &payload[len - SAVE_SLICE_BYTES];
    len  -= SAVE_SLICE_BYTES;

    /* THE SITE GOES IN FIRST, AND IT IS CHECKED BEFORE ANYTHING IS WRITTEN.
     *
     * FIRST, because the site is what `world_band` divides by: the height
     * blocks, the prop derivation, the reeds and the food below all ask which
     * band a tile is in, and asking that against the OUTGOING site would read
     * the incoming world at the wrong scale. That is the very defect of "a
     * save reloads at the loading session's scale" -- and it would
     * survive the schema bump if the field arrived late.
     *
     * CHECKED, because a file describing an impossible place is not a file
     * this build can honour (relief at or under the tidal range is a
     * site under water). `site_load` refuses it and NOTHING has been written
     * to `world` yet, so a refused save leaves the running colony untouched --
     * the same property `world_set_site` has, arriving at the file. */
    {
        site_t   loaded_site;
        region_t loaded_region;

        if (site_load(&loaded_site, site_b) == 0) { return SAVE_ERR_SITE; }
        if (region_load(&loaded_region,
                        &site_b[SITE_STORE_BYTES]) == 0) { return SAVE_ERR_SITE; }
        /* THE ARCHIPELAGO GOES IN WITH THEM, and it is refused on the same
         * terms: `overworld_load` runs every record through its own predicate
         * and writes nothing if any of them fails, so a file describing an
         * impossible world leaves the running colony untouched. It is read
         * BEFORE the site is installed, for the same ordering reason the site
         * goes in first -- a half-installed world is one nobody generated. */
        if (overworld_load(&world->over, over_b) == 0) { return SAVE_ERR_SITE; }
        world->site   = loaded_site;
        world->region = loaded_region;
    }
    (void)memcpy(world->kind, payload, (size_t)WORLD_CELLS);
    (void)memcpy(world->desig, &payload[(size_t)WORLD_CELLS], (size_t)WORLD_CELLS);
    (void)memcpy(world->ore, &payload[(size_t)WORLD_CELLS * 2u], (size_t)WORLD_CELLS);
    /* THE RETIRED BAND SLOT IS NOT READ. Height is authoritative and arrives
     * below; a v11 file writes zeros here and a migrated file writes whatever
     * the migration left, and neither is consulted. */
    /* WHO KNOWS WHAT, FROM ITS OWN BLOCK. The union is rebuilt inside
     * `vis_load` from the members and the record, so the slot four arrays back
     * is not consulted -- a schema-19 file has had it turned into this block by
     * `migrate_19_to_20` before this line is reached. */
    if (!vis_load(world->vis, know_b)) { return SAVE_ERR_SHORT; }
    /* `[schema 23]` THE SEEPS. A count of zero is a file written before
     * they existed, and fresh ones are laid from the seed -- `worldgen_reeds`'
     * own load path, and sound here because such a colony has never had a
     * seep to spoil. A count the file cannot mean is treated the same way.
     *
     * `seep_touched` RIDES BIT 0x80 OF THE SPOIL BYTE, unpacked here --
     * see the write side's comment for why the schema did not need to move. */
    {
        uint32_t n = get_u32(&seeps_b[0]);
        int      i;

        world->seep_n = 0u;
        (void)memset(world->seep_spoil, 0, sizeof world->seep_spoil);
        (void)memset(world->seep_touched, 0, sizeof world->seep_touched);
        if ((n > 0u) && (n <= (uint32_t)WORLD_MAX_SEEPS)) {
            for (i = 0; i < (int)n; ++i) {
                const uint8_t *q = &seeps_b[4u + ((size_t)i * 5u)];
                int32_t        t = (int32_t)get_u32(&q[0]);

                if ((t < 0) || (t >= WORLD_CELLS)) { continue; }
                world->seep[world->seep_n]         = t;
                world->seep_spoil[world->seep_n]   = (uint8_t)(q[4] & 0x7Fu);
                world->seep_touched[world->seep_n] = (uint8_t)((q[4] & 0x80u) != 0u);
                world->seep_n++;
            }
        }
        if (world->seep_n == 0u) { worldgen_seeps(world); }
    }
    (void)memcpy(world->wet, &payload[(size_t)WORLD_CELLS * 5u], (size_t)WORLD_CELLS);
    /* THE BANDS ARE SUBTRACTED FROM WHAT `tide_load` IS SHOWN, and this is not
     * bookkeeping. Post-chain every payload is schema 8 and carries 32 trailing
     * band bytes; `tide_load` derives its candidate count from the space it is
     * given, so handing it the bands would make it read 16 phantom candidates.
     * It sees exactly what it saw before schema 8 existed. */
    /* THE COLONY BLOCK IS SUBTRACTED TOO, ALONGSIDE THE BANDS, for the
     * identical reason the bands were: `tide_load` derives its candidate count
     * from the space it is given. Post-chain every payload is schema 9 and ends
     * with 32 band bytes AND a fixed colony block; handing either to
     * `tide_load` would make it read phantom candidates. */
    /* AND THE MOISTURE AND HEIGHT BLOCKS TOO, for the identical
     * reason. Every schema that appends must appear in this subtraction or
     * `tide_load` reads its bytes as candidates. MOISTURE WAS MISSING HERE
     * SINCE SCHEMA 10 -- it did not surface because the extra span landed
     * inside `tide_load`'s own candidate cap, which is luck rather than
     * correctness. Height's 18,432 bytes would not have been so quiet. */
    if (tide_load(&world->tide, &world->site,
                  &payload[(size_t)WORLD_CELLS * 6u],
                  len - ((size_t)WORLD_CELLS * 6u)
                      - (size_t)SAVE_RECALL_BANDS
                      - SAVE_COLONY_BYTES
                      - SAVE_MOISTURE_BYTES
                      - SAVE_HEIGHT_BYTES) == 0) {
        return SAVE_ERR_SHORT;
    }
    /* THE FALL, from the scalar block's byte 3 (schema 6).
     * Safe unconditionally post-chain: every pre-6 file carries the byte as
     * reserved zero, and zero is the true fall value of every older
     * world. LOADING A FALLEN SAVE SHOWS THE FALL -- flag honoured, tide
     * running, no resurrection. */
    world->fall = payload[((size_t)WORLD_CELLS * 6u) + 3u];
    /* The bell, from the scalar block's reserved word. Read UNCONDITIONALLY,
     * because every file this build loads has been migrated to the current
     * schema and every pre-bell file carries the byte as reserved zero.
     *
     * The chain runs before this point, so the byte is always present. */
    world->recall = payload[((size_t)WORLD_CELLS * 6u) + 20u];
    /* The moon, from the same word (schema 24). Unconditional for the
     * same reason: the chain has run, and `migrate_23_to_24` has put the clock
     * there for every older file. */
    world->moon = (uint32_t)payload[((size_t)WORLD_CELLS * 6u) + 21u]
                  | ((uint32_t)payload[((size_t)WORLD_CELLS * 6u) + 22u] << 8);
    if (world->moon >= (uint32_t)WORLD_MOON_TICKS) { world->moon = 0u; }
    /* THE RELEASE BANDS, from the last 32 bytes (schema 8).
     * Unconditional for the same reason: the chain has run, so a file that
     * arrived as schema 7 has had `migrate_7_to_8` append UNSET for it.
     *
     * THE SAME TWO-CONSTANT CHECK AS THE WRITE SIDE. `SAVE_RECALL_BANDS` is
     * history and `WORLD_MAX_PAWNS` is a bound under review; a load that copied
     * 32 file bytes into a smaller array would be a buffer overrun, and one that
     * copied into a larger array would leave the tail uninitialised. Refusing is
     * the right answer to either. */
    if ((size_t)WORLD_MAX_PAWNS != (size_t)SAVE_RECALL_BANDS) {
        return SAVE_ERR_VERSION;
    }
    (void)memcpy(world->recall_band,
                 &payload[len - (size_t)SAVE_RECALL_BANDS - SAVE_COLONY_BYTES
                          - SAVE_MOISTURE_BYTES - SAVE_HEIGHT_BYTES],
                 (size_t)SAVE_RECALL_BANDS);
    /* THE COLONY, FROM THE TAIL (schema 9). Unconditional post-chain, the
     * same argument the bands make: a file that arrived as schema 8 has had
     * `migrate_8_to_9` append a block for it.
     *
     * A NULL sim PARSES AND DISCARDS. `--verify` asks only whether a file is
     * well formed and has no sim to restore into; the block is still inside
     * `payload_bytes` and still under the checksum, so a corrupt colony fails a
     * NULL read exactly as it fails a real one.
     *
     * A ZERO RETURN MEANS THE FILE SAID IT DOES NOT KNOW -- an older save --
     * and the running sim is LEFT ALONE. See SAVE_PAWN_N_UNKNOWN in save.h. */
    if (sim != NULL) {
        colony = colony_load(sim,
                             &payload[len - SAVE_COLONY_BYTES
                                      - SAVE_MOISTURE_BYTES
                                      - SAVE_HEIGHT_BYTES]);
    }
    /* THE PEOPLE (schema 26): roles and belief, for a colony that loaded. */
    if (colony != 0) {
        int i;

        for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
            const uint8_t *q = &people_b[(size_t)i * SAVE_PEOPLE_PAWN];

            sim->pawn[i].roles  = get_u16(&q[0]);
            sim->pawn[i].belief = (q[2] > (uint8_t)SIM_BELIEF_FULL)
                                      ? (uint8_t)SIM_BELIEF_FULL : q[2];
        }
        sim->talk_said[6] = people_b[3];
        /* PRACTICE (schema 27). A told state past SAID is a bad byte: SAID. */
        for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
            const uint8_t *q = &prac_b[(size_t)i * SAVE_PRACTICE_PAWN];
            int            r;

            for (r = 0; r < SIM_ROLE_MAX; ++r) {
                sim->prac[i][r] = get_u16(&q[(size_t)r * 2u]);
            }
            sim->pawn[i].prac_told = (q[(size_t)SIM_ROLE_MAX * 2u] > (uint8_t)PRAC_TOLD_SAID)
                                         ? (uint8_t)PRAC_TOLD_SAID
                                         : q[(size_t)SIM_ROLE_MAX * 2u];
            sim->pawn[i].home_floor = q[((size_t)SIM_ROLE_MAX * 2u) + 1u];
        }
        /* TENURE (schema 29). */
        for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
            sim->pawn[i].joined_tick = get_u32(&tenure_b[(size_t)i * SAVE_TENURE_PAWN]);
        }
        /* THE YEAR (schema 30). A day past the year is a bad byte: wrap it. */
        sim->year_day0 = (season_b[0] != 0u)
                             ? (uint8_t)((uint32_t)season_b[1] % SIM_YEAR_DAYS)
                             : sim_season_landing_day(&world->site);
        /* The later-tide line (schema 36), in the arrival head. */
        sim->tide_later_told = (arrival_b[1] != 0u) ? 1u : 0u;
        /* THE ARRIVAL CLOCK (schema 31). */
        if (arrival_b[0] != 0u) {
            sim->arr_wait  = get_u16(&arrival_b[2]);
            sim->arr_count = get_u16(&arrival_b[4]);
            for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) {
                sim->pawn[i].arrived = arrival_b[SAVE_ARRIVAL_HEAD + (size_t)i];
            }
        } else {
            uint32_t day = sim->tick / SIM_DAY_TICKS;

            sim->arr_wait  = (day >= SIM_SEASON_DAYS)
                                 ? (uint16_t)(day - SIM_SEASON_DAYS + 1u) : 0u;
            sim->arr_count = 0u;
            for (i = 0; i < (int)SAVE_COLONY_PAWNS; ++i) { sim->pawn[i].arrived = 0u; }
        }
        sim->arr_unhoused = 0u;
        /* WRECKAGE (schema 32). A piece off the map is a bad byte: dropped. */
        (void)memset(sim->wreck, 0, sizeof sim->wreck);
        if (wreck_b[0] != 0u) {
            sim->wreck_pending = (wreck_b[1] < (uint8_t)SIM_WRECK_SRC_COUNT) ? wreck_b[1] : 0u;
            sim->wreck_wait    = get_u16(&wreck_b[2]);
            sim->wreck_count   = get_u16(&wreck_b[4]);
            sim->fire_ever     = (wreck_b[6] != 0u) ? 1u : 0u;
            sim->talk_short_told = (wreck_b[7] != 0u) ? 1u : 0u;
            for (i = 0; i < SIM_WRECK_MAX; ++i) {
                const uint8_t     *o  = &wreck_b[SAVE_WRECK_HEAD + ((size_t)i * SAVE_WRECK_PIECE)];
                sim_wreck_piece_t *pc = &sim->wreck[i];
                uint32_t           t  = get_u32(&o[0]);

                pc->state = (uint8_t)(o[15] & 0x0Fu);
                if ((pc->state == 0u) || (pc->state > SIM_WRECK_FOUND) ||
                    (t >= (uint32_t)WORLD_CELLS) || (o[14] >= (uint8_t)SIM_WRECK_KIND_COUNT)) {
                    (void)memset(pc, 0, sizeof *pc);
                    continue;
                }
                pc->tile       = (int32_t)t;
                pc->land_tick  = get_u32(&o[4]);
                pc->found_tick = get_u32(&o[8]);
                pc->mark       = get_u16(&o[12]);
                pc->kind       = o[14];
                pc->source     = (uint8_t)(o[15] >> 4);
            }
        } else {
            uint32_t day = sim->tick / SIM_DAY_TICKS;

            sim->wreck_pending = 0u;
            sim->wreck_wait    = (day >= SIM_WRECK_QUIET_DAYS)
                                     ? (uint16_t)(day - SIM_WRECK_QUIET_DAYS + 1u) : 0u;
            sim->wreck_count   = 0u;
            sim->fire_ever     = 0u;
            sim->talk_short_told = 0u;
        }
        sim->wreck_lost = 0u;
        sim->tale_night = get_u16(&tale_b[0]);
        for (i = 0; i < SIM_MAX_PAWNS; ++i) {
            sim->tale[i] = (tale_b[8 + i] <= (uint8_t)SIM_TALE_NIGHTS) ? tale_b[8 + i] : 0u;
        }
        sim->storms_lived = (storm_b[0] != 0u) ? storm_b[2] : 0u;
        sim->storm_mark   = (storm_b[0] != 0u) ? storm_b[3] : 0u;
        sim->camp.screen  = ((storm_b[0] != 0u) && (storm_b[8] <= (uint8_t)SCREEN_UP))
                                ? storm_b[8] : 0u;
        sim->storm_on       = (storm_b[0] != 0u) ? ((storm_b[9] != 0u) ? 1u : 0u) : 0u;
        sim->storm_mornings = (storm_b[0] != 0u) ? storm_b[10] : 0u;
        sim->storm_fire_out = ((storm_b[0] != 0u) && (storm_b[11] <= (uint8_t)STORM_FIRE_NONE))
                                  ? storm_b[11] : 0u;
        sim->speed_kept     = (storm_b[0] != 0u) ? storm_b[17] : 0u;
        sim->card_owed      = (storm_b[0] != 0u)
                                  ? (uint8_t)(storm_b[16] & (CARD_OWED_SPRING | CARD_OWED_STORM)) : 0u;
        (void)memset(sim->storm_took, 0, sizeof sim->storm_took);
        if (storm_b[0] != 0u) {
            sim->storm_took[ITEM_WOOD] = get_u16(&storm_b[12]);
            sim->storm_took[ITEM_REED] = get_u16(&storm_b[14]);
            sim->storm_took[ITEM_COCKLES]  = get_u16(&storm_b[18]);
            sim->storm_took[ITEM_SAMPHIRE] = get_u16(&storm_b[20]);
        }
    }
    /* THE STORM'S TIDE (schema 37), once the tide itself is in. One already
     * past, or higher than any storm stands, is not a tide this build makes. */
    world->tide.surge_high  = 0u;
    world->tide.surge_cycle = 0u;
    if ((storm_b[0] != 0u) && (storm_b[1] != 0u) &&
        (get_u32(&storm_b[4]) >= world->tide.cycle) &&
        ((uint32_t)storm_b[1] <= ((uint32_t)world->site.tide_bands + SIM_SURGE_BANDS_MAX))) {
        world->tide.surge_high  = storm_b[1];
        world->tide.surge_cycle = get_u32(&storm_b[4]);
    }
    if (sim != NULL) { sim->blowing = sim_storm_blowing(world) ? 1u : 0u; }
    /* SURFACE MOISTURE, FROM THE TAIL (schema 10). Unconditional
     * post-chain, the same argument the bands and the colony make: a file that
     * arrived as schema 9 has had `migrate_9_to_10` append a block for it. */
    /* HEIGHT IS THE LAST BLOCK, so moisture's own tail offsets take
     * one more subtraction -- v9's and v10's discipline again. */
    (void)memcpy(world->moisture,
                 &payload[len - SAVE_HEIGHT_BYTES - SAVE_MOISTURE_BYTES],
                 (size_t)WORLD_CELLS);
    world->moisture_phase = get_u32(&payload[len - SAVE_HEIGHT_BYTES - 4u]);
    {
        int i;

        for (i = 0; i < WORLD_CELLS; ++i) {
            world->height[i] =
                get_u16(&payload[len - SAVE_HEIGHT_BYTES + ((size_t)i * 2u)]);
        }
    }
    /* THE `seen` FILL, ON MIGRATED SAVES ONLY. head.save_schema is the FILE's
     * version, so this fires exactly when the bitmap it is correcting came
     * from before observed was redefined as presence. A schema-5 save's `seen` was written
     * under the current meaning and must be left alone. */
    if (head.save_schema < 5u) { world_reveal_spawns(world); }
    /* AND THE MEMORY FILL, ON PRE-20 SAVES ONLY. Those files recorded
     * WHICH ground had been seen and never WHAT IT LOOKED LIKE, so there is no
     * last-seen state in them to restore. Filling it from the world as loaded
     * says "the colony's memory of everything it knows is correct as of this
     * moment", which is both the only claim the file supports and the claim it
     * already made -- the old renderer drew the live world through the fog.
     *
     * IT RUNS AFTER EVERY WORLD ARRAY IS IN, and that ordering is the whole of
     * its correctness: run it earlier and it photographs the OUTGOING world. */
    if (head.save_schema < 20u) { world_refresh_memory(world); }
    /* After the heights: deriving props reads the terrain. */
    slice_load(world, sim, colony, slice);
    /* A windbreak stands only round a finished camp, and the camp is only just
     * in: asked any earlier, this reads the camp the load is replacing. */
    if ((sim != NULL) && (sim->camp.state != (uint8_t)CAMP_DONE)) {
        sim->camp.screen = (uint8_t)SCREEN_NONE;
    }
    /* A file from before the shore has no reeds, and without them the camp
     * can't be finished: grow them now on bare ground. */
    if (head.save_schema < 14u) { worldgen_reeds(world); }
    shore_load(world, sim, colony, shore);
    needs_load(world, sim, colony, needs);
    /* A file from before the fire's flag: a fire burning now was lit. One
     * that has gone out leaves no trace, so it reads as never lit. */
    if ((head.save_schema < 33u) && (sim != NULL) && (colony != 0) &&
        (sim->fire.fuel > 0u)) {
        sim->fire_ever = 1u;
    }
    /* THE CHANNEL MARKS (schema 17). Whatever was in `chan` belonged to the
     * world this load just replaced; a file older than 17 carries a zeroed
     * band from the migration, which is "no marks" rather than another map's. */
    (void)memcpy(world->chan, chan, SAVE_CHAN_BYTES);
    /* A file from before the food has none on the ground: grow it now. */
    if (head.save_schema < 16u) { worldgen_food(world); }
    /* The ground classes are derived, not saved: rebuilt from what loaded. */
    worldgen_ground(world);
    /* THE LOAD JUST REPLACED THE TERRAIN, so every connectivity label
     * now describes a world that is gone. Marked HERE rather than at the call
     * site, because a caller that forgets is exactly the defect: `main.c`
     * carried this as a paragraph and nothing enforced it. `sim_tick` refuses
     * to advance until `conn_rebuild` clears it. */
    conn_mark_stale();
    if (generation_out != NULL) { *generation_out = head.generation; }

    chron_set_run_ordinal(head.run_ordinal);
    chron_set_next_id(head.next_entity_id);

    /* Sweep an orphaned .tmp from an interrupted write. The power-cut test
     * left one on three of five cuts: harmless, never read, truncated by the
     * next save -- but a colony that is never saved again keeps it forever. */
    {
        char tmp[256];

        if (snprintf(tmp, sizeof tmp, "%s.tmp", path) < (int)sizeof tmp) {
            (void)remove(tmp);
        }
    }
    return SAVE_OK;
}
