/* The scene: terrain, props, regions and pawns, drawn row by row so things
 * that stand up (trees, people) occlude correctly. */

#include <stdio.h>
#include <string.h>

#include "game.h"
#include "look.h"
#include "art.h"
#include "tiles.h"
#include "view.h"
#include "flood.h"
#include "tide.h"   /* where the water stood at the colony's mark */
#include "worldgen.h"   /* TW_LEVEE_R: the bank the same width worldgen raised */

#define FOG_COLOUR      UI_SCREEN   /* the pages' ink: not yet drawn, not a hole */
#define REGION_LINE_PX  2            /* TUNE: a region's line close up; 1 far off */
#define REGION_ROPE_C   UI_ROPE
#define REGION_REFUGE_C UI_REFUGE
#define REGION_PEG_C    UI_PEG
#define REGION_DARK_C   UI_MARK_DARK /* under each line */

#define WORK_SWING_MS   300u   /* TUNE: tool up / tool down, each */
#define GLINT_MS        180u   /* TUNE: water glint shimmer step */
#define SPLASH_FRAME_MS 110u   /* TUNE: one frame of the splash */
#define SPLASH_FRAMES   3u     /* SPR_SPLASH_A .. _C */
#define SPLASH_MAX      8      /* TUNE: splashes drawn at once */
#define WET_SHALLOW_LEVEL 4    /* TUNE: wet tint of water you can stand in (of 6) */
#define WET_SAND_MOISTURE 5u   /* TUNE: moisture (of 8) that still shines */
/* The people's clocks, all whole multiples of
 * one quantum so scene_anim_key redraws on it and on nothing finer. */
#define PEOPLE_Q_MS     60u                    /* the quantum */
#define WORK_WINDUP_Q   3u                     /* TUNE: 180 ms, the tool going back */
#define WORK_STRIKE_Q   1u                     /* TUNE: 60 ms, the blow */
#define WORK_SETTLE_Q   2u                     /* TUNE: 120 ms, the recoil */
#define WORK_PAUSE_Q    4u                     /* TUNE: 240 ms, held before the next */
#define WORK_CYCLE_Q    (WORK_WINDUP_Q + WORK_STRIKE_Q + WORK_SETTLE_Q + WORK_PAUSE_Q)
#define IDLE_BEAT_MS    (PEOPLE_Q_MS * 10u)    /* TUNE: 600 ms, one breath in or out */
#define POSE_FRAME_MS   (PEOPLE_Q_MS * 12u)    /* TUNE: 720 ms, a bite, a scoop, a hand */
#define SLEEP_BREATH_MS (PEOPLE_Q_MS * 13u)    /* TUNE: 780 ms, a sleeper's breath */

/* Figure facing, in the atlas's order (sprite_ids.h). */
enum { FIG_D = 0, FIG_U, FIG_L, FIG_R };

/* Appearance, derived from the pawn's entity id, the seed and what it is
 * doing this frame; never stored. */
typedef struct {
    int      base;      /* the body's lower cell */
    int      top;       /* its upper cell; -1 lying down (asleep) */
    unsigned variant;   /* palette variant */
    int      staff;     /* the leader's stick: the cell matching `top` (`base`
                         * asleep); -1 for everyone else */
    int      staff_back;/* the stick goes behind the figure (facing right) */
    int      head;      /* the row of the 32 his hair starts on, for a load */
} pawn_look_t;

static int splash_showing(void);   /* a splash ring is on screen this frame */
static int wx_still(void);         /* the day's water stands glassy */
static void draw_surface(fb_t *fb, int px0, int py0, int spr, int ss, int col, int row);

/* One symbol per stockpile/refuge region, at the member tile nearest its
 * centroid. Rebuilt once per scene. */
static uint8_t g_region_seen[WORLD_CELLS];
static uint8_t g_region_anchor[WORLD_CELLS];
static int32_t g_region_members[WORLD_CELLS];

int world_art_load(void)
{
    int n_spr = tiles_sprites_load("assets/sprites16.bin");

    if (n_spr < SPR_COUNT) {
        (void)printf("notice: assets/sprites16.bin missing or short "
                     "(%d sprites, need %d) -- refusing to start\n",
                     n_spr, SPR_COUNT);
        return 0;
    }
    if (tiles_sprites_look_variants(LOOK_VARIANTS) == 0) {
        (void)printf("notice: the atlas has fewer colonist looks than "
                     "LOOK_VARIANTS -- the colony will be uniform\n");
    }
    tiles_sprites_ramps_build();
    /* LAST, because it is derived from the ramps above. */
    tiles_sprites_night_build();
    return 1;
}

/* Clipped once, then plain row fills. */
void fill_rect(fb_t *fb, int x0, int y0, int w, int h, uint32_t colour)
{
    int xa = (x0 < 0) ? 0 : x0;
    int xb = ((x0 + w) > fb->w) ? fb->w : (x0 + w);
    int ya = (y0 < 0) ? 0 : y0;
    int yb = ((y0 + h) > fb->h) ? fb->h : (y0 + h);
    int y;

    for (y = ya; y < yb; ++y) {
        uint32_t *row = fb->pixels + (y * fb->pitch);
        int       x;

        for (x = xa; x < xb; ++x) { row[x] = colour; }
    }
}

static int region_collect(int start, uint8_t d)
{
    int head = 0;
    int n    = 0;

    g_region_members[n++] = (int32_t)start;
    g_region_seen[start]  = 1u;
    while (head < n) {
        int idx = (int)g_region_members[head++];
        int col = idx % (int)WORLD_W;
        int row = idx / (int)WORLD_W;
        int k;
        static const int DC[4] = {  0,  0, -1,  1 };
        static const int DR[4] = { -1,  1,  0,  0 };

        for (k = 0; k < 4; ++k) {
            int nc = col + DC[k];
            int nr = row + DR[k];
            int ni;

            if ((nc < 0) || (nc >= (int)WORLD_W)) { continue; }
            if ((nr < 0) || (nr >= (int)WORLD_H)) { continue; }
            ni = world_idx(nc, nr);
            if (g_region_seen[ni] != 0u)        { continue; }
            if (g_world.desig[ni] != d)         { continue; }
            g_region_seen[ni] = 1u;
            g_region_members[n++] = (int32_t)ni;
        }
    }
    return n;
}

static void region_anchors_rebuild(void)
{
    int i;

    (void)memset(g_region_seen, 0, sizeof g_region_seen);
    (void)memset(g_region_anchor, 0, sizeof g_region_anchor);
    for (i = 0; i < WORLD_CELLS; ++i) {
        uint8_t d = g_world.desig[i];
        int  n;
        int  j;
        long sx = 0;
        long sy = 0;
        long cx;
        long cy;
        long bestd = -1;
        int  best  = -1;

        if ((d != (uint8_t)DESIG_STOCK) && (d != (uint8_t)DESIG_REFUGE)) {
            continue;
        }
        if (g_region_seen[i] != 0u) { continue; }
        n = region_collect(i, d);
        for (j = 0; j < n; ++j) {
            sx += (long)(g_region_members[j] % (int32_t)WORLD_W);
            sy += (long)(g_region_members[j] / (int32_t)WORLD_W);
        }
        /* ROUNDED, not truncated: a two-tile region truncating lands on the
         * first tile rather than between them, which biases every even-sized
         * region one tile up and left. */
        cx = ((sx * 2) + (long)n) / ((long)n * 2);
        cy = ((sy * 2) + (long)n) / ((long)n * 2);
        for (j = 0; j < n; ++j) {
            long dx = (long)(g_region_members[j] % (int32_t)WORLD_W) - cx;
            long dy = (long)(g_region_members[j] / (int32_t)WORLD_W) - cy;
            long dd = (dx * dx) + (dy * dy);

            /* STRICTLY LESS: ties keep the earlier member, which is the lowest
             * tile index because the flood appends in index order from a
             * lowest-index start. */
            if ((bestd < 0) || (dd < bestd)) { bestd = dd; best = j; }
        }
        if (best >= 0) { g_region_anchor[g_region_members[best]] = 1u; }
    }
}

static int region_same(int col, int row, uint8_t d)
{
    if ((col < 0) || (col >= (int)WORLD_W)) { return 0; }
    if ((row < 0) || (row >= (int)WORLD_H)) { return 0; }
    return (g_world.desig[world_idx(col, row)] == d) ? 1 : 0;
}

/* One mark's bar, pale over dark, along the outer side d (N E S W) of a cell,
 * from `at` for `len` px. The dark is what shows it on sand by day, and it lies
 * below or right of the pale, away from the light. */
static void region_bar(fb_t *fb, int px0, int py0, int d, int at, int len, uint32_t c)
{
    int side = TILE_W * g_scale;
    int t    = (g_scale > ZOOM_FAR) ? REGION_LINE_PX : 1;
    int in   = ((d == 1) || (d == 2)) ? (side - (2 * t)) : 0;

    if ((d == 0) || (d == 2)) {
        fill_rect(fb, px0 + at, py0 + in, len, t, c);
        fill_rect(fb, px0 + at, py0 + in + t, len, t, REGION_DARK_C);
    } else {
        fill_rect(fb, px0 + in, py0 + at, t, len, c);
        fill_rect(fb, px0 + in + t, py0 + at, t, len, REGION_DARK_C);
    }
}

/* A REGION'S EDGE, and the two kinds are told apart by shape: a refuge is a
 * dashed pale line, a stockpile four pegs and the rope at their feet. As one
 * thin amber rope they were the same thing, and by day on the sand nearly
 * nothing. Deliberately fixed colours: they mark what the player decided, so
 * they must not dim with the tide. */
static void draw_region_boundary(fb_t *fb, int col, int row, uint8_t d)
{
    static const int DC[4] = { 0, 1, 0, -1 };
    static const int DR[4] = { -1, 0, 1, 0 };
    int px0  = cell_px(col);
    int py0  = cell_py(row);
    int side = TILE_W * g_scale;
    int u    = g_scale / 2;
    int out[4];
    int k;

    for (k = 0; k < 4; ++k) { out[k] = (region_same(col + DC[k], row + DR[k], d) == 0) ? 1 : 0; }
    if (d == (uint8_t)DESIG_REFUGE) {
        for (k = 0; k < 4; ++k) {
            if (out[k] == 0) { continue; }
            region_bar(fb, px0, py0, k, side / 12, side / 3, REGION_REFUGE_C);
            region_bar(fb, px0, py0, k, (side / 12) + (side / 2), side / 3, REGION_REFUGE_C);
        }
        return;
    }
    for (k = 0; k < 4; ++k) {   /* the corners NE SE SW NW */
        int a = k;
        int b = (k + 1) % 4;
        int east  = (k < 2) ? 1 : 0;
        int south = ((k == 1) || (k == 2)) ? 1 : 0;
        int x;
        int y;

        if ((out[a] != out[b]) ||
            ((out[a] == 0) && (region_same(col + DC[a] + DC[b], row + DR[a] + DR[b], d) != 0))) {
            continue;   /* a straight side, or the middle */
        }
        if (out[a] != 0) {
            int len = (side * 5) / 12;

            region_bar(fb, px0, py0, (south != 0) ? 2 : 0, (east != 0) ? (side - len) : 0,
                       len, REGION_ROPE_C);
            region_bar(fb, px0, py0, (east != 0) ? 1 : 3, (south != 0) ? (side - len) : 0,
                       len, REGION_ROPE_C);
        }
        x = px0 + ((east != 0) ? (side - (4 * u)) : 0);
        y = py0 + ((south != 0) ? (side - (5 * u)) : 0);
        fill_rect(fb, x, y, 4 * u, 5 * u, REGION_DARK_C);
        fill_rect(fb, x + u, y + u, 2 * u, 3 * u, REGION_PEG_C);
        fill_rect(fb, x + u, y + u, 2 * u, u, REGION_REFUGE_C);
    }
}

static int eye_now(int tile);

/* THE SEA READS FURTHER THAN THE LAND. The water on a tile is what the
 * colony remembers of it -- except where a waking colonist can see it now (the
 * same eyes the approach band uses), where it is the water as it stands. The
 * foam and the band read the live shoreline, so without this the far zoom
 * showed the sea's edge with remembered water, or fog, behind it. */
static uint8_t water_seen(int tile, tw_memcell_t mc)
{
    if (eye_now(tile) != 0) { return world_cell_now(&g_world, tile).water; }
    return mc.water;
}

/* The tint level for ground. Water on the tile tints it blue, shallow water
 * less than water too deep to stand in. Ground the water has left is damp:
 * darker, and lighter again as it dries, from level 2 so the last of it still
 * shows. */
static int ground_wet_level(int tile)
{
    /* FROM THE MEMORY, NOT FROM THE WORLD. On ground somebody is
     * watching the two are the same thing -- `world_observe` refreshes the
     * memory every tick a colonist is in range -- and on ground nobody is
     * watching the water's edge stays where it was last seen. That costs one
     * indirection rather than a branch. */
    tw_memcell_t mc = world_memory(&g_world, tile);
    unsigned     m;

    mc.water = water_seen(tile, mc);
    if (mc.water != (uint8_t)WATER_DRY) {
        return (mc.water >= (uint8_t)WATER_SUBMERGED)
               ? (int)SPR_WET_LEVELS : WET_SHALLOW_LEVEL;
    }
    m = (unsigned)mc.moisture;
    if (m == 0u)                 { return 0; }
    return TW_DAMP(1 + (int)(((m * (SPR_WET_LEVELS - 1u)) + (MOISTURE_MAX - 1u))
                             / MOISTURE_MAX));
}

/* What lies on wet ground's surface, over the tint: the bed's ripples through
 * water you can stand in, glints on water you cannot, a glossy sheen on sand
 * the water has only just left, nothing on ground that is merely damp or dry.
 * Both water overlays swap now and then, per tile, so water moves without the
 * whole flat flickering at once.
 *
 * Wading and drowning differ by one tile of depth and, as shades of blue, by
 * too little to read at the far zoom -- less still at night, since night is a
 * multiply. So they differ in kind: you can see the bottom, or you cannot. The
 * bed replaces the glints rather than drawing over them, so it costs no blit
 * and shares their redraw clock. */
static int ground_surface(int tile, int col, int row)
{
    tw_memcell_t mc = world_memory(&g_world, tile);
    uint32_t     h  = ((uint32_t)col * 19349663u) ^ ((uint32_t)row * 83492791u);

    mc.water = water_seen(tile, mc);
    h ^= h >> 11;
    if (mc.water != (uint8_t)WATER_DRY) {
        uint32_t t     = (wx_still() != 0) ? 0u : ((uint32_t)(g_now_ms / GLINT_MS) + (h & 7u));
        int      frame = (int)(((t / 4u) + h) & 1u);

        if (mc.water == (uint8_t)WATER_STANDING) {
            return SPR_BED_AA + (2 * (int)((h >> 5) & 1u)) + frame;
        }
        return SPR_GLINT_A + frame;
    }
    if ((unsigned)mc.moisture >= WET_SAND_MOISTURE) {
        return SPR_SHEEN_A + (int)((h >> 3) & 1u);
    }
    return -1;
}

/* THE SEDIMENT LEVEES: a levee is an accumulation of sediment, not stone.
 * worldgen raises the ground within
 * TW_LEVEE_R of a creek and lets it fall away inland, and until now that bank
 * drew as flat marsh. The rank below is THAT SAME DISTANCE -- 1 against the
 * creek where the bank is highest, up to TW_LEVEE_R - 1 at its inland toe --
 * so the look cannot disagree with the height it stands on.
 *
 * READ FROM world.chan, WHICH THE SAVE DOES NOT CARRY (see world.h): this is
 * the first runtime reader of it, and a loaded world would draw no banks
 * until chan is saved with the rest.
 *
 * Built once per world. The channel network is cut at generation and never
 * moves, and the same seed cuts the same creeks, so the seed is the whole
 * cache key. */
static uint8_t  g_levee[WORLD_CELLS];
static uint32_t g_levee_seed;
static int      g_levee_built;

static void levee_rebuild(void)
{
    int i;
    int col;
    int row;

    /* Distance to the nearest channel, capped: two chamfer passes over a
     * 4-neighbour step, the same transform worldgen's landform uses. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        g_levee[i] = (g_world.chan[i] != 0u) ? 0u : (uint8_t)TW_LEVEE_R;
    }
    for (row = 0; row < WORLD_H; ++row) {
        for (col = 0; col < WORLD_W; ++col) {
            int      idx = world_idx(col, row);
            unsigned d   = g_levee[idx];

            if (row > 0) {
                unsigned u = (unsigned)g_levee[idx - WORLD_W] + 1u;

                if (u < d) { d = u; }
            }
            if (col > 0) {
                unsigned l = (unsigned)g_levee[idx - 1] + 1u;

                if (l < d) { d = l; }
            }
            g_levee[idx] = (uint8_t)d;
        }
    }
    for (row = WORLD_H - 1; row >= 0; --row) {
        for (col = WORLD_W - 1; col >= 0; --col) {
            int      idx = world_idx(col, row);
            unsigned d   = g_levee[idx];

            if (row < (WORLD_H - 1)) {
                unsigned n = (unsigned)g_levee[idx + WORLD_W] + 1u;

                if (n < d) { d = n; }
            }
            if (col < (WORLD_W - 1)) {
                unsigned n = (unsigned)g_levee[idx + 1] + 1u;

                if (n < d) { d = n; }
            }
            g_levee[idx] = (uint8_t)d;
        }
    }
    /* The creek bed itself (0) is not a bank, and TW_LEVEE_R is the marsh. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (g_levee[i] >= (uint8_t)TW_LEVEE_R) { g_levee[i] = 0u; }
    }
    g_levee_seed  = g_world.seed;
    g_levee_built = 1;
}

static int tile_variant(int col, int row, unsigned salt, int n);

#define TW_WRACK_PCT 55   /* TUNE: map corners under a wrack mat, per hundred */
#define TW_KELP_PCT  70   /* TUNE: ... under a bundle of kelp */
#define TW_CRUST_PCT 40   /* TUNE: ... under a barnacle crust */

/* Which of a tile's four neighbours join it, N 1 E 2 S 4 W 8: the same
 * ground class, or for a gully the open sea it drains into. Picks the gully
 * and pool tiles, so a turn is drawn as a bend and a jog as an S. */
static int ground_joins(int col, int row, uint8_t g)
{
    static const int DC[4] = { 0, 1, 0, -1 };
    static const int DR[4] = { -1, 0, 1, 0 };
    int mask = 0;
    int k;

    for (k = 0; k < 4; ++k) {
        int nc = col + DC[k];
        int nr = row + DR[k];
        int n;

        if ((nc < 0) || (nr < 0) || (nc >= WORLD_W) || (nr >= WORLD_H)) { continue; }
        n = world_idx(nc, nr);
        if ((g_world.ground[n] == g) ||
            ((g == (uint8_t)GROUND_GULLY) && (g_world.kind[n] == (uint8_t)K_SEA))) {
            mask |= 1 << k;
        }
    }
    return mask;
}

/* A CORNER OF THE MAP, SET OR NOT. Wrack, kelp and bare rock are corner
 * tiles (tools/shoreart.py): a mat or a barnacle crust sits on a map corner
 * and spans the four tiles round it, so the shapes follow the corners and
 * not the tile grid. A corner touching a gully or pool is always set, since
 * those tiles are drawn on full mat. `pct` in 100 corners are set. */
static int shore_corner(int vc, int vr, unsigned salt, int pct)
{
    uint32_t h;
    int      k;

    for (k = 0; k < 4; ++k) {
        int c = vc - 1 + (k & 1);
        int r = vr - 1 + (k >> 1);
        uint8_t g;

        if ((c < 0) || (r < 0) || (c >= WORLD_W) || (r >= WORLD_H)) { continue; }
        g = g_world.ground[world_idx(c, r)];
        if ((g == (uint8_t)GROUND_GULLY) || (g == (uint8_t)GROUND_POOL)) { return 1; }
    }
    h = ((uint32_t)vc * 2654435761u) ^ ((uint32_t)vr * 40503u) ^ salt;
    h ^= h >> 13;
    h *= 2246822519u;
    h ^= h >> 16;
    return ((int)(h % 100u) < pct) ? 1 : 0;
}

/* The corner mask of a tile: top-left 1, top-right 2, bottom-right 4,
 * bottom-left 8. */
static int shore_corners(int col, int row, unsigned salt, int pct)
{
    return shore_corner(col, row, salt, pct)
         | (shore_corner(col + 1, row, salt, pct) << 1)
         | (shore_corner(col + 1, row + 1, salt, pct) << 2)
         | (shore_corner(col, row + 1, salt, pct) << 3);
}

/* A gully tile by the neighbours it joins. A turn whose inside corner is
 * gully too is the corner of a wide gully, drawn as body, not as a bend. */
static int gully_sprite(int col, int row)
{
    static const int TURN[4]  = { 3, 6, 12, 9 };          /* NE, ES, SW, WN */
    static const int DIAGC[4] = { 1, 1, -1, -1 };
    static const int DIAGR[4] = { -1, 1, 1, -1 };
    int mask = ground_joins(col, row, (uint8_t)GROUND_GULLY);
    int v    = tile_variant(col, row, 0x6011u, 2);
    int k;

    for (k = 0; k < 4; ++k) {
        int dc = col + DIAGC[k];
        int dr = row + DIAGR[k];

        if ((mask != TURN[k]) || (dc < 0) || (dr < 0) || (dc >= WORLD_W) || (dr >= WORLD_H)) {
            continue;
        }
        if ((g_world.ground[world_idx(dc, dr)] == (uint8_t)GROUND_GULLY) ||
            (g_world.kind[world_idx(dc, dr)] == (uint8_t)K_SEA)) {
            return SPR_GULLY_F3_0 + (k * 2) + v;
        }
    }
    return SPR_GULLY_0_0 + (mask * 2) + v;
}

/* The ground under a rocky shore's cell; -1 for open ground, which is drawn
 * by its family (draw_family_ground). */
static int ground_sprite(int tile, int col, int row)
{
    /* A rocky shore's ground, by its class: the weed bands'
     * slick slabs, their pools and gullies, the bare high shore, and the
     * boulders at the cliff foot (a quarried cliff leaves the same). */
    switch ((int)g_world.ground[tile]) {
    case GROUND_SLICK:
        /* The weed bands: wrack, and on the lowest band, bared only at
         * springs, kelp -- ragged where the two meet. */
        if ((world_band(&g_world, tile) < g_world.site.neap_floor_band) ||
            ((world_band(&g_world, tile) == g_world.site.neap_floor_band) &&
             (tile_variant(col, row, 0x4E1Bu, 3) == 0))) {
            return SPR_KELP_0_0 + (shore_corners(col, row, 0x4E1Du, TW_KELP_PCT) * 2)
                   + tile_variant(col, row, 0x4E1Eu, 2);
        }
        return SPR_WRACK_0_0 + (shore_corners(col, row, 0x5E1Cu, TW_WRACK_PCT) * 2)
               + tile_variant(col, row, 0x5E1Du, 2);
    case GROUND_POOL:
        return SPR_POOL_0 + ground_joins(col, row, (uint8_t)GROUND_POOL);
    case GROUND_GULLY:
        return gully_sprite(col, row);
    case GROUND_ROCK:
        return SPR_BARE_0_0 + (shore_corners(col, row, 0xBA2Eu, TW_CRUST_PCT) * 2)
               + tile_variant(col, row, 0xBA2Fu, 2);
    case GROUND_BOULDER:
    case GROUND_CLIFF:
        return SPR_BOULDER_A + tile_variant(col, row, 0xB01Du, 3);
    default:
        break;
    }
    return -1;
}

/* ---- THE GROUND AS FAMILIES, MEETING ON A DUAL GRID ----------------------
 *
 * Open ground draws one FAMILY's texture (tools/groundart.py): the sea, a
 * creek's bed, mud or sand flats, the levee's three ranks, marsh, dry sand.
 * Which one is read off what the world already says -- the creek network,
 * the levee rank, the band's hydroperiod zone and the site's substrate -- so
 * nothing here is a new fact about the world, and nothing is saved.
 *
 * A cell's CLASS is its depth tier (sea, over your head, wading, land) and
 * then its family. Where classes differ the line between them is not the
 * tile's side. A convex corner is cut off, round (the marching-squares
 * rule), which is what turns a creek's staircase into a
 * diagonal instead of stepping like a ditch, and a straight
 * side wobbles by a hash of the edge that both cells agree on, as they do on
 * where along it a cut starts. Every piece
 * is drawn by the cell it lies in, in the neighbour's family and tint.
 *
 * Read per cell per frame through a stamp, since each cell asks after its
 * eight neighbours; drawing only, from the colony's memory like the rest. */
#define GC_NONE   0xFFu   /* takes no part: rock, the rocky shore, fog */
#define GC_TIER   16      /* class = tier * GC_TIER + family */
#define GC_LAND   3       /* tier: 0 sea, 1 over your head, 2 wading, 3 land */

typedef struct {
    uint8_t cls;
    uint8_t fam;
    int8_t  tint;
} gcell_t;

static gcell_t  g_gc[WORLD_CELLS];
static uint32_t g_gc_stamp[WORLD_CELLS];
static uint32_t g_gc_frame = 1u;

static int adv_rank(int tile);
static int memory_blank(int tile);
static int ground_damp(int tile, int wet);
static int ground_coming(int col, int row, int wet, int adv);

/* THE FAMILY OF OPEN GROUND BY BAND, built once per world beside the levee
 * ranks: the hydroperiod zone of each band, and on the flats between the
 * tides mud or sand by the site's substrate shares. Mud settles
 * where the water is slack, high on the flats; sand where it runs, low down.
 * So the flats are split by band in the ratio of the shares, mud above: one
 * contour, not a patchwork. */
static uint8_t g_band_fam[256];
/* Where an ordinary tide reaches, by flood fill from the sea: snow lies on
 * everything else, whatever its band's family says -- a dip inland below
 * the tide's line is not washed by it. */
static uint8_t g_daily[WORLD_CELLS];

static void band_fam_rebuild(void)
{
    unsigned mud  = site_substrate_share(&g_world.site, SITE_SUB_MUD);
    unsigned sand = site_substrate_share(&g_world.site, SITE_SUB_SAND);
    uint16_t lo;
    uint16_t hi;
    uint16_t lo2;
    uint16_t hi2;
    unsigned b;

    site_hydro_span(&g_world.site, SITE_HYDRO_PERMANENT, &lo, &hi);
    site_hydro_span(&g_world.site, SITE_HYDRO_COVERED, &lo2, &hi2);
    for (b = 0u; b < 256u; ++b) {
        site_hydro_zone_t z = site_hydro_zone(&g_world.site, (uint16_t)b);
        int               m;

        if (z == SITE_HYDRO_DRY)        { g_band_fam[b] = (uint8_t)FAM_SAND;  continue; }
        if (z == SITE_HYDRO_OCCASIONAL) { g_band_fam[b] = (uint8_t)FAM_MARSH; continue; }
        if (mud == 0u)        { m = 0; }
        else if (sand == 0u)  { m = 1; }
        else if (hi2 < lo)    { m = (mud > sand) ? 1 : 0; }
        else {
            unsigned span = (unsigned)hi2 - (unsigned)lo + 1u;
            unsigned at   = (b < (unsigned)lo) ? 0u : (b - (unsigned)lo);

            m = ((at * (mud + sand)) >= (sand * span)) ? 1 : 0;
        }
        g_band_fam[b] = (uint8_t)((m != 0) ? FAM_MUD : FAM_FLAT);
    }
}

static int raw_family(int tile)
{
    unsigned rank = g_levee[tile];

    if (g_world.chan[tile] != 0u) { return FAM_CREEK; }
    if (rank == 1u)               { return FAM_CREST; }
    if (rank == 2u)               { return FAM_BANK; }
    if (rank >= 3u)               { return FAM_TOE; }
    return (int)g_band_fam[world_band(&g_world, tile) & 0xFFu];
}

/* A LONE CELL OF MUD OR FLAT TAKES THE FAMILY AROUND IT. Its four corners are
 * all cut, so it drew as a grey diamond, and a string of them touching only
 * at the corners as a checker: a glitch, not ground. What the menus and the
 * sim say of the tile is not touched. A cell standing in a creek is left
 * alone: that is a bar, and somewhere to put your feet.
 *
 * In place, so of two families checkered through each other one wins and the
 * other's cells then have a neighbour to join. Built once per world, beside
 * the ranks and the bands it is read from. */
#define FAM_ANY 0xFFu   /* takes no part: rock, the rocky shore, the sea */

static uint8_t g_fam[WORLD_CELLS];

static uint8_t lone_takes(int tile)
{
    static const int DC[8] = { 0, 1, 0, -1, 1, 1, -1, -1 };
    static const int DR[8] = { -1, 0, 1, 0, -1, 1, 1, -1 };
    uint8_t side[4];
    uint8_t mine = g_fam[tile];
    uint8_t best = mine;
    int     votes[FAM_COUNT];
    int     k;

    (void)memset(votes, 0, sizeof votes);
    for (k = 0; k < 8; ++k) {
        int     c = (tile % WORLD_W) + DC[k];
        int     r = (tile / WORLD_W) + DR[k];
        uint8_t f = FAM_ANY;

        if ((c >= 0) && (r >= 0) && (c < WORLD_W) && (r < WORLD_H)) {
            f = g_fam[world_idx(c, r)];
        }
        if (k < 4) {
            side[k] = f;
            if (f == mine) { return mine; }
        }
        if (f != FAM_ANY) { votes[f] += (k < 4) ? 3 : 1; }   /* sides outvote corners */
    }
    for (k = 0; k < 4; ++k) {   /* only what it would join along a side */
        if ((side[k] != FAM_ANY) && ((best == mine) || (votes[side[k]] > votes[best]))) {
            best = side[k];
        }
    }
    return (best == (uint8_t)FAM_CREEK) ? mine : best;
}

/* A SCRAP OF MUD UP IN THE DRY: a dip of a few cells, nowhere near the flats,
 * drew as a grey blot on the sand that looked like a slab laid there. It takes
 * the dry ground's family, as a lone cell does; when the water stands in it,
 * the water still shows. */
#define SCRAP_MAX 6   /* TUNE: cells; a bigger one is a hollow, and stays */

static int fam_dry(uint8_t f)
{
    return (f == (uint8_t)FAM_SAND) || (f == (uint8_t)FAM_MARSH) || (f == (uint8_t)FAM_TOE);
}

static void scrap_takes(int tile)
{
    static const int DC[4] = { 0, 1, 0, -1 };
    static const int DR[4] = { -1, 0, 1, 0 };
    int     at[SCRAP_MAX];
    uint8_t to = FAM_ANY;
    int     n  = 1;
    int     head;
    int     k;

    at[0] = tile;
    for (head = 0; head < n; ++head) {
        for (k = 0; k < 4; ++k) {
            int c = (at[head] % WORLD_W) + DC[k];
            int r = (at[head] / WORLD_W) + DR[k];
            int t;
            int j;

            if ((c < 0) || (r < 0) || (c >= WORLD_W) || (r >= WORLD_H)) { return; }
            t = world_idx(c, r);
            if ((g_fam[t] == (uint8_t)FAM_MUD) || (g_fam[t] == (uint8_t)FAM_FLAT)) {
                for (j = 0; (j < n) && (at[j] != t); ++j) { }
                if (j < n)          { continue; }
                if (n == SCRAP_MAX) { return; }
                at[n++] = t;
            } else if (fam_dry(g_fam[t]) != 0) {
                to = g_fam[t];
            } else if (g_fam[t] != FAM_ANY) {
                return;   /* it runs into a creek or its bank: part of the flats */
            }
        }
    }
    if (to == FAM_ANY) { return; }
    for (k = 0; k < n; ++k) { g_fam[at[k]] = to; }
}

/* AND A BIG HOLLOW'S RIM IS WORN. worldgen lays a hollow as a diamond of cells,
 * and no rounding of corners hides a dozen in a ruled line. One rim cell in
 * three goes over to the ground outside it, by the tile's hash. */
#define RIM_WORN_IN 3   /* TUNE */

static void rim_wear(int tile)
{
    int     col = tile % WORLD_W;
    int     row = tile / WORLD_W;
    uint8_t ns;
    uint8_t ew;

    if ((col < 1) || (row < 1) || (col >= (WORLD_W - 1)) || (row >= (WORLD_H - 1))) { return; }
    if (tile_variant(col, row, 0x41B0u, RIM_WORN_IN) != 0) { return; }
    ns = (fam_dry(g_fam[tile - WORLD_W]) != 0) ? g_fam[tile - WORLD_W] : g_fam[tile + WORLD_W];
    ew = (fam_dry(g_fam[tile - 1]) != 0) ? g_fam[tile - 1] : g_fam[tile + 1];
    if ((fam_dry(ns) != 0) && (fam_dry(ew) != 0)) { g_fam[tile] = ns; }
}

static void families_rebuild(void)
{
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        int k = (int)g_world.kind[i];

        g_fam[i] = ((k == K_WALL) || (k == K_CONSTRUCTED) || (k == K_SEA) ||
                    (g_world.ground[i] != (uint8_t)GROUND_OPEN))
                   ? (uint8_t)FAM_ANY : (uint8_t)raw_family(i);
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((g_fam[i] == (uint8_t)FAM_MUD) || (g_fam[i] == (uint8_t)FAM_FLAT)) {
            g_fam[i] = lone_takes(i);
        }
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((g_fam[i] == (uint8_t)FAM_MUD) || (g_fam[i] == (uint8_t)FAM_FLAT)) {
            scrap_takes(i);
        }
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (g_fam[i] == (uint8_t)FAM_MUD) { rim_wear(i); }
    }
}

/* A wall dug out since the build shows the ground's own family. */
static int open_family(int tile)
{
    return (g_fam[tile] != (uint8_t)FAM_ANY) ? (int)g_fam[tile] : raw_family(tile);
}

static int g_cold;           /* 0, 1 frost, 2 snow: season_frame */
static int g_wreck_any;      /* any wreckage lying, this scene: wreck_frame */

/* Once a scene, so a map with no wreckage asks nothing per cell. */
static void wreck_frame(void)
{
    int k;

    g_wreck_any = 0;
    for (k = 0; k < SIM_WRECK_MAX; ++k) {
        if (g_sim.wreck[k].state != 0u) { g_wreck_any = 1; }
    }
}

/* Ground above the tide's daily reach, where frost and snow lie: the
 * flats and the creeks are washed twice a day, and a snowfield over a creek
 * would hide it. */
static int snowy_family(int fam)
{
    return (fam == FAM_SAND) || (fam == FAM_MARSH) || (fam == FAM_TOE) ||
           (fam == FAM_BANK) || (fam == FAM_CREST);
}

static gcell_t gcell_compute(int tile, int col, int row)
{
    gcell_t      g  = { GC_NONE, 0u, 0 };
    tw_memcell_t mc = world_memory(&g_world, tile);
    int          fam;
    int          wet;
    int          tier;

    if (!vis_seen(g_world.vis, tile, TW_VIEWER_COLONY) || memory_blank(tile)) { return g; }
    if (mc.kind == (uint8_t)K_SEA) {
        g.cls = (uint8_t)FAM_SEA;
        g.fam = (uint8_t)FAM_SEA;
        return g;
    }
    if ((mc.kind == (uint8_t)K_WALL) || (mc.kind == (uint8_t)K_CONSTRUCTED)) { return g; }
    if (g_world.ground[tile] != (uint8_t)GROUND_OPEN) { return g; }
    fam = open_family(tile);
    wet = ground_wet_level(tile);
    if (wet > 0) {
        tier   = (wet >= (int)SPR_WET_LEVELS) ? 1 : 2;
        g.tint = (int8_t)wet;
    } else {
        tier   = GC_LAND;
        g.tint = (int8_t)ground_coming(col, row, ground_damp(tile, wet), adv_rank(tile));
    }
    g.cls = (uint8_t)((tier * GC_TIER) + fam);
    g.fam = (uint8_t)fam;
    /* Under snow the dry ground is one field: its families draw no lines
     * between them (the snow would be missing from every piece). A creek
     * head or a hollow the daily tide does not reach lies under it too, and
     * ground only damp -- left bare, each was a square in the field -- but
     * not the rising tide's warning band. */
    if ((g_cold == 2) && (tier == GC_LAND) &&
        (snowy_family(fam) || (g_daily[tile] == 0u)) &&
        ((g.tint == 0) || (adv_rank(tile) == 0))) {
        g.cls  = (uint8_t)((GC_LAND * GC_TIER) + FAM_SAND);
        g.tint = 0;
    }
    return g;
}

static gcell_t gcell(int col, int row)
{
    gcell_t none = { GC_NONE, 0u, 0 };
    int     t;

    if ((col < 0) || (row < 0) || (col >= WORLD_W) || (row >= WORLD_H)) { return none; }
    t = world_idx(col, row);
    if (g_gc_stamp[t] != g_gc_frame) {
        g_gc[t]       = gcell_compute(t, col, row);
        g_gc_stamp[t] = g_gc_frame;
    }
    return g_gc[t];
}

/* Quadrants NE SE SW NW: their two sides and their corner, as offsets. */
static const int QS1[4][2] = { { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 } };
static const int QS2[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
static const int QDG[4][2] = { { 1, -1 }, { 1, 1 }, { -1, 1 }, { -1, -1 } };
/* Sides N E S W, and the quadrant each half of a side lies in. */
static const int SDC[4] = { 0, 1, 0, -1 };
static const int SDR[4] = { -1, 0, 1, 0 };
static const int QOF[4][2] = { { 3, 0 }, { 0, 1 }, { 2, 1 }, { 3, 2 } };
static const int SIDE_X[2] = { -1, 1 };   /* a half's way along its side */

/* A neighbour that takes no part counts as more of the same. */
static int ceff(gcell_t n, int same)
{
    return (n.cls == GC_NONE) ? same : (int)n.cls;
}

/* Who fills a corner's outer triangle, by class: s the cell, a and b its
 * two neighbours round that corner. The marching-squares rule for layered
 * classes: the cell keeps it unless both sides are other than it, and a
 * corner between two others goes to the lower of them. */
static int cut_class(int s, int a, int b)
{
    int hi = (a > b) ? a : b;
    int lo = (a > b) ? b : a;
    int t  = (s < hi) ? s : hi;

    return (t > lo) ? t : lo;
}

/* The same with the cell across the corner, `d`, looked at. Two cells of a
 * class touching only there, with another two of a class across them, used to
 * have all four corners cut, and a run of them was a chequer of pinwheels.
 * Now one pair joins and keeps its corners: the lower, so a creek runs on. */
static int cut_corner(int s, int a, int b, int d)
{
    if ((d == s) && (a != s) && (b != s) && ((a != b) || (s < a))) { return s; }
    return cut_class(s, a, b);
}

/* Which of two places a cut starts from along side d, the same asked from
 * either of the side's cells. */
static int edge_meet(int col, int row, int d)
{
    if (d == 0) { return tile_variant(col, row, 0x3EE7u, 2); }
    if (d == 2) { return tile_variant(col, row + 1, 0x3EE7u, 2); }
    if (d == 3) { return tile_variant(col, row, 0x3EF9u, 2); }
    return tile_variant(col + 1, row, 0x3EF9u, 2);
}

/* The quadrants of (col, row) whose outer corner is another class's, and
 * whose: tri[q] set, from[q] the neighbour to draw it with. */
static void ground_cuts(int col, int row, gcell_t me, int tri[4], gcell_t from[4])
{
    int q;

    for (q = 0; q < 4; ++q) {
        gcell_t a = gcell(col + QS1[q][0], row + QS1[q][1]);
        gcell_t b = gcell(col + QS2[q][0], row + QS2[q][1]);
        gcell_t g = gcell(col + QDG[q][0], row + QDG[q][1]);
        int     o = cut_corner(me.cls, ceff(a, me.cls), ceff(b, me.cls), ceff(g, me.cls));

        tri[q]  = (me.cls != GC_NONE) && (o != (int)me.cls);
        from[q] = (ceff(a, me.cls) == o) ? a : b;
    }
}

/* Which of the edge's two wobbles, the same asked from either side. */
static int edge_wobble(int col, int row, int d)
{
    if (d == 0) { return tile_variant(col, row, 0xED6Eu, 2); }
    if (d == 2) { return tile_variant(col, row + 1, 0xED6Eu, 2); }
    if (d == 3) { return tile_variant(col, row, 0xED7Fu, 2); }
    return tile_variant(col + 1, row, 0xED7Fu, 2);
}

static int fam_spr(int fam, int off)
{
    return SPR_FAM_SEA_B0 + (fam * FAM_STRIDE) + off;
}

/* Whose the corner of neighbour n is, across side d, on the half h that faces
 * `me`. */
static int far_class(int col, int row, gcell_t me, gcell_t n, int d, int h)
{
    int     q  = QOF[d][h];
    int     o  = ((d == 0) || (d == 2)) ? SIDE_X[h] : 0;   /* along the side */
    int     p  = ((d == 0) || (d == 2)) ? 0 : SIDE_X[h];
    gcell_t dg = gcell(col + QDG[q][0], row + QDG[q][1]);
    gcell_t bk = gcell(col + o, row + p);

    return cut_corner(n.cls, ceff(me, n.cls), ceff(dg, n.cls), ceff(bk, n.cls));
}

/* Is that corner cut away? Then the line has left that half of the side. */
static int far_cut(int col, int row, gcell_t me, gcell_t n, int d, int h)
{
    return (far_class(col, row, me, n, d, h) != (int)n.cls) ? 1 : 0;
}

/* The piece for a cut corner q of `me` (groundart's CUTS): which shape, and
 * where it meets the quadrant's two sides. Where the line turns straight back
 * into the neighbour's own cut it is a step in a slant, and goes nearly
 * straight, though one in four goes round all the same, or a long slant is
 * ruled. Anywhere else, and on a cell cut at two corners of one side, it is
 * the end of something, and goes round. */
#define CUT_SLANT 16
static int cut_piece(int col, int row, gcell_t me, const int tri[4], int q)
{
    int round_it = (tri[(q + 1) % 4] != 0) || (tri[(q + 3) % 4] != 0) ||
                   (tile_variant(col, row, 0x57E9u + (unsigned)q, 4) == 0);
    int at       = 0;
    int k;

    for (k = 0; k < 2; ++k) {
        int     d = (q + k) % 4;
        gcell_t n = gcell(col + SDC[d], row + SDR[d]);

        if ((round_it == 0) && (at < CUT_SLANT) && (n.cls != GC_NONE) && (n.cls != me.cls) &&
            (far_cut(col, row, me, n, d, (QOF[d][0] == q) ? 1 : 0) != 0)) {
            at += CUT_SLANT;
        }
        at += edge_meet(col, row, d) * (2 - k);
    }
    return at + (q * 4);
}

/* The pieces other classes lay on this cell: the edges' bulges, except a
 * half beside a cut corner on either side of the line, then the cuts. */
static void draw_ground_pieces(fb_t *fb, int col, int row, int px0, int py0, int ss,
                               gcell_t me)
{
    int     tri[4];
    gcell_t side[4];
    gcell_t from[4];
    int     any = 0;
    int     d;
    int     q;

    if (me.cls == GC_NONE) { return; }
    /* Each side read once; a cell whose sides are all its own class has
     * no pieces at all, which is most of the screen. */
    for (d = 0; d < 4; ++d) {
        side[d] = gcell(col + SDC[d], row + SDR[d]);
        if ((side[d].cls != GC_NONE) && (side[d].cls != me.cls)) { any = 1; }
    }
    if (any == 0) { return; }
    for (q = 0; q < 4; ++q) {   /* ground_cuts, from the sides in hand */
        gcell_t a = side[q];
        gcell_t b = side[(q + 1) % 4];
        gcell_t g = gcell(col + QDG[q][0], row + QDG[q][1]);
        int     o = cut_corner(me.cls, ceff(a, me.cls), ceff(b, me.cls), ceff(g, me.cls));

        tri[q]  = (o != (int)me.cls);
        from[q] = (ceff(a, me.cls) == o) ? a : b;
    }
    for (d = 0; d < 4; ++d) {
        gcell_t n = side[d];
        int     v;
        int     h;

        if ((n.cls == GC_NONE) || (n.cls == me.cls)) { continue; }
        v = edge_wobble(col, row, d);
        for (h = 0; h < 2; ++h) {
            if ((tri[QOF[d][h]] != 0) || (far_cut(col, row, me, n, d, h) != 0)) { continue; }
            tiles_draw_sprite_ex(fb, px0, py0,
                                 fam_spr(n.fam, FAM_EDGE + (((d * 2) + h) * 2) + v),
                                 ss, 16, n.tint);
        }
    }
    for (q = 0; q < 4; ++q) {
        if (tri[q] == 0) { continue; }
        tiles_draw_sprite_ex(fb, px0, py0, fam_spr(from[q].fam, FAM_TRI + cut_piece(col, row, me, tri, q)), ss, 16,
                             from[q].tint);
    }
}

static void draw_season_ground(fb_t *fb, int col, int row, int px0, int py0, int ss,
                               gcell_t me);
static int  snow_on(gcell_t me);

/* A cell of open ground or sea: its family's texture in its own tint, the
 * season on it, then the pieces of its neighbours -- after the season, so
 * snow on a bank never lies over the creek's corner of the cell. Snow is
 * solid, so under it the ground is not drawn at all. */
static void draw_family_ground(fb_t *fb, int col, int row, int px0, int py0, int ss)
{
    gcell_t me = gcell(col, row);

    if (snow_on(me) != 0) {
        tiles_draw_sprite_ex(fb, px0, py0,
                             SPR_SNOW_A + tile_variant(col, row, 0x5A0Du, SNOW_VARIANTS),
                             ss, 16, 0);
    } else {
        tiles_draw_sprite_ex(fb, px0, py0,
                             fam_spr(me.fam, tile_variant(col, row, 0xFA3Bu, FAM_BASES)),
                             ss, 16, me.tint);
        draw_season_ground(fb, col, row, px0, py0, ss, me);
    }
    draw_ground_pieces(fb, col, row, px0, py0, ss, me);
}

/* ---- THE SEASON IN THE WORLD, DRAWN ONLY -------------------------------
 *
 * The season clock (sim_season) picks how the plants look -- grass and reeds
 * green up and brown off, trees darken -- by the site's climate, and on a
 * cold coast in the dark season frost or snow lies on dry ground. Whether a
 * coast is cold is read from the site's own temperature swung by the season
 * (the sim's reading of the axis: the boreal cut is 0 C). No sim state, no
 * save, no hash. --dev-season picks a season for the pictures. */
static const uint8_t SEASON_GRASS[SITE_CLIMATE_COUNT][SIM_SEASON_COUNT] = {
    /*                  thaw          high            turn          dark */
    [SITE_CLIMATE_BOREAL]    = { PLANT_FRESH, PLANT_AS_DRAWN, PLANT_BROWN,    PLANT_DULL },
    [SITE_CLIMATE_TEMPERATE] = { PLANT_FRESH, PLANT_AS_DRAWN, PLANT_BROWN,    PLANT_DULL },
    /* the tropics: a dry half (dark, thaw) and a wet one (high, turn) */
    [SITE_CLIMATE_TROPICAL]  = { PLANT_DRY,   PLANT_FRESH,    PLANT_AS_DRAWN, PLANT_DRY },
    [SITE_CLIMATE_ARID]      = { PLANT_AS_DRAWN, PLANT_DRY,   PLANT_DRY,      PLANT_DULL },
};
static const uint8_t SEASON_TREE[SITE_CLIMATE_COUNT][SIM_SEASON_COUNT] = {
    [SITE_CLIMATE_BOREAL]    = { PLANT_AS_DRAWN, PLANT_AS_DRAWN, PLANT_TREE_WARM, PLANT_TREE_DULL },
    [SITE_CLIMATE_TEMPERATE] = { PLANT_AS_DRAWN, PLANT_AS_DRAWN, PLANT_TREE_WARM, PLANT_TREE_DULL },
    [SITE_CLIMATE_TROPICAL]  = { PLANT_AS_DRAWN, PLANT_AS_DRAWN, PLANT_AS_DRAWN,  PLANT_AS_DRAWN },
    [SITE_CLIMATE_ARID]      = { PLANT_AS_DRAWN, PLANT_AS_DRAWN, PLANT_AS_DRAWN,  PLANT_TREE_DULL },
};
#define SNOW_DEG10   (-20)   /* TUNE: tenths of a degree C at or under which snow lies */
#define FROST_DEG10    30    /* TUNE: ... and frost */
#define TURF_RAMP       3    /* TUNE: bands above the tide's reach to full turf */

/* What a season does to the grass here, for the line that says it turned:
 * 0 nothing to see, 1 green again, 2 brown, 3 dried out, 4 dying back. */
int season_turn(void)
{
    site_climate_region_t c  = site_climate_region(&g_world.site);
    int                   sn = (int)sim_season(&g_sim);

    if ((unsigned)c >= (unsigned)SITE_CLIMATE_COUNT) { c = SITE_CLIMATE_TEMPERATE; }
    switch (SEASON_GRASS[c][sn]) {
    case PLANT_FRESH: return 1;
    case PLANT_BROWN: return 2;
    case PLANT_DRY:   return 3;
    case PLANT_DULL:  return 4;
    default:          return 0;
    }
}

static int g_season_force = -1;
static int g_plant_grass  = PLANT_AS_DRAWN;
static int g_plant_tree   = PLANT_AS_DRAWN;

static void season_frame(void)
{
    site_climate_region_t c = site_climate_region(&g_world.site);
    int      sn = (g_season_force >= 0) ? g_season_force : (int)sim_season(&g_sim);
    uint32_t yd = (g_season_force >= 0)
                  ? (((uint32_t)sn * SIM_SEASON_DAYS) + (SIM_SEASON_DAYS / 2u))
                  : sim_year_day(&g_sim);

    if ((unsigned)c >= (unsigned)SITE_CLIMATE_COUNT)  { c = SITE_CLIMATE_TEMPERATE; }
    if ((sn < 0) || (sn >= (int)SIM_SEASON_COUNT))    { sn = (int)SIM_SEASON_HIGH; }
    g_plant_grass = SEASON_GRASS[c][sn];
    g_plant_tree  = SEASON_TREE[c][sn];
    g_cold        = 0;
    if (sn == (int)SIM_SEASON_DARK) {
        uint16_t b_lo;
        uint16_t b_hi;
        uint16_t t_lo;
        uint16_t t_hi;
        uint16_t p_lo;
        uint16_t p_hi;
        int      felt;
        int      deg10;

        site_climate_box(SITE_CLIMATE_BOREAL, &b_lo, &b_hi, &p_lo, &p_hi);
        site_climate_box(SITE_CLIMATE_TROPICAL, &t_lo, &t_hi, &p_lo, &p_hi);
        felt  = (int)g_world.site.temperature + sim_season_felt_on(yd, c);
        deg10 = ((felt - (int)b_hi) * SIM_KOPPEN_SPAN_C * 10)
                / (((int)t_lo > (int)b_hi) ? ((int)t_lo - (int)b_hi) : 1);
        if (deg10 <= SNOW_DEG10)       { g_cold = 2; }
        else if (deg10 <= FROST_DEG10) { g_cold = 1; }
    }
}

/* Snow lies on dry ground above the tide's daily reach in a cold dark. */
static int snow_on(gcell_t me)
{
    return (g_cold == 2) && (me.cls == (uint8_t)((GC_LAND * GC_TIER) + FAM_SAND)) &&
           (me.tint == 0);
}

/* The season on dry ground: marsh tufts and the turf above the tide's
 * reach, turned with the grass; frost over them in a cold dark (snow is
 * drawn instead of the ground: draw_family_ground). */
static void draw_season_ground(fb_t *fb, int col, int row, int px0, int py0, int ss,
                               gcell_t me)
{
    int spr = -1;

    if ((me.cls == GC_NONE) || (((int)me.cls / GC_TIER) != GC_LAND)) { return; }
    if (me.fam == (uint8_t)FAM_MARSH) {
        spr = SPR_TUFT_A + tile_variant(col, row, 0x7F1Au, 3);
    } else if (me.fam == (uint8_t)FAM_SAND) {
        uint16_t lo;
        uint16_t hi;
        int      above;

        site_hydro_span(&g_world.site, SITE_HYDRO_DRY, &lo, &hi);
        above = (int)world_band(&g_world, world_idx(col, row)) - (int)lo;
        if (above > TURF_RAMP) { above = TURF_RAMP; }
        if (tile_variant(col, row, 0x7A2Fu, TURF_RAMP + 1) < above) {
            spr = SPR_TURF_A + tile_variant(col, row, 0x7A3Fu, 3);
        }
    }
    if (spr >= 0) {
        tiles_sprites_plants(g_plant_grass);
        tiles_draw_sprite_ex(fb, px0, py0, spr, ss, 16, me.tint);
        tiles_sprites_plants(-1);
    }
    if ((g_cold == 1) && (me.tint == 0) && snowy_family(me.fam)) {
        tiles_draw_sprite_ex(fb, px0, py0,
                             SPR_FROST_A + tile_variant(col, row, 0x5A0Du, 4), ss, 16, 0);
    }
}

/* A bank drains. Where the flat around it is still damp the levee is a step
 * lighter, which is the other half of "drier" -- the grit is the first.
 * Ground actually under water is left alone: that is depth, not dampness. */
static int ground_damp(int tile, int wet)
{
    if (wet >= 0)                        { return wet; }
    if (g_levee[tile] == 0u)             { return wet; }
    if (g_levee[tile] >= (uint8_t)(TW_LEVEE_R - 1)) { return wet; }
    return wet + 1;
}

/* THE GROUND THE RISING WATER IS COMING FOR.
 *
 * Without it the shore almost pops into place: a tile is dry,
 * the waterline steps, and it is wet. The step interval is the site's
 * `site_band_step_ticks` -- 375 on this one, which `alerts.c` names as
 * `ROAR_FAST_TICKS` -- and for all of it the shore ahead of the water is
 * drawn exactly as it is drawn at dead low. The player is given the hazard's
 * arrival and never its approach.
 *
 * WHAT THIS DRAWS IS DRY GROUND THE WATER WILL TAKE, AND ONLY THAT. A
 * breadth-first walk out from every water tile into dry ground the water
 * could occupy `ADV_STEPS` bands higher -- `tide_water_can_enter` is the same
 * predicate the tide itself expands through, so the band cannot say yes where
 * the sea cannot reach. `ADV_TILES` caps how far inland it goes: without it, a
 * single band on a gentle flat is a strip tens of tiles deep and the
 * whole shore would darken at once, which says nothing by saying everything.
 *
 * WHAT IT COSTS. One walk over the map, kept until the tide moves. The key is
 * the waterline, the direction and whether a front is in flight, so it is
 * rebuilt twice a band step -- when the line steps and when the sweep it
 * started finishes -- rather than per frame. Per cell the draw pays one byte
 * read.
 *
 * FALSIFIER: if the band is on screen more often than not, it is wallpaper
 * and not a warning. It exists only while the tide RISES, which on a
 * semidiurnal site is half the time, and only within `ADV_TILES` of water. */
#define ADV_STEPS  3   /* TUNE: band steps ahead the ground is marked for */
#define ADV_TILES  6   /* TUNE: tiles of dry ground the band may cover */

/* How dark each rank draws, nearest the water first. It stops at 4 where
 * ground the sea has actually left goes to 6, so sand that is ABOUT to be wet
 * never reads darker than sand that IS. */
static const int ADV_DAMP[ADV_TILES + 1] = { 0, 4, 3, 3, 2, 2, 1 };

/* The walk's queue holds tile indices in a `uint16_t`; the map must fit. */
typedef char tw_adv_queue_weld[(WORLD_CELLS <= 65536) ? 1 : -1];

static uint8_t  g_adv[WORLD_CELLS];   /* 1 = water, 2..ADV_TILES+1 = rank */
static uint32_t g_adv_key;            /* 0 = unbuilt */

/* THE BAND GROWS OUT OF THE LIVE SHORELINE, AND THAT IS A CHOICE WITH
 * A COST. The memory was tried first and cannot be cached: it changes every
 * tick a colonist walks, so a band keyed on it is either stale or rebuilt
 * sixty times a second. Measured with the memory as the seed, the whole map
 * held ZERO remembered water for the first four hundred ticks, so the band
 * never appeared at all.
 *
 * WHAT STOPS IT LEAKING is that it reaches at most `ADV_TILES` from water and
 * is drawn only on ground the colony has SEEN -- unseen ground is fogged
 * before this runs. The same live read is already what `flood_foam_sides`
 * gives the foam on the other side of the same edge. */
static int adv_is_water(int i)
{
    return ((world_water_state(&g_world, i) != WATER_DRY) ||
            (g_world.kind[i] == (uint8_t)K_SEA)) ? 1 : 0;
}

static void adv_rebuild(void)
{
    static uint16_t q[WORLD_CELLS];
    static const int OFF[4] = { -WORLD_W, 1, WORLD_W, -1 };
    const tide_t *t    = &g_world.tide;
    uint8_t       top  = (uint8_t)(t->waterline + (unsigned)ADV_STEPS);
    int           head = 0;
    int           tail = 0;
    int           i;

    (void)memset(g_adv, 0, sizeof g_adv);
    /* A falling tide has nothing ahead of it, and marking ground it is about
     * to uncover would say the opposite of the truth. */
    if ((t->dir <= 0) && (t->sweeping == 0u)) { return; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (adv_is_water(i) != 0) {
            g_adv[i] = 1u;
            q[tail]  = (uint16_t)i;
            ++tail;
        }
    }
    while (head < tail) {
        int at   = (int)q[head];
        int next = (int)g_adv[at] + 1;
        int c    = at % WORLD_W;
        int d;

        ++head;
        if (next > (ADV_TILES + 1)) { continue; }
        for (d = 0; d < 4; ++d) {
            int to = at + OFF[d];

            if ((to < 0) || (to >= WORLD_CELLS))          { continue; }
            /* No wrapping round the map's edge on an east or west step. */
            if ((d == 1) && (c == (WORLD_W - 1)))         { continue; }
            if ((d == 3) && (c == 0))                     { continue; }
            if (g_adv[to] != 0u)                          { continue; }
            if (adv_is_water(to) != 0)                    { continue; }
            if (tide_water_can_enter(&g_world, to, top) == 0) { continue; }
            g_adv[to] = (uint8_t)next;
            q[tail]   = (uint16_t)to;
            ++tail;
        }
    }
}

/* AND IT IS DRAWN ONLY WHERE A LIVING COLONIST CAN SEE IT NOW.
 *
 * The map shows what the colony BELIEVES, and a live band on
 * ground nobody is watching is ground truth wearing knowledge's clothes.
 * The WATER may still be read live, because a person standing there can
 * watch it; a person present can watch the water and a memory cannot, which
 * is the reason the way-home shout may stay on the site's truth.
 *
 * THE COST IS NOT TO BE SOFTENED: the warning disappears where nobody is
 * standing, which is often exactly where somebody is about to be cut off.
 *
 * WHOSE EYES, AND WHY NOT `vis_watched`. The sim does carry a sight-now bit
 * and it was the first thing read: `vis_watched` is cleared every presence
 * pass and re-set by `world_observe`. Three things make it the wrong
 * question here. It is set at
 * `world_sight_radius`, 3 to 6 tiles, which is the wrong quantity for seeing
 * the SEA: a person standing on an open mudflat does not learn the ground
 * half a mile off and does see the water on it. It is set for every ALIVE pawn, strangers included, and a stranger's
 * eyes are not the colony's until it is rallied. And it is set for a
 * sleeper.
 *
 * `tide_watched` IS THE COLONY'S OWN RULE FOR WHO IS LOOKING AT THE
 * WATER -- alive, a member, awake, and with the sea within `SIM_WATCH_R` or
 * the fog's radius where that is longer. This is that rule asked per tile
 * instead of once for the map, so the picture and the high-water mark agree
 * about who can see the sea. No new radius and nothing tuned here: if that
 * radius moves, this moves with it, which is the point of borrowing it. */
static uint8_t  g_eye[WORLD_CELLS];
static uint32_t g_eye_key;   /* the tick it was built for, + 1; 0 = unbuilt */

static void eye_rebuild(void)
{
    int p;

    (void)memset(g_eye, 0, sizeof g_eye);
    for (p = 0; p < g_sim.pawn_n; ++p) {
        const pawn_t *pw = &g_sim.pawn[p];
        int           t;
        int           r;
        int           col;
        int           row;
        int           dr;

        if ((pw->alive == 0u) || (pw->joined == 0u))     { continue; }
        if (sim_pawn_need_act(&g_sim, p) == NEED_ACT_SLEEP) { continue; }
        t = (int)pw->tile;
        if ((t < 0) || (t >= WORLD_CELLS))               { continue; }
        r   = world_sight_radius(&g_world, t);
        if (r < SIM_WATCH_R) { r = SIM_WATCH_R; }
        col = t % WORLD_W;
        row = t / WORLD_W;
        for (dr = -r; dr <= r; ++dr) {
            int rr = row + dr;
            int dc;

            if ((rr < 0) || (rr >= WORLD_H)) { continue; }
            for (dc = -r; dc <= r; ++dc) {
                int cc = col + dc;

                if ((cc < 0) || (cc >= WORLD_W)) { continue; }
                g_eye[world_idx(cc, rr)] = 1u;
            }
        }
    }
}

/* Can a living, waking colonist see this tile from where it stands? Rebuilt
 * at most once a frame: pawns move on sim ticks, so the tick is the key, and
 * inside one frame it does not change. */
static int eye_now(int tile)
{
    uint32_t key = g_sim.tick + 1u;

    if (key != g_eye_key) {
        g_eye_key = key;
        eye_rebuild();
    }
    return (g_eye[tile] != 0u) ? 1 : 0;
}

/* 0, or how many tiles of dry ground lie between this one and the water that
 * is coming for it -- and 0 again wherever nobody is there to see it. */
static int adv_rank(int tile)
{
    const tide_t *t   = &g_world.tide;
    uint32_t      key = 1u | ((uint32_t)t->waterline << 1) |
                        ((uint32_t)(t->dir > 0) << 9) |
                        ((uint32_t)(t->sweeping != 0u) << 10);

    if (key != g_adv_key) {
        g_adv_key = key;
        adv_rebuild();
    }
    if (g_adv[tile] <= 1u)  { return 0; }
    /* the walk says where the water is going; this says whether
     * anybody is standing where they could watch it go there. */
    if (eye_now(tile) == 0) { return 0; }
    return (int)g_adv[tile] - 1;
}

/* The ground's tint with the coming water folded in: the damp it already
 * carries, or the rank's darkening, whichever is darker. Sand the sea is
 * about to take and sand it has just left look the same because they ARE the
 * same -- wet sand -- and which of the two a player is looking at is told by
 * WHICH SIDE OF THE WATER IT IS ON, and by the wash running over it. */
static int ground_coming(int col, int row, int wet, int adv)
{
    int lv;

    if ((adv <= 0) || (wet > 0)) { return wet; }
    /* HALF THE TILES IN A RANK TAKE THE NEXT RANK'S LIGHTER STEP, by the same
     * fixed hash the sand's grain uses. Five damp levels over six ranks put a
     * hard edge between two flat greys, and at 16 px cells that reads as
     * rectangles of shadow rather than as a shore -- dithering the boundary
     * halves every step and gives back the patchy look wet sand actually has. */
    if ((adv < ADV_TILES) && (tile_variant(col, row, 0x7A5Du, 2) == 0)) {
        lv = TW_DAMP(ADV_DAMP[adv + 1]);
    } else {
        lv = TW_DAMP(ADV_DAMP[adv]);
    }
    return (lv < wet) ? lv : wet;
}

int world_seen_now(int tile)
{
    return eye_now(tile);
}

/* KNOWN TO BE THERE, NEVER LOOKED AT. A discovery records a patch one tile
 * wider than anybody watched, and a telling passes on ground without its
 * look, so the colony can know a tile whose memory was never written. That
 * memory now reads `TW_KIND_UNSEEN` rather than the zero that used to mean
 * rock, so this can ask the memory itself instead of cross-checking the live
 * world -- which mattered because `menus.c` and `worldmap.c` read memory only
 * and have no live world to check against. */
static int memory_blank(int tile)
{
    return world_memory(&g_world, tile).kind == TW_KIND_UNSEEN;
}

/* Does (col, row) hold rock for the outcrop art? Off-map is open. */
static int rock_at(int col, int row)
{
    uint8_t k;

    if ((col < 0) || (row < 0) || (col >= WORLD_W) || (row >= WORLD_H)) { return 0; }
    /* REMEMBERED ROCK JOINS UP WITH REMEMBERED ROCK. Reading the live
     * kind here would draw an outcrop whose edges answered to stone the colony
     * has never seen. */
    k = world_memory(&g_world, world_idx(col, row)).kind;
    if (memory_blank(world_idx(col, row))) { return 0; }
    return (k == (uint8_t)K_WALL) || (k == (uint8_t)K_CONSTRUCTED);
}

/* Rock as one outcrop: the 4-neighbour mask (N1 E2 S4 W8) picks a piece that
 * runs to the edge toward other rock, a tile hash picks among its variants,
 * and concave corners get a notch overlay. Layout is in pack2bin's rock_rows. */
static void draw_rock(fb_t *fb, int col, int row, int px0, int py0, int ss, int wet)
{
    static const int NOTCH_DC[4] = { 1, 1, -1, -1 };   /* NE SE SW NW */
    static const int NOTCH_DR[4] = { -1, 1, 1, -1 };
    unsigned m = (unsigned)rock_at(col, row - 1) | ((unsigned)rock_at(col + 1, row) << 1) |
                 ((unsigned)rock_at(col, row + 1) << 2) | ((unsigned)rock_at(col - 1, row) << 3);
    uint32_t h = ((uint32_t)col * 83492791u) ^ ((uint32_t)row * 2654435761u);
    int      spr;
    int      c;

    h ^= h >> 15;
    if (m == 0u) {
        spr = SPR_ROCK_A + (int)(h % 3u);
    } else if (m == 15u) {
        spr = SPR_ROCK_SOLID + (int)(h % 3u);
    } else {
        spr = SPR_ROCK_EDGE_1_A + ((int)m - 1) * 2 + (int)(h & 1u);
    }
    tiles_draw_sprite_ex(fb, px0, py0,
                         fam_spr(FAM_SAND, tile_variant(col, row, 0xFA3Bu, FAM_BASES)),
                         ss, 16, wet);
    tiles_draw_sprite_ex(fb, px0, py0, spr, ss, 16, wet);
    for (c = 0; c < 4; ++c) {
        unsigned sides = (1u << c) | (1u << ((c + 1) % 4));   /* NE = N|E ... */

        if (((m & sides) == sides) && !rock_at(col + NOTCH_DC[c], row + NOTCH_DR[c])) {
            tiles_draw_sprite_ex(fb, px0, py0, SPR_ROCK_NOTCH_NE + c, ss, 16, wet);
        }
    }
}

/* THE DAY'S WEATHER, SHOWN IN THE WORLD AND NOWHERE ELSE.
 *
 * A reading of `sim_weather` once a scene: no sim state, no save, no hash.
 * WX_LOOK is the one place a kind of day picks its look; rain and storms are
 * a row each here (and a field, if they need drops or dark water), and every
 * drawing below reads only the row. Cheap by construction: leaning is the
 * same sprite blitted in a few row bands, each band shifted whole pixels;
 * streaks and sheen are a handful of sprite-pixel fills on a water cell.
 *
 * The lean is the wind's across-screen part. A wind straight up or down the
 * screen leans nothing sideways (the scene is seen from above and in front),
 * so on those sites the water's streaks carry the direction alone. */
typedef struct {
    uint8_t lean;       /* sprite px a prop's top leans downwind, 0 = upright */
    uint8_t gust;       /* extra px while a gust passes over it */
    uint8_t streak_in;  /* 1 water cell in n carries a wind streak, 0 = none */
    uint8_t sheen_in;   /* 1 water cell in n holds a still sheen line, 0 = none */
    uint8_t still;      /* the glints stop moving: glassy water */
    uint8_t glint_rows; /* of the glint sprite's 16 rows, how many show */
    uint8_t rain;       /* drops on the screen at once, 0 = dry */
} wx_look_t;

#define WX_STORM ((int)SITE_DAY_COUNT)   /* the storm's own row, after the days */

static const wx_look_t WX_LOOK[SITE_DAY_COUNT + 1] = {
    [SITE_DAY_ORDINARY] = { 0u, 0u, 0u, 0u, 0u, 16u,   0u },   /* today's look */
    [SITE_DAY_WINDY]    = { 4u, 2u, 2u, 0u, 0u, 16u,   0u },   /* TUNE */
    [SITE_DAY_CALM]     = { 0u, 0u, 0u, 3u, 1u,  8u,   0u },   /* TUNE */
    [WX_STORM]          = { 6u, 3u, 1u, 0u, 0u, 16u, 240u },   /* TUNE */
};

#define WX_BAND       4      /* source rows shifted as one; 4 blits a cell */
#define WX_GUST_MS    (WORK_SWING_MS * 2u)   /* TUNE: one step of a gust */
#define WX_GUST_STEPS 6u     /* TUNE: a gust passes a cell once in this many */
#define WX_STREAK_MS  (GLINT_MS * 2u)        /* TUNE: a streak's step */
#define WX_STREAK_LEN 9      /* TUNE: sprite px, head to tail */
#define WX_HEAD_C     PAL_SEA6     /* a whitecap, the sea's palest */
#define WX_TAIL_C     PAL_SEA5     /* its streak */
#define WX_SHEEN_C    PAL_SEA5     /* a glassy day's sheen */
#define WX_SHEEN_LEN  7      /* TUNE: sprite px */

static const wx_look_t *g_wx = &WX_LOOK[SITE_DAY_ORDINARY];
static int g_wind_dx;
static int g_wind_dy;
static int g_wx_force = -1;   /* --debug-weather: a kind for the pictures */

int draw_weather_args(int argc, char **argv)
{
    static const char *const NAME[SITE_DAY_COUNT + 1] = {
        [SITE_DAY_ORDINARY] = "ORDINARY", [SITE_DAY_WINDY] = "WINDY",
        [SITE_DAY_CALM] = "CALM", [WX_STORM] = "STORM" };
    int i;
    int k;

    static const char *const SEASON[SIM_SEASON_COUNT] = {
        "THAW", "HIGH", "TURN", "DARK" };

    for (i = 1; (i + 1) < argc; ++i) {
        if (strcmp(argv[i], "--dev-season") != 0) { continue; }
        for (k = 0; k < (int)SIM_SEASON_COUNT; ++k) {
            if (strcmp(argv[i + 1], SEASON[k]) == 0) { g_season_force = k; }
        }
        if (g_season_force < 0) {
            (void)printf("notice: --dev-season wants THAW, HIGH, TURN or DARK\n");
            return 0;
        }
    }
    for (i = 1; (i + 1) < argc; ++i) {
        if (strcmp(argv[i], "--debug-weather") != 0) { continue; }
        for (k = 0; k <= WX_STORM; ++k) {
            if (strcmp(argv[i + 1], NAME[k]) == 0) { g_wx_force = k; return 1; }
        }
        (void)printf("notice: --debug-weather wants WINDY, CALM, ORDINARY or STORM\n");
        return 0;
    }
    return 1;
}

static int wx_still(void) { return (int)g_wx->still; }

/* A water or sand surface over the ground. On a glassy day the glints thin
 * to half a sprite -- the top half or the bottom by tile, so no banding --
 * which keeps deep water glinting and a wading bed a bed. */
static void draw_surface(fb_t *fb, int px0, int py0, int spr, int ss, int col, int row)
{
    int rows = (int)g_wx->glint_rows;
    int y0;

    if (spr < 0) { return; }
    if (((spr != SPR_GLINT_A) && (spr != SPR_GLINT_B)) || (rows >= 16)) {
        tiles_draw_sprite_ex(fb, px0, py0, spr, ss, 16, 0);
        return;
    }
    y0 = (((col + (row >> 1)) & 1) != 0) ? (16 - rows) : 0;
    tiles_draw_sprite_slice(fb, px0, py0 + (y0 * ss), spr, ss, y0, rows, 0);
}

static void wx_frame(void)
{
    int day = (g_wx_force >= 0)      ? g_wx_force
              : (g_sim.blowing != 0u) ? WX_STORM : (int)sim_weather(&g_sim, &g_world);

    g_wx = &WX_LOOK[day];
    site_wind_vec(site_wind_dir(&g_world.site), &g_wind_dx, &g_wind_dy);
}

/* How far (col, row)'s prop leans now, signed sprite px at its top. The gust
 * reaches a cell later the further downwind it stands, so it runs across a
 * field the way the wind does. */
static int wx_lean(int col, int row)
{
    int      lean;
    uint32_t t;
    int      along;

    if ((g_wx->lean == 0u) || (g_wind_dx == 0)) { return 0; }
    along = (col * g_wind_dx) + (row * g_wind_dy) + 1024;   /* kept positive */
    t     = (uint32_t)(g_now_ms / WX_GUST_MS) + (WX_GUST_STEPS * 64u) - (uint32_t)along;
    lean  = (int)g_wx->lean + (((t % WX_GUST_STEPS) == 0u) ? (int)g_wx->gust : 0);
    return lean * g_wind_dx;
}

/* Sprite `spr`, whose bottom row stands `above` source px over the ground, of
 * a prop `tall` px high whose top leans `lean` px: bands of rows shifted by
 * their height. The foot never moves. */
static void draw_leaned(fb_t *fb, int px, int py, int spr, int ss, int wet,
                        int above, int tall, int lean)
{
    int r;

    if (lean == 0) {
        tiles_draw_sprite_ex(fb, px, py, spr, ss, 16, wet);
        return;
    }
    for (r = 0; r < 16; r += WX_BAND) {
        int h   = above + 16 - r - (WX_BAND / 2);
        int mag = (((lean < 0) ? -lean : lean) * h + (tall / 2)) / tall;

        tiles_draw_sprite_slice(fb, px + (((lean < 0) ? -mag : mag) * ss), py + (r * ss),
                                spr, ss, r, WX_BAND, wet);
    }
}

/* One sprite pixel of a water mark, wrapped inside the cell. */
static void wx_dot(fb_t *fb, int px0, int py0, int ss, int x, int y, uint32_t c)
{
    fill_rect(fb, px0 + ((x & 15) * ss), py0 + ((y & 15) * ss), ss, ss, c);
}

/* The water's face today: on a windy day a streak with a white head at its
 * downwind end runs with the wind; on a calm day a still line of sheen. */
static void draw_wx_water(fb_t *fb, int col, int row, int px0, int py0, int ss)
{
    uint32_t h = (uint32_t)tile_variant(col, row, 0x57EAu, 65536);
    int      x = (int)(h & 15u);
    int      y = (int)((h >> 4) & 15u);
    int      k;

    if ((g_wx->streak_in != 0u) && ((h >> 8) % g_wx->streak_in) == 0u) {
        uint32_t c    = tiles_pal_colour(WX_HEAD_C);
        uint32_t tail = tiles_pal_colour(WX_TAIL_C);
        int      step = (int)(((uint32_t)(g_now_ms / WX_STREAK_MS) + (h >> 12)) & 7u) * 2;

        x += step * g_wind_dx;
        y += step * g_wind_dy;
        /* the head: a white cap two pixels across the wind and two along,
         * so the front is the heavy end */
        wx_dot(fb, px0, py0, ss, x, y, c);
        wx_dot(fb, px0, py0, ss, x - g_wind_dy, y + g_wind_dx, c);
        wx_dot(fb, px0, py0, ss, x + g_wind_dy, y - g_wind_dx, c);
        wx_dot(fb, px0, py0, ss, x - g_wind_dx - g_wind_dy, y - g_wind_dy + g_wind_dx, c);
        for (k = 1; k < WX_STREAK_LEN; ++k) {
            if ((k == 5) && ((h & 0x10000u) == 0u)) { continue; }   /* broken, not ruled */
            wx_dot(fb, px0, py0, ss, x - (k * g_wind_dx), y - (k * g_wind_dy),
                   (k < 3) ? c : tail);
        }
    }
    if ((g_wx->sheen_in != 0u) && ((h >> 8) % g_wx->sheen_in) == 0u) {
        uint32_t c = tiles_pal_colour(WX_SHEEN_C);

        for (k = 0; k < WX_SHEEN_LEN; ++k) {
            if ((x + k) < 16) { wx_dot(fb, px0, py0, ss, x + k, y, c); }
        }
    }
}

/* THE LONG SWELL, days ahead of a storm: pale crests far apart, rolling in and
 * bending to lie along the shore. Each open-sea tile knows how far off the
 * land is; a crest is a line of equal distance, moving in. */
#define SWELL_GAP     40     /* TUNE: sprite px, crest to crest */
#define SWELL_STEP_MS 200u   /* TUNE: ms a sprite px */
#define SWELL_FAR     60

static uint8_t  g_swell[WORLD_CELLS];   /* tiles from the land, 0 on it */
static uint32_t g_swell_seed;
static int      g_swell_made;

static void swell_measure(void)
{
    int i;
    int k;

    if ((g_swell_made != 0) && (g_swell_seed == g_world.seed)) { return; }
    g_swell_made = 1;
    g_swell_seed = g_world.seed;
    for (i = 0; i < WORLD_CELLS; ++i) {
        g_swell[i] = (g_world.kind[i] == (uint8_t)K_SEA) ? (uint8_t)SWELL_FAR : 0u;
    }
    /* Two sweeps, there and back: steps across, not corners. */
    for (k = 0; k < WORLD_CELLS; ++k) {
        if (((k % WORLD_W) > 0) && (g_swell[k - 1] < g_swell[k])) {
            g_swell[k] = (uint8_t)(g_swell[k - 1] + 1u);
        }
        if ((k >= WORLD_W) && (g_swell[k - WORLD_W] < g_swell[k])) {
            g_swell[k] = (uint8_t)(g_swell[k - WORLD_W] + 1u);
        }
    }
    for (k = WORLD_CELLS - 1; k >= 0; --k) {
        if (((k % WORLD_W) < (WORLD_W - 1)) && (g_swell[k + 1] < g_swell[k])) {
            g_swell[k] = (uint8_t)(g_swell[k + 1] + 1u);
        }
        if ((k < (WORLD_CELLS - WORLD_W)) && (g_swell[k + WORLD_W] < g_swell[k])) {
            g_swell[k] = (uint8_t)(g_swell[k + WORLD_W] + 1u);
        }
    }
}

/* The distance at a tile's north-west corner, in quarter tiles. */
static int swell_corner(int col, int row)
{
    int sum = 0;
    int k;

    for (k = 0; k < 4; ++k) {
        int c = col - (k & 1);
        int r = row - (k >> 1);

        c = (c < 0) ? 0 : ((c >= WORLD_W) ? (WORLD_W - 1) : c);
        r = (r < 0) ? 0 : ((r >= WORLD_H) ? (WORLD_H - 1) : r);
        sum += (int)g_swell[world_idx(c, r)];
    }
    return sum;
}

static void draw_swell(fb_t *fb, int col, int row, int px0, int py0, int ss)
{
    int c[4];
    int run;
    int lo;
    int hi;
    int x;
    int y;

    if ((sim_storm_signs(&g_world) == 0u) || (g_sim.blowing != 0u)) { return; }
    if (g_world.kind[world_idx(col, row)] != (uint8_t)K_SEA)        { return; }
    swell_measure();
    c[0] = swell_corner(col, row);
    c[1] = swell_corner(col + 1, row);
    c[2] = swell_corner(col, row + 1);
    c[3] = swell_corner(col + 1, row + 1);
    run  = (int)((g_now_ms / SWELL_STEP_MS) % (uint64_t)SWELL_GAP);
    /* No crest in this tile, the usual case: nothing to work out. A corner is
     * 4 px, and the bow and the crest's own width are up to 4 more. */
    lo = hi = c[0];
    for (x = 1; x < 4; ++x) {
        if (c[x] < lo) { lo = c[x]; }
        if (c[x] > hi) { hi = c[x]; }
    }
    lo = (lo * 4) + run;
    hi = (hi * 4) + run + 2;
    if (((lo % SWELL_GAP) > 2) && ((lo / SWELL_GAP) == (hi / SWELL_GAP))) { return; }
    for (y = 0; y < 16; ++y) {
        int a = (c[0] * (16 - y)) + (c[2] * y);
        int b = (c[1] * (16 - y)) + (c[3] * y);

        for (x = 0; x < 16; ++x) {
            /* quarter tiles x 256 down to sprite px, plus a slow bow */
            int wx = (col * 16) + x;
            int wy = (row * 16) + y;
            int d  = ((a * (16 - x)) + (b * x)) / 64;
            int p  = (d + run + (((wx + wy) / 9) % 3)) % SWELL_GAP;

            if (p > 2)                                        { continue; }
            if ((tile_variant(wx / 6, wy / 6, 0x51E1u, 5)) == 0) { continue; }   /* broken */
            wx_dot(fb, px0, py0, ss, x, y,
                   tiles_pal_colour((p == 0) ? PAL_SEA6 : PAL_SEA5));
        }
    }
}

/* THE RAIN: broken streaks over the ground the colony has seen, slanted by the
 * wind, each drop somewhere new every step. */
#define RAIN_STEP_MS 66u    /* TUNE */

static void draw_rain(fb_t *fb)
{
    uint32_t step = (uint32_t)(g_now_ms / RAIN_STEP_MS);
    uint32_t pale = tiles_pal_colour(PAL_SEA6);
    uint32_t dim  = tiles_pal_colour(PAL_SEA4);
    int      u    = (g_scale >= 2) ? (g_scale / 2) : 1;
    uint32_t i;

    for (i = 0u; i < (uint32_t)g_wx->rain; ++i) {
        uint32_t h = (((step + (i % 3u)) / 3u) * 2654435761u) ^ (i * 2246822519u);
        int      x;
        int      y;
        int      col;
        int      row;
        int      k;

        h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
        x = (int)(h % (uint32_t)fb->w) + ((int)((step + i) % 3u) * 6 * u * g_wind_dx);
        y = (int)((h >> 12) % (uint32_t)(fb->h - BAR_H)) + ((int)((step + i) % 3u) * 12 * u);
        if ((x < 0) || (y < 0)) { continue; }
        col = g_vx + ((x - view_x0()) / (TILE_W * g_scale));
        row = g_vy + ((y - view_y0()) / (TILE_H * g_scale));
        if ((col < 0) || (row < 0) || (col >= WORLD_W) || (row >= WORLD_H)) { continue; }
        if (!vis_seen(g_world.vis, world_idx(col, row), TW_VIEWER_COLONY))   { continue; }
        for (k = 0; k < 4; ++k) {
            int xx = x + (k * u * g_wind_dx);
            int yy = y + (k * 3 * u);

            if ((xx < 0) || ((xx + u) > fb->w) || ((yy + (3 * u)) > (fb->h - BAR_H))) { break; }
            fill_rect(fb, xx, yy, u, 3 * u, (k >= 1) ? pale : dim);
        }
    }
}

/* A tree, picked by a tile hash: three tall kinds (TOP, MID, BOT) and the
 * two-cell scrub (TOP, BOT). It stands up into the cells above, so it is
 * never tinted by the water at its foot. */
static const int TREE_KIND[4][2] = {   /* top sprite, cells */
    { SPR_TREE_PINE_TOP, 3 }, { SPR_TREE_SPIRE_TOP, 3 },
    { SPR_TREE_BROAD_TOP, 3 }, { SPR_TREE_SCRUB_TOP, 2 } };

static int tree_kind(int col, int row)
{
    uint32_t h = ((uint32_t)col * 2246822519u) ^ ((uint32_t)row * 3266489917u);

    h ^= h >> 16;
    return (int)(h % 4u);
}

static void draw_tree(fb_t *fb, int col, int row, int px0, int py0, int ss)
{
    int lean = wx_lean(col, row);
    int k    = tree_kind(col, row);
    int c;

    tiles_sprites_plants(g_plant_tree);
    for (c = 0; c < TREE_KIND[k][1]; ++c) {
        int up = TREE_KIND[k][1] - 1 - c;   /* cells above the foot */

        draw_leaned(fb, px0, py0 - (up * 16 * ss), TREE_KIND[k][0] + c, ss, 0,
                    up * 16, TREE_KIND[k][1] * 16, lean);
    }
    tiles_sprites_plants(-1);
}

/* THE FIRE'S FRAMES, on the wall clock: three frames held 120-160 ms in
 * an uneven order, so the flame never beats in step (the guide). */
static const uint8_t FIRE_SEQ[6]    = { 0u, 1u, 2u, 1u, 0u, 2u };
static const uint8_t FIRE_SEQ_MS[6] = { 140u, 120u, 160u, 130u, 150u, 120u };  /* TUNE */
#define FIRE_CYCLE_MS 820u   /* the sum of FIRE_SEQ_MS */
#define FIRE_UP       3      /* TUNE: sprite px a loose fire is drawn up its tile */

/* Steps since the clock began: the frame is FIRE_SEQ[step % 6]. */
static uint32_t fire_step(void)
{
    uint32_t t = (uint32_t)(g_now_ms % FIRE_CYCLE_MS);
    uint32_t k = 0u;

    while ((k < 5u) && (t >= FIRE_SEQ_MS[k])) {
        t -= FIRE_SEQ_MS[k];
        k++;
    }
    return ((uint32_t)(g_now_ms / FIRE_CYCLE_MS) * 6u) + k;
}

static int fire_frame(void)
{
    return (int)FIRE_SEQ[fire_step() % 6u];
}

/* The camp's piece for a cell of its 3x3 -- a sailcloth tent, the wood,
 * the hearth and a woven windbreak -- top row first:
 *     TENT_TL   TENT_TR  LOGS
 *     TENT_BL   TENT_BR  HEARTH
 *     WATTLE_L  (gate)   WATTLE_R
 * -1 for the open gateway. Blueprint pieces while it is unfinished. */
static int camp_piece(int dc, int dr)
{
    static const int DONE[3][3] = {
        { SPR_CAMP_TENT_TL,  SPR_CAMP_TENT_TR, SPR_CAMP_LOGS },
        { SPR_CAMP_TENT_BL,  SPR_CAMP_TENT_BR, SPR_CAMP_HEARTH_A },
        { SPR_CAMP_WATTLE_L, -1,               SPR_CAMP_WATTLE_R } };
    static const int BP[3][3] = {
        { SPR_CAMP_BP_TENT_TL,  SPR_CAMP_BP_TENT_TR, SPR_CAMP_BP_LOGS },
        { SPR_CAMP_BP_TENT_BL,  SPR_CAMP_BP_TENT_BR, SPR_CAMP_BP_HEARTH_A },
        { SPR_CAMP_BP_WATTLE_L, -1,                  SPR_CAMP_BP_WATTLE_R } };
    int spr;

    if (g_sim.camp.state == (uint8_t)CAMP_DONE) {
        spr = DONE[dr + 1][dc + 1];
        if (g_sim.camp.screen == (uint8_t)SCREEN_UP) {
            if (spr == SPR_CAMP_WATTLE_L) { return SPR_SCREEN_L; }
            if (spr == SPR_CAMP_WATTLE_R) { return SPR_SCREEN_R; }
        }
        /* A hearth with no wood is cold. */
        if ((spr == SPR_CAMP_HEARTH_A) && !sim_hearth_lit(&g_sim)) { return SPR_CAMP_HEARTH_COLD; }
        if (spr == SPR_CAMP_HEARTH_A) { spr += fire_frame(); }
        return spr;
    }
    return BP[dr + 1][dc + 1];
}

/* A per-tile pick among `n` variants, fixed for the tile. */
static int tile_variant(int col, int row, unsigned salt, int n)
{
    uint32_t h = ((uint32_t)col * 2654435761u) ^ ((uint32_t)row * 40503u) ^ salt;

    h ^= h >> 13;
    h *= 2246822519u;
    h ^= h >> 16;
    return (int)(h % (uint32_t)n);
}

/* REEDS: two cells tall like the scrub tree, three kinds by tile, standing
 * into the cell above, so never tinted by the water at their feet. */
static void draw_reeds(fb_t *fb, int col, int row, int px0, int py0, int ss)
{
    int top  = SPR_REEDS_A_TOP + (2 * tile_variant(col, row, 0x4EEDu, 3));
    int lean = wx_lean(col, row);

    tiles_sprites_plants(g_plant_grass);
    draw_leaned(fb, px0, py0 - (16 * ss), top, ss, 0, 16, 32, lean);
    draw_leaned(fb, px0, py0, top + 1, ss, 0, 0, 32, lean);
    tiles_sprites_plants(-1);
}

/* Under water, as the ground pieces see it. */
static int water_class(int cls)
{
    return (cls != (int)GC_NONE) && ((cls / GC_TIER) < GC_LAND);
}

static int wash_water(gcell_t g)
{
    return water_class((int)g.cls);
}

/* Grass or a low bush, by tile, so the cover is not one stamp. */
static void draw_tussock(fb_t *fb, int col, int row, int px0, int py0, int ss)
{
    tiles_sprites_plants(g_plant_grass);
    draw_leaned(fb, px0, py0,
                ((((unsigned)col * 5u) + ((unsigned)row * 3u)) % 3u == 0u)
                ? SPR_BUSH : SPR_TUSSOCK, ss, 0, 0, 16, wx_lean(col, row));
    tiles_sprites_plants(-1);
}

/* FOAM on the flood's leading edge: on a water tile, along each side that
 * faces ground the rising tide takes next (flood.c's front). It follows the
 * line the ground pieces draw: the edge's wobble, and a cut corner's
 * diagonal where the land has taken one. */
static void draw_foam(fb_t *fb, int tile, int px0, int py0, int ss)
{
    unsigned sides = flood_foam_sides(tile);
    int      frame = (int)((g_now_ms / GLINT_MS) & 1u);
    int      col   = tile % WORLD_W;
    int      row   = tile / WORLD_W;
    int      tri[4];
    gcell_t  from[4];
    gcell_t  me;
    int      d;
    int      q;

    if (sides == 0u) { return; }
    me = gcell(col, row);
    ground_cuts(col, row, me, tri, from);
    for (d = 0; d < 4; ++d) {
        int h;

        if ((sides & (1u << d)) == 0u) { continue; }
        for (h = 0; h < 2; ++h) {
            /* a corner cut by shallower water leaves the land's edge straight */
            if ((tri[QOF[d][h]] != 0) && (wash_water(from[QOF[d][h]]) == 0)) { continue; }
            if (water_class(far_class(col, row, me, gcell(col + SDC[d], row + SDR[d]), d, h))) {
                continue;
            }
            tiles_draw_sprite_ex(fb, px0, py0,
                                 SPR_FOAM_EN000 + (((((d * 2) + h) * 2)
                                                    + edge_wobble(col, row, d)) * 2) + frame,
                                 ss, 16, 0);
        }
    }
    for (q = 0; q < 4; ++q) {
        unsigned near = (1u << q) | (1u << ((q + 1) % 4));   /* NE = N|E ... */

        if ((tri[q] == 0) || ((sides & near) == 0u))  { continue; }
        if (wash_water(from[q]) != 0)                 { continue; }
        tiles_draw_sprite_ex(fb, px0, py0, SPR_FOAM_TRNE000 + (cut_piece(col, row, me, tri, q) * 2) + frame,
                             ss, 16, 0);
    }
}

/* The foam on a dry cell's own ground, where the water has cut its corner:
 * the same front, on the land's side of the tile's edge. */
static void draw_foam_cuts(fb_t *fb, int col, int row, int px0, int py0, int ss)
{
    int     frame = (int)((g_now_ms / GLINT_MS) & 1u);
    int     tri[4];
    gcell_t from[4];
    gcell_t me = gcell(col, row);
    int     q;

    if (me.cls == GC_NONE) { return; }
    ground_cuts(col, row, me, tri, from);
    for (q = 0; q < 4; ++q) {
        int ta;
        int tb;

        if ((tri[q] == 0) || (wash_water(from[q]) == 0)) { continue; }
        /* a cut has both its sides on the map: off it counts as more of us */
        ta = world_idx(col + QS1[q][0], row + QS1[q][1]);
        tb = world_idx(col + QS2[q][0], row + QS2[q][1]);
        if (((flood_foam_sides(ta) & (1u << ((q + 2) % 4))) == 0u) &&
            ((flood_foam_sides(tb) & (1u << ((q + 3) % 4))) == 0u)) { continue; }
        tiles_draw_sprite_ex(fb, px0, py0,
                             SPR_FOAM_IRNE000 + (cut_piece(col, row, me, tri, q) * 2) + frame, ss, 16, 0);
    }
}

/* THE WASH, WHICH IS THE MOTION BETWEEN BAND STEPS.
 *
 * The damp band says where the water is going; on its own it is a still
 * picture that changes once every `site_band_step_ticks` and then jumps. The
 * wash is what fills that interval: a wave runs up the first rank of dry
 * sand, reaches, drains and is gone, on the WALL CLOCK -- about a second and
 * a half a wave, which is what a shore does and which no tide speed should
 * change. It is the same cadence bucket the glints already redraw on, so it
 * adds no frames.
 *
 * WHAT THE TIDE ITSELF CONTRIBUTES IS REACH. `tide_ticks_to_rise` counts down
 * to the next band step; inside `WASH_SOON` of it the wave runs a rank
 * further and stops drawing back. So the last seconds before the water jumps
 * look different from the first, and the difference is the thing the player
 * is being warned by. */
#define WASH_MS     380u  /* TUNE: one frame of the wash; four make a wave */
#define WASH_FRAMES 4u    /* A, B, C and the bare sand after it drains */
#define WASH_SOON   80u   /* TUNE: ticks before a band step -- the wave reaches */

static unsigned wash_soon(void)
{
    return (tide_ticks_to_rise(&g_world) <= WASH_SOON) ? 1u : 0u;
}

/* The wash on the first rank of dry ground the water is coming for, and
 * only toward the water itself: a wash between two dry cells ruled the
 * flats into squares where several creek cells flooded at once. It starts
 * where the ground pieces put the water's edge -- the side's wobble, or a
 * cut corner's diagonal -- so the water's own edge is the only line. */
static void draw_wash(fb_t *fb, int col, int row, int adv,
                      int px0, int py0, int ss)
{
    unsigned soon  = wash_soon();
    unsigned frame = (unsigned)(g_now_ms / WASH_MS) % WASH_FRAMES;
    int      tri[4];
    gcell_t  from[4];
    gcell_t  me;
    int      d;
    int      q;

    if (adv != 1) { return; }
    /* The fourth frame is the sand bare again -- except in the last ticks
     * before the step, when the sea holds at its furthest reach. */
    if ((frame >= 3u) && (soon == 0u)) { return; }
    if (frame >= 3u)                   { frame = 2u; }
    me = gcell(col, row);
    ground_cuts(col, row, me, tri, from);
    for (d = 0; d < 4; ++d) {
        int v;
        int h;

        if (wash_water(gcell(col + SDC[d], row + SDR[d])) == 0) { continue; }
        v = edge_wobble(col, row, d);
        for (h = 0; h < 2; ++h) {
            if (tri[QOF[d][h]] != 0) { continue; }
            tiles_draw_sprite_ex(fb, px0, py0,
                                 SPR_WASH_EN00_A + ((((((d * 2) + h) * 2) + v) * 3)
                                                    + (int)frame),
                                 ss, 16, 0);
        }
    }
    for (q = 0; q < 4; ++q) {
        if ((tri[q] == 0) || (wash_water(from[q]) == 0)) { continue; }
        tiles_draw_sprite_ex(fb, px0, py0, SPR_WASH_TRNE00_A + (cut_piece(col, row, me, tri, q) * 3) + (int)frame,
                             ss, 16, 0);
    }
}

/* THE FOOD'S ART, all in this one place. Beds and samphire come in two
 * looks, picked by tile, so a patch is not one stamp; both foods share a pile
 * and a carry icon. The RAKE and GATHER marks borrow the CUT badge. */
enum { FOOD_ART_COCKLE_BED, FOOD_ART_COCKLE_RAKED, FOOD_ART_SAMPHIRE,
       FOOD_ART_SAMPHIRE_CUT, FOOD_ART_PILE, FOOD_ART_CARRY, FOOD_ART_BADGE };

static int food_art(int what, int col, int row)
{
    switch (what) {
    case FOOD_ART_COCKLE_BED:   return SPR_COCKLE_BED_A + tile_variant(col, row, 0xC0C1u, 2);
    case FOOD_ART_COCKLE_RAKED: return SPR_COCKLE_BED_RAKED;
    case FOOD_ART_SAMPHIRE:     return SPR_SAMPHIRE_A + tile_variant(col, row, 0x5A3Fu, 2);
    case FOOD_ART_SAMPHIRE_CUT: return SPR_SAMPHIRE_PICKED;
    case FOOD_ART_PILE:         return SPR_FOOD_PILE;
    case FOOD_ART_CARRY:        return SPR_CARRY_FOOD;
    default:                    return SPR_BADGE_CUT;
    }
}

/* The work badge for a mark, or -1. */
static int work_badge(uint8_t d)
{
    if (d == DESIG_DIG)    { return SPR_BADGE_DIG; }
    if (d == DESIG_CUT)    { return SPR_BADGE_CUT; }
    if ((d == DESIG_RAKE) || (d == DESIG_GATHER)) { return food_art(FOOD_ART_BADGE, 0, 0); }
    if (d == DESIG_QUARRY) { return SPR_BADGE_QUARRY; }
    if (d == DESIG_CHOP)   { return SPR_BADGE_CHOP; }
    return -1;
}

/* Piles lie on the ground, stacked a little apart when a tile holds more
 * than one kind: stone, wood, clay, reed, food. `piles` is the memory's
 * bitmask (bit k-1 for kind k). */
static void draw_piles(fb_t *fb, int tile, uint8_t piles, int px0, int py0, int ss, int wet)
{
    unsigned wood = world_items(&g_world, tile, ITEM_WOOD);
    int SPR[ITEM_KINDS];
    int step = (TILE_W * g_scale) / 8;
    int n    = 0;
    int k;

    SPR[ITEM_NONE]     = -1;
    SPR[ITEM_STONE]    = SPR_STONE_PILE;
    /* Too little for a fire looks it. */
    SPR[ITEM_WOOD]     = ((wood > 0u) && (wood < SIM_FIRE_LIGHT_WOOD)) ? SPR_WOOD_FEW : SPR_WOOD_PILE;
    SPR[ITEM_CLAY]     = SPR_CLAY_PILE;
    SPR[ITEM_REED]     = SPR_REED_PILE;
    SPR[ITEM_COCKLES]  = food_art(FOOD_ART_PILE, 0, 0);
    SPR[ITEM_SAMPHIRE] = food_art(FOOD_ART_PILE, 0, 0);
    for (k = ITEM_NONE + 1; k < ITEM_KINDS; ++k) {
        if ((piles & (1u << (unsigned)(k - 1))) == 0u) { continue; }
        tiles_draw_sprite_ex(fb, px0 + (n * step), py0 + (n * step), SPR[k], ss, 16, wet);
        n++;
    }
}

/* Is `tile` the camp or its refuge ring? The camp's own bell is at its gate,
 * so the refuge region there gets no second one. */
static int camp_ring(int tile)
{
    int dc;
    int dr;

    if ((g_sim.camp.state != (uint8_t)CAMP_DONE) || (g_sim.camp.centre < 0)) { return 0; }
    dc = (tile % WORLD_W) - ((int)g_sim.camp.centre % WORLD_W);
    dr = (tile / WORLD_W) - ((int)g_sim.camp.centre / WORLD_W);
    return (dc >= -2) && (dc <= 2) && (dr >= -2) && (dr <= 2);
}

static void draw_camp_cell(fb_t *fb, int tile, int px0, int py0, int ss, int wet)
{
    int dc  = (tile % WORLD_W) - ((int)g_sim.camp.centre % WORLD_W);
    int dr  = (tile / WORLD_W) - ((int)g_sim.camp.centre / WORLD_W);
    int spr = camp_piece(dc, dr);

    /* The gateway's bell is drawn over the people in it: draw_gate_bell. */
    if (spr >= 0) {
        tiles_draw_sprite_ex(fb, px0, py0, spr, ss, 16, wet);
    }
}

/* Changes whenever the scene would look different with no sim tick and no
 * input: the work swing, the camp fire, the water's glints, the message line
 * coming or going. The frame loop skips the redraw while it holds, so an
 * animation on the wall clock must be folded in here. */
uint32_t scene_anim_key(void)
{
    uint32_t msg = ((g_msg != NULL) && (g_now_ms < g_msg_until_ms)) ? 1u : 0u;
    /* Only while one is on screen: the splash runs faster than everything
     * else here, and folding it in unconditionally would redraw the scene at
     * its rate all run long. */
    uint32_t spl = (splash_showing() != 0)
                   ? (uint32_t)(g_now_ms / SPLASH_FRAME_MS) : 0u;

    return (uint32_t)(g_now_ms / PEOPLE_Q_MS) ^
           ((g_wx->rain != 0u) ? ((uint32_t)(g_now_ms / RAIN_STEP_MS) << 9) : 0u) ^
           (fire_step() << 12) ^
           ((uint32_t)(g_now_ms / GLINT_MS) << 22) ^ (msg << 31) ^
           (spl << 17) ^
           /* the wash's wave, slower than the glints, so it costs no
            * redraw the glints were not already paying for. */
           ((uint32_t)(g_now_ms / WASH_MS) << 5) ^
           ((uint32_t)g_msg_until_ms << 7);   /* a new message moves its end */
}

/* THE DEBRIS LINE AT THE HIGH-WATER MARK, AND IT IS THE PLAYER'S
 * EVIDENCE.
 *
 * Safe ground is now the highest water the colony has WATCHED plus a band, and
 * the map must not state height, so the rule has to be readable off
 * the GROUND or it is not fair. It is: the tide leaves a strandline, and the
 * one on the band the colony's own mark stands on is the line it is reasoning
 * from. Above the wrack is where the camp may stand.
 *
 * IT IS WHERE THE WATER ACTUALLY STOOD, and getting there took two goes. The
 * first draft drew every tile at the mark's band, and the shore is a RAMP,
 * so on a gentle slope one band is a strip tens of tiles deep -- wrack
 * over half the marsh. The second asked for a lower NEIGHBOUR, and the
 * platform's noise put a dip beside ground half a mile inland, so wrack turned
 * up where no sea has ever been. What settles it is the rule used everywhere
 * else: a tile is under water when its band is below the
 * line AND THE WATER CAN REACH IT. `tide_water_reaches` at the mark's waterline
 * is that question already answered, and the strandline is the dry ground
 * beside its answer -- one tile wide, hugging the creeks and the open shore,
 * and nowhere else. Two tiles in three carry it, by the same `tile_variant`
 * hash the sand uses: broken and organic, which is what a strandline looks
 * like and is also why it is not a drawn height line, which the map must not show.
 *
 * DRAWING ONLY: no sim state, no save, no hash. It is a reading of
 * `sim_high_water_mark` and the tile's band, and it appears only once the
 * colony has a mark, so it says nothing the colony has not earned. When the
 * sea beats the mark the line moves up a band, which is the belief changing
 * where the player can see it. Real wrack (`world->strand`, laid where the sea
 * actually left something) wins the cell: that is an object, this is a line. */
#define MARK_LINE_IN 3   /* TUNE: of every 3 tiles on the band, 2 carry wrack */

/* Where the water stood when it was at `level`, cached: it is a flood fill over
 * 9,604 cells and a level moves a handful of times in a run. */
typedef struct {
    uint8_t  reach[WORLD_CELLS];
    uint32_t seed;
    uint8_t  level;   /* 0 = nothing cached */
} drift_line_t;

static int on_line(drift_line_t *ln, uint8_t level, int tile, int col, int row, int thin);

static drift_line_t g_mark_ln;
static drift_line_t g_storm_ln;

/* Islands of one world share its seed, so the seed alone can't tell one
 * island's cached shapes from the next one's. */
void draw_world_forget(void)
{
    g_mark_ln.level  = 0u;
    g_storm_ln.level = 0u;
    g_swell_made     = 0;
    g_levee_built    = 0;
}

static int mark_line(int tile, int col, int row)
{
    return on_line(&g_mark_ln, sim_high_water_mark(&g_sim), tile, col, row, 0);
}

/* THE LINE THE LAST GREAT STORM LEFT, there from the first day: silver wood
 * above anything the colony has seen the water do. Nobody says what it means.
 * It is where the first storm will come to; after one, the wrack on it is new
 * and it is as high as that storm came. */
static int storm_line(int tile, int col, int row)
{
    uint8_t level = (g_sim.storm_mark != 0u)
                        ? g_sim.storm_mark
                        : (uint8_t)(g_world.site.tide_bands + SIM_SURGE_BANDS);

    return on_line(&g_storm_ln, level, tile, col, row, 1);
}

static int on_line(drift_line_t *ln, uint8_t mark, int tile, int col, int row, int thin)
{
    int d;

    /* No mark means no line, and it also means a NEW RUN: dropping the cache
     * here is what stops the next colony inheriting the last one's shoreline
     * when its mark happens to land on the same band. */
    if (mark == 0u)                        { ln->level = 0u; return 0; }
    if (world_band(&g_world, tile) != (uint16_t)mark)   { return 0; }
    if (world_water_state(&g_world, tile) != WATER_DRY) { return 0; }
    if (g_world.kind[tile] != (uint8_t)K_FLOOR)         { return 0; }
    if (g_world.prop[tile] != (uint8_t)PROP_NONE)       { return 0; }
    if ((tile_variant(col, row, 0x2B1Du, MARK_LINE_IN) == 0) == (thin == 0)) { return 0; }
    if ((ln->level != mark) || (ln->seed != g_world.seed)) {
        tide_water_reaches(&g_world, mark, ln->reach);
        ln->level = mark;
        ln->seed  = g_world.seed;
    }
    for (d = 0; d < 4; ++d) {
        static const int DC[4] = { 0, 1, 0, -1 };
        static const int DR[4] = { -1, 0, 1, 0 };
        int c = col + DC[d];
        int r = row + DR[d];

        if ((c < 0) || (c >= WORLD_W) || (r < 0) || (r >= WORLD_H)) { continue; }
        if (ln->reach[world_idx(c, r)] != 0u) { return 1; }
    }
    return 0;
}

/* HOW DARK THIS CELL IS, AND THE SIM IS THE ONE WHO SAYS.
 *
 * THE PICTURE AND THE RULE READ THE SAME NUMBER, deliberately: `sim_dark_at`
 * is what `sim_night_work` reasons about and what this draws, so a night the
 * player can see through is a night the colony can work in. Two derivations
 * would drift, and the drift would read as an unfair rule rather than as a
 * rendering bug -- which is the worse of the two to debug. (Only the corners
 * of a fire's light are drawn a step darker than the rule: `dark_drawn`.)
 *
 * THE WELD: the renderer's step count must be the simulation's or the screen
 * shows a night the sim is not running. */
typedef char tw_night_steps_weld[((int)SPR_NIGHT_LEVELS
                                  == (int)SIM_NIGHT_STEPS) ? 1 : -1];

/* THE DAMP RAMP'S SEAMS, FEATHERED (pack2bin's DAMP_FRINGE). Wetness is one
 * tint per cell, so at the near zoom two damp levels side by side were two
 * flat squares. Along each edge whose neighbour is drawn a different shade,
 * this cell takes a dithered fringe in that shade; the neighbour does the
 * same back. Water is left crisp: its edge is the foam's and the wash's. */
static void draw_damp_fringe(fb_t *fb, int col, int row, int px0, int py0, int ss)
{
    gcell_t me = gcell(col, row);
    int     d;

    /* Land beside land of its own family only: where the family changes the
     * pieces draw the line, and on rock the fringe read as tan fences. */
    if ((me.cls == GC_NONE) || (((int)me.cls / GC_TIER) != GC_LAND)) { return; }
    for (d = 0; d < 4; ++d) {
        gcell_t n = gcell(col + SDC[d], row + SDR[d]);

        if ((n.cls != me.cls) || (n.tint == me.tint)) { continue; }
        tiles_draw_sprite_ex(fb, px0, py0, fam_spr(me.fam, FAM_FRINGE + d), ss, 16, n.tint);
    }
}

/* A SEEP WETS THE GROUND AROUND IT. The seep's own cell is only the
 * middle of a hollow three cells across; each neighbour draws its piece of it
 * on its own ground: moss round a fresh one, salt round a spoiled one. A seep in the fog lends no halo, or the
 * damp would give away water nobody has found. */
static void draw_seep_halo(fb_t *fb, int col, int row, int px0, int py0, int ss, int wet)
{
    /* where this cell sits relative to the seep: N NE E SE S SW W NW */
    static const int DC[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
    static const int DR[8] = { -1, -1, 0, 1, 1, 1, 0, -1 };
    int k;

    for (k = 0; k < 8; ++k) {
        int c = col - DC[k];
        int r = row - DR[k];
        int t;
        int sk;

        if ((c < 0) || (r < 0) || (c >= WORLD_W) || (r >= WORLD_H)) { continue; }
        t = world_idx(c, r);
        sk = worldgen_seep_at(&g_world, t);
        if (sk < 0) { continue; }
        if (!vis_seen(g_world.vis, t, TW_VIEWER_COLONY) || memory_blank(t)) { continue; }
        tiles_draw_sprite_ex(fb, px0, py0,
                             (sim_seep_drinkable(&g_world, sk) ? SPR_SEEP_HALO_N
                                                               : SPR_SEEP_SALT_N) + k,
                             ss, 16, wet);
    }
}

/* What is drawn over a living pawn's head: what he carries, or Z's for a
 * stranger actually asleep in the sleep hours -- never as its idle look,
 * which read as a pickup waiting to be collected. -1 for nothing. */
int world_pawn_icon(int i)
{
    uint8_t carry;

    if ((i < 0) || (i >= g_sim.pawn_n) || (g_sim.pawn[i].alive == 0u)) { return -1; }
    carry = sim_pawn_carry_kind(&g_sim, i);
    if ((g_sim.pawn[i].joined == 0u) &&
        (sim_pawn_need_act(&g_sim, i) == NEED_ACT_SLEEP) &&
        (sim_is_sleeping_hours(&g_sim) != 0))  { return SPR_ZZZ; }
    if (carry == (uint8_t)ITEM_WOOD)           { return SPR_CARRY_WOOD; }
    if (carry == (uint8_t)ITEM_STONE)          { return SPR_CARRY_STONE; }
    if (carry == (uint8_t)ITEM_CLAY)           { return SPR_CARRY_CLAY; }
    if (carry == (uint8_t)ITEM_REED)           { return SPR_CARRY_REED; }
    if ((carry == (uint8_t)ITEM_COCKLES) || (carry == (uint8_t)ITEM_SAMPHIRE)) {
        return food_art(FOOD_ART_CARRY, 0, 0);
    }
    return -1;
}

/* A stranger's own fire is a real fire and is drawn like the colony's: its
 * camp is what says someone is living there. */
static int stranger_fire_on(int32_t tile)
{
    int p;

    for (p = 0; p < g_sim.pawn_n; ++p) {
        if (sim_stranger_fire(&g_sim, p) == tile) { return 1; }
    }
    return 0;
}

/* THE DARK A CELL IS DRAWN IN: the sim's, with the corners of the fire's light
 * cut. The sim lights whole squares round a fire, which is right for a rule
 * and looked like three rugs laid on the sand. A cell that is the corner of
 * its square is drawn in the next step's dark; work there is as it was. */
static unsigned dark_drawn(int i)
{
    static const int DC[4] = { 0, 1, 0, -1 };
    static const int DR[4] = { -1, 0, 1, 0 };
    unsigned here = sim_dark_at(&g_sim, &g_world, (int32_t)i);
    unsigned far  = sim_dark_at(&g_sim, &g_world, -1);
    int      side = 0;   /* bit 0 darker above or below, bit 1 to a side */
    int      k;

    if (here >= far) { return here; }   /* no firelight here: nearly every cell */
    for (k = 0; k < 4; ++k) {
        int c = (i % WORLD_W) + DC[k];
        int r = (i / WORLD_W) + DR[k];

        if ((c < 0) || (r < 0) || (c >= WORLD_W) || (r >= WORLD_H)) { continue; }
        if (sim_dark_at(&g_sim, &g_world, (int32_t)world_idx(c, r)) > here) {
            side |= 1 << (k & 1);
        }
    }
    return (side == 3) ? (here + 1u) : here;
}

static void cell_night(int i)
{
    tiles_sprites_night(dark_drawn(i));
}

/* WATER ON GROUND THE COLONY DOES NOT KNOW, where a waking colonist
 * can see it: the water and its foam, and nothing of the land under it. A
 * person on an open shore sees the sea far past the ground they have walked.
 * Answers 0, having drawn nothing, where that is not so. */
static int draw_far_water(fb_t *fb, int i, int col, int row, int px0, int py0, int ss)
{
    int sea = (g_world.kind[i] == (uint8_t)K_SEA) ? 1 : 0;
    int w;

    if (eye_now(i) == 0) { return 0; }
    w = (int)world_cell_now(&g_world, i).water;
    if ((sea == 0) && (w == (int)WATER_DRY)) { return 0; }
    if (sea != 0) {
        tiles_draw_sprite_ex(fb, px0, py0,
                             fam_spr(FAM_SEA, tile_variant(col, row, 0xFA3Bu, FAM_BASES)),
                             ss, 16, 0);
    } else {
        tiles_draw_sprite_ex(fb, px0, py0,
                             fam_spr(FAM_FLAT, tile_variant(col, row, 0xFA3Bu, FAM_BASES)),
                             ss, 16, (w == (int)WATER_SUBMERGED)
                                         ? (int)SPR_WET_LEVELS : WET_SHALLOW_LEVEL);
    }
    if (sea != 0) {
        draw_surface(fb, px0, py0, SPR_GLINT_A + ((col + row) & 1), ss, col, row);
    } else {
        draw_surface(fb, px0, py0, ground_surface(i, col, row), ss, col, row);
    }
    draw_foam(fb, i, px0, py0, ss);
    draw_wx_water(fb, col, row, px0, py0, ss);
    draw_swell(fb, col, row, px0, py0, ss);
    return 1;
}

/* One cell: fog, or ground + kind + prop, ore, then designation marks. Tall
 * props draw upward into the cells above (behind), which draw_scene's row
 * order makes correct. */
void draw_cell(fb_t *fb, int col, int row)
{
    int     i    = world_idx(col, row);
    int     px0  = cell_px(col);
    int     py0  = cell_py(row);
    int     side = TILE_W * g_scale;
    int     ss   = g_scale / 2;
    int     wet;
    uint8_t d;
    /* THE CELL IS DRAWN FROM WHAT THE COLONY REMEMBERS OF IT. For
     * ground somebody is watching that IS the world, refreshed this tick; for
     * everything else it is what was last seen. One read, no second path. */
    tw_memcell_t mc  = world_memory(&g_world, i);
    int          now = vis_watched(g_world.vis, i) ? 1 : 0;

    cell_night(i);
    if (!vis_seen(g_world.vis, i, TW_VIEWER_COLONY) || memory_blank(i)) {
        if (draw_far_water(fb, i, col, row, px0, py0, ss) == 0) {
            fill_rect(fb, px0, py0, side, side, tiles_night_colour(FOG_COLOUR));
        }
        return;
    }
    mc.water = water_seen(i, mc);
    wet = ground_wet_level(i);
    switch ((int)mc.kind) {
    case K_SEA:
        /* The open sea is drawn as the deepest water on the flats, so the
         * tide coming in looks like the sea itself arriving. */
        draw_family_ground(fb, col, row, px0, py0, ss);
        draw_surface(fb, px0, py0, SPR_GLINT_A + ((col + row) & 1), ss, col, row);
        break;
    case K_WALL:
        /* A rocky shore's cliff is layered flagstone, not the inland rock. */
        if (g_world.ground[i] == (uint8_t)GROUND_CLIFF) {
            tiles_draw_sprite_ex(fb, px0, py0,
                                 SPR_CLIFF_A + tile_variant(col, row, 0xC11Fu, 2),
                                 ss, 16, wet);
            break;
        }
        draw_rock(fb, col, row, px0, py0, ss, wet);
        break;
    case K_CONSTRUCTED:
        tiles_draw_sprite_ex(fb, px0, py0, SPR_WALL_BUILT, ss, 16, wet);
        break;
    case K_VEIN: {
        /* A clay bed: flat on the sand, tinted with it -- and with the water
         * coming for it, or a bed inside the band would stay bright. */
        int bed = ground_coming(col, row, wet, adv_rank(i));

        draw_family_ground(fb, col, row, px0, py0, ss);
        tiles_draw_sprite_ex(fb, px0, py0,
                             SPR_CLAY_BED_A + tile_variant(col, row, 0xC1A7u, 3),
                             ss, 16, bed);
        {
            draw_surface(fb, px0, py0, ground_surface(i, col, row), ss, col, row);
        }
        break;
    }
    default: {
        /* ground, then whatever lies or stands on it */
        uint8_t prop = mc.prop;
        int     adv  = adv_rank(i);

        int     tint = ground_coming(col, row, ground_damp(i, wet), adv);

        if (g_world.ground[i] == (uint8_t)GROUND_OPEN) {
            draw_family_ground(fb, col, row, px0, py0, ss);
            draw_damp_fringe(fb, col, row, px0, py0, ss);
        } else {
            tiles_draw_sprite_ex(fb, px0, py0, ground_sprite(i, col, row), ss, 16, tint);
        }
        draw_seep_halo(fb, col, row, px0, py0, ss, wet);
        /* A SEEP, AND ITS TWO STATES ARE TWO SPRITES. The sea getting
         * into one spoils it for two high tides, so the nearest water may be
         * the water nobody can drink -- and a tint would not say that. Both
         * are the heart of the same damp hollow (the halo is the rest of it);
         * the drinkable one has open water and moss, the spoiled one salt
         * crust and dead weed. The cell's own moisture still tints it, so a
         * seep the flood is standing in goes blue with the ground around it,
         * and both go under the surface so the flood keeps its ripples. */
        {
            int sk = worldgen_seep_at(&g_world, i);

            if (sk >= 0) {
                tiles_draw_sprite_ex(fb, px0, py0,
                                     sim_seep_drinkable(&g_world, sk)
                                         ? SPR_SEEP : SPR_SEEP_SPOILED,
                                     ss, 16, wet);
            }
        }
        {
            draw_surface(fb, px0, py0, ground_surface(i, col, row), ss, col, row);
        }
        if (mc.kind == (uint8_t)K_RUBBLE) {
            tiles_draw_sprite_ex(fb, px0, py0,
                                 SPR_ROCK_RUBBLE + (((col * 7) + (row * 3)) & 1),
                                 ss, 16, wet);
        }
        if (prop == (uint8_t)PROP_TREE) {
            draw_tree(fb, col, row, px0, py0, ss);
        } else if (prop == (uint8_t)PROP_TUSSOCK) {
            draw_tussock(fb, col, row, px0, py0, ss);
        } else if (prop == (uint8_t)PROP_STUMP) {
            tiles_draw_sprite_ex(fb, px0, py0, SPR_TREE_STUMP, ss, 16, wet);
        } else if (prop == (uint8_t)PROP_REEDS) {
            draw_reeds(fb, col, row, px0, py0, ss);
        } else if (prop == (uint8_t)PROP_REEDS_CUT) {
            tiles_sprites_plants(g_plant_grass);
            tiles_draw_sprite_ex(fb, px0, py0, SPR_REEDS_CUT, ss, 16, wet);
            tiles_sprites_plants(-1);
        } else if (prop == (uint8_t)PROP_COCKLES) {
            tiles_draw_sprite_ex(fb, px0, py0, food_art(FOOD_ART_COCKLE_BED, col, row), ss, 16, wet);
        } else if (prop == (uint8_t)PROP_COCKLES_RAKED) {
            tiles_draw_sprite_ex(fb, px0, py0, food_art(FOOD_ART_COCKLE_RAKED, col, row), ss, 16, wet);
        } else if (prop == (uint8_t)PROP_SAMPHIRE) {
            tiles_sprites_plants(g_plant_grass);
            tiles_draw_sprite_ex(fb, px0, py0, food_art(FOOD_ART_SAMPHIRE, col, row), ss, 16, wet);
            tiles_sprites_plants(-1);
        } else if (prop == (uint8_t)PROP_SAMPHIRE_CUT) {
            tiles_sprites_plants(g_plant_grass);
            tiles_draw_sprite_ex(fb, px0, py0, food_art(FOOD_ART_SAMPHIRE_CUT, col, row), ss, 16, wet);
            tiles_sprites_plants(-1);
        } else if ((prop == (uint8_t)PROP_PIT) || (prop == (uint8_t)PROP_PIT_SILTING)) {
            /* A hole in shallow water stays mud: the blue ramp made it read
             * as a tub. Only the deep sea covers it. */
            int pit_wet = ((wet > 0) && (wet < (int)SPR_WET_LEVELS))
                          ? TW_DAMP((int)SPR_WET_LEVELS) : wet;

            tiles_draw_sprite_ex(fb, px0, py0,
                                 (prop == (uint8_t)PROP_PIT) ? SPR_CLAY_PIT
                                                             : SPR_CLAY_PIT_SILTING,
                                 ss, 16, pit_wet);
        }
        /* THE WRACK IS NOT REMEMBERED, SO IT IS ONLY DRAWN WHERE SOMEBODY IS
         * LOOKING. The sea moves it every tide; drawing it live on remembered
         * ground would leak this tide's shoreline through last tide's picture.
         * See `vis_watched`. */
        if ((now != 0) && (g_world.strand[i] != 0u)) {
            /* The wrack where the sea left what it took. */
            tiles_draw_sprite_ex(fb, px0, py0, SPR_STRAND_A + tile_variant(col, row, 0x57Au, 3),
                                 ss, 16, wet);
        } else if (mark_line(i, col, row)) {
            tiles_draw_sprite_ex(fb, px0, py0, SPR_STRAND_A + tile_variant(col, row, 0x9C3u, 3),
                                 ss, 16, wet);
        } else if (storm_line(i, col, row)) {
            tiles_draw_sprite_ex(fb, px0, py0,
                                 ((g_sim.storm_mark != 0u) ? SPR_STRAND_A : SPR_OLD_DRIFT_A)
                                     + tile_variant(col, row, 0x7A1u, 3),
                                 ss, 16, wet);
        }
        /* The wreckage the sea left, by kind. Like the wrack, only where
         * somebody is looking: the sea can take it again. */
        if ((now != 0) && (g_wreck_any != 0)) {
            int w = sim_wreck_at(&g_sim, (int32_t)i);

            if ((w >= 0) && (g_sim.wreck[w].kind > (uint8_t)SIM_WRECK_NONE) &&
                (g_sim.wreck[w].kind < (uint8_t)SIM_WRECK_KIND_COUNT)) {
                tiles_draw_sprite_ex(fb, px0, py0,
                                     SPR_WRECK_TAG + ((int)g_sim.wreck[w].kind - 1),
                                     ss, 16, wet);
            }
        }
        if (sim_is_camp_tile(&g_sim, (int32_t)i)) {
            draw_camp_cell(fb, i, px0, py0, ss, wet);
        }
        /* THE POLE IS THE MARKED STAFF, and the marks are what make it
         * an instrument rather than a stick. Two cells like the reeds: the
         * tile holds the stone footing and the cell above holds the staff,
         * which the row order behind draw_scene puts behind whatever stands
         * there. The blueprint ghost is the same shape unraised. Only the
         * footing takes the cell's wet tint -- the water climbing the staff is
         * what the colony reads it FOR, so it must be visible at its foot. */
        if ((g_sim.pole.state != (uint8_t)POLE_NONE) &&
            (g_sim.pole.tile == (int32_t)i)) {
            int top = (g_sim.pole.state == (uint8_t)POLE_UP) ? SPR_POLE_STAFF_TOP
                                                             : SPR_POLE_BP_TOP;

            tiles_draw_sprite_ex(fb, px0, py0 - (16 * ss), top, ss, 16, 0);
            tiles_draw_sprite_ex(fb, px0, py0, top + 1, ss, 16, wet);
        }
        /* THE LOOSE FIRE IS ITS OWN THING: sticks on bare ground, not
         * the camp's hearth. Three frames on the fire's clock. It lies up in
         * its tile, so its sticks show over the head of whoever stands just
         * below: with only the flames showing, his hair was on fire. */
        if ((sim_fire_tile(&g_sim) == (int32_t)i) || stranger_fire_on((int32_t)i)) {
            tiles_draw_sprite_ex(fb, px0, py0 - (FIRE_UP * ss), SPR_FIRE_LOOSE_A + fire_frame(),
                                 ss, 16, wet);
        }
        break;
    }
    }
    /* Piles: live where somebody is watching, else as last seen -- the
     * stockpile must not empty when its watcher steps out of sight. */
    draw_piles(fb, i, (now != 0) ? world_cell_now(&g_world, i).piles : mc.piles,
               px0, py0, ss, wet);
    if ((mc.water != (uint8_t)WATER_DRY) || (mc.kind == (uint8_t)K_SEA)) {
        draw_foam(fb, i, px0, py0, ss);
        draw_wx_water(fb, col, row, px0, py0, ss);
        draw_swell(fb, col, row, px0, py0, ss);
    } else {
        /* the other side of the same shoreline: foam on the water
         * looking out, the wash on the sand looking back. */
        int adv = adv_rank(i);

        if (adv > 0) { draw_wash(fb, col, row, adv, px0, py0, ss); }
        if (flood_is_front(i)) { draw_foam_cuts(fb, col, row, px0, py0, ss); }
    }
    d = mc.desig;
    if ((d == DESIG_STOCK) || (d == DESIG_REFUGE)) {
        draw_region_boundary(fb, col, row, d);
        if ((d == DESIG_REFUGE) && (g_region_anchor[world_idx(col, row)] != 0u) &&
            (camp_ring(i) == 0)) {
            tiles_draw_sprite(fb, px0 + ((side - 16) / 2),
                              py0 + ((side - 16) / 2), SPR_BELL, 1);
        }
    } else if (work_badge(d) >= 0) {
        /* A work mark is the bare tool in its own ink outline, two px to a
         * pixel close up. No plate: a row of them reads as unwalked ground. */
        int z = (side > 16) ? 2 : 1;

        tiles_draw_sprite(fb, (px0 + side) - (16 * z), py0, work_badge(d), z);
    }
}

static uint32_t look_hash(uint32_t id, uint32_t seed)
{
    uint32_t h = (id ^ seed) * 2654435761u;

    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h;
}

static int fig_dir(int dcol, int drow, int fallback)
{
    if (drow > 0) { return FIG_D; }
    if (drow < 0) { return FIG_U; }
    if (dcol < 0) { return FIG_L; }
    if (dcol > 0) { return FIG_R; }
    return fallback;
}

/* Which way a pawn faces: a worker toward its work, the leader where he is
 * pointed, anyone else the way it last stepped (prev_tile outlives the step,
 * so a pawn that stopped keeps facing where it was going). */
static int pawn_dir(int i)
{
    const pawn_t *p   = &g_sim.pawn[i];
    int           col = (int)p->tile % WORLD_W;
    int           row = (int)p->tile / WORLD_W;

    /* Work first, the leader included: he keeps working when turned (only B
     * stops him), and a swing at empty air reads as a bug. */
    if ((p->job >= 0) && (p->work > 0u)) {
        int32_t jt = g_sim.job[p->job].tile;

        return fig_dir(((int)jt % WORLD_W) - col, ((int)jt / WORLD_W) - row, FIG_D);
    }
    if (i == g_sim.leader) {
        return fig_dir(g_sim.leader_face_dcol, g_sim.leader_face_drow, FIG_D);
    }
    if ((p->prev_tile >= 0) && (p->prev_tile < (int32_t)WORLD_CELLS)) {
        int dc = col - ((int)p->prev_tile % WORLD_W);
        int dr = row - ((int)p->prev_tile / WORLD_W);

        if ((dc >= -1) && (dc <= 1) && (dr >= -1) && (dr <= 1)) {
            return fig_dir(dc, dr, FIG_D);
        }
    }
    return FIG_D;
}

/* Ticks of slide left for pawn i. Not move_wait: it freezes when a path
 * ends, which drew every idle pawn a tile back along its last step. The
 * leader's does drain (on his own paced clock, which slide_left does not
 * follow), so he keeps it. */
static unsigned slide_ticks(int i)
{
    const pawn_t *p = &g_sim.pawn[i];

    return (i == g_sim.leader) ? (unsigned)p->move_wait : (unsigned)p->slide_left;
}

/* Mid-step: the first half of a slide shows the stride, the second half the
 * feet together, so each tile walked reads as one step. */
static int pawn_striding(int i)
{
    const pawn_t *p    = &g_sim.pawn[i];
    unsigned      left = slide_ticks(i);

    if ((p->move_span == 0u) || (left == 0u)) { return 0; }
    if (p->prev_tile == p->tile) { return 0; }
    return (left * 2u) > (unsigned)p->move_span;
}

/* The work animations' tools, in the atlas's order (sprite_ids.h). */
enum { WT_AXE = 0, WT_PICK, WT_MALLET, WT_SPADE, WT_SICKLE, WT_RAKE, WT_HANDS };
#define WT_GENERIC WT_MALLET   /* a job kind with no row below */

/* Which tool a job kind works with, stored +1 so a kind left out (0) falls
 * to WT_GENERIC. Samphire is picked by hand, stooped. */
static const int8_t k_work_tool[JOB_KIND_COUNT] = {
    [JOB_KIND_MINE]  = WT_PICK + 1,
    [JOB_KIND_CHOP]  = WT_AXE + 1,
    [JOB_KIND_BUILD] = WT_MALLET + 1,
    [JOB_KIND_DIG]   = WT_SPADE + 1,
    [JOB_KIND_CUT]   = WT_SICKLE + 1,
    [JOB_KIND_RAKE]   = WT_RAKE + 1,
    [JOB_KIND_GATHER] = WT_HANDS + 1,
};

/* The pose sheets, in the atlas's order (sprite_ids.h). */
enum { POSE_SIT = 0, POSE_EAT, POSE_DRINK, POSE_SHIFT, POSE_LOOK, POSE_BREATHE };
/* The atlas's strides (sprite_ids.h, checked by pack2bin). */
#define WALK_DIR_STRIDE  10   /* STAND, WALK_1..4, two cells each */
#define WORK_DIR_STRIDE  6    /* wind-up, strike, settle */
#define WORK_TOOL_STRIDE 24
#define POSE_DIR_STRIDE  4
#define POSE_STRIDE      16

static int tiles_apart(int32_t a, int32_t b)
{
    int dc = ((int)a % WORLD_W) - ((int)b % WORLD_W);
    int dr = ((int)a / WORLD_W) - ((int)b / WORLD_W);

    if (dc < 0) { dc = -dc; }
    if (dr < 0) { dr = -dr; }
    return (dc > dr) ? dc : dr;
}

/* The lit fire pawn i is at -- the colony's loose fire, the camp's hearth,
 * or a stranger's own -- or -1. Read only to seat it and turn it to face. */
static int32_t pawn_fire(int i)
{
    int32_t t  = g_sim.pawn[i].tile;
    int32_t f  = sim_fire_tile(&g_sim);
    int32_t sf = sim_stranger_fire(&g_sim, i);

    if ((f >= 0) && (tiles_apart(t, f) <= SIM_FIRE_R))   { return f; }
    if ((sf >= 0) && (tiles_apart(t, sf) <= SIM_FIRE_R)) { return sf; }
    if (sim_at_fire(&g_sim, t) && (sim_hearth_tile(&g_sim) >= 0)) {
        return sim_hearth_tile(&g_sim);
    }
    return -1;
}

/* Standing still between errands: breathing, a longer hold now and then,
 * a shift of weight or a look round. Ids are spread through the table so a
 * crowd never breathes in step. Returns the pose, the frame in *frame. */
static int idle_pose(unsigned id, int *frame)
{
    /* pose * 2 + frame, one entry per beat */
    static const int8_t BEAT[16] = {
        POSE_BREATHE * 2, POSE_BREATHE * 2 + 1, POSE_BREATHE * 2, POSE_BREATHE * 2 + 1,
        POSE_BREATHE * 2, POSE_BREATHE * 2,     POSE_BREATHE * 2 + 1, POSE_SHIFT * 2,
        POSE_SHIFT * 2,   POSE_BREATHE * 2 + 1, POSE_BREATHE * 2, POSE_BREATHE * 2 + 1,
        POSE_LOOK * 2,    POSE_LOOK * 2 + 1,    POSE_BREATHE * 2, POSE_BREATHE * 2 + 1,
    };
    int b = BEAT[((g_now_ms / IDLE_BEAT_MS) + (id * 5u)) % 16u];

    *frame = b & 1;
    return b / 2;
}

/* The work cycle's frame for pawn id: wind-up, strike, then the settle held
 * through the pause. Ids start at different points so neighbours are not in
 * step. */
static int work_frame(unsigned id)
{
    unsigned q = (unsigned)(((g_now_ms / PEOPLE_Q_MS) + (id * 7u)) % WORK_CYCLE_Q);

    if (q < WORK_WINDUP_Q)                   { return 0; }
    if (q < (WORK_WINDUP_Q + WORK_STRIKE_Q)) { return 1; }
    return 2;
}

static unsigned pawn_variant(int i)
{
    unsigned used = 0u;
    unsigned v    = 0u;
    int      p;

    if (i >= (int)LOOK_VARIANTS) {
        return (unsigned)(look_hash(g_sim.pawn[i].id.v, g_world.seed) % (uint32_t)LOOK_VARIANTS);
    }
    /* The first few people never share a look: there are only three of them
     * at the start, and the player has to tell them apart. */
    for (p = 0; p <= i; ++p) {
        v = (unsigned)(look_hash(g_sim.pawn[p].id.v, g_world.seed) % (uint32_t)LOOK_VARIANTS);
        while ((used & (1u << v)) != 0u) { v = (v + 1u) % (unsigned)LOOK_VARIANTS; }
        used |= 1u << v;
    }
    return v;
}

/* When each pawn last slid, so a walk's seams do not read as idling: the
 * slide drains a tick or two before the next step is taken, and in that gap
 * the idle table could deal a look-round, which on the device read as the
 * head turning at random while walking. Presentation only. */
#define WALK_SETTLE_MS  500u   /* TUNE: a couple of dry steps at 1x */
static uint64_t g_last_move_ms[SIM_MAX_PAWNS];

/* The staff sheets sit one sheet before the colonist's, in the same order
 * (pack2bin checks the distances). */
#define STAFF_WALK_SHEET  (SPR_COLONIST_D_STAND_TOP - SPR_STAFF_D_STAND_TOP)
#define STAFF_POSE_SHEET  (SPR_COLONIST_SIT_D_A_TOP - SPR_STAFF_SIT_D_A_TOP)
#define STAFF_SLEEP_SHEET (SPR_COLONIST_SLEEP_R_A - SPR_STAFF_SLEEP_R_A)

/* The stick: a tall figure's two cells, or a sleeper's one. */
static void draw_staff(fb_t *fb, int x, int y, int cell, int tall, int ss, int wet)
{
    if (tall != 0) {
        tiles_draw_sprite_ex(fb, x, y - (TILE_H * g_scale), cell, ss, 16, wet);
        tiles_draw_sprite_ex(fb, x, y, cell + 1, ss, 16, wet);
    } else {
        tiles_draw_sprite_ex(fb, x, y, cell, ss, 16, wet);
    }
}

static pawn_look_t pawn_look(int i)
{
    const pawn_t *p      = &g_sim.pawn[i];
    int           leader = (i == g_sim.leader);
    int           first  = SPR_COLONIST_D_STAND_TOP;
    int           pfirst = SPR_COLONIST_SIT_D_A_TOP;
    int           dir    = pawn_dir(i);
    int           stride = pawn_striding(i);
    int           need   = sim_pawn_need_act(&g_sim, i);
    unsigned      id     = (unsigned)p->id.v;
    int           moving = (slide_ticks(i) > 0u) && (p->prev_tile != p->tile) &&
                           (p->move_span != 0u);
    int           pose   = -1;
    int           settling;

    if (moving != 0) { g_last_move_ms[i] = g_now_ms; }
    settling = (moving == 0) && (g_last_move_ms[i] != 0u) &&
               ((g_now_ms - g_last_move_ms[i]) < (uint64_t)WALK_SETTLE_MS);
    int           pf     = 0;
    int32_t       fire   = (moving != 0) ? -1 : pawn_fire(i);
    pawn_look_t   look;

    look.variant = pawn_variant(i);
    look.staff   = -1;
    look.staff_back = 0;
    look.head    = 12;
    if ((moving == 0) && (need == NEED_ACT_SLEEP)) {
        /* Lying on its own tile, head toward the fire if there is one, else
         * the way it last faced. */
        int side = (dir == FIG_L) ? 1 : (dir == FIG_R) ? 0 : (int)(id & 1u);

        if ((fire >= 0) && (fire != p->tile)) {
            side = (((int)fire % WORLD_W) < ((int)p->tile % WORLD_W)) ? 1 : 0;
        }
        look.top  = -1;
        look.base = SPR_COLONIST_SLEEP_R_A + (side * 2)
                    + (int)(((g_now_ms / SLEEP_BREATH_MS) + id) % 2u);
        if (leader != 0) { look.staff = look.base - STAFF_SLEEP_SHEET; }
        return look;
    }
    if ((p->job >= 0) && (p->work > 0u) && (stride == 0)) {
        /* Wind-up, strike, settle, facing the work, with the job's tool. */
        unsigned kind = g_sim.job[p->job].kind;
        int      tool = (kind < (unsigned)JOB_KIND_COUNT) ? k_work_tool[kind] : 0;

        tool = (tool > 0) ? (tool - 1) : WT_GENERIC;
        look.top  = SPR_COLONIST_AXE_D_A_TOP
                    + (tool * WORK_TOOL_STRIDE) + (dir * WORK_DIR_STRIDE)
                    + (work_frame(id) * 2);
        look.base = look.top + 1;
        look.head = 13;
        return look;
    }
    if ((fire >= 0) && (fire != p->tile)) {   /* seated at a fire, facing it */
        dir = fig_dir(((int)fire % WORLD_W) - ((int)p->tile % WORLD_W),
                      ((int)fire / WORLD_W) - ((int)p->tile / WORLD_W), dir);
    }
    if (moving == 0) {
        int beat = (int)(((g_now_ms / POSE_FRAME_MS) + id) % 2u);

        if (need == NEED_ACT_EAT)        { pose = POSE_EAT;   pf = beat; }
        else if (need == NEED_ACT_DRINK) { pose = POSE_DRINK; pf = beat; }
        else if (need == NEED_ACT_WARM)  { pose = POSE_SIT; }
        else if (sim_pawn_fireside(&g_sim, i) != FIRESIDE_NONE) {
            /* The evening's work in the lap: seated, the hands going. */
            pose = POSE_SIT;
            pf   = beat;
        } else if ((fire >= 0) && (sim_is_night(&g_sim) != 0)) {
            /* At the fire after dark: sitting, now and then the hands held
             * out to it. */
            pose = POSE_SIT;
            pf   = ((((g_now_ms / POSE_FRAME_MS) + (id * 3u)) % 4u) == 1u) ? 1 : 0;
        } else if (settling != 0) {
            pose = POSE_BREATHE;   /* a plain stand between steps, no look-round */
            pf   = 0;
        } else {
            pose = idle_pose(id, &pf);
        }
    }
    if (pose >= 0) {
        look.top = pfirst + (pose * POSE_STRIDE) + (dir * POSE_DIR_STRIDE) + (pf * 2);
        if ((pose == POSE_SIT) || (pose == POSE_EAT))  { look.head = 17; }
        else if (pose == POSE_DRINK)                   { look.head = 16; }
        else if (pose == POSE_BREATHE)                 { look.head = 12 - pf; }
        if ((leader != 0) && (pose >= POSE_SHIFT)) {   /* standing idles only */
            look.staff      = look.top - STAFF_POSE_SHEET;
            look.staff_back = (dir == FIG_R);
        }
    } else {
        /* Walking: contact while the step is in its first half, passing in
         * its second; walk_phase picks the foot, so two tiles make one
         * four-frame cycle. */
        int wf = 1 + ((int)(p->walk_phase & 1u) * 2) + ((stride != 0) ? 0 : 1);

        look.top  = first + (pawn_dir(i) * WALK_DIR_STRIDE) + (wf * 2);
        look.head = 12 + (wf & 1);   /* down on the contact frames */
        if (leader != 0) {
            look.staff      = look.top - STAFF_WALK_SHEET;
            look.staff_back = (pawn_dir(i) == FIG_R);
        }
    }
    look.base = look.top + 1;
    return look;
}

void draw_seated(fb_t *fb, int i, int x, int y, int scale, int right)
{
    unsigned id  = (unsigned)g_sim.pawn[i].id.v;
    int      pf  = ((((g_now_ms / POSE_FRAME_MS) + (id * 3u)) % 4u) == 1u) ? 1 : 0;
    int      top = SPR_COLONIST_SIT_D_A_TOP + (((right != 0) ? FIG_R : FIG_L) * POSE_DIR_STRIDE)
                   + (pf * 2);

    tiles_sprites_night(0);
    tiles_draw_sprite_look(fb, x, y - (16 * scale), top, scale, 16, 0, pawn_variant(i));
    tiles_draw_sprite_look(fb, x, y, top + 1, scale, 16, 0, pawn_variant(i));
}

void draw_standing(fb_t *fb, int i, int x, int y, int scale)
{
    int top = SPR_COLONIST_BREATHE_D_A_TOP
              + ((int)((g_now_ms / POSE_FRAME_MS) + (uint64_t)g_sim.pawn[i].id.v) & 1) * 2;

    tiles_sprites_night(0);
    tiles_draw_sprite_look(fb, x, y - (16 * scale), top, scale, 16, 0, pawn_variant(i));
    tiles_draw_sprite_look(fb, x, y, top + 1, scale, 16, 0, pawn_variant(i));
}

/* The tile whose water a sliding pawn wears: the one his body is mostly over. */
static int32_t pawn_tint_tile(int i)
{
    const pawn_t *p = &g_sim.pawn[i];
    int32_t       pv;

    if (view_slide_arrived(slide_ticks(i), p->move_span) != 0) { return p->tile; }
    pv = p->prev_tile;
    if ((pv < 0) || (pv >= (int32_t)WORLD_CELLS)) { return p->tile; }   /* stale hint */
    return pv;
}

/* Where to draw a pawn between tiles. The sim moves a whole tile then waits
 * out the step; the sprite lags, sliding into the tile it already occupies.
 * Also the one-pixel step bob. Screen pixels. */
void pawn_slide(int i, int *ox, int *oy)
{
    const pawn_t *p    = &g_sim.pawn[i];
    int           left = (int)slide_ticks(i);
    int           cur;
    int           prev;
    int           dcol;
    int           drow;

    *ox = 0;
    *oy = 0;
    /* A corpse does not slide, and a pawn with no step in flight has nowhere
     * to slide from. */
    if (p->alive == 0u)     { return; }
    if (p->move_span == 0u) { return; }
    if (left == 0)          { return; }

    cur  = (int)p->tile;
    prev = (int)p->prev_tile;
    if (prev == cur) { return; }
    dcol = (prev % WORLD_W) - (cur % WORLD_W);
    drow = (prev / WORLD_W) - (cur / WORLD_W);
    /* prev_tile is presentation state; never slide from a non-neighbour. */
    if ((dcol < -1) || (dcol > 1) || (drow < -1) || (drow > 1)) { return; }

    *ox = (dcol * TILE_W * g_scale * left) / (int)p->move_span;
    *oy = (drow * TILE_H * g_scale * left) / (int)p->move_span;
    /* The step's bob is in the walk frames themselves. */
}

/* The player never loses himself: a tree at his toes is drawn first and he goes
 * over it, one a tile further down leaves his outline showing through it, and
 * at night he is a step or two less dark than the ground he stands on. */
#define LEADER_NIGHT_OFF 2u   /* TUNE: night levels */
#define LOAD_DOWN        2    /* a load sinks this far into the hair, outline and all */

/* Is there a tree standing `down` rows below `idx`, tall enough to reach it? */
static int tree_covers(int idx, int down)
{
    int t = idx + (down * WORLD_W);

    return (t < WORLD_CELLS) && (world_memory(&g_world, t).prop == (uint8_t)PROP_TREE) &&
           (TREE_KIND[tree_kind(t % WORLD_W, t / WORLD_W)][1] > down);
}

/* Someone on his feet or lying down, at (x, y), his lower cell. */
static void draw_living(fb_t *fb, int i, int idx, int x, int y)
{
    int         ss     = g_scale / 2;
    pawn_look_t look   = pawn_look(i);
    int         icon   = world_pawn_icon(i);
    /* A PERSON IN WATER KEEPS THEIR COLOURS AND WEARS THE FLOOD EDGE'S FOAM
     * ROUND THE FEET: the ground's tint turned a wader into a blue smudge on
     * blue water. */
    int         wading = (look.top >= 0) &&
                         (world_memory(&g_world, (int)pawn_tint_tile(i)).water
                          != (uint8_t)WATER_DRY);
    int         ring   = (int)((g_now_ms / GLINT_MS) & 1u);

    if (wading != 0) { tiles_draw_sprite_ex(fb, x, y, SPR_WADE_BACK_A + ring, ss, 16, 0); }
    /* A sleeper is one cell, lying on its own tile. The leader's stick goes
     * over the figure, or under it side-on facing right, where it is held on
     * the far side. */
    if ((look.staff >= 0) && (look.staff_back != 0)) {
        draw_staff(fb, x, y, look.staff, (look.top >= 0), ss, 0);
    }
    if (look.top >= 0) {
        tiles_draw_sprite_look(fb, x, y - (TILE_H * g_scale), look.top, ss, 16, 0,
                               look.variant);
    }
    tiles_draw_sprite_look(fb, x, y, look.base, ss, 16, 0, look.variant);
    if ((look.staff >= 0) && (look.staff_back == 0)) {
        draw_staff(fb, x, y, look.staff, (look.top >= 0), ss, 0);
    }
    if (wading != 0) { tiles_draw_sprite_ex(fb, x, y, SPR_WADE_FRONT_A + ring, ss, 16, 0); }
    if (icon < 0) { return; }
    if (icon == SPR_ZZZ) {   /* over a stranger's head, or just over a sleeper */
        tiles_draw_sprite_ex(fb, x, y - (((look.top >= 0) ? 2 : 1) * TILE_H * g_scale),
                             icon, ss, 16, 0);
    } else if ((look.top >= 0) && ((i == g_sim.leader) || (tree_covers(idx, 1) == 0))) {
        /* A LOAD RIDES ON THE HEAD, touching it. A tile higher it was a small
         * animal that followed him about. Behind a tree it goes with him. */
        tiles_draw_sprite_ex(fb, x, y + ((look.head - 32 + LOAD_DOWN) * ss), icon, ss, 16, 0);
    }
}

/* HIS OUTLINE THROUGH THE TREE. The figure is drawn small to one side, and so
 * is the treetop as it lies over him; where his edge falls under the tree it
 * is marked, every other pixel, so it is a hint of him and not a second man. */
#define GHOST_KEY 0u   /* no sprite pixel: they are all opaque */

static void draw_leader_ghost(fb_t *fb, int i, int idx, int x, int y)
{
    static uint32_t px[2][16 * 16];
    pawn_look_t look = pawn_look(i);
    int      ss  = g_scale / 2;
    int      t   = idx + (2 * WORLD_W);
    int      c   = t % WORLD_W;
    int      top = TREE_KIND[tree_kind(c, t / WORLD_W)][0];
    uint32_t ink = tiles_pal_colour(PAL_STONE5);
    fb_t     him  = { px[0], 16, 16, 16 };
    fb_t     tree = { px[1], 16, 16, 16 };
    int      k;

    (void)memset(px, 0, sizeof px);
    tiles_draw_sprite(&him, 0, 0, look.base, 1);
    if ((look.staff >= 0) && (look.top >= 0)) { tiles_draw_sprite(&him, 0, 0, look.staff + 1, 1); }
    tiles_draw_sprite(&tree, (cell_px(c) - x) / ss, (cell_py(t / WORLD_W) - (32 * ss) - y) / ss,
                      top, 1);
    for (k = 0; k < (16 * 16); ++k) {
        int a = k % 16;
        int b = k / 16;

        if ((px[0][k] == GHOST_KEY) || (px[1][k] == GHOST_KEY) || (((a + b) & 1) != 0)) {
            continue;
        }
        if ((a == 0) || (a == 15) || (b == 15) || (px[0][k - 1] == GHOST_KEY) ||
            (px[0][k + 1] == GHOST_KEY) || (px[0][k + 16] == GHOST_KEY)) {
            fill_rect(fb, x + (a * ss), y + (b * ss), ss, ss, ink);
        }
    }
}

/* Is pawn i somewhere the colony can see, and on the screen? Its lower cell's
 * place in *x and *y if so. */
static int pawn_shown(int i, int *x, int *y)
{
    int idx = (int)g_sim.pawn[i].tile;
    int col = idx % WORLD_W;
    int row = idx / WORLD_W;
    int ox;
    int oy;

    if ((col < g_vx) || (col >= (g_vx + vis_w_draw()))) { return 0; }
    if ((row < g_vy) || (row >= (g_vy + vis_h_draw()))) { return 0; }
    /* A stranger reveals nothing, so one standing in the fog is unseen. */
    if (!vis_seen(g_world.vis, idx, TW_VIEWER_COLONY) || memory_blank(idx)) { return 0; }
    pawn_slide(i, &ox, &oy);
    *x = cell_px(col) + ox;
    *y = cell_py(row) + oy;
    return 1;
}

static void draw_pawn(fb_t *fb, int i)
{
    int      idx = (int)g_sim.pawn[i].tile;
    unsigned dark;
    int      x;
    int      y;

    if (pawn_shown(i, &x, &y) == 0) { return; }
    /* A colonist is lit by the ground they stand on, so somebody at the fire
     * is visible and somebody out on the flats is not. */
    dark = dark_drawn(idx);
    if (i == g_sim.leader) {
        dark = (dark > LEADER_NIGHT_OFF) ? (dark - LEADER_NIGHT_OFF) : 0u;
    }
    tiles_sprites_night(dark);
    if (g_sim.pawn[i].alive == 0u) {   /* a body, lying on its tile */
        tiles_draw_sprite_look(fb, x, y, SPR_COLONIST_BODY_R + (int)(g_sim.pawn[i].id.v & 1u),
                               g_scale / 2, 16, 0, pawn_variant(i));
        return;
    }
    draw_living(fb, i, idx, x, y);
}

/* The leader again, after every row, if a tree hides him. */
static void draw_leader_over(fb_t *fb)
{
    int i = g_sim.leader;
    int idx;
    int x;
    int y;

    if ((i < 0) || (i >= g_sim.pawn_n) || (g_sim.pawn[i].alive == 0u)) { return; }
    idx = (int)g_sim.pawn[i].tile;
    if (tree_covers(idx, 1) != 0) {
        draw_pawn(fb, i);
    } else if ((tree_covers(idx, 2) != 0) && (pawn_shown(i, &x, &y) != 0)) {
        cell_night(idx);
        draw_leader_ghost(fb, i, idx, x, y);
    }
}

/* The pawns whose feet are in scene row `only_row`, drawn after that row's
 * ground. A pawn sliding up is drawn with the row below, else the next row's
 * ground would paint over its legs. */
static void draw_pawns_row(fb_t *fb, int only_row)
{
    int i;

    for (i = 0; i < g_sim.pawn_n; ++i) {
        int row = (int)g_sim.pawn[i].tile / WORLD_W;
        int ox;
        int oy;

        pawn_slide(i, &ox, &oy);
        if (((oy > 0) ? (row + 1) : row) == only_row) { draw_pawn(fb, i); }
    }
}

/* A cell inside the marked rectangle: a light tint on the ground, one pixel in
 * four, and what stands there drawn again over it, since the plants are what is
 * being marked. draw_ui.c has just redrawn the whole cell, which also took
 * the tops off whatever stands in the rows below it, and off the people. */
#define TINT_BELOW 2   /* the tallest thing is three cells */

void draw_stipple(fb_t *fb, int col, int row, uint32_t colour)
{
    static const int SHIFT[4] = { 0, 2, 1, 3 };
    int px0  = cell_px(col);
    int py0  = cell_py(row);
    int side = TILE_W * g_scale;
    int ss   = g_scale / 2;
    int y;
    int k;

    for (y = 0; y < side; ++y) {   /* staggered, so it makes no lines of its own */
        int x;

        for (x = SHIFT[y & 3]; x < side; x += 4) { fill_rect(fb, px0 + x, py0 + y, 1, 1, colour); }
    }
    for (k = 0; k <= TINT_BELOW; ++k) {
        int     t = world_idx(col, row + k);
        uint8_t prop;
        int     p;

        if ((row + k) >= WORLD_H) { break; }
        if (!vis_seen(g_world.vis, t, TW_VIEWER_COLONY) || memory_blank(t)) { continue; }
        prop = world_memory(&g_world, t).prop;
        cell_night(t);
        if (prop == (uint8_t)PROP_TREE) {
            draw_tree(fb, col, row + k, px0, cell_py(row + k), ss);
        } else if ((prop == (uint8_t)PROP_REEDS) && (k < 2)) {
            draw_reeds(fb, col, row + k, px0, cell_py(row + k), ss);
        } else if ((prop == (uint8_t)PROP_TUSSOCK) && (k == 0)) {
            draw_tussock(fb, col, row, px0, py0, ss);
        }
        for (p = 0; (k < 2) && (p < g_sim.pawn_n); ++p) {
            if ((int)g_sim.pawn[p].tile == t) { draw_pawn(fb, p); }
        }
    }
    tiles_sprites_night(0u);
}

/* THE SPLASH: a pawn steps off dry ground into water and the
 * water answers. A ring of spray over his own cell, hollow in the middle so
 * the boots that made it still show, drawn after that row's people so it is
 * in front of his legs. Kept here rather than in the sim: it is the sound's
 * picture and nothing depends on it.
 *
 * One ring per tile, refreshed rather than stacked -- wading sets SEV_SPLASH
 * off again on every dry-to-wet step, and a pile of rings on one tile is a
 * white blot. */
static int32_t  g_splash_tile[SPLASH_MAX];
static uint64_t g_splash_end[SPLASH_MAX];
static int      g_splash_next;

void world_splash_at(int32_t tile)
{
    uint64_t end = g_now_ms + (uint64_t)(SPLASH_FRAMES * SPLASH_FRAME_MS);
    int      k;

    if ((tile < 0) || (tile >= (int32_t)WORLD_CELLS)) { return; }
    for (k = 0; k < SPLASH_MAX; ++k) {
        if ((g_splash_end[k] > g_now_ms) && (g_splash_tile[k] == tile)) {
            g_splash_end[k] = end;
            return;
        }
    }
    g_splash_tile[g_splash_next] = tile;
    g_splash_end[g_splash_next]  = end;
    g_splash_next = (g_splash_next + 1) % SPLASH_MAX;
}

static int splash_showing(void)
{
    int k;

    for (k = 0; k < SPLASH_MAX; ++k) {
        if (g_splash_end[k] > g_now_ms) { return 1; }
    }
    return 0;
}

static void draw_splashes(fb_t *fb, int only_row)
{
    int ss = g_scale / 2;
    int k;

    for (k = 0; k < SPLASH_MAX; ++k) {
        int32_t  t = g_splash_tile[k];
        uint64_t left;
        unsigned frame;
        int      col;
        int      row;

        if (g_splash_end[k] <= g_now_ms)              { continue; }
        if ((t < 0) || (t >= (int32_t)WORLD_CELLS))   { continue; }
        col = (int)t % WORLD_W;
        row = (int)t / WORLD_W;
        if (row != only_row)                          { continue; }
        if ((col < g_vx) || (col >= (g_vx + vis_w_draw()))) { continue; }
        if (!vis_seen(g_world.vis, (int)t, TW_VIEWER_COLONY)) { continue; }
        left  = g_splash_end[k] - g_now_ms;
        frame = (SPLASH_FRAMES - 1u)
                - (unsigned)(left / (uint64_t)SPLASH_FRAME_MS);
        if (frame >= SPLASH_FRAMES) { frame = SPLASH_FRAMES - 1u; }
        tiles_draw_sprite_ex(fb, cell_px(col), cell_py(row),
                             SPR_SPLASH_A + (int)frame, ss, 16, 0);
    }
}

/* The camp's bell hangs from a beam across the open gateway, where the
 * colony gathers. It is drawn after that row's people, so whoever stands in
 * the gate is behind it and never hides it; smaller than a tile so a figure
 * behind it still reads. */
#define GATE_BEAM_DARK  UI_BEAM_DARK
#define GATE_BEAM_LIGHT UI_BEAM_LIGHT

static void draw_gate_bell(fb_t *fb, int row)
{
    int32_t gate;
    int     col;
    int     ss = g_scale / 2;
    int     bs = (ss > 1) ? ((ss * 2) / 3) : 1;   /* the bell's scale */
    int     side = TILE_W * g_scale;
    int     px;
    int     py;

    if ((g_sim.camp.state != (uint8_t)CAMP_DONE) || (g_sim.camp.centre < 0)) { return; }
    gate = g_sim.camp.centre + (int32_t)WORLD_W;
    if (((int)gate / WORLD_W) != row) { return; }
    col = (int)gate % WORLD_W;
    if ((col < g_vx) || (col >= (g_vx + vis_w_draw()))) { return; }
    px = cell_px(col);
    py = cell_py(row);
    fill_rect(fb, px - (2 * ss), py, side + (4 * ss), 3 * ss, GATE_BEAM_DARK);
    fill_rect(fb, px - (2 * ss), py + ss, side + (4 * ss), ss, GATE_BEAM_LIGHT);
    tiles_draw_sprite_ex(fb, px + ((side - (16 * bs)) / 2), py + (2 * ss), SPR_BELL,
                         bs, 16, 0);
}

/* The windbreak's side, on the seam to the right of the logs and the hearth.
 * Drawn after its row, or the next cell's ground would cover half of it. */
static void draw_screen_side(fb_t *fb, int row)
{
    int ss  = g_scale / 2;
    int dr  = row - ((int)g_sim.camp.centre / WORLD_W);
    int col = ((int)g_sim.camp.centre % WORLD_W) + 1;
    int spr;

    if ((g_sim.camp.state != (uint8_t)CAMP_DONE) || (g_sim.camp.centre < 0) ||
        (g_sim.camp.screen == (uint8_t)SCREEN_NONE)) { return; }
    if ((dr != -1) && (dr != 0))                              { return; }
    if ((col < g_vx) || ((col + 1) >= (g_vx + vis_w_draw()))) { return; }
    spr = ((g_sim.camp.screen == (uint8_t)SCREEN_UP) ? SPR_SCREEN_SIDE_TOP : SPR_SCREEN_BP_TOP)
          + (dr + 1);
    tiles_draw_sprite_ex(fb, cell_px(col) + (8 * ((ss > 0) ? ss : 1)), cell_py(row), spr,
                         (ss > 0) ? ss : 1, 16, 0);
}

#define WORK_BAR_BACK   UI_WORK_BACK
#define WORK_BAR_FILL   UI_WORK_FILL

/* A bar over every tile someone is working, so slow work is seen to move. */
void draw_work_bars(fb_t *fb)
{
    int side = TILE_W * g_scale;
    int h    = (side >= 32) ? 5 : 3;
    int m    = side / 8;
    int p;

    for (p = 0; p < g_sim.pawn_n; ++p) {
        int     pct;
        int     kind = sim_pawn_work(&g_sim, &g_world, p, &pct);
        int32_t t;
        int     col;
        int     row;
        int     x;
        int     y;
        int     w;

        if (kind < 0) { continue; }
        t   = g_sim.job[g_sim.pawn[p].job].tile;
        col = (int)t % WORLD_W;
        row = (int)t / WORLD_W;
        if ((col < g_vx) || (col >= (g_vx + vis_w_draw()))) { continue; }
        if ((row < g_vy) || (row >= (g_vy + vis_h_draw()))) { continue; }
        /* Just above the tile, clear of the facing mark's corners. */
        x = cell_px(col) + m;
        y = cell_py(row) - h - 2;
        w = side - (2 * m);
        fill_rect(fb, x - 1, y - 1, w + 2, h + 2, WORK_BAR_BACK);
        fill_rect(fb, x, y, (w * pct) / 100, h, WORK_BAR_FILL);
    }
}

void draw_scene(fb_t *fb)
{
    int row;

    /* Paint the margins: there is no full-screen clear on this path. */
    {
        int mx = view_x0();
        int my = view_y0();
        int x;
        int y;

        for (y = 0; y < fb->h; ++y) {
            for (x = 0; x < mx; ++x) {
                fb->pixels[(y * fb->pitch) + x] = FOG_COLOUR;
                fb->pixels[(y * fb->pitch) + (fb->w - 1 - x)] = FOG_COLOUR;
            }
        }
        for (y = 0; y < my; ++y) {
            for (x = 0; x < fb->w; ++x) {
                fb->pixels[(y * fb->pitch) + x] = FOG_COLOUR;
            }
        }
        for (y = my + (vis_h() * TILE_H * g_scale); y < fb->h; ++y) {
            for (x = 0; x < fb->w; ++x) {
                fb->pixels[(y * fb->pitch) + x] = FOG_COLOUR;
            }
        }
    }
    if ((g_levee_built == 0) || (g_levee_seed != g_world.seed)) {
        levee_rebuild();
        band_fam_rebuild();
        families_rebuild();
        tide_water_reaches(&g_world, g_world.site.neap_high_band, g_daily);
        /* AND THE APPROACH BAND GOES WITH IT. Its key is the tide's
         * state, and a new island can arrive at the same waterline going the
         * same way -- which would hand the next colony the last one's
         * shoreline. `mark_line` drops its cache for the same reason. */
        g_adv_key = 0u;
        /* and the eye mask with it: a new colony's first frame is
         * tick 0, which is the key the last one's tick 0 already used. */
        g_eye_key = 0u;
    }
    region_anchors_rebuild();
    wx_frame();
    season_frame();
    wreck_frame();
    if (++g_gc_frame == 0u) {   /* wrapped: every stamp is stale again */
        (void)memset(g_gc_stamp, 0, sizeof g_gc_stamp);
        g_gc_frame = 1u;
    }
    for (row = g_vy; row < (g_vy + vis_h_draw()); ++row) {
        int col;

        if (row < 0)        { continue; }
        if (row >= WORLD_H) { break; }
        for (col = (g_vx < 0) ? 0 : g_vx;
             (col < (g_vx + vis_w_draw())) && (col < WORLD_W); ++col) {
            draw_cell(fb, col, row);
        }
        /* This row's people, after this row's ground and props and before the
         * next row's -- see draw_pawns_row. */
        draw_pawns_row(fb, row);
        draw_splashes(fb, row);
        draw_gate_bell(fb, row);
        draw_screen_side(fb, row);
    }
    draw_leader_over(fb);
    birds_draw(fb);
    if (g_wx->rain != 0u) { draw_rain(fb); }
    /* THE HUD IS NOT AT NIGHT. A message line the player cannot read in the
     * dark is a rule nobody agreed to, and Minecraft's own brightness slider
     * is documented as having "no effect on gameplay" for the same reason.
     * Everything after this draws in daylight. */
    tiles_sprites_night(0u);
}
