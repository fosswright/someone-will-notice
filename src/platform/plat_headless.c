/* plat_headless -- no display, no input device. For screenshots and scripted
 * runs on the host.
 *
 *   --script SPEC      input script (or --script @file)
 *   --shot-at N[,M..]  write <dir>/<name>_<N>.ppm after present number N
 *   --shot-name NAME   file name prefix (default "shot")
 *   --shot-dir DIR     output directory (default build/shots, created)
 *   --frames N         quit after N presents
 *
 * SCRIPT: steps separated by commas or whitespace, each BUTTONS[*FRAMES].
 * BUTTONS is '_' (nothing held) or names joined by '+': UP DOWN LEFT RIGHT A B
 * X Y L1 R1 L2 R2 SELECT START MENU. FRAMES defaults to 1. '#' starts a comment
 * (useful in files). Example: "_*30,A,_*10,RIGHT*20,A+B". A button held in two
 * consecutive steps is one press; put '_' between presses.
 *
 * Frame N is the N-th plat_present (0-based). The clock advances FRAME_US per
 * present, so the same script and seed always give the same pictures. The run
 * ends after the last shot, else when the script runs out, else at --frames,
 * else after DEFAULT_FRAMES.
 *
 * --pipe: THE SCRIPT ARRIVES ON STDIN AS THE RUN GOES, for tools/autoplay.py.
 * A harness that picks each input off what the last ones did used to replay
 * the whole run once per decision; this is one process for the whole run. A
 * line is script steps (as above) or a command, run once every step before it
 * has been played:
 *   !sync TAG         print "pipe: sync TAG frame F"
 *   !shot N           write <dir>/<name>_<N>.ppm of what is on screen now
 *   !where            print the dev end block (main.c) as it stands now
 *   !mark ID          checkpoint: fork a sleeping copy of the whole process
 *   !rollback ID K..  wake checkpoint ID as the live run and exit; K.. are the
 *                     checkpoints still wanted, every other one is killed
 *   !drop ID          kill checkpoint ID
 *   !quit             end the run
 * A checkpoint is the process itself, so a rollback restores everything --
 * walking paths, alerts, menus -- where a save file re-plans every walk. Each
 * sleeper exits when stdin closes, so a harness that dies leaves nothing. */

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "platform.h"

#define SCR_W          640
#define SCR_H          480
#define FRAME_US       16750u   /* the device's measured frame period */
#define MAX_STEPS      8192
#define MAX_SHOTS      64
#define DEFAULT_FRAMES 3600u
#define SCRIPT_CAP     65536
#define PIPE_LINE_CAP  65536
#define MAX_MARKS      256

typedef struct {
    uint32_t mask;
    uint32_t frames;
} step_t;

static uint32_t g_pixels[SCR_W * SCR_H];
static fb_t     g_fb;
static uint64_t g_clock_us = 1000000u;
static uint32_t g_frame;                 /* presents so far */

static step_t   g_steps[MAX_STEPS];
static int      g_n_steps;
static uint32_t g_script_frames;         /* sum of step frames */
static int      g_have_script;

static uint32_t g_shots[MAX_SHOTS];
static int      g_n_shots;
static int      g_shots_done;
static const char *g_shot_name = "shot";
static const char *g_shot_dir  = "build/shots";
static int      g_keys;           /* --keys: name the keyboard, not the buttons */
static uint32_t g_max_frames;
static int      g_bad_args;

/* --pipe */
typedef struct {
    int   id;
    pid_t pid;
    int   wake;     /* write end; the sleeper waits on the read end */
} mark_t;

typedef struct {
    int n;
    int keep[MAX_MARKS];
} wake_msg_t;

static int      g_pipe;
static int      g_pipe_quit;
static uint32_t g_base;                  /* frame the queued steps start at */
static mark_t   g_marks[MAX_MARKS];
static int      g_n_marks;

/* main.c: the dev end block, printed on demand for the pipe. Weak because
 * the game-layer tests link this backend without main.c. */
void tw_dev_report(void) __attribute__((weak));

static const struct { const char *name; uint32_t bit; } BUTTON_NAMES[] = {
    { "UP", TW_BTN_UP }, { "DOWN", TW_BTN_DOWN }, { "LEFT", TW_BTN_LEFT },
    { "RIGHT", TW_BTN_RIGHT }, { "A", TW_BTN_A }, { "B", TW_BTN_B },
    { "X", TW_BTN_X }, { "Y", TW_BTN_Y }, { "L1", TW_BTN_L1 },
    { "R1", TW_BTN_R1 }, { "L2", TW_BTN_L2 }, { "R2", TW_BTN_R2 },
    { "SELECT", TW_BTN_SELECT }, { "START", TW_BTN_START },
    { "MENU", TW_BTN_MENU }
};

static int parse_step(const char *tok, size_t len, step_t *out)
{
    char   buf[64];
    char  *star;
    char  *name;
    char  *save = NULL;

    if ((len == 0u) || (len >= sizeof buf)) { return 0; }
    (void)memcpy(buf, tok, len);
    buf[len] = '\0';
    out->mask   = 0u;
    out->frames = 1u;
    star = strchr(buf, '*');
    if (star != NULL) {
        char *end = NULL;
        long  n   = strtol(star + 1, &end, 10);

        if ((end == (star + 1)) || (*end != '\0') || (n <= 0L) || (n > 1000000L)) {
            return 0;
        }
        out->frames = (uint32_t)n;
        *star = '\0';
    }
    if (strcmp(buf, "_") == 0) { return 1; }
    for (name = strtok_r(buf, "+", &save); name != NULL;
         name = strtok_r(NULL, "+", &save)) {
        size_t k;
        int    found = 0;

        for (k = 0u; k < (sizeof BUTTON_NAMES / sizeof BUTTON_NAMES[0]); ++k) {
            if (strcmp(name, BUTTON_NAMES[k].name) == 0) {
                out->mask |= BUTTON_NAMES[k].bit;
                found = 1;
            }
        }
        if (found == 0) { return 0; }
    }
    return 1;
}

static int parse_script(const char *s)
{
    size_t i = 0u;

    g_n_steps = 0;
    g_script_frames = 0u;
    while (s[i] != '\0') {
        size_t start;

        if (s[i] == '#') {
            while ((s[i] != '\0') && (s[i] != '\n')) { i++; }
            continue;
        }
        if ((s[i] == ',') || (s[i] == ' ') || (s[i] == '\t') ||
            (s[i] == '\n') || (s[i] == '\r')) {
            i++;
            continue;
        }
        start = i;
        while ((s[i] != '\0') && (s[i] != ',') && (s[i] != ' ') &&
               (s[i] != '\t') && (s[i] != '\n') && (s[i] != '\r') &&
               (s[i] != '#')) {
            i++;
        }
        if (g_n_steps >= MAX_STEPS) {
            (void)fprintf(stderr, "headless: script longer than %d steps\n", MAX_STEPS);
            return 0;
        }
        if (!parse_step(s + start, i - start, &g_steps[g_n_steps])) {
            (void)fprintf(stderr, "headless: bad script step '%.*s'\n",
                          (int)(i - start), s + start);
            return 0;
        }
        g_script_frames += g_steps[g_n_steps].frames;
        g_n_steps++;
    }
    g_have_script = 1;
    return 1;
}

static int load_script(const char *arg)
{
    static char buf[SCRIPT_CAP];
    FILE       *f;
    size_t      n;

    if (arg[0] != '@') { return parse_script(arg); }
    f = fopen(arg + 1, "rb");
    if (f == NULL) {
        (void)fprintf(stderr, "headless: cannot open script %s\n", arg + 1);
        return 0;
    }
    n = fread(buf, 1u, sizeof buf - 1u, f);
    (void)fclose(f);
    buf[n] = '\0';
    return parse_script(buf);
}

static int parse_shots(const char *arg)
{
    const char *p = arg;

    g_n_shots = 0;
    while (*p != '\0') {
        char *end = NULL;
        long  v   = strtol(p, &end, 10);

        if ((end == p) || (v < 0L) || (g_n_shots >= MAX_SHOTS)) { return 0; }
        g_shots[g_n_shots++] = (uint32_t)v;
        p = end;
        if (*p == ',') { p++; }
    }
    return (g_n_shots > 0) ? 1 : 0;
}

void plat_args(int argc, char **argv)
{
    int i;

    for (i = 1; i < argc; ++i) {
        const char *next = (i + 1 < argc) ? argv[i + 1] : NULL;
        int         ok   = 1;

        if (strcmp(argv[i], "--script") == 0) {
            ok = (next != NULL) && load_script(next);
        } else if (strcmp(argv[i], "--shot-at") == 0) {
            ok = (next != NULL) && parse_shots(next);
        } else if (strcmp(argv[i], "--keys") == 0) {
            g_keys = 1;
            continue;
        } else if (strcmp(argv[i], "--shot-name") == 0) {
            ok = (next != NULL);
            if (ok) { g_shot_name = next; }
        } else if (strcmp(argv[i], "--shot-dir") == 0) {
            ok = (next != NULL);
            if (ok) { g_shot_dir = next; }
        } else if (strcmp(argv[i], "--pipe") == 0) {
            g_pipe = 1;
            continue;
        } else if (strcmp(argv[i], "--frames") == 0) {
            ok = (next != NULL) && (atol(next) > 0L);
            if (ok) { g_max_frames = (uint32_t)atol(next); }
        } else {
            continue;
        }
        if (!ok) {
            (void)fprintf(stderr, "headless: bad %s\n", argv[i]);
            g_bad_args = 1;
        }
        i++;
    }
}

/* mkdir -p */
static int make_dirs(const char *dir)
{
    char   path[512];
    size_t i;
    size_t n = strlen(dir);

    if ((n == 0u) || (n >= sizeof path)) { return 0; }
    (void)memcpy(path, dir, n + 1u);
    for (i = 1u; i <= n; ++i) {
        if ((path[i] == '/') || (path[i] == '\0')) {
            char c = path[i];

            path[i] = '\0';
            if ((mkdir(path, 0755) != 0) && (errno != EEXIST)) { return 0; }
            path[i] = c;
        }
    }
    return 1;
}

bool plat_init(void)
{
    if (g_bad_args != 0) { return false; }
    g_fb.pixels = g_pixels;
    g_fb.w      = SCR_W;
    g_fb.h      = SCR_H;
    g_fb.pitch  = SCR_W;
    if ((g_max_frames == 0u) && (g_n_shots > 0)) {
        int i;

        for (i = 0; i < g_n_shots; ++i) {
            if (g_shots[i] >= g_max_frames) { g_max_frames = g_shots[i] + 1u; }
        }
    }
    if (g_pipe != 0) {
        if (g_max_frames == 0u) { g_max_frames = 0xFFFFFFFFu; }
        /* Checkpoints are never waited on; the kernel reaps them. */
        (void)signal(SIGCHLD, SIG_IGN);
    }
    if (g_max_frames == 0u) {
        g_max_frames = (g_have_script != 0) ? (g_script_frames + 1u) : DEFAULT_FRAMES;
    }
    if ((g_n_shots > 0) && !make_dirs(g_shot_dir)) {
        (void)fprintf(stderr, "headless: cannot create %s\n", g_shot_dir);
        return false;
    }
    return true;
}

void plat_shutdown(void)
{
    if (g_shots_done < g_n_shots) {
        (void)fprintf(stderr, "headless: exited before %d of %d shots\n",
                      g_n_shots - g_shots_done, g_n_shots);
    }
}

fb_t *plat_framebuffer(void)
{
    return &g_fb;
}

static void write_ppm(uint32_t frame)
{
    static uint8_t row[SCR_W * 3];
    char           path[512];
    FILE          *f;
    int            y;

    (void)snprintf(path, sizeof path, "%s/%s_%06u.ppm", g_shot_dir, g_shot_name,
                   (unsigned)frame);
    f = fopen(path, "wb");
    if (f == NULL) {
        (void)fprintf(stderr, "headless: cannot write %s\n", path);
        return;
    }
    (void)fprintf(f, "P6\n%d %d\n255\n", SCR_W, SCR_H);
    for (y = 0; y < SCR_H; ++y) {
        int x;

        for (x = 0; x < SCR_W; ++x) {
            uint32_t c = g_pixels[(y * SCR_W) + x];

            row[(x * 3)]     = (uint8_t)((c >> 16) & 0xFFu);
            row[(x * 3) + 1] = (uint8_t)((c >> 8) & 0xFFu);
            row[(x * 3) + 2] = (uint8_t)(c & 0xFFu);
        }
        (void)fwrite(row, 1u, sizeof row, f);
    }
    (void)fclose(f);
    (void)printf("headless: wrote %s\n", path);
}

void plat_present(const rect_t *dirty, int n_dirty)
{
    int i;

    (void)dirty;
    (void)n_dirty;
    for (i = 0; i < g_n_shots; ++i) {
        if (g_shots[i] == g_frame) {
            write_ppm(g_frame);
            g_shots_done++;
        }
    }
    g_frame++;
    g_clock_us += FRAME_US;
}

/* One line of stdin, a byte at a time: nothing past the newline may be read
 * into this process, because a checkpoint may take over from it and must find
 * the rest still in the pipe. 0 at end of input. */
static int pipe_line(char *buf, size_t cap)
{
    size_t n = 0u;

    for (;;) {
        char    c;
        ssize_t r = read(0, &c, 1u);

        if (r < 0) {
            if (errno == EINTR) { continue; }
            return 0;
        }
        if (r == 0) {
            if (n == 0u) { return 0; }
            break;
        }
        if (c == '\n') { break; }
        if ((n + 1u) < cap) { buf[n++] = c; }
    }
    buf[n] = '\0';
    return 1;
}

static int mark_find(int id)
{
    int i;

    for (i = 0; i < g_n_marks; ++i) {
        if (g_marks[i].id == id) { return i; }
    }
    return -1;
}

static void mark_forget(int i)
{
    (void)close(g_marks[i].wake);
    g_n_marks--;
    g_marks[i] = g_marks[g_n_marks];
}

static int mark_kept(const wake_msg_t *msg, int id)
{
    int k;

    for (k = 0; k < msg->n; ++k) {
        if (msg->keep[k] == id) { return 1; }
    }
    return 0;
}

/* The checkpoint's side: sleep until woken, or until the harness closes
 * stdin. Woken, fork the live run from here and go back to sleep, so one
 * checkpoint can be rolled back to again and again. Returns only in the new
 * live run. */
static void mark_sleep(int id, int rfd, int wfd)
{
    for (;;) {
        struct pollfd pf[2];
        wake_msg_t    msg;
        pid_t         pid;
        pid_t         sleeper = getpid();
        int           i;

        pf[0].fd = rfd; pf[0].events = POLLIN; pf[0].revents = 0;
        pf[1].fd = 0;   pf[1].events = 0;      pf[1].revents = 0;
        if (poll(pf, 2u, -1) < 0) {
            if (errno == EINTR) { continue; }
            _exit(1);
        }
        if ((pf[1].revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) { _exit(0); }
        if ((pf[0].revents & POLLIN) == 0) { continue; }
        if (read(rfd, &msg, sizeof msg) != (ssize_t)sizeof msg) { _exit(1); }
        pid = fork();
        if (pid < 0) { _exit(1); }
        if (pid > 0) { continue; }
        /* The live run again. Forget the checkpoints the harness let go of
         * (their sleepers are dead), and remember this one. */
        (void)close(rfd);
        for (i = g_n_marks - 1; i >= 0; --i) {
            if (mark_kept(&msg, g_marks[i].id) == 0) { mark_forget(i); }
        }
        g_marks[g_n_marks].id   = id;
        /* Not getppid(): this sleeper exits on a stdin HUP, and if that lands
         * first the new run has been reparented, so getppid() names the
         * reaper. In a desktop session that is `systemd --user`, and the
         * SIGKILL meant for this checkpoint would take the whole session. */
        g_marks[g_n_marks].pid  = sleeper;
        g_marks[g_n_marks].wake = wfd;
        g_n_marks++;
        return;
    }
}

static void write_ppm(uint32_t frame);

static void pipe_mark(int id)
{
    int   fds[2];
    pid_t pid;

    if ((g_n_marks >= MAX_MARKS) || (mark_find(id) >= 0) || (pipe(fds) != 0)) {
        (void)printf("pipe: mark %d refused\n", id);
        return;
    }
    pid = fork();
    if (pid < 0) {
        (void)close(fds[0]);
        (void)close(fds[1]);
        (void)printf("pipe: mark %d refused\n", id);
        return;
    }
    if (pid == 0) {
        mark_sleep(id, fds[0], fds[1]);
        return;
    }
    (void)close(fds[0]);
    g_marks[g_n_marks].id   = id;
    g_marks[g_n_marks].pid  = pid;
    g_marks[g_n_marks].wake = fds[1];
    g_n_marks++;
}

static void pipe_rollback(const char *args)
{
    wake_msg_t  msg;
    const char *p   = args;
    char       *end = NULL;
    long        id  = strtol(p, &end, 10);
    int         at;
    int         i;

    (void)memset(&msg, 0, sizeof msg);
    p = end;
    while (msg.n < MAX_MARKS) {
        long k = strtol(p, &end, 10);

        if (end == p) { break; }
        msg.keep[msg.n++] = (int)k;
        p = end;
    }
    if (mark_find((int)id) < 0) {
        (void)printf("pipe: rollback %ld: no such mark\n", id);
        return;
    }
    for (i = g_n_marks - 1; i >= 0; --i) {
        if ((g_marks[i].id != (int)id) && (mark_kept(&msg, g_marks[i].id) == 0)) {
            (void)kill(g_marks[i].pid, SIGKILL);
            mark_forget(i);
        }
    }
    at = mark_find((int)id);
    if (write(g_marks[at].wake, &msg, sizeof msg) != (ssize_t)sizeof msg) {
        (void)printf("pipe: rollback %ld: the mark did not wake\n", id);
        return;
    }
    _exit(0);
}

static void pipe_quit(void)
{
    while (g_n_marks > 0) {
        (void)kill(g_marks[g_n_marks - 1].pid, SIGKILL);
        mark_forget(g_n_marks - 1);
    }
    g_pipe_quit = 1;
}

/* Every queued step has been played: read until there is something to play
 * again, running the commands on the way. */
static void pipe_fill(void)
{
    static char line[PIPE_LINE_CAP];

    g_base = g_frame;
    g_n_steps = 0;
    g_script_frames = 0u;
    while ((g_script_frames == 0u) && (g_pipe_quit == 0)) {
        if (pipe_line(line, sizeof line) == 0) { pipe_quit(); break; }
        if (line[0] != '!') {
            if (!parse_script(line)) { pipe_quit(); }
        } else if (strncmp(line, "!sync", 5u) == 0) {
            (void)printf("pipe: sync%s frame %u\n", line + 5, (unsigned)g_frame);
        } else if (strcmp(line, "!where") == 0) {
            if (tw_dev_report != NULL) { tw_dev_report(); }
        } else if (strncmp(line, "!shot ", 6u) == 0) {
            if (make_dirs(g_shot_dir)) { write_ppm((uint32_t)strtoul(line + 6, NULL, 10)); }
        } else if (strncmp(line, "!mark ", 6u) == 0) {
            pipe_mark((int)strtol(line + 6, NULL, 10));
        } else if (strncmp(line, "!rollback ", 10u) == 0) {
            pipe_rollback(line + 10);
        } else if (strncmp(line, "!drop ", 6u) == 0) {
            int at = mark_find((int)strtol(line + 6, NULL, 10));

            if (at >= 0) {
                (void)kill(g_marks[at].pid, SIGKILL);
                mark_forget(at);
            }
        } else if (strcmp(line, "!quit") == 0) {
            pipe_quit();
        } else {
            (void)printf("pipe: unknown command %s\n", line);
        }
    }
}

uint32_t plat_buttons(void)
{
    uint32_t at;
    int      i;

    if ((g_pipe != 0) && (g_pipe_quit == 0) && (g_frame >= (g_base + g_script_frames))) {
        pipe_fill();
    }
    at = g_base;
    for (i = 0; i < g_n_steps; ++i) {
        if (g_frame < (at + g_steps[i].frames)) { return g_steps[i].mask; }
        at += g_steps[i].frames;
    }
    return 0u;
}

bool plat_quit_requested(void)
{
    if (g_pipe_quit != 0) { return true; }
    if ((g_n_shots > 0) && (g_shots_done >= g_n_shots)) { return true; }
    return g_frame >= g_max_frames;
}

uint64_t plat_ticks_us(void)
{
    return g_clock_us;
}

uint32_t plat_input_repeats(void)
{
    return 0u;
}

uint32_t plat_present_work_us(void)
{
    return 0u;
}

void plat_governor(char *out, int cap)
{
    if ((out != NULL) && (cap > 0)) { (void)snprintf(out, (size_t)cap, "headless"); }
}

/* The game's folder holds both the art and the saves here. */
void plat_dir_assets(void) { }
void plat_dir_saves(void) { }

bool plat_left_window(void)
{
    return false;
}

/* --keys draws the keyboard's names, as the PC build does. */
const char *plat_key_name(uint32_t btn)
{
    static const struct { uint32_t bit; const char *name; } K[] = {
        { TW_BTN_A, "SPACE" }, { TW_BTN_B, "ESC" },    { TW_BTN_X, "F" },
        { TW_BTN_Y, "R" },     { TW_BTN_L1, "Q" },     { TW_BTN_R1, "E" },
        { TW_BTN_START, "P" }, { TW_BTN_SELECT, "TAB" }
    };
    size_t i;

    for (i = 0u; (g_keys != 0) && (i < (sizeof K / sizeof K[0])); ++i) {
        if (K[i].bit == btn) { return K[i].name; }
    }
    return NULL;
}
