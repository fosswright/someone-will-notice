#ifndef TW_SFX_H
#define TW_SFX_H

#include <stdint.h>

/* Procedural sound effects: synthesised once at start-up into static mono
 * buffers. No asset files, no malloc. */

#define SFX_RATE 48000 /* matches audioserver's native rate */

/* Some effects come in several takes of the same length, so a sound heard
 * over and over (footsteps, chopping) is never the same twice running. */
#define SFX_MAX_VARIANTS 5

/* What SFX_SHOUT is. The original call reads well and stays; the others
 * are alternatives kept buildable so they can be heard (build with
 * -DSFX_SHOUT_STYLE=0, say). */
#define SHOUT_VOICE    0 /* a distant human call, "ho!" / "hey!" */
#define SHOUT_WHISTLE  1 /* a short two-note human whistle */
#define SHOUT_CONCH    2 /* a breathy conch-shell hoot */
#define SHOUT_ORIGINAL 3 /* the first "Hey!": buzzy voice through vowel formants */
#ifndef SFX_SHOUT_STYLE
#define SFX_SHOUT_STYLE SHOUT_ORIGINAL /* TUNE */
#endif

typedef enum {
    SFX_BELL,
    SFX_SPLASH,
    SFX_SHOUT,
    SFX_FOOTSTEP_GROUND,
    SFX_FOOTSTEP_WATER,
    SFX_CHOP,
    SFX_MINE,
    SFX_BUILD,
    SFX_RALLY,
    SFX_UI_MOVE,
    SFX_UI_OK,
    SFX_UI_BACK,
    SFX_SURF_LOOP,
    SFX_TIDE_TURN,  /* the sea drawing back: a long backwash over sand and shingle */
    SFX_FLOOD_ROAR, /* loop: the flood coming up the creeks */
    SFX_GURGLE,     /* a creek filling near the leader */
    SFX_DIG,        /* spade into packed wet clay: the bite, the load, the suck of it coming free */
    SFX_CUT,        /* a blade through reeds: a bright swick, stem snaps, a dry rustle */
    SFX_RAKE,       /* a rake dragged through wet sand and shell */
    SFX_GATHER,     /* greens picked: a soft stem snap and a rustle */
    SFX_WORK_BED,   /* loop: a busy site further off, for workers not heard one by one */
    SFX_BIRDS_UP,   /* waders flushing off the flats ahead of the water */
    SFX_WIND_LOOP,  /* loop: a storm blowing */
    SFX_FIRE_LOOP,  /* loop: a fire crackling close by */
    SFX_FIRE_OUT,   /* a fire dying: a short hiss and the last ticks */
    SFX_EAT,        /* two soft bites */
    SFX_PUT_DOWN,   /* a load set on the ground */
    SFX_COUNT
} sfx_id;

typedef struct {
    const int16_t *pcm; /* mono, SFX_RATE */
    int            len; /* samples */
    int            loop; /* 1: seamless when played end-to-start */
} sfx_buf_t;

/* Synthesise every effect. Idempotent; costs tens of ms on the device. */
void sfx_init(void);

/* The buffer for `id` (its first take); len 0 before sfx_init or for an
 * invalid id. */
sfx_buf_t sfx_get(sfx_id id);

/* How many takes `id` has (at least 1), and take `var` of it. Every take of
 * an effect has the same length. */
int       sfx_variants(sfx_id id);
sfx_buf_t sfx_get_variant(sfx_id id, int var);

/* 1 for the effects that are loops (beds), not one-shots. */
int sfx_is_loop(sfx_id id);

/* Upper-case name, e.g. "BELL", for logs and --audiotest. */
const char *sfx_name(sfx_id id);

#endif /* TW_SFX_H */
