#ifndef TW_ALERTS_H
#define TW_ALERTS_H

/* Hearing the colony (DESIGN step 7): drains the sim's event bus each frame
 * and turns what the leader hears into a message line, an edge arrow or a
 * "!" over the speaker, and a sound. Critical shouts pause the sim and pan
 * the camera to the speaker. Also owns the game's audio plumbing that is not
 * an event: footsteps, the surf bed, the bell, UI clicks, and the one present
 * call that keeps the mixer fed. */

#include <stdint.h>

#include "platform.h"

/* HOW FAR A SHOUT CARRIES, in tiles, and a tile is two metres. It is
 * the mixer's radius and the radius of the relay: the distance
 * at which one living colonist hears another shouting.
 *
 * IT IS THE SITE'S AND THE DAY'S, NOT A CONSTANT: `site_earshot_toward`
 * (site.h) derives it from the world's shout against this site's ambient,
 * moved by today's surf and, on a windy day, by whether the listener is
 * down- or upwind; the chronicle's "died alone" reads the same number. This
 * coast gives 24 on an ordinary day. A shout going unheard was never a
 * radius problem: it was measured from the wrong person.
 *
 * IT IS THE ALARM'S REACH, NOT THE SENTENCE'S. ISO 9921 penalises shouting
 * for intelligibility, so on a surf coast words carry about 5 tiles, gist
 * about 9, alert-and-bearing about 16, might-notice about 32. The relay needs the alert.
 *
 * NO NIGHT TERM: surf does not sleep; a quiet night is a calm sea's.
 *
 * `alert_earshot` is today's with no wind term (the mixer's radius);
 * `alert_earshot_from` is today's for a listener at `to`, shouted from
 * `from`. */
int alert_earshot(void);
int alert_earshot_from(int32_t from, int32_t to);
#define ALERT_REPEAT_MS   10000u /* TUNE: same kind from the same pawn */
#define ALERT_ARROW_MS    2000u  /* TUNE: edge arrow / "!" lifetime */
#define ALERT_PAN_MS      300u   /* TUNE: critical: pan to the speaker */
#define ALERT_HOLD_MS     1200u  /* TUNE: ... hold there, then snap back */

/* New world: forget speakers, queues, footstep state. */
void alerts_reset(void);

/* Once per frame, after the sim ticked and before input: injected test
 * events, the bus, footsteps, surf, bell, and the critical pan's camera. */
void alerts_frame(uint64_t now_ms);

/* Nonzero while a critical shout holds the game: no sim ticks, no input. */
int alerts_hold(void);
/* A press during that hold: the look is over. */
void alerts_look_done(void);

/* 1 once per high water drained from the bus (the autosave hook). */
int alerts_take_high_tide(void);

/* How the most recent death this run came: ALERTS_DEATH_WATER, a NEED_*
 * (hunger, cold, exhaustion), or ALERTS_DEATH_NONE. Picks the fall card. */
#define ALERTS_DEATH_NONE  (-2)
#define ALERTS_DEATH_WATER (-1)
int alerts_take_lost(int *who, int *heard);   /* a companion's death to tell, once */
int alerts_last_death(void);
/* The leader died and the lead passed: once per death. */
int alerts_take_succession(int *dead, int *heir);

/* Nonzero while something alerts draws is on screen (forces full redraws). */
int alerts_visible(void);

/* Edge arrows and "!" bubbles, over the world view. */
void alerts_draw(fb_t *fb);

/* UI click for this frame's buttons, given the mode before and after input. */
void alerts_ui_keys(int mode_before, int mode_after, uint32_t edge);

/* The game's only present: tops up audio, then flips. Counts presents so
 * --inject frames line up with --shot-at frames. */
void tw_present(const rect_t *dirty, int n);

/* Top up the audio sink now, before a frame's heavy work (the sim batch
 * and the redraw), so a slow frame does not starve it. tw_present tops up
 * again. */
void tw_audio_topup(void);

/* Open audio (never fatal). With `offline` set and no sink (headless),
 * the mixer still runs: each present renders one frame of samples into a
 * scratch buffer, so a headless run exercises and times the real mixing. */
void alerts_audio_start(int offline);
void alerts_audio_stop(void);   /* prints the mixer's cost */

/* Last audio_update (or offline render) cost in microseconds, by the
 * platform clock: 0 under headless's virtual clock, so shots stay stable. */
uint32_t alerts_mix_us_last(void);

/* --inject "F:KIND:PAWN[:OTHER][,...]" (repeatable): push an event onto the
 * bus before present F. KIND is a name (CUT_OFF) or number; PAWN is an index,
 * "far" / "near" (living colonist farthest from / nearest to the leader),
 * "leader", or -1. Returns 0 on a malformed spec. */
int alerts_inject_args(int argc, char **argv);

/* --roar-log: print the flood scan and the roar each scan (headless checks). */
void alerts_roar_log(int on);

/* --events: print every sim event as it is drained, before the game decides
 * what the leader hears. A line per event:
 *   event: tick N KIND pawn P tile C,R other O
 * This is what tools/autoplay.py plays off. */
void alerts_events_log(int on);

/* How many events of `kind` the sim has pushed since alerts_reset, heard or
 * not (--dev-where's status line). */
uint32_t alerts_told(int kind);

#endif /* TW_ALERTS_H */
