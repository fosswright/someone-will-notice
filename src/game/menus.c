/* The verb menus. Three builders, three questions:
 *   build_leader_menu  what the leader can do to the tile he faces (A)
 *   build_verb_menu    what the colony may do to the cursor's rectangle
 *   build_colony_menu  orders to the whole colony
 * and an apply function for each. To add a verb: offer it in a builder (only
 * when it applies) and give it a named branch in the matching apply. */

#include <stdio.h>
#include <string.h>

#include "firstday.h"
#include "game.h"
#include "text_table.h"

/* The rectangle between the drag anchor and the cursor, normalised. */
rect_t sel_rect(int cur_col, int cur_row)
{
    rect_t r;
    int    x0 = (g_anchor_col < cur_col) ? g_anchor_col : cur_col;
    int    y0 = (g_anchor_row < cur_row) ? g_anchor_row : cur_row;
    int    x1 = (g_anchor_col > cur_col) ? g_anchor_col : cur_col;
    int    y1 = (g_anchor_row > cur_row) ? g_anchor_row : cur_row;

    r.x = x0;
    r.y = y0;
    r.w = (x1 - x0) + 1;
    r.h = (y1 - y0) + 1;
    return r;
}

/* The first pawn inside the selection, or -1. */
int sel_pawn(int cur_col, int cur_row)
{
    rect_t sel = sel_rect(cur_col, cur_row);
    int    i;

    for (i = 0; i < g_sim.pawn_n; ++i) {
        int col = (int)g_sim.pawn[i].tile % WORLD_W;
        int row = (int)g_sim.pawn[i].tile / WORLD_W;

        if ((col >= sel.x) && (col < (sel.x + sel.w)) &&
            (row >= sel.y) && (row < (sel.y + sel.h))) {
            return i;
        }
    }
    return -1;
}

/* The work verbs a drag or the leader can give. */
static int is_work_verb(const char *verb)
{
    return (strcmp(verb, "DIG") == 0) || (strcmp(verb, "CUT") == 0) ||
           (strcmp(verb, "QUARRY") == 0) || (strcmp(verb, "CHOP") == 0) ||
           (strcmp(verb, "RAKE") == 0) || (strcmp(verb, "GATHER") == 0);
}

static int is_work_desig(uint8_t d)
{
    return (d == DESIG_DIG) || (d == DESIG_CUT) || (d == DESIG_QUARRY) ||
           (d == DESIG_CHOP) || (d == DESIG_RAKE) || (d == DESIG_GATHER);
}

/* Open ground a camp could be asked for: floor with nothing standing on it. */
static int open_ground(int32_t tile)
{
    uint8_t k = g_world.kind[tile];

    if ((k != (uint8_t)K_FLOOR) && (k != (uint8_t)K_RUBBLE)) { return 0; }
    return g_world.prop[tile] != (uint8_t)PROP_TREE;
}

/* The menu just built, on stdout: playtest scripts are checked against it. */
static void log_menu(void)
{
    int i;

    (void)printf("menu: %s", g_verb.title);
    for (i = 0; i < g_verb.n; ++i) {
        (void)printf("%c%s", (i == 0) ? ' ' : '/', g_verb.items[i]);
    }
    (void)printf(" (tick %u)\n", (unsigned)g_sim.tick);
}

/* The stranger RALLY would reach, or -1: the one on the faced tile, else the
 * one a tile beyond it (figures stand two tiles tall, so he looks touching),
 * else the nearest the sim lets him rally. *faced says which of the first two
 * it was. A person sees the drawn figure, not the tile it counts as standing
 * on, so this is forgiving on purpose. */
static int g_rally_pawn = -1;

static int rally_target(int32_t tile, int *faced)
{
    int p;
    int best  = -1;
    int bestd = 0x7FFF;
    int lc;
    int lr;

    *faced = 1;
    p = sim_pawn_at(&g_sim, tile);
    if ((p >= 0) && sim_can_rally(&g_sim, p)) { return p; }
    if (g_sim.leader < 0) { return -1; }
    lc = (int)g_sim.pawn[g_sim.leader].tile % WORLD_W;
    lr = (int)g_sim.pawn[g_sim.leader].tile / WORLD_W;
    {
        int bc = ((int)tile % WORLD_W) + g_sim.leader_face_dcol;
        int br = ((int)tile / WORLD_W) + g_sim.leader_face_drow;

        if ((bc >= 0) && (bc < WORLD_W) && (br >= 0) && (br < WORLD_H)) {
            p = sim_pawn_at(&g_sim, (int32_t)world_idx(bc, br));
            if ((p >= 0) && sim_can_rally(&g_sim, p)) { return p; }
        }
    }
    *faced = 0;
    for (p = 0; p < g_sim.pawn_n; ++p) {
        int dc;
        int dr;

        if (!sim_can_rally(&g_sim, p)) { continue; }
        dc = ((int)g_sim.pawn[p].tile % WORLD_W) - lc;
        dr = ((int)g_sim.pawn[p].tile / WORLD_W) - lr;
        dc = (dc < 0) ? -dc : dc;
        dr = (dr < 0) ? -dr : dr;
        if ((dc + dr) < bestd) { bestd = dc + dr; best = p; }
    }
    return best;
}

/* One item, bounds-checked: the HERE menu can offer RALLY, a work verb, BUILD
 * CAMP, DESIGNATE, three need verbs and the three carrying verbs, and nothing
 * else stops the list running off the end of menu_t. */
static void offer(const char *item)
{
    if (g_verb.n < MENU_MAX_ITEMS) {
        g_verb.items[g_verb.n] = item;
        g_verb.n++;
    }
}

/* The tile PICK UP would lift from: the one he faces, else the one he stands
 * on, so a load at his own feet is not out of reach. -1 if neither has a pile
 * he can take. */
static int32_t g_pick_tile = -1;

static int32_t pick_target(int32_t faced)
{
    if (sim_leader_pick_kind(&g_sim, &g_world, faced) != ITEM_NONE) { return faced; }
    if (g_sim.leader >= 0) {
        int32_t own = g_sim.pawn[g_sim.leader].tile;

        if (sim_leader_pick_kind(&g_sim, &g_world, own) != ITEM_NONE) { return own; }
    }
    return -1;
}

/* What he is carrying, and where it could go from here. DELIVER puts it
 * where the faced tile takes it; DROP always puts it on the dry ground under
 * his feet. */
static int offer_carrying(int32_t tile)
{
    int put;

    g_pick_tile = pick_target(tile);
    if (g_pick_tile >= 0) {
        static const char *const PICK[ITEM_KINDS] = {
            "PICK UP", "PICK UP STONE", "PICK UP WOOD", "PICK UP CLAY",
            "PICK UP REED", "PICK UP COCKLES", "PICK UP SAMPHIRE" };
        int k = sim_leader_pick_kind(&g_sim, &g_world, g_pick_tile);

        offer(PICK[((k > 0) && (k < ITEM_KINDS)) ? k : 0]);
    }
    put = sim_leader_put_kind(&g_sim, &g_world, tile);
    if ((put == LEADER_PUT_CAMP) || (put == LEADER_PUT_HEARTH) ||
        (put == LEADER_PUT_STOCK)) {
        offer("DELIVER");
    }
    /* He is carrying something, and the menu says what. */
    return put != LEADER_PUT_NONE;
}

/* DROP, by the name of what is in his hands. After everything he might have
 * opened the menu for: first in the list, it was pressed by mistake. */
static void offer_drop(void)
{
    static const char *const DROP[ITEM_KINDS] = { "DROP", "DROP STONE", "DROP WOOD", "DROP CLAY",
                                                  "DROP REED", "DROP COCKLES", "DROP SAMPHIRE" };
    uint8_t k = sim_pawn_carry_kind(&g_sim, g_sim.leader);

    offer(DROP[(k < (uint8_t)ITEM_KINDS) ? k : 0u]);
}

/* Has he wood in his hands to put on the fire he is facing? */
static int feed_fire_possible(void)
{
    const pawn_t *pw;

    if ((g_sim.leader < 0) || (g_sim.leader >= g_sim.pawn_n)) { return 0; }
    pw = &g_sim.pawn[g_sim.leader];
    return (pw->carry > 0u) && (pw->carry_kind == (uint8_t)ITEM_WOOD);
}

/* He is at fresh water, and has not drunk yet or could do with it. */
static int drink_first(void)
{
    return sim_leader_can_need(&g_sim, &g_world, NEED_ACT_DRINK) &&
           ((firstday_goal() == 0) ||
            (sim_need_pct(&g_sim, g_sim.leader, NEED_THIRST) < 90));
}

/* The first evening's fire, asked for by the line on the plate: offered first
 * as soon as one would take here. */
static int fire_first(int32_t tile)
{
    return (firstday_goal() == FD_FIRE) &&
           (sim_fire_check(&g_sim, &g_world, sim_fire_spot(&g_sim, &g_world, tile)) == FIRE_OK);
}

/* What `sim_camp_check` says of open ground the colony has seen, once it is
 * ready for a camp and has none; -1 anywhere and any time else. The menu and
 * the bar both ask here, so the bar never promises what the menu won't do. */
int camp_ground(int32_t tile)
{
    if ((g_sim.camp.state != (uint8_t)CAMP_NONE) || !sim_camp_gate_open(&g_sim)) { return -1; }
    if ((open_ground(tile) == 0) || (sim_pawn_at(&g_sim, tile) >= 0) ||
        !vis_seen(g_world.vis, (int)tile, TW_VIEWER_COLONY)) { return -1; }
    return sim_camp_check(&g_sim, &g_world, tile);
}

/* Offer a verb only where the faced tile supports it. RALLY leads when the
 * stranger is in front of him, and otherwise still shows (before DESIGNATE)
 * whenever one is within reach. */
void build_leader_menu(int32_t tile)
{
    int who  = sim_pawn_at(&g_sim, tile);
    int kind = sim_player_job_kind(&g_sim, &g_world, tile);
    int faced_rally = 0;
    int carrying;
    int sleep_ok = sim_leader_can_need(&g_sim, &g_world, NEED_ACT_SLEEP) ? 1 : 0;

    g_rally_pawn = rally_target(tile, &faced_rally);
    g_verb.title = "HERE";
    g_verb.n = 0;
    /* AT THE FIRE AFTER DARK, WHOEVER IS STILL UP. */
    {
        const char *who_sits[MENU_MAX_ITEMS];
        int         n = night_offers(who_sits, MENU_MAX_ITEMS);
        int         i;

        for (i = 0; i < n; ++i) { offer(who_sits[i]); }
    }
    /* WATER COMES FIRST WHEN HE WANTS IT, ahead of whatever else is here:
     * nothing kills sooner. With a full skin it waits at the end. */
    if (drink_first()) { offer("DRINK"); }
    if (fire_first(tile)) { offer("LIGHT FIRE"); }
    if ((g_rally_pawn >= 0) && (faced_rally != 0)) { offer("TALK"); }
    /* One verb, from what the faced tile is. */
    if (kind == JOB_KIND_DIG)    { offer("DIG");    }
    if (kind == JOB_KIND_CUT)    { offer("CUT");    }
    if (kind == JOB_KIND_QUARRY) { offer("QUARRY"); }
    if (kind == JOB_KIND_CHOP)   { offer("CHOP");   }
    if (kind == JOB_KIND_RAKE)   { offer("RAKE");   }
    if (kind == JOB_KIND_GATHER) { offer("GATHER"); }
    if (kind == JOB_KIND_BUILD)  { offer("BUILD");  }
    if (kind == JOB_KIND_RAISE)  { offer("BUILD");  }
    /* BUILD CAMP only once the colony is ready for one, and only where its
     * own mark says the sea does not reach: until then it is simply absent,
     * so there is no refusal to meet everywhere the player tries. */
    {
        int camp = camp_ground(tile);

        if ((camp >= 0) && (camp != CAMP_ERR_TOO_WET)) { offer("BUILD CAMP"); }
    }
    if ((g_rally_pawn >= 0) && (faced_rally == 0)) { offer("TALK"); }
    /* His own needs, after the work: where they can be met from where he
     * stands, and only once they want meeting. */
    if (sim_leader_can_need(&g_sim, &g_world, NEED_ACT_EAT))   { offer("EAT");   }
    if ((sleep_ok != 0) && ((sim_is_night(&g_sim) != 0) ||
                            (sim_need_pct(&g_sim, g_sim.leader, NEED_REST) < 50))) {
        offer("SLEEP");
        sleep_ok = 0;
    }
    /* His hands, last, so the verbs already in scripts keep their places. */
    carrying = offer_carrying(tile);
    /* AND THE POLE AFTER THEM, FOR THE SAME REASON HIS HANDS
     * COME LAST. It is offered on the camp's terms -- on any open ground the
     * colony has seen, with the refusal saying why it will not stand there,
     * because a hidden option teaches nobody that the water has to reach it --
     * but a verb inserted in the middle of this list renumbers every one below
     * it, and the playtest scripts pick verbs by position. That cost a first
     * TIDE POLE draft a leader who never slept and starved on the last day. */
    if ((g_sim.camp.state == (uint8_t)CAMP_DONE) &&
        (g_sim.pole.state == (uint8_t)POLE_NONE) && (open_ground(tile) != 0) &&
        (who < 0) && vis_seen(g_world.vis, (int)tile, TW_VIEWER_COLONY)) {
        offer("TIDE POLE");
    }
    /* AND THE FIRE AFTER IT. There is no WARM beside it -- being
     * near a lit fire is what warms him. Offered on the camp's terms -- wherever the
     * ground could take one -- with the refusal saying why it will not last.
     * FEED FIRE takes its place while he is standing at a fire with wood. */
    if (sim_fire_tile(&g_sim) == tile) {
        if (feed_fire_possible()) { offer("FEED FIRE"); }
    } else if ((sim_fire_check(&g_sim, &g_world, tile) != FIRE_ERR_ALREADY) &&
               (fire_first(tile) == 0)) {
        offer("LIGHT FIRE");
    }
    if (sim_leader_can_need(&g_sim, &g_world, NEED_ACT_DRINK) && !drink_first()) {
        offer("DRINK");
    }
    /* Facing the finished camp, once: a windbreak round its hearth. */
    if (sim_can_screen(&g_sim) && sim_is_camp_tile(&g_sim, tile)) { offer("WINDBREAK"); }
    if (carrying != 0) { offer_drop(); }
    /* Orders for other people come after everything he can do himself. */
    offer("MARK WORK");
    /* By day and not tired, sleep is the last thing he meant. */
    if (sleep_ok != 0) { offer("SLEEP"); }
    g_verb.sel = 0;
    log_menu();
}

/* One name per standing order for danger, in the sim's order. */
typedef char txt_danger_matches_sim[(TXT_DANGER_N == SIM_DANGER_COUNT) ? 1 : -1];

#define COLONY_DANGER_ITEM 2   /* where IN DANGER sits in the colony menu */

static char g_danger_label[48];
static int  g_danger_open;    /* the IN DANGER list is showing */

static const char *danger_label(uint8_t order)
{
    (void)snprintf(g_danger_label, sizeof g_danger_label, "IN DANGER: %s",
                   TXT_DANGER[(order < (uint8_t)TXT_DANGER_N) ? order : 0u]);
    return g_danger_label;
}

void build_colony_menu(void)
{
    g_danger_open = 0;
    g_verb.title = "COLONY";
    g_verb.n = 0;
    /* The label carries the bell's state. */
    g_verb.items[g_verb.n] = (g_world.recall != 0u) ? "BACK TO WORK" : "COME IN";
    g_verb.n++;
    g_verb.items[g_verb.n] = "EXPLORE";
    g_verb.n++;
    /* ... and the order in force. */
    g_verb.items[g_verb.n] = danger_label(g_sim.danger);
    g_verb.n++;
    g_verb.sel = 0;
    log_menu();
}

/* The standing orders for danger, the one in force selected. */
static void build_danger_menu(void)
{
    int i;

    g_danger_open = 1;
    g_verb.title = "IN DANGER";
    g_verb.n = 0;
    for (i = 0; i < TXT_DANGER_N; ++i) {
        g_verb.items[g_verb.n] = TXT_DANGER[i];
        g_verb.n++;
    }
    g_verb.sel = (int)g_sim.danger;
    log_menu();
}

int colony_menu_back(void)
{
    if (g_danger_open == 0) { return 0; }
    build_colony_menu();
    g_verb.sel = COLONY_DANGER_ITEM;
    return 1;
}

void build_verb_menu(int cur_col, int cur_row)
{
    rect_t sel = sel_rect(cur_col, cur_row);
    int    has_desig = 0;
    int    has_rock  = 0;
    int    has_clay  = 0;
    int    has_reeds = 0;
    int    has_cockles  = 0;
    int    has_samphire = 0;
    int    has_tree  = 0;
    int    has_floor = 0;
    int    row;

    for (row = sel.y; row < (sel.y + sel.h); ++row) {
        int col;
        for (col = sel.x; col < (sel.x + sel.w); ++col) {
            int          i  = world_idx(col, row);
            /* THE MENU OFFERS WHAT THE COLONY BELIEVES IS THERE.
             *
             * Reading the live world here would make the menu a truth oracle:
             * a clay bed dug out by somebody nobody has seen since would stop
             * offering DIG, and the player would learn from the ABSENCE of a
             * verb that the ground had changed -- hidden state leaking through the
             * interface. So the offer comes from memory and the APPLICATION
             * still checks the world (`sim_designate`), which refuses and is
             * counted as `refused`. Being wrong about a place you have not
             * visited is the mechanic, not a bug. */
            tw_memcell_t mc = world_memory(&g_world, i);
            uint8_t      k  = mc.kind;

            if (!vis_seen(g_world.vis, i, TW_VIEWER_COLONY)) { continue; }
            if (mc.desig != 0u) { has_desig = 1; }
            if (k == (uint8_t)K_WALL)                   { has_rock = 1; }
            if (k == (uint8_t)K_VEIN)                   { has_clay = 1; }
            if (mc.prop == (uint8_t)PROP_TREE)  { has_tree = 1; }
            if (mc.prop == (uint8_t)PROP_REEDS) { has_reeds = 1; }
            if (mc.prop == (uint8_t)PROP_COCKLES)  { has_cockles = 1; }
            if (mc.prop == (uint8_t)PROP_SAMPHIRE) { has_samphire = 1; }
            if (k == (uint8_t)K_FLOOR) { has_floor = 1; }
        }
    }

    g_verb.title = "MARK";
    g_verb.n = 0;
    /* CLEAR appears only when the selection holds a designation: undo is
     * found by re-selecting. */
    if (has_clay != 0)  { g_verb.items[g_verb.n] = "DIG";       g_verb.n++; }
    if (has_reeds != 0) { g_verb.items[g_verb.n] = "CUT";       g_verb.n++; }
    if (has_cockles != 0)  { g_verb.items[g_verb.n] = "RAKE";   g_verb.n++; }
    if (has_samphire != 0) { g_verb.items[g_verb.n] = "GATHER"; g_verb.n++; }
    if (has_rock != 0)  { g_verb.items[g_verb.n] = "QUARRY";    g_verb.n++; }
    if (has_tree != 0)  { g_verb.items[g_verb.n] = "CHOP";      g_verb.n++; }
    if (has_floor != 0) { g_verb.items[g_verb.n] = "STOCKPILE"; g_verb.n++; }
    if (has_floor != 0) { g_verb.items[g_verb.n] = "REFUGE";    g_verb.n++; }
    if (has_desig != 0) { g_verb.items[g_verb.n] = "CLEAR";     g_verb.n++; }
    if ((sel_pawn(cur_col, cur_row) >= 0) &&
        (g_sim.pawn[sel_pawn(cur_col, cur_row)].joined != 0u)) {
        g_verb.items[g_verb.n] = "ROLES";
        g_verb.n++;
    }
    g_verb.sel = 0;
    log_menu();
}

/* Clear the whole joined area marked for the same thing as this tile, and
 * leave the marks beside it. Explicit stack, no recursion. */
static void flood_clear(int start_row, int start_col)
{
    static int32_t stack[WORLD_CELLS];
    int            top = 0;
    uint8_t        what = g_world.desig[world_idx(start_col, start_row)];

    if (what == 0u) { return; }
    stack[top++] = (int32_t)world_idx(start_col, start_row);

    while (top > 0) {
        int32_t idx = stack[--top];
        int     row = (int)idx / WORLD_W;
        int     col = (int)idx % WORLD_W;
        int     k;
        static const int DC[4] = { 0, 0, -1, 1 };
        static const int DR[4] = { -1, 1, 0, 0 };

        if (g_world.desig[idx] != what) { continue; }
        (void)sim_designate(&g_sim, &g_world, idx, DESIG_NONE);
        for (k = 0; k < 4; ++k) {
            int nc = col + DC[k];
            int nr = row + DR[k];

            if ((nc < 0) || (nc >= WORLD_W) || (nr < 0) || (nr >= WORLD_H)) { continue; }
            if (g_world.desig[world_idx(nc, nr)] != what) { continue; }
            if (top < WORLD_CELLS) { stack[top++] = (int32_t)world_idx(nc, nr); }
        }
    }
}

/* One tile, one designation, through the sim (which says what may be marked
 * where). Every verb is a named case: no catch-all. Returns 1 when a tile
 * that could be worked was refused: the sim keeps job slots back for the
 * camp, so a big work drag can stop part-way. */
static int apply_designation(const char *verb, int col, int row)
{
    int32_t idx = (int32_t)world_idx(col, row);
    uint8_t k   = g_world.kind[idx];

    if (strcmp(verb, "CLEAR") == 0) {
        flood_clear(row, col);
    } else if (strcmp(verb, "QUARRY") == 0) {
        if ((sim_designate(&g_sim, &g_world, idx, DESIG_QUARRY) == 0) &&
            (k == (uint8_t)K_WALL)) {
            return 1;
        }
    } else if (strcmp(verb, "DIG") == 0) {
        if ((sim_designate(&g_sim, &g_world, idx, DESIG_DIG) == 0) &&
            (k == (uint8_t)K_VEIN)) {
            return 1;
        }
    } else if (strcmp(verb, "CHOP") == 0) {
        if ((sim_designate(&g_sim, &g_world, idx, DESIG_CHOP) == 0) &&
            (g_world.prop[idx] == (uint8_t)PROP_TREE)) {
            return 1;
        }
    } else if (strcmp(verb, "CUT") == 0) {
        if ((sim_designate(&g_sim, &g_world, idx, DESIG_CUT) == 0) &&
            (g_world.prop[idx] == (uint8_t)PROP_REEDS)) {
            return 1;
        }
    } else if (strcmp(verb, "RAKE") == 0) {
        if ((sim_designate(&g_sim, &g_world, idx, DESIG_RAKE) == 0) &&
            (g_world.prop[idx] == (uint8_t)PROP_COCKLES)) {
            return 1;
        }
    } else if (strcmp(verb, "GATHER") == 0) {
        if ((sim_designate(&g_sim, &g_world, idx, DESIG_GATHER) == 0) &&
            (g_world.prop[idx] == (uint8_t)PROP_SAMPHIRE)) {
            return 1;
        }
    } else if (strcmp(verb, "STOCKPILE") == 0) {
        (void)sim_designate(&g_sim, &g_world, idx, DESIG_STOCK);
    } else if (strcmp(verb, "REFUGE") == 0) {
        (void)sim_designate(&g_sim, &g_world, idx, DESIG_REFUGE);
    }
    return 0;
}

static void refuse(int ref);

/* WHAT THE COLONY WILL DO WITH A MARK MADE IN THE DARK.
 *
 * The centre of the selection is asked, not every tile: one line on the
 * message line is what the screen has, and the reasons are properties of the
 * hour and of roughly where the work is, not of a single tile. */
static void say_night_mark(int cur_col, int cur_row)
{
    int32_t      at;
    int          kind;
    night_work_t r;

    if (!sim_is_night(&g_sim)) { return; }
    at = (int32_t)world_idx(cur_col, cur_row);
    kind = sim_player_job_kind(&g_sim, &g_world, at);
    if (kind < 0) { return; }
    r = sim_night_colony_work(&g_sim, &g_world, (uint8_t)kind, at);
    switch (r) {
    case NIGHT_WORK_NO_COLOUR:      refuse(REF_CANT_TELL_CLAY_FROM_MUD); break;
    case NIGHT_WORK_NO_WORKSITE:    refuse(REF_TOO_DARK_TO_BUILD_WAIT); break;
    case NIGHT_WORK_NO_EDGE:        refuse(REF_TOO_DARK_TO_USE_A); break;
    case NIGHT_WORK_NO_MOON:        refuse(REF_NO_MOON_TO_WORK_BY); break;
    case NIGHT_WORK_UNKNOWN_GROUND: refuse(REF_NOBODY_KNOWS_THIS_GROUND_IN); break;
    case NIGHT_WORK_ALONE:          refuse(REF_NOBODY_GOES_ALONE_AT_NIGHT); break;
    case NIGHT_WORK_TOO_FAR:        refuse(REF_TOO_FAR_FROM_THE_FIRE); break;
    default:                        break;
    }
}

/* What a mark did, in words: how much is marked and who will do it. */
static void say_marked(const char *verb, int marked)
{
    static const struct { const char *verb; const char *one; const char *many; } WHAT[6] = {
        { "CHOP", "TREE", "TREES" },          { "QUARRY", "ROCK", "ROCKS" },
        { "DIG", "CLAY BED", "CLAY BEDS" },   { "CUT", "REED BED", "REED BEDS" },
        { "RAKE", "COCKLE BED", "COCKLE BEDS" }, { "GATHER", "SAMPHIRE", "SAMPHIRE" },
    };
    char line[64];
    int  i;

    if (strcmp(verb, "STOCKPILE") == 0) { say("THINGS GET CARRIED HERE."); return; }
    if (strcmp(verb, "REFUGE") == 0)    { say("PEOPLE COME HERE WHEN THE SEA RISES."); return; }
    if (strcmp(verb, "CLEAR") == 0)     { say("CLEARED."); return; }
    if (marked == 0) { return; }
    for (i = 0; i < 6; ++i) {
        if (strcmp(verb, WHAT[i].verb) != 0) { continue; }
        (void)snprintf(line, sizeof line, "%d %s MARKED. %s", marked,
                       (marked == 1) ? WHAT[i].one : WHAT[i].many,
                       (sim_colony_found(&g_sim) > 1) ? "THE OTHERS WILL DO IT."
                                                      : "NOBODY TO DO IT YET.");
        say(line);
    }
}

/* Designation only reaches ground the colony has seen. */
void apply_verb(int cur_col, int cur_row)
{
    rect_t      sel  = sel_rect(cur_col, cur_row);
    const char *verb = g_verb.items[g_verb.sel];
    int         refused = 0;
    int         unseen = 0;
    int         marked = 0;
    int         veins = 0;
    int         low_stock = 0;
    int         work = is_work_verb(verb);
    int         row;

    for (row = sel.y; row < (sel.y + sel.h); ++row) {
        int col;
        for (col = sel.x; col < (sel.x + sel.w); ++col) {
            int i = world_idx(col, row);

            if (!vis_seen(g_world.vis, i, TW_VIEWER_COLONY)) {
                unseen++;
                continue;
            }
            if ((strcmp(verb, "CLEAR") == 0) && ((sel.w * sel.h) > 1)) {
                /* A dragged box clears what is inside it and no more. */
                (void)sim_designate(&g_sim, &g_world, i, DESIG_NONE);
            } else {
                refused += apply_designation(verb, col, row);
            }
            if (is_work_desig(g_world.desig[i])) {
                marked++;
                if (g_world.kind[i] == (uint8_t)K_VEIN) { veins++; }
            }
            if ((g_world.desig[i] == DESIG_STOCK) && sim_spring_reaches(&g_world, i)) {
                low_stock++;
            }
        }
    }
    if (work != 0) {
        (void)printf("designate: %s marks %d tile(s), %d clay bed(s) (tick %u)\n", verb,
                     marked, veins, (unsigned)g_sim.tick);
    }
    /* CLEAR only lifts marks, and fog holds none. */
    if (strcmp(verb, "CLEAR") == 0) { unseen = 0; }
    if ((strcmp(verb, "STOCKPILE") == 0) && (low_stock != 0)) {
        /* Not a refusal: the pile is marked, and the player is told what
         * the sea will do to it. */
        say(TXT_REFUSE[REF_HIGH_TIDES_WILL_TAKE_THINGS]);
        (void)printf("designate: STOCKPILE on %d tile(s) the spring tides reach\n",
                     low_stock);
    } else if (refused != 0) {
        say(TXT_REFUSE[REF_TOO_MUCH_WORK_LET_THEM]);
        (void)printf("designate: %s refused on %d tile(s), work queue full\n",
                     verb, refused);
    } else if ((unseen != 0) && (marked == 0)) {
        say(TXT_REFUSE[REF_NOBODYS_BEEN_THERE_GO_AND]);
    } else {
        say_marked(verb, marked);
    }
    if (unseen != 0) {
        (void)printf("designate: %s skipped %d unseen tile(s)\n", verb, unseen);
    }
    /* A MARK MADE AFTER DARK SAYS WHAT THE NIGHT WILL DO WITH
     * IT. The mark still stands -- the morning takes it -- but the player is
     * told tonight rather than left to watch nothing happen. */
    if ((work != 0) && (marked != 0)) { say_night_mark(cur_col, cur_row); }
}

/* A refusal line from the string table on the message line. */
static void refuse(int ref)
{
    say(TXT_REFUSE[ref]);
    (void)printf("refused: %s\n", TXT_REFUSE[ref]);
}

static void say_job_result(player_job_t r)
{
    switch (r) {
    case PLAYER_JOB_OK:             break;
    case PLAYER_JOB_NO_LEADER:      break;   /* he is dead or the run is over */
    case PLAYER_JOB_NOT_MINEABLE:   refuse(REF_THERES_NO_WORK_LEFT_HERE); break;
    case PLAYER_JOB_UNREACHABLE:    say("YOU CAN'T REACH IT. TRY ANOTHER SIDE."); break;
    case PLAYER_JOB_HELD:           say("SOMEONE'S ALREADY DOING THAT."); break;
    case PLAYER_JOB_NO_SLOT:        say("TOO MUCH WORK. LET THEM FINISH SOME."); break;
    case PLAYER_JOB_NEEDS_MATERIAL: refuse(REF_BRING_THE_REST_OF_THE); break;
    case PLAYER_JOB_UNDER_WATER:    refuse(REF_ITS_UNDER_WATER_WAIT_FOR); break;
    /* NIGHT NAMES ITS REASON. Five refusals, five lines, because a
     * tier the player can only discover by nothing happening is a rule that
     * teaches nobody. */
    case PLAYER_JOB_NIGHT_COLOUR:   refuse(REF_CANT_TELL_CLAY_FROM_MUD); break;
    case PLAYER_JOB_NIGHT_WORKSITE: refuse(REF_TOO_DARK_TO_BUILD_WAIT); break;
    case PLAYER_JOB_NIGHT_EDGE:     refuse(REF_TOO_DARK_TO_USE_A); break;
    case PLAYER_JOB_NIGHT_DARK:     refuse(REF_NO_MOON_TO_WORK_BY); break;
    case PLAYER_JOB_NIGHT_UNKNOWN:  refuse(REF_NOBODY_KNOWS_THIS_GROUND_IN); break;
    default:                        say("CAN'T DO THAT."); break;
    }
}

/* The stranger's first words, at news priority so a routine shout does not
 * bury them. The alerts code only rings for SEV_RALLIED; this is the line. */
static void rally(int who)
{
    char name[16];
    char line[64];

    if (!sim_rally(&g_sim, &g_world, who)) { return; }
    text_pawn_name(who, name, sizeof name);
    (void)text_fill(line, sizeof line,
                    TXT_RALLY[(g_sim.tick + (uint32_t)who) % (uint32_t)TXT_RALLY_N],
                    name, NULL, NULL, 0);
    ui_message(line, 180, MSG_PRI_SHOUT);
    (void)printf("rally: pawn %d joined at tick %u\n", who, (unsigned)g_sim.tick);
}

/* SITING THE POLE, and every refusal says which ground rule it broke.
 * The two that matter are the water's: too high and it is never in the water,
 * too low and it is never out of it. The map does not state height, so
 * these lines are the only way the player can learn where the tide runs
 * without watching it -- which is the point of building an instrument. */
static void build_pole(int32_t tile)
{
    switch (sim_pole_check(&g_sim, &g_world, tile)) {
    case POLE_OK:
        if (sim_place_pole(&g_sim, &g_world, tile)) {
            say("MARKED OUT. IT WILL SHOW THE TIDES.");
            (void)printf("pole: sited at %d,%d band %u tick %u\n",
                         (int)tile % WORLD_W, (int)tile / WORLD_W,
                         (unsigned)g_sim.pole.band, (unsigned)g_sim.tick);
        }
        break;
    case POLE_ERR_NEVER_WET: refuse(REF_TOO_HIGH_FOR_EVERYDAY_TIDES); break;
    case POLE_ERR_NEVER_DRY: refuse(REF_TOO_LOW_IT_HAS_TO); break;
    case POLE_ERR_NO_CAMP:   refuse(REF_THE_CAMP_COMES_FIRST); break;
    case POLE_ERR_ALREADY:   refuse(REF_THERE_IS_A_POLE_ALREADY); break;
    case POLE_ERR_OFFMAP:
    case POLE_ERR_BLOCKED:
    default:                 refuse(REF_SOMETHINGS_IN_THE_WAY_TRY); break;
    }
}

static void build_camp(int32_t tile)
{
    switch (sim_camp_check(&g_sim, &g_world, tile)) {
    case CAMP_OK:
        if (sim_place_camp(&g_sim, &g_world, tile)) {
            say("THE CAMP IS MARKED OUT.");
            (void)printf("camp: placed at %d,%d tick %u\n", (int)tile % WORLD_W,
                         (int)tile / WORLD_W, (unsigned)g_sim.tick);
        }
        break;
    case CAMP_ERR_TOO_WET: break;   /* not offered on that ground */
    case CAMP_ERR_ALREADY: say("THERE IS A CAMP ALREADY."); break;
    case CAMP_ERR_OFFMAP:
    case CAMP_ERR_BLOCKED:
    default:               refuse(REF_SOMETHINGS_IN_THE_WAY_TRY); break;
    }
}

/* What he is holding, on the message line and on stdout. */
static const char *const ITEM_WORD[ITEM_KINDS] = {
    "NOTHING", "STONE", "WOOD", "CLAY", "REED", "COCKLES", "SAMPHIRE"
};

static void tell_carry(const char *did, int kind, int32_t tile)
{
    char line[48];
    int  k = ((kind > ITEM_NONE) && (kind < ITEM_KINDS)) ? kind : ITEM_NONE;

    (void)snprintf(line, sizeof line, "%s %s", did, ITEM_WORD[k]);
    say(line);
    (void)printf("leader: %s %s at %d,%d tick %u\n", did, ITEM_WORD[k],
                 (int)tile % WORLD_W, (int)tile / WORLD_W, (unsigned)g_sim.tick);
}

/* PICK UP / DELIVER / DROP. DELIVER hands the load to whatever the faced
 * tile is (a stockpile, the camp's materials, the hearth's fuel); DROP puts it
 * on the dry ground at his feet. */
static void carry_verb(const char *verb)
{
    int kind;

    if (strncmp(verb, "PICK UP", 7) == 0) {
        kind = sim_leader_pick_kind(&g_sim, &g_world, g_pick_tile);
        if (sim_leader_pick_up(&g_sim, &g_world, g_pick_tile)) {
            tell_carry("PICKED UP", kind, g_pick_tile);
        }
        return;
    }
    {
        int32_t where = (strcmp(verb, "DELIVER") == 0) ? g_verb_tile : (int32_t)-1;

        kind = (g_sim.leader >= 0) ? (int)g_sim.pawn[g_sim.leader].carry_kind : ITEM_NONE;
        if (sim_leader_put_down(&g_sim, &g_world, where)) {
            tell_carry((where >= 0) ? "DELIVERED" : "PUT DOWN", kind,
                       g_sim.pawn[g_sim.leader].tile);
        } else {
            say("NOWHERE DRY HERE. TRY HIGHER UP.");
        }
    }
}

/* LIGHT FIRE, and the refusal says why. FIRE_ERR_TOO_WET is a
 * WARNING and not a refusal: a hidden option teaches
 * nobody, and the map does not state height, so the player is told the
 * tide comes here and the fire is lit anyway. The water will put it out, which
 * is the lesson arriving as a consequence. */
static void light_fire(int32_t faced)
{
    int32_t tile = sim_fire_spot(&g_sim, &g_world, faced);

    switch (sim_fire_check(&g_sim, &g_world, tile)) {
    case FIRE_OK:
    case FIRE_ERR_TOO_WET: {
        int wet = !sim_believed_safe(&g_sim, &g_world, tile);

        if (sim_light_fire(&g_sim, &g_world, tile)) {
            say(wet ? TXT_REFUSE[REF_THE_HIGHEST_TIDES_REACH_THIS] : "THE FIRE IS LIT.");
            (void)printf("fire: lit at %d,%d tick %u%s\n", (int)tile % WORLD_W,
                         (int)tile / WORLD_W, (unsigned)g_sim.tick,
                         wet ? " (the tide comes here)" : "");
        }
        break;
    }
    case FIRE_ERR_ALREADY:  refuse(REF_THERES_A_FIRE_ALREADY_FEED); break;
    case FIRE_ERR_NO_WOOD: {
        static char line[64];

        (void)text_fill(line, sizeof line, TXT_NIGHT_FIRE_WOOD, NULL, NULL, NULL,
                        sim_fire_wood(&g_sim, &g_world, tile));
        say(line);
        (void)printf("refused: %s\n", line);
        break;
    }
    case FIRE_ERR_WET:      refuse(REF_UNDER_WATER_LIGHT_IT_HIGHER); break;
    case FIRE_ERR_WIND:     refuse(REF_TOO_WINDY_FOR_A_FIRE); break;
    case FIRE_ERR_OFFMAP:
    case FIRE_ERR_BLOCKED:
    default:                refuse(REF_SOMETHINGS_IN_THE_WAY_TRY); break;
    }
}

/* The leader's own verbs, on the faced tile g_verb_tile. DIG, CUT, QUARRY,
 * CHOP, BUILD: he does the work himself; refusals say why on the message line.
 * DESIGNATE: opens the cursor as a one-tile drag on the faced tile. */
void apply_leader_verb(const char *verb, cursor_t *cur)
{
    if (night_sit(verb) != 0) {
        g_verb_tile = -1;
        return;
    }
    if (strcmp(verb, "TALK") == 0) {
        rally(g_rally_pawn);
    } else if ((strncmp(verb, "PICK UP", 7) == 0) || (strncmp(verb, "DROP", 4) == 0) ||
               (strcmp(verb, "DELIVER") == 0)) {
        carry_verb(verb);
    } else if ((is_work_verb(verb) != 0) || (strcmp(verb, "BUILD") == 0)) {
        say_job_result(sim_player_job(&g_sim, &g_world, g_verb_tile));
    } else if (strcmp(verb, "BUILD CAMP") == 0) {
        build_camp(g_verb_tile);
    } else if (strcmp(verb, "TIDE POLE") == 0) {
        build_pole(g_verb_tile);
    } else if (strcmp(verb, "LIGHT FIRE") == 0) {
        light_fire(g_verb_tile);
    } else if (strcmp(verb, "WINDBREAK") == 0) {
        if (sim_begin_screen(&g_sim)) {
            (void)printf("windbreak: begun at tick %u\n", (unsigned)g_sim.tick);
        }
    } else if (strcmp(verb, "FEED FIRE") == 0) {
        if (sim_feed_fire(&g_sim, g_verb_tile)) {
            say("MORE WOOD ON THE FIRE.");
            (void)printf("fire: fed at tick %u\n", (unsigned)g_sim.tick);
        }
    } else if ((strcmp(verb, "EAT") == 0) || (strcmp(verb, "SLEEP") == 0) ||
               (strcmp(verb, "DRINK") == 0)) {
        int act = (verb[0] == 'E') ? NEED_ACT_EAT
                : ((verb[0] == 'D') ? NEED_ACT_DRINK : NEED_ACT_SLEEP);

        if (sim_leader_need(&g_sim, &g_world, act)) {
            if (act == NEED_ACT_DRINK) { firstday_drank(); }
            (void)printf("leader: %s at tick %u\n", verb, (unsigned)g_sim.tick);
        }
    } else if (strcmp(verb, "MARK WORK") == 0) {
        g_anchor_col = (int)g_verb_tile % WORLD_W;
        g_anchor_row = (int)g_verb_tile / WORLD_W;
        cur->col = g_anchor_col;
        cur->row = g_anchor_row;
        g_verb_tile = -1;
        g_mode = MODE_DRAG;
        return;
    }
    g_verb_tile = -1;
    g_mode = MODE_MAP;
}

static int alone(void)
{
    return sim_colony_living(&g_sim) < 2;
}

/* Colony orders: about no tile, so not gated on what has been seen.
 * Returns 1 when the menu stays open (IN DANGER opens its list). */
int apply_colony_verb(const char *verb)
{
    if (g_danger_open != 0) {
        uint8_t order = (uint8_t)g_verb.sel;

        g_danger_open = 0;
        (void)sim_set_danger(&g_sim, order);
        say(danger_label(g_sim.danger));
        (void)printf("danger: %s (tick %u)\n", TXT_DANGER[g_sim.danger], (unsigned)g_sim.tick);
        return 0;
    }
    if (strcmp(verb, g_danger_label) == 0) {
        build_danger_menu();
        return 1;
    }
    if ((strcmp(verb, "COME IN") == 0) || (strcmp(verb, "BACK TO WORK") == 0)) {
        g_world.recall = (uint8_t)((g_world.recall != 0u) ? 0u : 1u);
        say(alone() ? "THERE IS NO ONE TO CALL YET."
                    : ((g_world.recall != 0u) ? "EVERYONE, COME IN." : "EVERYONE, BACK TO WORK."));
    }
    if (strcmp(verb, "EXPLORE") == 0) {
        sim_explore_order(&g_sim);
        say(alone() ? "THERE IS NO ONE TO SEND YET." : "EVERYONE, GO AND LOOK AROUND.");
        (void)printf("EXPLORE ordered: explore=%u pawns=%d leader=%d tick=%u\n",
                     (unsigned)g_sim.explore, g_sim.pawn_n, g_sim.leader,
                     (unsigned)g_sim.tick);
    }
    return 0;
}
