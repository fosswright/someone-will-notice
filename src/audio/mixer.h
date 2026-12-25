#ifndef TW_MIXER_H
#define TW_MIXER_H

#include <stdbool.h>
#include <stdint.h>

#include "sfx.h"

/* Game-facing audio. Everything here is safe to call when audio failed to
 * open: it does nothing, and the game runs silent.
 *
 * Call audio_update() once per frame from the main loop; that is where
 * mixing happens, on the game thread, so there is no audio thread and no
 * lock. */

#define AUDIO_RATE   SFX_RATE
#define AUDIO_VOICES 12 /* TUNE: one-shots at once; the surf bed is extra */

/* Synthesise the effects and open the platform sink. Returns false if the
 * game will be silent. Never fatal. */
bool audio_init(void);
void audio_shutdown(void);

/* One line on the backend and its state, for the log. */
const char *audio_backend(void);

/* Tops up the platform sink. Once per frame. */
void audio_update(void);

/* vol 0..100, pan -100 (left) .. 100 (right). */
void audio_play(sfx_id id, int vol, int pan);

/* A sound at (dx, dy) tiles from the listener. Quieter with distance and
 * silent beyond earshot; panned by dx. For shouts and far work. */
void audio_play_at(sfx_id id, int vol, int dx, int dy);

/* EARSHOT IS THE SITE'S (site_earshot), and the game hands it over every
 * frame. The offline renders and the audio test have no site to ask, so until
 * told the mixer uses this coast's figure. */
#define AUDIO_EARSHOT_OFFLINE 24
void audio_set_earshot(int tiles);

/* Surf bed, 0..100. Glides to the new level over about half a second, so it
 * can be set every frame from the tide. */
void audio_set_ambient(int level);

/* Flood roar bed, 0..100, panned -100..100 toward the front. Swells to the
 * new level over about a second and a half, so it can be set every frame. */
void audio_set_roar(int level, int pan);

/* Distant-work bed, 0..100, panned -100..100: the workers not heard one by
 * one. Glides over about 0.7 s, so it can be set every frame. */
void audio_set_workbed(int level, int pan);

/* Storm wind bed, 0..100. Glides, so it can be set every frame. */
void audio_set_wind(int level);

/* Fire crackle bed, 0..100, panned -100..100. */
void audio_set_fire(int level, int pan);

/* --- for tools and tests ------------------------------------------------ */

/* Make the mixer live without a platform sink, for offline rendering. */
void mixer_init(void);

/* Mix `frames` interleaved stereo frames into `out`. */
void mixer_render(int16_t *out, int frames);

/* One-shot voices currently sounding. */
int mixer_active_voices(void);

#endif /* TW_MIXER_H */
