#include <string.h>

#include "arena.h"
#include "world.h"

#define FNV_OFFSET 2166136261u
#define FNV_PRIME  16777619u

static uint32_t fnv_bytes(uint32_t hash, const uint8_t *data, int n);

static uint32_t fnv_bytes(uint32_t hash, const uint8_t *data, int n)
{
    int i;

    for (i = 0; i < n; ++i) {
        hash ^= (uint32_t)data[i];
        hash *= FNV_PRIME;
    }
    return hash;
}

bool world_init(world_t *world, uint32_t seed)
{
    world->kind  = (uint8_t *)arena_alloc((size_t)WORLD_CELLS, 4u);
    world->desig = (uint8_t *)arena_alloc((size_t)WORLD_CELLS, 4u);
    world->ore   = (uint8_t *)arena_alloc((size_t)WORLD_CELLS, 4u);
    world->wet   = (uint8_t *)arena_alloc((size_t)WORLD_CELLS, 4u);
    world->chan  = (uint8_t *)arena_alloc((size_t)WORLD_CELLS, 4u);
    world->vis   = vis_create();
    world->seed  = seed;
    /* THE HAND-FIXED SITE. Set HERE rather than left to the caller,
     * because 22 invocations of `worldgen_build` would otherwise each need to
     * remember -- and a world generated from an unset triple is exactly the
     * uninitialised-arena problem the memsets below exist to prevent.
     *
     * IT IS A DEFAULT STANDING IN FOR THE OVERWORLD, WHICH IS
     * WHAT SHOULD ASSIGN IT. Named, greppable, and PLACEHOLDER-marked at its
     * definition so a successor can see it was chosen. */
    site_default(&world->site);
    /* AND THE SEA IT SITS IN, set beside the site for the reason above:
     * a world whose site came from one producer and whose region came from
     * nowhere would have the two disagreeing about the tide from the first
     * tick. `site_default` is `site_from_region(region_default)`, so these two
     * lines are one number. */
    region_default(&world->region);
    /* AND THE ARCHIPELAGO, TOLD TRUTHFULLY UNTIL THE GENERATOR RUNS: one sea,
     * one island, the pair above. The two lines before this one and this one
     * are one statement -- `overworld_default` is `region_default` plus
     * `site_default` plus the world around them -- so a world that never sees
     * the generator still has a record that agrees with the site it plays.
     * `world_start` overwrites it with a generated world before `worldgen_build`
     * runs; a test that does not is on the one-island world on purpose. */
    overworld_default(&world->over);
    world->fall  = 0u;
    /* THE BELL IS CLEARED HERE, like `fall` above it. A new colony that did
     * not clear it would INHERIT THE BELL from the previous one -- ring it,
     * start a new world, and the fresh colony walks to a refuge that was
     * never marked, having never worked a tick. In-process only, but
     * `world_init` is what a new run goes through.
     *
     * It showed up as a run with seven living, retreats 0 and 25,079 recall
     * arrivals. Seven pawns over the post-ring window cannot produce 25,079;
     * over the WHOLE run they produce about that, which is what said recall
     * had been on since tick 0. The arithmetic not adding up was the only
     * thing that caught it -- every other number was consistent with a
     * well-behaved run. */
    world->recall = 0u;
    /* AND THE BANDS, FOR THE SAME REASON THE LINE ABOVE EXISTS. `recall` was
     * added without an init and a new colony inherited the bell; this array is
     * the same shape of state added by the same change, so it is cleared
     * here rather than trusting `sim_tick`'s silence reset to get there first.
     *
     * IT WOULD, AS IT HAPPENS -- the first tick with `recall == 0` clears it.
     * Cleared anyway because `world_hash` is callable BEFORE any tick runs, and
     * an unhashed arena's leftovers folding into a hash is exactly what the
     * `band`/`wet` memsets above exist to prevent. */
    (void)memset(world->recall_band, (int)RECALL_BAND_UNSET,
                 sizeof world->recall_band);
    if ((world->kind == NULL) || (world->desig == NULL) ||
        (world->ore == NULL)  ||
        (world->wet == NULL)  || (world->chan == NULL)  ||
        (world->vis == NULL)) {
        return false;
    }
    /* ZEROED HERE, deliberately. arena_alloc does not clear, and worldgen
     * writes every cell of `kind` and `desig` but NOT `ore` -- ore is a
     * runtime accumulation rather than terrain, so nothing downstream would
     * initialise it and it would start as whatever the arena last held. */
    (void)memset(world->ore, 0, (size_t)WORLD_CELLS);
    /* BAND AND SEEN ARE ZEROED FOR THE SAME REASON, and worldgen overwrites
     * both. Zeroing anyway means a world_init without a worldgen_build behind
     * it is band 0 everywhere and unseen everywhere, rather than whatever the
     * arena last held -- which a hash would then fold in. */
    /* HEIGHT BY `sizeof`, NOT BY `WORLD_CELLS`. It is `uint16_t`, so
     * a cell-count memset zeroes the FIRST HALF and leaves the rest as whatever
     * the struct last held -- and the world still builds, which is what makes
     * it the same kind of defect as the moisture one, only quieter. */
    (void)memset(world->height, 0, sizeof world->height);
    (void)memset(world->wet,  0, (size_t)WORLD_CELLS);
    /* AND THE CHANNEL MARKS, for the same reason: `worldgen_build` writes only
     * the tiles it carves, so every other cell would be whatever the arena
     * last held -- and "non-empty" is the channel-mark threshold, which arena leftovers
     * would satisfy while meaning nothing. */
    (void)memset(world->chan, 0, (size_t)WORLD_CELLS);
    /* MOISTURE. INLINE (see world.h), so the struct's own zeroing covers the
     * array -- but a REUSED `world_t` carries the last run's values, and once
     * moisture joined the fold that made two worlds from one seed hash
     * differently. "Same seed regenerates the same world" caught it. */
    (void)memset(world->moisture, 0, (size_t)WORLD_CELLS);
    world->moisture_phase = 0u;
    /* NEW MOON AT TICK 0, and the epoch is a choice rather than a
     * draw: cycle 0 then begins at a syzygy, so the first tide a colony ever
     * sees is a spring low at first light. A per-seed epoch would move the
     * spring rhythm off the day boundary at every site; nothing here
     * infers one. */
    world->moon = 0u;
    (void)memset(world->prop, 0, sizeof world->prop);
    (void)memset(world->wood, 0, sizeof world->wood);
    (void)memset(world->clay, 0, sizeof world->clay);
    (void)memset(world->reed, 0, sizeof world->reed);
    (void)memset(world->cockle, 0, sizeof world->cockle);
    (void)memset(world->samphire, 0, sizeof world->samphire);
    (void)memset(world->regrow, 0, sizeof world->regrow);
    (void)memset(world->strand, 0, sizeof world->strand);
    (void)memset(world->ground, 0, sizeof world->ground);
    (void)memset(world->spawn, 0xFF, sizeof world->spawn);
    world->spawn_n = 0u;
    /* AND THE SEEPS, for the reason the bands above are cleared: this
     * arena is reused between runs and `world_hash` is callable before a tick,
     * so a leftover list would be another colony's water. */
    (void)memset(world->seep, 0xFF, sizeof world->seep);
    (void)memset(world->seep_spoil, 0, sizeof world->seep_spoil);
    (void)memset(world->seep_touched, 0, sizeof world->seep_touched);
    world->seep_n = 0u;
    return true;
}

void world_hash_parts(const world_t *world, uint32_t *out)
{
    /* ORDER MATCHES `world_hash`'s FOLD ORDER, so the correspondence is
     * readable rather than something a reader has to reconstruct. `vis` last,
     * in both. */
#define TW_PART(field) out[TW_PART_##field] = \
    fnv_bytes(FNV_OFFSET, world->field, WORLD_CELLS);
    WORLD_BYTE_ARRAYS(TW_PART)
#undef TW_PART
    /* HEIGHT IS FOLDED WITH ITS OWN EXPLICIT LENGTH, OUTSIDE THE
     * LIST. It is `uint16_t`, and every fold over `WORLD_BYTE_ARRAYS` passes
     * `WORLD_CELLS` as a BYTE COUNT -- which would cover the first half of this
     * array and return a stable, wrong hash that every determinism check
     * passes. `world.h`'s width assert refuses to build if a wide field joins
     * the list; this is the other half of that arrangement. */
    out[TW_PART_height] = fnv_bytes(FNV_OFFSET, (const uint8_t *)world->height,
                                    (int)sizeof world->height);
    out[TW_PART_vis] = vis_hash(world->vis, FNV_OFFSET);
}

/* THE SEAM GETS ITS BODY, FROM LOCAL RELIEF.
 *
 * This is a real function so that sub-band relief lands as a CHANGE OF BODY
 * and not a change of shape: it exists to GROW A BODY, and its callers already
 * ask per tile. The pass, the call site and the units are unchanged.
 *
 * WHAT IT ANSWERS: given how time works in this game, the dampness should not
 * deteriorate along band lines. It dried in band-wide steps because `band` was
 * the only elevation there was.
 *
 * `[IT READS HEIGHT RELATIVELY, AND THAT IS THE WHOLE OF WHY IT IS ALLOWED.]`
 * The rule is that the SOURCE may read elevation and the SINK may not:
 * drying is a property of the GROUND, not of how far the sea got. An ABSOLUTE
 * height is how far above the sea a tile sits, which is the same forbidden
 * quantity wearing a finer scale. THIS READS ONLY THE DIFFERENCE BETWEEN A TILE
 * AND ITS NEIGHBOURS -- micro-topography, as in real wetlands: salt pannes and
 * pools in poorly-drained depressions, hummocks and hollows, "ridges and
 * pools". A hollow holds water; a ridge sheds it. Translate the whole map up
 * or down and nothing here changes, which is the test of whether it is reading
 * relief or elevation.
 *
 * AND IT CANNOT READ `band` BECAUSE THERE IS NO `band` TO READ.
 * The rule that was a convention is now enforced by the type system --
 * `world_band()` exists and is not called here, and a reviewer can see that in
 * one line rather than by trusting a comment.
 *
 * FALSIFIES IF: drying reads as NOISE rather than as ground, the case where
 * the variation has no structure. It has structure here because `landform`'s
 * levee and hollows have structure; a pure noise height field would fail it. */
#define MOISTURE_RELIEF_SPAN 4u   /* PLACEHOLDER */
/* HOW MANY SUB-BAND UNITS OF LOCAL RELIEF DOUBLE OR HALVE THE DRYING TIME.
 * FALSIFIED BY: a per-tile rate whose spread is so narrow the stripe is still
 * visible (too large), or so wide that neighbouring tiles dry at unrelated
 * speeds and the ground reads as static (too small). The observer is a
 * player's eye. */

uint32_t moisture_retention(const world_t *w, int tile)
{
    int      col = tile % WORLD_W;
    int      row = tile / WORLD_W;
    int      n   = 0;
    long     sum = 0;
    long     rel;
    uint32_t base = (uint32_t)MOISTURE_DRY_TICKS;

    if (col > 0)              { sum += (long)w->height[tile - 1];       n++; }
    if (col < (WORLD_W - 1))  { sum += (long)w->height[tile + 1];       n++; }
    if (row > 0)              { sum += (long)w->height[tile - WORLD_W]; n++; }
    if (row < (WORLD_H - 1))  { sum += (long)w->height[tile + WORLD_W]; n++; }
    if (n == 0) { return base; }

    /* POSITIVE means the tile sits ABOVE its neighbours -- a ridge, which
     * sheds -- and negative means a hollow, which pools. */
    rel = (long)w->height[tile] - (sum / (long)n);
    if (rel >  (long)MOISTURE_RELIEF_SPAN) { rel =  (long)MOISTURE_RELIEF_SPAN; }
    if (rel < -(long)MOISTURE_RELIEF_SPAN) { rel = -(long)MOISTURE_RELIEF_SPAN; }

    /* A ridge dries in HALF the base time at full relief; a hollow takes
     * DOUBLE. Integer throughout -- floating point is refused by the isolation
     * trap because determinism here is tested byte-for-byte across two
     * architectures. */
    return (uint32_t)(((long)base * ((long)MOISTURE_RELIEF_SPAN * 2L - rel))
                      / ((long)MOISTURE_RELIEF_SPAN * 2L));
}

site_check_t world_set_site(world_t *world, const site_t *site,
                            const region_t *region)
{
    site_check_t r = site_check(site);

    if (r != SITE_OK) { return r; }
    if (region != NULL) {
        r = region_check(region);
        if (r != SITE_OK) { return r; }
    }
    /* NOTHING IS WRITTEN UNTIL BOTH PASS. A half-installed pair -- a new site
     * over the old sea's regime -- is a world that no generator asked for and
     * that no reader could tell from a good one. */
    world->site = *site;
    if (region != NULL) { world->region = *region; }
    return SITE_OK;
}

uint32_t world_hash(const world_t *world)
{
    uint8_t  seed_bytes[4];
    uint32_t hash = FNV_OFFSET;

    seed_bytes[0] = (uint8_t)(world->seed & 0xFFu);
    seed_bytes[1] = (uint8_t)((world->seed >> 8) & 0xFFu);
    seed_bytes[2] = (uint8_t)((world->seed >> 16) & 0xFFu);
    seed_bytes[3] = (uint8_t)((world->seed >> 24) & 0xFFu);

    hash = fnv_bytes(hash, seed_bytes, 4);
    /* THE SITE, FOLDED WITH THE SEED BECAUSE IT IS THE OTHER HALF OF WHAT MADE
     * THIS WORLD.
     *
     * Left out of the hash, two worlds from one seed at different reliefs
     * hashed IDENTICALLY, so `check-device` printed agreement about everything
     * except the thing that decides what the island is. The tide's scalars are
     * in for the same reason; the site is the same argument about the input
     * rather than the state.
     *
     * Folding it MOVES EVERY BASELINE, DELIBERATELY: the world state is
     * byte-for-byte what it was -- every per-array part is unchanged -- and
     * only the combined fold differs, by the 32 bytes that were missing from
     * it.
     *
     * THROUGH `site_store`, not field by field here, so the hash and the save
     * cannot disagree about what a site IS. A struct walk would fold the
     * compiler's padding and the host's byte order, which is the x86/ARM
     * divergence `check-device` exists to catch arriving through the
     * instrument that is meant to detect it.
     *
     * `region` IS NOT FOLDED. It is the sea the site was DRAWN FROM, and no
     * sim rule reads it, so a divergence there changes provenance and not
     * play -- `chan`'s precedent exactly (world.h states it on the field). */
    {
        uint8_t site_bytes[SITE_STORE_BYTES];

        site_store(&world->site, site_bytes);
        hash = fnv_bytes(hash, site_bytes, (int)sizeof site_bytes);
    }
    /* THROUGH THE SHARED LIST, so this function and `world_hash_parts` cannot
     * disagree about which arrays exist. The fold is SEQUENTIAL here and
     * INDEPENDENT there, which is why this is not simply a fold of the parts:
     * folding the parts would change the value and owe another device run.
     * What is shared is the LIST, which is the thing that drifts. */
#define TW_FOLD(field) hash = fnv_bytes(hash, world->field, WORLD_CELLS);
    WORLD_BYTE_ARRAYS(TW_FOLD)
#undef TW_FOLD
    /* HEIGHT, SEPARATELY AND BY `sizeof`. See `world_hash_parts` above; the
     * cast is to a byte pointer for the FNV walk and the LENGTH is the array's
     * own size, not a cell count. Order matches the parts: after the byte
     * arrays, before `vis`. */
    hash = fnv_bytes(hash, (const uint8_t *)world->height,
                     (int)sizeof world->height);
    /* `band` AND `wet` ARE IN THE LIST ABOVE and neither is decoration. The
     * band decides what floods; `wet` is the tide's own state. `seen` decides
     * what the player may designate, and designation creates jobs. Adding any
     * of them MOVES world_hash and requires a `make check-device` re-run --
     * -- which is the point of hashing them.
     *
     * THE TIDE'S SCALARS. The hash must cover the tide, or
     * `check-device` prints agreement about everything except the thing the
     * tide added -- exactly what happened once when
     * `jobs_done` and `grade_sum` sat outside it.
     *
     * `wet`, then the scalars. THE CANDIDATE QUEUE'S CONTENTS ARE NOT HASHED
     * and that is a decision rather than an omission: `candidate_n` is, so a
     * divergence in the queue's LENGTH is caught here, and a divergence in its
     * ORDER changes which tiles go under on the next tick, which `wet` catches
     * one tick later. Hashing 3900 transient entries to catch a divergence
     * one tick earlier is not worth what it costs to compute every call. */

    {
        /* 10 SINCE THE CYCLE OBJECT: phase replaces the retired per-step
         * clock in bytes 4..5, and the cycle counter joins in 8..9. Both
         * decide WHEN the water moves and what the spring rhythm does, so a
         * divergence in either would change `wet` only ticks later -- hashing
         * them surfaces it at the state that diverged, not downstream
         * (the jobs_done/grade_sum precedent). Low 16 bits each, same
         * as clock and candidate_n always got: phase < 6000 and any cycle
         * divergence shows in its low bytes first. */
        /* 11 SINCE THE BELL: recall joins at t[10]. It decides where every
         * pawn walks, so a divergence in it would surface as divergent
         * POSITIONS several ticks later rather than as the state that
         * diverged -- same lesson as above. */
        uint8_t t[13];

        t[0] = world->tide.waterline;
        t[1] = (uint8_t)world->tide.dir;
        t[2] = world->tide.sweeping;
        t[3] = world->fall;   /* was reserved-zero until the fall landed */
        t[4] = (uint8_t)(world->tide.phase & 0xFFu);
        t[5] = (uint8_t)((world->tide.phase >> 8) & 0xFFu);
        t[6] = (uint8_t)(world->tide.candidate_n & 0xFFu);
        t[7] = (uint8_t)((world->tide.candidate_n >> 8) & 0xFFu);
        t[8] = (uint8_t)(world->tide.cycle & 0xFFu);
        t[9] = (uint8_t)((world->tide.cycle >> 8) & 0xFFu);
        t[10] = world->recall;   /* the bell */
        /* 13 SINCE THE MOON: it decides which cycles spring and how much
         * light a night has, so a divergence would surface as a different
         * waterline several hundred ticks later rather than as the state that
         * diverged. Low 16 bits, as phase and cycle get. */
        t[11] = (uint8_t)(world->moon & 0xFFu);
        t[12] = (uint8_t)((world->moon >> 8) & 0xFFu);
        hash = fnv_bytes(hash, t, sizeof t);
        /* Folded only while a storm's tide is set, so other runs keep theirs. */
        if (world->tide.surge_high != 0u) {
            uint8_t u[3];

            u[0] = world->tide.surge_high;
            u[1] = (uint8_t)(world->tide.surge_cycle & 0xFFu);
            u[2] = (uint8_t)((world->tide.surge_cycle >> 8) & 0xFFu);
            hash = fnv_bytes(hash, u, sizeof u);
        }
        /* THE RELEASE BANDS, folded AFTER the scalar block rather
         * than into it -- they are an array, not a scalar, and `t` is sized by
         * hand.
         *
         * HASHED FOR THE SAME REASON AS THE SCALARS. A divergence in a release
         * band changes WHEN a pawn goes
         * back to work, which surfaces as divergent positions many ticks later
         * rather than as the state that diverged -- the same precedent, where
         * `jobs_done` and `grade_sum` sat outside the hash and printed
         * agreement about everything except the thing that moved. */
        hash = fnv_bytes(hash, world->recall_band,
                         (int)sizeof world->recall_band);
    }
    /* THROUGH THE SEAM. world.c cannot fold the array itself -- the handle is
     * opaque -- which is the enforcement working rather than an inconvenience. */
    hash = vis_hash(world->vis, hash);
    return hash;
}

int world_sector(int col, int row, int org_col, int org_row)
{
    int dc  = col - org_col;
    int dr  = row - org_row;
    int adc = (dc < 0) ? -dc : dc;
    int adr = (dr < 0) ? -dr : dr;
    int q;

    if ((dc == 0) && (dr == 0)) { return -1; }
    if (dr >= 0) { q = (dc >= 0) ? 0 : 1; }
    else         { q = (dc <  0) ? 2 : 3; }
    return (q * 2) + ((adc >= adr) ? 0 : 1);
}

void world_reveal_spawns(world_t *world)
{
    int i;

    if (world == NULL) { return; }
    if ((world->spawn_n > 0u) && (world->spawn[0] >= 0) &&
        (world->spawn[0] < WORLD_CELLS)) {
        vis_record(world->vis, (int)world->spawn[0],
                   world_sight_radius(world, (int)world->spawn[0]));
        world_refresh_memory(world);
        return;
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (world->kind[i] == (uint8_t)K_PAWN) {
            vis_record(world->vis, i, world_sight_radius(world, i));
        }
    }
    world_refresh_memory(world);
}

/* IT RECORDS RATHER THAN OBSERVES, AND THAT IS THE ONLY HONEST FORM
 * IT HAS LEFT. Its one remaining caller is the schema 4->5 migration, which
 * reconstructs what a file knew from `K_PAWN` tiles: the file holds no pawn
 * INDICES, so there is nobody to attribute the knowledge to. Ownerless
 * knowledge is exactly what the record is, and a migrated colony's opening
 * view being permanent is the right answer -- it cannot fade with a witness
 * the file never named. */

void world_observe(world_t *world, int pawn, int tile, int radius, int route)
{
    int row;
    int col;
    int dr;

    if (world == NULL)                       { return; }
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
            vis_learn(world->vis, t, pawn, route);
            /* A TELLING DOES NOT REFRESH THE MEMORY. Being told where a place
             * is does not tell you what it looks like this minute -- the
             * memory keeps whatever the last person to WATCH it left there,
             * which for never-watched ground is nothing. The record's asymmetry,
             * one layer down from the record. */
            if (route == TW_ROUTE_DIRECT) {
                vis_remember(world->vis, t, world_cell_now(world, t));
            }
        }
    }
}

tw_memcell_t world_memory(const world_t *world, int tile)
{
    tw_memcell_t out;

    if (world != NULL) { return vis_recall(world->vis, tile); }
    (void)memset(&out, 0, sizeof out);
    out.kind = TW_KIND_UNSEEN;
    return out;
}

void world_refresh_memory(world_t *world)
{
    int i;

    if (world == NULL) { return; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (!vis_seen(world->vis, i, TW_VIEWER_COLONY)) { continue; }
        vis_remember(world->vis, i, world_cell_now(world, i));
    }
}

/* ---- THE MOON ------------------------------------------------------------
 *
 * Two readings of one number. `world_moon_light_at` is what the night sees;
 * `world_moon_at_cycle` is what the tide asks. They are the same phase
 * because syzygy is the same event for both -- sun and moon pulling together
 * is the biggest water AND either a full face or a dark one. */

unsigned world_moon_light_at(uint32_t moon)
{
    uint32_t p = moon % (uint32_t)WORLD_MOON_TICKS;

    if (p > (uint32_t)WORLD_MOON_HALF) { p = (uint32_t)WORLD_MOON_TICKS - p; }
    return (unsigned)((p * (uint32_t)WORLD_MOON_FULL) / (uint32_t)WORLD_MOON_HALF);
}

unsigned world_moon_light(const world_t *w)
{
    return world_moon_light_at(w->moon);
}

uint32_t world_tide_start_phase(const world_t *w)
{
    return ((uint32_t)WORLD_MOON_TICKS - world_moon_at_cycle(w, 0u))
           % (uint32_t)WORLD_MOON_TICKS;
}

uint32_t world_moon_at_cycle(const world_t *w, uint32_t cycle)
{
    uint32_t step = (uint32_t)w->site.cycle_ticks % (uint32_t)WORLD_MOON_TICKS;
    uint32_t start;
    uint32_t d;

    /* The moon at THIS cycle's start: wind back the ticks already spent in it.
     * `phase` is ticks into the cycle and is always below `cycle_ticks`. */
    start = (w->moon + (uint32_t)WORLD_MOON_TICKS
             - (w->tide.phase % (uint32_t)WORLD_MOON_TICKS))
            % (uint32_t)WORLD_MOON_TICKS;
    if (cycle >= w->tide.cycle) {
        d = (cycle - w->tide.cycle) % (uint32_t)WORLD_MOON_TICKS;
        return (uint32_t)((start + (uint32_t)(((uint64_t)d * (uint64_t)step)
                                              % (uint64_t)WORLD_MOON_TICKS))
                          % (uint32_t)WORLD_MOON_TICKS);
    }
    d = (w->tide.cycle - cycle) % (uint32_t)WORLD_MOON_TICKS;
    return (uint32_t)((start + (uint32_t)WORLD_MOON_TICKS
                       - (uint32_t)(((uint64_t)d * (uint64_t)step)
                                    % (uint64_t)WORLD_MOON_TICKS))
                      % (uint32_t)WORLD_MOON_TICKS);
}
