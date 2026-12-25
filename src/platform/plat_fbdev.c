/* plat_fbdev -- the Miyoo Mini backend. Everything the device is odd about
 * is contained here:
 *
 *   - The panel is mounted 180 degrees rotated. vinfo.rotate reports 0 and is
 *     WRONG; a driver cannot detect how a panel is physically mounted.
 *     The reversal happens in present_rot() and nowhere else.
 *   - Two buffer halves at yoffset 0 and 480, flipped with FBIOPAN_DISPLAY and
 *     FB_ACTIVATE_VBL. The half being drawn into is one frame stale, so
 *     plat_present() re-presents the previous call's rectangles too.
 *   - Key codes. SELECT is 97 and MENU is 1 -- an earlier table had these swapped.
 *     This table is the one place they appear.
 *   - EV_REP autorepeat (value==2) is discarded.
 *
 * NOT here: the SIGSTOP on MainUI. See the note in plat_init().
 */

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "platform.h"

#define SCR_W      640
#define SCR_H      480
#define MAX_EVENTS 64   /* bounded drain per frame (11.1 rule 2) */
#define MAX_DIRTY  16   /* beyond this, present the whole screen instead */

static uint32_t g_logical[SCR_H * SCR_W];
static fb_t     g_fb;

static int       g_fbfd = -1;
static int       g_evfd = -1;
/* Mapped as uint32_t* directly from mmap's void*, never via a uint8_t* hop.
 * Casting uint8_t* -> void* -> uint32_t* is an alignment bug waiting to
 * happen and clang-tidy is right to reject it; plat_init() validates that
 * line_length divides by 4 so this pointer type is honest. */
static uint32_t *g_pix;
static size_t    g_maplen;
static size_t    g_stride_px;    /* device line_length, in PIXELS */
static uint32_t g_orig_yoffset;
static uint32_t g_half;          /* yoffset we are drawing into */
static uint32_t g_buttons;
static uint32_t g_repeats;
static int      g_force_full;
static uint32_t g_work_us;

/* Set when the system asks the game to stop (power off sends SIGTERM and
 * kills hard a fraction of a second later). The loop sees it and saves. */
static volatile sig_atomic_t g_stop;

static void on_stop(int sig)
{
    (void)sig;
    g_stop = 1;
}

static struct fb_var_screeninfo g_vinfo;

static rect_t g_prev[MAX_DIRTY];
static int    g_n_prev;

static uint32_t code_to_button(uint16_t code);
static void     present_rot(rect_t r);
static int      pan_to(uint32_t yoffset);
static void     present_list(const rect_t *r, int n);

/* The code-to-button table. The ONLY place a key code appears.
 * 15 of 18 codes are OBSERVED; POWER and VOLUME are still INFERRED and
 * deliberately absent -- no dispatch may depend on an unobserved row. */
static uint32_t code_to_button(uint16_t code)
{
    switch (code) {
    case 103u: return TW_BTN_UP;
    case 108u: return TW_BTN_DOWN;
    case 105u: return TW_BTN_LEFT;
    case 106u: return TW_BTN_RIGHT;
    case 57u:  return TW_BTN_A;       /* KEY_SPACE     */
    case 29u:  return TW_BTN_B;       /* KEY_LEFTCTRL  */
    case 42u:  return TW_BTN_X;       /* KEY_LEFTSHIFT */
    case 56u:  return TW_BTN_Y;       /* KEY_LEFTALT   */
    case 18u:  return TW_BTN_L1;      /* KEY_E         */
    case 20u:  return TW_BTN_R1;      /* KEY_T         */
    case 15u:  return TW_BTN_L2;      /* KEY_TAB       */
    case 14u:  return TW_BTN_R2;      /* KEY_BACKSPACE */
    case 97u:  return TW_BTN_SELECT;  /* KEY_RIGHTCTRL -- NOT menu */
    case 28u:  return TW_BTN_START;   /* KEY_ENTER     */
    case 1u:   return TW_BTN_MENU;    /* KEY_ESC       -- NOT select */
    default:   return 0u;
    }
}

/* THE ONLY PLACE THE 180-DEGREE ROTATION EXISTS. */
static void present_rot(rect_t r)
{
    int x0 = (r.x < 0) ? 0 : r.x;
    int x1 = ((r.x + r.w) > SCR_W) ? SCR_W : (r.x + r.w);
    int y0 = (r.y < 0) ? 0 : r.y;
    int y1 = ((r.y + r.h) > SCR_H) ? SCR_H : (r.y + r.h);
    int y;

    if (x0 >= x1) { return; }
    /* Clipped once; each row is a straight reversed copy (a full present is
     * the whole panel, every frame the map redraws). */
    for (y = y0; y < y1; ++y) {
        int             dy  = SCR_H - 1 - y;
        uint32_t       *dst = g_pix + ((size_t)((int)g_half + dy) * g_stride_px)
                              + (SCR_W - 1 - x0);
        const uint32_t *src = g_logical + ((size_t)y * SCR_W) + x0;
        int             n;

        for (n = x1 - x0; n > 0; --n) { *dst-- = *src++; }
    }
}

static int pan_to(uint32_t yoffset)
{
    g_vinfo.yoffset  = yoffset;
    g_vinfo.activate = FB_ACTIVATE_VBL;
    if (ioctl(g_fbfd, FBIOPAN_DISPLAY, &g_vinfo) != 0) {
        (void)fprintf(stderr, "plat: FBIOPAN_DISPLAY(%u) failed: %s\n",
                      yoffset, strerror(errno));
        return -1;
    }
    return 0;
}

static void present_list(const rect_t *r, int n)
{
    int i;

    for (i = 0; i < n; ++i) {
        present_rot(r[i]);
    }
}

bool plat_init(void)
{
    struct fb_fix_screeninfo finfo;

    {
        struct sigaction sa;

        (void)memset(&sa, 0, sizeof sa);
        sa.sa_handler = on_stop;
        (void)sigemptyset(&sa.sa_mask);
        (void)sigaction(SIGTERM, &sa, NULL);
        (void)sigaction(SIGINT, &sa, NULL);
        (void)sigaction(SIGHUP, &sa, NULL);
    }

    memset(&g_vinfo, 0, sizeof g_vinfo);
    memset(&finfo, 0, sizeof finfo);

    /* NOTE: MainUI is NOT SIGSTOPped here.
     *
     * The stop lives in the launch script's trap instead, for two reasons
     * established on the device. A crash between plat_init() and plat_shutdown()
     * would strand MainUI stopped -- a frozen screen with no menu and no way
     * to recover the session -- whereas the shell trap fires however the block
     * is left, including on a segfault. And MainUI is not even
     * running during a port launch, so in the shipping path there is nothing
     * here to stop. */

    g_fbfd = open("/dev/fb0", O_RDWR);
    if (g_fbfd < 0) {
        (void)fprintf(stderr, "plat: open(/dev/fb0): %s\n", strerror(errno));
        return false;
    }
    if ((ioctl(g_fbfd, FBIOGET_VSCREENINFO, &g_vinfo) != 0) ||
        (ioctl(g_fbfd, FBIOGET_FSCREENINFO, &finfo) != 0)) {
        (void)fprintf(stderr, "plat: FBIOGET_*SCREENINFO: %s\n", strerror(errno));
        return false;
    }

    /* Refuse to draw rather than draw wrongly. g_logical is static, so a
     * different geometry is a different device, not a resize. */
    if ((g_vinfo.xres != (uint32_t)SCR_W) || (g_vinfo.yres != (uint32_t)SCR_H) ||
        (g_vinfo.bits_per_pixel != 32u) || (finfo.line_length == 0u) ||
        ((finfo.line_length % 4u) != 0u) ||
        (((size_t)(SCR_H * 2) * (size_t)finfo.line_length) > (size_t)finfo.smem_len)) {
        (void)fprintf(stderr, "plat: refusing to draw: %ux%u %ubpp ll=%u smem=%u\n",
                      g_vinfo.xres, g_vinfo.yres, g_vinfo.bits_per_pixel,
                      finfo.line_length, finfo.smem_len);
        return false;
    }

    g_evfd = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);
    if (g_evfd < 0) {
        (void)fprintf(stderr, "plat: open(event0): %s\n", strerror(errno));
        return false;
    }

    g_maplen = (size_t)finfo.smem_len;
    g_pix = (uint32_t *)mmap(NULL, g_maplen, PROT_READ | PROT_WRITE,
                             MAP_SHARED, g_fbfd, 0);
    if (g_pix == MAP_FAILED) {
        (void)fprintf(stderr, "plat: mmap(%u): %s\n", finfo.smem_len, strerror(errno));
        g_pix = NULL;
        return false;
    }

    g_stride_px    = (size_t)finfo.line_length / 4u;
    g_orig_yoffset = g_vinfo.yoffset;
    g_half         = (g_vinfo.yoffset == 0u) ? (uint32_t)SCR_H : 0u;
    g_n_prev       = 0;
    g_buttons      = 0u;
    g_repeats      = 0u;
    g_force_full   = 0;
    g_work_us      = 0u;

    g_fb.pixels = g_logical;
    g_fb.w      = SCR_W;
    g_fb.h      = SCR_H;
    g_fb.pitch  = SCR_W;
    return true;
}

void plat_shutdown(void)
{
    if (g_pix != NULL) {
        (void)pan_to(g_orig_yoffset);   /* restore what MainUI was showing */
        (void)munmap(g_pix, g_maplen);
        g_pix = NULL;
    }
    if (g_evfd >= 0) { (void)close(g_evfd); g_evfd = -1; }
    if (g_fbfd >= 0) { (void)close(g_fbfd); g_fbfd = -1; }
}

fb_t *plat_framebuffer(void)
{
    return &g_fb;
}

void plat_present(const rect_t *dirty, int n_dirty)
{
    rect_t   full = { 0, 0, SCR_W, SCR_H };
    uint64_t t0;

    if (g_pix == NULL) { return; }
    t0 = plat_ticks_us();

    /* A full present must reach BOTH halves, not just the one being drawn into.
     *
     * This was a real defect, visible in a photo before it was understood: the
     * placeholder atlas appeared drawn over the cave scene rather than over the
     * black background it had just cleared to. One half held the new screen and
     * the other still held the old one, so the panel alternated between them
     * every frame at 60 Hz.
     *
     * Callers cannot fix this without knowing there are two buffers, which is
     * exactly what the boundary exists to hide -- so the flag lives here.
     * g_force_full carries the full blit into the NEXT present, whatever that
     * caller passes. */
    if ((n_dirty > MAX_DIRTY) || (dirty == NULL)) {
        present_rot(full);
        g_n_prev     = 0;
        g_force_full = 1;
    } else if (g_force_full != 0) {
        present_rot(full);
        g_n_prev     = 0;
        g_force_full = 0;
    } else {
        int i;

        present_list(dirty, n_dirty);
        present_list(g_prev, g_n_prev);   /* the half is one frame stale */
        for (i = 0; i < n_dirty; ++i) { g_prev[i] = dirty[i]; }
        g_n_prev = n_dirty;
    }

    /* Measured BEFORE the pan, which blocks until vblank. Everything after
     * this point is waiting, not working. */
    g_work_us = (uint32_t)(plat_ticks_us() - t0);

    if (pan_to(g_half) == 0) {
        g_half = (g_half == 0u) ? (uint32_t)SCR_H : 0u;
    }
}

uint32_t plat_buttons(void)
{
    int i;

    for (i = 0; i < MAX_EVENTS; ++i) {
        struct input_event ev;
        ssize_t            got = read(g_evfd, &ev, sizeof ev);
        uint32_t           bit;

        if (got != (ssize_t)sizeof ev) { break; }
        if (ev.type != EV_KEY)         { continue; }
        if (ev.value == 2) { g_repeats++; continue; }   /* kernel autorepeat */

        bit = code_to_button(ev.code);
        if (bit == 0u)                 { continue; }
        g_buttons = (ev.value == 1) ? (g_buttons | bit) : (g_buttons & ~bit);
    }
    return g_buttons;
}

void plat_args(int argc, char **argv)
{
    (void)argc;
    (void)argv;
}

bool plat_quit_requested(void)
{
    return g_stop != 0;
}

uint64_t plat_ticks_us(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) { return 0u; }
    return ((uint64_t)now.tv_sec * 1000000u) + ((uint64_t)now.tv_nsec / 1000u);
}

uint32_t plat_input_repeats(void)
{
    return g_repeats;
}

uint32_t plat_present_work_us(void)
{
    return g_work_us;
}

void plat_governor(char *out, int cap)
{
    FILE *f;

    if ((out == NULL) || (cap <= 0)) { return; }
    out[0] = '\0';
    f = fopen("/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor", "re");
    if (f == NULL) {
        (void)snprintf(out, (size_t)cap, "unavailable");
        return;
    }
    if (fgets(out, cap, f) == NULL) {
        (void)snprintf(out, (size_t)cap, "unavailable");
    } else {
        out[strcspn(out, "\n")] = '\0';
    }
    (void)fclose(f);
}

/* The game's folder holds both the art and the saves here. */
void plat_dir_assets(void) { }
void plat_dir_saves(void) { }

bool plat_left_window(void)
{
    return false;
}

const char *plat_key_name(uint32_t btn)
{
    (void)btn;
    return NULL;
}
