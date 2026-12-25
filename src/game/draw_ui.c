/* What is drawn over the scene: the designation cursor and selection, the
 * leader's facing mark, menus, and the action bar (message line). */

#include <stdio.h>
#include <string.h>

#include "conn.h"
#include "firstday.h"
#include "text_table.h"
#include "font.h"
#include "game.h"
#include "tiles.h"
#include "tiles_builtin.h"
#include "tide.h"
#include "art.h"

/* The message line is a plate fitted to its words, centred, off the bottom
 * edge: the bezel can hide the outermost rows and the corners. */
#define BAR_PLATE_H   26
#define BAR_LINE_H    18   /* a second line's extra height: the 2x font and a gap */
#define BAR_LIFT       8   /* TUNE: px between the plate and the screen's bottom */
#define BAR_PAD_X     12
#define GAUGE_SCALE    2
#define GAUGE_PAD      6   /* inside the gauge's plate */
#define FD_PLATE_H    26   /* the first day's line: the message line's plate */
#define FD_PAD_X       8
#define FD_GAP         4   /* px under the tide gauge, when one stands */

void draw_cursor_cell(fb_t *fb, int col, int row)
{
    /* Redraw the cell, then the cursor glyph over it, foreground only. */
    draw_cell(fb, col, row);
    tiles_draw_over(fb, cell_px(col), cell_py(row),
                    TILES_BUILTIN[TILE_DESIGNATE], UI_CURSOR, g_scale);
}

static void draw_outline(fb_t *fb, int x0, int y0, int x1, int y1)
{
    int i;

    for (i = x0; i <= x1; ++i) {
        if ((i < 0) || (i >= fb->w)) { continue; }
        if ((y0 >= 0) && (y0 < fb->h)) { fb->pixels[(y0 * fb->pitch) + i] = UI_SELECT; }
        if ((y1 >= 0) && (y1 < fb->h)) { fb->pixels[(y1 * fb->pitch) + i] = UI_SELECT; }
    }
    for (i = y0; i <= y1; ++i) {
        if ((i < 0) || (i >= fb->h)) { continue; }
        if ((x0 >= 0) && (x0 < fb->w)) { fb->pixels[(i * fb->pitch) + x0] = UI_SELECT; }
        if ((x1 >= 0) && (x1 < fb->w)) { fb->pixels[(i * fb->pitch) + x1] = UI_SELECT; }
    }
}

/* Selection preview: stipple each cell, outline the rectangle. */
static void draw_selection(fb_t *fb, int cur_col, int cur_row)
{
    rect_t sel = sel_rect(cur_col, cur_row);
    int    row;

    for (row = sel.y; row < (sel.y + sel.h); ++row) {
        int col;

        if ((row < g_vy) || (row >= (g_vy + vis_h_draw()))) { continue; }
        for (col = sel.x; col < (sel.x + sel.w); ++col) {
            if ((col < g_vx) || (col >= (g_vx + vis_w_draw()))) { continue; }
            draw_cell(fb, col, row);
            draw_stipple(fb, col, row, UI_STIPPLE);
        }
    }

    draw_outline(fb, cell_px(sel.x), cell_py(sel.y),
                 cell_px(sel.x + sel.w) - 1, cell_py(sel.y + sel.h) - 1);
}

/* The drag's size, on a plate beside the cursor: bare on the map, the ground
 * and the tint ate its edges. */
#define SIZE_PAD 6

static void draw_drag_hud(fb_t *fb, int cur_col, int cur_row)
{
    rect_t sel = sel_rect(cur_col, cur_row);
    char   buf[32];
    int    w;
    int    h   = 14 + (SIZE_PAD * 2);
    int    tx  = cell_px(cur_col) + (TILE_W * g_scale) + 4;
    int    ty  = cell_py(cur_row);

    (void)snprintf(buf, sizeof buf, "%d X %d", sel.w, sel.h);
    w = ((int)strlen(buf) * 12) - 2 + (SIZE_PAD * 2);
    if ((tx + w) > fb->w) { tx = cell_px(cur_col) - w - 4; }
    if (tx < 0)           { tx = 0; }
    if (ty < 0)           { ty = 0; }
    if ((ty + h) > fb->h) { ty = fb->h - h; }
    menu_panel(fb, tx, ty, w, h);
    (void)font_draw(fb, tx + SIZE_PAD, ty + SIZE_PAD, buf, UI_SEL, UI_PANEL, 2);
}

/* The stockpile's food as count and days: days are the store over what the
 * living colony eats in a day, in the sim's own measure, so a needs retune
 * moves the figure. Whole days, rounded down, the same figure the food talk
 * at the fire reads (`sim_colony_food_days`) -- and a store
 * that will not see the colony through one day says so rather than "0". */
static const char *food_line(void)
{
    static char buf[40];
    uint32_t    food = sim_colony_food(&g_sim, &g_world);
    uint32_t    days = sim_colony_food_days(&g_sim, &g_world);

    if (sim_colony_mouths(&g_sim) == 0u) {
        (void)snprintf(buf, sizeof buf, "FOOD %u", (unsigned)food);
    } else if ((food > 0u) && (days == 0u)) {
        (void)snprintf(buf, sizeof buf, "FOOD %u (UNDER 1 DAY)", (unsigned)food);
    } else {
        (void)snprintf(buf, sizeof buf, "FOOD %u (%u DAY%s)", (unsigned)food,
                       (unsigned)days, (days == 1u) ? "" : "S");
    }
    return buf;
}

/* Which way `to` lies from `from`, in the words of a map. */
const char *way_to(int32_t from, int32_t to)
{
    static const char *const WAY[3][3] = { { "NORTHWEST", "NORTH", "NORTHEAST" },
                                           { "WEST", "HERE", "EAST" },
                                           { "SOUTHWEST", "SOUTH", "SOUTHEAST" } };
    int dc = ((int)to % WORLD_W) - ((int)from % WORLD_W);
    int dr = ((int)to / WORLD_W) - ((int)from / WORLD_W);
    int ac = (dc < 0) ? -dc : dc;
    int ar = (dr < 0) ? -dr : dr;
    int h  = (ac * 2 < ar) ? 0 : ((dc < 0) ? -1 : ((dc > 0) ? 1 : 0));
    int v  = (ar * 2 < ac) ? 0 : ((dr < 0) ? -1 : ((dr > 0) ? 1 : 0));

    return WAY[v + 1][h + 1];
}

static void steps_line(char *out, size_t cap, const char *what, int32_t to)
{
    int32_t at = g_sim.pawn[g_sim.leader].tile;
    int     dc = ((int)to % WORLD_W) - ((int)at % WORLD_W);
    int     dr = ((int)to / WORLD_W) - ((int)at / WORLD_W);

    (void)snprintf(out, cap, "%s: %d STEPS %s", what,
                   ((dc < 0) ? -dc : dc) + ((dr < 0) ? -dr : dr), way_to(at, to));
}

#define STOOD_MS 1200u /* TUNE: he has stopped to look, not paused mid-step */

/* Has the leader stood where he is long enough to be asking? */
static int stood_still(void)
{
    static int32_t  s_at = -1;
    static uint64_t s_since;
    int32_t         at = g_sim.pawn[g_sim.leader].tile;

    if (at != s_at) { s_at = at; s_since = g_now_ms; }
    return ((g_now_ms - s_since) >= (uint64_t)STOOD_MS) ? 1 : 0;
}

/* THE LEADER IS IN DANGER FROM THIRST OR HUNGER: say so for as long as it is
 * so, and where the nearest the colony knows of is. A shout alone was missed,
 * and the card that comes after is too late (a play-test, 2026-12-24). */
static const char *need_readout(const char **sub)
{
    static char buf[64];
    const pawn_t *pw = &g_sim.pawn[g_sim.leader];
    int      water = sim_pawn_need_act(&g_sim, g_sim.leader);
    int      act;
    int32_t  to;

    if ((water == (int)NEED_ACT_SLEEP) || (sim_leader_water(&g_sim, &g_world) > 0)) { return NULL; }
    if ((pw->need[NEED_THIRST] >= (uint16_t)SIM_NEED_LOW) &&
        (pw->need[NEED_HUNGER] >= (uint16_t)SIM_NEED_LOW)) {
        if ((pw->need[NEED_WARMTH] < (uint16_t)SIM_NEED_LOW) &&
            !sim_at_fire(&g_sim, pw->tile)) {
            *sub = sim_any_fire_lit(&g_sim) ? "GO TO THE FIRE"
                   : (g_sim.blowing != 0u)  ? "NO FIRE WILL LIGHT IN THIS WIND"
                                            : "LIGHT A FIRE";
            return "YOU'RE COLD";
        }
        /* Tiredness is no emergency: said when he stops, not all evening. */
        if ((pw->need[NEED_REST] < (uint16_t)SIM_NEED_LOW) && (stood_still() != 0) &&
            sim_leader_can_need(&g_sim, &g_world, NEED_ACT_SLEEP)) {
            *sub = keys_text("A TO SLEEP");
            return "YOU NEED SLEEP";
        }
        return NULL;
    }
    if (water == (int)NEED_ACT_DRINK) { return "GOING FOR WATER."; }
    if (water == (int)NEED_ACT_EAT)   { return "GOING FOR FOOD."; }
    to = sim_leader_errand(&g_sim, &g_world, &act);
    if (to >= 0) {
        steps_line(buf, sizeof buf, (act == (int)NEED_ACT_DRINK) ? "YOU NEED WATER"
                                                                 : "YOU NEED FOOD", to);
        *sub = "STAND STILL AND YOU'LL GO THERE";
        return buf;
    }
    if (pw->need[NEED_THIRST] < (uint16_t)SIM_NEED_LOW) {
        int state;

        /* He won't set off by himself, for the dark or the tide; but a spring
         * the player has found is not to be left out. */
        to = sim_leader_spring(&g_sim, &g_world, &state);
        *sub = (state == SPRING_FRESH)     ? (sim_is_night(&g_sim) ? "YOU'D HAVE TO WALK IT IN THE DARK"
                                                                  : "MIND THE TIDE ON THE WAY")
               : (state == SPRING_CUT_OFF) ? "THE SEA'S IN THE WAY FOR NOW"
               : (state == SPRING_UNDER)   ? "THE SEA'S OVER THE SPRING"
               : (state == SPRING_SALT)    ? ((g_sim.blowing != 0u) ? "THE SEA GOT INTO THE SPRING"
                                                                   : "THE SPRING'S SALT. FIND ANOTHER.")
                                           : "BIRDS GATHER WHERE IT'S FRESH";
        if ((state != SPRING_FRESH) && (state != SPRING_CUT_OFF)) { return "YOU NEED WATER"; }
        steps_line(buf, sizeof buf, "YOU NEED WATER", to);
        return buf;
    }
    *sub = "COCKLES GROW WHERE THE TIDE GOES OUT";
    return "YOU NEED FOOD";
}

/* READY FOR A CAMP, AND NONE BEGUN: what this ground is worth, once he stands
 * still on it. The verb is missing on low ground, and nothing on the screen
 * said that ground was the reason: a play-tester looked for two days. */
static const char *camp_readout(int32_t faced, const char **sub)
{
    int ground;

    if ((stood_still() == 0) ||
        (sim_is_night(&g_sim) != 0) ||
        (sim_pawn_need_act(&g_sim, g_sim.leader) != (int)NEED_ACT_NONE)) { return NULL; }
    ground = camp_ground(faced);
    if (ground == CAMP_OK) {
        *sub = keys_text("A TO BUILD ONE");
        return "A CAMP COULD STAND HERE";
    }
    if (ground == CAMP_ERR_TOO_WET) {
        *sub = "FIND HIGHER GROUND FOR THE CAMP";
        return "THE SEA COULD REACH HERE";
    }
    return NULL;
}

/* What the leader is looking at, when it has numbers worth reading: the
 * camp site's supplies or build progress, or a stockpile's contents (with
 * its food on `*sub`, a second line). */
static const char *faced_readout(const char **sub)
{
    static char buf[64];
    int32_t     t;

    if ((g_mode != MODE_MAP) || (g_sim.leader < 0)) { return NULL; }
    {
        const char *need = need_readout(sub);

        if (need != NULL) { return need; }
    }
    /* Somebody he hasn't spoken to, near enough to. */
    {
        int p;

        for (p = 0; p < g_sim.pawn_n; ++p) {
            if (sim_can_rally(&g_sim, p)) {
                *sub = keys_text("A TO TALK");
                return "SOMEONE NEW";
            }
        }
    }
    if (night_company() >= 0) {
        char name[16];

        text_pawn_name(night_company(), name, sizeof name);
        (void)text_fill(buf, sizeof buf, (night_company() != g_sim.leader) ? TXT_NIGHT_UP
                                                  : (night_sleepers() != 0) ? TXT_NIGHT_ASLEEP
                                                                            : TXT_NIGHT_ALONE,
                        name, NULL, NULL, 0);
        *sub = keys_text("A TO SIT DOWN");
        return buf;
    }
    t = sim_leader_faced_tile(&g_sim, &g_world);
    if (t < 0) { return NULL; }
    if (sim_camp_building(&g_sim) && sim_is_camp_tile(&g_sim, t)) {
        if (sim_camp_supplied(&g_sim)) {
            (void)snprintf(buf, sizeof buf, "%s %u%%",
                           (g_sim.camp.state == (uint8_t)CAMP_DONE) ? "WINDBREAK" : "CAMP  BUILDING",
                           (unsigned)((g_sim.camp.progress * 100u) / SIM_CAMP_BUILD_WORK));
        } else {
            /* What is still missing, so all four fit the line at 2x. */
            static const char *const WORD[ITEM_KINDS] = { "", "STONE", "WOOD", "CLAY", "REED",
                                                          "COCKLES", "SAMPHIRE" };
            static const int ORDER[4] = { ITEM_WOOD, ITEM_CLAY, ITEM_REED, ITEM_STONE };
            size_t o = (size_t)snprintf(buf, sizeof buf, "%s",
                                          (g_sim.camp.state == (uint8_t)CAMP_DONE)
                                              ? "WINDBREAK NEEDS" : "NEEDS");
            int    k;

            for (k = 0; k < 4; ++k) {
                int it   = ORDER[k];
                int left = sim_camp_need(&g_sim, it) - (int)g_sim.camp.have[it];

                if ((left > 0) && (o < sizeof buf)) {
                    o += (size_t)snprintf(&buf[o], sizeof buf - o, " %s %d", WORD[it], left);
                }
            }
        }
        return buf;
    }
    if (g_world.desig[t] == DESIG_STOCK) {
        (void)snprintf(buf, sizeof buf, "STOCK WOOD %u CLAY %u REED %u STONE %u",
                       (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_WOOD),
                       (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_CLAY),
                       (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_REED),
                       (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_STONE));
        *sub = food_line();
        return buf;
    }
    /* A seep in reach says so, and how to drink until he once has. */
    {
        int water = sim_leader_water(&g_sim, &g_world);

        if (water < 0) { return "THIS WATER IS SALT. THE SEA GOT IN."; }
        if ((water > 0) && (firstday_goal() == 0)) {
            *sub = keys_text("A TO DRINK");
            return "FRESH WATER";
        }
        if ((water > 0) && (sim_need_pct(&g_sim, g_sim.leader, NEED_THIRST) < 60) &&
            (sim_pawn_need_act(&g_sim, g_sim.leader) == (int)NEED_ACT_NONE)) {
            return "FRESH WATER";
        }
    }
    if ((world_water_depth(&g_world, (int)t) != 0u) &&
        ((firstday_goal() == 0) || (sim_need_pct(&g_sim, g_sim.leader, NEED_THIRST) < 50))) {
        return "THIS IS THE SEA. IT'S SALT.";
    }
    return camp_readout(t, sub);
}

/* The message line: halt notice, then a transient message (say()), then the
 * mode's hints. NULL draws nothing, so the world shows through. `*sub` is a
 * second line under it, or NULL. */
const char *action_bar_text(const char **sub)
{
    *sub = NULL;
    if (conn_stale()) {   /* sim_tick refuses to run: say so, never freeze silently */
        return "HALTED: CONNECTIVITY NOT REBUILT AFTER LOAD";
    }
    /* A page about somebody keeps its own hints: a shout from the map says
     * nothing there. */
    if ((g_msg != NULL) && (g_now_ms < g_msg_until_ms) &&
        (g_mode != MODE_DOSSIER) && (g_mode != MODE_CHRON) &&
        ((g_mode != MODE_ROLES) || (g_msg_pri == MSG_PRI_ANSWER))) { return g_msg; }
    switch (g_mode) {
    case MODE_DRAG:  return keys_text("D-PAD STRETCH   A CONFIRM   B CANCEL");
    case MODE_VERB:
    case MODE_COLONY: return keys_text("A APPLY   B BACK");
    case MODE_ROLES: return keys_text("A CHANGE   L1 R1 WHO   Y THEM   B BACK");
    case MODE_CHRON:   return keys_text("D-PAD EARLIER, LATER   B BACK");
    case MODE_DOSSIER: return keys_text("L1 R1 WHO   Y THEIR WORK   B BACK");
    case MODE_PAUSE: return keys_text("A CHOOSE   B RESUME");
    case MODE_TALE:
    case MODE_CARD:  return NULL;   /* the card draws its own prompt */
    default:         break;
    }
    {
        const char *what = faced_readout(sub);

        if (what != NULL) { return what; }
    }
    return NULL;
}

void draw_action_bar(fb_t *fb)
{
    const char *sub;
    const char *text = action_bar_text(&sub);
    uint32_t    ink  = UI_HEAD;
    uint32_t    bg   = UI_PANEL;
    int         tw;
    int         sw   = 0;
    int         w;
    int         x;
    int         h    = BAR_PLATE_H + ((sub != NULL) ? BAR_LINE_H : 0);
    int         y    = fb->h - BAR_LIFT - h;

    if (text == NULL) { return; }
    if ((text == g_msg) && (g_now_ms < g_msg_until_ms)) {
        /* A life at stake is the one line drawn on blood. */
        if (g_msg_pri >= MSG_PRI_CRITICAL)   { ink = UI_ALARM_INK; bg = UI_ALARM_BG; }
        else if (g_msg_pri >= MSG_PRI_SHOUT) { ink = UI_SHOUT; }
    }
    tw = ((int)strlen(text) * 12) - 2;
    if (sub != NULL) { sw = ((int)strlen(sub) * 12) - 2; }
    w  = ((sw > tw) ? sw : tw) + (BAR_PAD_X * 2);
    if (w > (fb->w - (UI_SAFE * 2))) { w = fb->w - (UI_SAFE * 2); }
    x = (fb->w - w) / 2;
    menu_panel(fb, x, y, w, h);
    if (bg != UI_PANEL) { fill_rect(fb, x + 2, y + 2, w - 4, h - 4, bg); }
    (void)font_draw(fb, (tw < (w - 4)) ? ((fb->w - tw) / 2) : (x + 4), y + 6, text, ink, bg, 2);
    if (sub != NULL) {
        (void)font_draw(fb, (sw < (w - 4)) ? ((fb->w - sw) / 2) : (x + 4),
                        y + 6 + BAR_LINE_H, sub, ink, bg, 2);
    }
}

/* THE COLONY'S SENSE OF THE SEA, AND IT IS NOW TWO THINGS.
 *
 * NO POLE, NO GAUGE: the player should not see the gauge until the colony
 * has it. The dial is not a sense the colony has; it is an
 * instrument it built, standing out there in the water, and the sea can take
 * it away again. So the first question this asks is whether a pole is up.
 *
 * THE POLE ALONE GIVES THE READING, NOT THE PREDICTION. What a staff in
 * the water tells you is how high the water is NOW, against the marks on it --
 * and nothing about when it will turn. That second half is knowledge, watched
 * rather than built (the last stage of learning the tide), so:
 *
 *   no pole                  nothing is drawn
 *   pole, sea not learned    the reading: how high the water stands on it
 *   pole and sea learned     the dial as well, which is the gauge as it was
 *
 * THE CYCLE IS THE SITE'S, NOT 6000 TICKS. The dial divided a macro into
 * eighths, so on a diurnal site -- one high a day instead of two -- it would
 * have run round twice per tide and read as nonsense. Reading
 * `site.cycle_ticks` makes the dial mean "how far through this place's tide".
 *
 * WHAT IT STILL CANNOT SAY. There are EIGHT dial
 * sprites, so it shows a phase and not a regime. On a MIXED site the two
 * cycles of a day are unequal and the dial reads identically for both. That
 * needs art, and the art is the artist's, so it is a gap in the DRAWING rather
 * than in the data: `site_cycle_low` already answers the question, and the
 * colony can even say it in words.
 *
 * PLACEHOLDER ART, IN ONE MARKED PLACE. The reading is drawn as a column
 * of bars beside the dial's corner -- one lit bar per band of water up the
 * staff, an empty frame when the water is off its foot, and a full column with
 * a cap when the water has gone over the top. An artist will draw a marked
 * staff; the rectangles below are the whole of what they replace. */
#define POLE_BAR_W     8    /* TUNE: placeholder reading, px */
#define POLE_BAR_H     6
#define POLE_BAR_GAP   2

/* --dev-hud: draw the whole HUD -- the staff, the dial, all four needs --
 * from made-up readings, for looking at its art. Drawing only. */
int g_dev_hud;

static void draw_pole_reading(fb_t *fb, int x, int y)
{
    sim_pole_read_t r;
    int             b;

    if (g_dev_hud != 0) {
        r.reading = POLE_READ_ON;
        r.bands   = (uint8_t)(((g_world.tide.phase / 97u) % SIM_POLE_HEIGHT) + 1u);
    } else if (sim_pole_read(&g_sim, &g_world, &r) == POLE_READ_NONE) {
        return;
    }
    for (b = (int)SIM_POLE_HEIGHT - 1; b >= 0; --b) {
        int      row = ((int)SIM_POLE_HEIGHT - 1) - b;
        uint32_t ink = UI_POLE_OFF;

        if (r.reading == POLE_READ_OVER)              { ink = UI_POLE_OVER; }
        else if ((int)r.bands > b)                    { ink = UI_POLE_ON; }
        fill_rect(fb, x, y + (row * (POLE_BAR_H + POLE_BAR_GAP)),
                  POLE_BAR_W, POLE_BAR_H, ink);
    }
}

int draw_tide_gauge(fb_t *fb)
{
    uint32_t cyc    = (uint32_t)g_world.site.cycle_ticks;
    uint32_t phase  = g_world.tide.phase % cyc;
    uint32_t eighth = ((phase * 8u) + (cyc / 16u)) / cyc;
    int      dial   = sim_sea_learned(&g_sim, &g_world) || (g_dev_hud != 0);
    int      staff_h = ((int)SIM_POLE_HEIGHT * (POLE_BAR_H + POLE_BAR_GAP)) - POLE_BAR_GAP;
    int      in_h   = (dial && ((16 * GAUGE_SCALE) > staff_h)) ? (16 * GAUGE_SCALE) : staff_h;
    int      in_w   = POLE_BAR_W + ((dial != 0) ? (4 + (16 * GAUGE_SCALE)) : 0);
    int      x      = UI_SAFE;
    int      y      = UI_SAFE;

    /* What the colony has made. Nothing else in here runs without it. */
    if (!sim_pole_stands(&g_sim) && (g_dev_hud == 0)) { return 0; }
    /* On its own plate, like the needs: bars laid straight on sand or water
     * vanish into whichever they sit on. */
    menu_panel(fb, x, y, in_w + (GAUGE_PAD * 2), in_h + (GAUGE_PAD * 2));
    draw_pole_reading(fb, x + GAUGE_PAD, y + GAUGE_PAD + ((in_h - staff_h) / 2));
    /* The last stage of learning the tide: the prediction half. */
    if (dial != 0) {
        tiles_draw_sprite(fb, x + GAUGE_PAD + POLE_BAR_W + 4, y + GAUGE_PAD,
                          SPR_TIDE_GAUGE_0 + (int)(eighth % 8u), GAUGE_SCALE);
    }
    return y + in_h + (GAUGE_PAD * 2);
}

/* THE FIRST DAY'S LINE, top left: the needs hold the right and the message
 * line the bottom. Dim, because it stands all day and is not news; only on
 * the bare map, never over a menu. */
static void draw_firstday(fb_t *fb, int below)
{
    const char *line = firstday_line();
    int         tw;
    int         y;

    if ((line == NULL) || (g_mode != MODE_MAP)) { return; }
    tw = ((int)strlen(line) * 12) - 2;
    y  = (below > 0) ? (below + FD_GAP) : UI_SAFE;
    menu_panel(fb, UI_SAFE, y, tw + (FD_PAD_X * 2), FD_PLATE_H);
    (void)font_draw(fb, UI_SAFE + FD_PAD_X, y + 6, line, UI_DIM, UI_PANEL, 2);
}

/* THE SKY, when there is something in it: high thin cloud by day and a ring
 * round the moon by night, in the last two days before a storm. The world is
 * seen from above, so the sky gets a small window of its own. No words: what
 * it means is the colony's to learn. Returns where it ends. */
#define SKY_W 132
#define SKY_H 62

static void sky_px(fb_t *fb, int x0, int y0, int x, int y, uint32_t c)
{
    if ((x >= 0) && (y >= 0) && (x < (SKY_W / 2)) && (y < (SKY_H / 2))) {
        fill_rect(fb, x0 + (x * 2), y0 + (y * 2), 2, 2, c);
    }
}

static void draw_sky(fb_t *fb, int below)
{
    int      night = sim_is_night(&g_sim);
    int      y0    = ((below > 0) ? (below + FD_GAP) : UI_SAFE) + 4;
    int      x0    = UI_SAFE + 4;
    int      x;
    int      y;

    if ((sim_storm_signs(&g_world) < 2u) || (g_sim.blowing != 0u) || (g_mode != MODE_MAP)) {
        return;
    }
    if (firstday_line() != NULL) { y0 += FD_PLATE_H + FD_GAP; }
    menu_panel(fb, x0 - 4, y0 - 4, SKY_W + 8, SKY_H + 8);
    fill_rect(fb, x0, y0, SKY_W, SKY_H, tiles_pal_colour(night ? PAL_SEA0 : PAL_SEA4));
    if (night != 0) {
        for (y = -13; y <= 13; ++y) {
            for (x = -13; x <= 13; ++x) {
                int d = (x * x) + (y * y);

                if (d <= 20) {
                    sky_px(fb, x0, y0, 33 + x, 15 + y,
                           tiles_pal_colour((((x + 1) * (x + 1)) + ((y - 1) * (y - 1)) <= 2)
                                                ? PAL_STONE5 : PAL_BONE));
                } else if ((d >= 122) && (d <= 146)) {
                    sky_px(fb, x0, y0, 33 + x, 15 + y, tiles_pal_colour(PAL_SEA4));
                }
            }
        }
    } else {
        /* Mares' tails: long combed streaks, hooked at one end. */
        static const int8_t TAIL[6][3] = { { 6, 5, 25 }, { 30, 3, 28 }, { 14, 11, 30 },
                                           { 38, 13, 22 }, { 3, 18, 26 }, { 28, 21, 30 } };
        int k;

        for (k = 0; k < 6; ++k) {
            for (x = 0; x < (int)TAIL[k][2]; ++x) {
                int xx = (int)TAIL[k][0] + x;
                int yy = (int)TAIL[k][1] + (x / 7) - ((x < 3) ? (3 - x) : 0);

                sky_px(fb, x0, y0, xx, yy, tiles_pal_colour((x < 16) ? PAL_BONE : PAL_SEA6));
                if ((x > 2) && (x < 13)) {
                    sky_px(fb, x0, y0, xx, yy + 1, tiles_pal_colour(PAL_SEA6));
                }
            }
        }
        fill_rect(fb, x0, y0 + SKY_H - 6, SKY_W, 6, tiles_pal_colour(PAL_SEA2));
    }
}

/* THE LEADER'S NEEDS, top right: an icon and a bar each, amber below half and
 * red once low.
 *
 * THE NEEDS ARE ALWAYS SHOWN, DIMMED WHILE MET: a player looking for them
 * must find them. A need is drawn BRIGHT when it wants seeing: genuinely low
 * (below NEEDS_SHOW_BELOW), or falling fast enough to BE low within
 * NEEDS_LOOK_AHEAD ticks -- which on this site is wading, where warmth drains
 * twelve times its dry rate. Once that stops holding it stays bright for
 * NEEDS_FADE_MS, so the player sees that what he did worked, then dims. */
#define NEEDS_SHOW_BELOW 40    /* TUNE: percent: below this a need is low enough to show */
#define NEEDS_LOOK_AHEAD 1200u /* TUNE: ticks (a tenth of a day) of look-ahead for a fall */
#define NEEDS_SAMPLE      200u /* TUNE: ticks between samples of how fast it falls */
#define NEEDS_FADE_MS    1200u /* TUNE: ms a need lingers, dimmed, once it is met */
#define NEEDS_ICON_SCALE  2
#define NEEDS_ICON_W     (16 * NEEDS_ICON_SCALE)
#define NEEDS_BAR_W      40
#define NEEDS_BAR_H       8
#define NEEDS_ROW_H      (NEEDS_ICON_W + 2)
#define NEEDS_PAD         4
#define NEEDS_BLINK_MS  500u /* TUNE: the icon of an empty need blinks */
#define LOW_PCT ((int)((SIM_NEED_LOW * 100u) / SIM_NEED_MAX))

/* What the rule knows about one need between frames: where it was when it was
 * last sampled, how fast it is going down, and how long it still shows. */
typedef struct {
    int      pct;       /* at the last sample */
    uint32_t tick;      /* when that was */
    int      fall;      /* percent it loses in NEEDS_LOOK_AHEAD ticks, never < 0 */
    uint64_t until_ms;  /* shown until this, once the rule has stopped holding */
    uint8_t  on;        /* drawn now */
    uint8_t  live;      /* ... and the rule still says so (not fading) */
    uint8_t  seeded;    /* the first sample has been taken */
} need_hud_t;

static need_hud_t s_need[NEED_COUNT];

int ui_needs_step(void)
{
    unsigned was = ui_needs_mask();
    int      low = (int)((SIM_NEED_LOW * 100u) / SIM_NEED_MAX);
    int      k;

    for (k = 0; k < NEED_COUNT; ++k) {
        need_hud_t *h = &s_need[k];
        int         pct;
        int         show;

        if ((g_sim.leader < 0) || (g_sim.pawn[g_sim.leader].alive == 0u)) {
            h->on = 0u; h->live = 0u; h->seeded = 0u;
            continue;
        }
        pct = sim_need_pct(&g_sim, g_sim.leader, k);
        /* A new world winds the clock back: start the samples over. */
        if ((h->seeded == 0u) || (g_sim.tick < h->tick)) {
            h->seeded = 1u; h->fall = 0; h->pct = pct; h->tick = g_sim.tick;
        } else if ((g_sim.tick - h->tick) >= NEEDS_SAMPLE) {
            uint32_t dt   = g_sim.tick - h->tick;
            int      drop = h->pct - pct;

            /* A need being met is not one falling fast. */
            h->fall = (drop > 0)
                      ? (int)(((uint32_t)drop * NEEDS_LOOK_AHEAD) / dt) : 0;
            h->pct  = pct;
            h->tick = g_sim.tick;
        }
        show = (pct < NEEDS_SHOW_BELOW) || ((pct - h->fall) < low);
        if (show != 0) {
            h->live     = 1u;
            h->until_ms = g_now_ms + NEEDS_FADE_MS;
        } else if (g_now_ms >= h->until_ms) {
            h->live = 0u;
        }
        h->on = 1u;
    }
    return (ui_needs_mask() != was) ? 1 : 0;
}

unsigned ui_needs_mask(void)
{
    unsigned m = 0u;
    int      k;

    for (k = 0; k < NEED_COUNT; ++k) {
        if (s_need[k].live != 0u) { m |= 1u << (unsigned)k; }
    }
    return m;
}

/* Greyed, for a need that has been met and is on its way out: a palette
 * step, not a halved colour. */
static uint32_t dimmed(uint32_t c)
{
    (void)c;
    return UI_NEED_FADED;
}

/* Is he under the needs' plate, as he can be at the map's right edge? */
static int leader_under_needs(const fb_t *fb)
{
    int tile = (int)g_sim.pawn[g_sim.leader].tile;
    int x    = cell_px(tile % WORLD_W);
    int y    = cell_py(tile / WORLD_W);

    return (x + (TILE_W * g_scale) > (fb->w - UI_SAFE - NEEDS_BAR_W - NEEDS_ICON_W - 24)) &&
           (y < (UI_SAFE + (NEED_COUNT * NEEDS_ROW_H) + 24 + (TILE_H * g_scale)));
}

void draw_needs(fb_t *fb)
{
    int top = UI_SAFE;
    int y = UI_SAFE + NEEDS_PAD;
    int n = 0;
    int x = fb->w - UI_SAFE - NEEDS_PAD - NEEDS_BAR_W - NEEDS_ICON_W - 6;
    int k;

    if ((g_sim.leader < 0) || (g_sim.pawn[g_sim.leader].alive == 0u)) { return; }
    if (leader_under_needs(fb) != 0) {   /* the other side, under the first-day line */
        x   = UI_SAFE + NEEDS_PAD;
        top = UI_SAFE + FD_PLATE_H + FD_GAP;
        y   = top + NEEDS_PAD;
    }
    /* 1X is shown only when the game took the speed off him. */
    if ((g_speed > 1) || ((g_speed_fell_ms != 0u) && ((g_now_ms - g_speed_fell_ms) < 4000u))) {
        char sp[16];

        (void)snprintf(sp, sizeof sp, "%dX", g_speed);
        fill_rect(fb, x + NEEDS_ICON_W + 4, top + (NEED_COUNT * NEEDS_ROW_H) + (NEEDS_PAD * 2) + 1,
                  ((int)strlen(sp) * 12) + 8, 20, UI_PLATE);
        (void)font_draw_over(fb, x + NEEDS_ICON_W + 8,
                             top + (NEED_COUNT * NEEDS_ROW_H) + (NEEDS_PAD * 2) + 4,
                             sp, UI_HEAD, 2);
    }
    for (k = 0; k < NEED_COUNT; ++k) {
        if ((s_need[k].on != 0u) || (g_dev_hud != 0)) { n++; }
    }
    if (n == 0) { return; }
    /* One plate for the rows showing, off the bezel's corner. */
    menu_panel(fb, x - NEEDS_PAD, top, NEEDS_BAR_W + NEEDS_ICON_W + 6 + (NEEDS_PAD * 2),
               (n * NEEDS_ROW_H) + (NEEDS_PAD * 2) - 2);
    for (k = 0; k < NEED_COUNT; ++k) {
        static const int DEV_PCT[4] = { 18, 44, 80, 30 };
        int      pct = sim_need_pct(&g_sim, g_sim.leader, k);
        uint32_t ink = UI_NEED_OK;
        int      by  = y + (NEEDS_ICON_W / 2) - (NEEDS_BAR_H / 2);

        if (g_dev_hud != 0) { pct = DEV_PCT[k & 3]; }
        else if (s_need[k].on == 0u) { continue; }
        if (pct < 50) { ink = UI_NEED_HALF; }
        if (pct < LOW_PCT) { ink = UI_NEED_LOW; }
        if ((s_need[k].live == 0u) && ((g_dev_hud == 0) || (k == NEED_REST))) {
            ink = dimmed(ink);
        }
        /* THIRST HAS ITS OWN ICON NOW -- a drop, because it kills
         * fastest and warmth kills slowest and the two must not be confused.
         * It is not at SPR_NEED_HUNGER + k, which is the run of three the
         * atlas laid down before thirst existed. */
        if ((pct > 0) || (((g_now_ms / NEEDS_BLINK_MS) & 1u) == 0u)) {
            tiles_draw_sprite(fb, x, y,
                              (k == NEED_THIRST) ? SPR_NEED_THIRST
                                                 : (SPR_NEED_HUNGER + k),
                              NEEDS_ICON_SCALE);
        }
        /* Low, the track has a red edge and keeps a stub of red in it: an
         * empty bar must not look calm, and a red track read as a full bar. */
        fill_rect(fb, x + NEEDS_ICON_W + 5, by - 1, NEEDS_BAR_W + 2, NEEDS_BAR_H + 2,
                  (pct < LOW_PCT) ? UI_ALARM_BG : UI_TRACK);
        fill_rect(fb, x + NEEDS_ICON_W + 6, by, NEEDS_BAR_W, NEEDS_BAR_H, UI_TRACK);
        {
            int len = (NEEDS_BAR_W * pct) / 100;

            fill_rect(fb, x + NEEDS_ICON_W + 6, by, (len < 3) ? 3 : len, NEEDS_BAR_H, ink);
        }
        y += NEEDS_ROW_H;
    }
}

/* The amber mark on the tile the leader faces, riding with his drawn body.
 * Hidden while the cursor is the active tool. */
static void draw_face_mark(fb_t *fb)
{
    if ((g_mode != MODE_MAP) &&
        !((g_mode == MODE_VERB) && (g_verb_tile >= 0))) {
        return;
    }
    {
        int32_t faced = sim_leader_faced_tile(&g_sim, &g_world);

        if (faced >= 0) {
            int fcol = (int)faced % WORLD_W;
            int frow = (int)faced / WORLD_W;

            if ((fcol >= g_vx) && (fcol < (g_vx + vis_w_draw())) &&
                (frow >= g_vy) && (frow < (g_vy + vis_h_draw()))) {
                int lox = 0;
                int loy = 0;

                pawn_slide(g_sim.leader, &lox, &loy);
                /* Amber, not the cursor's cyan: they are different tools. */
                tiles_draw_over(fb, cell_px(fcol) + lox, cell_py(frow) + loy,
                                TILES_BUILTIN[TILE_TARGET], UI_FACE,
                                g_scale);
            }
        }
    }
}

/* Where a menu about column `col` goes: to the right of that column and of the
 * leader's, or to their left when there is no room, so neither the thing he
 * faces nor he is under it. */
static int beside(const fb_t *fb, int col, int w)
{
    int lo = col;
    int hi = col;
    int right;

    if (g_sim.leader >= 0) {
        int l = (int)g_sim.pawn[g_sim.leader].tile % WORLD_W;

        if (l < lo) { lo = l; }
        if (l > hi) { hi = l; }
    }
    right = cell_px(hi + 1) + 6;
    if (((right + w) > (fb->w - UI_SAFE)) && ((cell_px(lo) - 6 - w) >= UI_SAFE)) {
        return cell_px(lo) - 6 - w;
    }
    return right;
}

/* The map mode's whole frame. The cursor and its drag furniture show only
 * while the cursor is the active tool (a drag, or the cursor's own verb
 * menu); menus open at the leader, not at a parked cursor. */
void draw_world_view(fb_t *fb, const cursor_t *cur)
{
    draw_scene(fb);
    draw_face_mark(fb);
    draw_work_bars(fb);
    if ((g_mode == MODE_DRAG) || ((g_mode == MODE_VERB) && (g_verb_tile < 0))) {
        draw_selection(fb, cur->col, cur->row);
    }
    if ((g_mode == MODE_DRAG) ||
        (g_mode == MODE_ROLES) ||
        ((g_mode == MODE_VERB) && (g_verb_tile < 0))) {
        draw_cursor_cell(fb, cur->col, cur->row);
    }
    /* Not once the menu is up: it opens over the plate and cut the digits in
     * half. */
    if (g_mode == MODE_DRAG) {
        draw_drag_hud(fb, cur->col, cur->row);
    }
    if ((g_mode == MODE_VERB) || (g_mode == MODE_COLONY)) {
        int32_t at = g_verb_tile;
        int     acol;
        int     arow;

        if (g_mode == MODE_COLONY) {
            at = (g_sim.leader >= 0) ? g_sim.pawn[g_sim.leader].tile : -1;
        }
        acol = (at >= 0) ? ((int)at % WORLD_W) : cur->col;
        arow = (at >= 0) ? ((int)at / WORLD_W) : cur->row;

        (void)menu_draw(fb, &g_verb, beside(fb, acol, menu_width(&g_verb)), cell_py(arow) + 12,
                        fb->h - BAR_H);
    }
    {
        int below = draw_tide_gauge(fb);

        draw_firstday(fb, below);
        draw_sky(fb, below);
    }
    draw_needs(fb);
    if (g_mode == MODE_PAUSE) {
        draw_pause(fb);
    }
    draw_action_bar(fb);
}
