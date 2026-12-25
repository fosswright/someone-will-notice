/* Round-trip identity, version refusal, and the migration CHAIN.
 *
 * The chain is tested with a synthetic table because there is only one live
 * schema version, so there is no real chain to run. Scaffolding that has never
 * executed is scaffolding nobody has tested, and it gets retrofitted under
 * pressure exactly when real saves are at stake. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "version.h"
#include "overworld.h"
#include "save.h"
#include "site.h"
#include "sim.h"
#include "vis.h"
#include "world.h"
#include "worldgen.h"

/* THE RELEASE-BAND FIELD CHECK, SHARED BY ALL THREE FIXTURE GUARDS.
 *
 * An old file carries no band data, so a correct load leaves the array at
 * `world_init`'s value. Checking the FIELD is what lets each fixture's hash
 * constant move without the move being an act of faith -- "the hash changed"
 * and "the hash changed AND the array is garbage" are otherwise the same
 * observation, and updating a constant until the test passes proves nothing.
 *
 * ONE FUNCTION RATHER THAN THREE COPIES: clang-tidy's complexity check fired on
 * two of the three call sites once the loop was inlined, and three copies of a
 * field assertion drift apart. */

/* BANDS AND HASH IN ONE CALL, and the pairing is the point rather than tidiness.
 * A hash constant may only move when the FIELDS have been shown right
 * independently -- that is what separates a legitimate fold change from 43.1's
 * "move a number to improve an output". Binding them into one function means a
 * successor cannot update the constant and quietly drop the field check, which
 * is the failure this guards against.
 *
 * It also replaces two branches with one at each call site, which is what put
 * `test_fixture_v4` back under the complexity threshold my own addition had
 * pushed it over. */
/* THE FILE'S OWN BANDS AGAINST THE LOADED WORLD'S DERIVED ONES.
 *
 * THIS IS WHAT MAKES THE HASH CONSTANTS BELOW EVIDENCE RATHER THAN
 * TRANSCRIPTION. A moved hash was once proved by loading each fixture twice
 * with the same new code, once with the new field folded in and once with it
 * out, reproducing every old value exactly. HERE THE OLD QUANTITY IS
 * DERIVABLE FROM THE NEW ONE, so the check is per-TILE rather than per-hash:
 *
 *     migrate_10_to_11 writes  height = band * rise
 *     world_band derives       height / rise
 *
 * INTEGER DIVISION, EXACT ROUND TRIP, NO TOLERANCE. One tile that disagrees is
 * a migration defect, not a rounding artefact.
 *
 * AND IT CATCHES WHAT A HASH COMPARISON CANNOT. A migration wrong for a FEW
 * tiles moves the hash; so does one wrong for ALL of them. The hash says
 * "moved". This says WHICH tiles and BY HOW MUCH.
 *
 * IT READS THE FILE'S BYTES, NOT A ROUND TRIP. A fixture is history only
 * once something INDEPENDENT has validated it, and round-tripping does not
 * count -- an earlier golden fixture recorded a defect as correct behaviour.
 * The band slot sits at `WORLD_CELLS * 3` in every schema this project
 * still loads; `SAVE_MIN_SCHEMA` refuses everything older than the band. */

static int fails;
static int steps[8];
static int n_steps;

static void check(int cond, const char *what);
static save_result_t step_a(uint8_t *buf, size_t *len, size_t cap);
static save_result_t step_b(uint8_t *buf, size_t *len, size_t cap);
static save_result_t step_fail(uint8_t *buf, size_t *len, size_t cap);
static int test_refusals(void);
static int test_double_migration(void);
static int rewrite_with(const char *path, const save_header_t *head,
                        const uint8_t *payload, size_t n);

static void check(int cond, const char *what)
{
    if (cond == 0) {
        (void)printf("    FAIL: %s\n", what);
        fails++;
    }
}

/* The synthetic steps MUTATE the buffer rather than only recording that they
 * ran. A chain test where the steps are inert cannot tell "ran in order" from
 * "ran at all", and ordering is the property that matters -- a corrupting step
 * compounds through every later migration. */
static save_result_t step_a(uint8_t *buf, size_t *len, size_t cap)
{
    (void)cap;
    steps[n_steps] = 1; n_steps++;
    buf[0] = (uint8_t)(buf[0] + 1u);
    *len = 1u;
    return SAVE_OK;
}

static save_result_t step_b(uint8_t *buf, size_t *len, size_t cap)
{
    (void)cap;
    steps[n_steps] = 2; n_steps++;
    buf[1] = (uint8_t)(buf[0] * 10u);   /* depends on step_a having run first */
    *len = 2u;
    return SAVE_OK;
}

/* Writes before failing, which is the realistic case: a migration that dies
 * halfway has already touched the buffer. */
static save_result_t step_fail(uint8_t *buf, size_t *len, size_t cap)
{
    (void)cap;
    buf[0] = 0xFFu;
    *len = 1u;          /* a migration that dies halfway has already written */
    return SAVE_ERR_MIGRATE;
}


/* THE THREE PRE-SCHEMA-4 FIXTURES ARE NOW REFUSAL FIXTURES.
 *
 * They were migration inputs and are not any more: 3 -> 4 is refused, which
 * makes every earlier step unreachable as a LOAD path. Rather than delete
 * them, they now assert the refusal -- so they keep earning their place
 * instead of becoming dead weight, and a build that quietly started
 * loading old saves again would fail here.
 *
 * THE ERROR IS PART OF THE ASSERTION. SAVE_ERR_TOO_OLD says "recognised and
 * declined"; SAVE_ERR_VERSION would say "unrecognised" about files this build
 * understands perfectly well, and a message that misstates why it fired
 * teaches the reader the wrong rule.
 *
 * WHAT IS DELIBERATELY NOT HERE: a schema-4 golden fixture. One made today
 * would sit on a uniformly band-0, all-seen world and could not detect a
 * band-array defect, which is most of what it would exist for. Owed once the
 * generator produces a real schema-4 world. */
/* THE SCHEMA-4 GOLDEN FIXTURE.
 *
 * DELIBERATELY DEFERRED UNTIL THE GENERATOR EXISTED. One made at the bump
 * would have sat on a uniformly band-0, all-seen world and could have
 * round-tripped perfectly while a band-array defect sat underneath it -- which
 * is most of what a fixture is for. The generator exists now, so the fixture
 * carries a real band distribution.
 *
 * THE RECIPE, so it is reproducible by anything that can run worldgen:
 *   world_init(seed 1234); worldgen_build;
 *   the first 80 K_VEIN tiles in index order -> DESIG_MINE;
 *   the first 40 K_FLOOR tiles in index order -> ore 1..40;
 *   generation 4.
 * Same shape as the v2 and v3 fixtures, plus the band the generator produces.
 *
 * THE HASH WAS DERIVED INDEPENDENTLY, NOT TAKEN FROM THE CODE. A scratch
 * parser that links neither save.c nor world.c read the file at byte offsets
 * -- header 48 bytes, then five WORLD_CELLS regions -- and folded seed, kind,
 * desig, ore, band and seen with its own FNV. It agreed. Round-tripping does
 * not count: an earlier fixture recorded a defect as correct behaviour on
 * exactly that mistake. */
/* THE SCHEMA-6 FALLEN-WORLD GOLDEN FIXTURE.
 *
 * A fixture where fall is zero at both ends cannot distinguish "persisted"
 * from "was zero anyway", and one captured between sweeps saves an empty
 * candidate slice that exercises nothing -- so this one is FALLEN and
 * MID-SWEEP, captured BY ASSERTION at generation (sweeping != 0,
 * candidate_n > 0, fall == 1), never by computed tick. A fallen world with
 * a sweep in flight exists at all only because the tide outlives the
 * colony.
 *
 * THE RECIPE, reproducible by anything that can run the sim:
 *   arena_reset; world_init(seed 1234); worldgen_build; conn_rebuild;
 *   sim_init; every tile set wet; one sim_tick (the roster of 7 drowns,
 *   the fall sets); tick until sweeping && candidate_n > 0; save_write,
 *   generation 6.
 *
 * THE HASH WAS DERIVED INDEPENDENTLY, NOT TAKEN FROM THE CODE: a scratch
 * parser linking neither save.c nor world.c read the file at byte offsets,
 * verified the header checksum with its own FNV, and recomputed the world
 * fold from the documented order (seed, five arrays, the 8-byte scalar
 * fold with fall at byte 3, seen last -- NOTE the fold order differs from
 * the disk order, so agreement is two arrangements of the same bytes, not
 * one code path twice). It printed 13DAD557; so does world_hash. */
/* THE INERT-SCALING HALF OF `vis.h`'s OWN FALSIFIER, CHECKED.
 *
 * It names two ways the constant can be wrong and only one of them is loud: too
 * SMALL and the map opens from anywhere, which a viewing would catch; too LARGE
 * and the division floors to zero everywhere, the scaling is inert, and
 * `fog_radius_for_height` is `FOG_PRESENCE_RADIUS` with extra arithmetic --
 * WHICH LOOKS IMPLEMENTED AND DISCRIMINATES NOTHING. Nothing else in the tree
 * could tell that state from a working one.
 *
 * The v4 fixture is where it is cheapest to ask: its spawn tiles are the high
 * ground, so if the scaling is live anywhere it is live there.
 *
 * LIFTED OUT RATHER THAN INLINED, and the reason is on the record two functions
 * up: adding it inline put `test_fixture_v4` at cognitive complexity 29 against
 * a threshold of 25, which is the SECOND time an addition of mine has pushed
 * that function over and the second time the checker was right. */

static int rewrite_with(const char *path, const save_header_t *head,
                        const uint8_t *payload, size_t n)
{
    FILE *fh = fopen(path, "wb");
    int   ok;

    if (fh == NULL) { return 1; }
    ok = (fwrite(head, sizeof *head, 1u, fh) == 1u) &&
         (fwrite(payload, n, 1u, fh) == 1u);
    (void)fclose(fh);
    return (ok != 0) ? 0 : 1;
}

/* Built from a FRESHLY WRITTEN save rather than from the v1 fixture: the
 * fixture is schema 1 with a 40-byte header, and reading it as the current
 * struct would shift every field. Tampering with a current-schema file is what
 * this test is actually about. */
/* THE v3 FIXTURE -- the CURRENT schema, captured while its writer exists.
 *
 * Schema 2 was never fixtured, and the rule was unsatisfied invisibly because
 * 2 was current and nothing migrated to it. That is the mistake this exists
 * not to repeat: a fixture is captured while its writer is live, not once the
 * schema becomes historical and the writer is already gone.
 *
 * It carries NON-TRIVIAL ORE -- the first 40 K_FLOOR tiles hold 1..40 -- so it
 * distinguishes "the ore array round-tripped" from "the ore array was never
 * read", which an all-zero fixture could not. */
/* THE 10 -> 11 STEP, RUN TWICE, AND WHAT SAVES US IS THAT IT
 * APPENDS.
 *
 * THIS IS REQUIRED BECAUSE OF THE MIGRATION WE DID NOT BUILD. A same-size
 * rescale -- multiply every band byte by `rise` in place -- carries NO WITNESS:
 * run it twice and every value is scaled twice, the payload is exactly the
 * shape it should be, length checks pass, and the only evidence is the schema
 * integer in the header. That is invisible and destructive, and it is why
 * the height field was APPENDED instead.
 *
 * A test that only ever runs a step once cannot distinguish a correct step from
 * one that happens not to have been repeated yet, and this is the first chain
 * step where that distinction has teeth.
 *
 * SO IT IS EXERCISED RATHER THAN REASONED ABOUT: the step runs, then runs
 * again on its own output, and the result must be REFUSED. The witness is the
 * LENGTH -- 18,432 bytes appended twice is a payload no reader will accept --
 * which is precisely the property a constant-length rescale would not have. */
static int test_double_migration(void)
{
    static world_t src;
    static uint8_t payload[SAVE_PAYLOAD_V20_MAX];
    save_header_t  head;
    FILE          *fh;
    size_t         len;
    size_t         once;

    arena_reset();
    if (!world_init(&src, 1234u)) { return 1; }
    worldgen_build(&src);
    if (save_write(&src, NULL, "build/test_dbl.bin", 5u) != SAVE_OK) { return 1; }
    fh = fopen("build/test_dbl.bin", "rb");
    if (fh == NULL) { return 1; }
    if (fread(&head, sizeof head, 1u, fh) != 1u) { (void)fclose(fh); return 1; }
    len = (size_t)head.payload_bytes;
    if (fread(payload, len, 1u, fh) != 1u) { (void)fclose(fh); return 1; }
    (void)fclose(fh);

    /* THE DOUBLE RUN GOES THROUGH THE PUBLIC PATH, NOT A PRIVATE TABLE.
     * `MIGRATIONS` is static in save.c and exposing it to run a step twice
     * would be testing an arrangement no caller has. Instead the file's HEADER
     * IS MADE TO LIE: it is v11 on disk and claims to be v10, so `save_read`
     * runs 10 -> 11 on a payload that has already been through it. That is the
     * real shape of "ran twice" -- a version number that is wrong -- and it is
     * the only evidence a constant-length rescale would have had. */
    once = len;
    head.save_schema = 10u;
    if (rewrite_with("build/test_dbl2.bin", &head, payload, once) != 0) {
        return 1;
    }
    {
        save_result_t r = save_read(&src, NULL, "build/test_dbl2.bin", NULL);

        if (r == SAVE_OK) {
            (void)printf("    FAIL: a v11 payload relabelled as v10 was "
                         "ACCEPTED -- the 10->11 step ran twice and nothing "
                         "noticed\n");
            return 1;
        }
        (void)printf("      a v11 payload relabelled v10 is refused (%s) -- "
                     "the append leaves a witness the length carries\n",
                     save_strerror(r));
    }
    return 0;
}

static int test_refusals(void)
{
    /* THE LENGTH COMES FROM THE FILE, NOT FROM A CONSTANT, and that is the
     * third fix to this line.
     *
     * It was `WORLD_CELLS * 2`, then `* 3`, and each time it went stale the
     * test wrote a TRUNCATED file -- save_read returned SAVE_ERR_SHORT on the
     * length check and the flipped byte was never reached, so the damage test
     * reported a checksum failure it had not exercised. 2->3, then AGAIN at
     * 3->4 because the fix was to the number rather than to the duplicate.
     * save.h exporting SAVE_PAYLOAD_BYTES was the second fix.
     *
     * IT WENT STALE A THIRD TIME AT 4->5, and the exported constant is why:
     * it names A schema's size, and schema 5's payload is VARIABLE. There is
     * no constant that can be right, so the duplicate is removed rather than
     * repointed -- `head.payload_bytes` is what the writer recorded, and a
     * test that reads it cannot disagree with the file it is corrupting. */
    /* SIZED FOR THE CURRENT SCHEMA, NOT V7. This buffer holds a
     * save this function has just WRITTEN, so it must fit the newest payload --
     * it was V7-sized while the writer emitted v10, and survived only because
     * v8, v9 and v10's appends fit inside V7_MAX's candidate-queue slack. The
     * height field is 18,432 bytes and does not. */
    static uint8_t payload[SAVE_PAYLOAD_V20_MAX];
    size_t         payload_len;
    world_t        target;
    world_t        src;
    save_header_t  head;
    FILE          *fh;

    /* RESET FIRST, AS EVERY OTHER TEST IN THIS FILE DOES. This one did not,
     * and ran on whatever the preceding tests had left allocated -- which
     * worked only while `world_t` stayed small enough. Adding one array made
     * the second `world_init` here fail at 516096 of 524288 bytes.
     *
     * IT WAS AT ~95% BEFORE THAT ARRAY EXISTED, so the margin was already gone
     * and nothing said so: the failure surfaced as "refusal checks" failing,
     * naming neither the arena nor the cause. */
    arena_reset();
    if (!world_init(&target, 1u)) { return 1; }
    if (!world_init(&src, 99u))   { return 1; }
    worldgen_build(&src);
    if (save_write(&src, NULL, "build/test_v2.bin", 5u) != SAVE_OK) { return 1; }

    fh = fopen("build/test_v2.bin", "rb");
    if (fh == NULL) { return 1; }
    if (fread(&head, sizeof head, 1u, fh) != 1u) { (void)fclose(fh); return 1; }
    payload_len = (size_t)head.payload_bytes;
    if (payload_len > sizeof payload)                 { (void)fclose(fh); return 1; }
    if (fread(payload, payload_len, 1u, fh) != 1u)    { (void)fclose(fh); return 1; }
    (void)fclose(fh);

    /* Written by a future build. Refused, not read best-effort. */
    head.save_schema = TW_SAVE_SCHEMA + 1u;
    if (rewrite_with("build/test_future.bin", &head, payload, payload_len) != 0) {
        return 1;
    }
    if (save_read(&target, NULL, "build/test_future.bin", NULL) != SAVE_ERR_VERSION) {
        (void)printf("    FAIL: a newer schema was not refused\n");
        return 1;
    }

    /* One flipped byte. Caught, not parsed. */
    head.save_schema = TW_SAVE_SCHEMA;
    payload[500] = (uint8_t)(payload[500] ^ 0xFFu);
    if (rewrite_with("build/test_damaged.bin", &head, payload, payload_len) != 0) {
        return 1;
    }
    if (save_read(&target, NULL, "build/test_damaged.bin", NULL) != SAVE_ERR_CHECKSUM) {
        (void)printf("    FAIL: a flipped byte was not caught\n");
        return 1;
    }
    return 0;
}


/* Read a whole file. Returns bytes read, 0 on any failure -- the callers treat
 * 0 as a failed check rather than as an empty file, which is the only sense it
 * can have here. */
static size_t slurp(const char *path, uint8_t *out, size_t cap)
{
    FILE  *f = fopen(path, "rb");
    size_t n;

    if (f == NULL) { return 0u; }
    n = fread(out, 1u, cap, f);
    (void)fclose(f);
    return n;
}

/* RECALL PERSISTS, BOTH POLARITIES, AND ONE ASSERTION READS THE FILE.
 *
 * A SINGLE-POLARITY TEST CANNOT DISTINGUISH A WORKING FIELD FROM AN UNTOUCHED
 * ONE. "Ring, save, load, still recalled" passes if recall initialises ON, or
 * if the loader never writes it and the in-memory value simply survives -- the
 * world_reveal_spawns shape, an additive operation
 * inert against a saturated prior state. So OFF is the control, not the
 * trivial half.
 *
 * AND A SAVE-THEN-LOAD IS A ROUND TRIP, which does not count:
 * it would pass if writer and reader agreed on the WRONG byte, or if
 * the value never reached disk and survived in memory. THE FILE ITSELF IS THE
 * INDEPENDENT INSTRUMENT -- two saves differing only in recall must produce
 * DIFFERENT BYTES ON DISK. If recall never reaches the payload they are
 * identical, checksum included, and that is the failure this catches and the
 * round trip cannot. */
/* THE RELEASE BANDS SURVIVE A SAVE (schema 8).
 *
 * WHY THIS EXISTS SEPARATELY FROM THE FIXTURE GUARDS. `fixture_intact()` asserts
 * the bands are UNSET after an old file loads -- and that assertion PASSES
 * WHETHER OR NOT `migrate_7_to_8` RAN, because `world_init` also writes UNSET.
 * It fills in the same answer either way, and it was the only
 * band coverage the schema bump had until this test.
 *
 * SO THIS ONE WRITES VALUES THAT CANNOT ARRIVE BY ACCIDENT: a distinct band per
 * pawn plus both sentinels, memory deliberately corrupted between write and
 * read, and every byte compared back. Nothing but a real round trip produces
 * that array.
 *
 * ABSENT IF NEVER REACHED: the deliberate corruption. If the bands were not
 * being read from the file, the corrupted values would survive the load and the
 * comparison fails on the first byte. */
static int test_bands_persist(void);

static int test_bands_persist(void)
{
    static world_t fix;
    uint8_t  want[WORLD_MAX_PAWNS];
    uint32_t gen = 1u;
    int      i;

    arena_reset();
    if (!world_init(&fix, 1234u)) { return 1; }
    worldgen_build(&fix);

    for (i = 0; i < WORLD_MAX_PAWNS; ++i) {
        /* A DISTINCT VALUE PER SLOT so a shifted or truncated copy is caught,
         * not just a zeroed one -- plus both sentinels, which are the values a
         * naive `& 0x0F` or a signed-char read would mangle. */
        if (i == 3)      { want[i] = (uint8_t)RECALL_BAND_NONE; }
        else if (i == 9) { want[i] = (uint8_t)RECALL_BAND_UNSET; }
        else             { want[i] = (uint8_t)(i % 16); }
        fix.recall_band[i] = want[i];
    }
    fix.recall = 1u;

    if (save_write(&fix, NULL, "build/tw_bands.bin", gen) != SAVE_OK) { return 1; }

    /* CORRUPTED ON PURPOSE. Without this the test passes on a loader that
     * never touches the array. */
    (void)memset(fix.recall_band, 0x5A, sizeof fix.recall_band);

    if (save_read(&fix, NULL, "build/tw_bands.bin", &gen) != SAVE_OK) { return 1; }

    for (i = 0; i < WORLD_MAX_PAWNS; ++i) {
        if (fix.recall_band[i] != want[i]) {
            (void)printf("    FAIL: recall_band[%d] came back %u, wrote %u\n",
                         i, (unsigned)fix.recall_band[i], (unsigned)want[i]);
            return 1;
        }
    }
    if (fix.recall != 1u) {
        (void)printf("    FAIL: the bell did not survive beside the bands\n");
        return 1;
    }
    (void)printf("    schema 8: 32 release bands round-trip, both sentinels "
                 "intact, memory corrupted between write and read\n");
    return 0;
}

/* SCHEMA 17: THE CHANNEL MARKS SURVIVE A LOAD.
 *
 * `chan` went unsaved for as long as nothing read it at runtime. The renderer
 * draws the sediment levees off it now, so a loaded colony without the marks
 * draws a map with no banks -- a half-restore that looks like a terrain bug.
 * The marks cannot be rebuilt from the loaded terrain: the carve wrote them
 * against a pre-incision height field generation threw away, which is the
 * whole reason the band exists.
 *
 * CORRUPTED BETWEEN WRITE AND READ, like the bands above: without that the
 * test passes on a loader that never touches the array. */
static int test_chan_persist(void);

static int test_chan_persist(void)
{
    static world_t  fix;
    static uint8_t  want[WORLD_CELLS];
    uint32_t gen = 1u;
    int      marks = 0;
    int      i;

    arena_reset();
    if (!world_init(&fix, 1234u)) { return 1; }
    worldgen_build(&fix);
    (void)memcpy(want, fix.chan, sizeof want);
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (want[i] != 0u) { marks++; }
    }
    if (marks == 0) {
        (void)printf("    FAIL: PRECONDITION -- seed 1234 carved no channels, "
                     "so this proves nothing\n");
        return 1;
    }
    if (save_write(&fix, NULL, "build/tw_chan.bin", gen) != SAVE_OK) { return 1; }
    (void)memset(fix.chan, 0x5A, (size_t)WORLD_CELLS);
    if (save_read(&fix, NULL, "build/tw_chan.bin", &gen) != SAVE_OK) { return 1; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (fix.chan[i] != want[i]) {
            (void)printf("    FAIL: chan[%d] came back %u, wrote %u\n",
                         i, (unsigned)fix.chan[i], (unsigned)want[i]);
            return 1;
        }
    }
    (void)printf("    schema 17: %d channel marks round-trip, memory "
                 "corrupted between write and read\n", marks);
    return 0;
}

/* THE FORMAT'S CHECKSUM, IMPLEMENTED HERE ON PURPOSE.
 *
 * `save.c`'s `fnv` is static and this is the one place a test needs to produce
 * a VALID file it did not write -- the schema-17 payload the migration test
 * feeds back in. Exporting save.c's would make the test share whatever that
 * function does; an independent implementation of a documented algorithm is
 * the instrument, not a duplicate constant. If the two ever disagree the
 * migration test fails on the checksum, which is the right failure. */
static uint32_t fnv1a(const uint8_t *p, size_t n)
{
    uint32_t h = 2166136261u;
    size_t   i;

    for (i = 0u; i < n; ++i) {
        h ^= (uint32_t)p[i];
        h *= 16777619u;
    }
    return h;
}

/* SCHEMA 18 -- THE SITE AND THE SEA SURVIVE A SAVE, A SCHEMA-17 FILE GETS
 * THE CURRENT SITE, AND AN IMPOSSIBLE SITE IS REFUSED.
 *
 * WHY IT IS THREE THINGS AND NOT ONE. The failure being guarded is that a save
 * "reloads at the loading session's scale" -- it is INVISIBLE, because
 * the loading build's site is a perfectly good site and the world it produces
 * looks fine. So a round trip alone would pass on a loader that ignored the
 * block entirely and kept `world_init`'s default. The site written here is
 * therefore NOT the default, the file is
 * compared BYTE FOR BYTE against one that differs only in the site, and the
 * migration is exercised on a real truncated file rather than reasoned about.
 * That is `test_recall_persist`'s discipline applied to a 48-byte block. */
static int test_site_persist(void);

static int test_site_persist(void)
{
    static world_t fix;
    static uint8_t a[SAVE_PAYLOAD_V20_MAX + 4096u];
    static uint8_t b[SAVE_PAYLOAD_V20_MAX + 4096u];
    save_header_t  head;
    site_t         want;
    region_t       sea;
    size_t         na;
    size_t         nb;
    uint32_t       gen = 1u;
    int            rc  = 0;

    arena_reset();
    if (!world_init(&fix, 1234u)) { return 1; }
    worldgen_build(&fix);

    /* A SITE THAT IS NOT THE DEFAULT, in every field the tide reads: a
     * macro-tidal mixed coast with more relief and marks a band lower. A
     * loader that ignored the block would hand back 16 m, 7 m, semidiurnal. */
    site_default(&want);
    region_default(&sea);
    sea.tide_range_m  = 5u;
    sea.tide_type     = (uint8_t)SITE_TIDE_MIXED;
    /* A SEA NO LONGER CHOOSES ITS SPRING PERIOD -- the world's moon
     * does, seen through the sea's cycle -- so the field is asserted at the
     * DERIVED value rather than at one the test picked. */
    sea.origin        = (uint8_t)REGION_ORIGIN_GLACIAL;
    site_from_region(&sea, &want);
    want.relief_m        = 40u;
    want.neap_floor_band = 2u;
    want.neap_high_band  = 5u;
    want.fresh_sources   = 4u;
    want.index           = 7u;
    want.seed            = 0xABCD1234u;
    if (world_set_site(&fix, &want, &sea) != SITE_OK) {
        (void)printf("    FAIL: the test's own site fails the predicate\n");
        return 1;
    }
    if (save_write(&fix, NULL, "build/tw_site.bin", gen) != SAVE_OK) { return 1; }

    /* Corrupted in memory between write and read, so a loader that never
     * writes the field cannot pass by leaving it alone. */
    site_default(&fix.site);
    region_default(&fix.region);
    if (save_read(&fix, NULL, "build/tw_site.bin", &gen) != SAVE_OK) { return 1; }
    if ((fix.site.relief_m != 40u) || (fix.site.tide_range_m != 5u) ||
        (fix.site.cycle_ticks != want.cycle_ticks) ||
        (fix.site.tide_type != (uint8_t)SITE_TIDE_MIXED) ||
        (fix.site.spring_period != site_spring_period(&want)) ||
        (fix.site.neap_floor_band != 2u) || (fix.site.neap_high_band != 5u) ||
        (fix.site.tide_bands != want.tide_bands) ||
        (fix.site.fresh_sources != 4u) || (fix.site.index != 7u) ||
        (fix.site.seed != 0xABCD1234u) ||
        (fix.site.substrate_mix != want.substrate_mix)) {
        (void)printf("    FAIL: the site did not survive save/load -- the "
                     "world reloaded at the LOADING session's scale\n");
        rc = 1;
    }
    if ((fix.region.tide_range_m != 5u) ||
        (fix.region.origin != (uint8_t)REGION_ORIGIN_GLACIAL) ||
        (fix.region.spring_period != site_spring_period(&want))) {
        (void)printf("    FAIL: the region did not survive save/load\n");
        rc = 1;
    }

    /* THE FILE-SIDE ASSERTION. Two saves of ONE world differing only in the
     * site must differ on disk; identical files would mean the block never
     * left memory and the round trip above passed on the in-memory value. */
    na = slurp("build/tw_site.bin", a, sizeof a);
    site_default(&fix.site);
    region_default(&fix.region);
    if (save_write(&fix, NULL, "build/tw_site2.bin", gen) != SAVE_OK) { return 1; }
    nb = slurp("build/tw_site2.bin", b, sizeof b);
    if ((na == 0u) || (na != nb)) {
        (void)printf("    FAIL: the two saves are not the same size (%lu vs %lu)\n",
                     (unsigned long)na, (unsigned long)nb);
        return 1;
    }
    if (memcmp(a, b, na) == 0) {
        (void)printf("    FAIL: saves with two DIFFERENT sites are BYTE-IDENTICAL "
                     "-- the record never reached disk\n");
        rc = 1;
    }

    /* THE 17 -> 18 MIGRATION, ON A REAL FILE. The last 48 bytes come off and
     * the header is made to say 17, which is exactly what a file written
     * before this schema is. What comes back must be today's values -- what
     * such a file IMPLIES, because the build that wrote it had no other site
     * to be. */
    (void)memcpy(&head, a, sizeof head);
    head.save_schema   = 17u;
    head.payload_bytes = (uint32_t)(na - sizeof head - SAVE_SITE_BYTES
                                    - SAVE_OVERWORLD_BYTES - SAVE_KNOW_BYTES
                                    - SAVE_SEEPS_BYTES - SAVE_PEOPLE_BYTES
                                    - SAVE_PRACTICE_BYTES - SAVE_TENURE_BYTES - SAVE_SEASON_BYTES - SAVE_ARRIVAL_BYTES - SAVE_WRECK_BYTES - SAVE_STORM_BYTES - SAVE_TALE_BYTES);
    head.checksum      = fnv1a(&a[sizeof head], (size_t)head.payload_bytes);
    if (rewrite_with("build/tw_site17.bin", &head, &a[sizeof head],
                     (size_t)head.payload_bytes) != 0) {
        return 1;
    }
    fix.site.relief_m = 40u;   /* deliberately WRONG in memory */
    if (save_read(&fix, NULL, "build/tw_site17.bin", &gen) != SAVE_OK) {
        (void)printf("    FAIL: a schema-17 file did not migrate\n");
        return 1;
    }
    {
        site_t def;

        site_default(&def);
        if ((fix.site.relief_m != def.relief_m) ||
            (fix.site.tide_range_m != def.tide_range_m) ||
            (fix.site.neap_floor_band != def.neap_floor_band) ||
            (fix.site.tide_type != def.tide_type)) {
            (void)printf("    FAIL: a migrated schema-17 file did not get "
                         "today's site\n");
            rc = 1;
        }
        /* BUT NOT TODAY'S TIDE: its phase and cycle count are ticks of 6,000. */
        if ((fix.site.cycle_ticks != 6000u) || (fix.region.cycle_ticks != 6000u)) {
            (void)printf("    FAIL: a migrated schema-17 file did not keep its "
                         "6,000-tick tide\n");
            rc = 1;
        }
    }

    /* AND AN IMPOSSIBLE SITE IS REFUSED. The relief field is edited
     * in the payload to sit UNDER the tidal range -- a site the water covers
     * entirely -- and the checksum is recomputed so the file is otherwise
     * perfect. It must be refused AS a bad site, and the running world must be
     * untouched: nothing is written until the record passes. */
    {
        /* The site block is no longer the last one: the archipelago (schema
         * 19) sits behind it, so the offset takes one more subtraction --
         * which is the cost `save.h` names for appending. */
        /* Five blocks behind it now: the archipelago (19), who knows what
         * (20), the seeps (23), the people (26) and practice (27). One more
         * subtraction each, which is the cost save.h names for appending. */
        size_t at = sizeof head
                    + (size_t)(na - sizeof head - SAVE_SITE_BYTES
                               - SAVE_OVERWORLD_BYTES - SAVE_KNOW_BYTES
                               - SAVE_SEEPS_BYTES - SAVE_PEOPLE_BYTES
                               - SAVE_PRACTICE_BYTES - SAVE_TENURE_BYTES - SAVE_SEASON_BYTES - SAVE_ARRIVAL_BYTES - SAVE_WRECK_BYTES - SAVE_STORM_BYTES - SAVE_TALE_BYTES) + 16u;

        (void)memcpy(&head, a, sizeof head);
        a[at]     = 3u;   /* relief_m = 3, under the site's 5 m range */
        a[at + 1] = 0u;
        head.checksum = fnv1a(&a[sizeof head], (size_t)head.payload_bytes);
        if (rewrite_with("build/tw_site_bad.bin", &head, &a[sizeof head],
                         (size_t)head.payload_bytes) != 0) {
            return 1;
        }
        fix.site.relief_m = 16u;
        if (save_read(&fix, NULL, "build/tw_site_bad.bin", &gen) != SAVE_ERR_SITE) {
            (void)printf("    FAIL: a save whose relief is under its own tidal "
                         "range was accepted -- the site is under water\n");
            rc = 1;
        }
        if (fix.site.relief_m != 16u) {
            (void)printf("    FAIL: a refused save wrote to the world anyway\n");
            rc = 1;
        }
    }
    if (rc == 0) {
        (void)printf("    schema 18: site and region round-trip and differ on "
                     "disk; a v17 file migrates to today's; an underwater site "
                     "is refused\n");
    }
    return rc;
}

/* SCHEMA 19 -- THE WORLD SURVIVES THE SAVE, AND A SCHEMA-18 FILE GETS THE ONE
 * ISLAND IT ACTUALLY HAD.
 *
 * THE SAME THREE-PART SHAPE `test_site_persist` USES, and for the same reason:
 * a round trip alone passes on a loader that ignored the block and kept
 * whatever `world_init` left, which is a perfectly good one-island world. So
 * the world written here is a GENERATED one with dozens of islands, the record
 * is wiped in memory between write and read, and the migration is exercised on
 * a real truncated file.
 *
 * AND THE MIGRATION'S OWN CLAIM IS CHECKED, not just its success: a v18 file
 * must come back with ONE island carrying THAT FILE'S site, not with today's
 * default stamped over it. A step that invented a fresh default would look
 * identical at every other assertion here. */
static int test_world_persist(void);

static int test_world_persist(void)
{
    static world_t     fix;
    static overworld_t want;
    static uint8_t     a[SAVE_PAYLOAD_V38_MAX + 4096u];
    save_header_t      head;
    size_t             na;
    uint32_t           gen = 1u;
    int                rc  = 0;

    arena_reset();
    if (!world_init(&fix, 1234u)) { return 1; }
    worldgen_build(&fix);
    overworld_generate(&want, 4242u);
    fix.over = want;
    if (save_write(&fix, NULL, "build/tw_world.bin", gen) != SAVE_OK) { return 1; }

    overworld_default(&fix.over);   /* corrupted between write and read */
    if (save_read(&fix, NULL, "build/tw_world.bin", &gen) != SAVE_OK) { return 1; }
    if (overworld_hash(&fix.over) != overworld_hash(&want)) {
        (void)printf("    FAIL: the archipelago did not survive save/load\n");
        rc = 1;
    }
    if ((fix.over.site_n != want.site_n) || (fix.over.home != want.home) ||
        (fix.over.region_n != want.region_n)) {
        (void)printf("    FAIL: the world came back a different size\n");
        rc = 1;
    }

    /* THE 18 -> 19 MIGRATION, ON A REAL FILE. The archipelago block comes off
     * and the header is made to say 18, which is exactly what a file written
     * before this schema is. */
    na = slurp("build/tw_world.bin", a, sizeof a);
    if (na == 0u) { return 1; }
    (void)memcpy(&head, a, sizeof head);
    head.save_schema   = 18u;
    head.payload_bytes = (uint32_t)(na - sizeof head - SAVE_OVERWORLD_BYTES
                                    - SAVE_KNOW_BYTES - SAVE_SEEPS_BYTES
                                    - SAVE_PEOPLE_BYTES - SAVE_PRACTICE_BYTES - SAVE_TENURE_BYTES - SAVE_SEASON_BYTES - SAVE_ARRIVAL_BYTES - SAVE_WRECK_BYTES - SAVE_STORM_BYTES - SAVE_TALE_BYTES);
    head.checksum      = fnv1a(&a[sizeof head], (size_t)head.payload_bytes);
    if (rewrite_with("build/tw_world18.bin", &head, &a[sizeof head],
                     (size_t)head.payload_bytes) != 0) {
        return 1;
    }
    if (save_read(&fix, NULL, "build/tw_world18.bin", &gen) != SAVE_OK) {
        (void)printf("    FAIL: a schema-18 file did not migrate\n");
        return 1;
    }
    if ((fix.over.site_n != 1u) || (fix.over.region_n != 1u) ||
        (fix.over.home != 0u)) {
        (void)printf("    FAIL: a migrated schema-18 file did not get the one "
                     "island it actually had\n");
        rc = 1;
    }
    /* AND THAT ONE ISLAND IS THE FILE'S OWN SITE. The file above was written
     * with `world_init`'s site, so this compares against that rather than
     * against nothing -- the distinction between preserving what a file
     * implies and inventing what it lacks. */
    {
        site_t def;

        site_default(&def);
        if ((fix.over.site[0].relief_m != def.relief_m) ||
            (fix.over.site[0].tide_range_m != def.tide_range_m) ||
            (fix.over.site[0].tide_type != def.tide_type)) {
            (void)printf("    FAIL: the migrated world's island is not the "
                         "site the file carried\n");
            rc = 1;
        }
    }
    if (rc == 0) {
        (void)printf("    schema 19: %u islands in %u seas round-trip; a v18 "
                     "file migrates to the one island it had\n",
                     (unsigned)want.site_n, (unsigned)want.region_n);
    }
    return rc;
}

static int test_recall_persist(void)
{
    static world_t fix;
    static uint8_t a[SAVE_PAYLOAD_V20_MAX + 4096u];
    static uint8_t b[SAVE_PAYLOAD_V20_MAX + 4096u];
    size_t na;
    size_t nb;
    uint32_t gen = 1u;
    int rc = 0;

    arena_reset();
    if (!world_init(&fix, 1234u)) { return 1; }
    worldgen_build(&fix);

    /* OFF -> file -> load -> OFF. The control. */
    fix.recall = 0u;
    if (save_write(&fix, NULL, "/tmp/tw_c4_off.bin", gen) != SAVE_OK) { return 1; }
    fix.recall = 1u;                     /* deliberately WRONG in memory */
    if (save_read(&fix, NULL, "/tmp/tw_c4_off.bin", &gen) != SAVE_OK) { return 1; }
    if (fix.recall != 0u) {
        (void)printf("    FAIL: recall OFF did not survive save/load "
                     "(got %u)\n", (unsigned)fix.recall);
        rc = 1;
    }

    /* ON -> file -> load -> ON. */
    fix.recall = 1u;
    if (save_write(&fix, NULL, "/tmp/tw_c4_on.bin", gen) != SAVE_OK) { return 1; }
    fix.recall = 0u;                     /* deliberately WRONG in memory */
    if (save_read(&fix, NULL, "/tmp/tw_c4_on.bin", &gen) != SAVE_OK) { return 1; }
    if (fix.recall == 0u) {
        (void)printf("    FAIL: recall ON did not survive save/load\n");
        rc = 1;
    }

    /* THE FILE-SIDE ASSERTION. Two saves that differ only in recall must
     * differ on disk. Identical files would mean the field never left memory,
     * which both round trips above would still have passed. */
    na = slurp("/tmp/tw_c4_off.bin", a, sizeof a);
    nb = slurp("/tmp/tw_c4_on.bin",  b, sizeof b);
    if ((na == 0u) || (na != nb)) {
        (void)printf("    FAIL: the two saves are not the same size "
                     "(%lu vs %lu)\n", (unsigned long)na, (unsigned long)nb);
        return 1;
    }
    if (memcmp(a, b, na) == 0) {
        (void)printf("    FAIL: saves with recall OFF and ON are BYTE-IDENTICAL "
                     "-- the field never reached disk, and both round trips "
                     "above passed anyway\n");
        rc = 1;
    }
    return rc;
}

/* EVERY EXPECTED HASH ABOVE MOVED ONCE, AND EACH NEW VALUE WAS
 * DERIVED RATHER THAN ACCEPTED.
 *
 * Adding `moisture` to `WORLD_BYTE_ARRAYS`, which `world_hash`
 * folds, changed every fixture's expected hash. `v4 hash moved -- schema
 * drift` is INDISTINGUISHABLE at the failure line from real corruption of the
 * v4 loader, and updating the number until green is the failure mode to avoid.
 *
 * SO THE MOVE WAS PROVEN, NOT PASTED. Each fixture was loaded twice by the SAME
 * new code: once with `moisture` in the fold and once with it removed and
 * nothing else touched. THE SECOND REPRODUCED EVERY OLD VALUE EXACTLY --
 *
 *   v4        C37CAF64      v8         46B3A1A7
 *   v6 fallen 83DE3B4B      v8 belled  1AA8107C
 *   v6 live   EE4E2EB2      v9         8C60FE66
 *
 * -- which proves the delta is the new array and nothing else: every other
 * field loads field-for-field identically, because the fold over them is
 * byte-identical. The new values below are that same fold plus one array.
 *
 * AT THE FIXTURE LAYER: the absence assertion is "the fixture still
 * loads"; the presence assertion is "and everything in it except the new array
 * is unchanged." */

/* A SAVE FROM A DIFFERENT WORLD SIZE IS REFUSED, AND SAYS SO (schema 12).
 *
 * WHY THIS TEST EXISTS AT ALL. The field was added so that a file from a world
 * this build cannot hold stops being reported as SHORT -- "a true sentence
 * about the bytes and a false one about the file". A field nothing reads is a
 * field that does not work, and NOTHING ELSE IN THIS SUITE EXERCISES IT: every
 * fixture states either the current size or no size at all.
 *
 * IT CANNOT PASS VACUOUSLY, WHICH IS THE POINT. The observable is a
 * SPECIFIC error code, distinct from every other refusal here. A build that
 * dropped the check returns SAVE_OK; one that checked in the wrong ORDER
 * returns SAVE_ERR_SHORT, because every payload length is WORLD_CELLS * N and
 * the length compare would reach the file first. Both failures are visible
 * from this one assertion.
 *
 * THE FILE IS REAL AND ONLY ITS STATED SIZE IS EDITED: written by save_write,
 * then two bytes changed. Its payload is intact and its checksum still passes,
 * so the refusal cannot be confused with damage. The checksum covers the
 * PAYLOAD, not the header -- which is what makes this edit possible and is
 * stated here so a reader does not think the test got lucky. */
static int test_world_size_refusal(const world_t *w);

static int test_world_size_refusal(const world_t *w)
{
    const char *path = "build/test_save_wsize.bin";
    world_t     dst;
    uint32_t    gen = 0u;
    FILE       *fh;
    uint16_t    bogus = (uint16_t)(WORLD_W + 4);
    long        off;
    int         rc = 0;

    if (!world_init(&dst, 1u)) {
        (void)printf("    FAIL: world-size refusal: dst world\n");
        return 1;
    }
    if (save_write(w, NULL, path, 1u) != SAVE_OK) {
        (void)printf("    FAIL: world-size refusal: could not write\n");
        return 1;
    }
    /* The stated width sits at the very end of a schema-12 header, and its
     * offset is DERIVED from the same function the loader uses rather than
     * counted here -- one definition, not two that agree until they do not. */
    off = (long)save_header_bytes(TW_SAVE_SCHEMA) - (long)(sizeof(uint16_t) * 2u);
    fh = fopen(path, "r+b");
    if ((fh == NULL) || (fseek(fh, off, SEEK_SET) != 0) ||
        (fwrite(&bogus, sizeof bogus, 1u, fh) != 1u)) {
        (void)printf("    FAIL: world-size refusal: could not edit the header\n");
        if (fh != NULL) { (void)fclose(fh); }
        return 1;
    }
    (void)fclose(fh);

    {
        save_result_t r = save_read(&dst, NULL, path, &gen);

        if (r != SAVE_ERR_WORLD_SIZE) {
            (void)printf("    FAIL: a save claiming a %u-wide world was not "
                         "refused as a world-size mismatch -- got \"%s\"\n",
                         (unsigned)bogus, save_strerror(r));
            rc = 1;
        } else {
            (void)printf("      a save stating a different world size is "
                         "refused as \"%s\" -- not as damage, not as short\n",
                         save_strerror(r));
        }
    }
    return rc;
}

int main(void)
{
    static const migrate_fn TABLE[3] = { NULL, step_a, step_b };
    static const migrate_fn BROKEN[3] = { NULL, step_fail, step_b };
    world_t     a;
    world_t     b;
    uint8_t     buf[4] = { 0u, 0u, 0u, 0u };
    size_t      len = 0u;
    uint32_t    gen = 0u;
    uint32_t    hash_a;

    arena_reset();
    check(world_init(&a, 1234u), "world a allocates from the arena");
    check(world_init(&b, 1234u), "world b allocates from the arena");
    worldgen_build(&a);
    hash_a = world_hash(&a);

    /* THE FALL RIDES THE ROUND TRIP. A FALLEN world is
     * what round-trips -- a fixture where fall is zero at both ends cannot
     * distinguish "persisted" from "was zero anyway". Its own hash variable:
     * `hash_a` stays the
     * PRE-FALL hash for the same-seed regeneration check below, which
     * compares against a fresh world that has never fallen. The flag's
     * hash membership is asserted separately and directly. */
    {
        uint32_t    hash_fallen;
        const char *path = "build/test_save.bin";

        a.fall = 1u;
        hash_fallen = world_hash(&a);
        check(hash_fallen != hash_a,
              "the fall flag MOVES world_hash");

        /* Round-trip identity: load(save(w)) hashes identically to w. */
        check(save_write(&a, NULL, path, 7u) == SAVE_OK, "save writes");
        check(save_read(&b, NULL, path, &gen) == SAVE_OK, "save reads back");
        check(gen == 7u, "generation survives the round trip");
        check(world_hash(&b) == hash_fallen, "ROUND-TRIP IDENTITY: hashes match");
        check(b.fall == 1u, "LOADING A FALLEN SAVE SHOWS THE FALL");
        a.fall = 0u;   /* restore for the checks below */
    }

    /* Determinism: same seed, same world. */
    {
        world_t c;

        check(world_init(&c, 1234u), "world c allocates");
        worldgen_build(&c);
        check(world_hash(&c) == hash_a, "same seed regenerates the same world");
    }

    /* The chain runs IN SEQUENCE, one step per version. */
    n_steps = 0;
    check(save_migrate_chain(1u, 3u, TABLE, 3u, buf, &len, sizeof buf) == SAVE_OK,
          "chain 1->3 succeeds");
    check(n_steps == 2, "chain ran two steps, not one jump");
    check((steps[0] == 1) && (steps[1] == 2), "chain ran them in order");
    check((buf[0] == 1u) && (buf[1] == 10u),
          "each step saw the previous step's output");
    check(len == 2u, "the chain carried the length forward");

    /* A missing step is a refusal, not a silent skip. */
    check(save_migrate_chain(0u, 3u, TABLE, 3u, buf, &len, sizeof buf) == SAVE_ERR_MIGRATE,
          "a NULL step in the chain fails");
    /* A failing step stops the chain rather than continuing past it. */
    check(save_migrate_chain(1u, 3u, BROKEN, 3u, buf, &len, sizeof buf) == SAVE_ERR_MIGRATE,
          "a failing step aborts the chain");
    /* A file from a future build is refused. */
    check(save_migrate_chain(4u, 3u, TABLE, 3u, buf, &len, sizeof buf) == SAVE_ERR_VERSION,
          "a newer-than-us version is refused");

    /* THE GOLDEN FIXTURES ARE GONE.
     *
     * Ten committed files and the guards that read them, dropped in one act
     * because THE WORLD CHANGED SIZE and every payload offset in that format
     * is `WORLD_CELLS * N`. They were captured by schema writers that no
     * longer exist in this build, so they could not be regenerated: this is
     * coverage LOST, not coverage moved.
     *
     * WHAT REPLACES IT IS NOT ANOTHER FIXTURE. Schema 12 records the world's
     * size in the header, so the next size change refuses old files by SAYING
     * SO rather than by calling them short -- `test_world_size_refusal` below
     * is what proves that, and it needs no captured artefact because it writes
     * its own file and edits the two bytes that state the width.
     *
     * DELETED RATHER THAN RETIRED: ten committed `.bin` files are recoverable
     * from history whether or not they sit in the tree, so deletion is not
     * irreversible.
     *
     * WHAT IS NOW UNTESTED, SAID PLAINLY: the migration chain from schema 4
     * upward has no regression test. `SAVE_MIN_SCHEMA` is unchanged and the
     * chain code is untouched, so the CAPABILITY is intact -- what is gone is
     * the evidence that it still works. */
    /* ONE WORLD FOR BOTH v8 GUARDS, AND IT IS THE ARENA THAT DECIDES IT.
     * Every fixture guard above allocates its own `world_t` from a fixed
     * 512 KB arena and nothing frees; adding the belled fixture put the run
     * one world over and `world_init` refused -- SILENTLY, because both
     * guards returned 1 with no message. The arena is the DEVICE's memory
     * budget, so raising it to make a host test pass would be
     * moving a number to improve an output. The guards share instead.
     * A THIRD v8 fixture shares this one too. */
    check(test_double_migration() == 0, "the 10->11 step run TWICE is caught");
    check(test_refusals() == 0, "refusal checks");
    check(test_world_size_refusal(&a) == 0,
          "schema 12: a save from a different world size is refused as one");
    check(test_bands_persist() == 0,
          "the release bands survive a save (schema 8)");
    check(test_chan_persist() == 0,
          "schema 17: the channel marks survive a load (the levees are drawn "
          "off them)");
    check(test_recall_persist() == 0,
          "recall persists in BOTH polarities, and the file differs");
    check(test_site_persist() == 0,
          "schema 18: the site and the sea are in the file, a v17 file gets "
          "today's, and an underwater site is refused");
    check(test_world_persist() == 0,
          "schema 19: the archipelago is in the file, and a v18 file gets the "
          "one island it had");

    if (fails != 0) {
        (void)printf("  test_save: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_save: OK (world hash %08X, arena %lu/%lu bytes)\n",
                 hash_a, (unsigned long)arena_used(), (unsigned long)arena_capacity());
    return 0;
}
