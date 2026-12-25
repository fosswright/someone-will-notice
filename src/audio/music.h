#ifndef TW_MUSIC_H
#define TW_MUSIC_H

#include <stdint.h>

/* Generative music: short, slow, sparse pieces in a minor mode, composed and
 * synthesised as they play (a plucked string, a wooden mallet, a breathy
 * low flute and a bowed pad, through a small reverb), with minutes of
 * silence between them. The mixer renders it as its own bus.
 *
 * The flood silences it: as the danger rises the music thins and fades, and
 * once it is close the piece is abandoned; no piece starts under it. When
 * the tide turns after that, a piece comes back soon.
 * Fixed memory, no malloc; a few float operations per voice per sample,
 * and nothing at all during the silences. */

#define MUSIC_VOL_DEFAULT 60 /* TUNE: 0..100; at 100 a piece peaks near -10 dBFS, under the effects */

/* Called by mixer_init: clears every voice and schedules the first piece. */
void music_init(void);

/* Pieces vary with this (the game passes something from the clock). */
void music_seed(uint32_t seed);

/* Every frame: the flood roar level 0..100 (the mixer's roar bed), whether
 * the tide is rising, and how long until the water reaches the ground he
 * stands on, in ticks (-1: not this rise).
 *
 * THE TIDE IS THE INPUT, NOT THE ROAR. The roar belongs to the channels and
 * is near-silent on open flats, so a score that retreated only from what it
 * could hear would sit there playing while the water closed in across the
 * mud. The score answers to whichever is the greater danger: the roar it can
 * hear, or the clock it cannot. */
void music_set_flood(int roar, int rising, int arrive_eta);

/* 0 is off. 0..100. */
void music_set_volume(int vol);
int  music_volume(void);

/* Mixer side: add `frames` stereo frames into the Q10 accumulator
 * (int16 range times 1024). `duck` non-zero while a shout or an alarm
 * sounds, so the music steps back under it. frames <= 1024. */
void music_render(int32_t *acc, int frames, int duck);

/* --- tools and logs -------------------------------------------------------- */

/* Begin a piece now, ignoring the silence (not the flood). */
void music_start_now(void);

/* 0 silent, 1 a piece is playing, 2 its last notes are ringing out. */
int music_state(void);

/* The bus gain from volume, flood fade and ducking, 0..1000. This is an
 * OUTPUT of music_render, so it reads 0 in a run with no audio sink. */
int music_gain_permille(void);

/* The danger the score is currently giving way to, 0..100: the greater of
 * the roar and the tide's own time-to-arrival. Set by music_set_flood, so a
 * headless run can log what the music was told even where nothing renders. */
int music_flood_press(void);

/* Pieces begun so far, and a line describing the latest. */
uint32_t    music_pieces(void);
const char *music_describe(void);

/* Static memory the music uses, in bytes. */
uint32_t music_ram_bytes(void);

#endif /* TW_MUSIC_H */
