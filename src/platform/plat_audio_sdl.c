/* Desktop audio: SDL2's queue API, so there is no callback thread touching
 * mixer state. Compiled only with -DTW_AUDIO_SDL. */
#include "audio.h"

#if defined(TW_AUDIO_SDL)

#include <SDL.h>
#include <stdio.h>

/* ~43 ms at 48 kHz: two game frames of slack plus one SDL period. */
#define SDL_LEAD_FRAMES 2048 /* TUNE */
#define SDL_PERIOD      512  /* TUNE */

static SDL_AudioDeviceID s_dev;
static char s_desc[96] = "sdl: closed";

bool plat_audio_init(int rate_hz)
{
    SDL_AudioSpec want;
    SDL_AudioSpec have;

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        (void)snprintf(s_desc, sizeof s_desc, "sdl: init failed: %s", SDL_GetError());
        return false;
    }
    SDL_zero(want);
    want.freq     = rate_hz;
    want.format   = AUDIO_S16SYS;
    want.channels = PLAT_AUDIO_CHANNELS;
    want.samples  = SDL_PERIOD;
    want.callback = NULL; /* queue mode */
    /* allowed_changes = 0: SDL converts to whatever the hardware wants, so
     * the mixer only ever sees the rate it asked for. */
    s_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (s_dev == 0) {
        (void)snprintf(s_desc, sizeof s_desc, "sdl: open failed: %s", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return false;
    }
    (void)snprintf(s_desc, sizeof s_desc, "sdl: %s, %d Hz s16 stereo, lead %d",
                   SDL_GetCurrentAudioDriver(), have.freq, SDL_LEAD_FRAMES);
    SDL_PauseAudioDevice(s_dev, 0);
    return true;
}

int plat_audio_frames_wanted(void)
{
    if (s_dev == 0) {
        return 0;
    }
    const Uint32 queued = SDL_GetQueuedAudioSize(s_dev) / (2u * PLAT_AUDIO_CHANNELS);
    if (queued >= SDL_LEAD_FRAMES) {
        return 0;
    }
    return SDL_LEAD_FRAMES - (int)queued;
}

void plat_audio_write(const int16_t *interleaved, int frames)
{
    if (s_dev == 0 || frames <= 0) {
        return;
    }
    const Uint32 bytes = (Uint32)frames * 2u * PLAT_AUDIO_CHANNELS;
    (void)SDL_QueueAudio(s_dev, interleaved, bytes);
}

void plat_audio_shutdown(void)
{
    if (s_dev != 0) {
        SDL_CloseAudioDevice(s_dev);
        s_dev = 0;
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
    (void)snprintf(s_desc, sizeof s_desc, "sdl: closed");
}

const char *plat_audio_describe(void)
{
    return s_desc;
}

#else
typedef int tw_plat_audio_sdl_disabled;
#endif
