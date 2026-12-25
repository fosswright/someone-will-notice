/* Procedural sound effects.
 *
 * Every effect is additive synthesis (damped sine partials) plus filtered
 * noise, rendered once into a float scratch buffer, peak-normalised and stored
 * as int16. Float is fine here: this is not the deterministic sim. libm is
 * avoided so the device link line needs nothing new -- the few functions we
 * need (sin, a per-sample decay factor) are cheap polynomials below.
 *
 * The device speaker is tiny, so nothing here relies on energy below ~200 Hz
 * to be heard; low thumps are there for headphones and are always paired with
 * something higher. */
#include "sfx.h"

#include <stdbool.h>
#include <stddef.h>

#define RATE_F ((float)SFX_RATE)
#define MS(x)  (((x) * SFX_RATE) / 1000)

/* Lengths in samples. */
enum {
    LEN_BELL     = MS(4200),
    LEN_SPLASH   = MS(700),
    LEN_SHOUT    = SFX_SHOUT_STYLE == SHOUT_ORIGINAL ? MS(400) : MS(650),
    LEN_STEP_G   = MS(120),
    LEN_STEP_W   = MS(240),
    LEN_CHOP     = MS(320),
    LEN_MINE     = MS(380),
    LEN_BUILD    = MS(320),
    LEN_RALLY    = MS(1500),
    LEN_UI_MOVE  = MS(35),
    LEN_UI_OK    = MS(130),
    LEN_UI_BACK  = MS(130),
    LEN_SURF     = MS(8000), /* TUNE: loop period; two waves per loop */
    LEN_TIDE     = MS(5600), /* TUNE: long enough for the draw to steal in and still drain */
    LEN_ROAR     = MS(6000), /* TUNE: loop period; the surges repeat with it */
    LEN_GURGLE   = MS(900),
    LEN_DIG      = MS(560),
    LEN_CUT      = MS(220),
    LEN_RAKE     = MS(540),
    LEN_GATHER   = MS(300),
    LEN_WBED     = MS(5000), /* TUNE: loop period of the distant work */
    LEN_BIRDS    = MS(1400),
    LEN_WIND     = MS(6000), /* TUNE: loop period; the storm's own gusts ride over it */
    LEN_FIRE     = MS(3000), /* TUNE: loop period of the crackle */
    LEN_FIRE_OUT = MS(600),
    LEN_EAT      = MS(280),
    LEN_PUT      = MS(180),
    LEN_MAX      = LEN_SURF
};

/* Takes per effect. */
enum {
    VAR_SHOUT  = SFX_SHOUT_STYLE == SHOUT_VOICE ? 2 : 1,
    VAR_STEP_G = 4,
    VAR_STEP_W = 3,
    VAR_CHOP   = 3,
    VAR_BUILD  = 2,
    VAR_GURGLE = 2,
    VAR_DIG    = 5,
    VAR_CUT    = 2,
    VAR_RAKE   = 4,
    VAR_GATHER = 3,
    VAR_TIDE   = 2,
    VAR_BIRDS  = 3,
    LEN_POOL   = LEN_BELL + LEN_SPLASH + (LEN_SHOUT * VAR_SHOUT) +
                 (LEN_STEP_G * VAR_STEP_G) + (LEN_STEP_W * VAR_STEP_W) +
                 (LEN_CHOP * VAR_CHOP) + LEN_MINE + (LEN_BUILD * VAR_BUILD) + LEN_RALLY +
                 LEN_UI_MOVE + LEN_UI_OK + LEN_UI_BACK + LEN_SURF + (LEN_TIDE * VAR_TIDE) +
                 LEN_ROAR + (LEN_GURGLE * VAR_GURGLE) + (LEN_DIG * VAR_DIG) +
                 (LEN_CUT * VAR_CUT) + (LEN_RAKE * VAR_RAKE) + (LEN_GATHER * VAR_GATHER) +
                 LEN_WBED + (LEN_BIRDS * VAR_BIRDS) + LEN_WIND + LEN_FIRE + LEN_FIRE_OUT +
                 LEN_EAT + LEN_PUT
};

static const int k_len[SFX_COUNT] = {
    LEN_BELL, LEN_SPLASH, LEN_SHOUT, LEN_STEP_G, LEN_STEP_W, LEN_CHOP, LEN_MINE,
    LEN_BUILD, LEN_RALLY, LEN_UI_MOVE, LEN_UI_OK, LEN_UI_BACK, LEN_SURF, LEN_TIDE,
    LEN_ROAR, LEN_GURGLE, LEN_DIG, LEN_CUT, LEN_RAKE, LEN_GATHER, LEN_WBED,
    LEN_BIRDS, LEN_WIND, LEN_FIRE, LEN_FIRE_OUT, LEN_EAT, LEN_PUT,
};

static const int k_nvar[SFX_COUNT] = {
    1, 1, VAR_SHOUT, VAR_STEP_G, VAR_STEP_W, VAR_CHOP, 1, VAR_BUILD, 1, 1, 1, 1, 1, VAR_TIDE, 1,
    VAR_GURGLE, VAR_DIG, VAR_CUT, VAR_RAKE, VAR_GATHER, 1, VAR_BIRDS, 1, 1, 1, 1, 1,
};

/* Peak level of each effect after normalisation, as a fraction of full
 * scale. This is the loudness balance between effects; the mixer's per-play
 * volume sits on top. */
static const float k_peak[SFX_COUNT] = {
    0.89f, /* BELL: the loudest thing in the game, on purpose */
    0.58f, /* SPLASH: someone's foot going in, not an event */
    0.70f, /* SHOUT */
    0.32f, /* FOOTSTEP_GROUND: constant, so quiet */
    0.32f, /* FOOTSTEP_WATER */
    0.65f, /* CHOP */
    0.60f, /* MINE */
    0.50f, /* BUILD: heard often while the camp goes up */
    0.58f, /* RALLY: a swell, not a ping; it no longer has an edge to carry it */
    0.28f, /* UI_MOVE */
    0.38f, /* UI_OK */
    0.38f, /* UI_BACK */
    0.50f, /* SURF_LOOP: bed, sits under everything */
    0.55f, /* TIDE_TURN: the sea drawing back, and it sits in the bed, not over it */
    0.50f, /* FLOOD_ROAR: a bed like the surf; the mixer sets how loud */
    0.45f, /* GURGLE */
    0.60f, /* DIG */
    0.42f, /* CUT: crisp and bright, so it needs less to be heard */
    0.46f, /* RAKE: a long drag, so it carries without being loud */
    0.34f, /* GATHER: the softest of the work sounds, and heard at arm's length */
    0.50f, /* WORK_BED: a bed; the mixer sets how loud */
    0.60f, /* BIRDS_UP: news, but news from across the flats, not at his ear */
    0.50f, /* WIND_LOOP: a bed; the mixer sets how loud */
    0.50f, /* FIRE_LOOP: a bed; the mixer sets how loud */
    0.45f, /* FIRE_OUT */
    0.30f, /* EAT: at arm's length */
    0.34f, /* PUT_DOWN */
}; /* TUNE */

static const char *const k_name[SFX_COUNT] = {
    "BELL", "SPLASH", "SHOUT", "FOOTSTEP_GROUND", "FOOTSTEP_WATER", "CHOP",
    "MINE", "BUILD", "RALLY", "UI_MOVE", "UI_OK", "UI_BACK", "SURF_LOOP",
    "TIDE_TURN", "FLOOD_ROAR", "GURGLE", "DIG", "CUT", "RAKE", "GATHER",
    "WORK_BED", "BIRDS_UP", "WIND_LOOP", "FIRE_LOOP", "FIRE_OUT", "EAT", "PUT_DOWN",
};

static int16_t s_pool[LEN_POOL];
static int     s_off[SFX_COUNT][SFX_MAX_VARIANTS];
static float   s_work[LEN_MAX];
static bool    s_ready;

/* ------------------------------------------------------------ primitives -- */

/* sin(2*pi*turns). Folded to a quarter wave, then a Taylor
 * polynomial (to z^11): max error ~1e-7, far below 16-bit resolution. */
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

static float cos_turns(float turns)
{
    return sin_turns(turns + 0.25f);
}

/* Per-sample multiplier for an exponential decay with time constant tau:
 * exp(-1/(tau*rate)) by series, exact to float precision for tau >= 1 ms. */
static float decay_coef(float tau_s)
{
    const float x = 1.0f / (tau_s * RATE_F);
    return 1.0f - (x * (1.0f - ((x / 2.0f) * (1.0f - (x / 3.0f)))));
}

static uint32_t s_rng = 0x9e3779b9u;

static void rng_seed(uint32_t seed)
{
    s_rng = seed != 0u ? seed : 0x9e3779b9u;
}

/* White noise in [-1, 1). xorshift32: cheap and plenty for audio. */
static float noise(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return ((float)(s_rng >> 8) / 8388608.0f) - 1.0f;
}

static float ramp01(float x)
{
    if (x <= 0.0f) {
        return 0.0f;
    }
    return x >= 1.0f ? 1.0f : x;
}

static float smooth01(float x)
{
    const float t = ramp01(x);
    return t * t * (3.0f - (2.0f * t));
}

static float sec(int samples)
{
    return (float)samples / RATE_F;
}

static int at(float seconds)
{
    return (int)(seconds * RATE_F);
}

/* RBJ biquad, transposed direct form II. Coefficients can be changed
 * mid-stream (for sweeps) without resetting the state. */
typedef enum { BQ_LP, BQ_HP, BQ_BP } bq_type;

typedef struct {
    float b0, b1, b2, a1, a2;
    float z1, z2;
} biquad;

static void bq_set(biquad *f, bq_type type, float fc, float q)
{
    const float w  = fc / RATE_F;
    const float cs = cos_turns(w);
    const float al = sin_turns(w) / (2.0f * q);
    const float a0 = 1.0f + al;
    float b0;
    float b1;
    float b2;
    if (type == BQ_LP) {
        b0 = (1.0f - cs) / 2.0f;
        b1 = 1.0f - cs;
        b2 = b0;
    } else if (type == BQ_HP) {
        b0 = (1.0f + cs) / 2.0f;
        b1 = -(1.0f + cs);
        b2 = b0;
    } else {
        b0 = al;
        b1 = 0.0f;
        b2 = -al;
    }
    f->b0 = b0 / a0;
    f->b1 = b1 / a0;
    f->b2 = b2 / a0;
    f->a1 = (-2.0f * cs) / a0;
    f->a2 = (1.0f - al) / a0;
}

static void bq_init(biquad *f, bq_type type, float fc, float q)
{
    f->z1 = 0.0f;
    f->z2 = 0.0f;
    bq_set(f, type, fc, q);
}

static float bq_run(biquad *f, float x)
{
    const float y = (f->b0 * x) + f->z1;
    f->z1 = (f->b1 * x) - (f->a1 * y) + f->z2;
    f->z2 = (f->b2 * x) - (f->a2 * y);
    return y;
}

/* ------------------------------------------------------------ generators -- */

/* A damped sine partial: linear attack, then exponential decay. Stops once
 * it has decayed below audibility so long tails cost nothing.
 *
 * The sine is a rotating phasor (4 multiplies a sample) rather than a
 * polynomial per sample: the bell alone is sixteen partials over four
 * seconds, and this is what keeps start-up cheap on the device. */
typedef struct {
    float start_s;
    float freq;
    float amp;
    float tau_s;
    float attack_s;
} partial;

static void add_partial(float *w, int n, const partial *p)
{
    const float inc = p->freq / RATE_F;
    const float cw  = cos_turns(inc);
    const float sw  = sin_turns(inc);
    const float d   = decay_coef(p->tau_s);
    const int   atk = at(p->attack_s) + 1;
    float c   = 1.0f;
    float s   = 0.0f;
    float env = p->amp;
    int   i   = at(p->start_s);
    for (int k = 0; i < n && env > 1e-5f; i++, k++) {
        const float a = k < atk ? env * ((float)k / (float)atk) : env;
        w[i] += a * s;
        const float c2 = (c * cw) - (s * sw);
        s = (c * sw) + (s * cw);
        c = c2;
        if ((k & 1023) == 1023) {
            /* Rounding slowly changes the phasor's length; pull it back. */
            const float g = 1.5f - (0.5f * ((c * c) + (s * s)));
            c *= g;
            s *= g;
        }
        env *= d;
    }
}

/* A sine whose frequency glides linearly f0 -> f1 over glide_s: bubbles,
 * thumps that drop in pitch. */
typedef struct {
    float start_s;
    float f0;
    float f1;
    float glide_s;
    float amp;
    float tau_s;
} glide;

static void add_glide(float *w, int n, const glide *g)
{
    const float d   = decay_coef(g->tau_s);
    const int   atk = at(0.0008f) + 1;
    float ph  = 0.0f;
    float env = g->amp;
    int   i   = at(g->start_s);
    for (int k = 0; i < n && env > 1e-5f; i++, k++) {
        const float t = ramp01(sec(k) / g->glide_s);
        const float f = g->f0 + ((g->f1 - g->f0) * t);
        const float a = k < atk ? env * ((float)k / (float)atk) : env;
        w[i] += a * sin_turns(ph);
        ph += f / RATE_F;
        if (ph >= 1.0f) {
            ph -= 1.0f;
        }
        env *= d;
    }
}

/* Filtered noise burst. The filter's cutoff can sweep f0 -> f1 over
 * sweep_s; coefficients are refreshed every 32 samples, which is inaudible
 * and keeps the cost down. */
typedef struct {
    float    start_s;
    float    amp;
    float    attack_s;
    float    tau_s;
    bq_type  type;
    float    f0;
    float    f1;
    float    sweep_s;
    float    q;
    uint32_t seed;
} burst;

static void add_burst(float *w, int n, const burst *b)
{
    biquad f;
    const float d   = decay_coef(b->tau_s);
    const int   atk = at(b->attack_s) + 1;
    float env = b->amp;
    int   i   = at(b->start_s);
    rng_seed(b->seed);
    bq_init(&f, b->type, b->f0, b->q);
    for (int k = 0; i < n && env > 1e-5f; i++, k++) {
        if (b->f0 != b->f1 && (k & 31) == 0) {
            const float t = ramp01(sec(k) / b->sweep_s);
            bq_set(&f, b->type, b->f0 + ((b->f1 - b->f0) * t), b->q);
        }
        const float a = k < atk ? env * ((float)k / (float)atk) : env;
        w[i] += a * bq_run(&f, noise());
        env *= d;
    }
}

/* Band-limited sawtooth (polyBLEP): the buzzy source for the voice and the
 * horn, without the aliasing a naive ramp would fold back down. */
static float saw_blep(float ph, float inc)
{
    float v = (2.0f * ph) - 1.0f;
    if (ph < inc) {
        const float x = ph / inc;
        v -= (x + x) - (x * x) - 1.0f;
    } else if (ph > 1.0f - inc) {
        const float x = (ph - 1.0f) / inc;
        v -= (x * x) + x + x + 1.0f;
    }
    return v;
}

/* sqrt for x >= 0 by Newton's method; only used at init, on a few values. */
static float sqrt_pos(float x)
{
    float r = x > 1.0f ? x : 1.0f;
    if (x <= 0.0f) {
        return 0.0f;
    }
    for (int k = 0; k < 24; k++) {
        r = 0.5f * (r + (x / r));
    }
    return r;
}

/* Filter a whole buffer in place: rounds off an edge, or puts a sound at a
 * distance. */
static void filter_all(float *w, int n, bq_type type, float fc, float q)
{
    biquad f;
    bq_init(&f, type, fc, q);
    for (int i = 0; i < n; i++) {
        w[i] = bq_run(&f, w[i]);
    }
}

/* One reflection delay_s later at `gain`, as off a far bank. Runs backwards
 * so every tap reads the dry signal, not an earlier echo. */
static void add_echo(float *w, int n, float delay_s, float gain)
{
    const int d = at(delay_s);
    for (int i = n - 1; i >= d; i--) {
        w[i] += gain * w[i - d];
    }
}

/* A struck body. A short noise tap is rung through one resonator per mode of
 * the body, each with Q = pi * f * tau so it dies in its own time. All the
 * modes share one tap, so they read as one object rather than a chord. */
#define TAP_MAX MS(4)

typedef struct {
    float    start_s;
    float    tap_s;  /* excitation length, up to 4 ms */
    float    tap_lp; /* excitation lowpass: higher is a harder strike */
    uint32_t seed;
} impact;

static void add_modes(float *w, int n, const impact *st, const float *f,
                      const float *tau, const float *amp, int modes)
{
    float  tap[TAP_MAX];
    biquad lp;
    int    tl = at(st->tap_s);
    float  e2 = 0.0f;
    tl = tl < 1 ? 1 : (tl > TAP_MAX ? TAP_MAX : tl);
    rng_seed(st->seed);
    bq_init(&lp, BQ_LP, st->tap_lp, 0.7f);
    for (int i = 0; i < tl; i++) {
        /* A 0.25 ms rise, so even the hardest strike starts from silence. */
        const float rise = i < MS(1) / 4 ? (float)(4 * i) / (float)MS(1) : 1.0f;
        const float fall = 1.0f - ((float)i / (float)tl);
        tap[i] = bq_run(&lp, noise()) * rise * fall;
        e2 += tap[i] * tap[i];
    }
    /* Unit-energy tap, so tap length changes the colour, not the level. */
    const float norm = e2 > 0.0f ? 1.0f / sqrt_pos(e2) : 0.0f;
    const int   s0   = at(st->start_s);
    for (int m = 0; m < modes; m++) {
        biquad r;
        const float q   = 3.14159265f * f[m] * tau[m];
        const float g   = amp[m] * 2.0f * q * norm;
        const int   len = at(tau[m] * 9.0f) + tl; /* to about -78 dB */
        bq_init(&r, BQ_BP, f[m], q);
        for (int i = 0; i < len && s0 + i < n; i++) {
            w[s0 + i] += g * bq_run(&r, i < tl ? tap[i] : 0.0f);
        }
    }
}

/* Splinters: sparse random ticks through a bright band, thinning out over
 * len_s. `density` is ticks per 4096 samples at the start. */
static void add_crackle(float *w, int n, float start_s, float len_s, float amp,
                        float fc, float density, uint32_t seed)
{
    biquad f;
    const int s0  = at(start_s);
    const int len = at(len_s);
    rng_seed(seed);
    bq_init(&f, BQ_BP, fc, 2.5f);
    for (int i = 0; i < len + MS(10) && s0 + i < n; i++) {
        const float left = i < len ? 1.0f - ((float)i / (float)len) : 0.0f;
        const float r    = noise();
        float x = 0.0f;
        if ((float)(s_rng & 4095u) < density * left) {
            x = r * left;
        }
        w[s0 + i] += amp * bq_run(&f, x);
    }
}

/* --------------------------------------------------------------- effects -- */

/* A struck bell: the minor-third "tierce" and the non-integer upper partials
 * are what make it a bell and not a chime. The low partials come in pairs a
 * hertz apart, which is the slow beating of a real casting. Hum rings
 * longest, the high partials die first. */
static void synth_bell(float *w, int n, int var)
{
    (void)var;
    static const float ratio[] = {0.5f, 1.0f, 1.183f, 1.506f, 2.0f, 2.514f,
                                  2.662f, 3.011f, 4.166f, 5.433f, 6.796f, 8.215f};
    static const float amp[]   = {0.30f, 0.45f, 0.42f, 0.16f, 0.55f, 0.24f,
                                  0.18f, 0.20f, 0.12f, 0.08f, 0.06f, 0.04f};
    static const float tau[]   = {3.2f, 2.2f, 1.8f, 1.1f, 1.4f, 0.8f,
                                  0.7f, 0.55f, 0.32f, 0.2f, 0.13f, 0.09f};
    static const float beat[]  = {0.7f, 1.1f, 1.6f, 0.0f, 1.9f, 0.0f,
                                  0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    const float base = 440.0f; /* TUNE: prime; nominal is an octave up */
    for (size_t k = 0; k < sizeof ratio / sizeof ratio[0]; k++) {
        const float f = base * ratio[k];
        if (beat[k] > 0.0f) {
            const partial a = {0.0f, f, amp[k] * 0.6f, tau[k], 0.0005f};
            const partial b = {0.0f, f + beat[k], amp[k] * 0.4f, tau[k], 0.0005f};
            add_partial(w, n, &a);
            add_partial(w, n, &b);
        } else {
            const partial a = {0.0f, f, amp[k], tau[k], 0.0005f};
            add_partial(w, n, &a);
        }
    }
    /* The strike: a short bright clank of noise. */
    const burst strike = {0.0f, 0.35f, 0.0003f, 0.006f, BQ_BP, 3200.0f, 3200.0f,
                          1.0f, 1.2f, 0x5eed0001u};
    add_burst(w, n, &strike);
}

/* Wading into shallow water. Water pushed aside is a low, heavy sound, so
 * most of the energy is a dark displacement of noise at 150-600 Hz; a soft
 * "plash" rides on its front, and a short low-passed wash follows and dies
 * quickly. Almost nothing above 3 kHz: bright hiss reads as steam. No
 * pitched droplets either: they read as cartoon water. */
typedef struct {
    float    amp_plash; /* the front edge */
    float    tau_body;  /* how long the water keeps moving */
    float    t_wash;    /* when the wash comes back */
    float    tau_wash;
    float    atk;       /* how long the water takes to get moving */
    uint32_t seed;
} wade;

static void add_wade(float *w, int n, const wade *d)
{
    const burst body  = {0.0f, 1.0f, d->atk, d->tau_body, BQ_LP, 520.0f, 300.0f,
                         d->tau_body * 2.0f, 0.8f, d->seed};
    const burst plash = {0.002f, d->amp_plash, d->atk * 0.3f, 0.018f, BQ_BP, 900.0f, 650.0f,
                         0.03f, 0.8f, d->seed + 1u};
    const burst wash  = {d->t_wash, 0.32f, 0.03f, d->tau_wash, BQ_LP, 1100.0f, 450.0f,
                         d->tau_wash * 2.0f, 0.7f, d->seed + 2u};
    add_burst(w, n, &body);
    add_burst(w, n, &plash);
    add_burst(w, n, &wash);
    filter_all(w, n, BQ_LP, 1800.0f, 0.6f);
    filter_all(w, n, BQ_LP, 3000.0f, 0.6f);
    filter_all(w, n, BQ_HP, 90.0f, 0.7f);
}

/* A body going into the shallows: a deeper, longer wade. Its front is taken
 * in over 40 ms rather than 10: a leg entering water shoves a mass of
 * it, and mass does not start instantly. A 10 ms front on the loudest water
 * sound in the game was a slap. */
static void synth_splash(float *w, int n, int var)
{
    (void)var;
    const wade d = {0.4f, 0.11f, 0.07f, 0.12f, 0.040f, 0x5eed0030u};
    add_wade(w, n, &d);
}

/* Distance for the call-outs: a caller is always some way off across open
 * sand, so the top is rolled off, the boom below the voice is gone, and one
 * faint reflection trails it. */
static void far_away(float *w, int n, float lp)
{
    add_echo(w, n, 0.085f, 0.22f);
    add_echo(w, n, 0.21f, 0.08f);
    filter_all(w, n, BQ_LP, lp, 0.7f);
    filter_all(w, n, BQ_HP, 140.0f, 0.7f);
}

/* A slow random wander, about +/-1.5 %, a few times a second: the unsteady
 * pitch that makes a voice or a whistle sound held by a person. */
static float wander(float *state)
{
    *state = (0.999f * *state) + (0.0011f * noise());
    return 1.0f + *state;
}

/* A person calling "Ho!" (take 0) or "Hey!" (take 1) from across the flats.
 * An aspirated "h", then a band-limited saw tilted down so it is a voice and
 * not a buzz, with breath in it and an unsteady pitch, through four vowel
 * formants. The pitch lifts a little and then falls away, as a call does. */
static void synth_shout_voice(float *w, int n, int var)
{
    /* Formants (Hz) at the start and end of the vowel: "aw" -> "o" for Ho,
     * "e" -> "ee" for Hey. */
    static const float fa[2][4] = {{620.0f, 950.0f, 2450.0f, 3300.0f},
                                   {540.0f, 1800.0f, 2500.0f, 3400.0f}};
    static const float fb[2][4] = {{470.0f, 820.0f, 2400.0f, 3250.0f},
                                   {380.0f, 2200.0f, 2800.0f, 3500.0f}};
    static const float bw[4]    = {90.0f, 110.0f, 170.0f, 220.0f};
    /* Parallel formants: the upper ones get more gain to stand in for the
     * lift a real vocal tract gives them by stacking its resonances. */
    static const float ga[2][4] = {{1.0f, 1.1f, 0.7f, 0.3f},
                                   {1.0f, 2.4f, 1.4f, 0.5f}};
    static const float p_start[2] = {165.0f, 180.0f};
    static const float p_top[2]   = {195.0f, 215.0f};
    static const float p_end[2]   = {135.0f, 150.0f};
    static const float t_fall[2]  = {0.30f, 0.24f};
    const int   v     = var & 1;
    const float t_on  = 0.055f; /* voicing begins after the "h" */
    const float t_pk  = 0.14f;
    biquad fm[4];
    float  tilt = 0.0f;
    float  ph  = 0.0f;
    float  wob = 0.0f;
    rng_seed(0x5eed0200u + (uint32_t)v);
    for (int k = 0; k < 4; k++) {
        bq_init(&fm[k], BQ_BP, fa[v][k], fa[v][k] / bw[k]);
    }
    /* One pole at 450 Hz: with the saw's own slope, the -12 dB/oct of a
     * real glottis. Steeper and the voice goes dull; none and it buzzes. */
    const float tilt_a = 1.0f - decay_coef(1.0f / (6.2831853f * 450.0f));
    for (int i = 0; i < n; i++) {
        const float t = sec(i);
        float f0;
        if (t < t_pk) {
            f0 = p_start[v] + ((p_top[v] - p_start[v]) * smooth01((t - t_on) / (t_pk - t_on)));
        } else {
            f0 = p_top[v] + ((p_end[v] - p_top[v]) * smooth01((t - t_pk) / 0.32f));
        }
        f0 *= wander(&wob);
        if ((i & 63) == 0) {
            const float m = smooth01((t - 0.08f) / 0.25f);
            for (int k = 0; k < 4; k++) {
                const float fk = fa[v][k] + ((fb[v][k] - fa[v][k]) * m);
                bq_set(&fm[k], BQ_BP, fk, fk / bw[k]);
            }
        }
        const float inc = f0 / RATE_F;
        const float src = saw_blep(ph, inc);
        ph += inc;
        if (ph >= 1.0f) {
            ph -= 1.0f;
        }
        const float voiced = smooth01((t - t_on) / 0.04f) *
                             (1.0f - smooth01((t - t_fall[v]) / 0.2f));
        const float aspir  = smooth01(t / 0.03f) * (1.0f - smooth01((t - t_on) / 0.04f));
        /* Breath rides the open part of each glottal cycle. */
        const float breath = noise() * (0.05f + (0.1f * ph));
        tilt += tilt_a * (src - tilt);
        const float x = (voiced * (tilt + breath)) + (aspir * 0.35f * noise());
        float y = 0.0f;
        for (int k = 0; k < 4; k++) {
            y += ga[v][k] * bq_run(&fm[k], x);
        }
        w[i] = y;
    }
    far_away(w, n, 3000.0f);
}

/* A short two-note whistle, "fwee-oo", as a person whistles to call someone
 * over: a pure tone with breath around it, rising then falling away. */
static void synth_shout_whistle(float *w, int n)
{
    biquad air;
    float  ph  = 0.0f;
    float  wob = 0.0f;
    rng_seed(0x5eed0210u);
    bq_init(&air, BQ_BP, 1200.0f, 6.0f);
    for (int i = 0; i < n; i++) {
        const float t = sec(i);
        float f;
        if (t < 0.13f) {
            f = 1150.0f + (400.0f * smooth01((t - 0.02f) / 0.11f));
        } else {
            f = 1550.0f - (500.0f * smooth01((t - 0.15f) / 0.2f));
        }
        f *= wander(&wob);
        if ((i & 31) == 0) {
            bq_set(&air, BQ_BP, f, 6.0f);
        }
        const float env = smooth01((t - 0.01f) / 0.035f) * (1.0f - smooth01((t - 0.3f) / 0.13f));
        const float tone = sin_turns(ph) + (0.04f * sin_turns(2.0f * ph));
        ph += f / RATE_F;
        if (ph >= 1.0f) {
            ph -= 1.0f;
        }
        w[i] = env * ((0.8f * tone) + (0.9f * bq_run(&air, noise())) + (0.03f * noise()));
    }
    far_away(w, n, 3500.0f);
}

/* A conch blown once: a breathy, hollow hoot around 300 Hz that scoops up
 * into the note and sags at the end, through the shell's two resonances. */
static void synth_shout_conch(float *w, int n)
{
    biquad tilt;
    biquad r1;
    biquad r2;
    biquad air;
    float  ph  = 0.0f;
    float  wob = 0.0f;
    rng_seed(0x5eed0220u);
    bq_init(&tilt, BQ_LP, 600.0f, 0.7f);
    bq_init(&r1, BQ_BP, 640.0f, 4.0f);
    bq_init(&r2, BQ_BP, 1250.0f, 5.0f);
    bq_init(&air, BQ_BP, 900.0f, 1.5f);
    for (int i = 0; i < n; i++) {
        const float t = sec(i);
        const float bend = 0.93f + (0.07f * smooth01(t / 0.08f)) -
                           (0.03f * smooth01((t - 0.3f) / 0.15f));
        const float f = 315.0f * bend * wander(&wob);
        const float env = smooth01(t / 0.06f) * (1.0f - smooth01((t - 0.3f) / 0.18f));
        const float src = bq_run(&tilt, saw_blep(ph, f / RATE_F));
        ph += f / RATE_F;
        if (ph >= 1.0f) {
            ph -= 1.0f;
        }
        const float body = src + (0.8f * bq_run(&r1, src)) + (0.35f * bq_run(&r2, src));
        w[i] = env * (body + (0.25f * bq_run(&air, noise())));
    }
    far_away(w, n, 2400.0f);
}

/* "Hey!": a breathy onset, then a buzzy source through three vowel formants
 * that slide from "eh" towards "ee", with the rise-and-fall pitch of a call.
 * Not speech, but it reads as a person calling out. */
static void synth_shout_original(float *w, int n)
{
    biquad f1;
    biquad f2;
    biquad f3;
    bq_init(&f1, BQ_BP, 600.0f, 6.0f);
    bq_init(&f2, BQ_BP, 1800.0f, 9.0f);
    bq_init(&f3, BQ_BP, 2600.0f, 10.0f);
    float ph = 0.0f;
    for (int i = 0; i < n; i++) {
        const float t = sec(i);
        float f0;
        if (t < 0.045f) {
            f0 = 230.0f;
        } else if (t < 0.15f) {
            f0 = 230.0f + (80.0f * ((t - 0.045f) / 0.105f));
        } else {
            f0 = 310.0f - (60.0f * ramp01((t - 0.15f) / 0.25f));
        }
        if ((i & 63) == 0) {
            const float v = smooth01((t - 0.06f) / 0.25f); /* eh -> ee */
            bq_set(&f1, BQ_BP, 600.0f - (220.0f * v), 6.0f);
            bq_set(&f2, BQ_BP, 1800.0f + (450.0f * v), 9.0f);
        }
        const float inc = f0 / RATE_F;
        const float src = saw_blep(ph, inc);
        ph += inc;
        if (ph >= 1.0f) {
            ph -= 1.0f;
        }
        const float voiced = smooth01((t - 0.035f) / 0.03f) *
                             (1.0f - smooth01((t - 0.24f) / 0.15f));
        const float y = (bq_run(&f1, src) * 1.0f) + (bq_run(&f2, src) * 0.7f) +
                        (bq_run(&f3, src) * 0.25f);
        w[i] += voiced * y;
    }
    const burst h = {0.0f, 0.5f, 0.012f, 0.03f, BQ_BP, 1500.0f, 1700.0f, 0.05f,
                     0.8f, 0x5eed0004u};
    add_burst(w, n, &h);
}

/* SFX_SHOUT is whichever style SFX_SHOUT_STYLE names. All four are always
 * compiled so the alternatives cannot quietly rot. */
static void synth_shout(float *w, int n, int var)
{
    switch (SFX_SHOUT_STYLE) {
    case SHOUT_VOICE:
        synth_shout_voice(w, n, var);
        break;
    case SHOUT_WHISTLE:
        synth_shout_whistle(w, n);
        break;
    case SHOUT_CONCH:
        synth_shout_conch(w, n);
        break;
    default:
        synth_shout_original(w, n);
        break;
    }
}

/* A footfall on sand and turf: a soft heel thud (low-mid noise and a short
 * low tone), a whisper of grit, then the softer roll onto the toe. No
 * click: every attack is several ms, and the whole thing is lowpassed. The
 * four takes differ in weight, grit and heel-to-toe timing. */
static void synth_step_ground(float *w, int n, int var)
{
    static const float heel_fc[] = {620.0f, 520.0f, 700.0f, 570.0f};
    static const float body_f[]  = {230.0f, 205.0f, 250.0f, 215.0f};
    static const float grit_fc[] = {1150.0f, 950.0f, 1300.0f, 1050.0f};
    static const float grit_a[]  = {0.16f, 0.10f, 0.20f, 0.13f};
    static const float toe_t[]   = {0.034f, 0.042f, 0.028f, 0.038f};
    static const float toe_a[]   = {0.45f, 0.32f, 0.55f, 0.38f};
    const int      v    = var & 3;
    const uint32_t seed = 0x5eed0100u + ((uint32_t)v * 8u);
    const burst heel = {0.0f, 1.0f, 0.004f, 0.02f, BQ_LP, heel_fc[v], heel_fc[v], 1.0f,
                        0.8f, seed};
    const partial body = {0.0f, body_f[v], 0.3f, 0.02f, 0.004f};
    const burst grit = {0.002f, grit_a[v] * 1.5f, 0.003f, 0.012f, BQ_BP, grit_fc[v],
                        grit_fc[v] * 0.8f, 0.02f, 0.9f, seed + 1u};
    const burst toe  = {toe_t[v], toe_a[v], 0.005f, 0.016f, BQ_LP, heel_fc[v] * 1.3f,
                        heel_fc[v] * 1.3f, 1.0f, 0.7f, seed + 2u};
    add_burst(w, n, &heel);
    add_partial(w, n, &body);
    add_burst(w, n, &grit);
    /* A second grit at 1-2 kHz: the small speaker loses the thud, and this
     * is what carries the step on it. */
    const burst crunch = {0.003f, grit_a[v] * 6.0f, 0.002f, 0.016f, BQ_BP,
                          grit_fc[v] + 400.0f, grit_fc[v] + 300.0f, 0.03f, 1.2f, seed + 3u};
    add_burst(w, n, &crunch);
    add_burst(w, n, &toe);
    /* Round the top off; trim the boom below the thud, which the speaker
     * cannot play and headphones make heavy. */
    filter_all(w, n, BQ_LP, 2200.0f, 0.6f);
    filter_all(w, n, BQ_HP, 120.0f, 0.7f);
}

/* A foot in wet sand or shallow water: a small wade. Three takes that
 * differ in weight, edge and how long the water moves. */
static void synth_step_water(float *w, int n, int var)
{
    static const float plash[] = {0.3f, 0.22f, 0.38f};
    static const float body[]  = {0.06f, 0.075f, 0.05f};
    static const float t_wash[] = {0.04f, 0.05f, 0.035f};
    const int v = var % 3;
    /* A foot is a small thing moving fast: it keeps its 10 ms front. */
    const wade d = {plash[v], body[v], t_wash[v], 0.05f, 0.010f,
                    0x5eed0120u + ((uint32_t)v * 8u)};
    add_wade(w, n, &d);
}

/* Axe into wood. A sharp bite under 2 ms, then the hollow wooden "tok": one
 * strike rung through five inharmonic body modes a few hundred hertz up, all
 * gone within tens of ms. That quick death is what makes it wood: metal
 * rings on, stone barely rings. A low thunk sits under it for headphones,
 * and on two of the three takes a few splinters tick after it. */
static void synth_chop(float *w, int n, int var)
{
    static const float ratio[] = {1.0f, 1.61f, 2.37f, 3.52f, 4.9f};
    static const float tau[]   = {0.05f, 0.034f, 0.024f, 0.015f, 0.009f};
    static const float amp[]   = {1.0f, 0.75f, 0.5f, 0.32f, 0.18f};
    static const float base[]  = {330.0f, 295.0f, 370.0f};
    static const float split[] = {0.0f, 1.0f, 0.6f}; /* splinter density */
    const int      v    = var % 3;
    const uint32_t seed = 0x5eed0140u + ((uint32_t)v * 8u);
    float f[5];
    for (int k = 0; k < 5; k++) {
        f[k] = base[v] * ratio[k];
    }
    const impact hit  = {0.0f, 0.0025f, 3500.0f, seed};
    const burst  bite = {0.0f, 0.35f, 0.0002f, 0.0012f, BQ_HP, 2500.0f, 2500.0f, 1.0f,
                         0.7f, seed + 1u};
    const burst  chip = {0.0005f, 0.15f, 0.0005f, 0.006f, BQ_BP, 2800.0f, 2000.0f, 0.01f,
                         1.2f, seed + 2u};
    const glide  thunk = {0.0f, 170.0f, 120.0f, 0.03f, 0.25f, 0.03f};
    add_modes(w, n, &hit, f, tau, amp, 5);
    add_burst(w, n, &bite);
    add_burst(w, n, &chip);
    add_glide(w, n, &thunk);
    if (split[v] > 0.0f) {
        add_crackle(w, n, 0.03f, 0.12f, 0.5f, 2600.0f + (400.0f * (float)v),
                    6.0f * split[v], seed + 3u);
    }
}

/* Pick on stone: a bright inharmonic clink that rings briefly, a dull thud,
 * and a few loose chips skittering after. */
static void synth_mine(float *w, int n, int var)
{
    (void)var;
    static const float f[] = {1870.0f, 2960.0f, 4410.0f, 6120.0f};
    static const float a[] = {0.5f, 0.4f, 0.28f, 0.18f};
    static const float t[] = {0.09f, 0.07f, 0.05f, 0.03f};
    for (size_t k = 0; k < sizeof f / sizeof f[0]; k++) {
        const partial p = {0.0f, f[k], a[k], t[k], 0.0002f};
        add_partial(w, n, &p);
    }
    const glide thud  = {0.0f, 170.0f, 120.0f, 0.03f, 0.5f, 0.03f};
    const burst tick  = {0.0f, 0.9f, 0.0002f, 0.0015f, BQ_HP, 3000.0f, 3000.0f, 1.0f,
                         0.7f, 0x5eed000au};
    const burst grav  = {0.002f, 0.3f, 0.002f, 0.05f, BQ_LP, 3000.0f, 3000.0f, 1.0f,
                         0.7f, 0x5eed000bu};
    add_glide(w, n, &thud);
    add_burst(w, n, &tick);
    add_burst(w, n, &grav);
    static const float c[] = {0.085f, 0.14f, 0.2f};
    for (size_t k = 0; k < sizeof c / sizeof c[0]; k++) {
        const burst chip = {c[k], 0.16f, 0.0003f, 0.004f, BQ_BP, 4000.0f, 4000.0f, 1.0f,
                            2.0f, 0x5eed0010u + (uint32_t)k};
        add_burst(w, n, &chip);
    }
}

/* A mallet on timber: a rounded strike (a soft tap, so no crack) through a
 * few low wooden modes that die fast, and a dull thump. No ringing nail:
 * this repeats all through the building and a bright ring wears on you.
 * Two takes, a plank apart in pitch. */
static void synth_build(float *w, int n, int var)
{
    static const float ratio[] = {1.0f, 1.72f, 2.61f, 3.9f};
    static const float tau[]   = {0.04f, 0.026f, 0.017f, 0.01f};
    static const float amp[]   = {1.0f, 0.6f, 0.35f, 0.15f};
    static const float base[]  = {260.0f, 300.0f};
    const int      v    = var & 1;
    const uint32_t seed = 0x5eed0160u + ((uint32_t)v * 8u);
    float f[4];
    for (int k = 0; k < 4; k++) {
        f[k] = base[v] * ratio[k];
    }
    const impact hit   = {0.0f, 0.004f, 2400.0f, seed};
    const glide  thump = {0.0f, 150.0f, 100.0f, 0.03f, 0.2f, 0.03f};
    add_modes(w, n, &hit, f, tau, amp, 4);
    add_glide(w, n, &thump);
    filter_all(w, n, BQ_LP, 2500.0f, 0.6f);
}

/* One soft chime note: fundamental plus quicker-dying 2nd and 3rd
 * harmonics, so it starts bright and settles warm. `atk` is how long it
 * takes to arrive: a few ms is struck, a few tens of ms is swelled on. The
 * harmonics arrive first either way, which is what keeps the note's front
 * bright instead of woolly. */
static void chime(float *w, int n, float start, float f, float amp, float atk)
{
    const partial p1 = {start, f, amp, 0.55f, atk};
    const partial p2 = {start, f * 2.0f, amp * 0.28f, 0.3f, atk * 0.65f};
    const partial p3 = {start, f * 3.0f, amp * 0.1f, 0.18f, atk * 0.45f};
    add_partial(w, n, &p1);
    add_partial(w, n, &p2);
    add_partial(w, n, &p3);
}

/* A rising fifth, C5 then G5, meaning "you are one of us now". Nothing is struck here:
 * there is no chime in the world, it is the game saying something, so it is
 * swelled on over 45 ms rather than pinged. */
static void synth_rally(float *w, int n, int var)
{
    (void)var;
    chime(w, n, 0.0f, 523.25f, 0.8f, 0.045f);
    chime(w, n, 0.16f, 783.99f, 0.75f, 0.045f);
}

static void blip(float *w, int n, float start, float f, float amp, float tau)
{
    /* 2 ms attack: any faster and a sine starting at full level splatters
     * into a broadband click. */
    const partial p1 = {start, f, amp, tau, 0.002f};
    const partial p2 = {start, f * 2.0f, amp * 0.15f, tau * 0.5f, 0.002f};
    add_partial(w, n, &p1);
    add_partial(w, n, &p2);
}

static void synth_ui_move(float *w, int n, int var)
{
    (void)var;
    blip(w, n, 0.0f, 1800.0f, 1.0f, 0.006f);
}

static void synth_ui_ok(float *w, int n, int var)
{
    (void)var;
    blip(w, n, 0.0f, 1320.0f, 0.8f, 0.015f);
    blip(w, n, 0.045f, 1980.0f, 1.0f, 0.025f);
}

static void synth_ui_back(float *w, int n, int var)
{
    (void)var;
    blip(w, n, 0.0f, 1320.0f, 0.8f, 0.015f);
    blip(w, n, 0.045f, 880.0f, 1.0f, 0.025f);
}

/* One swell of the surf envelope, wrapped around the loop so the loop is
 * periodic: rise over rise_s, then fall away over fall_s. */
static float wave_env(int i, int n, float start_s, float rise_s, float fall_s)
{
    int d = i - at(start_s);
    if (d < 0) {
        d += n;
    }
    const float t = sec(d);
    if (t < rise_s) {
        return smooth01(t / rise_s);
    }
    const float u = 1.0f - ramp01((t - rise_s) / fall_s);
    return u * u;
}

/* Seamless surf. Three noise bands (rumble, wash, hiss) under an envelope of
 * two breaking waves per loop. The envelope is periodic by construction. The
 * filters are made periodic by treating the noise as a ring: they are warmed
 * on the loop's last SURF_WARM samples before filtering from sample 0, so the
 * filter state at the loop point is what it would be if the sea kept going.
 * The filters forget their past within a few ms, so 100 ms of warm-up makes
 * the seam exact to well below 16-bit resolution. */
#define SURF_WARM MS(100)

static float surf_mix(int i, int n, float yl, float ym, float yh)
{
    const float e1 = wave_env(i, n, 0.4f, 1.3f, 3.2f);
    const float e2 = wave_env(i, n, 4.5f, 1.0f, 3.0f) * 0.7f;
    const float e  = 0.28f + e1 + e2;
    const float crest = (e1 * e1) + (e2 * e2);
    return (yl * 2.2f * e) + (ym * 0.9f * e) + (yh * 0.45f * crest);
}

static void synth_surf(float *w, int n, int var)
{
    (void)var;
    biquad lo;
    biquad mid;
    biquad hi;
    bq_init(&lo, BQ_LP, 380.0f, 0.7f);
    bq_init(&mid, BQ_BP, 950.0f, 0.6f);
    bq_init(&hi, BQ_HP, 4200.0f, 0.7f);
    rng_seed(0x5eed0020u);
    for (int i = 0; i < n; i++) {
        w[i] = noise();
    }
    for (int i = n - SURF_WARM; i < n; i++) {
        (void)bq_run(&lo, w[i]);
        (void)bq_run(&mid, w[i]);
        (void)bq_run(&hi, w[i]);
    }
    /* In place: sample i is read before it is overwritten, and the warm-up
     * above has already consumed the tail it needed. */
    for (int i = 0; i < n; i++) {
        const float x = w[i];
        w[i] = surf_mix(i, n, bq_run(&lo, x), bq_run(&mid, x), bq_run(&hi, x));
    }
}

/* Wet noise: a slow random swell on the level, a new target every 5 ms
 * smoothed twice, so it runs lumpy instead of hissing. `k` is the one-pole
 * smoothing; `st` holds the two poles and the target. */
static float lumps(float *st, int i, float k)
{
    if ((i % MS(5)) == 0) {
        const float r = noise();
        st[2] = r * r;
    }
    st[0] += k * (st[2] - st[0]);
    st[1] += k * (st[0] - st[1]);
    return st[1];
}

/* The tide turning is the sea drawing back: one long backwash over sand and
 * shingle. Noise only, with no note in it: a pull-back hiss whose band sinks
 * and narrows as the water thins, stones tumbling in it, a dark body of
 * water leaving under it, and a faint slack-water hush at the end. Unlike
 * the surf it never swells again, it only drains. */
typedef struct {
    float    pre_t;      /* an earlier, smaller draw peaks here (0: none) */
    float    pre_amp;
    float    pull_t;     /* the main draw is strongest here */
    float    fall_s;     /* and has thinned away this long after */
    float    hiss_f0;    /* backwash band centre at the peak... */
    float    hiss_f1;    /* ...and once it has drained */
    float    grain_rate; /* stones a second at the peak */
    float    grain_amp;
    float    grain_lo;   /* stone clicks land in this band at the peak */
    float    grain_hi;
    uint32_t seed;
} backwash;

/* 0 before the draw, rising to 1 at pull_t, then falling as the water
 * leaves. `u` is how far it has drained, 0..1.
 *
 * The approach is a smoothstep SQUARED: the sea steals in rather than
 * starts. A plain smoothstep is already at a quarter of the peak a third of
 * the way in, which over a second and a half still reads as something
 * switching on; squaring it holds the first half of the approach under a
 * sixteenth and puts the steep part late, where the water is already there. */
static float draw_env(float t, const backwash *b, float *u)
{
    if (t < b->pull_t) {
        const float s = smooth01(t / b->pull_t);
        *u = 0.0f;
        return s * s;
    }
    *u = ramp01((t - b->pull_t) / b->fall_s);
    const float v = 1.0f - *u;
    return v * v * (0.4f + (0.6f * v));
}

static void add_backwash(float *w, int n, const backwash *b)
{
    biquad hiss;
    biquad fizz;
    biquad body;
    biquad mid;
    biquad hush;
    biquad gr[2];
    float  st[3] = {0.0f, 0.0f, 0.0f};
    float  cl[3] = {0.0f, 0.0f, 0.0f};
    const float k_turb = 1.0f - decay_coef(0.008f);  /* water churning */
    const float k_clus = 1.0f - decay_coef(0.03f);   /* stones move in clusters */
    const float hush_t = b->pull_t + (0.6f * b->fall_s);
    int g = 0;
    rng_seed(b->seed);
    bq_init(&hiss, BQ_BP, b->hiss_f0, 0.6f);
    bq_init(&fizz, BQ_HP, 4500.0f, 0.7f);
    bq_init(&body, BQ_LP, 420.0f, 0.7f);
    bq_init(&mid, BQ_BP, 750.0f, 0.7f);
    bq_init(&hush, BQ_BP, 700.0f, 0.5f);
    bq_init(&gr[0], BQ_BP, b->grain_hi, 2.5f);
    bq_init(&gr[1], BQ_BP, b->grain_lo, 2.5f);
    for (int i = 0; i < n; i++) {
        const float t = sec(i);
        float u;
        float e = draw_env(t, b, &u);
        if (b->pre_t > 0.0f) {
            /* A first, shorter draw that has mostly gone before the main one.
             * It steals in the same way the main draw does, so the take that
             * has one does not announce itself with the smaller sound. */
            const float rise = smooth01(t / b->pre_t);
            const float p = t < b->pre_t ? rise * rise
                                         : 1.0f - smooth01((t - b->pre_t) / 0.9f);
            e += b->pre_amp * p;
        }
        if ((i & 31) == 0) {
            /* The band sinks and narrows as the water thins. */
            bq_set(&hiss, BQ_BP, b->hiss_f0 + ((b->hiss_f1 - b->hiss_f0) * u), 0.7f + (0.6f * u));
        }
        /* Each layer gets its own noise: sharing one, the bands cancel
         * where they cross and leave a hole in the wash. */
        const float turb = 0.55f + (1.6f * lumps(st, i, k_turb));
        float y = e * turb * bq_run(&hiss, noise());
        /* The bright edge of the wash goes first. */
        y += 0.18f * e * (1.0f - u) * (1.0f - u) * bq_run(&fizz, noise());
        y += e * ((0.8f * bq_run(&body, noise())) + (0.5f * turb * bq_run(&mid, noise())));
        /* Stones tumbling: sparse clicks through a low-Q band that moves on
         * every click, so no two ring alike and no line forms. They thin out
         * faster than the water. */
        const float clus = lumps(cl, i, k_clus);
        const float gp   = (b->grain_rate / RATE_F) * e * (1.0f - u) * (0.3f + (3.0f * clus));
        const float pick = noise();
        const float r    = noise();
        float click = 0.0f;
        if ((0.5f + (0.5f * pick)) < gp) {
            const float sink = 1.0f - (0.45f * u);
            const float fc   = (b->grain_lo + ((b->grain_hi - b->grain_lo) * (0.5f + (0.5f * r)))) * sink;
            g ^= 1;
            bq_set(&gr[g], BQ_BP, fc, 2.5f);
            /* A stone is moved by the water, so it is as loud as the water
             * is. The old (0.4 + 0.6e) floor made the first stones of a
             * slow draw 40 % clicks in near-silence, which is a tick, not a
             * shingle beach. */
            click = b->grain_amp * e * (0.55f + (0.45f * e)) * (0.3f + (0.7f * r * r)) *
                    (r < 0.0f ? -1.0f : 1.0f);
        }
        y += bq_run(&gr[g], click) + bq_run(&gr[g ^ 1], 0.0f);
        /* Slack water: a low, faint hush once the draw has gone. */
        const float he = smooth01((t - (hush_t - 0.8f)) / 0.8f) *
                         (1.0f - smooth01((t - hush_t) / 1.5f));
        y += 0.22f * he * bq_run(&hush, noise());
        w[i] += y;
    }
    filter_all(w, n, BQ_HP, 80.0f, 0.7f);
    filter_all(w, n, BQ_LP, 9000.0f, 0.7f);
}

/* Take 0: shingle, one long draw with the stones rattling out. Take 1:
 * sand, a small draw and then the big one, finer and fizzier.
 *
 * Both draws peak a long way in: this is a tide going out, which takes
 * as long as it takes, and the sound the player is told about is the water
 * already leaving, not the moment it started. */
static void synth_tide(float *w, int n, int var)
{
    static const backwash take[2] = {
        {0.0f, 0.0f, 1.90f, 3.4f, 2300.0f, 600.0f, 1400.0f, 8.0f, 1300.0f, 3800.0f,
         0x5eed0400u},
        {1.05f, 0.28f, 2.50f, 2.9f, 2600.0f, 550.0f, 2600.0f, 5.0f, 2400.0f, 6000.0f,
         0x5eed0410u},
    };
    add_backwash(w, n, &take[var & 1]);
}

/* A slow sine with a whole number of cycles per loop, so any envelope built
 * from these is periodic in the loop by construction. */
static float cyc(int i, int n, float cycles, float phase)
{
    return sin_turns(((cycles * (float)i) / (float)n) + phase);
}

/* The flood coming up the creeks: darker and busier than the surf. A heavy
 * low rush, a churning mid band whose level flickers several times a second
 * (water tumbling over itself), and a restrained upper rush that only opens
 * on the surges. No hiss above ~2.5 kHz, which is what keeps it from reading
 * as surf. Slow surges (two and three per loop, beating) give it the
 * pulse of water pushed up a channel. Seamless: every envelope has whole
 * cycles per loop and every filter is warmed as a ring. */
/* The roar's three bands, each a short filter chain run on the same noise. */
typedef struct {
    biquad lo[3];  /* rumble: HP 50 (no DC), LP 170, LP 260 */
    biquad mid;    /* churn */
    biquad hi[2];  /* rush: BP 1150, LP 2200 */
} roar_bands;

static void roar_run(roar_bands *b, float x, float *lo, float *mid, float *hi)
{
    *lo  = bq_run(&b->lo[2], bq_run(&b->lo[1], bq_run(&b->lo[0], x)));
    *mid = bq_run(&b->mid, x);
    *hi  = bq_run(&b->hi[1], bq_run(&b->hi[0], x));
}

static void synth_roar(float *w, int n, int var)
{
    (void)var;
    roar_bands b;
    float lo;
    float mid;
    float hi;
    bq_init(&b.lo[0], BQ_HP, 50.0f, 0.7f);
    bq_init(&b.lo[1], BQ_LP, 170.0f, 0.8f);
    bq_init(&b.lo[2], BQ_LP, 260.0f, 0.7f);
    bq_init(&b.mid, BQ_BP, 430.0f, 1.1f);
    bq_init(&b.hi[0], BQ_BP, 1150.0f, 0.8f);
    bq_init(&b.hi[1], BQ_LP, 2200.0f, 0.7f);
    rng_seed(0x5eed0040u);
    for (int i = 0; i < n; i++) {
        w[i] = noise();
    }
    /* Ring warm-up, as the surf does: the HP 50 remembers longest, so
     * warm on more of the tail. */
    for (int i = n - (4 * SURF_WARM); i < n; i++) {
        roar_run(&b, w[i], &lo, &mid, &hi);
    }
    for (int i = 0; i < n; i++) {
        roar_run(&b, w[i], &lo, &mid, &hi);
        /* Surges: 0.2 .. 1, twice and three times a loop, beating. */
        const float surge = 0.6f + (0.26f * cyc(i, n, 2.0f, 0.0f)) +
                            (0.16f * cyc(i, n, 3.0f, 0.37f));
        /* Churn: an uneven flicker at 7-11 Hz. */
        const float churn = 0.62f + (0.14f * cyc(i, n, 41.0f, 0.0f)) +
                            (0.13f * cyc(i, n, 53.0f, 0.3f)) + (0.11f * cyc(i, n, 67.0f, 0.7f));
        w[i] = surge * ((2.4f * lo) + (1.5f * churn * mid) + (0.9f * surge * surge * hi));
    }
}

/* A creek filling: water pushing up a channel, a dark rush that swells in,
 * runs lumpy and settles. Noise only, low-Q filters, no pitched element: a
 * droplet or bubble reads as cartoon water. The lumps are a slow random
 * swell on the level (8-ish per second), which is what makes it run rather
 * than hiss. */
static void synth_gurgle(float *w, int n, int var)
{
    const burst body = {0.0f, 1.0f, 0.12f, 0.30f, BQ_LP, 320.0f, 620.0f, 0.35f, 0.7f,
                        0x5eed0050u + (uint32_t)var};
    const burst wash = {0.05f, 0.35f, 0.10f, 0.22f, BQ_BP, 700.0f, 1000.0f, 0.3f, 0.6f,
                        0x5eed0058u + (uint32_t)var};
    float lump = 0.0f;
    float lump2 = 0.0f;
    float target = 0.0f;
    const float k = 1.0f - decay_coef(0.045f); /* one-pole smoothing of the lumps */
    add_burst(w, n, &body);
    add_burst(w, n, &wash);
    rng_seed(0x5eed0060u + (uint32_t)(var * 7));
    for (int i = 0; i < n; i++) {
        /* Rectified noise decimated to a new target every 5 ms, smoothed twice:
         * irregular swells, not a tremolo. */
        if ((i % MS(5)) == 0) {
            const float r = noise();
            target = r * r;
        }
        lump += k * (target - lump);
        lump2 += k * (lump - lump2);
        w[i] *= 0.35f + (2.2f * lump2);
    }
    filter_all(w, n, BQ_LP, 1400.0f, 0.6f);
    filter_all(w, n, BQ_HP, 90.0f, 0.7f);
}

/* Something forced or dragged through wet grit: a noise band whose level is
 * mostly lump (grain passing under an edge), taken in over `in_frac` of the
 * stroke and let go over the rest, with the band walking f0 -> f1 across
 * it. `fall` 2 squares the envelope, which is a blade stopping in the
 * ground rather than a tool coming clear. This is the spade shearing into
 * clay, the strain of the load coming up, and the rake's drag: all three
 * are resistance, not impact, so none of them is a burst. */
typedef struct {
    float    start_s;
    float    len_s;
    float    amp;
    bq_type  type;
    float    f0;
    float    f1;
    float    q;
    float    in_frac;
    float    fall;      /* 1: it comes clear; 2: it stops */
    float    lump_tau;  /* bigger is coarser grain */
    uint32_t seed;
} grind;

static void add_grind(float *w, int n, const grind *g)
{
    biquad f;
    float  st[3] = {0.0f, 0.0f, 0.0f};
    const int   s0   = at(g->start_s);
    const int   len  = at(g->len_s);
    const float k    = 1.0f - decay_coef(g->lump_tau);
    const float out  = 1.0f - g->in_frac;
    rng_seed(g->seed);
    bq_init(&f, g->type, g->f0, g->q);
    for (int i = 0; i < len && s0 + i < n; i++) {
        const float t = (float)i / (float)len;
        if ((i & 31) == 0) {
            bq_set(&f, g->type, g->f0 + ((g->f1 - g->f0) * t), g->q);
        }
        float env = t < g->in_frac ? smooth01(t / g->in_frac)
                                   : 1.0f - smooth01((t - g->in_frac) / out);
        env = g->fall > 1.5f ? env * env : env;
        const float l = 0.2f + (2.4f * lumps(st, i, k));
        w[s0 + i] += g->amp * env * l * bq_run(&f, noise());
    }
}

/* The spade pulling out of clay: suction building under the blade, then
 * letting go. Noise through a low bandpass that opens as it rises, with a
 * lumpy level. The build is squared, so the suction gathers late instead of
 * fading in, and the release is short -- that ratio is what reads as a suck
 * rather than a scrape. `wet` mixes in a second, faster-lumping band an
 * octave and a half up, which only arrives near the peak: the water in the
 * clay, heard as the seal breaks. Low Q and no tone anywhere, so it is mud
 * and not a bubble. */
#define SQUELCH_HOLD 0.88f /* TUNE: of its length spent building the suction */

static void add_squelch(float *w, int n, float start_s, float len_s, float amp, float f0,
                        float f1, float wet, uint32_t seed)
{
    biquad f;
    biquad g;
    float  st[3]  = {0.0f, 0.0f, 0.0f};
    float  st2[3] = {0.0f, 0.0f, 0.0f};
    const int   s0  = at(start_s);
    const int   len = at(len_s);
    const float k   = 1.0f - decay_coef(0.006f);
    const float k2  = 1.0f - decay_coef(0.0022f);
    rng_seed(seed);
    bq_init(&f, BQ_BP, f0, 1.3f);
    bq_init(&g, BQ_BP, f0 * 2.4f, 1.1f);
    for (int i = 0; i < len && s0 + i < n; i++) {
        const float t  = (float)i / (float)len;
        const float fc = f0 + ((f1 - f0) * t);
        if ((i & 31) == 0) {
            bq_set(&f, BQ_BP, fc, 1.3f);
            bq_set(&g, BQ_BP, fc * (2.4f + t), 1.1f);
        }
        const float u   = t / SQUELCH_HOLD;
        const float env = t < SQUELCH_HOLD
                              ? u * u * smooth01(u)
                              : 1.0f - smooth01((t - SQUELCH_HOLD) / (1.0f - SQUELCH_HOLD));
        const float l   = 0.3f + (2.4f * lumps(st, i, k));
        const float l2  = 0.2f + (2.6f * lumps(st2, i, k2));
        w[s0 + i] += amp * env * ((l * bq_run(&f, noise())) +
                                  (wet * env * l2 * bq_run(&g, noise())));
    }
}

/* A lump of wet clay dropping back into the hole: dark, short, no tone. */
static void add_clod(float *w, int n, float t_s, float amp, float fc, uint32_t seed)
{
    const burst b = {t_s, amp, 0.002f, 0.013f, BQ_LP, fc, fc * 0.55f, 0.02f, 0.8f, seed};
    add_burst(w, n, &b);
}

/* A spade into packed wet clay, in four movements:
 *   the bite   -- a thin tick of the edge, then the blade shearing down, a
 *                 band that falls as the clay slows it, ending in the dull
 *                 thunk of it fetching up against packed ground (no ring:
 *                 clay swallows it);
 *   the load   -- a low strain under the blade while the spadeful comes up,
 *                 the band opening a little as the clay parts;
 *   the suck   -- suction gathering and letting go (add_squelch);
 *   the clods  -- a lump or two dropping back.
 * Everything stays under about 2.6 kHz, which is where CUT starts: the two
 * verbs must not be mistakable for each other when a crew is working.
 * Five takes -- how far in, how packed, how sticky, how soon it comes free.
 * Take 4 catches on something and has to be rocked in a second time. */
static void synth_dig(float *w, int n, int var)
{
    static const float edge_f[]    = {1900.0f, 1650.0f, 2100.0f, 1750.0f, 2000.0f};
    static const float shear_len[] = {0.070f, 0.095f, 0.052f, 0.060f, 0.082f};
    static const float shear_f0[]  = {1250.0f, 1050.0f, 1450.0f, 1150.0f, 1350.0f};
    static const float shear_f1[]  = {430.0f, 360.0f, 520.0f, 400.0f, 470.0f};
    static const float shear_a[]   = {0.50f, 0.62f, 0.40f, 0.55f, 0.66f};
    static const float thunk_fc[]  = {560.0f, 470.0f, 650.0f, 500.0f, 600.0f};
    static const float body_f[]    = {135.0f, 112.0f, 152.0f, 120.0f, 142.0f};
    /* The load starts as the blade stops and runs on into the pull: the two
     * must overlap or there is a hole where the weight should be. */
    static const float heave_s[]   = {0.060f, 0.080f, 0.045f, 0.070f, 0.072f};
    static const float heave_len[] = {0.240f, 0.300f, 0.190f, 0.280f, 0.256f};
    static const float heave_a[]   = {0.42f, 0.55f, 0.32f, 0.60f, 0.48f};
    static const float t_pull[]    = {0.235f, 0.300f, 0.180f, 0.285f, 0.255f};
    static const float pull_len[]  = {0.170f, 0.215f, 0.130f, 0.200f, 0.185f};
    static const float pull_a[]    = {0.62f, 0.82f, 0.48f, 0.78f, 0.70f};
    static const float pull_wet[]  = {0.55f, 0.80f, 0.35f, 0.70f, 0.62f};
    static const int   clods[]     = {2, 3, 1, 3, 2};
    const int      v    = var % 5;
    const uint32_t seed = 0x5eed0300u + ((uint32_t)v * 16u);
    const float    tout = t_pull[v] + pull_len[v];
    const burst edge  = {0.0f, 0.50f, 0.0006f, 0.0035f, BQ_BP, edge_f[v], edge_f[v] * 0.5f,
                         0.008f, 1.6f, seed};
    const burst thunk = {0.004f, 0.95f, 0.003f, 0.030f, BQ_LP, thunk_fc[v], thunk_fc[v] * 0.6f,
                         0.035f, 0.8f, seed + 1u};
    const partial body = {0.003f, body_f[v], 0.20f, 0.020f, 0.004f};
    const grind shear = {0.002f, shear_len[v], shear_a[v], BQ_BP, shear_f0[v], shear_f1[v],
                         1.0f, 0.12f, 2.0f, 0.004f, seed + 2u};
    /* Up to 620 Hz, not 430: the strain has to carry on the device speaker,
     * which gives up below about 200. */
    const grind heave = {heave_s[v], heave_len[v], heave_a[v], BQ_LP, 190.0f, 620.0f, 0.8f,
                         0.30f, 1.0f, 0.010f, seed + 3u};
    /* The seal breaking: dark, and gone before the clods land. */
    const burst out = {tout - 0.006f, 0.32f, 0.003f, 0.017f, BQ_LP, 980.0f, 420.0f, 0.028f,
                       0.7f, seed + 4u};
    uint32_t r = seed + 0x51u;
    add_burst(w, n, &edge);
    add_burst(w, n, &thunk);
    add_partial(w, n, &body);
    add_grind(w, n, &shear);
    if (v == 3) {
        /* It caught: the edge is rocked in again, lighter and shallower. */
        const burst edge2 = {0.048f, 0.26f, 0.0006f, 0.003f, BQ_BP, edge_f[v] * 0.85f,
                             edge_f[v] * 0.45f, 0.006f, 1.6f, seed + 5u};
        const grind shear2 = {0.050f, shear_len[v] * 0.7f, shear_a[v] * 0.55f, BQ_BP,
                              shear_f0[v] * 0.9f, shear_f1[v], 1.0f, 0.12f, 2.0f, 0.004f,
                              seed + 6u};
        add_burst(w, n, &edge2);
        add_grind(w, n, &shear2);
    }
    add_grind(w, n, &heave);
    add_squelch(w, n, t_pull[v], pull_len[v], pull_a[v], 300.0f, 700.0f, pull_wet[v],
                seed + 7u);
    add_burst(w, n, &out);
    for (int c = 0; c < clods[v]; c++) {
        r = (r * 1664525u) + 1013904223u;
        const float u = (float)(r >> 8) / 16777216.0f;
        add_clod(w, n, tout + 0.030f + (0.070f * (float)c) + (0.050f * u),
                 0.20f - (0.045f * (float)c), 780.0f - (110.0f * (float)c),
                 seed + 8u + (uint32_t)c);
    }
    filter_all(w, n, BQ_LP, 2600.0f, 0.6f);
    filter_all(w, n, BQ_HP, 85.0f, 0.7f);
}

/* A blade through a stand of reeds: a quick bright "swick" that rises as
 * the edge goes through, two or three crisp stem snaps on its heels, and a
 * brief dry rustle as the tops fall. Everything sits above 1.5 kHz and is
 * over in a fifth of a second: the spade's thunk and squelch live below
 * that and take twice as long. Two takes. */
static void synth_cut(float *w, int n, int var)
{
    static const float sw_f0[]   = {3000.0f, 3500.0f};
    static const float sw_f1[]   = {8000.0f, 9000.0f};
    static const float snap_t[2][3] = {{0.016f, 0.029f, 0.046f}, {0.013f, 0.034f, -1.0f}};
    static const float snap_f[]  = {2900.0f, 3400.0f};
    static const float ratio[]   = {1.0f, 1.47f, 2.13f};
    static const float tau[]     = {0.0025f, 0.0018f, 0.0012f};
    static const float amp[]     = {0.5f, 0.4f, 0.28f};
    const int      v    = var & 1;
    const uint32_t seed = 0x5eed0320u + ((uint32_t)v * 8u);
    const burst swick = {0.0f, 2.4f, 0.004f, 0.015f, BQ_BP, sw_f0[v], sw_f1[v], 0.028f, 1.4f,
                         seed};
    float  st[3] = {0.0f, 0.0f, 0.0f};
    biquad f;
    const int   s0  = at(0.055f);
    const int   len = at(0.13f);
    const float k   = 1.0f - decay_coef(0.006f);
    add_burst(w, n, &swick);
    for (int s = 0; s < 3; s++) {
        if (snap_t[v][s] < 0.0f) {
            continue;
        }
        /* A stem giving way: a hard tick and a very short hollow crack,
         * each a little higher than the last as thinner stems go. */
        float fm[3];
        float am[3];
        const float fb = snap_f[v] * (1.0f + (0.12f * (float)s));
        for (int m = 0; m < 3; m++) {
            fm[m] = fb * ratio[m];
            am[m] = amp[m] * (1.0f - (0.2f * (float)s));
        }
        const impact hit  = {snap_t[v][s], 0.0004f, 12000.0f, seed + 4u + (uint32_t)s};
        const burst  tick = {snap_t[v][s], 0.7f - (0.15f * (float)s), 0.0001f, 0.0009f, BQ_HP,
                             5000.0f, 5000.0f, 1.0f, 0.7f, seed + 8u + (uint32_t)s};
        add_modes(w, n, &hit, fm, tau, am, 3);
        add_burst(w, n, &tick);
    }
    /* The rustle: dry leaves brushing as the cut tops fall, with a few leaf
     * ticks in it. */
    add_crackle(w, n, 0.06f, 0.1f, 0.35f, 5200.0f, 5.0f, seed + 1u);
    rng_seed(seed + 2u);
    bq_init(&f, BQ_BP, 4800.0f, 0.9f);
    for (int i = 0; i < len && s0 + i < n; i++) {
        const float t   = (float)i / (float)len;
        const float env = smooth01(t / 0.15f) * (1.0f - t) * (1.0f - t);
        w[s0 + i] += 0.3f * env * (0.2f + (2.2f * lumps(st, i, k))) * bq_run(&f, noise());
    }
    filter_all(w, n, BQ_HP, 1500.0f, 0.7f);
    filter_all(w, n, BQ_LP, 11000.0f, 0.7f);
}

/* A cockle shell knocked aside by a tine: three inharmonic modes that die in
 * a couple of milliseconds. Short enough that it is a click with a colour,
 * not a note -- a shell is thin and it does not ring. */
static void add_shell(float *w, int n, float t_s, float amp, float f, uint32_t seed)
{
    static const float ratio[] = {1.0f, 1.63f, 2.41f};
    static const float tau[]   = {0.0022f, 0.0015f, 0.0010f};
    const impact hit = {t_s, 0.0006f, 9000.0f, seed};
    float fm[3];
    float am[3];
    for (int m = 0; m < 3; m++) {
        fm[m] = f * ratio[m];
        am[m] = amp * (m == 0 ? 0.5f : (m == 1 ? 0.3f : 0.18f));
    }
    add_modes(w, n, &hit, fm, tau, am, 3);
}

/* A rake dragged through wet sand and shell. The drag itself is a broad
 * band whose level is almost all lump -- the grain going under the tines --
 * pulled in and let go over half a second; under it a dark wet undertone,
 * because wet sand does not hiss the way dry sand would; and through it
 * shell, as sparse dry ticks with a few harder knocks among them.
 * Deliberately not DIG: no impact at the front, no suction at the back, and
 * the energy is spread over the whole stroke instead of at its ends. Four
 * takes: how long the pull is, how much shell it turns up, and whether the
 * tines catch and are dragged over. */
static void synth_rake(float *w, int n, int var)
{
    static const float len_s[]   = {0.34f, 0.44f, 0.28f, 0.40f};
    /* Take 3 is a push, not a pull: its band falls instead of opening. */
    static const float drag_f0[] = {950.0f, 820.0f, 1600.0f, 900.0f};
    static const float drag_f1[] = {1500.0f, 1300.0f, 950.0f, 1400.0f};
    static const float drag_a[]  = {0.55f, 0.62f, 0.48f, 0.58f};
    static const float in_frac[] = {0.30f, 0.22f, 0.36f, 0.26f};
    static const float lump_t[]  = {0.0035f, 0.0050f, 0.0026f, 0.0042f};
    static const float wet_a[]   = {0.55f, 0.70f, 0.40f, 0.62f};
    static const float shell_d[] = {7.0f, 12.0f, 4.0f, 9.0f};
    static const int   knocks[]  = {2, 3, 1, 3};
    static const float catch_t[] = {-1.0f, 0.21f, -1.0f, 0.17f};
    const int      v    = var & 3;
    const uint32_t seed = 0x5eed0360u + ((uint32_t)v * 16u);
    const float    t0   = 0.012f;
    const grind drag = {t0, len_s[v], drag_a[v], BQ_BP, drag_f0[v], drag_f1[v], 0.7f,
                        in_frac[v], 1.0f, lump_t[v], seed};
    /* The water in the sand: the same stroke, an octave and a half down. */
    const grind wet = {t0, len_s[v], wet_a[v], BQ_LP, 300.0f, 680.0f, 0.7f, in_frac[v], 1.0f,
                       0.008f, seed + 1u};
    /* The tines coming clear at the end: a damp scuff, not a knock. */
    const burst lift = {t0 + len_s[v] - 0.02f, 0.20f, 0.006f, 0.030f, BQ_LP, 620.0f, 300.0f,
                        0.04f, 0.7f, seed + 2u};
    uint32_t r = seed + 0x77u;
    add_grind(w, n, &drag);
    add_grind(w, n, &wet);
    /* Shell: a steady scatter of dry ticks over the pull, thinning as it
     * ends, with a few harder knocks placed in it. */
    add_crackle(w, n, t0 + 0.01f, len_s[v] * 0.92f, 0.34f, 4200.0f, shell_d[v], seed + 3u);
    for (int s = 0; s < knocks[v]; s++) {
        r = (r * 1664525u) + 1013904223u;
        const float u = (float)(r >> 8) / 16777216.0f;
        add_shell(w, n, t0 + 0.04f + (u * (len_s[v] - 0.08f)), 0.34f - (0.06f * (float)s),
                  2600.0f + (900.0f * u), seed + 4u + (uint32_t)s);
    }
    if (catch_t[v] > 0.0f) {
        /* The tines snag and are pulled over: the band drops and the grain
         * coarsens for a moment, then the drag picks up again. */
        const grind snag = {catch_t[v], 0.075f, drag_a[v] * 0.7f, BQ_BP, drag_f1[v] * 0.55f,
                            drag_f0[v] * 0.6f, 1.1f, 0.18f, 2.0f, 0.009f, seed + 8u};
        const burst thud = {catch_t[v] + 0.004f, 0.22f, 0.003f, 0.020f, BQ_LP, 420.0f, 260.0f,
                            0.025f, 0.8f, seed + 9u};
        add_grind(w, n, &snag);
        add_burst(w, n, &thud);
    }
    add_burst(w, n, &lift);
    /* Wet sand does not hiss: above the shell there is nothing to hear, and
     * a bright drag would read as dry sand or as CUT. */
    filter_all(w, n, BQ_LP, 5600.0f, 0.7f);
    filter_all(w, n, BQ_HP, 180.0f, 0.7f);
}

/* Samphire picked by hand. A green stem does not crack the way a dry reed
 * does: it gives with a soft, low pop and a little water in it, so the snap
 * here is an octave or more below CUT's and is damped almost at once. After
 * it, the handful moving -- a brief soft brush with a few leaf ticks -- and
 * under everything a faint low pull as the stems come away from the mud.
 * The quietest work sound there is: he is picking, not striking. Three
 * takes: one stem or two, and how much of a handful comes with them. */
static void synth_gather(float *w, int n, int var)
{
    static const float snap_t[3][2] = {{0.010f, -1.0f}, {0.008f, 0.062f}, {0.013f, 0.048f}};
    static const float snap_f[]     = {1050.0f, 900.0f, 1250.0f};
    static const float ratio[]      = {1.0f, 1.42f, 1.91f};
    static const float tau[]        = {0.0035f, 0.0022f, 0.0014f};
    static const float amp[]        = {0.5f, 0.28f, 0.15f};
    static const float rustle_a[]   = {0.24f, 0.34f, 0.30f};
    static const float rustle_s[]   = {0.030f, 0.075f, 0.060f};
    const int      v    = var % 3;
    const uint32_t seed = 0x5eed0380u + ((uint32_t)v * 16u);
    /* The handful moving: soft, and nowhere near CUT's dry rattle. */
    const grind brush = {rustle_s[v], 0.150f, 0.30f, BQ_BP, 1600.0f, 2600.0f, 0.8f, 0.35f,
                         1.0f, 0.005f, seed + 1u};
    /* The stems coming out of the mud: felt, barely heard. */
    const grind pull = {0.004f, 0.120f, 0.22f, BQ_LP, 210.0f, 330.0f, 0.8f, 0.40f, 1.0f,
                        0.012f, seed + 2u};
    for (int s = 0; s < 2; s++) {
        if (snap_t[v][s] < 0.0f) {
            continue;
        }
        float fm[3];
        float am[3];
        const float fb = snap_f[v] * (1.0f + (0.18f * (float)s));
        for (int m = 0; m < 3; m++) {
            fm[m] = fb * ratio[m];
            am[m] = amp[m] * (1.0f - (0.25f * (float)s));
        }
        /* A soft tap, not a tick: the excitation is lowpassed hard, which is
         * the difference between a green stem and a dry one. */
        const impact hit = {snap_t[v][s], 0.0012f, 2600.0f, seed + 4u + (uint32_t)s};
        const burst  pop = {snap_t[v][s], 0.30f - (0.08f * (float)s), 0.0004f, 0.0035f, BQ_BP,
                            1500.0f, 800.0f, 0.006f, 0.9f, seed + 8u + (uint32_t)s};
        add_modes(w, n, &hit, fm, tau, am, 3);
        add_burst(w, n, &pop);
    }
    add_grind(w, n, &pull);
    add_grind(w, n, &brush);
    add_crackle(w, n, rustle_s[v] + 0.02f, 0.12f, rustle_a[v], 2600.0f, 3.5f, seed + 3u);
    /* Samphire is fleshy: it rustles soft and low, where a dry reed (CUT)
     * rattles bright. Nothing above 4.8 kHz belongs in a handful of it. */
    filter_all(w, n, BQ_LP, 4800.0f, 0.7f);
    filter_all(w, n, BQ_HP, 160.0f, 0.7f);
}

/* A thin wader call: a piping note, two or three harmonics over a little
 * breath, the pitch never quite steady and sagging as it goes. The wobble,
 * the breath and the sag are what keep it a bird -- a clean tone up here is
 * a slide whistle, which is the one thing this sound must not be. */
typedef struct {
    float    start_s;
    float    len_s;
    float    f0;
    float    drop;   /* of f0, lost over the note */
    float    amp;
    uint32_t seed;
} pipe;

static void add_pipe(float *w, int n, const pipe *p)
{
    static const float harm[3] = {1.0f, 0.40f, 0.11f};
    biquad air;
    const int s0  = at(p->start_s);
    const int len = at(p->len_s);
    float ph[3] = {0.0f, 0.0f, 0.0f};
    float wob   = 0.0f;
    rng_seed(p->seed);
    bq_init(&air, BQ_BP, p->f0 * 1.5f, 2.2f);
    for (int i = 0; i < len && s0 + i < n; i++) {
        const float t   = (float)i / (float)len;
        const float f   = p->f0 * (1.0f - (p->drop * t)) * wander(&wob);
        /* Struck on, held, let go: a call is not a decaying string. */
        /* Taken on rather than tongued: a thin call that snaps on is the
         * one hard edge left in a flock that now lifts gradually. */
        const float env = smooth01(t / 0.22f) * (1.0f - smooth01((t - 0.5f) / 0.5f));
        float y = 0.22f * bq_run(&air, noise());
        for (int h = 0; h < 3; h++) {
            const float inc = (f * (float)(h + 1)) / RATE_F;
            ph[h] += inc;
            if (ph[h] >= 1.0f) {
                ph[h] -= 1.0f;
            }
            y += harm[h] * sin_turns(ph[h]);
        }
        w[s0 + i] += p->amp * env * y;
    }
}

/* One bird going up: wingbeats, hard and quick at the launch and softening
 * as it gets away, each a soft-edged puff of low noise rather than a slap.
 * The rate eases off as it settles into flight and no two beats are the
 * same length, which is the difference between a bird and a helicopter. */
static void add_wingbeats(float *w, int n, float start_s, float amp, float rate_hz,
                          int beats, float band, uint32_t seed)
{
    float t = start_s;
    float a = amp;
    for (int b = 0; b < beats; b++) {
        /* The downstroke is the sound; the upstroke is a shadow of it, which
         * is what stops a beat reading as a single dry tap. */
        const float f  = band * (1.0f - (0.20f * ((float)b / (float)beats)));
        const float gap = 1.0f / rate_hz;
        const burst down = {t, a, 0.004f, 0.017f, BQ_BP, f * 1.35f, f * 0.75f, 0.030f, 1.5f,
                            seed + (uint32_t)b};
        const burst up   = {t + (gap * 0.45f), a * 0.38f, 0.008f, 0.014f, BQ_BP, f * 0.9f,
                            f * 0.7f, 0.020f, 1.3f, seed + 0x40u + (uint32_t)b};
        add_burst(w, n, &down);
        add_burst(w, n, &up);
        rng_seed(seed + 0x800u + (uint32_t)b);
        t += gap * (1.0f + (0.045f * (float)b)) * (1.0f + (0.14f * noise()));
        a *= 0.93f;
    }
}

/* WADERS FLUSHING: the flock that goes up off the flats ahead of the
 * water. A scatter of wingbeats -- not in step, because a flock lifting is
 * many birds each on its own -- with a few thin calls through it, and gone
 * inside a second and a half. It is heard from across open sand, so the top
 * is rolled off and one faint reflection trails it.
 *
 * Nothing here is a tune or a tidy interval: this has to read as something
 * going up over there, not as the game telling you something. */
#define BIRDS_MAX 7
#define CALLS_MAX 6

static float unit(void)
{
    return (noise() + 1.0f) * 0.5f;
}

static void synth_birds_up(float *w, int n, int var)
{
    /* Three flocks: a few birds close by, a bigger straggling lift, and a
     * small one that goes up all together. */
    static const int   k_birds[3]  = {5, 7, 6};
    static const int   k_calls[3]  = {4, 6, 4};
    /* How long the flock takes to be up. The third was 0.13 s -- near enough
     * to all together that the first wingbeat was the whole sound arriving
     * at once -- and is now the tightest of three lifts rather than a
     * single event. */
    static const float k_spread[3] = {0.40f, 0.52f, 0.26f}; /* TUNE */
    /* A bird that goes early is one bird; the body of the flock behind it is
     * what makes the noise. Weighting by lift time is what stops the sound
     * having a front edge. */
    static const float k_swell_s = 0.30f; /* TUNE */
    static const float k_callf[3]  = {2350.0f, 1950.0f, 2850.0f};
    const int v  = var % 3;
    const int nb = k_birds[v];
    const int nc = k_calls[v];
    float st[BIRDS_MAX];
    float amp[BIRDS_MAX];
    float rate[BIRDS_MAX];
    float band[BIRDS_MAX];
    int   beats[BIRDS_MAX];
    pipe  call[CALLS_MAX];
    /* Every layout number is drawn first, because the generators reseed the
     * noise as they run. */
    rng_seed(0x5eed0400u + (uint32_t)v);
    for (int b = 0; b < nb; b++) {
        const float u = unit();
        rate[b]  = 8.5f + (5.0f * unit());
        /* Clustered at the launch, but each bird also anywhere inside its
         * own beat: a flock in step is a helicopter. */
        st[b]    = (k_spread[v] * u * u) + (unit() / rate[b]);
        amp[b]   = (0.5f + (0.5f * unit())) * (0.22f + (0.78f * smooth01(st[b] / k_swell_s)));
        band[b]  = 240.0f + (280.0f * unit());
        beats[b] = 8 + (int)(5.5f * unit());
    }
    for (int c = 0; c < nc; c++) {
        const int   g = c / 2;                 /* two notes to a bird */
        const int   j = c % 2;
        const float f = k_callf[v] * (1.0f + (0.22f * ((float)g - 1.0f))) *
                        (1.0f - (0.04f * (float)j));
        /* The wings go first: the calls come as the flock is already up. */
        call[c].start_s = (0.19f + (0.34f * (float)g * unit())) + (0.130f * (float)j);
        call[c].len_s   = 0.070f + (0.045f * unit());
        call[c].f0      = f * (0.94f + (0.12f * unit()));
        call[c].drop    = 0.05f + (0.10f * unit());
        call[c].amp     = (j == 0 ? 0.052f : 0.036f) * (0.7f + (0.3f * unit()));
        call[c].seed    = 0x5eed0440u + ((uint32_t)v * 16u) + (uint32_t)c;
    }
    for (int b = 0; b < nb; b++) {
        add_wingbeats(w, n, st[b], amp[b], rate[b], beats[b], band[b],
                      0x5eed0480u + ((uint32_t)v * 64u) + ((uint32_t)b * 8u));
    }
    /* Wings are air, not hiss: the bandpass skirts still leave a wash three
     * octaves up, and that wash is what made the first pass read as surf.
     * It goes before the calls do, so the calls keep their edge. */
    filter_all(w, n, BQ_LP, 1600.0f, 0.7f);
    filter_all(w, n, BQ_LP, 2400.0f, 0.7f);
    for (int c = 0; c < nc; c++) {
        add_pipe(w, n, &call[c]);
    }
    /* Across the sand: one reflection, the top rolled off, and no boom under
     * the wings -- the device speaker would only turn that into a rattle. */
    add_echo(w, n, 0.115f, 0.16f);
    filter_all(w, n, BQ_LP, 5200.0f, 0.7f);
    filter_all(w, n, BQ_HP, 190.0f, 0.7f);
}

/* Filter a loop in place so its end still meets its start: the filter is
 * warmed on the loop's tail first, as the surf's are. */
static void filter_ring(float *w, int n, bq_type type, float fc, float q)
{
    biquad f;
    bq_init(&f, type, fc, q);
    for (int i = n - SURF_WARM; i < n; i++) {
        (void)bq_run(&f, w[i]);
    }
    for (int i = 0; i < n; i++) {
        w[i] = bq_run(&f, w[i]);
    }
}

#define WBED_EVT MS(260)
static float s_evt[WBED_EVT];

/* One blow of the distant work into s_evt: `kind` 0 a dark thud (a spade,
 * a heavy foot), 1 timber knocked (a few low wooden modes, quickly gone),
 * 2 a scrape or swish (something dragged or cut). */
static void work_blow(int kind, float lv, float u, uint32_t seed)
{
    static const float ratio[] = {1.0f, 1.7f, 2.6f};
    static const float tau[]   = {0.035f, 0.022f, 0.014f};
    static const float amp[]   = {0.7f, 0.35f, 0.18f};
    for (int i = 0; i < WBED_EVT; i++) {
        s_evt[i] = 0.0f;
    }
    if (kind == 0) {
        const burst b = {0.0f, lv, 0.004f, 0.035f, BQ_LP, 380.0f + (120.0f * u), 300.0f, 0.04f,
                         0.8f, seed};
        add_burst(s_evt, WBED_EVT, &b);
    } else if (kind == 1) {
        float f[3];
        float a[3];
        for (int m = 0; m < 3; m++) {
            f[m] = (220.0f + (90.0f * u)) * ratio[m];
            a[m] = amp[m] * lv * 0.45f;
        }
        const impact hit = {0.0f, 0.004f, 1800.0f, seed};
        add_modes(s_evt, WBED_EVT, &hit, f, tau, a, 3);
    } else {
        const burst b = {0.0f, lv * 0.35f, 0.02f, 0.05f, BQ_BP, 1300.0f, 900.0f, 0.08f, 0.9f,
                         seed};
        add_burst(s_evt, WBED_EVT, &b);
    }
}

/* Work going on a little way off, for the workers not heard one by one:
 * soft, dull blows of several kinds at uneven times, far enough off that
 * only the low body of each carries. Each blow is drawn on its own and
 * added round the loop, so one landing near the end wraps to the start and
 * the loop has no seam and no gap. */
static void synth_work_bed(float *w, int n, int var)
{
    (void)var;
    uint32_t r = 0x5eed0340u;
    float    t = 0.05f;
    for (int e = 0; e < 64 && t < sec(n); e++) {
        r = (r * 1664525u) + 1013904223u;
        const float u = (float)(r >> 8) / 16777216.0f; /* 0..1 */
        work_blow(e % 3, 0.45f + (0.55f * u), u, 0x5eed0350u + ((uint32_t)e * 4u));
        const int s0 = at(t);
        for (int i = 0; i < WBED_EVT; i++) {
            w[(s0 + i) % n] += s_evt[i];
        }
        r = (r * 1664525u) + 1013904223u;
        t += 0.22f + (0.5f * ((float)(r >> 8) / 16777216.0f)); /* 2-3 a second */
    }
    /* A little air under it, then distance: only the low body carries. */
    rng_seed(0x5eed0348u);
    for (int i = 0; i < n; i++) {
        w[i] += 0.04f * noise();
    }
    filter_ring(w, n, BQ_LP, 1100.0f, 0.6f);
    filter_ring(w, n, BQ_LP, 1800.0f, 0.6f);
    filter_ring(w, n, BQ_HP, 110.0f, 0.7f);
}

/* Storm wind: noise held to 500-2000 Hz, with a resonance that moves so it
 * howls a little. Every slow shape runs a whole number of cycles in the
 * loop, and the filters are warmed on the tail, so the end meets the start. */
static void synth_wind(float *w, int n, int var)
{
    (void)var;
    biquad hp;
    biquad lp1;
    biquad lp2;
    biquad howl;
    rng_seed(0x5eed0500u);
    for (int i = 0; i < n; i++) {
        w[i] = noise();
    }
    bq_init(&hp, BQ_HP, 550.0f, 0.7f);
    bq_init(&lp1, BQ_LP, 1800.0f, 0.7f);
    bq_init(&lp2, BQ_LP, 2400.0f, 0.7f);
    bq_init(&howl, BQ_BP, 900.0f, 4.0f);
    for (int k = 0; k < SURF_WARM + n; k++) {
        const int   i = k < SURF_WARM ? n - SURF_WARM + k : k - SURF_WARM;
        const float t = (float)i / (float)n;
        if ((i & 31) == 0) {
            bq_set(&howl, BQ_BP,
                   950.0f + (220.0f * sin_turns(t)) + (130.0f * sin_turns((3.0f * t) + 0.3f)),
                   4.0f);
        }
        const float x = w[i];
        const float y = bq_run(&lp2, bq_run(&lp1, bq_run(&hp, x))) + (0.7f * bq_run(&howl, x));
        /* Warm-up samples are still needed as input; only write the pass. */
        if (k >= SURF_WARM) {
            w[i] = y * (0.72f + (0.18f * sin_turns(t)) + (0.10f * sin_turns((2.0f * t) + 0.4f)));
        }
    }
}

/* A fire: a low breath of flame and sharp ticks at uneven times, a few of
 * them loud pops. Ticks are added round the loop, so there is no seam. */
static void synth_fire(float *w, int n, int var)
{
    (void)var;
    uint32_t r = 0x5eed0520u;
    float    t = 0.02f;
    rng_seed(0x5eed0521u);
    for (int i = 0; i < n; i++) {
        w[i] = 0.035f * noise();
    }
    filter_ring(w, n, BQ_LP, 700.0f, 0.6f);
    for (int e = 0; e < 96 && t < sec(n); e++) {
        r = (r * 1664525u) + 1013904223u;
        const float u = (float)(r >> 8) / 16777216.0f; /* 0..1 */
        const float a = (e % 7) == 3 ? 1.0f : 0.15f + (0.45f * u * u);
        const burst b = {0.0f, a, 0.0002f, 0.0012f + (0.003f * u), BQ_BP, 1500.0f + (2600.0f * u),
                         1500.0f + (2600.0f * u), 1.0f, 1.4f, 0x5eed0530u + (uint32_t)e};
        for (int i = 0; i < WBED_EVT; i++) {
            s_evt[i] = 0.0f;
        }
        add_burst(s_evt, WBED_EVT, &b);
        const int s0 = at(t);
        for (int i = 0; i < WBED_EVT; i++) {
            w[(s0 + i) % n] += s_evt[i];
        }
        r = (r * 1664525u) + 1013904223u;
        t += 0.015f + (0.11f * ((float)(r >> 8) / 16777216.0f));
    }
}

static void synth_fire_out(float *w, int n, int var)
{
    (void)var;
    const burst hiss = {0.0f, 0.7f, 0.012f, 0.12f, BQ_BP, 3200.0f, 1100.0f, 0.4f, 0.8f,
                        0x5eed0540u};
    add_burst(w, n, &hiss);
    add_crackle(w, n, 0.05f, 0.4f, 0.8f, 2200.0f, 8.0f, 0x5eed0541u);
}

static void synth_eat(float *w, int n, int var)
{
    (void)var;
    for (int k = 0; k < 2; k++) {
        const float t0 = 0.13f * (float)k;
        const burst bite = {t0, 0.8f, 0.006f, 0.018f, BQ_BP, 1300.0f, 800.0f, 0.04f, 1.0f,
                            0x5eed0550u + (uint32_t)k};
        add_burst(w, n, &bite);
        add_crackle(w, n, t0, 0.05f, 0.6f, 2400.0f, 30.0f, 0x5eed0560u + (uint32_t)k);
    }
}

/* A dull knock and a little grit: heavier than a step, no ring. */
static void synth_put_down(float *w, int n, int var)
{
    (void)var;
    const burst   thud = {0.0f, 0.9f, 0.003f, 0.025f, BQ_LP, 700.0f, 400.0f, 0.04f, 0.8f,
                          0x5eed0570u};
    const partial body = {0.0f, 240.0f, 0.4f, 0.03f, 0.003f};
    const burst   grit = {0.012f, 0.5f, 0.004f, 0.022f, BQ_BP, 1500.0f, 1100.0f, 0.04f, 1.0f,
                          0x5eed0571u};
    add_burst(w, n, &thud);
    add_partial(w, n, &body);
    add_burst(w, n, &grit);
}

/* --------------------------------------------------------------- storage -- */

/* `var` is the take; effects with one take ignore it. */
typedef void (*synth_fn)(float *w, int n, int var);

static const synth_fn k_synth[SFX_COUNT] = {
    synth_bell, synth_splash, synth_shout, synth_step_ground, synth_step_water,
    synth_chop, synth_mine, synth_build, synth_rally, synth_ui_move, synth_ui_ok,
    synth_ui_back, synth_surf, synth_tide, synth_roar, synth_gurgle, synth_dig,
    synth_cut, synth_rake, synth_gather, synth_work_bed, synth_birds_up, synth_wind,
    synth_fire, synth_fire_out, synth_eat, synth_put_down,
};

/* Normalise to the effect's peak and quantise. One-shots fade out over the
 * last eighth (at least 10 ms) so a decay cut short by the buffer length
 * tapers away instead of stopping; the loop is left alone because its end
 * must meet its start. */
static void store(sfx_id id, int var, float *w, int n)
{
    const int fade = n / 8 > MS(10) ? n / 8 : MS(10);
    float peak = 0.0f;
    if (sfx_is_loop(id) == 0) {
        for (int i = n - fade; i < n; i++) {
            w[i] *= (float)(n - 1 - i) / (float)fade;
        }
    }
    for (int i = 0; i < n; i++) {
        const float a = w[i] < 0.0f ? -w[i] : w[i];
        peak = a > peak ? a : peak;
    }
    const float g = peak > 0.0f ? (k_peak[id] * 32767.0f) / peak : 0.0f;
    int16_t *out = &s_pool[s_off[id][var]];
    for (int i = 0; i < n; i++) {
        const float v = w[i] * g;
        out[i] = (int16_t)(v < 0.0f ? v - 0.5f : v + 0.5f);
    }
}

void sfx_init(void)
{
    int off = 0;
    if (s_ready) {
        return;
    }
    for (int id = 0; id < SFX_COUNT; id++) {
        const int n = k_len[id];
        for (int var = 0; var < k_nvar[id]; var++) {
            s_off[id][var] = off;
            off += n;
            for (int i = 0; i < n; i++) {
                s_work[i] = 0.0f;
            }
            k_synth[id](s_work, n, var);
            store((sfx_id)id, var, s_work, n);
        }
    }
    s_ready = true;
}

int sfx_variants(sfx_id id)
{
    if ((int)id < 0 || id >= SFX_COUNT) {
        return 1;
    }
    return k_nvar[id];
}

sfx_buf_t sfx_get_variant(sfx_id id, int var)
{
    sfx_buf_t b = {NULL, 0, 0};
    if (s_ready && (int)id >= 0 && id < SFX_COUNT && var >= 0 && var < k_nvar[id]) {
        b.pcm  = &s_pool[s_off[id][var]];
        b.len  = k_len[id];
        b.loop = sfx_is_loop(id);
    }
    return b;
}

int sfx_is_loop(sfx_id id)
{
    return (id == SFX_SURF_LOOP || id == SFX_FLOOD_ROAR || id == SFX_WORK_BED ||
            id == SFX_WIND_LOOP || id == SFX_FIRE_LOOP) ? 1 : 0;
}

sfx_buf_t sfx_get(sfx_id id)
{
    return sfx_get_variant(id, 0);
}

const char *sfx_name(sfx_id id)
{
    if ((int)id < 0 || id >= SFX_COUNT) {
        return "?";
    }
    return k_name[id];
}
