/* Miyoo Mini (Plus) audio under OnionOS. Compiled only with -DTW_AUDIO_MIYOO.
 *
 * UNTESTED ON DEVICE.
 *
 * Path: plain OSS writes to /dev/dsp. Onion starts `audioserver` before every
 * game and launches with LD_PRELOAD=libpadsp.so, a shim that intercepts
 * open/ioctl/write on /dev/dsp and forwards them to audioserver over FIFOs in
 * /tmp. audioserver owns the SigmaStar MI_AO device. So this needs the port
 * launched with KillAudioserver=0, and no link flags at all.
 *
 * Every failure is soft: init returns false, the mixer goes silent, and the
 * game carries on. */
#include "audio.h"

#if defined(TW_AUDIO_MIYOO)

#include <errno.h>
#include <fcntl.h>
#include <linux/soundcard.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#ifndef DSP_PATH
#define DSP_PATH "/dev/dsp" /* overridable so the pacing can be tested on a host */
#endif

/* How far ahead of the playhead we keep the sink. ~43 ms at 48 kHz: enough to
 * ride out one late 16.75 ms frame, small enough that a bell rings on the
 * frame its cause is drawn. audioserver adds its own buffer on top. */
#define DSP_LEAD_FRAMES 2048 /* TUNE */
/* Never render more than this per call, however late we are. */
#define DSP_MAX_WANT    4096
/* A write slower than this means the sink was full and we were ahead. */
#define DSP_BLOCK_US    2000 /* TUNE */
/* A blocking fd finishes in one write; this bounds a misbehaving shim. */
#define DSP_WRITE_TRIES 16

enum { PACE_NONE, PACE_OSPACE, PACE_CLOCK };

static int      s_fd = -1;
static int      s_rate;
static int      s_pace = PACE_NONE;
static int      s_bufframes;   /* sink buffer size, OSPACE mode */
static uint64_t s_t0_us;       /* clock mode: time of frame 0 */
static uint64_t s_written;     /* clock mode: frames written since t0 */
static bool     s_started;
static char     s_desc[160] = "miyoo: closed";

static uint64_t now_us(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return ((uint64_t)ts.tv_sec * 1000000u) + ((uint64_t)ts.tv_nsec / 1000u);
}

/* Diagnostic only: without the shim, /dev/dsp either does not exist or does
 * not reach the audioserver, and the device test needs to say which. */
static bool shim_loaded(void)
{
    char line[256];
    bool found = false;
    FILE *f = fopen("/proc/self/maps", "r");
    if (f == NULL) {
        return false;
    }
    while (!found && fgets(line, (int)sizeof line, f) != NULL) {
        found = strstr(line, "libpadsp") != NULL;
    }
    (void)fclose(f);
    return found;
}

bool plat_audio_init(int rate_hz)
{
    const bool shim = shim_loaded();
    int fmt = AFMT_S16_LE;
    int ch  = PLAT_AUDIO_CHANNELS;
    int spd = rate_hz;
    audio_buf_info info;

    s_fd = open(DSP_PATH, O_WRONLY);
    if (s_fd < 0) {
        (void)snprintf(s_desc, sizeof s_desc, "miyoo: open %s failed (%s), shim %s",
                       DSP_PATH, strerror(errno), shim ? "loaded" : "ABSENT");
        return false;
    }
    /* The shim may not implement every ioctl, so a refusal is logged, not
     * fatal; audioserver's own format is 48 kHz s16 stereo regardless. */
    const bool fmt_ok = ioctl(s_fd, SNDCTL_DSP_SETFMT, &fmt) == 0 && fmt == AFMT_S16_LE;
    const bool ch_ok  = ioctl(s_fd, SNDCTL_DSP_CHANNELS, &ch) == 0 && ch == PLAT_AUDIO_CHANNELS;
    const bool spd_ok = ioctl(s_fd, SNDCTL_DSP_SPEED, &spd) == 0;

    s_rate = rate_hz;
    s_pace = PACE_CLOCK;
    if (ioctl(s_fd, SNDCTL_DSP_GETOSPACE, &info) == 0 && info.fragsize > 0 &&
        info.fragstotal > 0 && info.bytes >= 0) {
        s_bufframes = info.fragsize * info.fragstotal / (2 * PLAT_AUDIO_CHANNELS);
        if (s_bufframes > DSP_LEAD_FRAMES) {
            s_pace = PACE_OSPACE;
        }
    }
    s_started = false;
    s_written = 0;
    (void)snprintf(s_desc, sizeof s_desc,
                   "miyoo: %s ok, shim %s, fmt %s ch %s speed %s(%d), pacing %s(buf %d)",
                   DSP_PATH, shim ? "loaded" : "ABSENT", fmt_ok ? "ok" : "REFUSED",
                   ch_ok ? "ok" : "REFUSED", spd_ok ? "ok" : "REFUSED", spd,
                   s_pace == PACE_OSPACE ? "ospace" : "clock", s_bufframes);
    return true;
}

int plat_audio_frames_wanted(void)
{
    int want;

    if (s_fd < 0) {
        return 0;
    }
    if (s_pace == PACE_OSPACE) {
        audio_buf_info info;
        if (ioctl(s_fd, SNDCTL_DSP_GETOSPACE, &info) != 0) {
            s_pace = PACE_CLOCK; /* stopped working: fall back for good */
            s_started = false;
            return DSP_LEAD_FRAMES;
        }
        const int queued = s_bufframes - (info.bytes / (2 * PLAT_AUDIO_CHANNELS));
        want = DSP_LEAD_FRAMES - queued;
    } else if (!s_started) {
        want = DSP_LEAD_FRAMES;
    } else {
        /* Frames the sink has played if it runs at exactly s_rate. */
        const uint64_t played = (now_us() - s_t0_us) * (uint64_t)s_rate / 1000000u;
        if (played > s_written) {
            /* Underrun (a long frame): what was missed is gone. Re-anchor
             * rather than burst-write the backlog. */
            s_written = played;
        }
        const uint64_t ahead = s_written - played;
        want = ahead >= DSP_LEAD_FRAMES ? 0 : DSP_LEAD_FRAMES - (int)ahead;
    }
    if (want < 0) {
        want = 0;
    }
    return want > DSP_MAX_WANT ? DSP_MAX_WANT : want;
}

void plat_audio_write(const int16_t *interleaved, int frames)
{
    if (s_fd < 0 || frames <= 0) {
        return;
    }
    const size_t total = (size_t)frames * 2u * PLAT_AUDIO_CHANNELS;
    const uint8_t *p = (const uint8_t *)interleaved;
    size_t done = 0;
    const uint64_t t = now_us();
    int tries = 0;
    bool failed = false;

    if (!s_started) {
        s_started = true;
        s_t0_us = t;
        s_written = 0;
    }
    while (done < total && tries < DSP_WRITE_TRIES && !failed) {
        const ssize_t n = write(s_fd, p + done, total - done);
        if (n > 0) {
            done += (size_t)n;
        } else if (n < 0 && errno != EINTR && errno != EAGAIN) {
            failed = true;
        }
        tries++;
    }
    if (failed) {
        (void)snprintf(s_desc, sizeof s_desc, "miyoo: write failed (%s), now silent",
                       strerror(errno));
        (void)close(s_fd);
        s_fd = -1;
        return;
    }
    /* A short write drops the tail; count only what went out. */
    s_written += (uint64_t)(done / ((size_t)2 * PLAT_AUDIO_CHANNELS));
    /* The clock only estimates the playhead. A write that blocked proves the
     * sink was full, i.e. it plays slower than our clock: move the clock
     * back by the time spent blocked so the next frames write that much less
     * instead of blocking again. A sink faster than our clock shows up as the
     * underrun re-anchor in plat_audio_frames_wanted instead. */
    const uint64_t blocked = now_us() - t;
    if (s_pace == PACE_CLOCK && blocked > DSP_BLOCK_US) {
        s_t0_us += blocked;
    }
}

void plat_audio_shutdown(void)
{
    if (s_fd >= 0) {
        (void)close(s_fd);
        s_fd = -1;
    }
    s_pace = PACE_NONE;
    (void)snprintf(s_desc, sizeof s_desc, "miyoo: closed");
}

const char *plat_audio_describe(void)
{
    return s_desc;
}

#else
typedef int tw_plat_audio_miyoo_disabled;
#endif
