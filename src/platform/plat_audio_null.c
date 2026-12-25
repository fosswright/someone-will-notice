/* Headless audio: the default when no backend is selected. Init reports
 * failure so the mixer knows it is silent and skips rendering entirely. */
#include "audio.h"

#if !defined(TW_AUDIO_SDL) && !defined(TW_AUDIO_MIYOO)

bool plat_audio_init(int rate_hz)
{
    (void)rate_hz;
    return false;
}

int plat_audio_frames_wanted(void)
{
    return 0;
}

void plat_audio_write(const int16_t *interleaved, int frames)
{
    (void)interleaved;
    (void)frames;
}

void plat_audio_shutdown(void)
{
}

const char *plat_audio_describe(void)
{
    return "null: silent";
}

#else
typedef int tw_plat_audio_null_disabled;
#endif
