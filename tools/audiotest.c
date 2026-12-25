/* Standalone --audiotest, so the device audio path can be tried before the
 * game is wired up. Build lines are in the audio integration notes. */
#include "audiotest.h"

int main(void)
{
    return audio_selftest();
}
