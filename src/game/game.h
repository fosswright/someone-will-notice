#ifndef TW_GAME_H
#define TW_GAME_H

/* Shared state and entry points of the game layer (src/game). Not isolated:
 * this code draws and reads buttons, the sim in src/sim does neither.
 *
 *   state.c       the globals below, and say()
 *   camera.c      view origin, zoom, world<->screen mapping
 *   draw_world.c  terrain, props, regions, pawns (the scene)
 *   draw_ui.c     cursor, selection, face mark, menus over the map, action bar
 *   menus.c       the verb menus: what they offer and what choosing does
 *   screens.c     full-screen modes: title, cards (waking/endure/fall), roles,
 *                 chronicle, dossier, pause
 *   text.c        placeholder filling for the string table (text_table.h,
 *                 generated from the text table by tools/text2c.py)
 *   input.c       per-mode button handling and the mode dispatcher
 *   main.c        the frame loop, seed, CLI */

#include <stddef.h>
#include <stdint.h>

#include "menu.h"
#include "platform.h"
#include "sim.h"
#include "world.h"

#define REPEAT_DELAY 250     /* cursor key repeat, ms */
#define REPEAT_RATE  60
#define HUD_H        8       /* debug readout, 1x font */
#define BAR_H        34      /* message line: a 26 px plate 8 px off the bottom */
#define MARGIN       4       /* camera deadzone from the view edge, tiles */
#define DEAD_SHARE_PCT 38    /* TUNE: ...or this share of the view, if wider */
#define TICK_US      50000u  /* 20 sim ticks per second */
#define SAVE_PATH    "save.dat"
#define CHRON_PATH   "chronicle.bin"
#define SETTINGS_PATH "settings.txt"

/* Modes. Each has an input handler in dispatch_mode() and a draw path in
 * draw_current_screen(). */
enum {
    MODE_MAP = 0,   /* driving the leader */
    MODE_DRAG,      /* designation cursor, dragging a rectangle */
    MODE_VERB,      /* verb menu: leader's (g_verb_tile >= 0) or cursor's */
    MODE_ROLES,
    MODE_PAUSE,
    MODE_CHRON,
    MODE_DOSSIER,
    MODE_COLONY,    /* colony-wide orders */
    MODE_TALE,      /* sitting up with somebody at the fire (night.c) */
    MODE_CARD,      /* a text card: waking, endure, fall (ui_show_card) */
    MODE_WORLDMAP   /* the chart: the overworld (src/game/worldmap.c) */
};

/* What run() returns, and what a handler may put in *quit. */
enum { RUN_QUIT = 1, RUN_TO_TITLE = 2 };

/* Message-line priorities for ui_message: a message is not replaced by a
 * lower-priority one while it is still showing. */
enum { MSG_PRI_INFO = 0, MSG_PRI_SHOUT = 1, MSG_PRI_ANSWER = 2, MSG_PRI_CRITICAL = 3 };

typedef struct {
    int      col;
    int      row;
    rect_t   dirty[2];
    int      n_dirty;
    int      prev_col;
    int      prev_row;
    uint64_t next_move;
    long     moves;
    uint32_t last_held;
} cursor_t;

/* --- state.c --- */
extern world_t     g_world;
extern sim_t       g_sim;
extern int         g_speed;        /* ticks per interval: 1, 2, 4 for the player */
extern uint64_t    g_speed_fell_ms;
extern int         g_speed_max;    /* the X cycle's ceiling; 4 unless
                                     * --dev-fast-forward lifted it (no key does) */
extern int         g_speed_uncapped; /* --dev-uncapped: no first-day 2x cap */
extern int         g_mode;
extern int         g_anchor_col;   /* drag anchor */
extern int         g_anchor_row;
extern menu_t      g_verb;
extern int32_t     g_verb_tile;    /* the leader's menu target, -1 = cursor's menu */
extern menu_t      g_pause;
extern int         g_pawn_sel;     /* roles / dossier */
extern int         g_role_sel;
extern uint32_t    g_generation;   /* save generation */
extern uint64_t    g_now_ms;       /* this frame's clock */
extern const char *g_msg;          /* transient message line */
extern uint64_t    g_msg_until_ms;

extern int         g_msg_pri;

extern int g_dev_hud;   /* --dev-hud: the whole HUD from made-up readings */
void say(const char *text);        /* the answer to a press: MSG_PRI_ANSWER for 4 s */
/* Show `text` (copied) on the message line for `frames` frames. Ignored if a
 * higher-priority message is still up. MSG_PRI_CRITICAL draws in alarm colour. */
void ui_message(const char *text, int frames, int priority);

/* --- camera.c --- */
/* Zoom, as g_scale: a cell is TILE_W * g_scale px. Every run starts far
 * out; L1 toggles. */
#define ZOOM_FAR  2                /* 16 px cells, 40 x 30 of them */
#define ZOOM_NEAR 6                /* 48 px cells */
void opening_view(int on);     /* a new game opens near ... */
int  opening_frame(void);      /* ... until he has walked: 1 when it stood back */
extern int g_scale;
extern int g_vpx;                  /* view origin in source pixels */
extern int g_vpy;
extern int g_vx;                   /* ... and in whole tiles (floor) */
extern int g_vy;

int  vis_w(void);
int  vis_h(void);
int  vis_w_draw(void);             /* with the cut tiles at the edges */
int  vis_h_draw(void);
int  view_src_w(void);             /* the panel's width in source pixels */
int  view_x0(void);
int  view_y0(void);
int  cell_px(int col);
int  cell_py(int row);
void view_follow(int col, int row);
void view_follow_px(int px, int py);
void camera_to_leader(void);
extern int g_dev_follow; /* --dev-follow: the pawn the camera follows, or -1 */
extern int g_dev_look;   /* --dev-look: the tile the camera is pinned on, or -1 */
void camera_centre_leader(void);

/* --- draw_world.c --- */
int  world_art_load(void);         /* sprites + palettes; 0 = refuse to start */
void fill_rect(fb_t *fb, int x0, int y0, int w, int h, uint32_t colour);
void draw_needs(fb_t *fb);   /* the leader's needs, top right, when they want seeing */
/* Once a frame, before the draw: which needs the HUD shows. Returns 1
 * when that changed, so the frame is redrawn in full. */
int  ui_needs_step(void);
/* A bit per NEED_* the HUD is drawing bright now (low or falling), for --dev-where's status line. */
unsigned ui_needs_mask(void);
void draw_work_bars(fb_t *fb);   /* progress over every tile being worked */
void draw_stipple(fb_t *fb, int col, int row, uint32_t colour);
void draw_cell(fb_t *fb, int col, int row);
void draw_scene(fb_t *fb);
/* --debug-weather WINDY|CALM|ORDINARY: the scene draws that day's look
 * whatever the day is (pictures only; the sim still has its own day).
 * 0 = a bad name. */
int  draw_weather_args(int argc, char **argv);
void pawn_slide(int i, int *ox, int *oy);
void world_splash_at(int32_t tile);  /* SEV_SPLASH: ring of spray at his feet */
int  world_pawn_icon(int i);         /* sprite over pawn i's head, or -1 */
uint32_t scene_anim_key(void);     /* see draw_world.c: redraw when it changes */

/* --- draw_ui.c --- */
void draw_cursor_cell(fb_t *fb, int col, int row);
void draw_action_bar(fb_t *fb);
/* The action bar's line, and a second line under it (or NULL) in `*sub`. */
const char *action_bar_text(const char **sub);
void draw_world_view(fb_t *fb, const cursor_t *cur);
int  draw_tide_gauge(fb_t *fb);   /* top left; the plate's bottom y, or 0 */

/* --- menus.c --- */
rect_t sel_rect(int cur_col, int cur_row);
int    sel_pawn(int cur_col, int cur_row);
void   build_leader_menu(int32_t tile);
const char *way_to(int32_t from, int32_t to);   /* "NORTH", "SOUTHEAST" ... */
int    camp_ground(int32_t tile);    /* CAMP_* for open ground once a camp may be begun, else -1 */
void   build_colony_menu(void);
void   build_verb_menu(int cur_col, int cur_row);
void   apply_verb(int cur_col, int cur_row);
void   apply_leader_verb(const char *verb, cursor_t *cur);
int    apply_colony_verb(const char *verb);   /* 1: the menu stays open */
int    colony_menu_back(void);                /* 1: B went back a level */

/* --- screens.c --- */
/* THE CHOOSE-A-LANDING TOGGLE, AS A SECOND WAY IN RATHER THAN A SWITCH ON THE FIRST.
 * NEW drops the colony where the sea puts it; CHOOSE opens the chart first and
 * lands them where the player says. A separate entry rather than a left/right
 * toggle because the title is read at arm's length and a toggle with two
 * states is a line the player has to read twice to find out what it will do. */
enum { TITLE_NONE = -1, TITLE_NEW = 0, TITLE_CHOOSE, TITLE_SEED, TITLE_CONTINUE,
       TITLE_QUIT };
int  world_seen_now(int tile);     /* a living, waking colonist has it in sight */
void draw_world_forget(void);      /* another island: drop what was worked out from the last */
void title_open(int have_seed);             /* re-reads whether a save exists */
int  title_input(uint32_t edge);
void title_say(const char *note);      /* a line under the title's menu */   /* TITLE_* chosen this frame, or TITLE_NONE */
void draw_title(fb_t *fb, uint32_t seed, int have_seed);

/* The seed entry screen, reached from the title. The digits start at `seed`;
 * A confirms, B gives up and takes a random one. */
enum { SEED_NONE = 0, SEED_OK, SEED_CANCEL };
void seed_entry_open(uint32_t seed);
int  seed_entry_input(uint32_t edge, uint32_t *seed);   /* *seed set on SEED_OK */
void draw_seed_entry(fb_t *fb);
/* Open a text card (CARD_* from text_table.h) over whatever mode is current.
 * {N} = living colonists, {LEADER} = the leader's name, filled at draw time.
 * A dismisses: waking and endure return to the map, a fall card to the title. */
void ui_show_card(int card_id);
void settings_load(void);   /* MUSIC OFF, as it was left */
void ui_show_loss(int dead, int heir);   /* the leader died and `heir` leads: whose hands these are now */
void ui_set_seed(uint32_t seed);   /* shown small on the waking card */
void ui_debug_shout(void);         /* --debug-card SHOUT, for screenshots */
#define UI_DEBUG_SHOUT (-2)
int  ui_sim_frozen(void);          /* nonzero while the sim should not tick */
int  card_input(uint32_t edge, int *quit);
void draw_card(fb_t *fb, const cursor_t *cur);
/* The card for somebody other than the leader: `heard` 0 is learned at dawn. */
void ui_show_companion(int dead, int heard);

/* night.c: sitting up at the fire */
void night_reset(void);
int  season_turn(void);                /* what the season has done to the grass (draw_world.c) */
int  night_company(void);              /* somebody up who would talk, or -1 */
int  night_sleepers(void);             /* somebody asleep at his fire */
int  night_offers(const char *item[], int cap);
int  night_sit(const char *verb);      /* 1 = it was one of the offers, and is done */
int  night_input(uint32_t edge);
void night_draw(fb_t *fb);
int  night_frame(void);
/* Pawn `i` seated at a fire, feet at y + 16 * scale, facing right or left. */
void draw_seated(fb_t *fb, int i, int x, int y, int scale, int right);
/* The same, standing and facing the player. */
void draw_standing(fb_t *fb, int i, int x, int y, int scale);
void draw_pause(fb_t *fb);             /* pause menu and the help lines */
void draw_current_screen(fb_t *fb, const cursor_t *cur);
void chron_view_refresh(void);
void chron_view_refresh_path(const char *path);
int  chron_view_count(void);
/* what the person behind `ref` remembers, for their page; oldest first */
void memory_gather(const char *path, int ref);
int  memory_count(void);
const chron_event_t *memory_row(int i);
int  chron_view_top(void);      /* the first row on the page */
const chron_event_t *chron_view_row(int i);
/* Is this event drawn at all (first finds only for EV_DISCOVERED), and its sentence. */
int  chron_event_told(const chron_event_t *ev);
void chron_event_line(const chron_event_t *ev, char *buf, size_t cap);
int  roles_mode_input(uint32_t edge);
void dossier_open(void);   /* SELECT: the people pages, how somebody is first */
void roles_open(void);   /* before entering the select menu: never opens on an unfound pawn */
int  chron_input(uint32_t edge);
int  dossier_input(uint32_t edge);
int  pause_input(uint32_t edge, int *quit);
void open_pause_menu(void);

/* --- birds.c --- */
void birds_reset(void);            /* another island, or a loaded game */
int  birds_frame(void);            /* once a frame; 1 = redraw */
void birds_draw(fb_t *fb);

/* --- keys.c --- */
const char *keys_text(const char *hint);   /* button names as this machine has them */

/* --- text.c --- */
/* Fills {NAME} (first occurrence `name`, second `name2`), {LEADER} and {N}.
 * Returns the length written; always terminates. */
size_t text_fill(char *out, size_t cap, const char *tmpl, const char *name,
                 const char *name2, const char *leader, int n);
void   text_pawn_name(int pawn, char *buf, size_t cap);
int    text_alive_count(void);

/* --- input.c --- */
int global_keys(uint32_t edge);   /* buttons live in every mode (X speed) */
int dispatch_mode(cursor_t *cur, uint32_t edge, uint32_t held, uint64_t now_ms,
                  int *quit);

#endif /* TW_GAME_H */
