/* The ring, the flush path, and ids that are never reused.
 *
 * A run that never overflows tests NOTHING about the path that only runs on
 * overflow, and would pass a round-trip check while doing so. With the filter
 * rejecting per-tile events, overflow is much less likely to happen by
 * accident -- so this test forces it rather than hoping for it. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "deed.h"
#include "dossier.h"
#include "sim.h"

#define FORCED 10000   /* > 2 x CHRON_RING, so at least two wraps */

static int fails;

static void check(int cond, const char *what);

static void check(int cond, const char *what)
{
    if (cond == 0) {
        (void)printf("    FAIL: %s\n", what);
        fails++;
    }
}

/* PAWN MEMORY IS A VIEW, NOT A STORE.
 *
 * Passing this on a code read alone would be insufficient, so (b) below is
 * EXERCISED: the chronicle is changed and the memory list is observed
 * following it.
 *
 * The test does not ask for the list to change "WITHOUT A REBUILD STEP",
 * which the architecture cannot produce -- dossier_build_all is the only path
 * and there is no cached copy to invalidate. What it claims is that NO STATE
 * IS CARRIED BETWEEN BUILDS, and that is what part (b)'s second half tests. */
static void criterion9(void);

static void criterion9(void)
{
    const char   *path = "build/test_chron_c9.bin";
    ent_key_t     key;
    ent_ref_t     ref;
    static dossier_t before;
    static dossier_t after;
    static dossier_t dirty;
    chron_event_t ev;
    int           i;

    /* (a) A PAWN CANNOT BE HOLDING A MEMORY LIST, and the bound is DERIVED
     * from the thing it excludes rather than authored: everything in pawn_t
     * that is not the path buffer must be smaller than one memory list. */
    check((sizeof(pawn_t) - sizeof(path_t)) <
              (size_t)DOSSIER_MEMORY * sizeof(chron_event_t),
          "pawn_t's non-path state cannot hold a memory list");

    (void)remove(path);
    check(chron_init(), "fresh chronicle");
    key = ent_key_make(chron_run_ordinal(), chron_alloc_id());
    ref = chron_ref_for(key);

    for (i = 0; i < 3; ++i) {
        (void)memset(&ev, 0, sizeof ev);
        ev.tick  = (uint32_t)(i + 1);
        ev.type  = (uint8_t)EV_SEAM_EXHAUSTED;
        ev.actor = ref;
        ev.place = (uint16_t)(i + 1);
        chron_record(&ev, path);
    }
    dossier_build_one(path, ref, &before);
    check(before.n_memory == 3, "three events, three remembered");

    /* THE CHRONICLE CHANGES. One more event, for the same pawn. */
    (void)memset(&ev, 0, sizeof ev);
    ev.tick  = 4u;
    ev.type  = (uint8_t)EV_MILESTONE;
    ev.actor = ref;
    ev.place = 99u;
    chron_record(&ev, path);

    dossier_build_one(path, ref, &after);
    check(after.n_memory == 4, "the memory list FOLLOWED the chronicle");
    check(memcmp(before.memory, after.memory, sizeof before.memory) != 0,
          "and its contents differ, not just its length");

    /* NO STATE CARRIED BETWEEN BUILDS. Build into a deliberately dirty buffer
     * and require the same answer as a clean one. This is what fails if
     * anybody removes the memset at the top of dossier_build_one. */
    (void)memset(&dirty, 0xAA, sizeof dirty);
    dossier_build_one(path, ref, &dirty);
    check(memcmp(&dirty, &after, sizeof dirty) == 0,
          "a build into a DIRTY buffer equals a build into a clean one");

    /* SAY WHAT WAS VALIDATED, NOT THAT IT SUCCEEDED. check() is silent on a
     * pass, so a criterion9() that returned early would produce output
     * identical to one that ran every assertion. */
    (void)printf("             memory %d -> %d as the chronicle grew;"
                 " pawn_t non-path %zu B < a memory list's %zu B\n",
                 before.n_memory, after.n_memory,
                 sizeof(pawn_t) - sizeof(path_t),
                 (size_t)DOSSIER_MEMORY * sizeof(chron_event_t));

    (void)remove(path);
}

/* THE READ HALF OF THE RUN-ORDINAL INCREMENTER.
 *
 * The increment itself is exercised on the device -- two consecutive fresh
 * colonies, and a pawn in the second must have an empty dossier -- because
 * reasoning from the ordinal's value is insufficient. THIS covers the part a
 * device run cannot show: that the ordinal a chronicle carries is the ordinal
 * it is read back with.
 *
 * The assertion is that peek returns the ordinal that was SET, not
 * merely that it returns something. A peek hardcoded to 1 would pass a test
 * that only checked "non-zero", and 1 is the value everything already had. */
static void test_peek_run(void);

static void test_peek_run(void)
{
    const char *path = "build/test_chron_peek.bin";
    chron_event_t ev;
    uint16_t      got = 0u;

    (void)remove(path);
    check(chron_init(), "peek: fresh chronicle");
    chron_set_run_ordinal(7u);          /* NOT 1 -- see above */
    (void)memset(&ev, 0, sizeof ev);
    ev.tick = 1u;
    ev.type = (uint8_t)EV_FIRST_JOB;
    chron_record(&ev, path);
    check(chron_flush(path), "peek: the chronicle reaches disk");

    check(chron_peek_run(path, &got), "peek: a written chronicle is readable");
    check(got == 7u, "peek: the ordinal read back is the ordinal written");

    check(!chron_peek_run("build/no_such_chronicle.bin", &got),
          "peek: a missing chronicle is not a source of an ordinal");

    (void)printf("             ordinal written 7, read back %u\n",
                 (unsigned)got);
    (void)remove(path);
}

/* THE DEED TABLE, AND THE DOSSIER KEEPING EVERY DEED. Each kind is one
 * table line on its own event; the fold counts every deed a pawn did, from
 * the table, with nothing ranked or titled. */
static void test_deeds(void);

static void test_deeds(void)
{
    const char      *path = "build/test_chron_deeds.bin";
    static dossier_t all[4];
    chron_event_t    ev;
    ent_ref_t        a;
    ent_ref_t        b;
    int              i;
    int              j;

    check((DEED_N > 0) && (DEED_N <= DEED_MAX), "deeds: the table fits DEED_MAX");
    for (i = 0; i < DEED_N; ++i) {
        check((DEEDS[i].event > (uint8_t)EV_NONE) && (DEEDS[i].event < (uint8_t)EV_COUNT),
              "deeds: each deed is a real chronicle event");
        check((DEEDS[i].name != NULL) && (DEEDS[i].name[0] != '\0'), "deeds: each has a name");
        check(deed_of(DEEDS[i].event) == i, "deeds: an event is at most one deed");
        for (j = 0; j < i; ++j) {
            check(DEEDS[j].event != DEEDS[i].event, "deeds: no event twice");
        }
    }
    check(deed_of((uint8_t)EV_FIRST_JOB) < 0, "deeds: work is not a deed");

    (void)remove(path);
    check(chron_init(), "deeds: fresh chronicle");
    a = chron_ref_for(ent_key_make(chron_run_ordinal(), chron_alloc_id()));
    b = chron_ref_for(ent_key_make(chron_run_ordinal(), chron_alloc_id()));
    for (i = 0; i < DEED_N; ++i) {
        (void)memset(&ev, 0, sizeof ev);
        ev.tick  = (uint32_t)(i + 1);
        ev.type  = DEEDS[i].event;
        ev.actor = a;
        if (DEEDS[i].has_target != 0u) { ev.target = b; }
        chron_record(&ev, path);
    }
    (void)memset(&ev, 0, sizeof ev);
    ev.tick  = 99u;
    ev.type  = DEEDS[0].event;
    ev.actor = a;
    chron_record(&ev, path);
    dossier_build_all(path, all, 4);
    for (i = 0; i < DEED_N; ++i) {
        check(all[a.v].deeds[i] == ((i == 0) ? 2u : 1u),
              "deeds: the dossier keeps every deed, the repeat twice");
        check(all[b.v].deeds[i] == 0u, "deeds: the target did not do the deed");
    }
    (void)printf("             deeds: %d kinds in the table, all kept\n", DEED_N);
    (void)remove(path);
}

/* A new process picks the colony up: the same people under the same refs,
 * and the next one after them. */
static void test_adopt(void)
{
    static const char *const P = "build/test_chron_adopt.bin";
    chron_event_t ev;
    ent_id_t      id;
    ent_ref_t     a;
    ent_ref_t     b;

    (void)remove(P);
    arena_reset();
    check(chron_init(), "adopt: init");
    chron_set_run_ordinal(3u);
    id.v = 7u;
    a = chron_ref_for(ent_key_make(3u, id));
    id.v = 5u;
    b = chron_ref_for(ent_key_make(3u, id));
    (void)memset(&ev, 0, sizeof ev);
    ev.type   = (uint8_t)EV_RALLIED;
    ev.actor  = a;
    ev.target = b;
    chron_record(&ev, P);
    check(chron_flush(P), "adopt: written");
    arena_reset();
    check(chron_init(), "adopt: a new process");
    check(chron_key_for(a).run == 0u, "adopt: which knows nobody");
    check(chron_adopt(P), "adopt: the table is taken back");
    check((chron_key_for(a).id == 7u) && (chron_key_for(b).id == 5u), "adopt: the same people");
    id.v = 5u;
    check(chron_ref_for(ent_key_make(3u, id)).v == b.v, "adopt: found, not added again");
    id.v = 9u;
    check(chron_ref_for(ent_key_make(3u, id)).v == (uint16_t)(b.v + 1u), "adopt: a new one after them");
    check(!chron_adopt("build/no_such_file"), "adopt: no file, an empty table");
    check(chron_key_for(a).run == 0u, "adopt: and nobody in it");
}

int main(void)
{
    const char   *path = "build/test_chron.bin";
    chron_event_t ev;
    uint32_t      count = 0u;
    uint32_t      hash = 0u;
    uint32_t      hash2 = 0u;
    int           i;

    (void)remove(path);
    arena_reset();
    check(chron_init(), "chronicle allocates from the arena");
    /* Every type has its own name, twelve characters at most (evstats'
     * column); thirst's death, first clay and first reed once read NONE. */
    {
        int t;
        int named = 1;

        for (t = EV_NONE + 1; t < EV_COUNT; ++t) {
            const char *n = chron_type_name((uint8_t)t);

            if ((strcmp(n, "NONE") == 0) || (strlen(n) > 12u)) {
                (void)fprintf(stderr, "    event type %d is named \"%s\"\n", t, n);
                named = 0;
            }
        }
        check(named, "every event type is named");
    }

    /* Ids are never reused. */
    {
        ent_id_t  a  = chron_alloc_id();
        ent_id_t  b  = chron_alloc_id();
        ent_key_t ka = ent_key_make(1u, a);
        ent_key_t kb = ent_key_make(1u, b);
        ent_ref_t ra = chron_ref_for(ka);
        ent_ref_t rb = chron_ref_for(kb);

        check(a.v != b.v, "ids are distinct");
        check(b.v > a.v, "ids are monotonic");
        check(ra.v != rb.v, "distinct keys get distinct run refs");
        check(ent_key_eq(chron_key_for(ra), ka), "a ref resolves back to its key");
        check(chron_ref_for(ka).v == ra.v, "interning the same key is stable");
        check(chron_next_id() > b.v, "the persisted counter is past both");
    }

    /* IDENTITY ACROSS RUNS. The same id in two different runs must NOT
     * resolve to the same entity. Before ent_key_t these two were
     * indistinguishable, which is exactly the corruption never-reused ids
     * exist to prevent, one scope up. */
    {
        ent_id_t  same = { 3u };
        ent_key_t colony1 = ent_key_make(1u, same);
        ent_key_t colony2 = ent_key_make(2u, same);
        ent_ref_t r1 = chron_ref_for(colony1);
        ent_ref_t r2 = chron_ref_for(colony2);

        check(!ent_key_eq(colony1, colony2),
              "CROSS-RUN: same id in different runs is NOT the same entity");
        check(r1.v != r2.v, "CROSS-RUN: they intern to different refs");
        check(chron_key_for(r1).run == 1u, "ref 1 resolves to colony 1");
        check(chron_key_for(r2).run == 2u, "ref 2 resolves to colony 2");
    }

    for (i = 0; i < FORCED; ++i) {
        (void)memset(&ev, 0, sizeof ev);
        ev.tick = (uint32_t)i;
        ev.type = (uint8_t)EV_SEAM_EXHAUSTED;
        ev.magnitude = (int16_t)(i % 100);
        chron_record(&ev, path);
    }
    check(chron_flush(path), "final flush writes the partial ring");

    /* THE OBSERVABLES. Both are zero if the ring never wrapped. */
    check(chron_flushes() >= 3u, "the ring WRAPPED at least twice");
    check(chron_events_flushed() == (uint32_t)FORCED, "every event reached disk");
    check(chron_appended() == (uint32_t)FORCED, "every event was appended");
    check(chron_ring_count() == 0, "the ring is empty after a flush");

    check(chron_verify(path, &count, &hash), "the chronicle file reads back");
    check(count == (uint32_t)FORCED, "round trip: event count survives");

    /* Reading it twice gives the same hash: the file is stable, not just
     * parseable once. */
    check(chron_verify(path, NULL, &hash2), "second read succeeds");
    check(hash == hash2, "round trip: hash is stable across reads");

    /* PAST THE RING.
     *
     * The ring is empty after the flush above, so anything the cursor returns
     * now came from disk. A run that never overflows serves everything from
     * memory and proves nothing about this path: a real 4000-tick run measured
     * 71 events against 4096 slots and ZERO flushes. That is why this
     * test forces 10000. */
    {
        chron_cursor_t cur;
        chron_event_t  got_ev;
        chron_filter_t f;
        uint32_t       seen = 0u;
        uint32_t       oldest_ring_tick = 0xFFFFFFFFu;

        /* A few fresh events so the ring is non-empty and the two sources are
         * distinguishable. */
        for (i = 0; i < 5; ++i) {
            (void)memset(&got_ev, 0, sizeof got_ev);
            got_ev.tick = 900000u + (uint32_t)i;
            got_ev.type = (uint8_t)EV_FIRST_JOB;
            chron_record(&got_ev, path);
            if (got_ev.tick < oldest_ring_tick) { oldest_ring_tick = got_ev.tick; }
        }

        (void)memset(&f, 0, sizeof f);
        check(chron_cursor_open(&cur, path, &f), "cursor opens");
        while (chron_cursor_next(&cur, &got_ev)) { seen++; }
        check(seen == (uint32_t)(FORCED + 5), "cursor sees disk AND ring events");
        check(cur.from_disk == (uint32_t)FORCED, "EVENTS SERVED FROM DISK is non-zero");
        check(cur.from_ring == 5u, "and the ring's events are served too");
        chron_cursor_close(&cur);

        /* The second observable: an event older than anything still in RAM.
         * That cannot have come from the ring. */
        (void)memset(&f, 0, sizeof f);
        f.tick_max = 10u;
        check(chron_cursor_open(&cur, path, &f), "filtered cursor opens");
        seen = 0u;
        while (chron_cursor_next(&cur, &got_ev)) {
            check(got_ev.tick < oldest_ring_tick, "event is older than the ring's oldest");
            seen++;
        }
        check(seen == 11u, "tick filter returned only the matching events");
        check(cur.from_ring == 0u, "none of them came from the ring");
        chron_cursor_close(&cur);

        /* The viewer's path: newest N across both sources. */
        {
            chron_event_t tail[12];
            int           got = chron_tail(path, tail, 12);

            check(got == 12, "tail returns a full page");
            check(tail[11].tick == 900004u, "tail's last entry is the newest event");
            check(tail[0].tick < 900000u, "tail reached back into the file");
        }
    }

    /* READ THE COUNTERS BEFORE criterion9(), which re-inits the chronicle and
     * therefore resets them. Printing them afterwards would report the last
     * test's chronicle as though it were this one's -- a stale instrument
     * answering confidently from after the change. */
    {
        uint32_t appended = chron_appended();
        uint32_t flushes  = chron_flushes();
        uint32_t to_disk  = chron_events_flushed();

        criterion9();
        test_peek_run();
        test_deeds();
        test_adopt();

        if (fails != 0) {
            (void)printf("  test_chron: %d failed\n", fails);
            return 1;
        }
        (void)printf("  test_chron: OK %u events  %u flushes  %u to disk  hash %08X\n",
                     appended, flushes, to_disk, hash);
    }
    (void)printf("             FORCED %d events; a real run made 71 against %d slots\n",
                 FORCED, CHRON_RING);
    return 0;
}
