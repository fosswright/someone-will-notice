/* Generative music. See music.h.
 *
 * A piece is a key, a mode, a slow pulse, a motif of a few notes and a
 * four-chord walk. It is composed a phrase at a time: the motif, varied
 * (moved to the chord, turned upside down, played backwards, one note
 * changed, slowed), with rests after it, sometimes a low string under it,
 * a held pad, or a second instrument answering its last notes. Notes drop
 * out now and then, and more of them as the flood comes. The last phrase
 * comes home to the key note and the reverb rings out.
 *
 * Synthesis is float (the device has VFPv4), per voice:
 *   string: Karplus-Strong, a noise burst circulating in a delay line
 *           through a two-point average, tuned by a first-order allpass;
 *   mallet: three decaying sine resonators at wooden-bar partial ratios;
 *   flute:  a soft wavetable with delayed vibrato and band-passed breath;
 *   pad:    the flute's table, two detuned oscillators, slow swell.
 * A four-comb, two-allpass-per-side reverb gives it room. */
#include "music.h"

#include <stdbool.h>
#include <stddef.h>

#define MRATE_F      48000.0f
#define MRATE        48000
#define MUS_VOICES   8
#define MUS_CHUNK    1024   /* the mixer's chunk */
#define STR_MAX      1024   /* string delay line: lowest note ~47 Hz */
#define SINE_BITS    10
#define SINE_N       (1 << SINE_BITS)
#define MAX_EVENTS   48
#define MOTIF_MAX    6
#define PROG_LEN     4

/* Pacing. */
#define PIECE_MIN_S  40     /* TUNE: a piece's length, before its closing phrase */
#define PIECE_MAX_S  80     /* TUNE */
#define GAP_MIN_S    120    /* TUNE: silence between pieces */
#define GAP_MAX_S    300    /* TUNE */
#define FIRST_MIN_S  20     /* TUNE: the first piece after start-up */
#define FIRST_MAX_S  45     /* TUNE */
#define EBB_MIN_S    15     /* TUNE: a piece after the flood silenced one, once the tide turns */
#define EBB_MAX_S    45     /* TUNE */
#define TAIL_S       8      /* the reverb and the last string ringing out */
#define HOLD_RETRY_S 3      /* a start held by the flood tries again this often */

/* The flood. What the score gives way to is PRESSURE, 0..100: the greater of
 * the roar it can hear and the tide it cannot. The roar is loud only where a
 * channel is filling (alerts.c), so on open flats the second term is the
 * whole of it -- the water comes in silence and the music must still go.
 * These sit above the roar's early murmur: the music thins as the build
 * starts, not as the warning does, and is gone before the water is. */
#define PRESS_THIN   30     /* TUNE: pressure at which the music begins to thin and fade */
#define PRESS_OUT    65     /* TUNE: pressure at which it is gone */
#define PRESS_START  22     /* TUNE: no piece starts above this */
/* Time-to-arrival, in ticks, mapped to that same pressure: the water has
 * started for his own ground at TIDE_FAR_T and has it at TIDE_NEAR_T.
 *
 * TIDE_FAR_T sits INSIDE the range flood.c can report, not above it. The
 * look-ahead only sees six band steps, so an estimate for his own ground
 * hardly ever exceeds about 2000 ticks; a far point above that turns the
 * ramp into a switch that trips the moment an estimate exists at all. At 1x
 * the score begins to thin about 65 s before the water is on him and is gone
 * by about 40 s. */
#define TIDE_FAR_T   1800   /* TUNE: ticks */
#define TIDE_NEAR_T  250    /* TUNE: ticks */
#define DROP_HOLD_S  4      /* TUNE: faded out this long, the piece is abandoned */
#define FADE_S       3.0f   /* TUNE: seconds for a full flood fade, either way */
#define RISING_THIN  0.15f  /* TUNE: a rising tide makes every piece a little sparser */

/* Mix. */
#define MUSIC_LEVEL  0.55f  /* TUNE: bus scale at volume 100 */
#define DUCK_TO      0.35f  /* TUNE: under a shout or an alarm */
/* The duck is the fastest gain change in the mixer, so it is the one that
 * can jolt. At 0.15 s the score lost 9 dB in under a tenth of a second,
 * which is heard as the music being snatched away rather than stepping back;
 * 0.40 s is still fully down a fifth of a second into a shout. */
#define DUCK_DOWN_S  0.40f  /* TUNE */
#define DUCK_UP_S    1.5f
/* MUSIC ON/OFF: the switch used to land inside one 21 ms block, which cuts a
 * sustained string mid-note. */
#define VOL_S        0.45f  /* TUNE: seconds for a full swing of the volume */
#define REV_IN       0.12f  /* TUNE: reverb input scale (the combs add up) */
#define REV_FB       0.84f  /* TUNE: comb feedback: about a 2.5 s tail */
#define REV_DAMP     0.40f  /* TUNE: high loss in the tail */
#define REV_WET      0.55f  /* TUNE */
#define ANTI_DENORM  1e-18f

enum { MV_STRING = 0, MV_MALLET, MV_FLUTE, MV_PAD, MV_KINDS };
enum { MS_WAIT = 0, MS_PLAY, MS_TAIL };

static const char *const k_kind_name[MV_KINDS] = {"string", "mallet", "flute", "pad"};

typedef struct {
    int      kind;
    bool     live;
    uint32_t age;      /* samples since note-on */
    uint32_t life;     /* samples: hold for wind, hard end for struck */
    float    gl, gr, gs; /* left, right, reverb send */
    /* string */
    float    line[STR_MAX];
    int      n, pos;
    float    last, apc, apx1, apy1, fb;
    /* mallet */
    float    a1[3], a2[3], y1[3], y2[3];
    int      parts;
    /* flute and pad */
    uint32_t ph, ph2, inc, inc2, lph, linc;
    float    env, att, rel, breath, sv_lp, sv_bp, sv_f;
    float    incf;
    uint32_t vib_in;   /* samples to full vibrato */
} mvoice_t;

typedef struct {
    uint64_t at;
    int      kind;
    int      note;     /* MIDI */
    float    vel;
    uint32_t dur;      /* samples; wind voices */
    float    pan;
} mev_t;

typedef struct {
    int   root;              /* MIDI of degree 0 in the lead's octave */
    int   mode;
    int   step;              /* samples per step (an eighth) */
    int   lead, answer;
    bool  pad, bass;
    int   motif_deg[MOTIF_MAX];
    int   motif_dur[MOTIF_MAX];
    int   motif_n;
    int   prog[PROG_LEN];
    float pan;
    uint64_t start, end;     /* the closing phrase begins after `end` */
} piece_t;

static const int k_mode[3][7] = {
    {0, 2, 3, 5, 7, 8, 10},  /* aeolian */
    {0, 2, 3, 5, 7, 9, 10},  /* dorian */
    {0, 1, 3, 5, 7, 8, 10},  /* phrygian */
};
static const char *const k_mode_name[3] = {"aeolian", "dorian", "phrygian"};
static const char *const k_note_name[12] = {"C", "C#", "D", "Eb", "E", "F",
                                            "F#", "G", "Ab", "A", "Bb", "B"};
static const int k_roots[5] = {55, 57, 60, 62, 64}; /* G3 A3 C4 D4 E4: TUNE */
/* Chord walks, as scale degrees: i VI iv v and relatives. */
static const int k_prog[5][PROG_LEN] = {
    {0, 5, 3, 4}, {0, 6, 5, 4}, {0, 3, 0, 5}, {0, 5, 6, 0}, {0, 2, 5, 3},
};
static const float k_semi[12] = {1.0f,        1.05946309f, 1.12246205f, 1.18920712f,
                                 1.25992105f, 1.33483985f, 1.41421356f, 1.49830708f,
                                 1.58740105f, 1.68179283f, 1.78179744f, 1.88774863f};

static mvoice_t s_v[MUS_VOICES];
static mev_t    s_ev[MAX_EVENTS];
static int      s_evn;
static piece_t  s_p;
static int      s_state;
static int      s_phrase;
static uint64_t s_phrase_t;
static uint64_t s_now;
static uint64_t s_next_start;
static uint64_t s_tail_end;
static uint64_t s_quiet_since;
static bool     s_flood_cut;   /* the flood silenced or held a piece */
static int      s_press;       /* 0..100: the danger the score gives way to */
static int      s_rising;
static int      s_vol = MUSIC_VOL_DEFAULT;
static float    s_fade = 1.0f; /* flood fade, 0..1 */
static float    s_duck = 1.0f;
static float    s_vgain = (float)MUSIC_VOL_DEFAULT / 100.0f; /* volume, glided */
static float    s_gain;        /* last bus gain applied */
static uint32_t s_rng = 0x6d2b79f5u;
static uint32_t s_pieces;
static char     s_desc[96];
static bool     s_ready;

static float s_sine[SINE_N + 1];
static float s_flute[SINE_N + 1];
static float s_l[MUS_CHUNK];
static float s_r[MUS_CHUNK];
static float s_snd[MUS_CHUNK];

/* Reverb (Schroeder/Freeverb shape). */
#define C0 1557
#define C1 1617
#define C2 1491
#define C3 1422
#define AL0 556
#define AL1 441
#define AR0 579
#define AR1 464
static float s_c0[C0], s_c1[C1], s_c2[C2], s_c3[C3];
static float s_al0[AL0], s_al1[AL1], s_ar0[AR0], s_ar1[AR1];
static int   s_ci[4], s_ai[4];
static float s_cf[4];

/* ------------------------------------------------------------ helpers -- */

static uint32_t rng(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static int rnd(int n)
{
    return n <= 1 ? 0 : (int)(rng() % (uint32_t)n);
}

static float rndf(void)
{
    return (float)(rng() >> 8) / 16777216.0f;
}

static int rnd_range(int lo, int hi)
{
    return lo + rnd(hi - lo + 1);
}

static float noise(void)
{
    return (2.0f * rndf()) - 1.0f;
}

static float clampf(float v, float lo, float hi)
{
    if (v < lo) {
        return lo;
    }
    return v > hi ? hi : v;
}

/* sin(2*pi*t), as in sfx.c: a folded Taylor series. Only at init and
 * note-on. */
static float sin_turns(float turns)
{
    float x = turns - (float)(int)turns;
    float sign = 1.0f;
    if (x < 0.0f) {
        x += 1.0f;
    }
    if (x >= 0.5f) {
        x -= 0.5f;
        sign = -1.0f;
    }
    if (x > 0.25f) {
        x = 0.5f - x;
    }
    const float z  = x * 6.28318531f;
    const float z2 = z * z;
    const float r  = 1.0f - ((z2 / 72.0f) * (1.0f - (z2 / 110.0f)));
    const float q  = 1.0f - ((z2 / 20.0f) * (1.0f - ((z2 / 42.0f) * r)));
    return sign * z * (1.0f - ((z2 / 6.0f) * q));
}

/* e^x for x in [-1, 0]: halve until small, series, square back. */
static float exp_neg(float x)
{
    int k = 0;
    while (x < -0.05f && k < 8) {
        x *= 0.5f;
        k++;
    }
    float y = 1.0f + (x * (1.0f + ((x / 2.0f) * (1.0f + ((x / 3.0f) * (1.0f + (x / 4.0f)))))));
    for (int i = 0; i < k; i++) {
        y *= y;
    }
    return y;
}

/* Per-sample factor for a decay to 1/e over tau seconds. */
static float decay(float tau_s)
{
    return exp_neg(-1.0f / (tau_s * MRATE_F));
}

static float midi_hz(int m)
{
    const int n = m + 120 - 69; /* m >= 0 */
    float f = 440.0f * k_semi[n % 12];
    int oct = (n / 12) - 10;
    for (int i = 0; i < 10 && oct > 0; i++, oct--) {
        f *= 2.0f;
    }
    for (int i = 0; i < 10 && oct < 0; i++, oct++) {
        f *= 0.5f;
    }
    return f;
}

static int deg_midi(int deg)
{
    const int o = deg >= 0 ? deg / 7 : -((6 - deg) / 7);
    return s_p.root + (12 * o) + k_mode[s_p.mode][deg - (7 * o)];
}

static uint64_t secs(int s)
{
    return (uint64_t)s * (uint64_t)MRATE;
}

/* ------------------------------------------------------------- voices -- */

static int voice_alloc(void)
{
    int oldest = 0;
    for (int i = 0; i < MUS_VOICES; i++) {
        if (!s_v[i].live) {
            return i;
        }
        if (s_v[i].age > s_v[oldest].age) {
            oldest = i;
        }
    }
    return oldest;
}

static void set_pan(mvoice_t *v, float gain, float pan, float send)
{
    /* Constant-ish power: near centre both sides are ~0.7. */
    const float p = clampf(pan, -1.0f, 1.0f);
    v->gl = gain * (0.7f - (0.3f * p));
    v->gr = gain * (0.7f + (0.3f * p));
    v->gs = gain * send;
}

static void note_string(mvoice_t *v, float hz, float vel)
{
    const float d = (MRATE_F / hz) - 0.5f; /* the average adds half a sample */
    int n = (int)d;
    float frac = d - (float)n;
    if (frac < 0.1f) {
        n--;
        frac += 1.0f;
    }
    n = n < 8 ? 8 : (n > STR_MAX ? STR_MAX : n);
    v->n = n;
    v->pos = 0;
    v->apc = (1.0f - frac) / (1.0f + frac);
    v->apx1 = v->apy1 = 0.0f;
    v->last = 0.0f;
    /* Soft pluck: low-passed noise, brighter when played harder; the mean is
     * taken out so the string carries no offset. */
    const float k = 0.25f + (0.35f * vel);
    float lp = 0.0f;
    float mean = 0.0f;
    for (int i = 0; i < n; i++) {
        lp += k * (noise() - lp);
        v->line[i] = lp;
        mean += lp;
    }
    mean /= (float)n;
    for (int i = 0; i < n; i++) {
        v->line[i] = (v->line[i] - mean) * 2.2f;
    }
    /* Ring time: low strings longer. Loss per period for -60 dB over t60. */
    const float t60 = clampf(2.4f - (hz / 400.0f), 0.8f, 2.4f);
    v->fb = exp_neg(-6.9f / (hz * t60));
    v->life = (uint32_t)(t60 * 1.2f * MRATE_F);
}

static void note_mallet(mvoice_t *v, float hz, float vel)
{
    /* A wooden bar's first partials (tuned-bar ratios, softened), each dying
     * faster than the one below it. */
    static const float ratio[3] = {1.0f, 3.93f, 9.2f};
    static const float amp[3]   = {1.0f, 0.28f, 0.07f};
    static const float tau[3]   = {0.85f, 0.22f, 0.06f};
    const float scale = clampf(300.0f / hz, 0.6f, 1.8f); /* low bars ring longer */
    v->parts = 0;
    for (int k = 0; k < 3; k++) {
        const float f = hz * ratio[k];
        if (f > 12000.0f) {
            break;
        }
        const float w = f / MRATE_F;
        const float r = decay(tau[k] * scale);
        v->a1[k] = 2.0f * r * sin_turns(w + 0.25f);
        v->a2[k] = r * r;
        v->y2[k] = 0.0f;
        v->y1[k] = amp[k] * (0.6f + (0.4f * vel)) * sin_turns(w);
        v->parts = k + 1;
    }
    v->life = (uint32_t)(tau[0] * scale * 7.0f * MRATE_F);
}

static void note_wind(mvoice_t *v, float hz, uint32_t dur, bool pad)
{
    v->incf = hz * (4294967296.0f / MRATE_F);
    v->inc = (uint32_t)v->incf;
    v->inc2 = (uint32_t)(v->incf * 1.0035f); /* ~6 cents: the pad beats slowly */
    v->ph = rng();
    v->ph2 = rng();
    v->lph = rng();
    v->linc = (uint32_t)((4.6f + rndf()) * (4294967296.0f / MRATE_F));
    v->env = 0.0f;
    v->att = pad ? decay(0.9f) : decay(0.12f);
    v->rel = pad ? decay(1.1f) : decay(0.35f);
    v->att = 1.0f - v->att; /* as a one-pole step toward 1 */
    v->rel = 1.0f - v->rel;
    v->breath = pad ? 0.0f : 0.06f;
    v->sv_lp = v->sv_bp = 0.0f;
    v->sv_f = clampf(2.0f * 3.14159265f * clampf(hz * 2.0f, 200.0f, 3000.0f) / MRATE_F, 0.0f,
                     0.9f);
    v->vib_in = (uint32_t)(0.6f * MRATE_F);
    v->life = dur;
}

static void note_on(const mev_t *e)
{
    mvoice_t *v = &s_v[voice_alloc()];
    const float hz = midi_hz(e->note);
    v->kind = e->kind;
    v->age = 0;
    v->live = true;
    switch (e->kind) {
    case MV_STRING:
        note_string(v, hz, e->vel);
        set_pan(v, 0.55f * e->vel, e->pan, 0.35f);
        break;
    case MV_MALLET:
        note_mallet(v, hz, e->vel);
        set_pan(v, 0.60f * e->vel, e->pan, 0.40f);
        break;
    case MV_FLUTE:
        note_wind(v, hz, e->dur, false);
        set_pan(v, 0.36f * e->vel, e->pan, 0.45f);
        break;
    default:
        note_wind(v, hz, e->dur, true);
        set_pan(v, 0.20f * e->vel, e->pan, 0.60f);
        break;
    }
}

static void add_out(const mvoice_t *v, int i, float y)
{
    s_l[i] += y * v->gl;
    s_r[i] += y * v->gr;
    s_snd[i] += y * v->gs;
}

static void run_string(mvoice_t *v, int frames)
{
    for (int i = 0; i < frames; i++) {
        const float y = v->line[v->pos];
        const float avg = 0.5f * (y + v->last);
        v->last = y;
        const float ap = (v->apc * avg) + v->apx1 - (v->apc * v->apy1);
        v->apx1 = avg;
        v->apy1 = ap + ANTI_DENORM;
        v->line[v->pos] = ap * v->fb;
        v->pos = v->pos + 1 >= v->n ? 0 : v->pos + 1;
        float g = 1.0f;
        const uint32_t left = v->life > v->age ? v->life - v->age : 0u;
        if (left < 4800u) { /* last 0.1 s: fade, so the cut is silent */
            g = (float)left / 4800.0f;
        }
        add_out(v, i, y * g);
        if (++v->age >= v->life) {
            v->live = false;
            return;
        }
    }
}

static void run_mallet(mvoice_t *v, int frames)
{
    for (int i = 0; i < frames; i++) {
        float y = 0.0f;
        for (int k = 0; k < v->parts; k++) {
            const float s = (v->a1[k] * v->y1[k]) - (v->a2[k] * v->y2[k]);
            v->y2[k] = v->y1[k];
            v->y1[k] = s + ANTI_DENORM;
            y += s;
        }
        add_out(v, i, y);
        if (++v->age >= v->life) {
            v->live = false;
            return;
        }
    }
}

static float table(const float *t, uint32_t ph)
{
    const uint32_t idx = ph >> (32 - SINE_BITS);
    const float frac = (float)((ph >> (32 - SINE_BITS - 8)) & 255u) / 256.0f;
    return t[idx] + ((t[idx + 1u] - t[idx]) * frac);
}

static void run_wind(mvoice_t *v, int frames)
{
    const bool pad = v->kind == MV_PAD;
    uint32_t inc = v->inc;
    uint32_t inc2 = v->inc2;
    for (int i = 0; i < frames; i++) {
        if ((v->age & 31u) == 0u) { /* vibrato, slow enough to update in steps */
            const float in = v->age >= v->vib_in ? 1.0f : (float)v->age / (float)v->vib_in;
            const float depth = pad ? 0.0015f : 0.0035f;
            const float m = 1.0f + (depth * in * table(s_sine, v->lph));
            inc = (uint32_t)(v->incf * m);
            inc2 = (uint32_t)(v->incf * 1.0035f * m);
            v->lph += v->linc * 32u;
        }
        if (v->age < v->life) {
            v->env += v->att * (1.0f - v->env);
        } else {
            v->env -= v->rel * v->env;
        }
        float y = table(s_flute, v->ph);
        v->ph += inc;
        if (pad) {
            y = 0.5f * (y + table(s_flute, v->ph2));
            v->ph2 += inc2;
        } else {
            /* Breath: noise through a state-variable band-pass near the
             * note, stronger in the first moments (the chiff). */
            const float hp = noise() - v->sv_lp - (0.3f * v->sv_bp);
            v->sv_bp += v->sv_f * hp;
            v->sv_lp += v->sv_f * v->sv_bp;
            const float chiff = v->age < 4000u ? 2.0f : 1.0f;
            y += v->breath * chiff * 0.3f * v->sv_bp;
        }
        add_out(v, i, y * v->env);
        v->age++;
        if (v->age > v->life && v->env < 0.0005f) {
            v->live = false;
            return;
        }
    }
}

/* ------------------------------------------------------------- reverb -- */

static float comb(float *buf, int len, int k, float in)
{
    const float out = buf[s_ci[k]];
    s_cf[k] = (out * (1.0f - REV_DAMP)) + (s_cf[k] * REV_DAMP) + ANTI_DENORM;
    buf[s_ci[k]] = in + (s_cf[k] * REV_FB);
    s_ci[k] = s_ci[k] + 1 >= len ? 0 : s_ci[k] + 1;
    return out;
}

static float allpass(float *buf, int len, int k, float in)
{
    const float b = buf[s_ai[k]];
    buf[s_ai[k]] = in + (b * 0.5f);
    s_ai[k] = s_ai[k] + 1 >= len ? 0 : s_ai[k] + 1;
    return b - in;
}

static void run_reverb(int frames)
{
    for (int i = 0; i < frames; i++) {
        const float in = s_snd[i] * REV_IN;
        const float c = comb(s_c0, C0, 0, in) + comb(s_c1, C1, 1, in) + comb(s_c2, C2, 2, in) +
                        comb(s_c3, C3, 3, in);
        const float l = allpass(s_al1, AL1, 1, allpass(s_al0, AL0, 0, c));
        const float r = allpass(s_ar1, AR1, 3, allpass(s_ar0, AR0, 2, c));
        s_l[i] += l * REV_WET;
        s_r[i] += r * REV_WET;
    }
}

static void reverb_clear(void)
{
    float *const bufs[8] = {s_c0, s_c1, s_c2, s_c3, s_al0, s_al1, s_ar0, s_ar1};
    const int lens[8] = {C0, C1, C2, C3, AL0, AL1, AR0, AR1};
    for (int b = 0; b < 8; b++) {
        for (int i = 0; i < lens[b]; i++) {
            bufs[b][i] = 0.0f;
        }
    }
    for (int k = 0; k < 4; k++) {
        s_ci[k] = s_ai[k] = 0;
        s_cf[k] = 0.0f;
    }
}

/* ----------------------------------------------------------- composer -- */

static void push(uint64_t at, int kind, int note, float vel, uint32_t dur, float pan)
{
    if (s_evn >= MAX_EVENTS || note < 24 || note > 96) {
        return;
    }
    mev_t *e = &s_ev[s_evn++];
    e->at = at;
    e->kind = kind;
    e->note = note;
    e->vel = clampf(vel, 0.1f, 1.0f);
    e->dur = dur;
    e->pan = pan;
}

static void new_motif(void)
{
    static const int moves[8] = {-2, -1, -1, 1, 1, 2, 3, -3};
    static const int durs[7] = {1, 1, 2, 2, 2, 3, 4};
    s_p.motif_n = rnd_range(3, 5);
    int d = rnd(3) * 2; /* start on 1, 3 or 5 */
    for (int k = 0; k < s_p.motif_n; k++) {
        s_p.motif_deg[k] = d;
        s_p.motif_dur[k] = durs[rnd(7)];
        d += moves[rnd(8)];
        d = d < -2 ? -2 + rnd(2) : (d > 8 ? 8 - rnd(2) : d);
    }
    s_p.motif_dur[s_p.motif_n - 1] = rnd_range(3, 4); /* a phrase ends on a held note */
}

static void describe(void)
{
    static const char digits[] = "0123456789";
    const char *parts[12];
    int np = 0;
    char num[4];
    const int len = (int)((s_p.end - s_p.start) / (uint64_t)MRATE);
    const int bpm = (60 * MRATE) / (2 * s_p.step);
    parts[np++] = k_note_name[s_p.root % 12];
    parts[np++] = " ";
    parts[np++] = k_mode_name[s_p.mode];
    parts[np++] = ", lead ";
    parts[np++] = k_kind_name[s_p.lead];
    parts[np++] = ", answer ";
    parts[np++] = k_kind_name[s_p.answer];
    parts[np++] = s_p.pad ? ", pad" : "";
    parts[np++] = s_p.bass ? ", bass" : "";
    parts[np++] = ", bpm ";
    num[0] = digits[(bpm / 10) % 10];
    num[1] = digits[bpm % 10];
    num[2] = '\0';
    parts[np++] = num;
    parts[np++] = len > 60 ? ", long" : ", short";
    size_t o = 0;
    for (int k = 0; k < np; k++) {
        for (const char *c = parts[k]; *c != '\0' && o + 1u < sizeof s_desc; c++) {
            s_desc[o++] = *c;
        }
    }
    s_desc[o] = '\0';
}

static void start_piece(void)
{
    s_p.root = k_roots[rnd(5)];
    const int m = rnd(10);
    s_p.mode = m < 5 ? 0 : (m < 9 ? 1 : 2);
    const int bpm = rnd_range(50, 66);
    s_p.step = (MRATE * 60) / (bpm * 2);
    static const int leads[10] = {MV_STRING, MV_STRING, MV_STRING, MV_STRING, MV_MALLET,
                                  MV_MALLET, MV_MALLET, MV_FLUTE,  MV_FLUTE,  MV_FLUTE};
    s_p.lead = leads[rnd(10)];
    s_p.answer = s_p.lead == MV_FLUTE ? (rnd(2) != 0 ? MV_STRING : MV_MALLET)
                                      : (rnd(2) != 0 ? MV_FLUTE
                                                     : (s_p.lead == MV_STRING ? MV_MALLET
                                                                              : MV_STRING));
    s_p.pad = rnd(10) < 6;
    s_p.bass = rnd(10) < 6;
    s_p.pan = (rndf() - 0.5f) * 0.5f;
    const int pr = rnd(5);
    for (int k = 0; k < PROG_LEN; k++) {
        s_p.prog[k] = k_prog[pr][k];
    }
    new_motif();
    s_p.start = s_now;
    s_p.end = s_now + secs(rnd_range(PIECE_MIN_S, PIECE_MAX_S));
    s_phrase = 0;
    s_phrase_t = s_now + (uint64_t)(MRATE / 2);
    s_evn = 0;
    s_state = MS_PLAY;
    s_flood_cut = false;
    s_quiet_since = s_now;
    s_pieces++;
    describe();
}

static float thinness(void)
{
    float t = (float)(s_press - PRESS_THIN) / (float)(PRESS_OUT - PRESS_THIN);
    t = clampf(t, 0.0f, 1.0f);
    return clampf(t + (s_rising != 0 ? RISING_THIN : 0.0f), 0.0f, 1.0f);
}

/* One phrase from s_phrase_t: chord support, the motif varied, perhaps an
 * answer, then a rest. The closing phrase resolves and ends the piece. */
static void compose_phrase(void)
{
    const uint64_t step = (uint64_t)s_p.step;
    const float thin = thinness();
    const bool last = s_phrase_t >= s_p.end;
    const int chord = last ? 0 : s_p.prog[s_phrase % PROG_LEN];
    uint64_t t = s_phrase_t;
    int deg[MOTIF_MAX + 1];
    int dur[MOTIF_MAX + 1];
    int n = s_p.motif_n;

    for (int k = 0; k < n; k++) {
        deg[k] = s_p.motif_deg[k];
        dur[k] = s_p.motif_dur[k];
    }
    /* Vary the motif. */
    const int form = s_phrase == 0 ? 0 : rnd(10);
    if (form < 3) {
        /* as it is */
    } else if (form < 5) { /* moved to the chord */
        const int sh = chord > 4 ? chord - 7 : chord;
        for (int k = 0; k < n; k++) {
            deg[k] += sh;
        }
    } else if (form < 6) { /* upside down about its first note */
        for (int k = 1; k < n; k++) {
            deg[k] = (2 * deg[0]) - deg[k];
        }
    } else if (form < 7) { /* backwards, still ending long */
        for (int k = 0; k < n / 2; k++) {
            const int a = deg[k];
            deg[k] = deg[n - 1 - k];
            deg[n - 1 - k] = a;
        }
    } else { /* one note moved a step or two */
        const int k = 1 + rnd(n - 1);
        deg[k] += rnd(2) != 0 ? rnd_range(1, 2) : -rnd_range(1, 2);
    }
    if (s_phrase > 0 && rnd(5) == 0) { /* slower, once */
        for (int k = 0; k < n; k++) {
            dur[k] *= 2;
        }
    }
    if (last) { /* home: the key note, held */
        deg[n - 1] = rnd(3) == 0 ? 4 : 0;
        if (deg[n - 1] == 4 && n < MOTIF_MAX + 1) {
            deg[n] = 0;
            dur[n] = 6;
            n++;
        }
        dur[n - 1] = 6;
    }
    for (int k = 0; k < n; k++) {
        deg[k] = deg[k] < -4 ? deg[k] + 7 : (deg[k] > 10 ? deg[k] - 7 : deg[k]);
    }
    /* Length of the phrase, for the held support. */
    uint64_t span = 0;
    for (int k = 0; k < n; k++) {
        span += (uint64_t)dur[k] * step;
    }
    /* Support: a low string on the chord's root; a pad holding it. The pad
     * waits a little in the first phrase so the piece opens on it alone. */
    uint64_t lead_at = t;
    if (s_p.pad && rndf() >= thin * 1.5f) {
        const uint32_t hold = (uint32_t)(span + (3u * step));
        push(t, MV_PAD, deg_midi(chord - 7), 0.8f, hold, -s_p.pan);
        if (rnd(2) != 0) {
            push(t + (step / 2u), MV_PAD, deg_midi(chord - 3), 0.6f, hold, s_p.pan);
        }
        if (s_phrase == 0) {
            lead_at += (uint64_t)rnd_range(3, 5) * step;
        }
    }
    if (s_p.bass && rndf() >= thin * 1.5f && (last || rnd(4) != 0)) {
        push(lead_at, MV_STRING, deg_midi(chord - 14), 0.55f, 0u, 0.0f);
    }
    /* The melody, with a human hand: a little early or late, a little
     * louder or softer, and now and then a note left out. */
    uint64_t tt = lead_at;
    for (int k = 0; k < n; k++) {
        const bool keep = k == 0 || k == n - 1 || rndf() >= 0.08f + (thin * 0.6f);
        if (keep) {
            const uint64_t jit = (uint64_t)rnd(MRATE / 40);
            const float vel = (k == 0 ? 0.85f : 0.7f) + (0.15f * (rndf() - 0.5f));
            push(tt + jit, s_p.lead, deg_midi(deg[k]), vel,
                 (uint32_t)(((uint64_t)dur[k] * step * 9u) / 10u), s_p.pan);
        }
        tt += (uint64_t)dur[k] * step;
    }
    /* An answer: the last notes again, lower, on the other instrument. */
    if (!last && n >= 2 && rnd(3) == 0 && thin < 0.4f) {
        tt += step;
        for (int k = n - 2; k < n; k++) {
            push(tt, s_p.answer, deg_midi(deg[k] - 7), 0.6f, (uint32_t)(2u * step * 9u / 10u),
                 -s_p.pan);
            tt += 2u * step;
        }
    }
    /* Sometimes the motif grows a new shape for the rest of the piece. */
    if (s_phrase > 1 && rnd(4) == 0) {
        const int k = rnd(s_p.motif_n);
        s_p.motif_deg[k] += rnd(2) != 0 ? 1 : -1;
    }
    const int rest = rnd_range(2, 6) + (int)(thin * 6.0f);
    s_phrase_t = tt + ((uint64_t)rest * step);
    s_phrase++;
    if (last) {
        s_state = MS_TAIL;
        s_tail_end = tt + secs(TAIL_S);
    }
}

static void fire_due(void)
{
    for (int i = 0; i < s_evn;) {
        if (s_ev[i].at <= s_now) {
            note_on(&s_ev[i]);
            s_ev[i] = s_ev[--s_evn];
        } else {
            i++;
        }
    }
}

static uint64_t next_event(void)
{
    uint64_t t = UINT64_MAX;
    for (int i = 0; i < s_evn; i++) {
        t = s_ev[i].at < t ? s_ev[i].at : t;
    }
    return t;
}

static bool any_live(void)
{
    for (int i = 0; i < MUS_VOICES; i++) {
        if (s_v[i].live) {
            return true;
        }
    }
    return false;
}

static void schedule_gap(int lo, int hi)
{
    s_next_start = s_now + secs(rnd_range(lo, hi));
}

/* The piece's life: start when due (unless the flood is up), compose while
 * playing, abandon it if the flood has faded it out, rest after. */
static void pace(void)
{
    switch (s_state) {
    case MS_WAIT:
        if (s_press > PRESS_START) {
            s_flood_cut = true; /* the flood holds the stage; the ebb gives it back */
        }
        if (s_now >= s_next_start) {
            if (s_press > PRESS_START) {
                s_flood_cut = true;
                s_next_start = s_now + secs(HOLD_RETRY_S);
            } else {
                start_piece();
            }
        }
        break;
    case MS_PLAY:
        if (s_evn == 0 && s_now + (uint64_t)s_p.step >= s_phrase_t) {
            compose_phrase();
        }
        break;
    default:
        if (s_now >= s_tail_end && s_evn == 0) {
            s_state = MS_WAIT;
            schedule_gap(GAP_MIN_S, GAP_MAX_S);
        }
        break;
    }
    if (s_state != MS_WAIT) {
        if (s_fade > 0.01f) {
            s_quiet_since = s_now;
        } else if (s_now - s_quiet_since >= secs(DROP_HOLD_S)) {
            /* The flood has it: stop, and come back on the ebb. */
            s_evn = 0;
            for (int i = 0; i < MUS_VOICES; i++) {
                s_v[i].live = false;
            }
            reverb_clear();
            s_state = MS_WAIT;
            s_flood_cut = true;
            schedule_gap(GAP_MIN_S, GAP_MAX_S);
        }
    }
}

/* --------------------------------------------------------------- API -- */

void music_init(void)
{
    if (!s_ready) {
        for (int i = 0; i <= SINE_N; i++) {
            const float t = (float)i / (float)SINE_N;
            s_sine[i] = sin_turns(t);
            /* Mostly fundamental, a little octave and twelfth: soft and
             * hollow, like a low wooden flute. */
            s_flute[i] = (0.86f * sin_turns(t)) + (0.10f * sin_turns(2.0f * t)) +
                         (0.04f * sin_turns(3.0f * t));
        }
        s_ready = true;
    }
    for (int i = 0; i < MUS_VOICES; i++) {
        s_v[i].live = false;
    }
    reverb_clear();
    s_evn = 0;
    s_now = 0;
    s_state = MS_WAIT;
    s_fade = 1.0f;
    s_duck = 1.0f;
    s_vgain = (float)s_vol / 100.0f;
    s_gain = 0.0f;
    s_press = 0;
    s_rising = 0;
    s_flood_cut = false;
    s_pieces = 0;
    s_desc[0] = '\0';
    schedule_gap(FIRST_MIN_S, FIRST_MAX_S);
}

void music_seed(uint32_t seed)
{
    s_rng = seed != 0u ? seed : 0x6d2b79f5u;
    for (int i = 0; i < 4; i++) {
        (void)rng();
    }
    if (s_state == MS_WAIT) {
        schedule_gap(FIRST_MIN_S, FIRST_MAX_S);
    }
}

/* The tide's own menace, 0..100, from how long until it reaches his ground.
 * Heard or not, this is the water closing in, so it drives the score by
 * itself when the flats take him in silence. */
static int tide_press(int rising, int eta)
{
    if (rising == 0 || eta < 0) {
        return 0;
    }
    if (eta <= TIDE_NEAR_T) {
        return 100;
    }
    if (eta >= TIDE_FAR_T) {
        return 0;
    }
    return (100 * (TIDE_FAR_T - eta)) / (TIDE_FAR_T - TIDE_NEAR_T);
}

void music_set_flood(int roar, int rising, int arrive_eta)
{
    const int was = s_rising;
    const int r   = roar < 0 ? 0 : (roar > 100 ? 100 : roar);
    const int t   = tide_press(rising, arrive_eta);
    s_press = r > t ? r : t;
    s_rising = rising != 0 ? 1 : 0;
    /* The tide has turned: if the flood silenced the music, bring a piece
     * back soon instead of after the full silence. */
    if (was != 0 && s_rising == 0 && s_flood_cut && s_state == MS_WAIT) {
        s_next_start = s_now + secs(rnd_range(EBB_MIN_S, EBB_MAX_S));
        s_flood_cut = false;
    }
}

void music_set_volume(int vol)
{
    s_vol = vol < 0 ? 0 : (vol > 100 ? 100 : vol);
}

int music_volume(void)
{
    return s_vol;
}

void music_start_now(void)
{
    if (s_state == MS_WAIT) {
        s_next_start = s_now;
    }
}

int music_state(void)
{
    return s_state == MS_WAIT ? 0 : (s_state == MS_PLAY ? 1 : 2);
}

int music_flood_press(void)
{
    return s_press;
}

int music_gain_permille(void)
{
    return (int)((s_gain / MUSIC_LEVEL) * 1000.0f);
}

uint32_t music_pieces(void)
{
    return s_pieces;
}

const char *music_describe(void)
{
    return s_desc;
}

uint32_t music_ram_bytes(void)
{
    return (uint32_t)(sizeof s_v + sizeof s_ev + sizeof s_p + sizeof s_sine + sizeof s_flute +
                      sizeof s_l + sizeof s_r + sizeof s_snd + sizeof s_c0 + sizeof s_c1 +
                      sizeof s_c2 + sizeof s_c3 + sizeof s_al0 + sizeof s_al1 + sizeof s_ar0 +
                      sizeof s_ar1 + sizeof s_desc);
}

/* Fade and duck glide per block; the bus gain ramps across it. */
static float glide(float g, float target, float per_s, int frames)
{
    const float d = (float)frames / (per_s * MRATE_F);
    if (g < target) {
        return g + d > target ? target : g + d;
    }
    return g - d < target ? target : g - d;
}

static void render_block(int32_t *acc, int frames, float g0, float g1)
{
    for (int i = 0; i < frames; i++) {
        s_l[i] = s_r[i] = s_snd[i] = 0.0f;
    }
    for (int k = 0; k < MUS_VOICES; k++) {
        mvoice_t *v = &s_v[k];
        if (!v->live) {
            continue;
        }
        if (v->kind == MV_STRING) {
            run_string(v, frames);
        } else if (v->kind == MV_MALLET) {
            run_mallet(v, frames);
        } else {
            run_wind(v, frames);
        }
    }
    run_reverb(frames);
    const float scale = 32767.0f * 1024.0f;
    const float dg = (g1 - g0) / (float)frames;
    float g = g0;
    for (int i = 0; i < frames; i++) {
        acc[2 * i] += (int32_t)(s_l[i] * g * scale);
        acc[(2 * i) + 1] += (int32_t)(s_r[i] * g * scale);
        g += dg;
    }
}

void music_render(int32_t *acc, int frames, int duck)
{
    if (!s_ready || frames <= 0) {
        return;
    }
    frames = frames > MUS_CHUNK ? MUS_CHUNK : frames;
    /* Flood fade: full below PRESS_THIN, gone at PRESS_OUT. */
    const float fade_to =
        1.0f - clampf((float)(s_press - PRESS_THIN) / (float)(PRESS_OUT - PRESS_THIN), 0.0f, 1.0f);
    s_fade = glide(s_fade, fade_to, FADE_S, frames);
    s_duck = glide(s_duck, duck != 0 ? DUCK_TO : 1.0f, duck != 0 ? DUCK_DOWN_S : DUCK_UP_S,
                   frames);
    s_vgain = glide(s_vgain, (float)s_vol / 100.0f, VOL_S, frames);
    const float g1 = MUSIC_LEVEL * s_vgain * s_fade * s_duck;
    const float g0 = s_gain;
    s_gain = g1;
    if (s_vol == 0 && g0 <= 0.0f) {
        /* Off costs nothing: no piece plays, and one is due once it is on. */
        if (s_state != MS_WAIT) {
            s_evn = 0;
            for (int i = 0; i < MUS_VOICES; i++) {
                s_v[i].live = false;
            }
            reverb_clear();
            s_state = MS_WAIT;
            schedule_gap(FIRST_MIN_S, FIRST_MAX_S);
        }
        s_now += (uint64_t)frames;
        s_next_start = s_next_start > s_now ? s_next_start : s_now + secs(FIRST_MIN_S);
        return;
    }
    int done = 0;
    for (int guard = 0; done < frames && guard < 64; guard++) {
        pace();
        if (s_state == MS_WAIT && !any_live()) {
            /* Silence costs nothing. */
            s_now += (uint64_t)(frames - done);
            return;
        }
        fire_due();
        int n = frames - done;
        const uint64_t nx = next_event();
        if (nx != UINT64_MAX && nx > s_now && nx - s_now < (uint64_t)n) {
            n = (int)(nx - s_now);
        }
        const float a = g0 + ((g1 - g0) * (float)done / (float)frames);
        const float b = g0 + ((g1 - g0) * (float)(done + n) / (float)frames);
        render_block(&acc[2 * done], n, a, b);
        s_now += (uint64_t)n;
        done += n;
    }
}
