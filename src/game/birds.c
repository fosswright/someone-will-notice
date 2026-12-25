/* birds -- they know where the water is.
 *
 * Nobody tells a castaway where to drink, and a pointer on the screen is not
 * this game's way. So the island shows it: while the leader wants
 * water, a few birds cross overhead every little while, going the way he
 * would have to walk to the nearest seep that is still fresh. Birds stand
 * about a fresh seep, so from a distance it looks alive. Nothing here is
 * simulated or saved. */

#include <stdio.h>

#include "conn.h"
#include "font.h"
#include "firstday.h"
#include "game.h"
#include "path.h"
#include "tiles.h"
#include "sprite_ids.h"
#include "worldgen.h"

#define FLOCK_EVERY_MS 9000u    /* TUNE: from one flight to the next */
#define FLOCK_FIRST_MS 1500u    /* TUNE: the first, soon after waking */
#define FLOCK_SPEED    150      /* TUNE: px a second */
#define FLOCK_PATH     640      /* px flown: across the screen */
#define FLOCK_AHEAD    14       /* TUNE: how far along the walk they aim */
#define WANT_PCT       50       /* TUNE: thirst under which they show again */
#define FLAP_MS        110u

static uint64_t s_next_ms;      /* when the next flight starts; 0 = none due */
static uint64_t s_from_ms;      /* when this one did; 0 = none in the air */
static int      s_dx;           /* its heading, 256 = one whole */
static int      s_dy;
static path_t   s_path;

void birds_reset(void)
{
    s_next_ms = 0u;
    s_from_ms = 0u;
}

/* Does he want water, and is it for the player to find it? */
static int water_wanted(void)
{
    const pawn_t *pw;

    if ((g_sim.leader < 0) || (g_sim.run_over != (uint8_t)SIM_RUN_ON)) { return 0; }
    pw = &g_sim.pawn[g_sim.leader];
    if ((pw->alive == 0u) || (pw->need_act != (uint8_t)NEED_ACT_NONE)) { return 0; }
    return (firstday_goal() == 0) ||
           (sim_need_pct(&g_sim, g_sim.leader, NEED_THIRST) < WANT_PCT);
}

static int tile_gap(int a, int b)
{
    int dc = (a % WORLD_W) - (b % WORLD_W);
    int dr = (a / WORLD_W) - (b / WORLD_W);

    return ((dc < 0) ? -dc : dc) + ((dr < 0) ? -dr : dr);
}

/* The heading of the walk to the nearest fresh seep he can reach: along the
 * path, not straight at it, or they would lead him into a creek. 0 = none,
 * or he is already there. */
static int find_heading(void)
{
    int from = (int)g_sim.pawn[g_sim.leader].tile;
    int best = -1;
    int aim;
    int dx;
    int dy;
    int len = 1;
    int k;

    for (k = 0; k < (int)g_world.seep_n; ++k) {
        int t = (int)g_world.seep[k];

        if (!sim_seep_drinkable(&g_world, k) || !conn_reachable(from, t)) { continue; }
        if ((best < 0) || (tile_gap(from, t) < tile_gap(from, best))) { best = t; }
    }
    if ((best < 0) || (tile_gap(from, best) <= 2)) { return 0; }
    if (!path_find(&g_world, from, best, &s_path) || (s_path.len < 1)) { return 0; }
    aim = (int)s_path.step[((s_path.len - 1) < FLOCK_AHEAD) ? (s_path.len - 1) : FLOCK_AHEAD];
    dx = (aim % WORLD_W) - (from % WORLD_W);
    dy = (aim / WORLD_W) - (from / WORLD_W);
    if ((dx == 0) && (dy == 0)) { return 0; }
    while ((len * len) < ((dx * dx) + (dy * dy))) { len++; }
    s_dx = (dx * 256) / len;
    s_dy = (dy * 256) / len;
    return 1;
}

/* Once a frame. True when the scene has to be drawn again. */
int birds_frame(void)
{
    if ((s_from_ms != 0u) &&
        (((g_now_ms - s_from_ms) * (uint64_t)FLOCK_SPEED) / 1000u > (uint64_t)FLOCK_PATH)) {
        s_from_ms = 0u;
        s_next_ms = g_now_ms + FLOCK_EVERY_MS;
        return 1;
    }
    if (s_from_ms != 0u) { return 1; }
    if ((g_mode != MODE_MAP) || (water_wanted() == 0)) { return 0; }
    if (s_next_ms == 0u) { s_next_ms = g_now_ms + FLOCK_FIRST_MS; }
    if (g_now_ms < s_next_ms) { return 0; }
    s_next_ms = g_now_ms + FLOCK_EVERY_MS;
    if (conn_stale() || (find_heading() == 0)) { return 0; }
    s_from_ms = g_now_ms;
    (void)printf("birds: over at tick %u heading %d,%d\n", (unsigned)g_sim.tick, s_dx, s_dy);
    return 1;
}

#define DOT 3   /* px */

/* A dot of a bird, `along` its heading and `out` along a wing, from its
 * middle. `grow` widens it: the dark edge is the whole bird drawn first, a
 * little larger, or a pale bird is lost over pale sand. */
static void bird_dot(fb_t *fb, int x, int y, int along, int out, int grow, uint32_t c)
{
    int flat = ((s_dx < 0) ? -s_dx : s_dx) > ((s_dy < 0) ? -s_dy : s_dy);
    int bx   = x + (DOT * ((flat != 0) ? ((s_dx > 0) ? along : -along) : out));
    int by   = y + (DOT * ((flat != 0) ? out : ((s_dy > 0) ? along : -along)));

    fill_rect(fb, bx - grow, by - grow, DOT + (grow * 2), DOT + (grow * 2), c);
}

/* One bird from above: a shallow V, its wings trailing back to grey tips. It
 * has no tail to speak of; with one, and straight wings, three gulls were
 * three white crosses going over. */
static void draw_bird(fb_t *fb, int x, int y, int folded, uint32_t c, uint32_t tip,
                      uint32_t edge)
{
    static const int SWEEP[2][5] = { { 1, 0, 0, -1, -2 }, { 1, 0, -1, -2, -2 } };
    int span = (folded != 0) ? 3 : 4;
    int pass;

    for (pass = 0; pass < 2; ++pass) {
        int grow = (pass == 0) ? 2 : 0;
        int k;

        bird_dot(fb, x, y, 0, 0, grow, (pass == 0) ? edge : c);
        for (k = 0; k <= span; ++k) {
            uint32_t ink = (pass == 0) ? edge : ((k == span) ? tip : c);

            bird_dot(fb, x, y, SWEEP[folded][k], k, grow, ink);
            bird_dot(fb, x, y, SWEEP[folded][k], -k, grow, ink);
        }
    }
}

/* A bird standing at the water, side on, dipping to drink now and then: the
 * dark edge first, as for one in the air. */
static void draw_bird_standing(fb_t *fb, int x, int y, int down, uint32_t c, uint32_t dark)
{
    static const char *const UP[7]  = { ".....cc.", ".....ccd", ".....c..", ".cccccc.",
                                        "ddcccc..", "..cc....", "..d.d..." };
    static const char *const DIP[7] = { "........", "........", "dd......", ".ccccc..",
                                        "..cccccc", "..cc..cc", "..d.d..d" };
    const char *const *art = (down != 0) ? DIP : UP;
    int dot = (g_scale > 1) ? 3 : 2;
    int pass;

    for (pass = 0; pass < 2; ++pass) {
        int row;

        for (row = 0; row < 7; ++row) {
            int col;

            for (col = 0; col < 8; ++col) {
                if (art[row][col] == '.') { continue; }
                if (pass == 0) {
                    fill_rect(fb, x + (col * dot) - 1, y + (row * dot) - 1, dot + 2, dot + 2, dark);
                } else {
                    fill_rect(fb, x + (col * dot), y + (row * dot), dot, dot,
                              (art[row][col] == 'c') ? c : dark);
                }
            }
        }
    }
}

static void draw_at_seeps(fb_t *fb, uint32_t c, uint32_t dark)
{
    int cell = TILE_W * g_scale;
    int k;

    for (k = 0; k < (int)g_world.seep_n; ++k) {
        int t   = (int)g_world.seep[k];
        int col = t % WORLD_W;
        int row = t / WORLD_W;
        int beat;

        if ((col < g_vx) || (row < g_vy) || (col >= (g_vx + vis_w_draw())) ||
            (row >= (g_vy + vis_h_draw()))) { continue; }
        /* Only what someone can see now: a remembered seep keeps no birds.
         * They are off when anybody comes near. */
        if (!sim_seep_drinkable(&g_world, k) || (world_seen_now(t) == 0)) { continue; }
        if ((g_sim.leader >= 0) && (tile_gap(t, (int)g_sim.pawn[g_sim.leader].tile) <= 3)) {
            continue;
        }
        beat = (int)((g_now_ms / 700u) + (uint64_t)(k * 3));
        draw_bird_standing(fb, cell_px(col) - ((cell * 3) / 4), cell_py(row) - (cell / 8),
                           ((beat % 5) == 0) ? 1 : 0, c, dark);
        draw_bird_standing(fb, cell_px(col) + ((cell * 7) / 8), cell_py(row) + (cell / 3),
                           (((beat + 2) % 4) == 0) ? 1 : 0, c, dark);
    }
}

void birds_draw(fb_t *fb)
{
    /* the three fly in a loose arrow: along, across, in px */
    static const int AT[3][2] = { { 0, 0 }, { -34, 30 }, { -44, -26 } };
    uint32_t back = tiles_pal_colour(PAL_BONE);
    uint32_t dark = tiles_pal_colour(PAL_STONE1);
    int      flown;
    int      x0;
    int      y0;
    int      k;

    draw_at_seeps(fb, back, dark);
    if ((s_from_ms == 0u) || (g_sim.leader < 0)) { return; }
    flown = (int)(((g_now_ms - s_from_ms) * (uint64_t)FLOCK_SPEED) / 1000u) - (FLOCK_PATH / 4);
    x0 = cell_px((int)g_sim.pawn[g_sim.leader].tile % WORLD_W);
    y0 = cell_py((int)g_sim.pawn[g_sim.leader].tile / WORLD_W) - 24;
    for (k = 0; k < 3; ++k) {
        int along  = flown + AT[k][0];
        int x      = x0 + (((along * s_dx) - (AT[k][1] * s_dy)) / 256);
        int y      = y0 + (((along * s_dy) + (AT[k][1] * s_dx)) / 256);
        int folded = (int)(((g_now_ms / FLAP_MS) + (uint64_t)k) % 5u) >= 3;

        if ((x < 18) || (y < 18) || (x >= (fb->w - 18)) || (y >= (fb->h - 18))) { continue; }
        draw_bird(fb, x, y, folded, back, tiles_pal_colour(PAL_STONE4), dark);
    }
}
