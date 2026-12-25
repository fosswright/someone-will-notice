#ifndef TW_PLATFORM_H
#define TW_PLATFORM_H

#include <stdbool.h>
#include <stdint.h>

#include "geom.h"

/* The only interface game code sees. Backends:
 *   plat_fbdev.c     the Miyoo (framebuffer + evdev); the device build uses only this
 *   plat_sdl.c       desktop window
 *   plat_headless.c  no display: scripted input, virtual clock, screenshots
 *
 * Nothing here names a device, a key code, or the panel's orientation. The
 * Miyoo panel is mounted 180 degrees rotated; that is plat_fbdev.c's business
 * and no other backend rotates. */

/* Held-button bitmask. TW_ prefixed because <linux/input.h> owns BTN_*. */
#define TW_BTN_UP     0x0001u
#define TW_BTN_DOWN   0x0002u
#define TW_BTN_LEFT   0x0004u
#define TW_BTN_RIGHT  0x0008u
#define TW_BTN_A      0x0010u
#define TW_BTN_B      0x0020u
#define TW_BTN_X      0x0040u
#define TW_BTN_Y      0x0080u
#define TW_BTN_L1     0x0100u
#define TW_BTN_R1     0x0200u
#define TW_BTN_L2     0x0400u
#define TW_BTN_R2     0x0800u
#define TW_BTN_SELECT 0x1000u
#define TW_BTN_START  0x2000u
#define TW_BTN_MENU   0x4000u

/* The logical framebuffer, 640x480 ARGB, origin top-left as the device is
 * held. `pitch` is in pixels. */
typedef struct {
    uint32_t *pixels;
    int       w;
    int       h;
    int       pitch;
} fb_t;

/* Backend-specific command-line options (e.g. headless --script). Called once
 * before plat_init; backends ignore arguments they do not know. */
void  plat_args(int argc, char **argv);

bool  plat_init(void);
void  plat_shutdown(void);
fb_t *plat_framebuffer(void);

/* Show the given logical rectangles (NULL or too many = whole screen). Blocks
 * until the flip on the device; that is the frame pacing (~16.75 ms). */
void plat_present(const rect_t *dirty, int n_dirty);

/* Currently-held buttons. Pumps input, so call once per frame. Autorepeat is
 * discarded; edges are the caller's job. */
uint32_t plat_buttons(void);

/* True once the backend wants the game to exit: window closed, headless
 * script finished. The device never asks. */
bool plat_quit_requested(void);

/* Microsecond clock. Headless returns a virtual clock that advances a fixed
 * step per plat_present, so runs are reproducible. */
uint64_t plat_ticks_us(void);

/* A packaged PC build keeps its art beside the program and its saves in the
 * player's own folder; both file sets are opened by plain relative names, so
 * the backend moves the working directory. Elsewhere these do nothing. */
void plat_dir_assets(void);     /* call before the art is loaded */
void plat_dir_saves(void);      /* call once it is */

/* What to call a button on screen: NULL for its own name (the Miyoo, or a
 * gamepad in use), else the keyboard key that does the same. */
const char *plat_key_name(uint32_t btn);

/* True once after the player went to another window: time to pause. */
bool plat_left_window(void);

/* --- diagnostics --- */
uint32_t plat_input_repeats(void);      /* autorepeat events discarded */
uint32_t plat_present_work_us(void);    /* last present's blit cost, excl. vsync wait */
void     plat_governor(char *out, int cap);   /* CPU governor, or "unavailable" */

#endif /* TW_PLATFORM_H */
