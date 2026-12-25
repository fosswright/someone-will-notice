/* evread -- read button events from the device and print them raw.
 *
 * READ ONLY. Opens the event node O_RDONLY and never calls EVIOCGRAB --
 * grabbing input while MainUI is running is a state change, and this tool
 * must not make one. If MainUI consumes events and nothing arrives here, that
 * is a finding to report, not a thing to work around.
 *
 * Output is unbuffered so a partial capture is still informative if the run is
 * interrupted.
 *
 * The key-code names below come from linux/input-event-codes.h. They are
 * printed as a convenience for reading the transcript. THE OBSERVED CODE IS
 * THE DATA -- the name is a lookup, and a name appearing next to a code says
 * nothing about which physical button was pressed. That mapping is exactly
 * what the mapping mode exists to establish, and it comes from a person pressing buttons.
 *
 * Usage:  evread [device] [seconds]              -- raw capture
 *         evread --map <device> <name>...       -- prompted, one button at a time
 *
 * --map exists because positional matching against a memorised sequence has a
 * silent failure mode: if two buttons are pressed out of order, the count is
 * still correct and the mapping is silently wrong. Prompting per button makes
 * a missed or misordered press visible instead of shifting everything after
 * it.
 */

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static const char *key_name(uint16_t code);
static const char *type_name(uint16_t type);
static const char *value_name(int32_t value);
static long        elapsed_ms(const struct timespec *start);
static int         await_press(int fd, const char *label, long timeout_ms,
                               uint16_t *out_code);
static void        drain_for(int fd, long ms);

static const char *type_name(uint16_t type)
{
    switch (type) {
    case EV_SYN: return "EV_SYN";
    case EV_KEY: return "EV_KEY";
    case EV_REP: return "EV_REP";
    case EV_MSC: return "EV_MSC";
    default:     return "EV_?";
    }
}

static const char *value_name(int32_t value)
{
    switch (value) {
    case 0:  return "RELEASE";
    case 1:  return "PRESS";
    case 2:  return "REPEAT";
    default: return "?";
    }
}

static const char *key_name(uint16_t code)
{
    switch (code) {
    case 1:   return "KEY_ESC";
    case 14:  return "KEY_BACKSPACE";
    case 15:  return "KEY_TAB";
    case 18:  return "KEY_E";
    case 20:  return "KEY_T";
    case 28:  return "KEY_ENTER";
    case 29:  return "KEY_LEFTCTRL";
    case 42:  return "KEY_LEFTSHIFT";
    case 56:  return "KEY_LEFTALT";
    case 57:  return "KEY_SPACE";
    case 97:  return "KEY_RIGHTCTRL";
    case 103: return "KEY_UP";
    case 105: return "KEY_LEFT";
    case 106: return "KEY_RIGHT";
    case 108: return "KEY_DOWN";
    case 114: return "KEY_VOLUMEDOWN";
    case 115: return "KEY_VOLUMEUP";
    case 116: return "KEY_POWER";
    default:  return "(not in the P0.2 bitmask decode)";
    }
}

static long elapsed_ms(const struct timespec *start)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0) { return 0L; }
    return (now.tv_sec - start->tv_sec) * 1000L
         + (now.tv_nsec - start->tv_nsec) / 1000000L;
}

/* Wait for one EV_KEY PRESS (value==1). Returns 0 and sets *out_code on a
 * press, 1 on timeout, -1 on error. REPEAT and RELEASE are ignored -- only a
 * fresh press identifies a button. */
static int await_press(int fd, const char *label, long timeout_ms,
                       uint16_t *out_code)
{
    struct timespec start;
    struct pollfd   pfd;

    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) { return -1; }

    pfd.fd      = fd;
    pfd.events  = POLLIN;
    pfd.revents = 0;

    printf("PRESS: %-8s ", label);

    for (;;) {
        long remaining = timeout_ms - elapsed_ms(&start);
        int  pr;

        if (remaining <= 0L) { return 1; }
        if (remaining > 500L) { remaining = 500L; }

        pr = poll(&pfd, 1u, (int)remaining);
        if (pr < 0) {
            if (errno == EINTR) { continue; }
            return -1;
        }
        if (pr == 0) { continue; }

        {
            struct input_event ev;
            ssize_t            got = read(fd, &ev, sizeof ev);

            if (got != (ssize_t)sizeof ev) { continue; }
            if (ev.type != EV_KEY)         { continue; }
            if (ev.value != 1)             { continue; }   /* only a fresh PRESS */

            *out_code = ev.code;
            return 0;
        }
    }
}

/* Swallow whatever follows a press -- REPEATs, the RELEASE, and any switch
 * bounce -- so the next prompt cannot be answered by the previous button. */
static void drain_for(int fd, long ms)
{
    struct timespec start;
    struct pollfd   pfd;

    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) { return; }

    pfd.fd      = fd;
    pfd.events  = POLLIN;
    pfd.revents = 0;

    for (;;) {
        long remaining = ms - elapsed_ms(&start);
        struct input_event ev;

        if (remaining <= 0L) { return; }
        if (poll(&pfd, 1u, (int)remaining) <= 0) { continue; }
        if (read(fd, &ev, sizeof ev) != (ssize_t)sizeof ev) { return; }
    }
}

int main(int argc, char **argv)
{
    const char     *path = (argc > 1) ? argv[1] : "/dev/input/event0";
    int             secs = (argc > 2) ? atoi(argv[2]) : 30;
    struct timespec start;
    struct pollfd   pfd;
    unsigned long   n_events = 0uL;
    unsigned long   n_press  = 0uL;
    long            budget_ms;
    int             fd;

    (void)setvbuf(stdout, NULL, _IONBF, 0);

    /* --- prompted mapping mode ------------------------------------------ */
    if (argc > 3 && strcmp(argv[1], "--map") == 0) {
        int mfd = open(argv[2], O_RDONLY);
        int i;
        int mapped  = 0;
        int skipped = 0;

        if (mfd < 0) {
            fprintf(stderr, "evread: open(%s) failed: %s\n",
                    argv[2], strerror(errno));
            return 1;
        }
        printf("device = %s\n", argv[2]);
        printf("mode   = prompted mapping, %d buttons, 10 s each\n", argc - 3);
        printf("NOTE: opened O_RDONLY, no EVIOCGRAB. MainUI left running.\n");
        printf("Press ONLY the button named on each line, then wait.\n");
        printf("============================================================\n");

        for (i = 3; i < argc; ++i) {
            uint16_t code = 0u;
            int      r    = await_press(mfd, argv[i], 10000L, &code);

            if (r == 0) {
                printf("-> code=%-4u %s\n", code, key_name(code));
                mapped++;
                drain_for(mfd, 400L);
            } else if (r == 1) {
                printf("-> TIMEOUT, SKIPPED\n");
                skipped++;
            } else {
                printf("-> ERROR: %s\n", strerror(errno));
                skipped++;
            }
        }

        printf("============================================================\n");
        printf("mapped: %d   skipped: %d   of %d requested\n",
               mapped, skipped, argc - 3);
        (void)close(mfd);
        return 0;
    }

    if (secs < 1 || secs > 300) { secs = 30; }
    budget_ms = (long)secs * 1000L;

    fd = open(path, O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "evread: open(%s) failed: %s\n", path, strerror(errno));
        return 1;
    }

    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) {
        fprintf(stderr, "evread: clock_gettime failed: %s\n", strerror(errno));
        (void)close(fd);
        return 1;
    }

    printf("device = %s\n", path);
    printf("window = %d s\n", secs);
    printf("NOTE: opened O_RDONLY, no EVIOCGRAB. MainUI left running.\n");
    printf("\n");
    printf("============================================================\n");
    printf("  READY - press UP now, pause 2 seconds, then press LEFT\n");
    printf("============================================================\n");
    printf("=== CAPTURE WINDOW OPEN ===\n");

    pfd.fd      = fd;
    pfd.events  = POLLIN;
    pfd.revents = 0;

    for (;;) {
        long remaining = budget_ms - elapsed_ms(&start);
        int  pr;

        if (remaining <= 0L) { break; }
        if (remaining > 1000L) { remaining = 1000L; }

        pr = poll(&pfd, 1u, (int)remaining);
        if (pr < 0) {
            if (errno == EINTR) { continue; }
            fprintf(stderr, "evread: poll failed: %s\n", strerror(errno));
            break;
        }
        if (pr == 0) { continue; }

        {
            struct input_event ev;
            ssize_t            got = read(fd, &ev, sizeof ev);

            if (got < 0) {
                if (errno == EINTR || errno == EAGAIN) { continue; }
                fprintf(stderr, "evread: read failed: %s\n", strerror(errno));
                break;
            }
            if (got != (ssize_t)sizeof ev) {
                fprintf(stderr, "evread: short read: %ld of %lu bytes\n",
                        (long)got, (unsigned long)sizeof ev);
                continue;
            }

            n_events++;
            if (ev.type == EV_SYN) { continue; }   /* separators, not data */

            if (ev.type == EV_KEY) {
                if (ev.value == 1) { n_press++; }
                printf("[%6ld ms] type=%u (%-6s) code=%-4u value=%d (%-7s) %s\n",
                       elapsed_ms(&start), ev.type, type_name(ev.type),
                       ev.code, ev.value, value_name(ev.value),
                       key_name(ev.code));
            } else {
                printf("[%6ld ms] type=%u (%-6s) code=%-4u value=%d\n",
                       elapsed_ms(&start), ev.type, type_name(ev.type),
                       ev.code, ev.value);
            }
        }
    }

    printf("=== CAPTURE WINDOW CLOSED ===\n");
    printf("total events read: %lu (including EV_SYN separators)\n", n_events);
    printf("key PRESS events:  %lu\n", n_press);
    if (n_press == 0uL) {
        printf("\nNO PRESSES CAPTURED. This is itself informative -- it may mean\n");
        printf("MainUI is consuming events, or that the window was mistimed.\n");
        printf("Do not assume which. Report it.\n");
    }
    (void)close(fd);
    return 0;
}
