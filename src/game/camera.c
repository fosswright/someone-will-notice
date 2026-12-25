/* The camera: view origin, zoom, and the world-to-screen mapping. The origin
 * is tracked in source pixels so the view scrolls smoothly with the leader's
 * slide; g_vx/g_vy are its whole-tile floor, used for culling. The field
 * arithmetic lives in core/view.c where tests can reach it. */

#include "game.h"
#include "tiles.h"
#include "view.h"

int g_scale = ZOOM_FAR;
int g_vpx;
int g_vpy;
int g_vx;
int g_vy;
int g_dev_look = -1;
int g_dev_follow = -1;

/* Every cell's position goes through here, several times a cell, so the
 * field is worked out once per zoom. */
static view_field_t field_now(void)
{
    static view_field_t f;
    static int          f_scale = -1;

    if (f_scale != g_scale) {
        view_field(SCREEN_COLS * TILE_W, SCREEN_ROWS * TILE_H, TILE_W, TILE_H,
                   g_scale, 0, &f);
        f_scale = g_scale;
    }
    return f;
}

int vis_w(void)      { return field_now().cols; }
int vis_h(void)      { return field_now().rows; }
int vis_w_draw(void) { return field_now().draw_cols; }
int vis_h_draw(void) { return vis_h() + 1; }

/* The panel's width in source pixels, a cut last cell included. */
int view_src_w(void) { return ((SCREEN_COLS * TILE_W) + g_scale - 1) / g_scale; }

int view_x0(void) { return field_now().x0; }
int view_y0(void) { return field_now().y0; }

/* Every positional draw goes through these two. */
int cell_px(int col)
{
    return view_x0() + (((col * TILE_W) - g_vpx) * g_scale);
}

int cell_py(int row)
{
    return view_y0() + (((row * TILE_H) - g_vpy) * g_scale);
}

/* The deadzone's distance from the view edge, in tiles: MARGIN near, and a
 * share of the view when zoomed out, so the leader sits in the middle band
 * there too rather than wherever the near view left him. */
static int dead_tiles(int span_tiles)
{
    int d = (span_tiles * DEAD_SHARE_PCT) / 100;

    return (d > MARGIN) ? d : MARGIN;
}

/* Edge-scroll with a deadzone; the view stays inside the world (the world
 * has a margin of unwalkable terrain for tall sprites). */
void view_follow_px(int px, int py)
{
    int max_x  = (WORLD_W * TILE_W) - view_src_w();
    int max_y  = (WORLD_H - vis_h()) * TILE_H;
    int dead_x = dead_tiles(vis_w()) * TILE_W;
    int dead_y = dead_tiles(vis_h()) * TILE_H;

    g_vpx = view_follow_axis(g_vpx, px, view_src_w(), dead_x, 0, max_x);
    g_vpy = view_follow_axis(g_vpy, py, vis_h() * TILE_H, dead_y, 0, max_y);
    /* Floor, not truncation, in case the origin is ever negative. */
    g_vx = (g_vpx >= 0) ? (g_vpx / TILE_W) : (-((-g_vpx + TILE_W - 1) / TILE_W));
    g_vy = (g_vpy >= 0) ? (g_vpy / TILE_H) : (-((-g_vpy + TILE_H - 1) / TILE_H));
}

void view_follow(int col, int row)
{
    view_follow_px(col * TILE_W, row * TILE_H);
}

/* Whom the camera follows: the leader, or --dev-follow's pawn while it
 * exists (a dev aid for looking at the colonists' art). */
static int camera_pawn(void)
{
    if ((g_dev_follow >= 0) && (g_dev_follow < g_sim.pawn_n)) { return g_dev_follow; }
    return g_sim.leader;
}

/* Put the leader in the middle of the view (a zoom change): the deadzone
 * then holds him there instead of wherever the old zoom left him. */
void camera_centre_leader(void)
{
    int32_t tile;

    if (g_sim.leader < 0) { return; }
    tile = (g_dev_look >= 0) ? (int32_t)g_dev_look : g_sim.pawn[camera_pawn()].tile;
    g_vpx = ((((int)tile % WORLD_W) * TILE_W) + (TILE_W / 2)) - (view_src_w() / 2);
    g_vpy = ((((int)tile / WORLD_W) * TILE_H) + (TILE_H / 2)) - ((vis_h() * TILE_H) / 2);
    camera_to_leader();
}

/* Follow the leader's drawn body, not his logical tile, which jumps ahead
 * at the start of each step. */
void camera_to_leader(void)
{
    int32_t tile;
    int     ox = 0;
    int     oy = 0;

    if (g_sim.leader < 0) { return; }
    tile = g_sim.pawn[camera_pawn()].tile;
    if (g_dev_look >= 0) {
        /* A dev shot's camera stays centred on its tile, at either zoom. */
        g_vpx = ((g_dev_look % WORLD_W) * TILE_W) + (TILE_W / 2) - (view_src_w() / 2);
        g_vpy = ((g_dev_look / WORLD_W) * TILE_H) + (TILE_H / 2) - ((vis_h() * TILE_H) / 2);
        view_follow_px(g_vpx + (view_src_w() / 2), g_vpy + ((vis_h() * TILE_H) / 2));
        return;
    }
    pawn_slide(camera_pawn(), &ox, &oy);
    /* pawn_slide answers in screen pixels; one source pixel is g_scale. */
    view_follow_px((((int)tile % WORLD_W) * TILE_W) + (ox / g_scale),
                   (((int)tile / WORLD_W) * TILE_H) + (oy / g_scale));
}

/* A NEW GAME OPENS CLOSE, so he is seen before the island is, and stands back
 * once he has taken a few steps. L1 meanwhile is the player's own choice. */
#define OPENING_STEPS 3   /* TUNE: tiles from where he woke */

#define OPENING_OVER   (-1)
#define OPENING_UNLED  (-2)   /* nobody leads before the first tick */

static int32_t s_woke_at = OPENING_OVER;

void opening_view(int on)
{
    s_woke_at = OPENING_OVER;
    if ((on == 0) || (g_dev_look >= 0)) { return; }
    s_woke_at = OPENING_UNLED;
    g_scale   = ZOOM_NEAR;
}

int opening_frame(void)
{
    int dc;
    int dr;

    if ((s_woke_at == OPENING_OVER) || (g_sim.leader < 0)) { return 0; }
    if (s_woke_at == OPENING_UNLED) {
        s_woke_at = g_sim.pawn[g_sim.leader].tile;
        camera_centre_leader();
        return 1;
    }
    dc = ((int)g_sim.pawn[g_sim.leader].tile % WORLD_W) - ((int)s_woke_at % WORLD_W);
    dr = ((int)g_sim.pawn[g_sim.leader].tile / WORLD_W) - ((int)s_woke_at / WORLD_W);
    if ((dc < OPENING_STEPS) && (dc > -OPENING_STEPS) &&
        (dr < OPENING_STEPS) && (dr > -OPENING_STEPS)) { return 0; }
    s_woke_at = OPENING_OVER;
    g_scale   = ZOOM_FAR;
    camera_centre_leader();
    return 1;
}
