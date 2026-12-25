/* night -- sitting up at the fire.
 *
 * After dark, beside a lit fire, A offers SIT WITH whoever is still up. The
 * picture is the two of them and the fire; under it they tell one part of
 * their story, a line at a time (content/text.md section 14). With nobody else
 * up he may sit alone, and it is a part of his own. The sim holds
 * while they do. Who will talk, and when, is the sim's (tale.c). */

#include <stdio.h>
#include <string.h>

#include "alerts.h"
#include "font.h"
#include "game.h"
#include "platform.h"
#include "sprite_ids.h"
#include "text_table.h"
#include "tiles.h"

typedef char tale_parts_match[(TXT_TALE_PARTS == SIM_TALE_NIGHTS) ? 1 : -1];

#define SIT_MAX     3        /* people the menu offers at once */
#define LINE_MS     1700u    /* TUNE: a line's time to be read before the next */
#define HOLD_MS     500u     /* TUNE: A is not taken this soon after a line */
#define FIG_SCALE   5
#define GROUND_Y    292
#define TEXT_Y      330
#define TEXT_H      26
#define PAGE_X      (UI_SAFE + 4)

static char     s_sit[SIT_MAX][28];
static int      s_sit_who[SIT_MAX];
static int      s_sit_n;
static int      s_who = -1;      /* who is telling */
static int      s_part;
static int      s_shown;         /* lines up so far */
static uint64_t s_line_ms;
static uint32_t s_called_day;    /* the evening somebody last called him over + 1 */

void night_reset(void)
{
    s_who        = -1;
    s_sit_n      = 0;
    s_called_day = 0u;
}

/* Would this one be offered? One who won't talk is, and says why. */
static int sits(int p)
{
    int st = sim_tale_state(&g_sim, &g_world, p);

    return (st == TALE_OPEN) || ((st >= TALE_STORM) && (p != g_sim.leader));
}

int night_company(void)
{
    int p;

    for (p = 0; p < g_sim.pawn_n; ++p) {
        if (sim_tale_state(&g_sim, &g_world, p) == TALE_OPEN) { return p; }
    }
    return -1;
}

/* Is anybody asleep at the fire he is sitting at? */
int night_sleepers(void)
{
    int p;

    for (p = 0; p < g_sim.pawn_n; ++p) {
        if ((p != g_sim.leader) && (g_sim.pawn[p].alive != 0u) && (g_sim.pawn[p].joined != 0u) &&
            sim_at_fire(&g_sim, g_sim.pawn[p].tile)) {
            return 1;
        }
    }
    return 0;
}

/* The menu's SIT WITH items, the least told first. Returns how many. */
int night_offers(const char *item[], int cap)
{
    int told;
    int p;

    s_sit_n = 0;
    for (told = 0; told < SIM_TALE_NIGHTS; ++told) {
        for (p = 0; (p < g_sim.pawn_n) && (s_sit_n < SIT_MAX) && (s_sit_n < cap); ++p) {
            char name[16];

            if (((int)g_sim.tale[p] != told) || (sits(p) == 0)) { continue; }
            text_pawn_name(p, name, sizeof name);
            if (p == g_sim.leader) { (void)snprintf(s_sit[s_sit_n], sizeof s_sit[0], "SIT ALONE"); }
            else { (void)snprintf(s_sit[s_sit_n], sizeof s_sit[0], "SIT WITH %s", name); }
            s_sit_who[s_sit_n] = p;
            item[s_sit_n] = s_sit[s_sit_n];
            s_sit_n++;
        }
    }
    return s_sit_n;
}

static void wont(int p, int state)
{
    static char line[64];
    const char *why = (state == TALE_STORM)   ? TXT_NIGHT_STORM
                    : (state == TALE_MISSING) ? TXT_NIGHT_MISSING
                    : (state == TALE_THIRSTY) ? TXT_NIGHT_THIRSTY
                    : (state == TALE_HUNGRY)  ? TXT_NIGHT_HUNGRY
                                              : TXT_NIGHT_TIRED;
    char name[16];

    text_pawn_name(p, name, sizeof name);
    (void)text_fill(line, sizeof line, why, name, NULL, NULL, 0);
    ui_message(line, 180, MSG_PRI_SHOUT);
}

/* Was `verb` one of the menu's SIT WITH items? Then it is done. */
int night_sit(const char *verb)
{
    int i;

    for (i = 0; i < s_sit_n; ++i) {
        int p;
        int part;

        if (verb != s_sit[i]) { continue; }
        p    = s_sit_who[i];
        part = sim_tale_tell(&g_sim, &g_world, p);
        g_mode = MODE_MAP;
        if (part < 0) {
            wont(p, sim_tale_state(&g_sim, &g_world, p));
            return 1;
        }
        s_who     = p;
        s_part    = part;
        s_shown   = 1;
        s_line_ms = g_now_ms;
        g_mode    = MODE_TALE;
        (void)printf("night: pawn %d tells part %d (origin %d) at tick %u\n", p, part + 1,
                     sim_pawn_origin(&g_world, p), (unsigned)g_sim.tick);
        return 1;
    }
    return 0;
}

static const char *part_line(int i)
{
    int o = sim_pawn_origin(&g_world, s_who) - 1;
    int k;

    if ((o < 0) || (i < 0)) { return NULL; }
    for (k = 0; k < TXT_TALE_LINES; ++k) {
        /* Alone, he leaves out what is said to somebody. */
        if ((s_who == g_sim.leader) && ((((unsigned)TXT_TALE_TO[o][s_part] >> (unsigned)k) & 1u) != 0u)) { continue; }
        if (i == 0) { return TXT_TALE[o][s_part][k]; }
        i--;
    }
    return NULL;
}

static int part_lines(void)
{
    int n = 0;

    while (part_line(n) != NULL) { n++; }
    return n;
}

/* Lines come up by themselves; A brings the next at once, and after the last
 * puts him back at the fire. B leaves the rest unread: it has been told. */
int night_input(uint32_t edge)
{
    int      n    = part_lines();
    uint64_t been = g_now_ms - s_line_ms;

    if ((edge & TW_BTN_B) != 0u) { s_shown = n + 1; edge |= TW_BTN_A; been = LINE_MS; }
    if (s_shown <= n) {
        if ((been >= (uint64_t)LINE_MS) ||
            (((edge & TW_BTN_A) != 0u) && (been >= (uint64_t)HOLD_MS))) {
            s_shown++;
            s_line_ms = g_now_ms;
        }
    } else if (((edge & TW_BTN_A) != 0u) && (been >= (uint64_t)HOLD_MS)) {
        s_who  = -1;
        g_mode = MODE_MAP;
    }
    return 1;   /* the fire moves */
}

/* --- the picture ---------------------------------------------------------- */

/* Members of the palette's own night forms (sprite_ids.h, NIGHT_RGB). */
#define NIGHT_SKY 0xFF0B0D10u
static const uint32_t GLOW[4] = { 0xFF130C0Au, 0xFF211411u, 0xFF3A241Fu, 0xFF5C382Fu };

/* A pool of firelight on the dark, in stepped rings: the game has no smooth
 * shading anywhere else either. */
static void firelight(fb_t *fb, int cx, int cy, int flicker)
{
    static const int R[4] = { 250, 185, 125, 70 };
    int k;

    for (k = 0; k < 4; ++k) {
        int r = R[k] + (((flicker + k) & 1) * 4);
        int y;

        for (y = -r; y <= r; y += 4) {
            int x = 0;
            int row = cy + (y / 2);

            while (((x * x) + (y * y)) < (r * r)) { x += 4; }
            if ((row >= 0) && (row < GROUND_Y + 24)) { fill_rect(fb, cx - x, row, x * 2, 2, GLOW[k]); }
        }
    }
}

static void stars(fb_t *fb)
{
    int i;

    for (i = 0; i < 46; ++i) {
        uint32_t h = (uint32_t)(i + 1) * 2654435761u;
        int      x = (int)((h >> 8) % (uint32_t)fb->w);
        int      y = (int)((h >> 19) % 150u);

        if ((((g_now_ms / 700u) + (uint64_t)i) % 9u) == 0u) { continue; }   /* a few go out and come back */
        fill_rect(fb, x, y + 8, 2, 2, ((h & 3u) == 0u) ? UI_TEXT : UI_DIM);
    }
}

void night_draw(fb_t *fb)
{
    char name[16];
    int  n       = part_lines();
    int  flicker = (int)(g_now_ms / 180u);
    int  cx      = fb->w / 2;
    int  cell    = 16 * FIG_SCALE;
    int  i;

    if (s_who < 0) { return; }
    fill_rect(fb, 0, 0, fb->w, fb->h, NIGHT_SKY);
    stars(fb);
    firelight(fb, cx, GROUND_Y - 40, flicker);
    fill_rect(fb, 0, GROUND_Y + 24, fb->w, fb->h - (GROUND_Y + 24), UI_SCREEN);
    draw_seated(fb, s_who, (cx - 70) - cell, GROUND_Y - cell + 8, FIG_SCALE, 1);
    if (s_who != g_sim.leader) {
        draw_seated(fb, g_sim.leader, cx + 70, GROUND_Y - cell + 8, FIG_SCALE, 0);
    }
    tiles_draw_sprite_ex(fb, cx - (cell / 2), GROUND_Y - cell + 12,
                         SPR_FIRE_LOOSE_A + (flicker % 3), FIG_SCALE, 16, 0);

    /* Who, and how much of theirs has been told: a stone laid for each part. */
    text_pawn_name(s_who, name, sizeof name);
    (void)font_draw(fb, PAGE_X, PAGE_X, name, UI_SEL, NIGHT_SKY, 2);
    for (i = 0; i < SIM_TALE_NIGHTS; ++i) {
        fill_rect(fb, PAGE_X + (i * 18), PAGE_X + 24, 10, 8, (i <= s_part) ? UI_SEL : UI_DIM);
        if (i > s_part) { fill_rect(fb, PAGE_X + (i * 18) + 2, PAGE_X + 26, 6, 4, NIGHT_SKY); }
    }
    for (i = 0; (i < n) && (i < s_shown); ++i) {
        const char *line = part_line(i);

        (void)font_draw(fb, (fb->w - (((int)strlen(line) * 12) - 2)) / 2, TEXT_Y + (i * TEXT_H),
                        line, UI_TITLE, UI_SCREEN, 2);
    }
    if (s_shown > n) {
        const char *end = (s_part == (SIM_TALE_NIGHTS - 1)) ? TXT_NIGHT_ALL : TXT_NIGHT_MORE;

        (void)font_draw(fb, PAGE_X, fb->h - 38, end, UI_DIM, UI_SCREEN, 2);
        const char *up  = keys_text("A  GET UP");

        (void)font_draw(fb, (fb->w - PAGE_X) - (((int)strlen(up) * 12) - 2), fb->h - 38, up,
                        UI_SEL, UI_SCREEN, 2);
    }
}

/* --- being asked over ------------------------------------------------------ */

static int heard_any(void)
{
    int p;

    for (p = 0; p < g_sim.pawn_n; ++p) {
        if ((p != g_sim.leader) && (g_sim.tale[p] != 0u)) { return 1; }
    }
    return 0;
}

/* Until he has once sat down with anybody, somebody at the fire calls him
 * over, once an evening. */
int night_frame(void)
{
    static char line[64];
    char        name[16];
    uint32_t    day = g_sim.tick / SIM_DAY_TICKS;
    int         p;

    if ((g_mode != MODE_MAP) || (heard_any() != 0) || (s_called_day == (day + 1u)) ||
        (sim_is_fireside_hours(&g_sim) == 0) || (g_sim.leader < 0) || (alerts_hold() != 0) ||
        ((g_msg != NULL) && (g_now_ms < g_msg_until_ms))) {
        return 0;
    }
    if (g_sim.pawn[g_sim.leader].need_act == (uint8_t)NEED_ACT_SLEEP) { return 0; }
    /* Nor while he is dry or hungry: the bar is telling him so. */
    if ((g_sim.pawn[g_sim.leader].need[NEED_THIRST] < (uint16_t)SIM_NEED_LOW) ||
        (g_sim.pawn[g_sim.leader].need[NEED_HUNGER] < (uint16_t)SIM_NEED_LOW)) { return 0; }
    for (p = 0; p < g_sim.pawn_n; ++p) {
        const pawn_t *pw = &g_sim.pawn[p];

        if ((p == g_sim.leader) || (pw->alive == 0u) || (pw->joined == 0u) ||
            (pw->need_act == (uint8_t)NEED_ACT_SLEEP) || !sim_at_fire(&g_sim, pw->tile)) {
            continue;
        }
        text_pawn_name(p, name, sizeof name);
        (void)text_fill(line, sizeof line, TXT_NIGHT_CALL, name, NULL, NULL, 0);
        ui_message(line, 240, MSG_PRI_SHOUT);
        s_called_day = day + 1u;
        (void)printf("night: pawn %d calls him over at tick %u\n", p, (unsigned)g_sim.tick);
        return 1;
    }
    return 0;
}
