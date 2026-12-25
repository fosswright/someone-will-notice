/* The game layer's shared state. Declared in game.h. */

#include <string.h>

#include "game.h"

#define MSG_FRAME_MS 17    /* one frame at ~60 Hz, for frame-counted messages */
#define SAY_FRAMES   240   /* TUNE: how long a plain say() stays up */
#define ANSWER_MS   1800u  /* TUNE: how long an answer to a press is safe from a shout */
#define MSG_CAP      64

world_t     g_world;
sim_t       g_sim;
int         g_speed = 1;
uint64_t    g_speed_fell_ms = 0u;   /* when a shout last took it back to 1x */
int         g_speed_max = 4;   /* 1/2/4 for the player; --dev-fast-forward lifts it */
int         g_speed_uncapped = 0;
int         g_mode;
int         g_anchor_col;
int         g_anchor_row;
menu_t      g_verb;
int32_t     g_verb_tile = -1;
menu_t      g_pause;
int         g_pawn_sel;
int         g_role_sel;
uint32_t    g_generation;
uint64_t    g_now_ms;
const char *g_msg;
uint64_t    g_msg_until_ms;
int         g_msg_pri;

static char     g_msg_buf[MSG_CAP];
static uint64_t g_msg_since_ms;

void ui_message(const char *text, int frames, int priority)
{
    size_t n;

    if (text == NULL) { return; }
    if ((g_msg != NULL) && (g_now_ms < g_msg_until_ms) && (priority < g_msg_pri) &&
        ((g_msg_pri != MSG_PRI_ANSWER) || ((g_now_ms - g_msg_since_ms) < (uint64_t)ANSWER_MS))) {
        return;
    }
    g_msg_since_ms = g_now_ms;
    n = strlen(text);
    if (n >= sizeof g_msg_buf) { n = sizeof g_msg_buf - 1u; }
    (void)memcpy(g_msg_buf, text, n);
    g_msg_buf[n] = '\0';
    g_msg = g_msg_buf;
    g_msg_pri = priority;
    if (frames < 1) { frames = 1; }
    g_msg_until_ms = g_now_ms + ((uint64_t)frames * (uint64_t)MSG_FRAME_MS);
}

void say(const char *text)
{
    ui_message(text, SAY_FRAMES, MSG_PRI_ANSWER);
}
