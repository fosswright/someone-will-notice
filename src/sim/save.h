#ifndef TW_SIM_SAVE_H
#define TW_SIM_SAVE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "sim.h"
#include "world.h"

/* On-disk header. All three version numbers live here alongside TW_MAGIC:
 * the product version, the save schema, and the
 * chronicle schema, which is separate BECAUSE chronicles outlive the runs that
 * wrote them and must not be migrated every time a pawn field
 * changes. */
/* Schema 1, kept verbatim so v1 saves can still be read. v0.1.0 is tagged and
 * this is the layout it wrote. */
typedef struct {
    uint32_t magic;
    uint32_t save_schema;
    uint32_t chronicle_schema;
    uint32_t generation;
    uint32_t payload_bytes;
    uint32_t checksum;
    char     product[16];
} save_header_v1_t;

/* Schema 2 adds the identity state that must be persisted: the run
 * ordinal, and the entity-id counter. */
typedef struct {
    uint32_t magic;
    uint32_t save_schema;
    uint32_t chronicle_schema;
    uint32_t generation;
    uint32_t payload_bytes;
    uint32_t checksum;
    char     product[16];
    uint16_t run_ordinal;
    uint16_t _pad;
    uint32_t next_entity_id;
    /* `[SCHEMA 12]` THE SIZE OF THE WORLD THIS FILE HOLDS.
     *
     * WHY IT EXISTS. Every payload offset in this format is `WORLD_CELLS * N`,
     * so a build whose world is a different size read a perfectly good file as
     * a SHORT one -- and `SAVE_ERR_TOO_OLD` exists in this very enum because
     * saying the wrong thing about a file we recognise "would teach the reader
     * the wrong rule". A save from a world that no longer exists is not
     * corrupt. Now it can say so.
     *
     * ZERO MEANS UNKNOWN, not zero-sized: schema 11 and earlier carry no such
     * field, and a file that does not state its size is checked the old way,
     * by its payload length alone.
     *
     * `uint16_t` because the world is bounded far below 65,535 on the other
     * axis already -- tile indices are `uint16_t` (`sim.h`), which caps a
     * square world at 255 x 255. */
    uint16_t world_w;
    uint16_t world_h;
} save_header_t;

typedef enum {
    SAVE_OK = 0,
    SAVE_ERR_IO,
    SAVE_ERR_MAGIC,
    SAVE_ERR_VERSION,     /* unknown, INCLUDING newer than this build */
    SAVE_ERR_CHECKSUM,
    SAVE_ERR_SHORT,
    SAVE_ERR_MIGRATE,
    /* REFUSED FOR BEING OLDER THAN THIS BUILD CAN READ. Distinct from
     * SAVE_ERR_VERSION on purpose: the schema is perfectly KNOWN, and saying
     * "unknown save schema version" about a file we recognise and decline
     * would teach the reader the wrong rule -- the same argument the trap
     * headers make about a trap that misstates why it fired. */
    SAVE_ERR_TOO_OLD,
    /* `[SCHEMA 12]` THE FILE STATES A WORLD SIZE THIS BUILD DOES NOT HAVE.
     *
     * DISTINCT FROM `SAVE_ERR_SHORT` ON PURPOSE, and for the same reason
     * `SAVE_ERR_TOO_OLD` is distinct from `SAVE_ERR_VERSION`: the file is
     * intact, its checksum would pass, and nothing about it is damaged. It
     * describes a world this build cannot hold. Reporting that as "shorter
     * than its header claims" is a true sentence about the bytes and a false
     * one about the file. */
    SAVE_ERR_WORLD_SIZE,
    /* `[SCHEMA 18]` THE FILE'S SITE IS NOT A SITE THIS WORLD COULD HOLD.
     *
     * DISTINCT FOR THE REASON THE TWO ABOVE ARE DISTINCT: nothing is damaged
     * and the checksum passes. The file describes an IMPOSSIBLE PLACE -- most
     * plainly, one whose relief does not clear its own tidal range, which
     * is a site under water. `site_check` names which predicate
     * failed; reporting that as a short or corrupt file would be a true
     * sentence about the bytes and a false one about the world. */
    SAVE_ERR_SITE
} save_result_t;

/* THE OLDEST SCHEMA THIS BUILD WILL LOAD.
 *
 * A MIGRATION MAY PRESERVE WHAT A FILE IMPLIES. IT MAY NOT INVENT WHAT A FILE
 * LACKS. Schema 3 carries no elevation -- not a default, not an implied value,
 * nothing -- so filling the band array with zeroes would not migrate elevation,
 * it would ASSERT one that was never recorded. `seen -> 1` was sound by that
 * test and `band -> 0` was not, which is why 3 -> 4 is refused rather than
 * half-migrated.
 *
 * NOT TW_SAVE_SCHEMA. The floor is a separate number precisely so that 4 -> 5
 * can be migratable: raising it is a decision, not a side effect of bumping
 * the current version. */
#define SAVE_MIN_SCHEMA 4u

const char *save_strerror(save_result_t r);

/* THE HEADER'S SIZE ON DISK, FOR PROBES AND TESTS.
 *
 * A fixture reconciliation reads the band slot straight out of a fixture
 * file and compares it against the loaded world's derived band -- which needs
 * to know where the payload starts. Exposed as a FUNCTION rather than a macro
 * so the struct stays private: `worldgen_heights`'s precedent, and the same
 * reason. Anything that can differ must be READ, not reconstructed.
 *
 * `[IT TAKES A SCHEMA SINCE 12, AND THAT IS NOT A CONVENIENCE.]` The header
 * has grown twice -- 40 bytes at schema 1, 48 at schema 2, 52 at schema 12 --
 * so "the header's size" is not one number and never was. It returned
 * `sizeof(save_header_t)` and was right only because nothing had grown it
 * since schema 2. GROWING IT BROKE THE BAND PROBE IMMEDIATELY: the seek landed
 * four bytes late in every pre-12 fixture and 5,600 tiles "disagreed" with
 * their own file. Measured, not predicted -- the tests said so on the first
 * run after the field landed, which is the version of this that costs nothing.
 *
 * Pass the schema the FILE states, never `TW_SAVE_SCHEMA`. */
size_t save_header_bytes(uint32_t schema);

/* Write .tmp, fsync, rename. dirsync is verified on this mount, so
 * the rename's durability is not left to the page cache -- but vfat has no
 * journal and rename-over is create-entry plus remove-entry, so the checksum
 * above is what makes a torn write detectable rather than plausible. */
/* THE CURRENT SCHEMA'S PAYLOAD SIZE, EXPORTED SO THERE IS ONE DEFINITION.
 *
 * It was private, and `test_refusals` carried its own copy as
 * `WORLD_CELLS * 3`. That copy went stale at the 2->3 bump -- the test wrote a
 * TRUNCATED file, so save_read returned SAVE_ERR_SHORT on the length check and
 * the flipped byte it existed to test was never reached. It reported a
 * checksum failure it had not exercised (the first instance of
 * that shape inside the test suite).
 *
 * IT WENT STALE AGAIN AT THE 3->4 BUMP, because the fix last time was to the
 * NUMBER and not to the duplicate. The test's own comment predicted it: "it is
 * hardcoded because save.c does not export PAYLOAD_BYTES." Exporting it is the
 * fix that comment asked for: one definition rather than two that
 * agree until they do not. */
#define SAVE_PAYLOAD_BYTES ((size_t)WORLD_CELLS * 5u)

/* SCHEMA 5's PAYLOAD IS VARIABLE, and it is the first one that is.
 *
 * Fixed part: the five schema-4 arrays plus `wet`, then the tide's scalars.
 * Variable part: the live candidate slice, `candidate_n` entries of two bytes.
 *
 * WHY VARIABLE RATHER THAN A FIXED WORLD_CELLS-SIZED SLOT. The queue peaks at
 * 3900 tiles of 9216 (measured, three seeds) and is EMPTY between sweeps, so a
 * fixed slot would pay 18,432 bytes on every save to carry nothing most of the
 * time. Length-prefixed pays it only mid-sweep.
 *
 * The cap is what a save must never exceed, not what it usually is. */
/* SCHEMA 7 GROWS THE SCALAR BLOCK 16 -> 24: the per-step clock became the
 * cycle PHASE in place, and the cycle counter plus a reserved word were
 * appended (the cycle object). The historical size is NAMED
 * rather than written as an expression of the current one -- the
 * 2->3 lesson: a later bump must not move every migration's expectation at
 * once. */
#define SAVE_TIDE_SCALARS_V6 16u
#define SAVE_TIDE_SCALARS    24u
#define SAVE_PAYLOAD_V5_FIXED \
    (((size_t)WORLD_CELLS * 6u) + (size_t)SAVE_TIDE_SCALARS_V6)
#define SAVE_PAYLOAD_V5_MAX \
    (SAVE_PAYLOAD_V5_FIXED + ((size_t)WORLD_CELLS * 2u))
#define SAVE_PAYLOAD_V7_FIXED \
    (((size_t)WORLD_CELLS * 6u) + (size_t)SAVE_TIDE_SCALARS)
#define SAVE_PAYLOAD_V7_MAX \
    (SAVE_PAYLOAD_V7_FIXED + ((size_t)WORLD_CELLS * 2u))

/* SCHEMA 8 ADDS THE PER-PAWN RELEASE BANDS -- THE FIRST PER-PAWN
 * STATE EVER TO ENTER THE SAVE FORMAT.
 *
 * WRITTEN AS A LITERAL 32 AND NOT AS `WORLD_MAX_PAWNS`, DELIBERATELY, and this
 * is the 2->3 lesson stated at `SAVE_TIDE_SCALARS_V6` applied to a new field:
 * A FILE FORMAT'S SIZES ARE HISTORY AND MUST NOT MOVE WHEN A RUNTIME CONSTANT
 * DOES. If `WORLD_MAX_PAWNS` is
 * re-based, every schema-8 file already written still has 32 bands in it, and
 * an expression would silently re-interpret them. The two are checked against
 * each other at the write site instead.
 *
 * PLACED AFTER THE TIDE SCALARS AND BEFORE THE CANDIDATE SLICE, which is
 * `migrate_6_to_7`'s precedent: the candidate queue is the only variable-length
 * part, so anything fixed goes in front of it and the queue moves up. */
#define SAVE_RECALL_BANDS 32u
#define SAVE_PAYLOAD_V8_FIXED \
    (((size_t)WORLD_CELLS * 6u) + (size_t)SAVE_TIDE_SCALARS \
     + (size_t)SAVE_RECALL_BANDS)
#define SAVE_PAYLOAD_V8_MAX \
    (SAVE_PAYLOAD_V8_FIXED + ((size_t)WORLD_CELLS * 2u))

/* THE INTERFACE IS WIDE AND THE FORMAT IS NOT -- YET. `sim` is accepted and
 * IGNORED at this commit; the schema is still 8 and the payload still carries
 * the world alone. This is the seam without the value,
 * separated on purpose:
 *
 *   - main.c's load site says the widening is "one of the three costed options
 *     for the real fix, and taking it as a side effect of a bug fix would
 *     decide that design at the keyboard." It is taken deliberately, alone,
 *     and green.
 *   - AND IT KEEPS THE SCHEMA-8 WINDOW OPEN. A fixture is genuine only while
 *     the writer that made it is live; changing the signature does not change
 *     what `save_write` emits, so v8 stays capturable until the payload moves.
 *
 * WHAT FALSIFIES "this is done": `TW_SAVE_SCHEMA` is 8. When it is 9 and the
 * colony block exists, these comments come out with it.
 *
 * THE WAITING CONSUMER NOW HAS A NAME. The explore
 * order (`sim->explore`, and each pawn's `explore_state`) IS colony state and
 * IS NOT PERSISTED. The bell is, twenty bytes away at `save.c`'s
 * `world->recall` -- so ring, save, load and it is still ringing; explore,
 * save, load and everyone is idle with nothing said.
 *
 * THAT IS A SCOPE DECISION RATHER THAN AN OVERSIGHT. The explore behaviour was
 * approved; taking schema 9 is a widening, and it closes the v8 capture
 * window irreversibly. The gap is filed rather than discovered. THIS SEAM IS WHAT IT IS WAITING FOR. A widened interface
 * that never grew a payload would be dead weight, and `grep -n "IGNORED at
 * this commit" src/sim/save.*` is the inventory.
 *
 * NULL IS MEANINGFUL ON BOTH, AND IT IS NOT AN ESCAPE HATCH:
 *
 *   WRITE -- a NULL sim means THERE IS NO COLONY, and the file will say so
 *   rather than omit the question. `--savestorm` builds a world and never
 *   calls `sim_init`, so its world genuinely has no pawns; writing zero is a
 *   true statement about it, not a gap.
 *
 *   READ -- a NULL sim means PARSE THE COLONY AND DISCARD IT. `--verify` asks
 *   whether a file is well formed, and it has no sim to restore into. The
 *   block is still length-checked and still covered by the checksum, so a
 *   corrupt colony block fails a NULL read exactly as it fails a real one.
 *
 * A SECOND PAIR OF FUNCTIONS WAS THE ALTERNATIVE AND WAS DECLINED: two writers
 * for one format is the parallel-copy defect with a file on the end of
 * it, and the copy that is not exercised is the one that rots. */
/* ---------------------------------------------------------------------------
 * SCHEMA 9: THE COLONY BLOCK.
 *
 * IT GOES AT THE VERY END, AFTER THE RELEASE BANDS, and that placement is
 * forced rather than chosen. `save_read` locates the bands from the END of the
 * payload (`len - SAVE_RECALL_BANDS`) and bounds `tide_load` the same way,
 * because the candidate queue in front of them is the only variable-length
 * part. Anything inserted before the bands moves both. A FIXED block appended
 * after them keeps every existing offset derivable, at the cost of one more
 * subtraction.
 *
 * WHAT IT CARRIES: SITUATION. Where people are, what they hold, what they are
 * walking to, and the two things that decide what happens on the next tick --
 * the clock and the grade RNG.
 *
 * WHAT IT DOES NOT CARRY: THE RECORD. Mined totals, grade histogram, the
 * mining log, per-pawn tallies, and every instrument array. Carrying them is
 * an OPEN QUESTION, not a decision taken here. Carrying situation is the
 * minimum; carrying the record is the expansion.
 *
 * AND IT DOES NOT CARRY THE PATHS. 32 x `path_t` is 65,664 bytes, 63% of
 * `sim_t`. They are re-derived on load instead: a pawn
 * re-plans a route to the job it still holds.
 *
 * EVERY FIELD IS WRITTEN INDIVIDUALLY AND NEVER AS A STRUCT. A raw `memcpy` of
 * `pawn_t` would carry the compiler's padding bytes into the file, and two
 * machines need not agree on what is in them -- which is a host/device
 * divergence introduced BY the serialisation, and determinism has to survive a load.
 *
 * `pawn_n` IS A FIELD, NOT AN INFERENCE. Counting living pawns to recover it
 * would make "a colony of zero" and "a colony that died" the same bytes. They
 * are different states and the file must keep them apart: a fallen colony is
 * `fall = 1` with its roster intact, and a world that never had a colony is
 * `fall = 0` with none. The distinction is structural, not incidental. */
#define SAVE_COLONY_PAWNS 32u    /* HISTORY. Not SIM_MAX_PAWNS -- see below. */
#define SAVE_COLONY_JOBS  256u   /* HISTORY. Not SIM_MAX_JOBS. */
/* 27 = tile 4, id 4, job 2, jobs_done 2, grade_sum 2, idle_wait 2, drown 2,
 *      then 9 single bytes: alive, work, roles (retired at schema 26: zero,
 *      the roles are in the people block), had_job, move_wait, carry,
 *      haul_state, seen_depth, fleeing.
 *
 * `step` IS DELIBERATELY ABSENT, and that is not an
 * oversight. It is an index INTO the path, and the path is not carried, so a
 * restored `step` would index a path that does not exist. Both are zeroed on
 * load. Carrying a cursor without the thing it points into is the parallel-copy
 * defect in miniature: a field that looks like state and means nothing. */
#define SAVE_PAWN_BYTES   27u
/* 9 = tile 4, owner 2, then state, was_blocked, kind. */
#define SAVE_JOB_BYTES     9u
/* pawn_n 2, reserved 2, tick 4, grade_rng.state 8, grade_rng.inc 8. */
#define SAVE_COLONY_HEAD  24u
#define SAVE_COLONY_BYTES \
    ((size_t)SAVE_COLONY_HEAD \
     + ((size_t)SAVE_COLONY_PAWNS * (size_t)SAVE_PAWN_BYTES) \
     + ((size_t)SAVE_COLONY_JOBS * (size_t)SAVE_JOB_BYTES))

/* `SAVE_PAYLOAD_V8_*` ABOVE IS FROZEN AND MUST NOT GROW. Every schema-8 file
 * ever written is still 6 arrays + 24 scalars + queue + 32 bands, and both v8
 * fixtures are exactly that. The V9 set is ADDED beside it; the two static
 * buffers in save.c are sized from V9_MAX and NOT by editing V8_MAX, which is
 * where a hurried fix would land because V8_MAX is the name at the point of
 * pain. */
#define SAVE_PAYLOAD_V9_FIXED (SAVE_PAYLOAD_V8_FIXED + SAVE_COLONY_BYTES)
#define SAVE_PAYLOAD_V9_MAX \
    (SAVE_PAYLOAD_V9_FIXED + ((size_t)WORLD_CELLS * 2u))

/* `SAVE_PAYLOAD_V9_*` IS NOW FROZEN TOO, for the same reason V8 was: every
 * schema-9 file ever written ends with the colony block and nothing after it.
 * THE V10 SET IS ADDED BESIDE IT, defined in terms of V9 -- the chain is
 * `V8 -> V9 -> V10`, each in terms of the last, and no earlier macro moves.
 *
 * SURFACE MOISTURE (schema 10): `WORLD_CELLS` bytes plus a 4-byte phase.
 * APPENDED AFTER THE COLONY BLOCK, so every offset the reader derives from the
 * FRONT is untouched and every one derived from the END takes one more
 * subtraction. That is v9's own discipline, applied again rather than
 * reinvented. */
#define SAVE_MOISTURE_BYTES ((size_t)WORLD_CELLS + 4u)
#define SAVE_PAYLOAD_V10_FIXED (SAVE_PAYLOAD_V9_FIXED + SAVE_MOISTURE_BYTES)
#define SAVE_PAYLOAD_V10_MAX \
    (SAVE_PAYLOAD_V10_FIXED + ((size_t)WORLD_CELLS * 2u))

/* SCHEMA 11 — THE HEIGHT FIELD.
 *
 * TWO BYTES PER TILE, and the width is forced rather than chosen: `WORLD_BANDS`
 * is 16 and `site_rise_divisor` reaches 40 steps per band at `relief_m` 2, so
 * 640 distinct heights, which a byte cannot express.
 *
 * APPENDED AFTER THE MOISTURE BLOCK, v9's and v10's own discipline applied a
 * third time: every offset derived from the FRONT is untouched.
 *
 * `[AND THE BAND SLOT AT `WORLD_CELLS * 3` IS RETIRED, NOT REUSED.]` `band[]`
 * no longer exists in `world_t` -- it would be a copy beside the height it derives
 * from -- and a v11 file writes ZEROS there. THE SLOT IS KEPT SO EVERY
 * `WORLD_CELLS * N` OFFSET IN THIS FILE AND IN THE WHOLE MIGRATION CHAIN STAYS
 * PUT; renumbering them is a change with no test that would catch a mistake,
 * and V8/V9 are frozen precisely because those offsets are load-bearing.
 *
 * IT COSTS 9,216 DEAD BYTES PER SAVE AND THAT IS STATED RATHER THAN HIDDEN.
 * REVISIT TRIGGER: the next schema that renumbers the payload for its own
 * reasons reclaims this slot at no extra risk. Not before -- a renumber on its
 * own buys nothing and risks the chain.
 *
 * SERIALISED PER ELEMENT WITH `put_u16`, NOT MEMCPY'D. Every per-tile array
 * before this was `uint8_t`, so a wholesale copy was byte-order-free. This one
 * is not, and both platforms being little-endian is not a thing to depend on
 * silently in the one property `make check-device` proves byte-for-byte across
 * two architectures. `put_u16` is already the file's own idiom for scalars. */
#define SAVE_HEIGHT_BYTES ((size_t)WORLD_CELLS * 2u)
#define SAVE_PAYLOAD_V11_FIXED (SAVE_PAYLOAD_V10_FIXED + SAVE_HEIGHT_BYTES)
#define SAVE_PAYLOAD_V11_MAX \
    (SAVE_PAYLOAD_V11_FIXED + ((size_t)WORLD_CELLS * 2u))

/* SCHEMA 13 -- FIRST TIDE. One block appended after the heights, holding
 * everything the slice added: the camp and run flags, per-pawn stranger and
 * carry state, the fetch item on each job, and the prop and wood layers.
 *
 *   head   [0] flags (bit 0: props must be derived -- a migrated file)
 *          [1] camp state  [2..5] camp centre  [6] stone in  [7] wood in
 *          [8..9] build progress  [10] run_over  [11] goal
 *          [12] first wood  [13] first stone  [14] turn pending
 *          [15] leader + 1 (0 = none recorded)
 *          [16..17] spring highs passed  [18] this spring low's
 *          FLATS_OUT said; the rest zero
 *   pawns  joined, carry_kind, cut_off, high_ground, full_told, found,
 *          2 zero,
 *          wake_tile (u32, 0xFFFFFFFF = unknown), water_told (u32)
 *   jobs   item
 *   prop, then wood, one byte per cell */
#define SAVE_SLICE_HEAD   32u
#define SAVE_SLICE_PAWN   16u
#define SAVE_SLICE_FLAG_DERIVE_PROPS 0x01u
#define SAVE_SLICE_BYTES \
    ((size_t)SAVE_SLICE_HEAD \
     + ((size_t)SAVE_COLONY_PAWNS * (size_t)SAVE_SLICE_PAWN) \
     + (size_t)SAVE_COLONY_JOBS \
     + ((size_t)WORLD_CELLS * 2u))
#define SAVE_PAYLOAD_V13_FIXED (SAVE_PAYLOAD_V11_FIXED + SAVE_SLICE_BYTES)
#define SAVE_PAYLOAD_V13_MAX   (SAVE_PAYLOAD_V11_MAX + SAVE_SLICE_BYTES)

/* SCHEMA 14: THE SHORE, appended after the slice block. Clay and reed, pits
 * and stubble, drift and the way home.
 *
 *   head   [0] first clay  [1] first reed  [2] SEA_TOOK said this tide
 *          [3] clay in camp  [4] reed in camp  [5] the danger order (schema 15)
 *          [8..27] items the sea took, u32 per ITEM_* (5); the rest zero
 *   pawns  home_told, homeward, 2 zero
 *   clay, reed, regrow, strand: one byte per cell */
#define SAVE_SHORE_HEAD   32u
#define SAVE_SHORE_PAWN    4u
#define SAVE_SHORE_BYTES \
    ((size_t)SAVE_SHORE_HEAD \
     + ((size_t)SAVE_COLONY_PAWNS * (size_t)SAVE_SHORE_PAWN) \
     + ((size_t)WORLD_CELLS * 4u))
#define SAVE_PAYLOAD_V14_FIXED (SAVE_PAYLOAD_V13_FIXED + SAVE_SHORE_BYTES)
#define SAVE_PAYLOAD_V14_MAX   (SAVE_PAYLOAD_V13_MAX + SAVE_SHORE_BYTES)

/* SCHEMA 15: THE STANDING ORDER FOR DANGER takes shore head byte [5],
 * which every schema-14 file holds as zero: SIM_DANGER_HOME, the default. The
 * payload does not move. pawn homeward may now hold any SIM_HOMEWARD_*. */

/* SCHEMA 16: THE NEEDS, appended after the shore block.
 *
 *   head   [0..1] the hearth's ticks of fire (u16)
 *          [4..11] items the sea took, u32 per ITEM_* from ITEM_KINDS_V14 on
 *          (cockles, samphire); the rest zero
 *   pawns  need[3] (u16 each), need_empty (u16), need_act, need_told,
 *          need_timer (u16), need_tile (u32, 0xFFFFFFFF = none), need_cooked,
 *          3 zero
 *   cockle, samphire: one byte per cell */
/* The three needs schema 16 laid out at k*2. A fourth (thirst) could not join
 * them -- k*2 for it is `need_empty`'s [6] -- so it took the record's reserved
 * tail instead (schema 23). This constant is what keeps the loop honest about
 * which three it means. */
#define SAVE_NEEDS_V16_COUNT 3
#define SAVE_NEEDS_HEAD   32u
#define SAVE_NEEDS_PAWN   20u
#define SAVE_NEEDS_BYTES \
    ((size_t)SAVE_NEEDS_HEAD \
     + ((size_t)SAVE_COLONY_PAWNS * (size_t)SAVE_NEEDS_PAWN) \
     + ((size_t)WORLD_CELLS * 2u))
#define SAVE_PAYLOAD_V16_FIXED (SAVE_PAYLOAD_V14_FIXED + SAVE_NEEDS_BYTES)
#define SAVE_PAYLOAD_V16_MAX   (SAVE_PAYLOAD_V14_MAX + SAVE_NEEDS_BYTES)

/* SCHEMA 22: THE FIRE, in the needs head's remaining reserved run.
 *
 *   head   [22..25] the fire's tile (u32), [26..27] its ticks of fire (u16)
 *
 * NO BYTES ARE ADDED AND NOTHING IS WRITTEN BY THE MIGRATION, which is schema
 * 15's and 21's shape: every schema-21 file holds this run as zero, and zero
 * FUEL is exactly "no fire" -- which is the true state of a colony saved
 * before fires existed. The tile is read only while the fuel is nonzero, so
 * the zero tile such a file carries is never consulted; the loader normalises
 * it to -1 anyway, because a tile field that is sometimes 0-meaning-nowhere is
 * the class of bug `sim_init`'s own pole comment records. */

/* SCHEMA 17: THE CHANNEL MARKS, appended after the needs block: one byte per
 * cell, `world->chan` as it stands.
 *
 * WHY NOW, AND NOT EARLIER. `world.h` deferred saving `chan` with a stated
 * TRIGGER rather than a hope: "the first system that READS `chan` at runtime
 * -- rather than at generation -- makes both owed". The sediment levee the
 * renderer draws is that reader, so a loaded colony without this band draws no
 * banks and the map is a half-restore. The marks cannot be rebuilt from the
 * terrain on load: `carve_channels` wrote them against a pre-incision height
 * field that generation threw away.
 *
 * NOT HASHED, and that half of the debt stays open on purpose. Nothing in the
 * sim reads `chan`, so a divergence in it cannot change play -- it changes a
 * picture. Folding it into `world_hash` would re-baseline every fixture to
 * guard a drawing. The trigger for THAT half is a sim rule that reads `chan`.
 *
 * A file older than 17 has no marks; the migration appends a zeroed band, so
 * an old colony loads with no banks drawn rather than with another map's. */
#define SAVE_CHAN_BYTES        ((size_t)WORLD_CELLS)
#define SAVE_PAYLOAD_V17_FIXED (SAVE_PAYLOAD_V16_FIXED + SAVE_CHAN_BYTES)
#define SAVE_PAYLOAD_V17_MAX   (SAVE_PAYLOAD_V16_MAX + SAVE_CHAN_BYTES)

/* SCHEMA 18: THE SITE AND THE REGION, appended after the channel marks.
 *
 * WHY IT IS OWED, IN ONE SENTENCE: `save.c`
 * serialises no part of `site_t`, so a save RELOADS AT THE LOADING SESSION'S
 * SCALE. That was harmless while every site was the same site and every tide
 * mark was a macro. It stops being harmless the moment the record carries the
 * range, the marks and the period -- a file without them is a world that
 * changes shape when you open it, silently, and looks like a generator bug.
 *
 * THE LAYOUT IS NOT HERE. `site_store` and `region_store` own it, beside the
 * structs they describe, for the reason `tide_store` already gives: this file
 * knowing a record's field order would be a second description of one thing.
 * These two constants are SIZES, which the payload arithmetic genuinely needs.
 *
 * APPENDED, v9's discipline applied a sixth time: every offset the reader
 * derives from the FRONT is untouched and every one derived from the END takes
 * one more subtraction.
 *
 * AND IT IS HASHED -- half of it. `world_hash` folds the site;
 * the region is saved and unhashed on `chan`'s precedent, because no
 * sim rule reads it. */
#define SAVE_SITE_BYTES        ((size_t)SITE_STORE_BYTES + (size_t)REGION_STORE_BYTES)
#define SAVE_PAYLOAD_V18_FIXED (SAVE_PAYLOAD_V17_FIXED + SAVE_SITE_BYTES)
#define SAVE_PAYLOAD_V18_MAX   (SAVE_PAYLOAD_V17_MAX + SAVE_SITE_BYTES)

/* SCHEMA 19: THE WHOLE ARCHIPELAGO, appended after the site and its sea.
 *
 * WHY THE SITE WAS NOT ENOUGH. Schema 18 put the island in the file, which
 * stopped a save reloading at the loading session's scale. The world must
 * persist for the save, so a later run can return to it and ruins have
 * somewhere to be, which the site cannot carry. A file holding
 * only the island the colony woke on is a file in which the other forty do not
 * exist -- the chart would redraw them from the seed, which works only while
 * the generator never changes, and the moment it does every old save's world
 * silently becomes a different world.
 *
 * THE LAYOUT IS NOT HERE. `overworld_store` owns it, beside the record it
 * describes, for the reason `site_store` and `tide_store` already give.
 *
 * FIXED SIZE AND APPENDED, v9's discipline a seventh time: the block is the
 * ARRAYS' size and not the world's, so every offset the reader derives from
 * the END takes one more subtraction rather than becoming variable.
 *
 * NOT HASHED, on `chan`'s and `region`'s precedent: no sim rule reads another
 * island, so a divergence there changes provenance and not a tick of play. The
 * ARM/x86 check folds `overworld_hash` separately instead, which is the
 * instrument that would actually see a generator diverging. */
#define SAVE_OVERWORLD_BYTES   ((size_t)OVERWORLD_STORE_BYTES)
#define SAVE_PAYLOAD_V19_FIXED (SAVE_PAYLOAD_V18_FIXED + SAVE_OVERWORLD_BYTES)
#define SAVE_PAYLOAD_V19_MAX   (SAVE_PAYLOAD_V18_MAX + SAVE_OVERWORLD_BYTES)

/* SCHEMA 20: WHO KNOWS WHAT, appended after the archipelago.
 *
 * WHY THE OLD SLOT WAS NOT ENOUGH. Every schema from 5 to 19 carried the whole
 * of this game's knowledge as ONE byte per tile at payload offset
 * `WORLD_CELLS * 4` -- a union fog, which has no owners in it. Now
 * knowledge is per colonist, it spreads, and it FADES when its last living
 * witness dies, and none of those three can be expressed by a bitmap with no
 * names attached: a bitmap does not contract.
 *
 * THE LAYOUT IS NOT HERE. `vis_store` owns it, beside the struct it describes,
 * for the reason `site_store`, `tide_store` and `overworld_store` already
 * give: this file knowing a record's field order would be a second description
 * of one thing. `VIS_STORE_BYTES` is a SIZE, which the payload arithmetic
 * genuinely needs.
 *
 * `[THE OLD SLOT STAYS, AND IT IS WRITE-ONLY NOW.]` Every offset in this file
 * and in the whole migration chain is derived from `WORLD_CELLS * N`, so the
 * slot cannot be removed without moving all of them -- the retired band slot
 * at `* 3` is the monument to that. `save_write` fills it with the colony
 * UNION, which is derived; `save_read` consults it only for a pre-20 file,
 * where it is the whole of what that file knew. It is under the checksum
 * either way. Writing something derived is not a second truth while exactly
 * one reader exists and it is a migration.
 *
 * FIXED SIZE AND APPENDED, v9's discipline an eighth time: every offset the
 * reader derives from the FRONT is untouched and every one derived from the
 * END takes one more subtraction.
 *
 * AND IT IS HASHED. `world_hash` folds `vis`, and it did before -- what
 * changed is how much of it there is. Knowledge decides what the idle fold
 * calls a frontier, so a divergence here is a divergence in where colonists
 * walk, which is exactly the class that must be inside the hash. */
#define SAVE_KNOW_BYTES        ((size_t)VIS_STORE_BYTES)
#define SAVE_PAYLOAD_V20_FIXED (SAVE_PAYLOAD_V19_FIXED + SAVE_KNOW_BYTES)
#define SAVE_PAYLOAD_V20_MAX   (SAVE_PAYLOAD_V19_MAX + SAVE_KNOW_BYTES)

/* SCHEMA 21: WHAT THE COLONY HAS WATCHED OF THE TIDE, AND ITS POLE.
 * THE PAYLOAD DOES NOT MOVE. Both take bytes the slice head has always
 * reserved and every schema-20 file holds as ZERO, which is schema 15's
 * precedent exactly -- the standing order for danger took shore head byte [5]
 * the same way, and zero was the default it wanted.
 *
 * ZERO IS THE RIGHT PAST HERE AND THAT IS WHY IT FITS. A file written before
 * this schema belongs to a colony that has watched nothing it wrote down: stage
 * SIM_TIDE_NOTHING, no mark, no counts. It is not a lossy migration -- the old
 * gauge was a function of the tick, and the tick is in the file, so nothing is
 * being thrown away that the file ever held. A loaded colony learns the sea by
 * watching from the tide it loads into, which is the intended behaviour.
 *
 * Slice head, appended into the reserved run:
 *   [19] the SIM_TIDE_* stage   [20] the high-water mark's band
 *   [21..22] tides watched      [23..24] spring highs watched
 *   [25..26] whole days watched [27..30] the day those two are about
 *   [31] highs watched in it, bit 7 set if one in it was missed
 * Needs head, the same way -- the SHORE head had no room left, because
 * [8..27] there is the sea's tally, and which head a field sits in is a fact
 * about the FILE rather than about the field:
 *   [12] the pole's state  [13] the band it is footed on
 *   [14] wood in it        [15] stone in it   [16..19] its tile (u32)
 *   [20] the water was seen this cycle  [21] the highest anybody saw of it
 * The migration checks those bytes are zero and writes nothing. */
#define SAVE_PAYLOAD_V21_FIXED (SAVE_PAYLOAD_V20_FIXED)

/* SCHEMA 23: THIRST AND THE SEEPS.
 *
 * TWO PLACES, BECAUSE THEY ARE TWO THINGS.
 *
 *   THIRST takes the per-pawn needs record's RESERVED TAIL, bytes [18..19],
 *   which schema 16 laid down as "3 zero" and which every file since has held
 *   as zero. The first three needs stay at k*2 where they have always been --
 *   `need_empty` sits at [6] and a fourth need at k*2 would land on top of it,
 *   which is why this is a tail and not an extension of the array. A pre-23
 *   file therefore reads thirst as ZERO, which would be a colony that dies of
 *   it on the first tick, so this one DOES have a migration: it writes
 *   SIM_NEED_MAX, the way 15 -> 16 gave everyone full needs.
 *
 *   THE SEEPS are appended after the knowledge block, v9's discipline an
 *   eighth time: a u32 count, then WORLD_MAX_SEEPS records of a u32 tile and a
 *   u8 of spoil. The TILES could have been rebuilt from the seed the way
 *   `worldgen_reeds` is for a pre-reeds file -- but they could not be rebuilt
 *   from a WORLD THAT HAS BEEN PLAYED, because `worldgen_seeps` refuses ground
 *   that carries a prop or a mark and a running colony has changed both. The
 *   SPOIL could not be rebuilt at all: how much salt is in a seep is a fact
 *   about what the sea has done, not about the seed. The migration appends a
 *   zeroed block and the loader, seeing a count of zero, lays fresh seeps --
 *   which is the reeds precedent used where it is still sound.
 *
 * NOT HASHED as a block, but the sim reads both: `sim_hash` folds every pawn's
 * thirst with the other needs, and the seeps with the fire, because who can
 * drink is who lives. */
#define SAVE_SEEPS_BYTES       (4u + ((size_t)WORLD_MAX_SEEPS * 5u))
#define SAVE_PAYLOAD_V23_FIXED (SAVE_PAYLOAD_V21_FIXED + SAVE_SEEPS_BYTES)
#define SAVE_PAYLOAD_V23_MAX   (SAVE_PAYLOAD_V20_MAX + SAVE_SEEPS_BYTES)
/* SCHEMA 24: THE MOON. It rides bytes 21..22 of the tide's reserved
 * word, which `tide_store` has always written as zero, so the payload does not
 * grow and 24 falls in with 23 at `payload_cap_for`. Named anyway rather than
 * left implicit: "the size did not change" is a fact about this bump that a
 * successor should be able to read, not infer from an absence. */
#define SAVE_PAYLOAD_V24_MAX   SAVE_PAYLOAD_V23_MAX
/* `[schema 25]` THE ROLES BYTE CHANGED MEANING, NOT SIZE: its bits are
 * SIM_ROLES now, not the mining game's eight names. Same layout as 24. */
#define SAVE_PAYLOAD_V25_MAX   SAVE_PAYLOAD_V23_MAX
/* SCHEMA 26: THE PEOPLE BLOCK, appended after the seeps. Per pawn:
 *   [0..1] roles (u16, a bit per SIM_ROLES entry)  [2] belief  [3] zero,
 *   except pawn 0: talk_said[6] (the fireside's last said bits, colony-wide)
 * Roles outgrew the pawn record's one byte; that byte ([20]) is retired and
 * written zero, and `migrate_25_to_26` moves each schema-25 byte here. */
#define SAVE_PEOPLE_PAWN       4u
#define SAVE_PEOPLE_BYTES      ((size_t)SAVE_COLONY_PAWNS * (size_t)SAVE_PEOPLE_PAWN)
#define SAVE_PAYLOAD_V26_FIXED (SAVE_PAYLOAD_V23_FIXED + SAVE_PEOPLE_BYTES)
#define SAVE_PAYLOAD_V26_MAX   (SAVE_PAYLOAD_V23_MAX + SAVE_PEOPLE_BYTES)
/* SCHEMA 27: PRACTICE, appended after the people. Per pawn:
 *   [0..31] ticks of each role's work (u16 each, SIM_ROLE_MAX of them)
 *   [32] prac_told  [33] home_floor (schema 35), zero before
 * `migrate_26_to_27` appends it zeroed: nobody had practised before. */
#define SAVE_PRACTICE_PAWN     34u
#define SAVE_PRACTICE_BYTES    ((size_t)SAVE_COLONY_PAWNS * (size_t)SAVE_PRACTICE_PAWN)
#define SAVE_PAYLOAD_V27_FIXED (SAVE_PAYLOAD_V26_FIXED + SAVE_PRACTICE_BYTES)
#define SAVE_PAYLOAD_V27_MAX   (SAVE_PAYLOAD_V26_MAX + SAVE_PRACTICE_BYTES)
/* SCHEMA 29: TENURE, appended after practice. Per pawn:
 *   [0..3] joined_tick (u32): when this person joined the colony, 0 = a founder
 * Succession reads it. `migrate_28_to_29` appends it zeroed: every older
 * colonist counts as a founder, and the lowest index breaks the tie. */
#define SAVE_TENURE_PAWN       4u
#define SAVE_TENURE_BYTES      ((size_t)SAVE_COLONY_PAWNS * (size_t)SAVE_TENURE_PAWN)
#define SAVE_PAYLOAD_V29_FIXED (SAVE_PAYLOAD_V27_FIXED + SAVE_TENURE_BYTES)
#define SAVE_PAYLOAD_V29_MAX   (SAVE_PAYLOAD_V27_MAX + SAVE_TENURE_BYTES)
/* SCHEMA 30: THE YEAR, appended after tenure.
 *   [0]    1 = set; 0 = a file from before seasons (the migration's zero)
 *   [1]    year_day0: the world's day of the year at the run's tick 0
 *   [2..3] reserved, zero
 * A 0 in [0] loads as the site's landing day, the start of its mildest
 * season: the only claim an older file supports. */
#define SAVE_SEASON_BYTES      4u
#define SAVE_PAYLOAD_V30_FIXED (SAVE_PAYLOAD_V29_FIXED + SAVE_SEASON_BYTES)
#define SAVE_PAYLOAD_V30_MAX   (SAVE_PAYLOAD_V29_MAX + SAVE_SEASON_BYTES)
/* SCHEMA 31: THE ARRIVAL CLOCK, appended after the year.
 *   [0]    1 = set; 0 = a file from before arrivals (the migration's zero)
 *   [1]    reserved, zero; from schema 36, the later-tide line has been said
 *   [2..3] arr_wait, days into the clock
 *   [4..5] arr_count, arrivals so far
 *   [6..7] reserved, zero
 *   [8..]  one byte per pawn: pawn_t.arrived
 * A 0 in [0] loads as nobody ever having arrived, the clock running since
 * the landing season ended: all an older build could have done. */
#define SAVE_ARRIVAL_HEAD      8u
#define SAVE_ARRIVAL_BYTES     ((size_t)SAVE_ARRIVAL_HEAD + (size_t)SAVE_COLONY_PAWNS)
#define SAVE_PAYLOAD_V31_FIXED (SAVE_PAYLOAD_V30_FIXED + SAVE_ARRIVAL_BYTES)
#define SAVE_PAYLOAD_V31_MAX   (SAVE_PAYLOAD_V30_MAX + SAVE_ARRIVAL_BYTES)
/* SCHEMA 32: WRECKAGE, appended after the arrival clock.
 *   [0]    1 = set; 0 = a file from before wreckage (the migration's zero)
 *   [1]    wreck_pending: the source rolled and not yet landed, 0 none
 *   [2..3] wreck_wait, days into the clock
 *   [4..5] wreck_count, wrecks so far
 *   [6]    fire_ever (schema 33): the colony has lit a fire this run
 *   [7]    talk_short_told (schema 34): this short spell's food line is said
 *   [8..]  SIM_WRECK_MAX pieces of SAVE_WRECK_PIECE bytes:
 *          tile (4), land_tick (4), found_tick (4), mark (2), kind (1),
 *          source << 4 | state (1)
 * A 0 in [0] loads as no wreck ever having come, the clock running since
 * the quiet after landing ended. */
#define SAVE_WRECK_HEAD        8u
#define SAVE_WRECK_PIECE       16u
#define SAVE_WRECK_BYTES       ((size_t)SAVE_WRECK_HEAD + ((size_t)SIM_WRECK_MAX * SAVE_WRECK_PIECE))
#define SAVE_PAYLOAD_V32_FIXED (SAVE_PAYLOAD_V31_FIXED + SAVE_WRECK_BYTES)
#define SAVE_PAYLOAD_V32_MAX   (SAVE_PAYLOAD_V31_MAX + SAVE_WRECK_BYTES)
/* SCHEMA 37: THE STORMS, appended after the wreckage.
 *   [0]      1 = set; 0 = a file from before storms (the migration's zero)
 *   [1]      the storm tide's height, 0 = none coming
 *   [2]      storms lived through
 *   [3]      the storm mark
 *   [4..7]   the storm tide's cycle
 *   [8]      the camp's windbreak, SCREEN_*
 *   [9]      a storm has begun and its morning has not come
 *   [10]     mornings after a storm
 *   [11]     the storm under way put the camp's fire out
 *   [12..13] wood the sea took in it
 *   [14..15] reed the sea took in it
 *   [16..31] reserved, zero */
#define SAVE_STORM_BYTES       ((size_t)32)
#define SAVE_PAYLOAD_V37_FIXED (SAVE_PAYLOAD_V32_FIXED + SAVE_STORM_BYTES)
#define SAVE_PAYLOAD_V37_MAX   (SAVE_PAYLOAD_V32_MAX + SAVE_STORM_BYTES)
/* SCHEMA 38: THE NIGHT'S STORIES, appended after the storms.
 *   [0..1]   the night of the last telling + 1, 0 = none yet (the
 *            migration's zero)
 *   [2..7]   reserved, zero
 *   [8..39]  how many parts each person has told, by pawn index */
#define SAVE_TALE_BYTES        ((size_t)8 + (size_t)SIM_MAX_PAWNS)
#define SAVE_PAYLOAD_V38_FIXED (SAVE_PAYLOAD_V37_FIXED + SAVE_TALE_BYTES)
#define SAVE_PAYLOAD_V38_MAX   (SAVE_PAYLOAD_V37_MAX + SAVE_TALE_BYTES)

#define SAVE_PAYLOAD_V21_MAX   (SAVE_PAYLOAD_V20_MAX)

/* `pawn_n` WHEN THE FILE CANNOT SAY.
 *
 * A schema-8 file has no colony in it -- that is what makes it schema 8 -- so
 * `migrate_8_to_9` has to produce a colony block from a file that never held
 * one. ZERO WOULD BE A LIE: it means "this world has no colony", and loading it
 * would DELETE the colony of every save written before schema 9. Today those files
 * load and the colony keeps running (wrongly, on replaced terrain -- a known
 * defect). Turning a misplaced colony into a deleted one is a worse
 * outcome, and it is not a trade anyone chose.
 *
 * SO THE MIGRATION SAYS "I DO NOT KNOW", and the loader leaves the running sim
 * alone for such files -- which is exactly today's behaviour, no better and no
 * worse. THAT IS THE ABSENCE OF A DECISION, NOT A DECISION.
 *
 * OPEN QUESTION: what SHOULD happen to a pre-v9 save is undecided, and this is
 * the one place the answer lands. The options are: migrate to an empty colony;
 * refuse pre-v9 files with a message; or keep today's behaviour, which is what
 * stands here until it is decided. Synthesising a colony from the world is NOT
 * available -- `sim_init` consumed every `K_PAWN` tile before the file was
 * written, so the spawn points are not in it. */
#define SAVE_PAWN_N_UNKNOWN 0xFFFFu

save_result_t save_write(const world_t *world, const sim_t *sim,
                         const char *path, uint32_t generation);
save_result_t save_read(world_t *world, sim_t *sim,
                        const char *path, uint32_t *generation_out);

/* A migration takes the payload from version v to v+1, in place, and may
 * shrink or grow it within `cap`. */
typedef save_result_t (*migrate_fn)(uint8_t *buf, size_t *len, size_t cap);

/* Runs migrations IN SEQUENCE: v2 -> v3 -> v4, never v2 -> v4 directly.
 * Exposed so it can be tested with a synthetic table -- with one live schema
 * version there is no real chain to exercise, and a chain runner that has
 * never run is scaffolding nobody has tested. */
save_result_t save_migrate_chain(uint32_t from, uint32_t to,
                                 const migrate_fn *table, size_t table_n,
                                 uint8_t *buf, size_t *len, size_t cap);

#endif /* TW_SIM_SAVE_H */
