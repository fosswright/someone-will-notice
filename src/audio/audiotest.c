/* --audiotest: play every effect once with its name printed, then the pan,
 * earshot and pile-up checks. For a person listening on the device, so each
 * line says what they should hear. Blocks for about a minute. */
#include "audiotest.h"

#include <stddef.h>
#include <stdio.h>
#include <time.h>

#include "mixer.h"

#define TICK_US 16667 /* one 60 Hz frame */

static uint64_t s_worst_us;

static uint64_t now_us(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return ((uint64_t)ts.tv_sec * 1000000u) + ((uint64_t)ts.tv_nsec / 1000u);
}

/* Run the audio side of the main loop for `ms`: update, sleep a frame. */
static void pump(int ms)
{
    const int ticks = (ms * 1000) / TICK_US;
    for (int i = 0; i < ticks; i++) {
        const uint64_t a = now_us();
        audio_update();
        const uint64_t d = now_us() - a;
        s_worst_us = d > s_worst_us ? d : s_worst_us;
        const struct timespec ts = {0, TICK_US * 1000L};
        (void)nanosleep(&ts, NULL);
    }
}

/* Pump until every one-shot has finished (bounded), then a short gap. */
static void drain(int max_ms)
{
    for (int waited = 0; waited < max_ms && mixer_active_voices() > 0; waited += 50) {
        pump(50);
    }
    pump(400);
}

static void say(const char *what)
{
    printf("%s\n", what);
    (void)fflush(stdout);
}

int audio_selftest(void)
{
    const bool ok = audio_init();
    printf("audiotest: backend: %s\n", audio_backend());
    if (!ok) {
        say("audiotest: AUDIO DID NOT OPEN -- the game would run silent");
        return 1;
    }
    for (int k = 0; k < SFX_COUNT; k++) {
        const sfx_buf_t b = sfx_get((sfx_id)k);
        if (sfx_is_loop((sfx_id)k)) {
            continue;
        }
        printf("[%2d/%d] %-16s %.2f s\n", k + 1, SFX_COUNT, sfx_name((sfx_id)k),
               (double)b.len / AUDIO_RATE);
        (void)fflush(stdout);
        audio_play((sfx_id)k, 100, 0);
        drain(6000);
    }
    say("[loop] SURF_LOOP        ambient for 10 s: two waves per 8 s loop; listen for a click at 8 s");
    audio_set_ambient(100);
    pump(10000);
    audio_set_ambient(0);
    pump(1000);

    say("[loop] FLOOD_ROAR       8 s: rising from the left, full, then swinging right; click at 6 s?");
    audio_set_roar(35, -80);
    pump(2500);
    audio_set_roar(100, 0);
    pump(3000);
    audio_set_roar(100, 80);
    pump(2500);
    audio_set_roar(0, 0);
    pump(2000);

    say("[pan] SHOUT left, centre, right");
    audio_play(SFX_SHOUT, 100, -100);
    drain(2000);
    audio_play(SFX_SHOUT, 100, 0);
    drain(2000);
    audio_play(SFX_SHOUT, 100, 100);
    drain(2000);

    say("[earshot] SHOUT at 2, 10, 18, 23 tiles to the right: quieter each time");
    static const int dist[] = {2, 10, 18, 23};
    for (size_t i = 0; i < sizeof dist / sizeof dist[0]; i++) {
        audio_play_at(SFX_SHOUT, 100, dist[i], 0);
        drain(2000);
    }

    say("[pile-up] everything at once over the surf: loud, no crackle");
    audio_set_ambient(100);
    for (int k = 0; k < SFX_COUNT; k++) {
        audio_play((sfx_id)k, 100, 0);
    }
    drain(6000);
    audio_set_ambient(0);
    pump(800);

    printf("audiotest: done. worst audio_update %llu us. backend now: %s\n",
           (unsigned long long)s_worst_us, audio_backend());
    audio_shutdown();
    return 0;
}
