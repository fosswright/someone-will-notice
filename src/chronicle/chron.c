#include <stdio.h>
#include <string.h>

#include "filesync.h"
#include "arena.h"
#include "version.h"
#include "chron.h"

/* The event is 16 bytes. Division by zero at compile time if it is not. */
enum {
    CHRON_EVENT_IS_16_BYTES = 1 / (int)(sizeof(chron_event_t) == 16u),
    /* The ref table is written to disk as-is, so its record size is part of
     * the file format and not an implementation detail. */
    CHRON_KEY_IS_8_BYTES = 1 / (int)(sizeof(ent_key_t) == 8u)
};

#define FNV_OFFSET 2166136261u
#define FNV_PRIME  16777619u

static chron_event_t *g_ring;
static ent_key_t     *g_refs;
static int            g_ring_n;
static int            g_ref_n;
static uint32_t       g_next_id = 1u;
static uint16_t       g_run = 1u;
static uint32_t       g_flushes;
static uint32_t       g_flushed;
static uint32_t       g_appended;

const char *chron_type_name(uint8_t type)
{
    switch ((int)type) {
    /* "AREA CLEARED", not "DIG DONE": chron.h declares this event as "a whole
     * designated area was cleared", which is not a dig finishing, and a reader
     * seeing DIG DONE = 0 would conclude no dig ever completed. The old label
     * also matched a retired harness column (by_type[EV_NONE], index 0,
     * structurally always zero), so a reader could take the live finding for
     * that dead one. A display string, no schema and no hash. Twelve
     * characters, so evstats' %-12s column is unchanged. */
    case EV_DESIGNATION_DONE: return "AREA CLEARED";
    case EV_SEAM_EXHAUSTED:   return "SEAM OUT";
    case EV_FIRST_JOB:        return "FIRST JOB";
    case EV_YIELDED:          return "YIELDED";
    case EV_PERSEVERED:       return "PERSEVERED";
    case EV_ABANDONED:        return "ABANDONED";
    case EV_MILESTONE:        return "MILESTONE";
    case EV_LONG_HAUL:        return "LONG HAUL";
    case EV_DROWNED:          return "DROWNED";
    case EV_EXCEPTIONAL_DIG:  return "EXCEPTIONAL";
    case EV_WOKE:             return "WOKE";
    case EV_RALLIED:          return "RALLIED";
    case EV_FIRST_WOOD:       return "FIRST WOOD";
    case EV_FIRST_STONE:      return "FIRST STONE";
    case EV_FIRST_CLAY:       return "FIRST CLAY";
    case EV_FIRST_REED:       return "FIRST REED";
    case EV_CAMP_BEGUN:       return "CAMP BEGUN";
    case EV_CAMP_DONE:        return "CAMP BUILT";
    case EV_LEADER_DIED:      return "LEADER DIED";
    case EV_SPRING_SURVIVED:  return "ENDURED";
    case EV_SEA_LEARNED:      return "SEA LEARNED";
    case EV_DANGER_ORDER:     return "DANGER ORDER";
    case EV_DIED_HUNGER:      return "STARVED";
    case EV_DIED_COLD:        return "FROZE";
    case EV_DIED_EXHAUSTION:  return "EXHAUSTED";
    case EV_DIED_THIRST:      return "DEHYDRATED";
    /* Twelve characters, like the rest: evstats' %-12s column is unchanged. */
    case EV_DISCOVERED:       return "DISCOVERED";
    case EV_TIDE_RHYTHM:      return "TIDE RHYTHM";
    case EV_HIGH_WATER_MARK:  return "HIGH WATER";
    case EV_MARK_BEATEN:      return "MARK BEATEN";
    case EV_POLE_BEGUN:       return "POLE BEGUN";
    case EV_POLE_UP:          return "POLE UP";
    case EV_POLE_LOST:        return "POLE LOST";
    case EV_SHORE_NAMED:      return "SHORE NAMED";
    case EV_FIRE_LIT:         return "FIRE LIT";
    case EV_FIRE_OUT:         return "FIRE OUT";
    case EV_FIRE_DROWNED:     return "FIRE DROWNED";
    case EV_COLONY_STABLE:    return "STABLE";
    case EV_FIRE_REMARK:      return "FIRE REMARK";
    case EV_TALE:             return "TALE";
    case EV_STRANGER_FOUND_ALIVE: return "FOUND ALIVE";
    case EV_STRANGER_FOUND_DEAD:  return "FOUND DEAD";
    case EV_HEARD_DEATH:          return "HEARD DEATH";
    case EV_SUCCEEDED:            return "SUCCEEDED";
    case EV_ARRIVED:              return "ARRIVED";
    case EV_WRECKAGE:             return "WRECKAGE";
    case EV_TIDE_LATER:           return "TIDE LATER";
    case EV_SCREEN_UP:            return "WINDBREAK UP";
    case EV_STORM_BLOWS:          return "STORM";
    case EV_STORM_FIRE_OUT:       return "STORM FIRE";
    case EV_STORM_PASSED:         return "STORM PASSED";
    default:                  return "NONE";
    }
}

bool chron_init(void)
{
    g_ring = (chron_event_t *)arena_alloc((size_t)CHRON_RING * sizeof(chron_event_t), 4u);
    g_refs = (ent_key_t *)arena_alloc((size_t)CHRON_REFS * sizeof(ent_key_t), 4u);
    g_ring_n = 0;
    /* SLOT 0 IS RESERVED AS "NONE". It is never handed out, so a zeroed
     * `actor` or `target` -- which is what emit() leaves when there is no
     * pawn -- can no longer collide with a real entity. Before this, a filter
     * for ref 0 matched nearly every event in the ledger, because every
     * ordinary event carries target 0. */
    g_ref_n = 1;
    if (g_refs != NULL) {
        g_refs[0].run = 0u;
        g_refs[0].id = 0u;
    }
    return (g_ring != NULL) && (g_refs != NULL);
}

ent_id_t chron_alloc_id(void)
{
    ent_id_t id;

    id.v = g_next_id;
    g_next_id++;
    return id;
}

uint32_t chron_next_id(void) { return g_next_id; }
void chron_set_next_id(uint32_t next) { g_next_id = next; }

bool ent_key_eq(ent_key_t a, ent_key_t b)
{
    return (a.run == b.run) && (a.id == b.id);
}

ent_key_t ent_key_make(uint16_t run, ent_id_t id)
{
    ent_key_t key;

    key.run = run;
    key.id = id.v;
    return key;
}

uint16_t chron_run_ordinal(void) { return g_run; }
void chron_set_run_ordinal(uint16_t run) { g_run = run; }

ent_ref_t chron_ref_for(ent_key_t key)
{
    ent_ref_t ref;
    int       i;

    /* FROM 1: slot 0 is the reserved none and must never match. */
    for (i = 1; i < g_ref_n; ++i) {
        if (ent_key_eq(g_refs[i], key)) { ref.v = (uint16_t)i; return ref; }
    }
    /* TABLE FULL: falls back to the none ref. That is a degradation -- the
     * event records no actor rather than the wrong one -- and it is the right
     * direction: a wrong ref attributes an event to somebody. */
    if (g_ref_n >= CHRON_REFS) { ref.v = 0u; return ref; }
    g_refs[g_ref_n] = key;
    ref.v = (uint16_t)g_ref_n;
    g_ref_n++;
    return ref;
}

bool chron_ref_find(ent_key_t key, ent_ref_t *out)
{
    int i;

    /* FROM 1, for the same reason chron_ref_for interns from 1: slot 0 is the
     * reserved none and answering with it would hand a caller the ref that
     * matches everything. */
    for (i = 1; i < g_ref_n; ++i) {
        if (ent_key_eq(g_refs[i], key)) {
            out->v = (uint16_t)i;
            return true;
        }
    }
    return false;
}

ent_key_t chron_key_for(ent_ref_t ref)
{
    /* EXPLICIT, because 0 is now IN RANGE and would otherwise fall through the
     * bounds check below and return slot 0's contents by accident rather than
     * by decision. */
    if (ref.v == 0u) {
        ent_key_t none;

        none.run = 0u;
        none.id = 0u;
        return none;
    }
    if ((int)ref.v >= g_ref_n) {
        ent_key_t none;

        none.run = 0u;
        none.id = 0u;
        return none;
    }
    return g_refs[ref.v];
}

static bool write_prologue(FILE *fh);

/* Rewritten in place at every flush. Entries never move -- refs are interned
 * append-only -- so overwriting is safe and events keep their offsets. */
static bool write_prologue(FILE *fh)
{
    uint32_t head[4];

    head[0] = CHRON_MAGIC;
    head[1] = (uint32_t)TW_CHRONICLE_SCHEMA;
    head[2] = (uint32_t)g_run;
    head[3] = (uint32_t)g_ref_n;

    if (fseek(fh, 0L, SEEK_SET) != 0)                     { return false; }
    if (fwrite(head, sizeof head, 1u, fh) != 1u)          { return false; }
    if (fwrite(g_refs, sizeof(ent_key_t), (size_t)CHRON_REFS, fh) != (size_t)CHRON_REFS) {
        return false;
    }
    return true;
}

bool chron_flush(const char *path)
{
    FILE *fh;

    if (g_ring_n == 0) { return true; }

    /* "r+b" then "w+b": the prologue must exist before events can follow it. */
    fh = fopen(path, "r+b");
    if (fh == NULL) {
        fh = fopen(path, "w+b");
        if (fh == NULL) { return false; }
    }
    if (!write_prologue(fh)) { (void)fclose(fh); return false; }
    if (fseek(fh, 0L, SEEK_END) != 0) { (void)fclose(fh); return false; }
    if (fwrite(g_ring, sizeof(chron_event_t), (size_t)g_ring_n, fh) != (size_t)g_ring_n) {
        (void)fclose(fh);
        return false;
    }
    (void)fflush(fh);
    (void)tw_file_sync(fh);
    (void)fclose(fh);

    g_flushes++;
    g_flushed += (uint32_t)g_ring_n;
    g_ring_n = 0;
    return true;
}

void chron_record(const chron_event_t *ev, const char *path)
{
    if (g_ring_n >= CHRON_RING) { (void)chron_flush(path); }
    if (g_ring_n >= CHRON_RING) { return; }   /* flush failed; drop rather than smash */
    g_ring[g_ring_n] = *ev;
    g_ring_n++;
    g_appended++;
}

/* CHECK THE HEADER AND POSITION AT THE FIRST EVENT. Returns false if the file
 * is not a chronicle this build can read; on success the stream is positioned
 * past the prologue.
 *
 * ADDED WITH THE SCHEMA 3 BUMP, AND IT DID NOT EXIST BEFORE. Every reader --
 * the cursor, chron_verify, chron_tail -- seeked straight past the prologue
 * and read events. The magic and the schema number were WRITTEN AND NEVER
 * CHECKED, so "the loader refuses what it does not recognise" had no
 * code behind it and a schema-2 file would have been read as schema 3 with the
 * ref-0 meaning silently changed underneath it. The refusal is only real
 * because this function exists. */
static bool prologue_ok(FILE *fh);

static bool prologue_ok(FILE *fh)
{
    uint32_t head[4];

    if (fseek(fh, 0L, SEEK_SET) != 0)               { return false; }
    if (fread(head, sizeof head, 1u, fh) != 1u)     { return false; }
    if (head[0] != CHRON_MAGIC)                     { return false; }
    if (head[1] != (uint32_t)TW_CHRONICLE_SCHEMA)   { return false; }
    return fseek(fh, (long)CHRON_PROLOGUE_BYTES, SEEK_SET) == 0;
}

bool chron_peek_run(const char *path, uint16_t *out)
{
    FILE *fh = fopen(path, "rb");
    bool  ok = false;

    if (fh == NULL) { return false; }
    /* The same magic-and-schema gate every other reader uses. A chronicle this
     * build cannot read is not a source of anything, including an ordinal. */
    if (prologue_ok(fh) && (fseek(fh, 0L, SEEK_SET) == 0)) {
        uint32_t head[4];

        if (fread(head, sizeof head, 1u, fh) == 1u) {
            *out = (uint16_t)head[2];
            ok = true;
        }
    }
    (void)fclose(fh);
    return ok;
}

bool chron_adopt(const char *path)
{
    uint32_t head[4];
    FILE    *fh = fopen(path, "rb");
    bool     ok = false;

    g_ref_n = 1;
    if (fh == NULL) { return false; }
    if (prologue_ok(fh) && (fseek(fh, 0L, SEEK_SET) == 0) &&
        (fread(head, sizeof head, 1u, fh) == 1u) &&
        (head[3] >= 1u) && (head[3] <= (uint32_t)CHRON_REFS) &&
        (fread(g_refs, sizeof(ent_key_t), (size_t)CHRON_REFS, fh) == (size_t)CHRON_REFS)) {
        g_ref_n = (int)head[3];
        ok = true;
    }
    (void)fclose(fh);
    g_refs[0].run = 0u;
    g_refs[0].id  = 0u;
    return ok;
}

bool chron_verify(const char *path, uint32_t *count_out, uint32_t *hash_out)
{
    FILE     *fh = fopen(path, "rb");
    uint8_t   raw[sizeof(chron_event_t)];
    uint32_t  hash = FNV_OFFSET;
    uint32_t  n = 0u;

    /* Read as bytes rather than reading a struct and casting to bytes: the
     * cast is an aliasing complaint waiting to happen, and the file is a byte
     * stream anyway. */
    if (fh == NULL) { return false; }
    if (!prologue_ok(fh)) {
        (void)fclose(fh);
        return false;
    }
    while (fread(raw, sizeof raw, 1u, fh) == 1u) {
        size_t b;

        for (b = 0u; b < sizeof raw; ++b) {
            hash ^= (uint32_t)raw[b];
            hash *= FNV_PRIME;
        }
        n++;
    }
    (void)fclose(fh);
    if (count_out != NULL) { *count_out = n; }
    if (hash_out != NULL)  { *hash_out = hash; }
    return true;
}

int chron_ring_count(void) { return g_ring_n; }

uint32_t chron_flushes(void) { return g_flushes; }
uint32_t chron_events_flushed(void) { return g_flushed; }
uint32_t chron_appended(void) { return g_appended; }

static int event_matches(const chron_filter_t *f, const chron_event_t *ev);

static int event_matches(const chron_filter_t *f, const chron_event_t *ev)
{
    if ((f->type != (uint8_t)EV_NONE) && (ev->type != f->type)) { return 0; }
    if (ev->tick < f->tick_min)                                 { return 0; }
    if ((f->tick_max != 0u) && (ev->tick > f->tick_max))        { return 0; }
    if (f->has_ref != 0) {
        if ((ev->actor.v != f->ref.v) && (ev->target.v != f->ref.v)) { return 0; }
    }
    return 1;
}

bool chron_cursor_open(chron_cursor_t *cur, const char *path,
                       const chron_filter_t *filter)
{
    FILE *fh;

    (void)memset(cur, 0, sizeof *cur);
    if (filter != NULL) { cur->filter = *filter; }

    fh = fopen(path, "rb");
    if (fh == NULL) {
        /* No file yet is not an error: everything is still in the ring. */
        cur->disk_done = 1;
        return true;
    }
    /* A FILE THIS BUILD CANNOT READ IS TREATED AS NO FILE, not as an error:
     * everything for the live run is in the ring, and refusing to open the
     * cursor would take the ring with it. The refusal is that its events are
     * NOT READ, which is the point -- a schema-2 chronicle's refs mean
     * something else. */
    if (!prologue_ok(fh)) {
        (void)fclose(fh);
        cur->disk_done = 1;
        return true;
    }
    cur->fh = fh;
    return true;
}

bool chron_cursor_next(chron_cursor_t *cur, chron_event_t *out)
{
    /* Disk first: those events are older than anything still in the ring, so
     * disk-then-ring is tick order without sorting anything. */
    while (cur->disk_done == 0) {
        chron_event_t ev;
        FILE         *fh = (FILE *)cur->fh;

        if ((fh == NULL) || (fread(&ev, sizeof ev, 1u, fh) != 1u)) {
            cur->disk_done = 1;
            break;
        }
        if (event_matches(&cur->filter, &ev) != 0) {
            cur->from_disk++;
            *out = ev;
            return true;
        }
    }
    while (cur->ring_i < g_ring_n) {
        chron_event_t ev = g_ring[cur->ring_i];

        cur->ring_i++;
        if (event_matches(&cur->filter, &ev) != 0) {
            cur->from_ring++;
            *out = ev;
            return true;
        }
    }
    return false;
}

void chron_cursor_close(chron_cursor_t *cur)
{
    if (cur->fh != NULL) {
        (void)fclose((FILE *)cur->fh);
        cur->fh = NULL;
    }
}

int chron_tail(const char *path, chron_event_t *out, int n)
{
    int   filled = 0;
    int   from_ring;
    FILE *fh;

    if (n <= 0) { return 0; }

    /* Newest first: take from the ring, then reach back into the file only for
     * the shortfall. A viewer showing twelve lines must not pay for a
     * hundred-thousand-event history. */
    from_ring = (g_ring_n < n) ? g_ring_n : n;
    fh = fopen(path, "rb");
    /* REFUSE A FILE THIS BUILD CANNOT READ, and keep the ring. Same
     * treatment as the cursor: the disk half is dropped, the live half is
     * not. prologue_ok also leaves the stream positioned, which this function
     * then re-seeks from -- harmless, and cheaper than a second header read
     * spelled out here. */
    if ((fh != NULL) && !prologue_ok(fh)) {
        (void)fclose(fh);
        fh = NULL;
    }
    if ((fh != NULL) && (from_ring < n)) {
        long want = (long)(n - from_ring);
        long size;
        long count;

        (void)fseek(fh, 0L, SEEK_END);
        size = ftell(fh) - (long)CHRON_PROLOGUE_BYTES;
        count = (size > 0L) ? (size / (long)sizeof(chron_event_t)) : 0L;
        if (want > count) { want = count; }
        if (want > 0L) {
            long start = (long)CHRON_PROLOGUE_BYTES +
                         ((count - want) * (long)sizeof(chron_event_t));

            if (fseek(fh, start, SEEK_SET) == 0) {
                while ((filled < (n - from_ring)) &&
                       (fread(&out[filled], sizeof(chron_event_t), 1u, fh) == 1u)) {
                    filled++;
                }
            }
        }
    }
    if (fh != NULL) { (void)fclose(fh); }

    {
        int i;

        for (i = 0; i < from_ring; ++i) {
            out[filled] = g_ring[(g_ring_n - from_ring) + i];
            filled++;
        }
    }
    return filled;
}
