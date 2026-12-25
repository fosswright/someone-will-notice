/* Button handling per mode. dispatch_mode routes a frame's edges to the
 * current mode's handler; global_keys runs first for buttons that work in
 * every mode. A button must not be handled in both. */

#include <stdio.h>
#include <string.h>

#include "firstday.h"
#include "text_table.h"
#include "game.h"
#include "tiles.h"
#include "worldmap.h"

/* Designation cursor movement with key repeat. Moves the view with it. */
static int cursor_advance(cursor_t *cur, uint32_t held, int fresh,
                          uint64_t now_ms)
{
    int old_col = cur->col;
    int old_row = cur->row;

    cur->n_dirty = 0;
    if (held == 0u) { return 0; }
    if ((fresh == 0) && (now_ms < cur->next_move)) { return 0; }

    if (((held & TW_BTN_UP) != 0u) && (cur->row > 0))                { cur->row--; }
    if (((held & TW_BTN_DOWN) != 0u) && (cur->row < (WORLD_H - 1)))  { cur->row++; }
    if (((held & TW_BTN_LEFT) != 0u) && (cur->col > 0))              { cur->col--; }
    if (((held & TW_BTN_RIGHT) != 0u) && (cur->col < (WORLD_W - 1))) { cur->col++; }

    cur->next_move = now_ms + (uint64_t)((fresh != 0) ? REPEAT_DELAY : REPEAT_RATE);
    if ((cur->col == old_col) && (cur->row == old_row)) { return 0; }

    view_follow(cur->col, cur->row);

    cur->dirty[0].x = cell_px(old_col);
    cur->dirty[0].y = cell_py(old_row);
    cur->dirty[0].w = TILE_W * g_scale;
    cur->dirty[0].h = TILE_H * g_scale;
    cur->dirty[1].x = cell_px(cur->col);
    cur->dirty[1].y = cell_py(cur->row);
    cur->dirty[1].w = TILE_W * g_scale;
    cur->dirty[1].h = TILE_H * g_scale;
    cur->n_dirty = 2;
    cur->moves++;
    cur->prev_col = old_col;
    cur->prev_row = old_row;
    return 1;
}

/* The four directions as the sim wants them, opposing pairs uncollapsed. */
static uint8_t dirs_from_held(uint32_t held)
{
    uint8_t dirs = 0u;

    if ((held & TW_BTN_LEFT)  != 0u) { dirs |= (uint8_t)SIM_DIR_LEFT; }
    if ((held & TW_BTN_RIGHT) != 0u) { dirs |= (uint8_t)SIM_DIR_RIGHT; }
    if ((held & TW_BTN_UP)    != 0u) { dirs |= (uint8_t)SIM_DIR_UP; }
    if ((held & TW_BTN_DOWN)  != 0u) { dirs |= (uint8_t)SIM_DIR_DOWN; }
    return dirs;
}

/* TURN IN PLACE. From a standstill, a press of a direction he is not facing
 * turns him at once but is held back from the sim for TURN_HOLD_FRAMES: let
 * go before then and he has only turned; keep holding and he walks. A press
 * of the way he already faces walks at once, and a change of direction while
 * walking is never held back. */
#define TURN_HOLD_FRAMES 6   /* TUNE: ~100 ms; a tap is shorter than this */

static uint8_t g_turn_bit;      /* the direction being held back, 0 = none */
static int     g_turn_frames;
static uint8_t g_prev_dirs;

static uint8_t facing_bit(void)
{
    if (g_sim.leader_face_drow < 0) { return (uint8_t)SIM_DIR_UP; }
    if (g_sim.leader_face_drow > 0) { return (uint8_t)SIM_DIR_DOWN; }
    if (g_sim.leader_face_dcol < 0) { return (uint8_t)SIM_DIR_LEFT; }
    if (g_sim.leader_face_dcol > 0) { return (uint8_t)SIM_DIR_RIGHT; }
    return (uint8_t)SIM_DIR_DOWN;   /* never turned: drawn facing down */
}

static uint8_t one_dir(uint8_t dirs)
{
    if ((dirs & (uint8_t)SIM_DIR_UP) != 0u)    { return (uint8_t)SIM_DIR_UP; }
    if ((dirs & (uint8_t)SIM_DIR_RIGHT) != 0u) { return (uint8_t)SIM_DIR_RIGHT; }
    if ((dirs & (uint8_t)SIM_DIR_DOWN) != 0u)  { return (uint8_t)SIM_DIR_DOWN; }
    if ((dirs & (uint8_t)SIM_DIR_LEFT) != 0u)  { return (uint8_t)SIM_DIR_LEFT; }
    return 0u;
}

/* The buttons the sim may see this frame. Facing is presentation-side state
 * in the sim (unhashed), so turning writes it directly. */
static uint8_t turn_filter(uint8_t dirs)
{
    uint8_t newly = (uint8_t)(dirs & (uint8_t)~g_prev_dirs);
    uint8_t was   = g_prev_dirs;

    g_prev_dirs = dirs;
    if (g_sim.leader < 0) { g_turn_bit = 0u; return dirs; }
    if (g_turn_bit != 0u) {
        if ((dirs & g_turn_bit) == 0u) {
            g_turn_bit = 0u;                 /* a tap: turned, no step */
        } else if (++g_turn_frames >= TURN_HOLD_FRAMES) {
            g_turn_bit = 0u;                 /* a hold: walk from here */
        }
    } else if ((was == 0u) && (newly != 0u)) {
        uint8_t bit = one_dir(newly);

        if (bit != facing_bit()) {
            g_sim.leader_face_dcol = (int8_t)((bit == (uint8_t)SIM_DIR_RIGHT) -
                                              (bit == (uint8_t)SIM_DIR_LEFT));
            g_sim.leader_face_drow = (int8_t)((bit == (uint8_t)SIM_DIR_DOWN) -
                                              (bit == (uint8_t)SIM_DIR_UP));
            g_turn_bit    = bit;
            g_turn_frames = 1;
        }
    }
    return (g_turn_bit != 0u) ? (uint8_t)(dirs & (uint8_t)~g_turn_bit) : dirs;
}

/* Is anyone alive and found besides the leader? */
static int others_here(void)
{
    int p;

    for (p = 0; p < g_sim.pawn_n; ++p) {
        if ((p != g_sim.leader) && (g_sim.pawn[p].alive != 0u) &&
            (g_sim.pawn[p].joined != 0u)) {
            return 1;
        }
    }
    return 0;
}

/* Driving: the D-pad walks the leader, A opens his menu on the faced tile. */
static int map_input(uint32_t edge, uint32_t held)
{
    if ((edge & TW_BTN_START) != 0u) {
        open_pause_menu();
        return 1;
    }
    if ((edge & TW_BTN_SELECT) != 0u) { dossier_open(); return 1; }
    if ((edge & TW_BTN_R1) != 0u) {
        if (others_here() == 0) {   /* orders need somebody to give them to */
            ui_message(TXT_REFUSE[(sim_colony_found(&g_sim) < g_sim.pawn_n)
                                      ? REF_NOBODY_TO_TELL_YET_FIND
                                      : REF_THERES_NOBODY_LEFT_TO_TELL], 180, MSG_PRI_SHOUT);
            return 1;
        }
        build_colony_menu();
        g_mode = MODE_COLONY;
        return 1;
    }
    if ((edge & TW_BTN_Y) != 0u) {
        chron_view_refresh();   /* snapshot on entry, not per frame */
        g_mode = MODE_CHRON;
        return 1;
    }
    if ((edge & TW_BTN_L1) != 0u) {
        opening_view(0);
        g_scale = (g_scale == ZOOM_FAR) ? ZOOM_NEAR : ZOOM_FAR;   /* the camera stays on him */
        camera_centre_leader();
        return 1;
    }
    if ((edge & TW_BTN_A) != 0u) {
        int32_t faced = sim_leader_faced_tile(&g_sim, &g_world);

        if (faced >= 0) {
            build_leader_menu(faced);
            g_verb_tile = faced;
            g_mode = MODE_VERB;
        } else {
            say("NOTHING THERE.");   /* map edge */
        }
        return 1;
    }
    /* B stops the leader's own work; with nothing to stop, it puts down what
     * he is carrying, so a load never needs the menu to be rid of. */
    if ((edge & TW_BTN_B) != 0u) {
        int busy = (g_sim.leader >= 0) &&
                   ((g_sim.pawn[g_sim.leader].job >= 0) ||
                    (g_sim.pawn[g_sim.leader].need_act != (uint8_t)NEED_ACT_NONE));

        sim_player_job_cancel(&g_sim);
        if ((busy == 0) && sim_leader_put_down(&g_sim, &g_world, -1)) {
            (void)printf("leader: put down at tick %u\n", (unsigned)g_sim.tick);
        }
        return 1;
    }
    /* The hold is re-sent every frame: a step costs several ticks. The
     * picture only changes here if he turned or the view moved; a step
     * shows on the tick that takes it, which redraws anyway. */
    {
        int8_t fc = g_sim.leader_face_dcol;
        int8_t fr = g_sim.leader_face_drow;
        int    vx = g_vpx;
        int    vy = g_vpy;

        sim_leader_buttons(&g_sim, turn_filter(dirs_from_held(held)));
        camera_to_leader();
        return (fc != g_sim.leader_face_dcol) || (fr != g_sim.leader_face_drow) ||
               (vx != g_vpx) || (vy != g_vpy);
    }
}

static int drag_input(cursor_t *cur, uint32_t edge, uint32_t held, uint64_t now_ms)
{
    if ((edge & TW_BTN_B) != 0u) { g_mode = MODE_MAP; return 1; }
    if ((edge & TW_BTN_A) != 0u) {
        build_verb_menu(cur->col, cur->row);
        if (g_verb.n == 0) {   /* never an empty box */
            say("THERE IS NOTHING HERE TO MARK.");
        } else {
            g_mode = MODE_VERB;
        }
        return 1;
    }
    (void)cursor_advance(cur, held, (held != cur->last_held), now_ms);
    return 1;   /* the selection preview moves with the cursor: full redraw */
}

static int colony_input(uint32_t edge)
{
    menu_move(&g_verb, edge);
    if ((edge & TW_BTN_B) != 0u) {
        if (colony_menu_back() == 0) { g_mode = MODE_MAP; }
        return 1;
    }
    if ((edge & TW_BTN_A) != 0u) {
        if (apply_colony_verb(g_verb.items[g_verb.sel]) == 0) { g_mode = MODE_MAP; }
    }
    return 1;
}

static int verb_input(cursor_t *cur, uint32_t edge)
{
    menu_move(&g_verb, edge);
    if ((edge & TW_BTN_A) != 0u) {
        const char *pick = g_verb.items[g_verb.sel];

        (void)printf("verb: %s (tick %u)\n", pick, (unsigned)g_sim.tick);
        if (g_verb_tile >= 0) {
            apply_leader_verb(pick, cur);
            return 1;
        }
        if (strcmp(pick, "ROLES") == 0) {
            int pawn = sel_pawn(cur->col, cur->row);

            if (pawn >= 0) { g_pawn_sel = pawn; }
            roles_open();
            g_mode = MODE_ROLES;
        } else {
            apply_verb(cur->col, cur->row);
            g_mode = MODE_MAP;
        }
    }
    if ((edge & TW_BTN_B) != 0u) {
        /* Back to where it came from: the leader's menu to the map, the
         * cursor's to its drag. */
        g_mode = (g_verb_tile >= 0) ? MODE_MAP : MODE_DRAG;
        g_verb_tile = -1;
    }
    return 1;
}

/* 1 -> 2 -> 4, THEN BACK TO 1 -- 16x is too fast to steer, so it
 * is off the cycle a player can reach. `g_speed_max` lifts the ceiling for a
 * dev-only headless fast-forward (`--dev-fast-forward`); no key sets it. */
static int next_speed(int cur)
{
    /* The first day is capped at 2x while its line is up: a day at 4x is
     * two and a half minutes, too few to find water, a fire, the others and
     * a camp for the first time. Lifts itself when the line goes. Dev
     * fast-forward runs (the harness, the replays) keep the whole cycle. */
    int top = ((g_speed_max == 4) && (g_speed_uncapped == 0) && (firstday_goal() >= 0))
              ? 2 : g_speed_max;

    if (cur < 2) { return 2; }
    if (cur < 4) { return (top < 4) ? 1 : 4; }
    if (cur < top) { return top; }
    return 1;
}

int global_keys(uint32_t edge)
{
    if ((edge & TW_BTN_X) != 0u) {
        g_speed = next_speed(g_speed);
        return 1;
    }
    return 0;
}

/* Returns nonzero when the screen needs a full redraw. Leaving any mode for
 * the map snaps the camera back to the leader. */
int dispatch_mode(cursor_t *cur, uint32_t edge, uint32_t held, uint64_t now_ms,
                  int *quit)
{
    int was = g_mode;
    int full;

    switch (g_mode) {
    case MODE_MAP:     full = map_input(edge, held) | opening_frame(); break;
    case MODE_DRAG:    full = drag_input(cur, edge, held, now_ms); break;
    case MODE_VERB:    full = verb_input(cur, edge); break;
    case MODE_COLONY:  full = colony_input(edge); break;
    case MODE_ROLES:   full = roles_mode_input(edge); break;
    case MODE_CHRON:   full = chron_input(edge); break;
    case MODE_DOSSIER: full = dossier_input(edge); break;
    case MODE_TALE:    full = night_input(edge); break;
    case MODE_CARD:    full = card_input(edge, quit); break;
    case MODE_WORLDMAP: full = wmap_input(edge); break;
    default:           full = pause_input(edge, quit); break;
    }
    if ((g_mode == MODE_MAP) && (was != MODE_MAP)) { camera_to_leader(); }
    return full;
}
