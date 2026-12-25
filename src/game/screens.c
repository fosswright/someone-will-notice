/* Full-screen modes and their input: the title, text cards, roles,
 * chronicle, dossier, and the pause menu. To add a screen: a MODE_ in game.h, a draw
 * function called from draw_current_screen, an input function called from
 * dispatch_mode, and a way in (usually a button in map_input). */

#include <stdio.h>
#include <string.h>

#include "chron.h"
#include "alerts.h"
#include "conn.h"
#include "dossier.h"
#include "font.h"
#include "game.h"
#include "mixer.h"
#include "music.h"
#include "names.h"
#include "save.h"
#include "art.h"
#include "text_table.h"
#include "tide.h"
#include "tiles.h"
#include "worldmap.h"

#define CHRON_VIEW_ROWS 14    /* on the page */
#define CHRON_KEEP      240   /* and as far back as it turns */
/* A full screen's text starts here: inside the bezel's margin. */
#define SCR_X  (UI_SAFE + 4)
#define SCR_Y  (UI_SAFE + 4)
#define ROLE_Y      (SCR_Y + 62)   /* the roles list */
#define CHRON_DAY_W 90             /* the column the days stand in */
#define MEM_ROWS    12             /* what a person remembers, on their page */
#define CHRON_ROW_H 22             /* a line of the record: 14 px of text, 8 of air */

/* Snapshots taken on entry, not per frame: reading the chronicle file every
 * frame cost most of a frame on the device. */
static chron_event_t g_chron_view[CHRON_KEEP];
static int           g_chron_view_n;
static int           g_chron_top;    /* the first row on the page */
/* what the person on the dossier page remembers, oldest first */
static chron_event_t g_mem[MEM_ROWS];
static int           g_mem_n;
static int           g_mem_ref = -1;   /* whose g_mem is; -1 is nobody's */

#define CARD_LINE_H   26
#define CARD_MAX_LINES  8    /* the panel's limit */
#define CARD_LINE_CHARS 36   /* ... and the font's, at 2x */
#define CARD_MIN_MS   600u   /* TUNE: a card ignores A this long, so a mashed
                              * button does not dismiss what it just opened */

/* Width of `str` at `scale`, without the trailing gap column. */
static int text_w(const char *str, int scale)
{
    int n = (int)strlen(str);

    return (n > 0) ? ((n * 6 * scale) - scale) : 0;
}

static unsigned day_of(uint32_t tick)
{
    return (unsigned)(tick / SIM_DAY_TICKS) + 1u;
}

static void draw_centred(fb_t *fb, int y, const char *str, uint32_t fg,
                         uint32_t bg, int scale)
{
    (void)font_draw(fb, (fb->w - text_w(str, scale)) / 2, y, str, fg, bg, scale);
}

/* --- title ---------------------------------------------------------------- */

static int g_title_sel;
static int g_title_warn;   /* there is a colony to lose, and the first A only says so */
static const char *g_title_note;   /* why he is back here, until he presses something */
static int g_title_ids[5];
static int g_title_n;

void title_open(int have_seed)
{
    FILE *f = fopen(SAVE_PATH, "rb");

    g_title_n = 0;
    /* First, and chosen, whenever there is a game to go back to. */
    if (f != NULL) {
        g_title_ids[g_title_n++] = TITLE_CONTINUE;
        (void)fclose(f);
    }
    g_title_ids[g_title_n++] = TITLE_NEW;
    g_title_ids[g_title_n++] = TITLE_CHOOSE;
    g_title_ids[g_title_n++] = TITLE_SEED;
    g_title_ids[g_title_n++] = TITLE_QUIT;
    /* A seed on the command line asks for that island, not the last one. */
    g_title_sel = ((have_seed != 0) && (g_title_ids[0] == TITLE_CONTINUE)) ? 1 : 0;
    g_title_warn = ((have_seed == 0) && (g_title_ids[0] == TITLE_CONTINUE)) ? 1 : 0;
}

void title_say(const char *note) { g_title_note = note; }

int title_input(uint32_t edge)
{
    if (g_title_n == 0) { title_open(0); }
    if (edge != 0u) { g_title_note = NULL; }
    if ((edge & TW_BTN_UP) != 0u) {
        g_title_sel = (g_title_sel > 0) ? (g_title_sel - 1) : (g_title_n - 1);
    }
    if ((edge & TW_BTN_DOWN) != 0u) {
        g_title_sel = (g_title_sel + 1) % g_title_n;
    }
    if ((edge & (TW_BTN_UP | TW_BTN_DOWN)) != 0u) { g_title_warn &= ~2; }
    if ((edge & (TW_BTN_A | TW_BTN_START)) != 0u) {
        int id = g_title_ids[g_title_sel];

        if ((g_title_warn == 1) &&
            ((id == TITLE_NEW) || (id == TITLE_CHOOSE) || (id == TITLE_SEED))) {
            g_title_warn |= 2;   /* one save slot: a second A means it */
            return TITLE_NONE;
        }
        return id;
    }
    return TITLE_NONE;
}

/* A strip of coast along the bottom, in the world's own art at the world's
 * 3x: dry sand, the surf on the flood edge, the open sea. */
static void draw_title_sea(fb_t *fb)
{
    int cell = 16 * 3;   /* a sprite cell at 3x */
    int top  = fb->h - (cell * 2);
    int x;
    int k = 0;

    for (x = 0; x < fb->w; x += cell) {
        /* half a cell of dry sand: the menu keeps its air */
        tiles_draw_sprite_ex(fb, x, top - (cell / 2), SPR_FAM_SAND_B0 + ((k * 3) % 4), 3,
                             8, 0);
        tiles_draw_sprite(fb, x, top, SPR_TITLE_SHORE_A + (k & 1), 3);
        tiles_draw_sprite(fb, x, top + cell, SPR_FAM_SEA_B0 + ((k * 5) % 4), 3);
        k++;
    }
    /* Somebody on the sand with a fire, looking out to sea. */
    tiles_draw_sprite_ex(fb, 468, top - cell + 2, SPR_FIRE_LOOSE_A + (int)((g_now_ms / 180u) % 3u),
                         3, 16, 0);
    draw_standing(fb, 0, 522, top - cell - 6, 3);
}

/* Before the world exists: the device has no clock, so a seed not given on
 * the command line comes from the moment NEW is pressed. */
void draw_title(fb_t *fb, uint32_t seed, int have_seed)
{
    static const char *const LABEL[5] = {
        "NEW", "CHOOSE AN ISLAND", "ENTER A SEED", "CONTINUE", "QUIT"
    };
    char buf[48];
    int  i;
    int  tx = (fb->w - text_w("SOMEONE WILL NOTICE", 5)) / 2;

    if (g_title_n == 0) { title_open(0); }
    fill_rect(fb, 0, 0, fb->w, fb->h, UI_SCREEN);
    draw_title_sea(fb);
    (void)font_draw(fb, tx, 104, "SOMEONE WILL NOTICE", UI_TITLE, UI_SCREEN, 5);
    /* The tag hangs off the title's right edge, like a stamp. */
    (void)font_draw(fb, (tx + text_w("SOMEONE WILL NOTICE", 5)) - text_w(TXT_TAG, 1),
                    104 + 40, TXT_TAG, UI_HEAD, UI_SCREEN, 2);

    for (i = 0; i < g_title_n; ++i) {
        int sel = (i == g_title_sel);

        (void)snprintf(buf, sizeof buf, "%s %s", (sel != 0) ? ">" : " ",
                       LABEL[g_title_ids[i]]);
        (void)font_draw(fb, (fb->w - text_w("> CHOOSE AN ISLAND", 2)) / 2,
                        208 + (i * 24), buf, (sel != 0) ? UI_SEL : UI_TEXT,
                        UI_SCREEN, 2);
    }
    if (g_title_note != NULL) {
        draw_centred(fb, 334, g_title_note, UI_SEL, UI_SCREEN, 2);
    }
    if ((g_title_warn & 2) != 0) {
        /* Clear of the fire and the person beside it. */
        (void)font_draw(fb, 60, 334, "THIS ENDS YOUR COLONY. A YES  B NO", UI_SEL, UI_SCREEN, 2);
    }
    /* The seed and the version, centred at 2x: at 1x in the corners they
     * were under the bezel and too small to read. */
    if (have_seed != 0) {
        (void)snprintf(buf, sizeof buf, "SEED %u", (unsigned)seed);
        draw_centred(fb, SCR_Y, buf, UI_DIM, UI_SCREEN, 2);
    }
    (void)font_draw_over(fb, fb->w - UI_SAFE - 8 - text_w("EARLY ACCESS " TW_PRODUCT_VERSION, 2),
                         fb->h - UI_SAFE - 18, "EARLY ACCESS " TW_PRODUCT_VERSION, UI_TITLE, 2);
}

/* --- seed entry ------------------------------------------------------------- */

#define SEED_DIGITS 10
#define SEED_MAX    4294967295u

static int g_se_dig[SEED_DIGITS];
static int g_se_pos;

static uint32_t seed_entry_value(void)
{
    uint64_t v = 0u;
    int      i;

    for (i = 0; i < SEED_DIGITS; ++i) { v = (v * 10u) + (uint64_t)g_se_dig[i]; }
    if (v > SEED_MAX) { v = SEED_MAX; }
    return (v == 0u) ? 1u : (uint32_t)v;
}

static void seed_entry_fill(uint32_t v)
{
    int i;

    for (i = SEED_DIGITS - 1; i >= 0; --i) {
        g_se_dig[i] = (int)(v % 10u);
        v /= 10u;
    }
}

void seed_entry_open(uint32_t seed)
{
    seed_entry_fill(seed);
    g_se_pos = 0;
}

int seed_entry_input(uint32_t edge, uint32_t *seed)
{
    if ((edge & TW_BTN_LEFT) != 0u) { g_se_pos = (g_se_pos + SEED_DIGITS - 1) % SEED_DIGITS; }
    if ((edge & TW_BTN_RIGHT) != 0u) { g_se_pos = (g_se_pos + 1) % SEED_DIGITS; }
    if ((edge & (TW_BTN_UP | TW_BTN_DOWN)) != 0u) {
        int d = g_se_dig[g_se_pos] + (((edge & TW_BTN_UP) != 0u) ? 1 : 9);

        g_se_dig[g_se_pos] = d % 10;
        /* Keep the digits a legal seed, so what is shown is what will start. */
        seed_entry_fill(seed_entry_value());
    }
    if ((edge & (TW_BTN_A | TW_BTN_START)) != 0u) {
        *seed = seed_entry_value();
        return SEED_OK;
    }
    if ((edge & TW_BTN_B) != 0u) { return SEED_CANCEL; }
    return SEED_NONE;
}

void draw_seed_entry(fb_t *fb)
{
    char digit[2] = { 0, 0 };
    int  cell = 40;   /* a digit at scale 5 is 25 wide */
    int  x0   = (fb->w - ((SEED_DIGITS * cell) - 15)) / 2;
    int  i;

    fill_rect(fb, 0, 0, fb->w, fb->h, UI_SCREEN);
    draw_centred(fb, 70, "ENTER A SEED", UI_TITLE, UI_SCREEN, 4);
    draw_centred(fb, 130, "THE SAME SEED MAKES THE SAME WORLD", UI_HEAD, UI_SCREEN, 2);
    for (i = 0; i < SEED_DIGITS; ++i) {
        int x = x0 + (i * cell);

        digit[0] = (char)('0' + g_se_dig[i]);
        (void)font_draw(fb, x, 200, digit, (i == g_se_pos) ? UI_SEL : UI_TEXT,
                        UI_SCREEN, 5);
        if (i == g_se_pos) {
            fill_rect(fb, x, 246, 25, 4, UI_SEL);
        }
    }
    draw_centred(fb, 300, "UP DOWN  CHANGE THE DIGIT", UI_TEXT, UI_SCREEN, 2);
    draw_centred(fb, 326, "LEFT RIGHT  MOVE ALONG", UI_TEXT, UI_SCREEN, 2);
    draw_centred(fb, 352, keys_text("A  CHOOSE AN ISLAND"), UI_SEL, UI_SCREEN, 2);
    draw_centred(fb, 378, keys_text("B  BACK"), UI_TEXT, UI_SCREEN, 2);
}

/* --- cards ------------------------------------------------------------------ */

static int      g_card = -1;
static int      g_card_leader = -1;
static int      g_card_heir = -1;     /* CARD_LEADER_LOST: who leads now */
static int      g_card_heard = 1;     /* a companion's death: did anybody hear it */
static uint64_t g_card_since_ms;
static uint32_t g_card_seed;

static int card_is_waking(int id)
{
    int i;

    for (i = 0; i < TXT_WAKING_N; ++i) {
        if (TXT_WAKING[i] == id) { return 1; }
    }
    return 0;
}

static int card_is_fall(int id)
{
    return (id == CARD_FALL_ALL) || (id == CARD_FALL_NEED) || (id == CARD_FALL_LEADER);
}

/* A death while the run goes on: the leader's, or somebody else's. */
static int card_is_loss(int id)
{
    return (id == CARD_LEADER_LOST) || (id == CARD_COMPANION_LOST) ||
           (id == CARD_COMPANION_SOME) || (id == CARD_COMPANION_ALL);
}

void ui_set_seed(uint32_t seed) { g_card_seed = seed; }

/* For screenshots of the message line: a critical shout in the leader's
 * voice, as the alerts code would push one. */
void ui_debug_shout(void)
{
    char name[16];
    char line[64];

    text_pawn_name(g_sim.leader, name, sizeof name);
    (void)text_fill(line, sizeof line, TXT_SHOUT[SEV_CUT_OFF].line[0], name,
                    NULL, NULL, 0);
    ui_message(line, 600, MSG_PRI_CRITICAL);
}

static int card_is_storm(int id);

void ui_show_card(int card_id)
{
    if ((card_id < 0) || (card_id >= CARD_COUNT)) { return; }
    g_card = card_id;
    /* Captured now: by the time a fall card is read the sim may have let go
     * of its leader. */
    g_card_leader = g_sim.leader;
    g_card_since_ms = g_now_ms;
    g_mode = MODE_CARD;
    /* The storm's end, a fall and the leader's death are rung in; the last
     * page follows on from the storm's. */
    if ((card_is_storm(card_id) != 0) || (card_is_fall(card_id) != 0) ||
        (card_id == CARD_LEADER_LOST)) {
        audio_play(SFX_BELL, 60, 0);
    }
}

void ui_show_loss(int dead, int heir)
{
    ui_show_card(CARD_LEADER_LOST);
    g_card_leader = dead;
    g_card_heir   = heir;
}

void ui_show_companion(int dead, int heard)
{
    int told = (dead >= 0) ? (int)g_sim.tale[dead] : 0;

    ui_show_card((told == 0) ? CARD_COMPANION_LOST
                 : (told < SIM_TALE_NIGHTS) ? CARD_COMPANION_SOME : CARD_COMPANION_ALL);
    g_card_leader = dead;
    g_card_heard  = heard;
}

/* THE ENDING: the storm's card, then the page that says so. */
static int card_is_ending(int id);

static int card_is_storm(int id)
{
    return (id == CARD_STORM_HELD) || (id == CARD_STORM_OUT) || (id == CARD_STORM_NONE);
}

static int card_is_ending(int id)
{
    return (card_is_storm(id) != 0) || (id == CARD_THE_END);
}

/* PAUSED MEANS PAUSED, and so does any page that covers the world: nobody
 * should drown behind the chronicle. The leader's and colony menus are
 * worked with the world in sight and leave it running; so do an endure or a
 * fall card. The waking card is read before the first tick. */
int ui_sim_frozen(void)
{
    switch (g_mode) {
    case MODE_PAUSE:
    case MODE_WORLDMAP:
    case MODE_CHRON:
    case MODE_ROLES:
    case MODE_TALE:
    case MODE_DOSSIER: return 1;
    case MODE_CARD:
        return ((card_is_waking(g_card) != 0) || (card_is_loss(g_card) != 0) ||
                (card_is_ending(g_card) != 0)) ? 1 : 0;
    default:           return 0;
    }
}

/* An ending's lines come up one at a time. */
#define END_LINE_MS 1300u   /* TUNE */

static int card_lines(int id, char out[CARD_MAX_LINES][64]);

static int ending_shown(void)
{
    return 1 + (int)((g_now_ms - g_card_since_ms) / (uint64_t)END_LINE_MS);
}

/* A before they are all up brings the rest. 1 = that is what it did. */
static int ending_hurry(void)
{
    char lines[CARD_MAX_LINES][64];
    int  n = card_lines(g_card, lines);

    if (ending_shown() >= n) { return 0; }
    g_card_since_ms = g_now_ms - ((uint64_t)n * (uint64_t)END_LINE_MS);
    return 1;
}

int card_input(uint32_t edge, int *quit)
{
    if ((edge & (TW_BTN_A | TW_BTN_START)) == 0u) { return 0; }
    /* The waking card follows a deliberate NEW; the others open unbidden
     * mid-play, where a button may already be in flight. */
    if ((card_is_waking(g_card) == 0) &&
        ((g_now_ms - g_card_since_ms) < (uint64_t)CARD_MIN_MS)) {
        return 0;
    }
    if ((card_is_ending(g_card) != 0) && (ending_hurry() != 0)) { return 1; }
    if (card_is_fall(g_card) != 0) {
        *quit = RUN_TO_TITLE;
    } else if (card_is_storm(g_card) != 0) {
        g_sim.card_owed &= (uint8_t)~CARD_OWED_STORM;
        ui_show_card(CARD_THE_END);
        return 1;
    } else {
        /* Read: only now is it no longer owed. */
        if (g_card == CARD_ENDURE) { g_sim.card_owed &= (uint8_t)~CARD_OWED_SPRING; }
        g_mode = MODE_MAP;
    }
    g_card = -1;
    return 1;
}


static void card_line(int id, int i, char *out, size_t cap)
{
    char leader[16];
    char heir[16];

    text_pawn_name(g_card_leader, leader, sizeof leader);
    text_pawn_name(g_card_heir, heir, sizeof heir);
    (void)text_fill(out, cap, TXT_CARD[id].line[i], (id == CARD_LEADER_LOST) ? heir : NULL, NULL,
                    (g_card_leader >= 0) ? leader : NULL, text_alive_count());
}

/* The chronicle's summary under an endure or fall card: the day, how many
 * were found, the camp, and who was lost. */
static void summary_counts(char *out, size_t cap)
{
    int         missing = 0;
    int         i;
    const char *camp  = "NO CAMP.";

    for (i = 0; i < g_sim.pawn_n; ++i) {
        if (g_sim.pawn[i].joined == 0u) { missing++; }
    }
    if (g_sim.camp.state == (uint8_t)CAMP_DONE)      { camp = "CAMP BUILT."; }
    if (g_sim.camp.state == (uint8_t)CAMP_BLUEPRINT) { camp = "CAMP BEGUN."; }
    if (missing == 0) {
        (void)snprintf(out, cap, "DAY %u. EVERYONE FOUND. %s", day_of(g_sim.tick), camp);
    } else {
        (void)snprintf(out, cap, "DAY %u. %d NEVER FOUND. %s", day_of(g_sim.tick), missing, camp);
    }
}

static int dead_after(int p)
{
    for (++p; p < g_sim.pawn_n; ++p) {
        if (g_sim.pawn[p].alive == 0u) { return 1; }
    }
    return 0;
}

static void summary_lost(char *out, size_t cap)
{
    size_t len  = 0u;
    int    lost = 0;
    int    more = 0;
    int    i;

    (void)snprintf(out, cap, "LOST: ");
    len = strlen(out);
    for (i = 0; i < g_sim.pawn_n; ++i) {
        char   name[16];
        size_t n;

        if (g_sim.pawn[i].alive != 0u) { continue; }
        text_pawn_name(i, name, sizeof name);
        n = strlen(name) + ((lost > 0) ? 2u : 0u);
        /* Room kept for " AND 9 MORE." at the end, unless this is the last. */
        if ((more > 0) ||
            ((len + n + ((dead_after(i) != 0) ? 12u : 1u)) > (size_t)CARD_LINE_CHARS)) {
            more++;
            continue;
        }
        (void)snprintf(out + len, cap - len, "%s%s", (lost > 0) ? ", " : "", name);
        len = strlen(out);
        lost++;
    }
    if ((lost == 0) && (more == 0)) {
        (void)snprintf(out, cap, "NO ONE WAS LOST.");
    } else if (more > 0) {
        (void)snprintf(out + len, cap - len, " AND %d MORE.", more);
    } else {
        (void)snprintf(out + len, cap - len, ".");
    }
}

/* What the storm's sea took, under its card. */
static void storm_took(char *out, size_t cap)
{
    static const char *const WORD[3] = { "WOOD", "FOOD", "REED" };
    unsigned took[3];
    size_t   len = 0u;
    int      k;

    took[0] = (unsigned)g_sim.storm_took[ITEM_WOOD];
    took[1] = (unsigned)g_sim.storm_took[ITEM_COCKLES] + (unsigned)g_sim.storm_took[ITEM_SAMPHIRE];
    took[2] = (unsigned)g_sim.storm_took[ITEM_REED];
    for (k = 0; k < 3; ++k) {
        if ((took[k] == 0u) || (len >= cap)) { continue; }
        len += (size_t)snprintf(out + len, cap - len, "%s%u %s",
                                (len == 0u) ? "THE SEA TOOK " : ", ", took[k], WORD[k]);
    }
    if (len == 0u)      { (void)snprintf(out, cap, "THE SEA TOOK NOTHING."); }
    else if (len < cap) { (void)snprintf(out + len, cap - len, "."); }
}

/* Is the water nearest the camp salt? The morning after is when it has to be
 * known: the next seep can be a long walk. */
static int near_seep_salt(void)
{
    int best = -1;
    int d_at = 0;
    int i;

    if (g_sim.camp.centre < 0) { return 0; }
    for (i = 0; i < (int)g_world.seep_n; ++i) {
        int dc = (g_world.seep[i] % WORLD_W) - ((int)g_sim.camp.centre % WORLD_W);
        int dr = (g_world.seep[i] / WORLD_W) - ((int)g_sim.camp.centre / WORLD_W);
        int d  = ((dc < 0) ? -dc : dc) + ((dr < 0) ? -dr : dr);

        if ((best < 0) || (d < d_at)) { best = i; d_at = d; }
    }
    return ((best >= 0) && (g_world.seep_spoil[best] != 0u)) ? 1 : 0;
}

/* How the leader died, as the first line of the card that says so. */
static void loss_line(char *out, size_t cap)
{
    static const char *const OF[NEED_COUNT] = { TXT_CHRON_DIED_HUNGER, TXT_CHRON_DIED_COLD,
                                                TXT_CHRON_DIED_EXHAUSTION, TXT_CHRON_DIED_THIRST };
    char name[16];
    int  need = sim_pawn_death_need(&g_sim, g_card_leader);

    text_pawn_name(g_card_leader, name, sizeof name);
    if ((need >= 0) && (need < NEED_COUNT)) {
        (void)text_fill(out, cap, OF[need], name, NULL, NULL, 0);
    } else {
        (void)snprintf(out, cap, "%s DROWNED.", name);
    }
}

/* What would have kept them alive, whoever the card is about. 0 = nothing
 * to say. */
static int missed_line(int need, char *out, size_t cap)
{
    int from = (g_card_leader >= 0) ? (int)g_sim.pawn[g_card_leader].tile : -1;
    int best = -1;
    int k;

    if (need == NEED_HUNGER) { (void)snprintf(out, cap, "COCKLES LIE WHERE THE TIDE GOES OUT."); return 1; }
    if (need == NEED_WARMTH) { (void)snprintf(out, cap, "A FIRE KEEPS THE COLD OFF."); return 1; }
    if ((need != NEED_THIRST) || (from < 0)) { return 0; }
    for (k = 0; k < (int)g_world.seep_n; ++k) {
        int t  = (int)g_world.seep[k];
        int dc = (t % WORLD_W) - (from % WORLD_W);
        int dr = (t / WORLD_W) - (from / WORLD_W);
        int d  = ((dc < 0) ? -dc : dc) + ((dr < 0) ? -dr : dr);

        if (sim_seep_drinkable(&g_world, k) && conn_reachable(from, t) &&
            ((best < 0) || (d < best))) { best = d; }
    }
    if (best < 2) { return 0; }
    (void)snprintf(out, cap, "FRESH WATER WAS %d STEPS AWAY.", best);
    return 1;
}

/* What the nights at the fire came to: somebody alive who has told all of
 * theirs, or the one with most of it told and more to come. 0 = neither. */
static int told_line(char *out, size_t cap)
{
    char name[16];
    int  best = -1;
    int  p;

    for (p = 0; p < g_sim.pawn_n; ++p) {
        if ((p == g_sim.leader) || (g_sim.pawn[p].alive == 0u) || (g_sim.pawn[p].joined == 0u) ||
            (g_sim.tale[p] == 0u)) {
            continue;
        }
        if ((best < 0) || (g_sim.tale[p] > g_sim.tale[best])) { best = p; }
    }
    if (best < 0) { return 0; }
    text_pawn_name(best, name, sizeof name);
    (void)text_fill(out, cap, (g_sim.tale[best] >= (uint8_t)SIM_TALE_NIGHTS)
                                  ? TXT_NIGHT_STORM_TOLD : TXT_NIGHT_STORM_MORE,
                    name, NULL, NULL, 0);
    return 1;
}

/* A card's lines: its text, then the summary for the endure and fall cards.
 * Returns how many. */
static int card_lines(int id, char out[CARD_MAX_LINES][64])
{
    int n = 0;
    int i;

    for (i = 0; (i < TXT_CARD[id].n) && (n < CARD_MAX_LINES); ++i) {
        card_line(id, i, out[n++], 64u);
    }
    if ((card_is_storm(id) != 0) && (n < CARD_MAX_LINES)) {
        if (text_alive_count() == 1) {
            (void)snprintf(out[n - 1], 64u, "ONLY YOU ARE STILL HERE.");
        }
        /* What the windbreak did, or what the want of one did. */
        if ((g_sim.camp.state == (uint8_t)CAMP_DONE) && (id != CARD_STORM_NONE)) {
            int up = (g_sim.camp.screen == (uint8_t)SCREEN_UP);

            if (up || (id == CARD_STORM_OUT)) {
                (void)snprintf(out[n++], 64u, up ? "THE WINDBREAK HELD."
                                                 : "THE FIRE HAD NO WINDBREAK.");
            }
        }
        storm_took(out[n++], 64u);
        if ((n < CARD_MAX_LINES) && (near_seep_salt() != 0)) {
            (void)snprintf(out[n++], 64u, "YOUR NEAREST WATER HAS GONE SALT.");
        }
    }
    if (id == CARD_THE_END) {
        /* The reckoning, between what it was and what comes after. */
        while ((n > 1) && (n <= 3)) {
            (void)memcpy(out[n + 1], out[n - 1], 64u);
            n--;
        }
        summary_counts(out[1], 64u);
        summary_lost(out[2], 64u);
        return TXT_CARD[id].n + 2;
    }
    if (card_is_storm(id) != 0) {
        if ((n < CARD_MAX_LINES) && (told_line(out[n], 64u) != 0)) { n++; }
        return n;
    }
    if (card_is_loss(id) != 0) {   /* no reckoning yet: the run goes on */
        if ((id != CARD_LEADER_LOST) && (g_card_heard == 0)) {
            char name[16];

            text_pawn_name(g_card_leader, name, sizeof name);
            (void)text_fill(out[0], 64u, TXT_NIGHT_GONE, name, NULL, NULL, 0);
        } else {
            loss_line(out[0], 64u);
        }
        if (id != CARD_LEADER_LOST) {
            /* What would have saved them stands under how they died. */
            if ((g_card_heard != 0) &&
                (missed_line(sim_pawn_death_need(&g_sim, g_card_leader), out[n], 64u) != 0)) {
                char tail[64];
                int  k = n;

                (void)memcpy(tail, out[n], sizeof tail);
                for (; k > 1; --k) { (void)memcpy(out[k], out[k - 1], 64u); }
                (void)memcpy(out[1], tail, sizeof tail);
                n++;
            }
            return n;
        }
        if (text_alive_count() == 1) { (void)snprintf(out[n - 1], 64u, "THERE IS NO ONE ELSE."); }
        return n;
    }
    if ((id == CARD_FALL_NEED) && (n < CARD_MAX_LINES) && (missed_line(alerts_last_death(), out[n], 64u) != 0)) { n++; }
    if (card_is_waking(id) == 0) {
        /* The summary outranks the card's closing lines when space is short. */
        if (n > (CARD_MAX_LINES - 2)) { n = CARD_MAX_LINES - 2; }
        summary_counts(out[n++], 64u);
        summary_lost(out[n++], 64u);
    }
    return n;
}

static void draw_waking(fb_t *fb, int id)
{
    const txt_list_t *card = &TXT_CARD[id];
    int               y = ((fb->h - (card->n * CARD_LINE_H)) / 2) - 24;
    char              line[64];
    int               i;

    fill_rect(fb, 0, 0, fb->w, fb->h, UI_SCREEN);
    for (i = 0; i < card->n; ++i) {
        card_line(id, i, line, sizeof line);
        draw_centred(fb, y + (i * CARD_LINE_H), line, UI_TITLE, UI_SCREEN, 2);
    }
    draw_centred(fb, fb->h - 80, "A", UI_SEL, UI_SCREEN, 2);
    (void)snprintf(line, sizeof line, "SEED %u", (unsigned)g_card_seed);
    draw_centred(fb, fb->h - UI_SAFE - 30, line, UI_DIM, UI_SCREEN, 2);
}

/* Endure and fall: a panel over the living map, since the tide keeps going. */
static void draw_card_panel(fb_t *fb, int id)
{
    uint32_t rim = (card_is_fall(id) != 0) ? UI_CARD_RIM_FALL : UI_CARD_RIM;
    char     lines[CARD_MAX_LINES][64];
    int      n   = card_lines(id, lines);
    int      w   = 0;
    int      h;
    int      x;
    int      y;
    int      i;

    for (i = 0; i < n; ++i) {
        if (text_w(lines[i], 2) > w) { w = text_w(lines[i], 2); }
    }
    w += 64;
    h  = (n * CARD_LINE_H) + 72;
    x  = (fb->w - w) / 2;
    y  = (fb->h - BAR_H - h) / 2;
    /* The screens' panel, its rim widened in the card's colour. */
    menu_panel(fb, x, y, w, h);
    fill_rect(fb, x + 1, y + 1, w - 2, 2, rim);
    fill_rect(fb, x + 1, (y + h) - 3, w - 2, 2, rim);
    fill_rect(fb, x + 1, y + 1, 2, h - 2, rim);
    fill_rect(fb, (x + w) - 3, y + 1, 2, h - 2, rim);
    for (i = 0; i < n; ++i) {
        /* The summary is the chronicle speaking, not the card: dimmer. */
        uint32_t ink = ((card_is_loss(id) == 0) && (i >= (n - 2))) ? UI_DIM : UI_TITLE;

        draw_centred(fb, y + 24 + (i * CARD_LINE_H), lines[i], ink, UI_PANEL, 2);
    }
    draw_centred(fb, (y + h) - 28,
                 keys_text((card_is_fall(id) != 0) ? "A  TO THE TITLE" : "A  CONTINUE"),
                 UI_HEAD, UI_PANEL, 2);
}

/* THE MORNING AFTER: everyone still alive on the shore, by name, then what
 * the night came to. The last page keeps the picture and says it is the end. */
#define DAWN_SHORE_Y 192         /* sand above, the water below */
#define DAWN_FOOT    160         /* the feet of whoever stands there */
#define DAWN_TEXT_Y  300
#define DAWN_MOST    6           /* people the front row has room to name */
#define DAWN_ROW     12          /* and how many stand in each row behind */

/* Everyone past the front row, smaller, behind it, either side of the fire:
 * the card counts them, so they are there to be counted. */
static void draw_dawn_crowd(fb_t *fb, const int *who, int n)
{
    int row;

    for (row = ((n - 1) / DAWN_ROW); row >= 0; --row) {
        int in = n - (row * DAWN_ROW);
        int i;

        if (in > DAWN_ROW) { in = DAWN_ROW; }
        for (i = 0; i < in; ++i) {
            /* Outward from the fire, a side each in turn. */
            int off = 58 + ((i / 2) * 44) + ((row & 1) * 18);
            int cx  = (fb->w / 2) + (((i & 1) != 0) ? off : -off);

            draw_standing(fb, who[(row * DAWN_ROW) + i], cx - 24, 40 - (row * 28), 3);
        }
    }
}

static void draw_ending(fb_t *fb, int id)
{
    char lines[CARD_MAX_LINES][64];
    int  n     = card_lines(id, lines);
    int  shown = ending_shown();
    int  who[SIM_MAX_PAWNS];
    int  all = 0;
    int  m;
    int  gap;
    int  i;
    int  x;

    for (x = 0, i = 0; x < fb->w; x += 48, ++i) {
        int y;

        for (y = 0; y < DAWN_SHORE_Y; y += 48) {
            tiles_draw_sprite(fb, x, y, SPR_FAM_SAND_B0 + (((i * 3) + (y / 16)) % 4), 3);
        }
        tiles_draw_sprite(fb, x, DAWN_SHORE_Y, SPR_TITLE_SHORE_A + (i & 1), 3);
        tiles_draw_sprite(fb, x, DAWN_SHORE_Y + 48, SPR_FAM_SEA_B0 + ((i * 5) % 4), 3);
    }
    fill_rect(fb, 0, DAWN_SHORE_Y + 96, fb->w, fb->h - (DAWN_SHORE_Y + 96), UI_SCREEN);
    /* The fire they kept, or what is left of it, behind them. */
    if (g_sim.storm_fire_out != (uint8_t)STORM_FIRE_NONE) {
        int lit = sim_hearth_lit(&g_sim) || (g_sim.fire.fuel > 0u);

        tiles_draw_sprite(fb, (fb->w / 2) - 24, 12,
                          (lit != 0) ? (SPR_CAMP_HEARTH_A + (int)((g_now_ms / 180u) % 3u))
                                     : SPR_CAMP_HEARTH_COLD, 3);
    }

    /* The leader first, then whoever is left. */
    if ((g_sim.leader >= 0) && (g_sim.pawn[g_sim.leader].alive != 0u)) { who[all++] = g_sim.leader; }
    for (i = 0; i < g_sim.pawn_n; ++i) {
        if ((i != g_sim.leader) && (g_sim.pawn[i].alive != 0u) && (g_sim.pawn[i].joined != 0u)) {
            who[all++] = i;
        }
    }
    m = (all < DAWN_MOST) ? all : DAWN_MOST;
    if (all > m) { draw_dawn_crowd(fb, &who[m], all - m); }
    gap = (m > 0) ? ((fb->w - 60) / m) : 0;
    if (gap > 150) { gap = 150; }
    for (i = 0; i < m; ++i) {
        char name[16];
        int  cx = (fb->w / 2) + (((i * 2) - (m - 1)) * gap) / 2;

        text_pawn_name(who[i], name, sizeof name);
        draw_standing(fb, who[i], cx - 32, DAWN_FOOT - 64, 4);
        (void)font_draw_over(fb, cx - (text_w(name, 2) / 2), DAWN_FOOT + 6, name, UI_SCREEN, 2);
    }
    for (i = 0; (i < n) && (i < shown); ++i) {
        int tally = (id == CARD_THE_END) && ((i == 1) || (i == 2));
        int pitch = (n > 6) ? 21 : 24;

        draw_centred(fb, DAWN_TEXT_Y + (i * pitch), lines[i],
                     (tally != 0) ? UI_DIM : UI_TITLE, UI_SCREEN, 2);
    }
    if (shown >= n) {
        draw_centred(fb, fb->h - 26, keys_text((id == CARD_THE_END) ? "A  KEEP PLAYING" : "A  GO ON"),
                     UI_SEL, UI_SCREEN, 2);
    }
}

void draw_card(fb_t *fb, const cursor_t *cur)
{
    if ((g_card < 0) || (g_card >= CARD_COUNT)) {
        draw_world_view(fb, cur);
        return;
    }
    if (card_is_waking(g_card) != 0) {
        draw_waking(fb, g_card);
        return;
    }
    if (card_is_ending(g_card) != 0) {
        draw_ending(fb, g_card);
        return;
    }
    draw_world_view(fb, cur);
    draw_card_panel(fb, g_card);
}

/* --- pause ------------------------------------------------------------------ */

void draw_pause(fb_t *fb)
{
    /* menu.c's own sizing (12 px a character at 2x, "> " marker, 3 px pad),
     * so the box can be centred before it is drawn. */
    size_t chars = strlen(g_pause.title);
    rect_t box;
    int    w = 0;
    int    h = (TXT_HELP_N * 20) + 16 + 24;   /* the help, then the seed */
    int    y;
    int    i;

    for (i = 0; i < g_pause.n; ++i) {
        if ((strlen(g_pause.items[i]) + 2u) > chars) {
            chars = strlen(g_pause.items[i]) + 2u;
        }
    }
    box = menu_draw(fb, &g_pause, (fb->w - (((int)chars * 12) + 6)) / 2,
                    (fb->h / 2) - 100, fb->h - BAR_H);
    y = box.y + box.h + 8;

    for (i = 0; i < TXT_HELP_N; ++i) {
        int lw = text_w(keys_text(TXT_HELP[i]), 2);

        if (lw > w) { w = lw; }
    }
    w += 24;
    menu_panel(fb, (fb->w - w) / 2, y, w, h);
    for (i = 0; i < TXT_HELP_N; ++i) {
        draw_centred(fb, y + 9 + (i * 20), keys_text(TXT_HELP[i]), UI_TEXT, UI_PANEL, 2);
    }
    {
        char seed_line[40];

        /* On the panel, not loose over the world where it was hard to read. */
        (void)snprintf(seed_line, sizeof seed_line, "DAY %u   SEED %u",
                       day_of(g_sim.tick), (unsigned)g_card_seed);
        draw_centred(fb, y + 13 + (TXT_HELP_N * 20), seed_line, UI_HEAD, UI_PANEL, 2);
    }
}

/* THE SELECT MENU LISTS THE LEADER AND WHOEVER HAS BEEN FOUND: a stranger is
 * not on it until someone has rallied them. */
static int pawn_listed(int p)
{
    return (p == g_sim.leader) || (g_sim.pawn[p].joined != 0u);
}

/* Step g_pawn_sel to the next listed pawn in `dir` (+1 or -1). Bounded by the
 * pawn count; stays put when nobody else is listed. */
static void pawn_step(int dir)
{
    int n = g_sim.pawn_n;
    int p = g_pawn_sel;
    int i;

    for (i = 0; i < n; ++i) {
        p = (p + dir + n) % n;
        if (pawn_listed(p) != 0) { g_pawn_sel = p; return; }
    }
}

void roles_open(void)
{
    if ((g_pawn_sel < 0) || (g_pawn_sel >= g_sim.pawn_n) ||
        (pawn_listed(g_pawn_sel) == 0)) {
        g_pawn_sel = (g_sim.leader >= 0) ? g_sim.leader : 0;
    }
}

static void draw_roles(fb_t *fb)
{
    char buf[64];
    char name[16];
    int  listed = 0;
    int  place = 0;
    int  i;

    for (i = 0; i < (fb->w * fb->h); ++i) { fb->pixels[i] = UI_SCREEN; }

    for (i = 0; i < g_sim.pawn_n; ++i) {
        if (pawn_listed(i) == 0) { continue; }
        listed++;
        if (i <= g_pawn_sel) { place = listed; }
    }
    text_pawn_name(g_pawn_sel, name, sizeof name);
    /* The leader is the pawn the player is; say which one it is. */
    (void)snprintf(buf, sizeof buf, "COLONY   %s%s   %d OF %d", name,
                   (g_pawn_sel == g_sim.leader) ? "   LEADER" : "", place, listed);
    (void)font_draw(fb, SCR_X, SCR_Y, buf, UI_HEAD, UI_SCREEN, 2);

    for (i = 0; i < SIM_ROLE_N; ++i) {
        int on = (g_sim.pawn[g_pawn_sel].roles & (uint16_t)(1u << (unsigned)i)) != 0u;

        (void)snprintf(buf, sizeof buf, "%s [%s] %s",
                       (i == g_role_sel) ? ">" : " ",
                       (on != 0) ? "X" : " ", SIM_ROLES[i].name);
        (void)font_draw(fb, SCR_X + 8, ROLE_Y + (i * 22), buf,
                        (i == g_role_sel) ? UI_SEL : UI_TEXT,
                        UI_SCREEN, 2);
        /* How practised at it, in a word; never a number. */
        {
            int step = sim_prac_step(&g_sim, g_pawn_sel, i);

            (void)font_draw(fb, SCR_X + 8 + (20 * 12), ROLE_Y + (i * 22), sim_prac_word(step),
                            (step == 0) ? UI_DIM : UI_HEAD, UI_SCREEN, 2);
        }
    }
    /* What an empty list means, said outright: clearing the last role widens
     * a colonist to any work rather than idling him */
    {
        int none = (g_sim.pawn[g_pawn_sel].roles == 0u);

        (void)font_draw(fb, SCR_X + 8, ROLE_Y + (SIM_ROLE_N * 22) + 6,
                        none ? "NO BOX MARKED: DOES ANY WORK." : "DOES ONLY THE WORK MARKED X.",
                        UI_HEAD, UI_SCREEN, 2);
    }
    draw_action_bar(fb);
}

/* A chronicle entity's name, from its KEY, so the same id in two colonies
 * is two people. */
static void chron_name(ent_ref_t ref, char *buf, size_t cap)
{
    ent_key_t key = chron_key_for(ref);

    if (key.run == 0u) { (void)snprintf(buf, cap, "SOMEONE"); return; }   /* an old record's gap */
    name_for((key.run * 65537u) ^ key.id, buf, cap);
}

/* The find's kind: the flag field, else (an event from before it) the
 * magnitude's ground kind, which only tells clay from rock. */
static int find_kind(const chron_event_t *ev)
{
    int k = (int)(((unsigned)ev->flags & CHRON_F_FIND_MASK) >> CHRON_F_FIND_SHIFT);

    if (k >= (int)CHRON_FIND_COUNT) { return (int)CHRON_FIND_NONE; }
    if (k != (int)CHRON_FIND_NONE)  { return k; }
    if (ev->magnitude == (int16_t)K_VEIN) { return (int)CHRON_FIND_CLAY; }
    if (ev->magnitude == (int16_t)K_WALL) { return (int)CHRON_FIND_ROCK; }
    return (int)CHRON_FIND_NONE;
}

static const char *find_template(const chron_event_t *ev)
{
    switch (find_kind(ev)) {
    case CHRON_FIND_CLAY:     return TXT_CHRON_FIND_CLAY;
    case CHRON_FIND_ROCK:     return TXT_CHRON_FIND_ROCK;
    case CHRON_FIND_REEDS:    return TXT_CHRON_FIND_REEDS;
    case CHRON_FIND_COCKLES:  return TXT_CHRON_FIND_COCKLES;
    case CHRON_FIND_SAMPHIRE: return TXT_CHRON_FIND_SAMPHIRE;
    default:                  return NULL;
    }
}

static const char *wreck_template(const chron_event_t *ev)
{
    switch ((int)ev->magnitude) {
    case SIM_WRECK_NAME_TAG:   return TXT_CHRON_WRECK_NAME_TAG;
    case SIM_WRECK_SHOE:       return TXT_CHRON_WRECK_SHOE;
    case SIM_WRECK_CRATE:      return TXT_CHRON_WRECK_CRATE;
    case SIM_WRECK_BODY:       return TXT_CHRON_WRECK_BODY;
    case SIM_WRECK_TALLY_POST: return TXT_CHRON_WRECK_TALLY;
    default:                   return NULL;
    }
}

/* A chronicle event as a sentence. The slice's events use the writer's
 * templates (TXT_CHRON_*); {NAME} is the actor, {LEADER} the actor or, for
 * a rally, the leader who did it. */
static void event_sentence(const chron_event_t *ev, char *buf, size_t cap)
{
    char        name[16];
    char        other[16];
    const char *tmpl = NULL;
    const char *lead = name;

    chron_name(ev->actor, name, sizeof name);
    switch ((int)ev->type) {
    case EV_WOKE:            tmpl = TXT_CHRON_WOKE; break;
    case EV_RALLIED:
        chron_name(ev->target, other, sizeof other);
        tmpl = TXT_CHRON_RALLIED;
        lead = other;
        break;
    case EV_FIRST_WOOD:      tmpl = TXT_CHRON_FIRST_WOOD; break;
    case EV_FIRST_STONE:     tmpl = TXT_CHRON_FIRST_STONE; break;
    case EV_FIRST_CLAY:      tmpl = TXT_CHRON_FIRST_CLAY; break;
    case EV_FIRST_REED:      tmpl = TXT_CHRON_FIRST_REED; break;
    case EV_CAMP_BEGUN:      tmpl = TXT_CHRON_CAMP_BEGUN; break;
    case EV_CAMP_DONE:       tmpl = TXT_CHRON_CAMP_FINISHED; break;
    case EV_DROWNED:         tmpl = TXT_CHRON_DROWNED; break;
    case EV_DIED_HUNGER:     tmpl = TXT_CHRON_DIED_HUNGER; break;
    case EV_DIED_COLD:       tmpl = TXT_CHRON_DIED_COLD; break;
    case EV_DIED_EXHAUSTION: tmpl = TXT_CHRON_DIED_EXHAUSTION; break;
    case EV_DIED_THIRST:     tmpl = TXT_CHRON_DIED_THIRST; break;
    case EV_LEADER_DIED:     tmpl = TXT_CHRON_LEADER_DIED; break;
    case EV_SUCCEEDED:       tmpl = TXT_CHRON_SUCCEEDED; break;
    case EV_SPRING_SURVIVED: tmpl = TXT_CHRON_SPRING_TIDE; break;
    case EV_SEA_LEARNED:     tmpl = TXT_CHRON_SEA_LEARNED; break;
    case EV_COLONY_STABLE:   tmpl = TXT_CHRON_COLONY_STABLE; break;
    /* The two stages before it. The rhythm's line is the sentence the
     * colony can now say, which the sim puts in the magnitude. */
    case EV_TIDE_RHYTHM:
        tmpl = (ev->magnitude == (int16_t)SIM_RHYTHM_ONE_A_DAY) ? TXT_CHRON_TIDE_ONE_A_DAY
             : (ev->magnitude == (int16_t)SIM_RHYTHM_TWO_UNEQUAL) ? TXT_CHRON_TIDE_TWO_UNEQUAL
                                                                  : TXT_CHRON_TIDE_TWO_EVEN;
        break;
    case EV_HIGH_WATER_MARK: tmpl = TXT_CHRON_HIGH_WATER_MARK; break;
    case EV_TIDE_LATER:      tmpl = TXT_CHRON_TIDE_LATER; break;
    case EV_MARK_BEATEN:     tmpl = TXT_CHRON_MARK_BEATEN; break;
    case EV_POLE_BEGUN:      tmpl = TXT_CHRON_POLE_BEGUN; break;
    case EV_POLE_UP:         tmpl = TXT_CHRON_POLE_UP; break;
    case EV_POLE_LOST:       tmpl = TXT_CHRON_POLE_LOST; break;
    case EV_SHORE_NAMED:     tmpl = TXT_CHRON_SHORE_NAMED; break;
    case EV_FIRE_LIT:        tmpl = TXT_CHRON_FIRE_LIT; break;
    case EV_FIRE_OUT:        tmpl = TXT_CHRON_FIRE_OUT; break;
    case EV_FIRE_DROWNED:    tmpl = TXT_CHRON_FIRE_DROWNED; break;
    case EV_SCREEN_UP:       tmpl = TXT_CHRON_SCREEN_UP; break;
    case EV_STORM_BLOWS:     tmpl = TXT_CHRON_STORM_BLOWS; break;
    case EV_STORM_FIRE_OUT:  tmpl = TXT_CHRON_STORM_FIRE_OUT; break;
    case EV_STORM_PASSED:    tmpl = TXT_CHRON_STORM_PASSED; break;
    case EV_STRANGER_FOUND_ALIVE:
        chron_name(ev->target, other, sizeof other);
        tmpl = TXT_CHRON_STRANGER_FOUND_ALIVE;
        lead = other;
        break;
    case EV_STRANGER_FOUND_DEAD:
        chron_name(ev->target, other, sizeof other);
        tmpl = TXT_CHRON_STRANGER_FOUND_DEAD;
        lead = other;
        break;
    case EV_HEARD_DEATH:
        chron_name(ev->target, other, sizeof other);
        tmpl = TXT_CHRON_HEARD_DEATH;
        lead = other;
        break;
    case EV_TALE:
        chron_name(ev->target, other, sizeof other);
        tmpl = (ev->magnitude == 0) ? TXT_CHRON_TALE_FIRST : TXT_CHRON_TALE_LAST;
        lead = other;
        break;
    case EV_DANGER_ORDER:
        tmpl = (ev->magnitude == (int16_t)SIM_DANGER_FOLLOW) ? TXT_CHRON_DANGER_FOLLOW
             : (ev->magnitude == (int16_t)SIM_DANGER_CAMP)   ? TXT_CHRON_DANGER_CAMP
                                                             : TXT_CHRON_DANGER_HOME;
        break;
    case EV_DISCOVERED:
        tmpl = find_template(ev);
        break;
    case EV_ARRIVED:
        tmpl = (((unsigned)ev->magnitude & SIM_ARRIVE_KIND_MASK) == (unsigned)SIM_ARRIVE_WRECK_SURVIVOR)
             ? TXT_CHRON_ARRIVED_WRECK : TXT_CHRON_ARRIVED_DROP;
        break;
    case EV_WRECKAGE:
        tmpl = wreck_template(ev);
        break;
    default:                 break;
    }
    /* What was said at the fire is written as it was said. */
    if ((ev->type == (uint8_t)EV_FIRE_REMARK) && (ev->magnitude >= 0) &&
        (ev->magnitude < (int16_t)TXT_FIRE_N)) {
        tmpl = TXT_FIRE[ev->magnitude].text;
    }
    if (tmpl != NULL) {
        (void)text_fill(buf, cap, tmpl, name, NULL, lead, (int)ev->magnitude);
        return;
    }
    switch ((int)ev->type) {
    case EV_FIRST_JOB:
        (void)snprintf(buf, cap, "%s TOOK UP WORK.", name);
        break;
    case EV_SEAM_EXHAUSTED:
        (void)snprintf(buf, cap, "%s TOOK THE LAST OF THE STONE.", name);
        break;
    case EV_DESIGNATION_DONE:
        (void)snprintf(buf, cap, "%s FINISHED THE DIG.", name);
        break;
    case EV_ABANDONED:
        (void)snprintf(buf, cap, "%s GAVE UP ON THE ROCK.", name);
        break;
    case EV_PERSEVERED:
        (void)snprintf(buf, cap, "%s GOT THROUGH AT LAST.", name);
        break;
    case EV_YIELDED:
        chron_name(ev->target, other, sizeof other);
        (void)snprintf(buf, cap, "%s LEFT THE STONE TO %s.", name, other);
        break;
    case EV_MILESTONE:
        (void)snprintf(buf, cap, "%s DREW %d STONE FROM %d DIGS.", name,
                       (int)ev->magnitude, (int)SIM_MILESTONE_EVERY);
        break;
    case EV_LONG_HAUL:
        (void)snprintf(buf, cap, "%s WALKED %d STEPS TO WORK.", name, (int)ev->magnitude);
        break;
    case EV_EXCEPTIONAL_DIG:
        (void)snprintf(buf, cap, "%s FOUND GOOD STONE.", name);
        break;
    default:
        /* event_told keeps every such event off the screen; empty, not a lie. */
        if (cap > 0u) { buf[0] = '\0'; }
        break;
    }
}

/* Only the first find of each kind in a run is drawn; later ones stay in the
 * record. One entry per (run, kind), filled by the scan below. */
#define FIRST_MAX 64   /* TUNE: runs held x 5 kinds; past it, the oldest entries are reused */

typedef struct {
    uint16_t run;
    uint8_t  kind;
    uint16_t place;
    uint32_t tick;
} first_find_t;

static first_find_t g_first[FIRST_MAX];
static int          g_first_n;
static int          g_first_next;   /* the slot reused next once the table is full */

static uint16_t find_run(const chron_event_t *ev)
{
    return chron_key_for(ev->actor).run;
}

/* Note a find in scan order; true if it is the first of its kind this run. */
static int first_note(const chron_event_t *ev)
{
    int      kind = find_kind(ev);
    uint16_t run = find_run(ev);
    int      i;

    if (kind == (int)CHRON_FIND_NONE) { return 0; }
    for (i = 0; i < g_first_n; ++i) {
        if ((g_first[i].run == run) && (g_first[i].kind == (uint8_t)kind)) { return 0; }
    }
    /* Full: the oldest run's entry goes, so the run being played always has
     * its firsts. Runs are not interleaved in the file, so an evicted run's
     * finds are never met again in the same scan. */
    if (g_first_n < FIRST_MAX) {
        i = g_first_n++;
    } else {
        i = g_first_next;
        g_first_next = (g_first_next + 1) % FIRST_MAX;
    }
    g_first[i].run   = run;
    g_first[i].kind  = (uint8_t)kind;
    g_first[i].place = ev->place;
    g_first[i].tick  = ev->tick;
    return 1;
}

static int first_is(const chron_event_t *ev)
{
    int      kind = find_kind(ev);
    uint16_t run = find_run(ev);
    int      i;

    for (i = 0; i < g_first_n; ++i) {
        if ((g_first[i].run == run) && (g_first[i].kind == (uint8_t)kind) &&
            (g_first[i].tick == ev->tick) && (g_first[i].place == ev->place)) { return 1; }
    }
    return 0;
}

/* Everything but the first-find rule: does this event have words at all?
 * Hearing a death has none of its own (the death's line stands at the same
 * tick); an event whose magnitude names no known line is not drawn rather
 * than drawn as a guess. */
static int event_has_line(const chron_event_t *ev)
{
    if ((ev->type == (uint8_t)EV_NONE) || (ev->type >= (uint8_t)EV_COUNT)) { return 0; }
    switch ((int)ev->type) {
    case EV_HEARD_DEATH:
    /* The ledger's own bookkeeping, and nobody's memory: who gave way at a
     * seam, stone counted by tens, a long walk to work, a job put down and
     * finished later. LEADER_DIED stands
     * between the death's own line and the one that says who leads. */
    case EV_YIELDED:
    case EV_MILESTONE:
    case EV_LONG_HAUL:
    case EV_LEADER_DIED:
    case EV_PERSEVERED:
    case EV_ABANDONED:
        return 0;
    case EV_TALE:   /* the beginning and the end; the middle is between them */
        return (ev->magnitude == 0) || (ev->magnitude == (int16_t)(SIM_TALE_NIGHTS - 1));
    case EV_FIRE_REMARK:
        return (ev->magnitude >= 0) && (ev->magnitude < (int16_t)TXT_FIRE_N);
    case EV_ARRIVED: {
        unsigned k = (unsigned)ev->magnitude & SIM_ARRIVE_KIND_MASK;

        return (k == (unsigned)SIM_ARRIVE_FRESH_DROP) || (k == (unsigned)SIM_ARRIVE_WRECK_SURVIVOR);
    }
    case EV_WRECKAGE:
        return wreck_template(ev) != NULL;
    case EV_DISCOVERED:
        return find_template(ev) != NULL;
    default:
        return 1;
    }
}

/* Somebody of this colony nobody has met: the page doesn't know them yet. */
static int nobody_knows(const chron_event_t *ev)
{
    ent_key_t key = chron_key_for(ev->actor);
    int       p;

    if (key.run != chron_run_ordinal()) { return 0; }
    for (p = 0; p < g_sim.pawn_n; ++p) {
        if (g_sim.pawn[p].id.v == key.id) {
            return (g_sim.pawn[p].joined == 0u) && !sim_body_found(&g_sim, p);
        }
    }
    return 0;
}

int chron_event_told(const chron_event_t *ev)
{
    if (!event_has_line(ev)) { return 0; }
    if (ev->type == (uint8_t)EV_DISCOVERED) { return first_is(ev); }
    return 1;
}

void chron_event_line(const chron_event_t *ev, char *buf, size_t cap)
{
    event_sentence(ev, buf, cap);
}

static int same_line(const chron_event_t *a, const chron_event_t *b)
{
    char la[64];
    char lb[64];

    if ((a->type != b->type) || (day_of(a->tick) != day_of(b->tick))) { return 0; }
    event_sentence(a, la, sizeof la);
    event_sentence(b, lb, sizeof lb);
    return strcmp(la, lb) == 0;
}

/* ONE pass over the whole chronicle: notes each run's first finds and keeps
 * the last CHRON_KEEP told events in a rolling window (oldest first in
 * g_chron_view). The window is told events only, so a run of untold finds
 * cannot empty the screen. `window` 0 is the first-find scan alone. */
static void chron_scan(const char *path, int window)
{
    static chron_event_t ring[CHRON_KEEP];
    chron_cursor_t cur;
    chron_filter_t filter;
    chron_event_t  ev;
    int            head = 0;
    int            n = 0;
    int            i;

    g_first_n = 0;
    g_first_next = 0;
    g_chron_view_n = 0;
    (void)memset(&filter, 0, sizeof filter);
    if (!chron_cursor_open(&cur, path, &filter)) { return; }
    while (chron_cursor_next(&cur, &ev)) {
        int told = (ev.type == (uint8_t)EV_DISCOVERED) ? (first_note(&ev) && event_has_line(&ev))
                                                       : event_has_line(&ev);

        if ((window == 0) || (told == 0) || (nobody_knows(&ev) != 0)) { continue; }
        /* The same thing again on the same day is one line. */
        if ((n > 0) && (same_line(&ring[(head + CHRON_KEEP - 1) % CHRON_KEEP], &ev) != 0)) {
            continue;
        }
        ring[head] = ev;
        head = (head + 1) % CHRON_KEEP;
        if (n < CHRON_KEEP) { n++; }
    }
    chron_cursor_close(&cur);
    for (i = 0; i < n; ++i) {
        g_chron_view[i] = ring[(head + CHRON_KEEP - n + i) % CHRON_KEEP];
    }
    g_chron_view_n = n;
    g_chron_top    = (n > CHRON_VIEW_ROWS) ? (n - CHRON_VIEW_ROWS) : 0;
}

void chron_view_refresh_path(const char *path)
{
    chron_scan(path, 1);
}

void chron_view_refresh(void)
{
    chron_view_refresh_path(CHRON_PATH);
}

int chron_view_count(void)
{
    return g_chron_view_n;
}

int chron_view_top(void)
{
    return g_chron_top;
}

const chron_event_t *chron_view_row(int i)
{
    return ((i >= 0) && (i < g_chron_view_n)) ? &g_chron_view[i] : NULL;
}

static void draw_chronicle(fb_t *fb)
{
    unsigned shown_day = 0u;
    int      n = g_chron_view_n;
    int      i;
    int y = SCR_Y + 34;

    for (i = 0; i < (fb->w * fb->h); ++i) { fb->pixels[i] = UI_SCREEN; }
    (void)font_draw(fb, SCR_X, SCR_Y, "THE CHRONICLE", UI_HEAD, UI_SCREEN, 2);

    if (n == 0) {
        (void)font_draw(fb, SCR_X, y, "NOTHING HAS HAPPENED YET",
                        UI_DIM, UI_SCREEN, 2);
        return;
    }
    /* Most recent last, which is how a history reads. The day stands once, at
     * its first line on the page. */
    for (i = g_chron_top; (i < n) && (i < (g_chron_top + CHRON_VIEW_ROWS)); ++i) {
        const chron_event_t *ev  = &g_chron_view[i];
        unsigned             day = day_of(ev->tick);
        char                 line[64];

        event_sentence(ev, line, sizeof line);
        if (day != shown_day) {
            char out[16];

            (void)snprintf(out, sizeof out, "DAY %u", day);
            (void)font_draw(fb, SCR_X, y, out, UI_DIM, UI_SCREEN, 2);
            shown_day = day;
        }
        (void)font_draw(fb, SCR_X + CHRON_DAY_W, y, line, UI_TEXT, UI_SCREEN, 2);
        y += CHRON_ROW_H;
    }
}

/* What stays with a person: who came, who died and who leads before what was
 * made, and what was made before the rest. 0 is not remembered. */
static int memory_weight(const chron_event_t *ev)
{
    switch ((int)ev->type) {
    case EV_WOKE:
    case EV_RALLIED:
    case EV_HEARD_DEATH:
    case EV_STRANGER_FOUND_ALIVE:
    case EV_STRANGER_FOUND_DEAD:
    case EV_ARRIVED:
    case EV_SUCCEEDED:
    case EV_DROWNED:
    case EV_DIED_HUNGER:
    case EV_DIED_COLD:
    case EV_DIED_EXHAUSTION:
    case EV_DIED_THIRST:
        return 3;
    case EV_TALE:
        return (chron_event_told(ev) != 0) ? 3 : 0;
    case EV_CAMP_BEGUN:
    case EV_POLE_BEGUN:
    case EV_DISCOVERED:
    case EV_DANGER_ORDER:
    case EV_FIRE_LIT:
    case EV_FIRE_OUT:
        return (chron_event_told(ev) != 0) ? 1 : 0;
    default:
        return (chron_event_told(ev) != 0) ? 2 : 0;
    }
}

/* The MEM_ROWS weightiest events with this person in them, the later of two
 * alike, in the order they happened.
 *
 * NOT `dossier_t.memory`: the sim reads that one to choose where an idle
 * colonist walks, so it cannot be sorted out for a reader without moving
 * everybody on every island. */
void memory_gather(const char *path, int ref)
{
    chron_cursor_t cur;
    chron_filter_t filter;
    chron_event_t  ev;

    g_mem_n   = 0;
    g_mem_ref = ref;
    (void)memset(&filter, 0, sizeof filter);
    filter.has_ref = 1;
    filter.ref.v   = (uint16_t)ref;
    if (!chron_cursor_open(&cur, path, &filter)) { return; }
    while (chron_cursor_next(&cur, &ev)) {
        int w   = memory_weight(&ev);
        int out = g_mem_n;   /* the row it takes: a free one, or the least */
        int i;

        if (w == 0) { continue; }
        if (g_mem_n == MEM_ROWS) {
            out = 0;
            for (i = 1; i < MEM_ROWS; ++i) {
                if (memory_weight(&g_mem[i]) < memory_weight(&g_mem[out])) { out = i; }
            }
            if (memory_weight(&g_mem[out]) > w) { continue; }
            g_mem_n--;
        }
        for (i = out; i < g_mem_n; ++i) { g_mem[i] = g_mem[i + 1]; }
        g_mem[g_mem_n++] = ev;   /* the record is in order, so this is too */
    }
    chron_cursor_close(&cur);
}

int memory_count(void)
{
    return g_mem_n;
}

const chron_event_t *memory_row(int i)
{
    return ((i >= 0) && (i < g_mem_n)) ? &g_mem[i] : NULL;
}

static void dossier_refresh(void)
{
    chron_scan(CHRON_PATH, 0);   /* the first finds, for what is told */
    g_mem_ref = -1;
}

static int pawn_ref(int pawn)
{
    ent_key_t key = ent_key_make(chron_run_ordinal(), g_sim.pawn[pawn].id);

    return (int)chron_ref_for(key).v;
}

static void draw_dossier(fb_t *fb)
{
    char name[16];
    char line[80];
    int  ref = pawn_ref(g_pawn_sel);
    int  i;
    int  y = SCR_Y + 80;

    for (i = 0; i < (fb->w * fb->h); ++i) { fb->pixels[i] = UI_SCREEN; }

    if (ref != g_mem_ref) { memory_gather(CHRON_PATH, ref); }
    name_for((chron_run_ordinal() * 65537u) ^ g_sim.pawn[g_pawn_sel].id.v,
             name, sizeof name);

    (void)snprintf(line, sizeof line, "%s%s", name,
                   (g_pawn_sel == g_sim.leader) ? "   LEADER" : "");
    (void)font_draw(fb, SCR_X, SCR_Y, line, UI_SEL, UI_SCREEN, 2);

    {
        int listed = 0;
        int place  = 0;

        for (i = 0; i < g_sim.pawn_n; ++i) {
            if (pawn_listed(i) == 0) { continue; }
            listed++;
            if (i <= g_pawn_sel) { place = listed; }
        }
        (void)snprintf(line, sizeof line, "%d OF %d", place, listed);
    }
    (void)font_draw(fb, SCR_X, SCR_Y + 30, line, UI_DIM, UI_SCREEN, 2);
    /* How they are: all four needs, or that they are gone. Thirst sat
     * beside the others everywhere but here (a playtester asked for the
     * water number "with the others"), and it is the need that kills
     * fastest. */
    if (g_sim.pawn[g_pawn_sel].alive == 0u) {
        (void)font_draw(fb, SCR_X, SCR_Y + 50, "DEAD", UI_TEXT, UI_SCREEN, 2);
    } else {
        static const struct { const char *word; int need; } HOW[4] = {
            { "FED", NEED_HUNGER }, { "WATER", NEED_THIRST },
            { "WARM", NEED_WARMTH }, { "RESTED", NEED_REST },
        };
        int x = SCR_X;

        for (i = 0; i < 4; ++i) {
            int pct = sim_need_pct(&g_sim, g_pawn_sel, HOW[i].need);

            (void)snprintf(line, sizeof line, "%s %d%%", HOW[i].word, pct);
            (void)font_draw(fb, x, SCR_Y + 50, line,
                            (g_sim.pawn[g_pawn_sel].need[HOW[i].need] < (uint16_t)SIM_NEED_LOW)
                                ? UI_ALARM : UI_TEXT, UI_SCREEN, 2);
            x += ((int)strlen(line) + 2) * 12;
        }
    }

    (void)font_draw(fb, SCR_X, y, "REMEMBERS", UI_HEAD, UI_SCREEN, 2);
    y += 24;
    for (i = 0; i < g_mem_n; ++i) {
        char sentence[64];

        event_sentence(&g_mem[i], sentence, sizeof sentence);
        (void)snprintf(line, sizeof line, "DAY %-3u ", day_of(g_mem[i].tick));
        (void)font_draw(fb, SCR_X, y, line, UI_DIM, UI_SCREEN, 2);
        (void)font_draw(fb, SCR_X + ((int)strlen(line) * 12), y, sentence, UI_TEXT, UI_SCREEN, 2);
        y += 20;
    }
    if (g_mem_n == 0) {
        (void)font_draw(fb, SCR_X, y, "NOTHING YET", UI_DIM, UI_SCREEN, 2);
    }
    draw_action_bar(fb);
}

/* SELECT: the people, how they are first and what they work at behind it. */
void dossier_open(void)
{
    roles_open();
    dossier_refresh();
    g_mode = MODE_DOSSIER;
}

static void roles_input(uint32_t edge)
{
    if ((edge & TW_BTN_UP) != 0u) {
        g_role_sel = (g_role_sel > 0) ? (g_role_sel - 1) : (SIM_ROLE_N - 1);
    }
    if ((edge & TW_BTN_DOWN) != 0u) {
        g_role_sel = (g_role_sel + 1) % SIM_ROLE_N;
    }
    if (((edge & TW_BTN_R1) != 0u) && (g_sim.pawn_n > 0)) { pawn_step(1); }
    if (((edge & TW_BTN_L1) != 0u) && (g_sim.pawn_n > 0)) { pawn_step(-1); }
    if ((edge & TW_BTN_A) != 0u) {
        g_sim.pawn[g_pawn_sel].roles ^= (uint16_t)(1u << (unsigned)g_role_sel);
    }
}

int roles_mode_input(uint32_t edge)
{
    if (((edge & TW_BTN_B) != 0u) || ((edge & TW_BTN_SELECT) != 0u)) {
        g_mode = MODE_MAP;
        return 1;
    }
    if ((edge & TW_BTN_Y) != 0u) { dossier_open(); return 1; }
    roles_input(edge);
    return 1;
}

int chron_input(uint32_t edge)
{
    int last = (g_chron_view_n > CHRON_VIEW_ROWS) ? (g_chron_view_n - CHRON_VIEW_ROWS) : 0;

    /* up and down a line, left and right a page */
    if ((edge & TW_BTN_UP) != 0u)    { g_chron_top--; }
    if ((edge & TW_BTN_DOWN) != 0u)  { g_chron_top++; }
    if ((edge & TW_BTN_LEFT) != 0u)  { g_chron_top -= CHRON_VIEW_ROWS - 1; }
    if ((edge & TW_BTN_RIGHT) != 0u) { g_chron_top += CHRON_VIEW_ROWS - 1; }
    if (g_chron_top > last) { g_chron_top = last; }
    if (g_chron_top < 0)    { g_chron_top = 0; }
    if ((edge & (TW_BTN_B | TW_BTN_Y)) != 0u) { g_mode = MODE_MAP; }
    return 1;
}

int dossier_input(uint32_t edge)
{
    if ((edge & (TW_BTN_B | TW_BTN_SELECT)) != 0u) { g_mode = MODE_MAP; return 1; }
    if ((edge & TW_BTN_Y) != 0u) { g_mode = MODE_ROLES; return 1; }
    if (((edge & TW_BTN_R1) != 0u) && (g_sim.pawn_n > 0)) { pawn_step(1); }
    if (((edge & TW_BTN_L1) != 0u) && (g_sim.pawn_n > 0)) { pawn_step(-1); }
    return 1;
}

/* MUSIC OFF is kept, in a line of text beside the save. Losing it is no loss:
 * no file, or one that can't be written, is the music on. */
void settings_load(void)
{
    char  line[32];
    FILE *f = fopen(SETTINGS_PATH, "r");

    if (f == NULL) { return; }
    while (fgets(line, (int)sizeof line, f) != NULL) {
        if (strncmp(line, "music=off", 9) == 0) { music_set_volume(0); }
    }
    (void)fclose(f);
}

static void settings_save(void)
{
    FILE *f = fopen(SETTINGS_PATH, "w");

    if (f == NULL) { return; }
    (void)fputs((music_volume() > 0) ? "music=on\n" : "music=off\n", f);
    (void)fclose(f);
}

static const char *music_item(void)
{
    return (music_volume() > 0) ? "MUSIC ON" : "MUSIC OFF";
}

/* THE CHART'S WAY IN DURING PLAY. It hangs off the pause menu rather than a
 * button of its own: every face button is spoken for, and the chart is a thing
 * you stop and look at rather than a thing you flick to. Without this the map
 * screen would be reachable only from `--debug-map`, which is the decorative
 * shape the audit warns about wearing a developer flag. */
static wmap_world_t g_chart;

void open_pause_menu(void)
{
    g_pause.title = "PAUSED";
    g_pause.items[0] = "RESUME";
    g_pause.items[1] = "THE CHART";
    g_pause.items[2] = "SAVE";
    g_pause.items[3] = "LOAD";
    g_pause.items[4] = music_item();
    g_pause.items[5] = "QUIT";
    g_pause.n = 6;
    g_pause.sel = 0;
    g_mode = MODE_PAUSE;
}

int pause_input(uint32_t edge, int *quit)
{
    static int s_load_asked;

    menu_move(&g_pause, edge);
    if ((g_pause.sel != 3) || ((edge & (TW_BTN_UP | TW_BTN_DOWN | TW_BTN_B)) != 0u)) {
        s_load_asked = 0;
    }
    if ((edge & TW_BTN_A) != 0u) {
        if (g_pause.sel == 1) {
            /* WHAT THE COLONY KNOWS, not the world `wmap_fill`
             * projects the record and `wmap_learn` takes away everything they
             * have not earned -- the island they woke on is drawn from their
             * own fog, and the shapes round it from the ground they have
             * managed to look out from. `wmap_open` takes g_mode, so this
             * returns without the MODE_MAP below. */
            wmap_fill(&g_chart, &g_world.over, 0);
            wmap_learn(&g_chart, &g_world);
            wmap_open(&g_chart);
            return 1;
        }
        if (g_pause.sel == 2) {
            save_result_t r;

            g_sim.speed_kept = (uint8_t)g_speed;
            r = save_write(&g_world, &g_sim, SAVE_PATH, g_generation);

            (void)chron_flush(CHRON_PATH);   /* else it only reaches disk on overflow */
            g_generation++;
            say((r == SAVE_OK) ? "SAVED." : "IT DIDN'T SAVE. TRY AGAIN.");
            (void)printf("save: %s\n", save_strerror(r));
        } else if ((g_pause.sel == 3) && (s_load_asked == 0)) {
            s_load_asked = 1;   /* it throws away what has happened since */
            say("GO BACK TO THE LAST SAVE? A: YES");
            return 1;
        } else if (g_pause.sel == 3) {
            save_result_t r = save_read(&g_world, &g_sim, SAVE_PATH, &g_generation);

            /* The load replaces terrain; connectivity labels must follow. */
            if (r == SAVE_OK) {
                conn_rebuild(&g_world);
                draw_world_forget();
                alerts_reset();
                birds_reset();
                night_reset();
                ui_set_seed(g_world.over.seed);
            }
            say((r == SAVE_OK) ? "LOADED." : "THERE IS NO SAVE TO LOAD.");

            (void)printf("load: %s\n", save_strerror(r));
        } else if (g_pause.sel == 4) {
            /* Toggled in place: the menu stays open to show the new state. */
            music_set_volume((music_volume() > 0) ? 0 : MUSIC_VOL_DEFAULT);
            settings_save();
            g_pause.items[4] = music_item();
            return 1;
        } else if (g_pause.sel == 5) {
            *quit = RUN_TO_TITLE;   /* the title's QUIT is the way out */
        }
        g_mode = MODE_MAP;
    }
    if ((edge & TW_BTN_B) != 0u) { g_mode = MODE_MAP; }
    return 1;
}

void draw_current_screen(fb_t *fb, const cursor_t *cur)
{
    if (g_mode == MODE_ROLES) {
        draw_roles(fb);
    } else if (g_mode == MODE_DOSSIER) {
        draw_dossier(fb);
    } else if (g_mode == MODE_TALE) {
        night_draw(fb);
    } else if (g_mode == MODE_CARD) {
        draw_card(fb, cur);
    } else if (g_mode == MODE_WORLDMAP) {
        wmap_draw(fb);
    } else if (g_mode == MODE_CHRON) {
        draw_chronicle(fb);
        draw_action_bar(fb);
    } else {
        draw_world_view(fb, cur);
    }
}
