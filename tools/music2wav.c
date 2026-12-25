/* music2wav: hear the generative music offline.
 *
 *   make music            (builds build/host/music2wav, renders to build/music)
 *   build/host/music2wav DIR [SEED]
 *
 * Writes, all 48 kHz 16-bit stereo:
 *   MUSIC_10MIN.wav       ten minutes through the real mixer: two tides with
 *                         the roar swelling on each flood, the surf, shouts
 *                         and a bell (the music ducks), the music bus at its
 *                         default volume;
 *   MUSIC_10MIN_STEM.wav  the same ten minutes, music only (the effects play
 *                         at volume 0 so the ducking is identical);
 *   MUSIC_10MIN.csv       one line a second: time, roar, rising, state, gain;
 *   PIECE_1..3.wav        three whole pieces, music only, started at once.
 * Prints the pieces begun, the mixer's cost per game frame with and without
 * music, and the music's static memory. tools/musiccheck.py checks the WAVs
 * and draws the overview. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "mixer.h"
#include "music.h"

#define GAME_FRAME   800 /* 48000 / 60 */
#define LONG_S       600
#define LONG_FRAMES  (LONG_S * AUDIO_RATE)
#define PIECE_S      110
#define PIECE_FRAMES (PIECE_S * AUDIO_RATE)
#define TIDE_S       300 /* flood and ebb, about 5 minutes at 1x */

static int16_t s_long[2 * LONG_FRAMES];
static int16_t s_piece[2 * PIECE_FRAMES];
static uint32_t s_us[LONG_FRAMES / GAME_FRAME];

static int cmp_u32(const void *a, const void *b)
{
    const uint32_t x = *(const uint32_t *)a;
    const uint32_t y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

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

static int write_wav(const char *path, const int16_t *pcm, int frames)
{
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        perror(path);
        return 1;
    }
    const uint32_t bytes = (uint32_t)frames * 4u;
    (void)fwrite("RIFF", 1, 4, f);
    put_u32(f, 36u + bytes);
    (void)fwrite("WAVEfmt ", 1, 8, f);
    put_u32(f, 16u);
    put_u16(f, 1u);
    put_u16(f, 2u);
    put_u32(f, (uint32_t)AUDIO_RATE);
    put_u32(f, (uint32_t)AUDIO_RATE * 4u);
    put_u16(f, 4u);
    put_u16(f, 16u);
    (void)fwrite("data", 1, 4, f);
    put_u32(f, bytes);
    for (int i = 0; i < frames * 2; i++) {
        put_u16(f, (uint32_t)(uint16_t)pcm[i]);
    }
    return fclose(f) == 0 ? 0 : 1;
}

/* The scripted tide: each 300 s cycle floods for 150 s, then ebbs. The roar
 * rises over the last minute and a half of the flood (the water reaching
 * the leader), peaks at 90 and is gone at the turn, as in alerts.c. */
static void tide_at(double t, int *roar, int *rising, int *surf)
{
    const double c = t - (TIDE_S * (double)(int)(t / TIDE_S));
    *rising = c < TIDE_S / 2 ? 1 : 0;
    *roar = 0;
    if (*rising != 0 && c > 60.0) {
        const double x = (c - 60.0) / 80.0;
        *roar = (int)(90.0 * (x > 1.0 ? 1.0 : x * x));
    }
    *surf = 30 + (int)(40.0 * (*rising != 0 ? c / (TIDE_S / 2) : 1.0 - ((c - (TIDE_S / 2)) / (TIDE_S / 2))));
}

static void events(int f, int vol)
{
    const int s = f / 60;
    if (f % 60 != 0) {
        return;
    }
    /* A shout now and then (the ducking), the bell at a spring high. */
    if (s == 50 || s == 75 || s == 200 || s == 420 || s == 520) {
        audio_play_at(SFX_SHOUT, vol, 6, -2);
    }
    if (s == 140 || s == 440) {
        audio_play(SFX_BELL, vol, 0);
    }
}

static int render_long(const char *dir, uint32_t seed, int stem, FILE *csv)
{
    char path[512];
    const int frames = LONG_FRAMES / GAME_FRAME;
    uint64_t sum = 0;
    uint64_t worst = 0;
    mixer_init();
    music_seed(seed);
    for (int f = 0; f < frames; f++) {
        int roar;
        int rising;
        int surf;
        tide_at(f / 60.0, &roar, &rising, &surf);
        audio_set_ambient(stem != 0 ? 0 : surf);
        audio_set_roar(stem != 0 ? 0 : roar, -30);
        music_set_flood(roar, rising, -1);
        events(f, stem != 0 ? 0 : 100);
        const uint64_t a = now_us();
        mixer_render(&s_long[(size_t)2 * (size_t)f * GAME_FRAME], GAME_FRAME);
        const uint64_t d = now_us() - a;
        sum += d;
        worst = d > worst ? d : worst;
        s_us[f] = (uint32_t)d;
        if (csv != NULL && f % 60 == 0) {
            fprintf(csv, "%d,%d,%d,%d,%d\n", f / 60, roar, rising, music_state(),
                    music_gain_permille());
        }
        if (csv != NULL && music_state() == 1 && f % 60 == 0 && (f / 60) > 0) {
            static uint32_t seen;
            if (music_pieces() != seen) {
                seen = music_pieces();
                printf("  %3d s  piece %u: %s\n", f / 60, (unsigned)seen, music_describe());
            }
        }
    }
    qsort(s_us, (size_t)frames, sizeof s_us[0], cmp_u32);
    printf("%s: %u pieces in %d s; mixer per game frame (host): mean %.1f us, p99 %u us, "
           "p99.9 %u us, max %.0f us\n",
           stem != 0 ? "stem" : "mix", (unsigned)music_pieces(), LONG_S, (double)sum / frames,
           (unsigned)s_us[(frames * 99) / 100], (unsigned)s_us[(frames * 999) / 1000],
           (double)worst);
    (void)snprintf(path, sizeof path, "%s/MUSIC_10MIN%s.wav", dir, stem != 0 ? "_STEM" : "");
    return write_wav(path, s_long, LONG_FRAMES);
}

/* A piece on its own: started at once, rendered until it has rung out. */
static int render_piece(const char *dir, uint32_t seed, int k)
{
    char path[512];
    const int frames = PIECE_FRAMES / GAME_FRAME;
    int end = frames;
    uint64_t sum = 0;
    uint64_t worst = 0;
    int busy = 0;
    mixer_init();
    music_seed(seed);
    music_start_now();
    for (int f = 0; f < frames; f++) {
        const uint64_t a = now_us();
        mixer_render(&s_piece[(size_t)2 * (size_t)f * GAME_FRAME], GAME_FRAME);
        const uint64_t d = now_us() - a;
        sum += d;
        worst = d > worst ? d : worst;
        busy++;
        if (f > 60 && music_state() == 0) {
            end = f + 1;
            break;
        }
    }
    printf("piece %d (seed %u): %s; %.1f s; mixer %.1f us mean, %.1f us worst per game frame\n",
           k, (unsigned)seed, music_describe(), (double)end / 60.0, (double)sum / busy,
           (double)worst);
    (void)snprintf(path, sizeof path, "%s/PIECE_%d.wav", dir, k);
    return write_wav(path, s_piece, end * GAME_FRAME);
}

/* The mixer with the music off, for the difference. */
static void cost_without(void)
{
    uint64_t sum = 0;
    const int frames = 60 * 60;
    mixer_init();
    music_set_volume(0);
    audio_set_ambient(60);
    audio_set_roar(40, 0);
    for (int f = 0; f < frames; f++) {
        const uint64_t a = now_us();
        mixer_render(s_piece, GAME_FRAME);
        sum += now_us() - a;
    }
    music_set_volume(MUSIC_VOL_DEFAULT);
    printf("beds only (music silent): %.1f us mean per game frame\n", (double)sum / frames);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "build/music";
    const uint32_t seed = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : 2026u;
    char path[512];
    int rc = 0;

    (void)snprintf(path, sizeof path, "%s/MUSIC_10MIN.csv", dir);
    FILE *csv = fopen(path, "w");
    if (csv == NULL) {
        perror(path);
        return 1;
    }
    fprintf(csv, "t,roar,rising,state,gain\n");
    rc |= render_long(dir, seed, 0, csv);
    rc |= fclose(csv) == 0 ? 0 : 1;
    rc |= render_long(dir, seed, 1, NULL);
    for (int k = 1; k <= 3; k++) {
        rc |= render_piece(dir, seed + (uint32_t)(k * 7919), k);
    }
    cost_without();
    printf("music static memory: %u bytes\n", (unsigned)music_ram_bytes());
    return rc;
}
