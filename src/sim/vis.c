#include <string.h>

#include "arena.h"
#include "vis.h"
#include "world.h"

#define FNV_OFFSET 2166136261u
#define FNV_PRIME  16777619u

/* THE ONLY DEFINITION. Outside this file `tw_vis_t` is incomplete, so a direct
 * read does not compile.
 *
 * WHAT IT COSTS, MEASURED RATHER THAN ESTIMATED (WORLD_CELLS 10,000 on a
 * 96x96 playable map with a 2-cell sprite margin, WORLD_MAX_PAWNS 32):
 *
 *     own      32 x 1,250   40,000 B   who knows what
 *     told     32 x 1,250   40,000 B   and how they came to know it
 *     kept          1,250    1,250 B   what is written down
 *     colony        1,250    1,250 B   the union, derived
 *     member           32       32 B
 *     tell_at       32 x 2       64 B
 *     m_kind       10,000   10,000 B  \
 *     m_prop       10,000   10,000 B   |  what it looked like
 *     m_desig      10,000   10,000 B   |  when it was last watched
 *     m_water      10,000   10,000 B   |  (and the piles, in its top bits)
 *     m_moist      10,000   10,000 B  /
 *                              ------
 *                             133,846 B  = 130.7 KiB per world
 *
 * THE ONE ECONOMY, AND IT IS STATED BECAUSE IT IS A REAL LIMIT. The SET of
 * known tiles is per colonist; the CONTENT remembered for a tile is
 * colony-scoped, written by whoever watched it last. So two colonists cannot
 * disagree about what a tile looks like -- if one saw the clay bed dug out and
 * the other did not, both are shown the pit. Per-colonist content would be
 * 5 x 10,000 x 32 = 1.6 MB, which is twenty-three times the whole of this
 * struct for a disagreement no mechanic reads. When one does, this is the line
 * that has to be revisited. */
struct tw_vis {
    uint8_t  own[WORLD_MAX_PAWNS][TW_KNOW_BYTES];
    uint8_t  told[WORLD_MAX_PAWNS][TW_KNOW_BYTES];
    uint8_t  kept[TW_KNOW_BYTES];
    uint8_t  colony[TW_KNOW_BYTES];
    uint8_t  watch[TW_KNOW_BYTES];   /* this tick only; see vis_watch_clear */
    uint8_t  member[WORLD_MAX_PAWNS];
    uint16_t tell_at[WORLD_MAX_PAWNS];
    uint8_t  m_kind[WORLD_CELLS];
    uint8_t  m_prop[WORLD_CELLS];
    uint8_t  m_desig[WORLD_CELLS];
    uint8_t  m_water[WORLD_CELLS];
    uint8_t  m_moist[WORLD_CELLS];
};

static bool bit_get(const uint8_t *bits, int tile);
static uint8_t mem_water(uint8_t water, uint8_t piles);
static void bit_set(uint8_t *bits, int tile);
static void union_rebuild(tw_vis_t *vis);
static void union_or_pawn(tw_vis_t *vis, int p);
static void mark_all_unseen(tw_vis_t *vis);

/* Every memory cell starts unwritten, not rock. `memset(vis, 0, ...)` gives
 * every other field the zero that already means "nothing", but zero is
 * `K_WALL` for `kind` -- the one field that needs a different reset gets it
 * here, right after. Both callers below zero the whole struct first. */
static void mark_all_unseen(tw_vis_t *vis)
{
    (void)memset(vis->m_kind, TW_KIND_UNSEEN, (size_t)WORLD_CELLS);
}

#define TW_MEM_WATER_MASK ((uint8_t)((1u << TW_MEM_WATER_BITS) - 1u))

/* THE WATER STATE AND THE PILES SHARE ONE BYTE. A file written before the
 * piles were remembered has zeros up there and loads remembering none. */
static uint8_t mem_water(uint8_t water, uint8_t piles)
{
    return (uint8_t)((water & TW_MEM_WATER_MASK) |
                     ((unsigned)(piles & TW_MEM_PILE_MAX) << TW_MEM_WATER_BITS));
}

static bool bit_get(const uint8_t *bits, int tile)
{
    return (bits[(unsigned)tile >> 3] & (uint8_t)(1u << ((unsigned)tile & 7u))) != 0u;
}

static void bit_set(uint8_t *bits, int tile)
{
    bits[(unsigned)tile >> 3] |= (uint8_t)(1u << ((unsigned)tile & 7u));
}

tw_vis_t *vis_create(void)
{
    tw_vis_t *vis = (tw_vis_t *)arena_alloc(sizeof(struct tw_vis), 4u);

    if (vis != NULL) {
        (void)memset(vis, 0, sizeof *vis);
        mark_all_unseen(vis);
    }
    return vis;
}

/* THE UNION, REBUILT FROM THE SURVIVORS AND THE RECORD.
 *
 * IT STARTS FROM `kept` RATHER THAN FROM ZERO: what has been written down is
 * the colony's whether or not anyone who wrote it is still alive. */
static void union_rebuild(tw_vis_t *vis)
{
    int p;

    (void)memcpy(vis->colony, vis->kept, TW_KNOW_BYTES);
    for (p = 0; p < WORLD_MAX_PAWNS; ++p) {
        if (vis->member[p] != 0u) { union_or_pawn(vis, p); }
    }
}

static void union_or_pawn(tw_vis_t *vis, int p)
{
    size_t i;

    for (i = 0u; i < TW_KNOW_BYTES; ++i) {
        vis->colony[i] |= vis->own[p][i];
    }
}

/* THE SEAM.
 *
 * A BOUNDS CHECK RATHER THAN AN ASSERT, and it answers FALSE. An out-of-range
 * tile is not visible, which is the safe direction: it hides something that
 * should not have been asked about instead of showing something that does not
 * exist. */
bool vis_seen(const tw_vis_t *vis, int tile, tw_viewer_t viewer)
{
    if (vis == NULL)                         { return false; }
    if ((tile < 0) || (tile >= WORLD_CELLS)) { return false; }
    if (viewer.v < 0)                        { return bit_get(vis->colony, tile); }
    if (viewer.v >= (int16_t)WORLD_MAX_PAWNS) { return false; }
    return bit_get(vis->own[viewer.v], tile);
}

bool vis_told(const tw_vis_t *vis, int tile, int pawn)
{
    if (vis == NULL)                              { return false; }
    if ((tile < 0) || (tile >= WORLD_CELLS))      { return false; }
    if ((pawn < 0) || (pawn >= WORLD_MAX_PAWNS))  { return false; }
    if (!bit_get(vis->own[pawn], tile))           { return false; }
    return bit_get(vis->told[pawn], tile);
}

void vis_learn(tw_vis_t *vis, int tile, int pawn, int route)
{
    bool knew;

    if (vis == NULL)                             { return; }
    if ((tile < 0) || (tile >= WORLD_CELLS))     { return; }
    if ((pawn < 0) || (pawn >= WORLD_MAX_PAWNS)) { return; }
    knew = bit_get(vis->own[pawn], tile);
    bit_set(vis->own[pawn], tile);
    if (route == TW_ROUTE_TOLD) {
        /* HEARSAY NEVER OVERWRITES PRESENCE. A tile this colonist has stood in
         * stays direct however many times it is told about afterwards: a
         * forecast built on presence is not wrong, and a telling cannot take
         * that away. So the told bit is set only for ground that is NEW to
         * this person. */
        if (!knew) { bit_set(vis->told[pawn], tile); }
    } else {
        /* And presence clears it: walking there settles what you were told. */
        vis->told[pawn][(unsigned)tile >> 3] &=
            (uint8_t)~(1u << ((unsigned)tile & 7u));
    }
    if (vis->member[pawn] != 0u) { bit_set(vis->colony, tile); }
}

/* Clamped at the edges rather than wrapped. A radius that runs off the map
 * marks less, which is the safe direction: wrapping would reveal ground on the
 * far side that nobody has been anywhere near. */
void vis_learn_radius(tw_vis_t *vis, int tile, int pawn, int radius, int route)
{
    int row;
    int col;
    int dr;

    if (vis == NULL)                             { return; }
    if ((tile < 0) || (tile >= WORLD_CELLS))     { return; }
    if ((pawn < 0) || (pawn >= WORLD_MAX_PAWNS)) { return; }
    if (radius < 0)                              { return; }

    row = tile / WORLD_W;
    col = tile % WORLD_W;
    for (dr = -radius; dr <= radius; ++dr) {
        int r = row + dr;
        int dc;

        if ((r < 0) || (r >= WORLD_H)) { continue; }
        for (dc = -radius; dc <= radius; ++dc) {
            int c = col + dc;

            if ((c < 0) || (c >= WORLD_W)) { continue; }
            vis_learn(vis, (r * WORLD_W) + c, pawn, route);
        }
    }
}

void vis_set_member(tw_vis_t *vis, int pawn, bool member)
{
    uint8_t want;

    if (vis == NULL)                             { return; }
    if ((pawn < 0) || (pawn >= WORLD_MAX_PAWNS)) { return; }
    want = member ? 1u : 0u;
    if (vis->member[pawn] == want) { return; }
    vis->member[pawn] = want;
    if (want != 0u) {
        /* Joining only ADDS: one OR, no rebuild. This is the rally -- a
         * stranger brings the patch it has been living on. */
        union_or_pawn(vis, pawn);
    } else {
        /* Leaving can only be settled by asking everyone who is left. */
        union_rebuild(vis);
    }
}

void vis_forget_pawn(tw_vis_t *vis, int pawn)
{
    if (vis == NULL)                             { return; }
    if ((pawn < 0) || (pawn >= WORLD_MAX_PAWNS)) { return; }
    (void)memset(vis->own[pawn], 0, TW_KNOW_BYTES);
    (void)memset(vis->told[pawn], 0, TW_KNOW_BYTES);
    vis->tell_at[pawn] = 0u;
    vis->member[pawn]  = 0u;
    union_rebuild(vis);
}

void vis_record(tw_vis_t *vis, int tile, int radius)
{
    int row;
    int col;
    int dr;

    if (vis == NULL)                         { return; }
    if ((tile < 0) || (tile >= WORLD_CELLS)) { return; }
    if (radius < 0)                          { return; }

    row = tile / WORLD_W;
    col = tile % WORLD_W;
    for (dr = -radius; dr <= radius; ++dr) {
        int r = row + dr;
        int dc;

        if ((r < 0) || (r >= WORLD_H)) { continue; }
        for (dc = -radius; dc <= radius; ++dc) {
            int c = col + dc;
            int t;

            if ((c < 0) || (c >= WORLD_W)) { continue; }
            t = (r * WORLD_W) + c;
            bit_set(vis->kept, t);
            bit_set(vis->colony, t);
        }
    }
}

bool vis_recorded(const tw_vis_t *vis, int tile)
{
    if (vis == NULL)                         { return false; }
    if ((tile < 0) || (tile >= WORLD_CELLS)) { return false; }
    return bit_get(vis->kept, tile);
}

void vis_clear(tw_vis_t *vis)
{
    if (vis != NULL) {
        (void)memset(vis, 0, sizeof *vis);
        mark_all_unseen(vis);
    }
}

void vis_watch_clear(tw_vis_t *vis)
{
    if (vis != NULL) { (void)memset(vis->watch, 0, TW_KNOW_BYTES); }
}

bool vis_watched(const tw_vis_t *vis, int tile)
{
    if (vis == NULL)                         { return false; }
    if ((tile < 0) || (tile >= WORLD_CELLS)) { return false; }
    return bit_get(vis->watch, tile);
}

void vis_remember(tw_vis_t *vis, int tile, tw_memcell_t cell)
{
    if (vis == NULL)                         { return; }
    if ((tile < 0) || (tile >= WORLD_CELLS)) { return; }
    vis->m_kind[tile]  = cell.kind;
    vis->m_prop[tile]  = cell.prop;
    vis->m_desig[tile] = cell.desig;
    vis->m_water[tile] = mem_water(cell.water, cell.piles);
    vis->m_moist[tile] = cell.moisture;
    bit_set(vis->watch, tile);
}

void vis_remember_desig(tw_vis_t *vis, int tile, uint8_t desig)
{
    if (vis == NULL)                         { return; }
    if ((tile < 0) || (tile >= WORLD_CELLS)) { return; }
    vis->m_desig[tile] = desig;
}

void vis_remember_water(tw_vis_t *vis, int tile, uint8_t water)
{
    if (vis == NULL)                              { return; }
    if ((tile < 0) || (tile >= WORLD_CELLS))      { return; }
    if (vis->m_kind[tile] == TW_KIND_UNSEEN)      { return; }
    vis->m_water[tile] = mem_water(water, (uint8_t)(vis->m_water[tile] >> TW_MEM_WATER_BITS));
}

tw_memcell_t vis_recall(const tw_vis_t *vis, int tile)
{
    tw_memcell_t out;

    (void)memset(&out, 0, sizeof out);
    out.kind = TW_KIND_UNSEEN;
    if (vis == NULL)                         { return out; }
    if ((tile < 0) || (tile >= WORLD_CELLS)) { return out; }
    out.kind     = vis->m_kind[tile];
    out.prop     = vis->m_prop[tile];
    out.desig    = vis->m_desig[tile];
    out.water    = (uint8_t)(vis->m_water[tile] & TW_MEM_WATER_MASK);
    out.piles    = (uint8_t)(vis->m_water[tile] >> TW_MEM_WATER_BITS);
    out.moisture = vis->m_moist[tile];
    return out;
}

uint16_t vis_tell_cursor(const tw_vis_t *vis, int pawn)
{
    if (vis == NULL)                             { return 0u; }
    if ((pawn < 0) || (pawn >= WORLD_MAX_PAWNS)) { return 0u; }
    return vis->tell_at[pawn];
}

void vis_set_tell_cursor(tw_vis_t *vis, int pawn, uint16_t at)
{
    if (vis == NULL)                             { return; }
    if ((pawn < 0) || (pawn >= WORLD_MAX_PAWNS)) { return; }
    vis->tell_at[pawn] = (uint16_t)(at % (uint16_t)WORLD_CELLS);
}

int vis_colony_count(const tw_vis_t *vis)
{
    int i;
    int n = 0;

    if (vis == NULL) { return 0; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (bit_get(vis->colony, i)) { n++; }
    }
    return n;
}

int fog_radius_for_height(uint16_t height, uint16_t relief_m)
{
    /* SIGHT SCALES WITH ELEVATION. The scaling was a body change behind this
     * function, so `world_sight_radius` is where the call sites agree.
     *
     * ONE DIVISION, NO NEW ALGORITHM. Higher ground sees further; the map opens
     * faster from a ridge than from the flats, and no term wants it to. That is
     * the reason not to build a vantage-seeking score: if sight scales with
     * elevation, a pawn that goes high reveals more for free.
     *
     * NO CAP, A MEASURED DECISION. Under this rule the top of the map reveals,
     * at the overworld's relief levels:
     *
     *     relief   2   4   8  16  28  40  64
     *     radius   3   3   4   6   9  12  18
     *
     * -- 3 to 6 at the reference site, and 12 at the top of the LOW/HIGH
     * boundary's neighbourhood. On a 96-wide map none of that is a runaway,
     * so no clamp is built: an unnecessary clamp is a second calibration to
     * maintain.
     *
     * WHAT WOULD MAKE ONE NECESSARY is the HIGH relief level being open-ended
     * ("40 m+" has no top; 100 m would reveal a radius of 27). FALSIFIER, with
     * no threshold on purpose: a player reporting that the map opens too fast
     * from high ground.
     *
     * Note that a player noticing nothing is not evidence the scaling runs: it
     * could be entirely inert (divisor too large, the division floors to zero
     * everywhere, and this is FOG_PRESENCE_RADIUS with extra arithmetic). That
     * case is carried by `sight_scaling_is_live` in tests/test_save.c, which
     * asserts on every `make check` that spawn tiles see beyond the flat
     * radius. */
    return FOG_PRESENCE_RADIUS
           + (int)(((unsigned)height * (unsigned)relief_m)
                   / ((unsigned)SITE_HEIGHT_SPAN_UNITS
                      * (unsigned)FOG_METRES_PER_STEP));
}

/* THE FOURTH FNV FOLD IN THIS CODEBASE -- world.c, save.c and chron.c carry
 * the others -- and it is here rather than borrowed because borrowing would
 * mean handing the raw arrays out, which is the one thing this file exists to
 * prevent.
 *
 * IT FOLDS EXACTLY WHAT `vis_store` WRITES, IN THE SAME ORDER, and the union
 * is in neither: it is derived, so folding it could only ever agree with the
 * parts it is derived from. */
uint32_t vis_hash(const tw_vis_t *vis, uint32_t hash)
{
    static uint8_t buf[VIS_STORE_BYTES];   /* 128 KiB: not a stack frame */
    size_t i;

    if (vis == NULL) { return hash; }
    vis_store(vis, buf);
    for (i = 0u; i < VIS_STORE_BYTES; ++i) {
        hash ^= (uint32_t)buf[i];
        hash *= FNV_PRIME;
    }
    return hash;
}

void vis_store(const tw_vis_t *vis, uint8_t *out)
{
    size_t at = 0u;
    int    p;

    if ((vis == NULL) || (out == NULL)) { return; }
    for (p = 0; p < WORLD_MAX_PAWNS; ++p) {
        (void)memcpy(&out[at], vis->own[p], TW_KNOW_BYTES);
        at += TW_KNOW_BYTES;
    }
    for (p = 0; p < WORLD_MAX_PAWNS; ++p) {
        (void)memcpy(&out[at], vis->told[p], TW_KNOW_BYTES);
        at += TW_KNOW_BYTES;
    }
    (void)memcpy(&out[at], vis->kept, TW_KNOW_BYTES);
    at += TW_KNOW_BYTES;
    (void)memcpy(&out[at], vis->member, (size_t)WORLD_MAX_PAWNS);
    at += (size_t)WORLD_MAX_PAWNS;
    /* LITTLE-ENDIAN BY HAND. The rest of this file is byte arrays; the cursor
     * is the one scalar, and the save must read the same on both platforms. */
    for (p = 0; p < WORLD_MAX_PAWNS; ++p) {
        out[at]     = (uint8_t)(vis->tell_at[p] & 0xFFu);
        out[at + 1] = (uint8_t)((vis->tell_at[p] >> 8) & 0xFFu);
        at += 2u;
    }
    (void)memcpy(&out[at], vis->m_kind,  (size_t)WORLD_CELLS); at += (size_t)WORLD_CELLS;
    (void)memcpy(&out[at], vis->m_prop,  (size_t)WORLD_CELLS); at += (size_t)WORLD_CELLS;
    (void)memcpy(&out[at], vis->m_desig, (size_t)WORLD_CELLS); at += (size_t)WORLD_CELLS;
    (void)memcpy(&out[at], vis->m_water, (size_t)WORLD_CELLS); at += (size_t)WORLD_CELLS;
    (void)memcpy(&out[at], vis->m_moist, (size_t)WORLD_CELLS);
}

bool vis_load(tw_vis_t *vis, const uint8_t *in)
{
    size_t at = 0u;
    int    p;

    if ((vis == NULL) || (in == NULL)) { return false; }
    for (p = 0; p < WORLD_MAX_PAWNS; ++p) {
        (void)memcpy(vis->own[p], &in[at], TW_KNOW_BYTES);
        at += TW_KNOW_BYTES;
    }
    for (p = 0; p < WORLD_MAX_PAWNS; ++p) {
        (void)memcpy(vis->told[p], &in[at], TW_KNOW_BYTES);
        at += TW_KNOW_BYTES;
    }
    (void)memcpy(vis->kept, &in[at], TW_KNOW_BYTES);
    at += TW_KNOW_BYTES;
    (void)memcpy(vis->member, &in[at], (size_t)WORLD_MAX_PAWNS);
    at += (size_t)WORLD_MAX_PAWNS;
    for (p = 0; p < WORLD_MAX_PAWNS; ++p) {
        vis->tell_at[p] = (uint16_t)((uint16_t)in[at]
                                     | (uint16_t)((uint16_t)in[at + 1] << 8));
        if (vis->tell_at[p] >= (uint16_t)WORLD_CELLS) { vis->tell_at[p] = 0u; }
        at += 2u;
    }
    (void)memcpy(vis->m_kind,  &in[at], (size_t)WORLD_CELLS); at += (size_t)WORLD_CELLS;
    (void)memcpy(vis->m_prop,  &in[at], (size_t)WORLD_CELLS); at += (size_t)WORLD_CELLS;
    (void)memcpy(vis->m_desig, &in[at], (size_t)WORLD_CELLS); at += (size_t)WORLD_CELLS;
    (void)memcpy(vis->m_water, &in[at], (size_t)WORLD_CELLS); at += (size_t)WORLD_CELLS;
    (void)memcpy(vis->m_moist, &in[at], (size_t)WORLD_CELLS);
    /* DERIVED ON THE WAY IN, never read from the file. */
    union_rebuild(vis);
    return true;
}

void vis_store_union(const tw_vis_t *vis, uint8_t *out)
{
    int i;

    if ((vis == NULL) || (out == NULL)) { return; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        out[i] = bit_get(vis->colony, i) ? 1u : 0u;
    }
}
