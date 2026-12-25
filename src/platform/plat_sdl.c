/* plat_sdl -- the PC build's window, keyboard and gamepad (Linux, Windows).
 *
 *   --scale N    window scale (default: the largest whole one that fits)
 *
 * The keys are shown on screen in place of the button names; README.md lists
 * them. F11 or Alt+Enter fills the screen. */

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#include <wchar.h>
#else
#include <unistd.h>
#endif

#include "platform.h"

#define SCR_W      640
#define SCR_H      480
#define MAX_EVENTS 64
#define FRAME_US   16750u   /* the device's frame period; caps us without vsync */
#define STICK_ON   16000    /* TUNE: half way out counts as a push */
#define TRIGGER_ON 12000
#define ART_FILE   "assets/sprites16.bin"
#define PATH_CAP   1024

static uint32_t      g_pixels[SCR_W * SCR_H];
static fb_t          g_fb;
static SDL_Window   *g_win;
static SDL_Renderer *g_ren;
static SDL_Texture  *g_tex;
static SDL_GameController *g_pad;
static int           g_scale;        /* 0 = pick one that fits */
static int           g_quit;
static int           g_left;         /* the window lost the keyboard */
static int           g_pad_last;     /* the last press came from the gamepad */
static int           g_packaged;     /* the art sits beside the program */
static uint64_t      g_freq;
static uint32_t      g_work_us;
static uint64_t      g_last_present;

/* The first key of each button is the one the screen names. */
static const struct { SDL_Scancode key; uint32_t bit; const char *name; } KEYMAP[] = {
    { SDL_SCANCODE_UP, TW_BTN_UP, "ARROWS" },
    { SDL_SCANCODE_DOWN, TW_BTN_DOWN, NULL },
    { SDL_SCANCODE_LEFT, TW_BTN_LEFT, NULL },
    { SDL_SCANCODE_RIGHT, TW_BTN_RIGHT, NULL },
    { SDL_SCANCODE_W, TW_BTN_UP, NULL },
    { SDL_SCANCODE_S, TW_BTN_DOWN, NULL },
    { SDL_SCANCODE_A, TW_BTN_LEFT, NULL },
    { SDL_SCANCODE_D, TW_BTN_RIGHT, NULL },
    { SDL_SCANCODE_SPACE, TW_BTN_A, "SPACE" },
    { SDL_SCANCODE_RETURN, TW_BTN_A, NULL },
    { SDL_SCANCODE_KP_ENTER, TW_BTN_A, NULL },
    { SDL_SCANCODE_ESCAPE, TW_BTN_B, "ESC" },
    { SDL_SCANCODE_BACKSPACE, TW_BTN_B, NULL },
    { SDL_SCANCODE_F, TW_BTN_X, NULL },
    { SDL_SCANCODE_R, TW_BTN_Y, NULL },
    { SDL_SCANCODE_Q, TW_BTN_L1, NULL },
    { SDL_SCANCODE_E, TW_BTN_R1, NULL },
    { SDL_SCANCODE_F3, TW_BTN_L2, NULL },
    { SDL_SCANCODE_P, TW_BTN_START, NULL },
    { SDL_SCANCODE_TAB, TW_BTN_SELECT, "TAB" }
};
#define N_KEYS (sizeof KEYMAP / sizeof KEYMAP[0])

static const struct { SDL_GameControllerButton pad; uint32_t bit; } PADMAP[] = {
    { SDL_CONTROLLER_BUTTON_DPAD_UP, TW_BTN_UP },
    { SDL_CONTROLLER_BUTTON_DPAD_DOWN, TW_BTN_DOWN },
    { SDL_CONTROLLER_BUTTON_DPAD_LEFT, TW_BTN_LEFT },
    { SDL_CONTROLLER_BUTTON_DPAD_RIGHT, TW_BTN_RIGHT },
    { SDL_CONTROLLER_BUTTON_A, TW_BTN_A },
    { SDL_CONTROLLER_BUTTON_B, TW_BTN_B },
    { SDL_CONTROLLER_BUTTON_X, TW_BTN_X },
    { SDL_CONTROLLER_BUTTON_Y, TW_BTN_Y },
    { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, TW_BTN_L1 },
    { SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, TW_BTN_R1 },
    { SDL_CONTROLLER_BUTTON_BACK, TW_BTN_SELECT },
    { SDL_CONTROLLER_BUTTON_START, TW_BTN_START }
};
#define N_PAD (sizeof PADMAP / sizeof PADMAP[0])

void plat_args(int argc, char **argv)
{
    int i;

    for (i = 1; i + 1 < argc; ++i) {
        if (strcmp(argv[i], "--scale") == 0) {
            long s = strtol(argv[i + 1], NULL, 10);

            if ((s >= 1L) && (s <= 6L)) { g_scale = (int)s; }
        }
    }
}

/* --- where the files are --------------------------------------------------- */

/* SDL's paths are UTF-8, which Windows' plain chdir and fopen do not read.
 * Going there once means every later open can use a plain name. */
static int go_to(const char *utf8)
{
#if defined(_WIN32)
    wchar_t *w = (wchar_t *)(void *)SDL_iconv_string("UTF-16LE", "UTF-8", utf8,
                                                     SDL_strlen(utf8) + 1u);
    int      ok;

    if (w == NULL) { return 0; }
    ok = (_wchdir(w) == 0) ? 1 : 0;
    SDL_free(w);
    return ok;
#else
    return (chdir(utf8) == 0) ? 1 : 0;
#endif
}

/* A build run from the source tree has no art beside it: it stays where it
 * was started, saves and all. */
void plat_dir_assets(void)
{
    char      *base = SDL_GetBasePath();
    char       path[PATH_CAP];
    SDL_RWops *f;

    if (base == NULL) { return; }
    if (SDL_snprintf(path, sizeof path, "%s%s", base, ART_FILE) < (int)sizeof path) {
        f = SDL_RWFromFile(path, "rb");
        if (f != NULL) {
            (void)SDL_RWclose(f);
            g_packaged = go_to(base);
        }
    }
    SDL_free(base);
}

void plat_dir_saves(void)
{
    char *pref;

    if (g_packaged == 0) { return; }
    pref = SDL_GetPrefPath("Fosswright", "Someone Will Notice");
    if ((pref == NULL) || (go_to(pref) == 0)) {
        (void)fprintf(stderr, "no folder for saves (%s): saving beside the game\n",
                      SDL_GetError());
    } else {
        (void)printf("saves: %s\n", pref);
    }
    SDL_free(pref);
}

/* --- window ---------------------------------------------------------------- */

/* The largest whole multiple with room for a title bar and a taskbar. */
static int fitting_scale(void)
{
    SDL_Rect r;
    int      s = 1;

    if (SDL_GetDisplayUsableBounds(0, &r) != 0) { return 1; }
    while ((s < 6) && ((SCR_W * (s + 1)) <= r.w) && (((SCR_H * (s + 1)) + 40) <= r.h)) { s++; }
    return s;
}

static void toggle_fullscreen(void)
{
    int on = ((SDL_GetWindowFlags(g_win) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0u) ? 1 : 0;

    (void)SDL_SetWindowFullscreen(g_win, (on != 0) ? 0u : (Uint32)SDL_WINDOW_FULLSCREEN_DESKTOP);
    (void)SDL_ShowCursor((on != 0) ? SDL_ENABLE : SDL_DISABLE);
}

bool plat_init(void)
{
    SDL_SetMainReady();
    (void)SDL_SetHint("SDL_WINDOWS_DPI_AWARENESS", "permonitorv2");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        (void)SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Someone Will Notice", SDL_GetError(), NULL);
        (void)fprintf(stderr, "plat_sdl: SDL_Init: %s\n", SDL_GetError());
        return false;
    }
    /* No gamepad support is no reason not to play. */
    if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0) {
        (void)fprintf(stderr, "plat_sdl: gamepads: %s\n", SDL_GetError());
    }
    (void)SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    if (g_scale == 0) { g_scale = fitting_scale(); }
    g_win = SDL_CreateWindow("Someone Will Notice", SDL_WINDOWPOS_CENTERED,
                             SDL_WINDOWPOS_CENTERED, SCR_W * g_scale,
                             SCR_H * g_scale, SDL_WINDOW_RESIZABLE);
    if (g_win == NULL) {
        (void)fprintf(stderr, "plat_sdl: window: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetWindowMinimumSize(g_win, SCR_W, SCR_H);
    g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_PRESENTVSYNC);
    if (g_ren == NULL) { g_ren = SDL_CreateRenderer(g_win, -1, 0); }
    if (g_ren == NULL) {
        (void)fprintf(stderr, "plat_sdl: renderer: %s\n", SDL_GetError());
        return false;
    }
    (void)SDL_RenderSetLogicalSize(g_ren, SCR_W, SCR_H);
    (void)SDL_RenderSetIntegerScale(g_ren, SDL_TRUE);
    g_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888,
                              SDL_TEXTUREACCESS_STREAMING, SCR_W, SCR_H);
    if (g_tex == NULL) {
        (void)fprintf(stderr, "plat_sdl: texture: %s\n", SDL_GetError());
        return false;
    }
    /* The art is 0x00RRGGBB; the picture is never see-through. */
    (void)SDL_SetTextureBlendMode(g_tex, SDL_BLENDMODE_NONE);
    g_freq = (uint64_t)SDL_GetPerformanceFrequency();
    g_fb.pixels = g_pixels;
    g_fb.w      = SCR_W;
    g_fb.h      = SCR_H;
    g_fb.pitch  = SCR_W;
    return true;
}

void plat_shutdown(void)
{
    if (g_pad != NULL) { SDL_GameControllerClose(g_pad); g_pad = NULL; }
    if (g_tex != NULL) { SDL_DestroyTexture(g_tex); g_tex = NULL; }
    if (g_ren != NULL) { SDL_DestroyRenderer(g_ren); g_ren = NULL; }
    if (g_win != NULL) { SDL_DestroyWindow(g_win); g_win = NULL; }
    SDL_Quit();
}

fb_t *plat_framebuffer(void)
{
    return &g_fb;
}

void plat_present(const rect_t *dirty, int n_dirty)
{
    uint64_t t0 = plat_ticks_us();

    (void)dirty;
    (void)n_dirty;
    (void)SDL_UpdateTexture(g_tex, NULL, g_pixels, SCR_W * (int)sizeof(uint32_t));
    (void)SDL_RenderClear(g_ren);
    (void)SDL_RenderCopy(g_ren, g_tex, NULL, NULL);
    g_work_us = (uint32_t)(plat_ticks_us() - t0);
    SDL_RenderPresent(g_ren);
    /* Without vsync (or on a 144 Hz panel) hold the device's pace. */
    t0 = plat_ticks_us();
    if ((t0 - g_last_present) < FRAME_US) {
        SDL_Delay((Uint32)((FRAME_US - (t0 - g_last_present)) / 1000u));
    }
    g_last_present = plat_ticks_us();
}

/* --- input ----------------------------------------------------------------- */

static uint32_t key_event(const SDL_KeyboardEvent *k)
{
    SDL_Scancode sc = k->keysym.scancode;
    size_t       i;

    if (k->repeat != 0u) { return 0u; }
    if ((sc == SDL_SCANCODE_F11) ||
        ((sc == SDL_SCANCODE_RETURN) && ((k->keysym.mod & KMOD_ALT) != 0))) {
        toggle_fullscreen();
        return 0u;
    }
    for (i = 0u; i < N_KEYS; ++i) {
        if (KEYMAP[i].key == sc) { g_pad_last = 0; return KEYMAP[i].bit; }
    }
    return 0u;
}

static uint32_t pad_held(void)
{
    uint32_t held = 0u;
    size_t   i;
    int      x;
    int      y;

    if (g_pad == NULL) { return 0u; }
    for (i = 0u; i < N_PAD; ++i) {
        if (SDL_GameControllerGetButton(g_pad, PADMAP[i].pad) != 0u) { held |= PADMAP[i].bit; }
    }
    x = SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_LEFTX);
    y = SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_LEFTY);
    if (x < -STICK_ON) { held |= TW_BTN_LEFT; }
    if (x > STICK_ON)  { held |= TW_BTN_RIGHT; }
    if (y < -STICK_ON) { held |= TW_BTN_UP; }
    if (y > STICK_ON)  { held |= TW_BTN_DOWN; }
    if (SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > TRIGGER_ON) {
        held |= TW_BTN_L2;
    }
    if (SDL_GameControllerGetAxis(g_pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > TRIGGER_ON) {
        held |= TW_BTN_R2;
    }
    return held;
}

uint32_t plat_buttons(void)
{
    const Uint8 *keys;
    uint32_t     held = 0u;   /* a tap shorter than a frame still counts */
    uint32_t     pad;
    SDL_Event    ev;
    int          i;
    size_t       k;

    for (i = 0; (i < MAX_EVENTS) && (SDL_PollEvent(&ev) != 0); ++i) {
        switch (ev.type) {
        case SDL_QUIT:    g_quit = 1; break;
        case SDL_KEYDOWN: held |= key_event(&ev.key); break;
        case SDL_WINDOWEVENT:
            if (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) { g_left = 1; }
            break;
        case SDL_CONTROLLERDEVICEADDED:
            if (g_pad == NULL) { g_pad = SDL_GameControllerOpen(ev.cdevice.which); }
            break;
        case SDL_CONTROLLERDEVICEREMOVED:
            if ((g_pad != NULL) &&
                (SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(g_pad)) ==
                 ev.cdevice.which)) {
                SDL_GameControllerClose(g_pad);
                g_pad      = NULL;
                g_pad_last = 0;
                g_left     = 1;   /* the player has lost the game's controls */
            }
            break;
        default: break;
        }
    }
    keys = SDL_GetKeyboardState(NULL);
    if ((SDL_GetModState() & KMOD_ALT) == 0) {   /* Alt+Tab is not SELECT */
        for (k = 0u; k < N_KEYS; ++k) {
            if (keys[KEYMAP[k].key] != 0u) { held |= KEYMAP[k].bit; }
        }
    } else {
        held = 0u;
    }
    pad = pad_held();
    if (pad != 0u) { g_pad_last = 1; }
    return held | pad;
}

/* Letters are named as this keyboard has them (an AZERTY's Q is an A). */
const char *plat_key_name(uint32_t btn)
{
    static char letter[N_KEYS][2];
    size_t      i;

    if (g_pad_last != 0) { return NULL; }
    for (i = 0u; i < N_KEYS; ++i) {
        SDL_Keycode c;

        if (KEYMAP[i].bit != btn) { continue; }
        if (KEYMAP[i].name != NULL) { return KEYMAP[i].name; }
        c = SDL_GetKeyFromScancode(KEYMAP[i].key);
        if ((c >= SDLK_a) && (c <= SDLK_z)) {
            letter[i][0] = (char)('A' + (c - SDLK_a));
            return letter[i];
        }
        return SDL_GetScancodeName(KEYMAP[i].key);
    }
    return NULL;
}

bool plat_left_window(void)
{
    int was = g_left;

    g_left = 0;
    return was != 0;
}

bool plat_quit_requested(void)
{
    return g_quit != 0;
}

uint64_t plat_ticks_us(void)
{
    uint64_t c = (uint64_t)SDL_GetPerformanceCounter();

    if (g_freq == 0u) { g_freq = (uint64_t)SDL_GetPerformanceFrequency(); }
    return (c / g_freq) * 1000000u + ((c % g_freq) * 1000000u) / g_freq;
}

uint32_t plat_input_repeats(void)
{
    return 0u;
}

uint32_t plat_present_work_us(void)
{
    return g_work_us;
}

void plat_governor(char *out, int cap)
{
    if ((out != NULL) && (cap > 0)) { (void)snprintf(out, (size_t)cap, "desktop"); }
}
