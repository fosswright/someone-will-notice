/* sfx2wav: render every procedural effect to <dir>/<NAME>.wav (mono, 16-bit,
 * 48 kHz), plus MIX_DEMO.wav, a stereo pass through the real mixer (surf bed,
 * panned one-shots, a deliberate pile-up to exercise the limiter). Prints the
 * synthesis time and the mixer's cost per game frame.
 *
 *   cc -std=c99 -O2 -D_POSIX_C_SOURCE=200809L -Isrc/audio -Isrc/platform \
 *      tools/sfx2wav.c src/audio/sfx.c src/audio/mixer.c \
 *      src/platform/plat_audio_null.c -o build/host/sfx2wav
 *   build/host/sfx2wav build/sfx
 *
 *   build/host/sfx2wav build/sfx busy
 * also renders BUSY_OLD.wav and BUSY_NEW.wav: six colonists digging, cutting
 * and building a few tiles from the leader for 60 s (he digs too from 20 s to
 * 40 s), heard through the old work-sound rule (every stroke) and through
 * worksnd, and BUSY_HITS.csv, one line per stroke heard.
 *
 * Verification of the WAVs lives in tools/sfxcheck.py. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "mixer.h"
#include "sfx.h"
#include "worksnd.h"

#define DEMO_SECONDS 12
#define DEMO_FRAMES  (DEMO_SECONDS * AUDIO_RATE)
#define GAME_FRAME   800 /* 48000 / 60 */

static int16_t s_demo[2 * DEMO_FRAMES];

#define BUSY_SECONDS 60
#define BUSY_FRAMES  (BUSY_SECONDS * AUDIO_RATE)
static int16_t s_busy[2 * BUSY_FRAMES];

static uint64_t now_us(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return ((uint64_t)ts.tv_sec * 1000000u) + ((uint64_t)ts.tv_nsec / 1000u);
}

static void put_u32(FILE *f, uint32_t v)
{
    const unsigned char b[4] = {(unsigned char)(v & 0xffu), (unsigned char)((v >> 8) & 0xffu),
                                (unsigned char)((v >> 16) & 0xffu), (unsigned char)(v >> 24)};
    (void)fwrite(b, 1, 4, f);
}

static void put_u16(FILE *f, uint32_t v)
{
    const unsigned char b[2] = {(unsigned char)(v & 0xffu), (unsigned char)((v >> 8) & 0xffu)};
    (void)fwrite(b, 1, 2, f);
}

static int write_wav(const char *path, const int16_t *pcm, int frames, int channels)
{
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        perror(path);
        return 1;
    }
    const uint32_t bytes = (uint32_t)frames * (uint32_t)channels * 2u;
    (void)fwrite("RIFF", 1, 4, f);
    put_u32(f, 36u + bytes);
    (void)fwrite("WAVEfmt ", 1, 8, f);
    put_u32(f, 16u);
    put_u16(f, 1u); /* PCM */
    put_u16(f, (uint32_t)channels);
    put_u32(f, (uint32_t)AUDIO_RATE);
    put_u32(f, (uint32_t)AUDIO_RATE * (uint32_t)channels * 2u);
    put_u16(f, (uint32_t)channels * 2u);
    put_u16(f, 16u);
    (void)fwrite("data", 1, 4, f);
    put_u32(f, bytes);
    for (int i = 0; i < frames * channels; i++) {
        put_u16(f, (uint32_t)(uint16_t)pcm[i]);
    }
    return fclose(f) == 0 ? 0 : 1;
}

/* A little scene: surf rising, footsteps left to right, chopping, a shout
 * from far right, the bell, then everything at once. */
static void demo_events(int frame)
{
    const int t = frame * GAME_FRAME; /* sample time of this game frame */
    const int s = AUDIO_RATE;
    if (frame == 0) {
        audio_set_ambient(100);
    }
    for (int k = 0; k < 8; k++) {
        if (frame == ((s / 2) + ((k * s * 2) / 5)) / GAME_FRAME) {
            audio_play(k < 5 ? SFX_FOOTSTEP_GROUND : SFX_FOOTSTEP_WATER, 90, -80 + (k * 20));
        }
    }
    if (t == 4 * s) {
        audio_play(SFX_CHOP, 90, -30);
    }
    if (t == (4 * s) + (s / 2)) {
        audio_play(SFX_CHOP, 90, -30);
    }
    if (t == 5 * s) {
        audio_play_at(SFX_SHOUT, 100, 14, -3);
    }
    if (t == 6 * s) {
        audio_play(SFX_BELL, 100, 0);
    }
    if (t == 7 * s) {
        audio_set_roar(90, -60); /* the flood from the left, over the surf */
    }
    if (t == (7 * s) + (s / 2)) {
        audio_play(SFX_GURGLE, 80, -40);
    }
    if (t == 9 * s) {
        for (int k = 0; k < SFX_COUNT; k++) {
            audio_play((sfx_id)k, 100, 0);
        }
    }
}

/* --- the busy scene -------------------------------------------------------- */

/* The sim's side: a stroke every 16 ticks per worker, staggered by index
 * (SIM_WORK_HIT_TICKS in src/sim/sim.h), 20 ticks a second against 60 Hz. */
#define BUSY_TICK_FRAMES 3
#define BUSY_HIT_TICKS   16

typedef struct {
    sfx_id id;
    int    dx;
    int    dy;
} busy_worker;

/* 0 is the leader, digging at his feet from 20 s to 40 s. */
static const busy_worker k_busy[] = {
    {SFX_DIG, 0, 0},  {SFX_DIG, 2, 1},   {SFX_DIG, 3, -2}, {SFX_CUT, -4, 1},
    {SFX_CUT, -5, 3}, {SFX_BUILD, 1, 5}, {SFX_BUILD, 6, 4},
};
#define BUSY_N ((int)(sizeof k_busy / sizeof k_busy[0]))

/* The hammering rule in src/game/alerts.c (hammer_take), copied: a burst of
 * three, then one stroke per 3-5 s, per worker and for all together. */
typedef struct {
    uint32_t hit, play, gap;
    int      n;
} hammer_t;

static hammer_t s_ham[BUSY_N + 1];

static int hammer_take(hammer_t *h, uint32_t frame)
{
    if ((frame - h->hit) >= 240u) {
        h->n = 0;
    }
    h->hit = frame;
    const int play = (h->n < 3) || ((frame - h->play) >= h->gap);
    h->n += (h->n < 3) ? 1 : 0;
    if (play) {
        h->play = frame;
        h->gap = 180u + (((frame * 2654435761u) >> 16) % 121u);
    }
    return play;
}

static int hammer_heard(int who, uint32_t frame)
{
    return hammer_take(&s_ham[who], frame) && hammer_take(&s_ham[BUSY_N], frame);
}

/* The old rule, before worksnd: every stroke in range played where it
 * landed, a cap of two a frame, dig as MINE and cut as CHOP. */
static int old_rule(int w, uint32_t frame, int *left)
{
    sfx_id id = k_busy[w].id;
    if (*left <= 0 || (id == SFX_BUILD && !hammer_heard(w, frame))) {
        return 0;
    }
    (*left)--;
    id = id == SFX_DIG ? SFX_MINE : (id == SFX_CUT ? SFX_CHOP : id);
    audio_play_at(id, k_busy[w].id == SFX_BUILD ? 60 : 90, k_busy[w].dx, k_busy[w].dy);
    return 1;
}

static int new_rule(int w, uint32_t frame, int *left)
{
    const sfx_id id = k_busy[w].id;
    const int may = *left > 0 && (id != SFX_BUILD || hammer_heard(w, frame));
    const int played = worksnd_hit(w, id, id == SFX_BUILD ? 60 : 90, k_busy[w].dx,
                                   k_busy[w].dy, w == 0, may, (frame * 1000u) / 60u);
    *left -= played;
    return played;
}

static int render_busy(const char *dir, int use_new, FILE *csv)
{
    char path[512];
    const int frames = BUSY_FRAMES / GAME_FRAME;
    int heard = 0;
    int told = 0;
    mixer_init();
    worksnd_reset();
    for (int k = 0; k <= BUSY_N; k++) {
        s_ham[k].hit = s_ham[k].play = s_ham[k].gap = 0u;
        s_ham[k].n = 0;
    }
    audio_set_ambient(30);
    for (int f = 0; f < frames; f++) {
        int left = 2;
        if (f % BUSY_TICK_FRAMES == 0) {
            const int tick = f / BUSY_TICK_FRAMES;
            const int sec = f / 60;
            for (int w = 0; w < BUSY_N; w++) {
                if ((tick + w) % BUSY_HIT_TICKS != 0 || (w == 0 && (sec < 20 || sec >= 40))) {
                    continue;
                }
                told++;
                if (use_new ? new_rule(w, (uint32_t)f, &left) : old_rule(w, (uint32_t)f, &left)) {
                    heard++;
                    fprintf(csv, "%s,%.3f,%d,%s\n", use_new ? "new" : "old", f / 60.0, w,
                            sfx_name(k_busy[w].id));
                }
            }
        }
        if (use_new) {
            worksnd_frame((uint32_t)((f * 1000) / 60));
            if (f % 60 == 0) {
                fprintf(csv, "bed,%.3f,%d,%d\n", f / 60.0, worksnd_bed_level(), worksnd_busy());
            }
        } else {
            audio_set_workbed(0, 0);
        }
        mixer_render(&s_busy[(size_t)2 * (size_t)f * GAME_FRAME], GAME_FRAME);
    }
    printf("busy %s: %d strokes, %d heard (%.2f a second)\n", use_new ? "new" : "old", told,
           heard, heard / (double)BUSY_SECONDS);
    (void)snprintf(path, sizeof path, "%s/BUSY_%s.wav", dir, use_new ? "NEW" : "OLD");
    return write_wav(path, s_busy, BUSY_FRAMES, 2);
}

static int busy_scene(const char *dir)
{
    char path[512];
    (void)snprintf(path, sizeof path, "%s/BUSY_HITS.csv", dir);
    FILE *csv = fopen(path, "w");
    if (csv == NULL) {
        perror(path);
        return 1;
    }
    int rc = render_busy(dir, 0, csv);
    rc |= render_busy(dir, 1, csv);
    return (fclose(csv) == 0 ? 0 : 1) | rc;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "build/sfx";
    char path[512];
    int rc = 0;

    const uint64_t t0 = now_us();
    mixer_init();
    const uint64_t t1 = now_us();
    printf("sfx_init: %.1f ms (host)\n", (double)(t1 - t0) / 1000.0);

    /* Take 1 is NAME.wav; further takes are NAME_2.wav, NAME_3.wav, ... */
    for (int k = 0; k < SFX_COUNT; k++) {
        for (int v = 0; v < sfx_variants((sfx_id)k); v++) {
            const sfx_buf_t b = sfx_get_variant((sfx_id)k, v);
            if (v == 0) {
                (void)snprintf(path, sizeof path, "%s/%s.wav", dir, sfx_name((sfx_id)k));
            } else {
                (void)snprintf(path, sizeof path, "%s/%s_%d.wav", dir, sfx_name((sfx_id)k),
                               v + 1);
            }
            rc |= write_wav(path, b.pcm, b.len, 1);
            printf("  %-16s %d/%d %7d samples  %6.3f s%s\n", sfx_name((sfx_id)k), v + 1,
                   sfx_variants((sfx_id)k), b.len, (double)b.len / AUDIO_RATE,
                   b.loop ? "  (loop)" : "");
        }
    }

    uint64_t mix_us = 0;
    uint64_t worst = 0;
    const int frames = DEMO_FRAMES / GAME_FRAME;
    for (int f = 0; f < frames; f++) {
        demo_events(f);
        const uint64_t a = now_us();
        mixer_render(&s_demo[(size_t)2 * (size_t)f * GAME_FRAME], GAME_FRAME);
        const uint64_t d = now_us() - a;
        mix_us += d;
        worst = d > worst ? d : worst;
    }
    printf("mixer: %.2f us mean, %.2f us worst per 800-frame game frame (host)\n",
           (double)mix_us / frames, (double)worst);
    (void)snprintf(path, sizeof path, "%s/MIX_DEMO.wav", dir);
    rc |= write_wav(path, s_demo, DEMO_FRAMES, 2);
    if (argc > 2 && strcmp(argv[2], "busy") == 0) {
        rc |= busy_scene(dir);
    }
    return rc;
}
