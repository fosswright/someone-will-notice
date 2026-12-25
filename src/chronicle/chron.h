#ifndef TW_CHRONICLE_CHRON_H
#define TW_CHRONICLE_CHRON_H

#include <stdbool.h>
#include <stdint.h>

#define CHRON_RING     4096   /* in-RAM ring, 64 KB */
#define CHRON_REFS     256    /* run-scoped table size */
#define CHRON_MAGIC    0x54574348u   /* "TWCH" */

/* Ref versus id, enforced BY TYPE rather than by comment.
 *
 * The 16-bit actor/target fields are indices into a RUN-SCOPED table, not
 * global ids, and conflating them is the bug this split exists to prevent. Wrapping both in structs means the compiler refuses to
 * interchange them: a comment saying "do not confuse these" is the version of
 * this rule that fails silently over a long-lived save. */
typedef struct { uint16_t v; } ent_ref_t;   /* index into the run table */
typedef struct { uint32_t v; } ent_id_t;    /* monotonic within one run */

/* IDENTITY ACROSS RUNS.
 *
 * ent_id_t alone is unique WITHIN a run and not across runs, because the
 * counter is persisted with the save and a fresh colony starts at 1.
 * That makes colony #2's pawn 3 and colony #1's pawn 3 different people with
 * the same id -- the same confusion one scope up, and invisible until
 * someone reads a sealed chronicle from another colony and finds the wrong
 * name in it.
 *
 * The run ordinal exists because the chronicle uses ticks and run ordinals
 * rather than a wall clock the device does not have.
 *
 * Type-enforced, on the same terms as the pair above: a struct, so nothing
 * silently accepts an ent_id_t where a key belongs. */
typedef struct {
    uint16_t run;   /* run ordinal; colony #1 is 1. Zero means "unknown". */
    uint32_t id;    /* ent_id_t.v within that run */
} ent_key_t;

bool      ent_key_eq(ent_key_t a, ent_key_t b);
ent_key_t ent_key_make(uint16_t run, ent_id_t id);

/* This run's ordinal. Persisted with the save; 1 for a colony that has never
 * been told otherwise. */
uint16_t chron_run_ordinal(void);
void     chron_set_run_ordinal(uint16_t run);

/* The event vocabulary.
 *
 * EV_JOB_BLOCKED IS GONE. A measurement showed 147 blocks against 139 reopenings:
 * nearly every block resolved the moment a wall fell, so the old rule recorded
 * the transient and dropped the durable, and 9 of 12 viewer lines were
 * "COULD NOT REACH THE ROCK". EV_ABANDONED records the durable case and
 * EV_PERSEVERED records the resolution -- the same underlying events, told the
 * right way round.
 *
 * The other additions are drawn from things ALREADY HAPPENING and unrecorded,
 * not from new simulation. The colony only mines and fails to path, so more
 * event types about mining and failing would have produced a richer record of
 * the same thin world. */
enum {
    EV_NONE = 0,
    EV_DESIGNATION_DONE,   /* a whole designated area was cleared */
    EV_SEAM_EXHAUSTED,     /* the last tile of a contiguous vein went */
    EV_FIRST_JOB,          /* a pawn's first job -- cheap biography */
    EV_YIELDED,            /* lost a contested job to a lower-id pawn */
    EV_PERSEVERED,         /* a job blocked earlier, completed later */
    EV_ABANDONED,          /* blocked and STILL blocked when the run ended */
    EV_MILESTONE,          /* a pawn's 10th, 50th... completed job */
    EV_LONG_HAUL,          /* an unusually long path */
    EV_EXCEPTIONAL_DIG,    /* a dig that drew the best grade -- the tail */
    /* A pawn DROWNED: submerged past the drown duration with no way out
     * (the game's first death cause). place = the tile it
     * drowned on; magnitude = bands of water over its head at death. Named
     * for exactly what it records and nothing wider -- the AREA CLEARED
     * lesson applied in advance: a per-meaning
     * TYPE rather than a cause field, because the vocabulary's own
     * precedent splits one thing by its resolution (ABANDONED/PERSEVERED)
     * and a field is chron_event_t surgery where a type is an append.
     * APPENDED, NOT INSERTED -- type bytes are persisted, and vocabulary
     * appends have never bumped TW_CHRONICLE_SCHEMA. A further death cause
     * arrives as its own type. */
    EV_DROWNED,
    /* FIRST TIDE (the slice). Appended, so no chronicle schema bump.
     * actor = the pawn it happened to; place = where. */
    EV_WOKE,             /* woke on the island (tick 1); place = wake tile */
    EV_RALLIED,          /* joined the colony; target = the leader */
    EV_FIRST_WOOD,       /* the colony's first wood; magnitude = amount */
    EV_FIRST_STONE,      /* the colony's first stone; magnitude = amount */
    EV_CAMP_BEGUN,       /* camp blueprint placed; place = camp centre */
    EV_CAMP_DONE,        /* camp finished; actor = finisher; place = centre */
    EV_LEADER_DIED,      /* the leader died; EV_SUCCEEDED follows if anyone is left */
    EV_SPRING_SURVIVED,  /* the colony endured the spring high; actor = leader */
    EV_SEA_LEARNED,      /* two spring-to-spring cycles lived: the tide gauge shows */
    EV_FIRST_CLAY,       /* the colony's first clay; magnitude = amount */
    EV_FIRST_REED,       /* the colony's first reed; magnitude = amount */
    EV_DANGER_ORDER,     /* the standing order for danger changed; actor = leader,
                          * magnitude = SIM_DANGER_* */
    /* CHUNK A: the second, third and fourth ways to die, each its own type as
     * EV_DROWNED planned. actor = who died; place = where. */
    EV_DIED_HUNGER,
    EV_DIED_COLD,
    EV_DIED_EXHAUSTION,
    /* And thirst, which kills soonest of the four. */
    EV_DIED_THIRST,
    /* A FIND WRITTEN INTO THE RECORD: clay, reeds, cockles, samphire, timber
     * or rock, on ground the record did not already cover.
     *
     * IT IS THE VOCABULARY'S FIRST EVENT ABOUT KNOWING RATHER THAN DOING. The
     * colony's knowledge is queried from the chronicle: it stores who
     * discovered what, where, and when. Every earlier type was work done, so
     * there was no event for knowledge and history to share.
     *
     * actor = who recorded it; place = the tile; magnitude = the ground's
     * `kind`; FLAGS = `CHRON_F_TOLD` if the recorder was told rather than
     * there. It also makes that patch permanent -- see `vis_record`.
     *
     * IT DOES NOT UNBLOCK EPITHETS: they wait on absolute norms, and a
     * discovery event is not what they were waiting for. Said here because
     * this is the event somebody will reach for. */
    EV_DISCOVERED,
    /* THE TIDE LEARNED IN STAGES, EACH A MOMENT IN THE RECORD.
     * `EV_SEA_LEARNED` above is the LAST of them and keeps its
     * meaning; these are the two before it. actor = the leader, place = where
     * he stood when it landed.
     *
     * EV_TIDE_RHYTHM  magnitude = SIM_RHYTHM_*: which sentence the colony can
     *                 now say about how often the water comes.
     * EV_HIGH_WATER_MARK  magnitude = the mark's band: the colony now keeps the
     *                 highest water it has watched.
     * EV_MARK_BEATEN  magnitude = the new mark. ITS OWN TYPE rather than a
     *                 second EV_HIGH_WATER_MARK, on EV_DROWNED's precedent --
     *                 a per-meaning type, because "we know how high it comes"
     *                 and "it came higher than we knew" are two different
     *                 things to read years later. The mark is provisional
     *                 and this is the sea saying so. */
    EV_TIDE_RHYTHM,
    EV_HIGH_WATER_MARK,
    EV_MARK_BEATEN,
    /* THE GAUGE IS A BUILT POLE. actor = the leader or whoever
     * raised it; place = where it stands. Three types rather than one with a
     * state field, on EV_DROWNED's precedent: raising a pole and losing it to
     * the sea are two different things to read back. EV_POLE_LOST's magnitude
     * is the waterline that went over it. */
    EV_POLE_BEGUN,
    EV_POLE_UP,
    EV_POLE_LOST,
    /* THE COLONY NAMES ITS SHORE. Raised once, by the sim, the
     * first time the colony holds enough of the island it woke on to have a
     * PLACE rather than a beach and a wood. actor = the leader, place = where
     * he stood. It lives in `overworld_t.know[home]` and is therefore saved:
     * a death can pull the shape of the ground back into fog and cannot take
     * the name back, because naming is a thing the colony DID. */
    EV_SHORE_NAMED,
    /* THE FIRE IS THE BASELINE. actor = whoever lit it, place =
     * where it burned. Three types rather than one with a state field, on
     * EV_POLE_*'s precedent: a colony that let its fire burn out and one whose
     * fire the tide took are two different things to read back. */
    EV_FIRE_LIT,
    EV_FIRE_OUT,
    EV_FIRE_DROWNED,
    /* THE COLONY WAS STABLE FOR THE FIRST TIME: once a run, the
     * moment rather than a meter. actor = the leader; place = the fire;
     * magnitude = evenings held. Its words are not settled, so it has no
     * template yet. */
    EV_COLONY_STABLE,
    /* SOMETHING SAID AT THE FIRE. actor = who said it; target =
     * who answered, if anyone; magnitude = the line (content/text.md section
     * 11, in order); place = where they sat. At most one a night. */
    EV_FIRE_REMARK,
    /* A STRANGER FOUND, ALIVE OR DEAD. This used to reach only the shout bus (SEV_FOUND_STRANGER,
     * which the leader finding one himself never even sends) and a bare
     * counter (`bodies_found`). actor = who found them; target = the
     * stranger; place = where. */
    EV_STRANGER_FOUND_ALIVE,
    EV_STRANGER_FOUND_DEAD,
    /* PRESENT AT A DEATH: heard it happen, within the site's
     * earshot. One per hearer, written after the death. actor = who heard;
     * target = who died; place = where they died. */
    EV_HEARD_DEATH,
    /* THE LEAD PASSED ON AT A DEATH. actor = who leads now;
     * target = the leader who died; place = where the new leader stood. */
    EV_SUCCEEDED,
    /* SOMEONE NEW CAME TO THE ISLAND, written when the colony learns of it,
     * not when they landed. actor = who came; target = who learned of it;
     * magnitude = SIM_ARRIVE_* kind; place = where they woke. */
    EV_ARRIVED,
    /* A COLONIST CAME UPON SOMETHING THE SEA LEFT, written when found, not
     * when it landed. actor = who found it; magnitude = SIM_WRECK_* kind;
     * place = where it lay. */
    EV_WRECKAGE,
    /* THE COLONY HAS NOTICED THE TIDE DRIFT AGAINST THE DAY. Once per run.
     * actor = the leader; place = where he stood. */
    EV_TIDE_LATER,
    /* THE WINDBREAK STANDS. actor = who finished it; place = the camp. */
    EV_SCREEN_UP,
    /* THE STORM. BLOWS: actor = the leader, place = the camp. FIRE_OUT: place =
     * the fire, magnitude = 1 for the camp's. PASSED: actor = the leader,
     * magnitude = how many are alive. */
    EV_STORM_BLOWS,
    EV_STORM_FIRE_OUT,
    EV_STORM_PASSED,
    /* A PART OF SOMEBODY'S STORY, TOLD AT THE FIRE. actor = who told it;
     * target = the leader who sat with them; magnitude = which part, from 0;
     * place = where they sat. */
    EV_TALE,
    EV_COUNT
};

/* `chron_event_t.flags`, and the first bits ever written into it.
 *
 * TWO ROUTES: *direct* (presence) and *indirect* (was told), and the
 * record must distinguish them, because a forecast built on hearsay should be
 * able to be wrong where one built on presence is not. DIRECT IS ZERO, so
 * every event ever written before this bit existed reads as what it was: a
 * thing the actor was present for. */
#define CHRON_F_TOLD 0x01u

/* WAS THE DEATH HEARD? Set on the four death types (EV_DROWNED, EV_DIED_*)
 * when another living, joined colonist was close enough to hear it happen;
 * clear when the dying pawn was alone and nobody knew until the body was
 * found. This used to live only on the shout bus, which is not saved.
 * Meaningless on every other event,
 * on CHRON_F_TOLD's own precedent. */
#define CHRON_F_HEARD 0x02u

/* WHAT KIND OF FIND an EV_DISCOVERED is, in three bits above the two flags
 * (magnitude is the ground's kind, which cannot tell reeds from cockles from
 * samphire). Zero means an event written before the field: readers fall back
 * to the magnitude. Meaningless on every other type. */
#define CHRON_F_FIND_SHIFT   2u
#define CHRON_F_FIND_MASK    0x1Cu
enum {
    CHRON_FIND_NONE = 0,
    CHRON_FIND_CLAY,
    CHRON_FIND_ROCK,
    CHRON_FIND_REEDS,
    CHRON_FIND_COCKLES,
    CHRON_FIND_SAMPHIRE,
    CHRON_FIND_COUNT
};

const char *chron_type_name(uint8_t type);

/* The record is exactly 16 bytes, asserted at compile time in
 * chron.c rather than assumed: a silently padded 20 would corrupt every
 * chronicle written before anyone noticed. */
typedef struct {
    uint32_t  tick;
    ent_ref_t actor;
    ent_ref_t target;
    uint8_t   type;
    uint8_t   flags;
    int16_t   magnitude;
    uint16_t  place;
    uint16_t  _pad;
} chron_event_t;

/* On-disk layout (chronicle schema 2):
 *
 *     [ prologue: header + a FIXED-SIZE ref table ][ events ... ]
 *
 * The ref table is fixed size and rewritten in place at every flush, so events
 * always begin at the same offset and can simply be appended. A growing table
 * would have to move them.
 *
 * The table is written into the file because a SEALED chronicle must resolve
 * its own references: a later colony reading it has no access to the
 * run that wrote it. */
#define CHRON_PROLOGUE_BYTES (16u + ((size_t)CHRON_REFS * 8u))

bool chron_init(void);

/* Allocate a global id. Never reused; the counter is persisted with the save,
 * so a freed slot's id dies with it. */
ent_id_t  chron_alloc_id(void);
uint32_t  chron_next_id(void);
void      chron_set_next_id(uint32_t next);

/* Intern a KEY into the run-scoped table and get its 16-bit ref.
 *
 * The table is what makes 16-bit refs safe in a 16-byte event record: refs are
 * indices into a table written alongside the events, so a sealed chronicle
 * resolves its own references without needing the run that wrote it. */
ent_ref_t chron_ref_for(ent_key_t key);
ent_key_t chron_key_for(ent_ref_t ref);

/* LOOK UP WITHOUT CREATING. Returns false if the key has never been interned,
 * and writes nothing.
 *
 * chron_ref_for() INTERNS ON MISS, which is right for an emit and wrong for a
 * reader: a lookup for an entity that has never appeared adds a table entry,
 * and the table is written into the chronicle prologue at the next flush. A
 * pure read then changes what lands on disk.
 *
 * WRITTEN FOR THE IDLE FOLD, which asks for a pawn's ref every repick. A pawn
 * that has never emitted is exactly the case: no FIRST_JOB, so no ref. Under
 * the idle rule that pawn has an empty history and takes the default, and it must reach
 * that outcome WITHOUT leaving a mark. In the tick loop the interning version
 * would make the chronicle's ref table a function of how pawns idled. */
bool chron_ref_find(ent_key_t key, ent_ref_t *out);

void chron_record(const chron_event_t *ev, const char *path);

/* Write pending ring events to the file and empty the ring. Called on overflow
 * and at every save. */
bool chron_flush(const char *path);

/* Streamed: never holds the file in memory. 100,000 events is 1.6 MB and the
 * arena is 512 KB, so a verifier that loads everything would work today and
 * fail exactly when the chronicle got interesting. */
bool chron_verify(const char *path, uint32_t *count_out, uint32_t *hash_out);

/* THE RUN ORDINAL A CHRONICLE WAS WRITTEN WITH. False if there is no readable
 * chronicle at `path`.
 *
 * The ordinal has no incrementing site of its own -- every fresh colony is
 * run 1 -- so it is read back from the previous chronicle. This is the read
 * half.
 *
 * NO NEW PERSISTED FILE, DELIBERATELY. The eventual answer is the count of
 * sealed chronicles accumulating in `Saves/chronicles/`, once sealing exists. A
 * store invented here would be a file with a schema, written once, migrated
 * once and deleted -- three chances at exactly the class of bug a persisted
 * counter invites. So the
 * ordinal is DERIVED from something that already persists, and sealing changes the
 * derivation rather than replacing a store. */
bool chron_peek_run(const char *path, uint16_t *out);

/* AFTER A LOAD: take back the file's table of who each ref is. Without it a
 * continued colony's old entries name nobody, new refs are handed out in
 * whatever order people are next mentioned, and the next flush writes that
 * order over the file's. False leaves an empty table. */
bool chron_adopt(const char *path);

/* A forward cursor with a filter. Every Phase 2 consumer -- epithets, pawn
 * memory, relationships, the director -- is a single pass in tick order with a
 * filter and a caller-owned fold, so this is the whole query interface. No
 * index: the heaviest consumer, pairwise co-occurrence, folds in one pass.
 *
 * Disk events come first and are older than the ring, so disk-then-ring is
 * tick order. */
typedef struct {
    uint8_t   type;        /* EV_NONE = any */
    int       has_ref;     /* filter by actor/target ref */
    ent_ref_t ref;
    uint32_t  tick_min;
    uint32_t  tick_max;    /* 0 = no upper bound */
} chron_filter_t;

typedef struct {
    void          *fh;             /* FILE*, opaque so callers cannot read it */
    int            ring_i;
    int            disk_done;
    chron_filter_t filter;
    uint32_t       from_disk;      /* observable */
    uint32_t       from_ring;
} chron_cursor_t;

bool chron_cursor_open(chron_cursor_t *cur, const char *path,
                       const chron_filter_t *filter);
bool chron_cursor_next(chron_cursor_t *cur, chron_event_t *out);
void chron_cursor_close(chron_cursor_t *cur);

/* The most recent `n` events, oldest-first in `out`. Seeks from the end rather
 * than scanning: records are fixed size, so the viewer does not pay for a
 * 100,000-event history to show twelve lines. Returns how many were filled. */
int chron_tail(const char *path, chron_event_t *out, int n);

int  chron_ring_count(void);

/* The observables. Both stay zero if the ring never wrapped, and with
 * the filter rejecting per-tile events that is much more likely to happen
 * by accident than it would have been. */
uint32_t chron_flushes(void);
uint32_t chron_events_flushed(void);
uint32_t chron_appended(void);

#endif /* TW_CHRONICLE_CHRON_H */
