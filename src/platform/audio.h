#ifndef TW_PLAT_AUDIO_H
#define TW_PLAT_AUDIO_H

#include <stdbool.h>
#include <stdint.h>

/* Platform audio: a push-model PCM sink. Game code never includes this; it
 * talks to src/audio/mixer.h, which is the only caller.
 *
 * Push rather than a callback so the mixer runs on the game thread and needs
 * no lock: once per frame the mixer asks how many frames the sink wants,
 * renders exactly that many and writes them.
 *
 * Exactly one backend is compiled in, chosen by a define:
 *   TW_AUDIO_SDL    plat_audio_sdl.c    desktop, SDL2 queue
 *   TW_AUDIO_MIYOO  plat_audio_miyoo.c  device, OSS /dev/dsp via Onion's shim
 *   (neither)       plat_audio_null.c   headless, swallows everything
 * The others compile to nothing, so a wildcard over src/platform/ is safe.
 *
 * Format is fixed: signed 16-bit native-endian, interleaved stereo. */

#define PLAT_AUDIO_CHANNELS 2

/* Open the sink at `rate_hz`. False means no audio; every other call is then
 * a harmless no-op and the game runs silent. Never fatal. */
bool plat_audio_init(int rate_hz);

/* Stereo frames the sink wants right now to stay its target lead (a TUNE
 * constant in each backend) ahead of playback.
 * 0 when closed or already full. Bounded by the backend's own cap. */
int plat_audio_frames_wanted(void);

/* Queue `frames` interleaved stereo frames. May block briefly on device. */
void plat_audio_write(const int16_t *interleaved, int frames);

void plat_audio_shutdown(void);

/* Human-readable backend name and state, for logs and --audiotest. */
const char *plat_audio_describe(void);

#endif /* TW_PLAT_AUDIO_H */
