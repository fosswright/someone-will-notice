/* Fixed-voice mixer. Integer mixing (Q10 gains into int32 accumulators),
 * linear-interpolated resampling so repeated sounds can vary in pitch, a
 * surf bed that loops forever, and a soft limiter instead of a hard clip. */
#include "mixer.h"

#include <stddef.h>

#include "audio.h"
#include "music.h"

#define MIX_CHUNK   1024     /* frames mixed per pass; bounds the scratch */
#define Q_POS       12       /* voice position fraction bits */
#define ONE_POS     (1 << Q_POS)
#define GAIN_ONE    1024     /* Q10 unity */
#define LIMIT_KNEE  24576    /* TUNE: soft limiting starts at -2.5 dBFS */
#define AMB_ONE     65536    /* ambient gain, Q16 */
/* The slews are Q16 per sample, so how long a bed takes is set by the gain it
 * actually reaches -- LEVEL/100 of AMB_ONE -- and not by the Q16 range. The
 * old comments here quoted the range and were three to five times out: the
 * surf's real swing was 82 ms, which is the ambience switching on rather than
 * coming up. Figures below are silence to full at level 100. */
#define AMB_SLEW    1        /* 246 ms */
#define AMB_LEVEL   26       /* TUNE: surf at ambient 100, as a %; kept low so it sits under everything */
#define ROAR_LEVEL  85       /* TUNE: flood roar at level 100, as a % */
#define ROAR_SLEW   1        /* 1.16 s, so it swells */
#define WBED_LEVEL  40       /* TUNE: the distant work at level 100, as a % */
#define WBED_SLEW   2        /* 273 ms */
#define WIND_LEVEL  60       /* TUNE: a full storm's wind, as a % */
#define WIND_SLEW   1
#define FIRE_LEVEL  30       /* TUNE: standing at the fire, as a %; quiet on purpose */
#define FIRE_SLEW   2
#define PAN_TILES   12       /* TUNE: dx at which a sound is as far over as it goes */
#define PAN_MOST    75       /* TUNE */
#define UPDATE_MAX  8        /* chunks per audio_update, a loop bound */

typedef struct {
    const int16_t *pcm;
    uint32_t len;
    uint32_t pos;   /* Q_POS */
    uint32_t step;  /* Q_POS; ONE_POS = original pitch */
    int32_t  gl;    /* Q10 */
    int32_t  gr;
    int      id;
    int      prio;
    uint32_t serial;
    bool     live;
} voice_t;

/* How each effect behaves when played. Pitch and volume jitter keep
 * repeated footsteps and chops from sounding like a loop; shouts vary so
 * several colonists do not share one voice. */
typedef struct {
    int max_same;   /* 0: not playable as a one-shot */
    int pitch_var;  /* +/- in Q_POS units: 164 is about 4 % */
    int vol_var;    /* +/- percent */
    int prio;       /* higher steals lower when voices run out */
} play_rule;

static const play_rule k_rule[SFX_COUNT] = {
    {1, 0, 0, 3},     /* BELL */
    {3, 164, 10, 2},  /* SPLASH */
    {3, 330, 0, 3},   /* SHOUT */
    {3, 200, 15, 0},  /* FOOTSTEP_GROUND */
    {3, 200, 15, 0},  /* FOOTSTEP_WATER */
    {3, 120, 10, 1},  /* CHOP */
    {3, 160, 10, 1},  /* MINE */
    {3, 120, 10, 1},  /* BUILD */
    {1, 0, 0, 3},     /* RALLY */
    {2, 0, 0, 2},     /* UI_MOVE */
    {1, 0, 0, 2},     /* UI_OK */
    {1, 0, 0, 2},     /* UI_BACK */
    {0, 0, 0, 0},     /* SURF_LOOP: ambient only */
    {1, 0, 0, 3},     /* TIDE_TURN */
    {0, 0, 0, 0},     /* FLOOD_ROAR: a bed only */
    {2, 250, 15, 1},  /* GURGLE */
    {2, 150, 12, 1},  /* DIG */
    {2, 250, 15, 1},  /* CUT */
    {2, 180, 14, 1},  /* RAKE: a long stroke, so two at once is already a crowd */
    {3, 260, 16, 1},  /* GATHER: short and soft; several may overlap */
    {0, 0, 0, 0},     /* WORK_BED: a bed only */
    {1, 180, 10, 2},  /* BIRDS_UP: one flock at a time, and it must be heard */
    {0, 0, 0, 0},     /* WIND_LOOP: a bed only */
    {0, 0, 0, 0},     /* FIRE_LOOP: a bed only */
    {1, 0, 0, 2},     /* FIRE_OUT */
    {1, 150, 10, 1},  /* EAT */
    {2, 200, 10, 1},  /* PUT_DOWN */
}; /* TUNE */

static voice_t  s_voice[AUDIO_VOICES];
static uint32_t s_serial;
static uint32_t s_rng = 0x2545f491u;
static int      s_last_take[SFX_COUNT];
static bool     s_enabled; /* mixer accepts sounds */
static bool     s_live;    /* a platform sink is open */
static const int32_t s_master = (GAIN_ONE * 80) / 100; /* TUNE: headroom */

/* A looping bed: the surf, the flood roar, or the distant work. Each side
 * glides to its target on its own, so a pan change moves the sound instead
 * of stepping. */
typedef struct {
    sfx_buf_t buf;
    uint32_t  pos;
    int32_t   gain[2];   /* Q16, current, left and right */
    int32_t   target[2]; /* Q16 */
    int32_t   slew;      /* Q16 per sample */
} bed_t;

static bed_t s_amb;
static bed_t s_roar;
static bed_t s_wbed;
static bed_t s_wind;
static bed_t s_fire;

static int32_t s_acc[2 * MIX_CHUNK];
static int16_t s_out[2 * MIX_CHUNK];

static int clampi(int v, int lo, int hi)
{
    if (v < lo) {
        return lo;
    }
    return v > hi ? hi : v;
}

static int absi(int v)
{
    return v < 0 ? -v : v;
}

static uint32_t rng_next(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

/* Uniform in [-span, span]. */
static int jitter(int span)
{
    if (span <= 0) {
        return 0;
    }
    return (int)(rng_next() % (uint32_t)((2 * span) + 1)) - span;
}

/* A take of `id` other than the one played last, so a repeated sound is
 * never the same twice running. */
static int pick_take(sfx_id id)
{
    const int n = sfx_variants(id);
    int t = 0;
    if (n > 1) {
        t = (s_last_take[id] + 1 + (int)(rng_next() % (uint32_t)(n - 1))) % n;
    }
    s_last_take[id] = t;
    return t;
}

static void bed_init(bed_t *b, sfx_id id, int32_t slew)
{
    b->buf = sfx_get(id);
    b->pos = 0;
    b->gain[0] = b->gain[1] = 0;
    b->target[0] = b->target[1] = 0;
    b->slew = slew;
}

void mixer_init(void)
{
    for (int i = 0; i < AUDIO_VOICES; i++) {
        s_voice[i].live = false;
    }
    sfx_init();
    bed_init(&s_amb, SFX_SURF_LOOP, AMB_SLEW);
    bed_init(&s_roar, SFX_FLOOD_ROAR, ROAR_SLEW);
    bed_init(&s_wbed, SFX_WORK_BED, WBED_SLEW);
    bed_init(&s_wind, SFX_WIND_LOOP, WIND_SLEW);
    bed_init(&s_fire, SFX_FIRE_LOOP, FIRE_SLEW);
    music_init();
    s_enabled = true;
}

bool audio_init(void)
{
    mixer_init();
    s_live = plat_audio_init(AUDIO_RATE);
    /* Silent: stop accepting sounds so nothing accumulates unmixed. */
    s_enabled = s_live;
    return s_live;
}

void audio_shutdown(void)
{
    if (s_live) {
        plat_audio_shutdown();
    }
    s_live = false;
    s_enabled = false;
}

const char *audio_backend(void)
{
    return plat_audio_describe();
}

/* Pick a voice for a sound of this id: reuse the oldest of its own kind when
 * it has too many, else a free one, else steal the oldest that is no more
 * important. -1 means drop the new sound. */
static int pick_voice(int id, int prio)
{
    int same = 0;
    int oldest_same = -1;
    int free_v = -1;
    int steal = -1;
    for (int i = 0; i < AUDIO_VOICES; i++) {
        const voice_t *v = &s_voice[i];
        if (!v->live) {
            free_v = free_v < 0 ? i : free_v;
            continue;
        }
        if (v->id == id) {
            same++;
            if (oldest_same < 0 || v->serial < s_voice[oldest_same].serial) {
                oldest_same = i;
            }
        }
        if (v->prio <= prio && (steal < 0 || v->serial < s_voice[steal].serial)) {
            steal = i;
        }
    }
    if (same >= k_rule[id].max_same) {
        return oldest_same;
    }
    return free_v >= 0 ? free_v : steal;
}

void audio_play(sfx_id id, int vol, int pan)
{
    if (!s_enabled || (int)id < 0 || id >= SFX_COUNT || k_rule[id].max_same == 0) {
        return;
    }
    const play_rule *r = &k_rule[id];
    const int slot = pick_voice((int)id, r->prio);
    if (slot < 0) {
        return;
    }
    const sfx_buf_t b = sfx_get_variant(id, pick_take(id));
    if (b.len < 2) {
        return;
    }
    const int v = clampi((vol * (100 + jitter(r->vol_var))) / 100, 0, 100);
    const int p = clampi(pan, -100, 100);
    const int32_t g = (int32_t)((v * GAIN_ONE) / 100);
    voice_t *vc = &s_voice[slot];
    /* Balance law: centre is full on both sides, so what happens next to the
     * leader is loudest and off-screen sounds lean away. */
    vc->gl     = (g * (int32_t)clampi(100 - p, 0, 100)) / 100;
    vc->gr     = (g * (int32_t)clampi(100 + p, 0, 100)) / 100;
    vc->pcm    = b.pcm;
    vc->len    = (uint32_t)b.len;
    vc->pos    = 0;
    vc->step   = (uint32_t)(ONE_POS + jitter(r->pitch_var));
    vc->id     = (int)id;
    vc->prio   = r->prio;
    vc->serial = ++s_serial;
    vc->live   = true;
}

static int s_earshot = AUDIO_EARSHOT_OFFLINE;

void audio_set_earshot(int tiles)
{
    s_earshot = (tiles > 1) ? tiles : 1;
}

void audio_play_at(sfx_id id, int vol, int dx, int dy)
{
    const int ax = absi(dx);
    const int ay = absi(dy);
    /* Octile distance: close to Euclidean, no sqrt. */
    const int d = (ax > ay ? ax : ay) + ((ax < ay ? ax : ay) / 2);
    if (d >= s_earshot) {
        return;
    }
    /* Falls to a quarter at the edge of earshot rather than to nothing:
     * a shout you can hear at all must be audible on a small speaker. */
    const int v = (vol * ((4 * s_earshot) - (3 * d))) / (4 * s_earshot);
    /* Never wholly to one side: some handhelds play one channel only. */
    audio_play(id, v, clampi((dx * 100) / PAN_TILES, -PAN_MOST, PAN_MOST));
}

void audio_set_ambient(int level)
{
    const int l = clampi(level, 0, 100);
    s_amb.target[0] = (int32_t)(((int64_t)AMB_ONE * l * AMB_LEVEL) / 10000);
    s_amb.target[1] = s_amb.target[0];
}

void audio_set_roar(int level, int pan)
{
    const int l = clampi(level, 0, 100);
    const int p = clampi(pan, -100, 100);
    const int64_t g = ((int64_t)AMB_ONE * l * ROAR_LEVEL) / 10000;
    /* The balance law of audio_play: the far side fades, the near side
     * stays full. */
    s_roar.target[0] = (int32_t)((g * clampi(100 - p, 0, 100)) / 100);
    s_roar.target[1] = (int32_t)((g * clampi(100 + p, 0, 100)) / 100);
}

void audio_set_workbed(int level, int pan)
{
    const int l = clampi(level, 0, 100);
    const int p = clampi(pan, -100, 100);
    const int64_t g = ((int64_t)AMB_ONE * l * WBED_LEVEL) / 10000;
    s_wbed.target[0] = (int32_t)((g * clampi(100 - p, 0, 100)) / 100);
    s_wbed.target[1] = (int32_t)((g * clampi(100 + p, 0, 100)) / 100);
}

void audio_set_wind(int level)
{
    const int l = clampi(level, 0, 100);
    s_wind.target[0] = (int32_t)(((int64_t)AMB_ONE * l * WIND_LEVEL) / 10000);
    s_wind.target[1] = s_wind.target[0];
}

void audio_set_fire(int level, int pan)
{
    const int l = clampi(level, 0, 100);
    const int p = clampi(pan, -100, 100);
    const int64_t g = ((int64_t)AMB_ONE * l * FIRE_LEVEL) / 10000;
    s_fire.target[0] = (int32_t)((g * clampi(100 - p, 0, 100)) / 100);
    s_fire.target[1] = (int32_t)((g * clampi(100 + p, 0, 100)) / 100);
}

int mixer_active_voices(void)
{
    int n = 0;
    for (int i = 0; i < AUDIO_VOICES; i++) {
        n += s_voice[i].live ? 1 : 0;
    }
    return n;
}

static void mix_voice(voice_t *v, int frames)
{
    const uint32_t last = v->len - 1u;
    for (int i = 0; i < frames; i++) {
        const uint32_t idx = v->pos >> Q_POS;
        if (idx >= last) {
            v->live = false;
            return;
        }
        const int32_t a = v->pcm[idx];
        const int32_t b = v->pcm[idx + 1u];
        const int32_t frac = (int32_t)(v->pos & (ONE_POS - 1));
        const int32_t s = a + (((b - a) * frac) >> Q_POS);
        s_acc[(size_t)2 * (size_t)i] += s * v->gl;
        s_acc[((size_t)2 * (size_t)i) + 1u] += s * v->gr;
        v->pos += v->step;
    }
}

static int32_t glide(int32_t g, int32_t target, int32_t slew)
{
    if (g < target) {
        return g + slew > target ? target : g + slew;
    }
    return g - slew < target ? target : g - slew;
}

/* A bed. Right reads half a loop behind left, which decorrelates the
 * channels and makes one mono loop sound wide and less repetitive. */
static void mix_bed(bed_t *b, int frames)
{
    if (b->buf.len == 0 || (b->gain[0] == 0 && b->gain[1] == 0 && b->target[0] == 0 &&
                            b->target[1] == 0)) {
        return;
    }
    const uint32_t len  = (uint32_t)b->buf.len;
    const uint32_t half = len / 2u;
    for (int i = 0; i < frames; i++) {
        b->gain[0] = glide(b->gain[0], b->target[0], b->slew);
        b->gain[1] = glide(b->gain[1], b->target[1], b->slew);
        uint32_t r = b->pos + half;
        r = r >= len ? r - len : r;
        /* Q16 -> Q10 */
        s_acc[(size_t)2 * (size_t)i] += (int32_t)b->buf.pcm[b->pos] * (b->gain[0] >> 6);
        s_acc[((size_t)2 * (size_t)i) + 1u] += (int32_t)b->buf.pcm[r] * (b->gain[1] >> 6);
        b->pos = b->pos + 1u >= len ? 0u : b->pos + 1u;
    }
}

/* Soft knee: linear below LIMIT_KNEE, then a rational curve that approaches
 * full scale without ever reaching it, so a pile-up squashes instead of
 * clipping. */
static int16_t limit(int64_t y)
{
    const int64_t room = 32767 - LIMIT_KNEE;
    const int64_t a = y < 0 ? -y : y;
    if (a <= LIMIT_KNEE) {
        return (int16_t)y;
    }
    const int64_t e = a - LIMIT_KNEE;
    const int64_t o = LIMIT_KNEE + ((e * room) / (e + room));
    return (int16_t)(y < 0 ? -o : o);
}

/* The music steps back while a voice or an alarm is sounding. */
static int duck_music(void)
{
    for (int k = 0; k < AUDIO_VOICES; k++) {
        const int id = s_voice[k].id;
        if (s_voice[k].live && (id == SFX_SHOUT || id == SFX_BELL || id == SFX_RALLY ||
                                id == SFX_TIDE_TURN)) {
            return 1;
        }
    }
    return 0;
}

static void render_chunk(int16_t *out, int frames)
{
    for (int i = 0; i < 2 * frames; i++) {
        s_acc[i] = 0;
    }
    for (int k = 0; k < AUDIO_VOICES; k++) {
        if (s_voice[k].live) {
            mix_voice(&s_voice[k], frames);
        }
    }
    mix_bed(&s_amb, frames);
    mix_bed(&s_roar, frames);
    mix_bed(&s_wbed, frames);
    mix_bed(&s_wind, frames);
    mix_bed(&s_fire, frames);
    music_render(s_acc, frames, duck_music());
    for (int i = 0; i < 2 * frames; i++) {
        /* acc is Q10, master is Q10: shift both out. */
        out[i] = limit(((int64_t)s_acc[i] * s_master) >> 20);
    }
}

void mixer_render(int16_t *out, int frames)
{
    int done = 0;
    while (done < frames) {
        const int n = frames - done > MIX_CHUNK ? MIX_CHUNK : frames - done;
        render_chunk(&out[(size_t)2 * (size_t)done], n);
        done += n;
    }
}

void audio_update(void)
{
    if (!s_live) {
        return;
    }
    int want = plat_audio_frames_wanted();
    for (int k = 0; k < UPDATE_MAX && want > 0; k++) {
        const int n = want > MIX_CHUNK ? MIX_CHUNK : want;
        render_chunk(s_out, n);
        plat_audio_write(s_out, n);
        want -= n;
    }
}
