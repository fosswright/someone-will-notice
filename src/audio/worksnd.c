/* Work heard from a crowd. See worksnd.h. The shape follows what games do
 * about many copies of one sound: a cap on
 * instances per sound with a retrigger gap, the nearest few kept, and the
 * rest folded into one ambience whose level scales with the count. */
#include "worksnd.h"

#include "mixer.h"

#define WORK_SLOTS       32    /* workers tracked; more than a colony has */
#define WORK_ACTIVE_MS   2000u /* TUNE: busy this long after a stroke */
#define WORK_GAP_MS      600u  /* TUNE: a kind of work sounds at most this often... */
#define WORK_GAP_JIT_MS  400u  /* ...plus up to this, random, so it never ticks evenly */
#define WORK_GAP_ANY_MS  250u  /* TUNE: between any two colonists' strokes */
#define WORK_OWN_GAP_MS  220u  /* TUNE: his own strokes, at the fastest */
#define WORK_FULL        2     /* TUNE: tiles; nearer than this is full volume */
#define WORK_FAR_PCT     35    /* TUNE: volume at WORK_RANGE, as a % (before earshot's own fall) */
#define WORK_BED_FULL_N  5     /* TUNE: this many workers close by is the bed at full */
#define WORK_PAN_TILES   12    /* matches the mixer's pan */

typedef struct {
    int      who;    /* -1: free */
    uint32_t last;   /* ms of the last stroke */
    int      dx;
    int      dy;
    int      own;
} worker_t;

static worker_t s_w[WORK_SLOTS];
static uint32_t s_fam_last[SFX_COUNT];
static uint32_t s_fam_gap[SFX_COUNT];
static uint32_t s_any_last;
static uint32_t s_own_last;
static uint32_t s_rng = 0x6a09e667u;
static int      s_busy;
static int      s_bed;
static int      s_ready;

static int absi(int v) { return v < 0 ? -v : v; }

static int clampi(int v, int lo, int hi)
{
    if (v < lo) {
        return lo;
    }
    return v > hi ? hi : v;
}

static int octile(int dx, int dy)
{
    const int ax = absi(dx);
    const int ay = absi(dy);
    return (ax > ay ? ax : ay) + ((ax < ay ? ax : ay) / 2);
}

static uint32_t rng_next(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

/* 0..100: full inside WORK_FULL, WORK_FAR_PCT at WORK_RANGE, 0 beyond. */
static int nearness(int d)
{
    if (d > WORK_RANGE) {
        return 0;
    }
    if (d <= WORK_FULL) {
        return 100;
    }
    return 100 - (((100 - WORK_FAR_PCT) * (d - WORK_FULL)) / (WORK_RANGE - WORK_FULL));
}

/* Integer square root, for a count that should grow sublinearly. */
static int isqrt(int v)
{
    int r = 0;
    while (r < 1000 && (r + 1) * (r + 1) <= v) {
        r++;
    }
    return r;
}

void worksnd_reset(void)
{
    for (int i = 0; i < WORK_SLOTS; i++) {
        s_w[i].who = -1;
    }
    for (int i = 0; i < SFX_COUNT; i++) {
        s_fam_last[i] = 0u;
        s_fam_gap[i] = 0u;
    }
    s_any_last = 0u;
    s_own_last = 0u;
    s_busy = 0;
    s_bed = 0;
    s_ready = 1;
}

static int busy(const worker_t *w, uint32_t now_ms)
{
    return (w->who >= 0) && ((now_ms - w->last) < WORK_ACTIVE_MS);
}

/* The worker's slot: his own, else a free or stale one, else the oldest. */
static worker_t *slot_for(int who, uint32_t now_ms)
{
    worker_t *pick = &s_w[0];
    for (int i = 0; i < WORK_SLOTS; i++) {
        if (s_w[i].who == who) {
            return &s_w[i];
        }
    }
    for (int i = 0; i < WORK_SLOTS; i++) {
        if (!busy(&s_w[i], now_ms)) {
            return &s_w[i];
        }
        if (s_w[i].last < pick->last) {
            pick = &s_w[i];
        }
    }
    return pick;
}

/* How many busy colonists (not him) are nearer than `w`; ties go by id so
 * two at one distance do not both count as nearest. */
static int rank(const worker_t *w, uint32_t now_ms)
{
    const int d = octile(w->dx, w->dy);
    int n = 0;
    for (int i = 0; i < WORK_SLOTS; i++) {
        const worker_t *o = &s_w[i];
        if (o == w || !busy(o, now_ms) || o->own) {
            continue;
        }
        const int od = octile(o->dx, o->dy);
        if (od < d || (od == d && o->who < w->who)) {
            n++;
        }
    }
    return n;
}

int worksnd_hit(int who, sfx_id id, int vol, int dx, int dy, int own, int may_play,
                uint32_t now_ms)
{
    if (!s_ready) {
        worksnd_reset();
    }
    if ((int)id < 0 || id >= SFX_COUNT || who < 0) {
        return 0;
    }
    const int d = octile(dx, dy);
    if (!own && d > WORK_RANGE) {
        return 0;
    }
    worker_t *w = slot_for(who, now_ms);
    w->who  = who;
    w->last = now_ms;
    w->dx   = dx;
    w->dy   = dy;
    w->own  = own != 0;
    if (!may_play) {
        return 0;
    }
    if (own) {
        if (s_own_last != 0u && (now_ms - s_own_last) < WORK_OWN_GAP_MS) {
            return 0;
        }
        s_own_last = now_ms == 0u ? 1u : now_ms;
        /* His stroke also holds the others off for a moment, so they fall
         * between his rather than on top of them. */
        s_any_last = s_own_last;
        audio_play(id, vol, 0);
        return 1;
    }
    if (rank(w, now_ms) >= WORK_NEAREST) {
        return 0; /* heard in the bed */
    }
    if (s_fam_last[id] != 0u && (now_ms - s_fam_last[id]) < s_fam_gap[id]) {
        return 0;
    }
    if (s_any_last != 0u && (now_ms - s_any_last) < WORK_GAP_ANY_MS) {
        return 0;
    }
    s_fam_last[id] = now_ms == 0u ? 1u : now_ms;
    s_fam_gap[id]  = WORK_GAP_MS + (rng_next() % (WORK_GAP_JIT_MS + 1u));
    s_any_last     = s_fam_last[id];
    audio_play_at(id, (vol * nearness(d)) / 100, dx, dy);
    return 1;
}

void worksnd_frame(uint32_t now_ms)
{
    int sum = 0; /* nearness, summed over the bed's workers */
    int pan = 0;
    int n = 0;
    if (!s_ready) {
        worksnd_reset();
    }
    for (int i = 0; i < WORK_SLOTS; i++) {
        const worker_t *w = &s_w[i];
        if (!busy(w, now_ms)) {
            continue;
        }
        n++;
        if (w->own || rank(w, now_ms) < WORK_NEAREST) {
            continue;
        }
        const int g = nearness(octile(w->dx, w->dy));
        sum += g;
        pan += g * clampi((w->dx * 100) / WORK_PAN_TILES, -100, 100);
    }
    s_busy = n;
    /* sqrt(sum / (100 * FULL_N)) as 0..100. */
    s_bed = clampi(isqrt((sum * 100) / WORK_BED_FULL_N), 0, 100);
    audio_set_workbed(s_bed, sum > 0 ? pan / sum : 0);
}

int worksnd_busy(void)
{
    return s_busy;
}

int worksnd_bed_level(void)
{
    return s_bed;
}
