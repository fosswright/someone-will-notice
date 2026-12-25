#include <stdio.h>
#include <string.h>

#include "chron.h"
#include "conn.h"
#include "tide.h"
#include "dossier.h"
#include "arena.h"
#include "save.h"
#include "version.h"
#include "scenario.h"
#include "sim.h"
#include "world.h"
#include "worldgen.h"

static world_t g_world;
static sim_t   g_sim;

static int  scenario_run(uint32_t seed, int ticks, scenario_obs_t *obs);
/* Observer scratch state. Not in scenario_obs_t: it is bookkeeping the caller
 * has no use for, and putting it there would invite someone to read it. */
typedef struct {
    uint8_t  was_idle[SIM_MAX_PAWNS];
    uint8_t  walking[SIM_MAX_PAWNS];
    uint32_t walk_ticks[SIM_MAX_PAWNS];
    uint32_t last_stockpiled;
    int32_t  prev_tile[SIM_MAX_PAWNS];
    uint8_t  prev_wet[WORLD_CELLS];
    uint8_t  have_prev;
    /* Which pawns the OBSERVER has counted as submerged. Observer
     * state, deliberately not sim state -- the whole point is a second
     * instrument that shares nothing with pawn_die's path. */
    uint8_t  submerged_once[SIM_MAX_PAWNS];
    /* The observer's own consecutive-submersion run per
     * pawn, and its once-latch. Same shape as submerged_once -- observer
     * state, no sim code -- but tracking the DURATION the new death rule is
     * denominated in rather than first contact. */
    uint16_t sub_run[SIM_MAX_PAWNS];
    uint8_t  drowned_seen[SIM_MAX_PAWNS];
    uint8_t  death_seen[SIM_MAX_PAWNS];
    /* OBSERVER STATE, deliberately not sim state -- the same rule
     * `submerged_once` follows. Putting a previous-rung field on `pawn_t`
     * would reach the save schema, and instrumentation must not. */
    uint8_t  prev_rung[SIM_MAX_PAWNS];
    uint8_t  have_prev_rung;
    uint16_t prev_waterline;
    /* This observer CANNOT use
     * `st->prev_tile`: `observe_stranding` overwrites it with the CURRENT tile
     * and runs EARLIER in `observe_tick`, so by the time this reads it, "did
     * the pawn move" is always false. A predicate about the old state must be
     * read before whatever updates it -- or, as here, kept separately. */
    int32_t  rung_prev_tile[SIM_MAX_PAWNS];
} obs_state_t;

static void observe_walks(scenario_obs_t *obs, const sim_t *sim, obs_state_t *st);
static void observe_rungs(scenario_obs_t *obs, const sim_t *sim,
                          const world_t *world, obs_state_t *st);
static void observe_submersions(scenario_obs_t *obs, const sim_t *sim,
                                const world_t *world, obs_state_t *st);
static void observe_tick(scenario_obs_t *obs, const sim_t *sim,
                         const world_t *world, obs_state_t *st);

/* THE SECOND INSTRUMENT: each pawn counted ONCE, on the first tick the
 * observer finds it standing on wet ground. Runs after sim_tick, so it sees
 * the same post-movement post-tide world the drown sweep tested -- one
 * exposure definition, two independent counters. A pawn that drowned this
 * tick is dead AND wet here, and is counted; dead pawns do not move, so the
 * once-latch cannot double-count them. Split out for the complexity limit,
 * like every observe_* around it. */
static void observe_submersions(scenario_obs_t *obs, const sim_t *sim,
                                const world_t *world, obs_state_t *st)
{
    int q;

    for (q = 0; q < sim->pawn_n; ++q) {
        if (st->submerged_once[q] != 0u)              { continue; }
        if (world->wet[sim->pawn[q].tile] == 0u)      { continue; }
        st->submerged_once[q] = 1u;
        obs->first_submersions++;
    }
    /* The death rule is DURATION at depth, so the
     * reconciling instrument counts pawns the observer itself saw submerged
     * (depth >= SIM_WATER_BLOCK_DEPTH) for SIM_DROWN_TICKS consecutive
     * ticks. It runs after sim_tick on the same post-movement post-tide
     * world the drown sweep tested, keeps its own run counters, and reads
     * no sim drowning state -- not `drown`, not `alive`, not `deaths`. The
     * CONSTANTS are shared deliberately: one exposure definition, two
     * independent counters, exactly the arrangement first_submersions had
     * under contact-kills. A dead pawn stays where it drowned, so its run
     * keeps counting past the threshold; the once-latch keeps the count a
     * count of pawns rather than of wet ticks. */
    for (q = 0; q < sim->pawn_n; ++q) {
        if (world_water_state(world, (int)sim->pawn[q].tile) ==
            WATER_SUBMERGED) {
            st->sub_run[q]++;
        } else {
            st->sub_run[q] = 0u;
        }
        if ((st->sub_run[q] >= (uint16_t)SIM_DROWN_TICKS) &&
            (st->drowned_seen[q] == 0u)) {
            st->drowned_seen[q] = 1u;
            obs->drownings_observed++;
        }
        /* The discriminator (scenario.h): a death whose observed run had
         * not reached the duration. `alive` is read here as the OUTCOME
         * being timed, not as drowning state -- the run counter it is
         * checked against is entirely the observer's own. */
        if ((sim->pawn[q].alive == 0u) && (st->death_seen[q] == 0u)) {
            st->death_seen[q] = 1u;
            if (st->sub_run[q] < (uint16_t)SIM_DROWN_TICKS) {
                obs->premature_deaths++;
            }
        }
    }
}

/* WHAT MOVED A PAWN BETWEEN RUNGS. Runs after `sim_tick`, on the
 * same post-movement post-tide world every other observer here reads.
 *
 * THE FIRST TICK ESTABLISHES A BASELINE AND COUNTS NOTHING. Without the latch
 * every pawn would register a transition from an unset rung on tick one --
 * seven phantom events per run, which is the shape of a counter that reports
 * its own initialisation. */
static void observe_rungs(scenario_obs_t *obs, const sim_t *sim,
                          const world_t *world, obs_state_t *st)
{
    int      q;
    int      water_moved;

    water_moved = (st->have_prev_rung != 0u) &&
                  ((uint16_t)world->tide.waterline != st->prev_waterline);

    for (q = 0; q < sim->pawn_n; ++q) {
        uint8_t now = (uint8_t)world_water_rung(world, (int)sim->pawn[q].tile);

        if (sim->pawn[q].alive == 0u) {
            /* A DEAD PAWN DOES NOT MOVE AND THE TIDE STILL COVERS IT. Counting
             * its rung changes would attribute the water's advance to a body,
             * and it is excluded from the denominator for the same reason. */
            st->prev_rung[q]      = now;
            st->rung_prev_tile[q] = sim->pawn[q].tile;
            continue;
        }
        obs->rung_ticks++;
        if ((st->have_prev_rung != 0u) && (now != st->prev_rung[q])) {
            int moved = (sim->pawn[q].tile != st->rung_prev_tile[q]);

            if ((moved != 0) && (water_moved != 0)) { obs->rung_both++; }
            else if (moved != 0)                    { obs->rung_moves++; }
            else if (water_moved != 0)              { obs->rung_water++; }
            /* NEITHER MOVED AND THE RUNG CHANGED ANYWAY IS NOT COUNTED AND IS
             * NOT SILENTLY DROPPED: it cannot happen, because the rung is a
             * pure function of the tile's height and the waterline. If this
             * branch ever mattered, one of those two assumptions is false --
             * and the totals not summing to the transitions is how a reader
             * would see it. */
        }
        st->prev_rung[q]      = now;
        st->rung_prev_tile[q] = sim->pawn[q].tile;
    }
    st->prev_waterline  = (uint16_t)world->tide.waterline;
    st->have_prev_rung  = 1u;
}

static int     g_wall_pocket;

/* THE EXPLORE ARM. Set only by `scenario_explore`, cleared immediately
 * after, exactly as `g_wall_pocket` is -- so the default path is untouched and
 * `check-device`'s standing scenario cannot notice this exists. */
static int      g_explore_order;
static uint16_t g_roam_spawn[SIM_MAX_PAWNS];
static int32_t  g_roam_prev_dst[SIM_MAX_PAWNS];
static uint8_t  g_roam_arr_counted[SIM_MAX_PAWNS];
static uint32_t g_roam_dist_max;
static uint64_t g_roam_dist_sum;
static uint64_t g_roam_dist_n;
static uint32_t g_roam_deep_sel;
static uint32_t g_roam_deep_arr;
static uint32_t g_roam_dest_n;
/* THE SECTOR SPREAD, AND ITS DENOMINATOR.
 *
 * `g_roam_sect_hit` is a bitmask of the eight 45-degree sectors that received
 * at least one explore destination. `g_roam_sect_live` is the bitmask of
 * sectors that CONTAINED reachable never-seen ground at tick 0 -- the sectors
 * the colony could have gone to.
 *
 * **THE ORIGIN IS THE SPAWN CENTROID AND IT IS FIXED FOR THE RUN.** It is
 * deliberately NOT the mechanism's own anchor: that measures distance from
 * `pawn[0]`'s CURRENT tile, which drifts, and judging a drifting mechanism
 * against a drifting ruler lets both move together. */
static uint8_t  g_roam_sect_hit;
static uint8_t  g_roam_sect_live;
static int      g_roam_org_c;
static int      g_roam_org_r;

/* ONE OF EIGHT SECTORS, BY INTEGER COMPARISON ONLY -- no trigonometry, so the
 * partition is exact and identical on both platforms. Quadrant by the signs,
 * then the diagonal half by which axis dominates. The sector NUMBERS carry no
 * compass meaning; only the partition matters, and it is a fixed 45 degrees. */
/* THE RUN'S OWN ORIGIN, APPLIED. The partition itself lives in `world.c` --
 * `world_sector` -- because THREE consumers need it: this counter, the explore
 * mechanism in `sim.c`, and `tools/roam.c` binning the SEEN maps. A copy per
 * consumer is the parallel-copy defect and would drift silently,
 * since every copy keeps compiling. `sim.c` cannot include this header, so the
 * shared definition has to sit BELOW both. */
static int roam_sector(int col, int row)
{
    return world_sector(col, row, g_roam_org_c, g_roam_org_r);
}

static int roam_bits(uint8_t mask)
{
    int n = 0;
    int b;

    for (b = 0; b < 8; ++b) {
        if ((mask & (uint8_t)(1u << b)) != 0u) { n++; }
    }
    return n;
}
static uint8_t  g_ever_reach[WORLD_CELLS];
static uint8_t  g_ever_insight[WORLD_CELLS];
static uint16_t g_pawn_prev[SIM_MAX_PAWNS];
static uint32_t g_last_rebuilds;
static uint64_t g_roam_disp_sum;
static uint64_t g_roam_disp_n;
static uint8_t  g_roam_took[SIM_MAX_PAWNS];

static void roam_reset(const sim_t *sim, const world_t *world);
static void roam_sect_reset(const sim_t *sim, const world_t *world);
static void roam_tick(const sim_t *sim, const world_t *world);
static void roam_note_dest(int p, const pawn_t *pw, const world_t *world);
static void roam_finish(scenario_obs_t *obs, const sim_t *sim,
                        const world_t *world);

/* SPAWN TILES CAPTURED BEFORE THE FIRST TICK, because distance-from-home is
 * meaningless measured against where a pawn happens to be later. */
static void roam_reset(const sim_t *sim, const world_t *world)
{
    int p;

    g_roam_dist_max = 0u;
    g_roam_dist_sum = 0uLL;
    g_roam_dist_n   = 0uLL;
    g_roam_deep_sel = 0u;
    g_roam_deep_arr = 0u;
    g_roam_dest_n   = 0u;
    g_roam_disp_sum = 0uLL;
    g_roam_disp_n   = 0uLL;
    g_last_rebuilds = 0u;
    {
        int i;

        for (i = 0; i < WORLD_CELLS; ++i) {
            g_ever_reach[i]   = 0u;
            g_ever_insight[i] = 0u;
        }
    }
    for (p = 0; p < SIM_MAX_PAWNS; ++p) {
        g_roam_spawn[p]       = (uint16_t)sim->pawn[p].tile;
        g_roam_prev_dst[p]    = -1;
        g_roam_arr_counted[p] = 0u;
        g_roam_took[p]        = 0u;
        g_pawn_prev[p]        = 0xFFFFu;
    }
    roam_sect_reset(sim, world);
}

/* THE ORIGIN AND THE DENOMINATOR, BOTH TAKEN AT TICK 0.
 *
 * Split from `roam_reset` for the complexity limit, and it reads better named:
 * everything here is fixed before the first tick and nothing in the run may
 * change it. */
static void roam_sect_reset(const sim_t *sim, const world_t *world)
{
    long sc = 0L;
    long sr = 0L;
    int  n  = 0;
    int  p;
    int  i;
    int  from;

    g_roam_sect_hit  = 0u;
    g_roam_sect_live = 0u;
    for (p = 0; p < sim->pawn_n; ++p) {
        sc += (long)(g_roam_spawn[p] % WORLD_W);
        sr += (long)(g_roam_spawn[p] / WORLD_W);
        n++;
    }
    if (n == 0) { g_roam_org_c = 0; g_roam_org_r = 0; return; }
    g_roam_org_c = (int)(sc / (long)n);
    g_roam_org_r = (int)(sr / (long)n);
    if (sim->pawn_n < 1) { return; }
    from = (int)sim->pawn[0].tile;
    for (i = 0; i < WORLD_CELLS; ++i) {
        int sect;

        if (vis_seen(world->vis, i, TW_VIEWER_COLONY)) { continue; }
        if (!conn_reachable(from, i))                  { continue; }
        sect = roam_sector(i % WORLD_W, i / WORLD_W);
        if (sect >= 0) { g_roam_sect_live |= (uint8_t)(1u << sect); }
    }
}

/* ONE TICK'S DISTANCE AND DEPTH BOOKKEEPING.
 *
 * `[THE ARRIVAL IS COUNTED ONCE PER DESTINATION, NOT ONCE PER TICK STANDING ON
 *   IT.]` A pawn that reaches a blocking tile and stays there is one arrival;
 * counting per tick would report the dwell rather than the event, and the two
 * differ by however long it survives -- which is not what is being asked. */
/* THE TWO COUNTS FOR ONE PAWN, EXTRACTED FOR THE COMPLEXITY LIMIT. The
 * split is not cosmetic: selection and arrival are different events on
 * different clocks, and the lint asking for them apart is the same reading. */
static void roam_note_dest(int p, const pawn_t *pw, const world_t *world)
{
    int32_t dst = pw->idle_dst;

    if (dst != g_roam_prev_dst[p]) {
        g_roam_prev_dst[p]    = dst;
        g_roam_arr_counted[p] = 0u;
        if (dst >= 0) {
            int sect = roam_sector((int)dst % WORLD_W, (int)dst / WORLD_W);

            if (sect >= 0) { g_roam_sect_hit |= (uint8_t)(1u << sect); }
            g_roam_dest_n++;
            if (world_water_depth(world, (int)dst)
                >= (uint8_t)WORLD_WATER_BLOCKS_AT) {
                g_roam_deep_sel++;
            }
        }
    }
    if ((dst < 0) || ((int32_t)pw->tile != dst)) { return; }
    if (g_roam_arr_counted[p] != 0u)             { return; }
    g_roam_arr_counted[p] = 1u;
    if (world_water_depth(world, (int)pw->tile)
        >= (uint8_t)WORLD_WATER_BLOCKS_AT) {
        g_roam_deep_arr++;
    }
}

/* MEAN PAIRWISE MANHATTAN DISTANCE ACROSS LIVING PAWNS, THIS TICK. Every
 * unordered pair once. A colony of one contributes nothing rather than zero --
 * a single pawn has no dispersion, and counting it as 0 would drag the mean
 * toward "clustered" exactly when the colony is dying. */
static void roam_disperse(const sim_t *sim)
{
    int a;

    for (a = 0; a < sim->pawn_n; ++a) {
        int b;

        if (sim->pawn[a].alive == 0u) { continue; }
        for (b = a + 1; b < sim->pawn_n; ++b) {
            int ac;
            int ar;
            int bc;
            int br;

            if (sim->pawn[b].alive == 0u) { continue; }
            ac = (int)sim->pawn[a].tile % WORLD_W;
            ar = (int)sim->pawn[a].tile / WORLD_W;
            bc = (int)sim->pawn[b].tile % WORLD_W;
            br = (int)sim->pawn[b].tile / WORLD_W;
            g_roam_disp_sum += (uint64_t)(((ac > bc) ? (ac - bc) : (bc - ac))
                                        + ((ar > br) ? (ar - br) : (br - ar)));
            g_roam_disp_n++;
        }
    }
}

/* EVER-REACHABLE, ACCUMULATED WHENEVER CONNECTIVITY CHANGES.
 *
 * **REACHABILITY IS A PROPERTY OF THE MAP AT A WATERLINE**, because the tide
 * feeds connectivity -- so a tile reachable only at a spring low must not be
 * classed unreachable because the scan happened at high water. **The union over
 * the run is the predicate that matters.**
 *
 * IT RESCANS ONLY WHEN `conn_rebuild_count` MOVES. Connectivity cannot change
 * without a rebuild, so a per-tick scan would ask the same question 12,000
 * times for one answer -- 110 million lookups for the result a few hundred
 * thousand give. */
static void roam_reach(const sim_t *sim)
{
    uint32_t n = conn_rebuild_count();
    int i;
    int from;

    if ((n == g_last_rebuilds) && (n != 0u)) { return; }
    g_last_rebuilds = n;
    if (sim->pawn_n < 1) { return; }
    from = (int)sim->pawn[0].tile;
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (g_ever_reach[i] != 0u)   { continue; }
        if (conn_reachable(from, i)) { g_ever_reach[i] = 1u; }
    }
}

/* EVERY TILE ANY PAWN HAS EVER BEEN ABLE TO SEE FROM WHERE IT STOOD.
 *
 * **THE RADIUS IS TAKEN AT THE PAWN'S TILE, NOT AT THE TILE BEING CLASSIFIED.**
 * `world_sight_radius` is `fog_radius_for_height`, so sight is ASYMMETRIC -- a
 * pawn on high ground sees further than one in a channel. Reading the radius at
 * the target would **inflate `out of sight` for low ground and deflate it for
 * high**, which is a wrong answer with a direction.
 *
 * STAMPED ONLY WHEN A PAWN MOVES: standing still cannot reveal a new tile, and
 * re-stamping a stationary pawn every tick is the same disc redrawn. */
static void roam_sight(const sim_t *sim, const world_t *world)
{
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        int r;
        int c0;
        int r0;
        int dy;

        if (sim->pawn[p].alive == 0u)                      { continue; }
        if (g_pawn_prev[p] == (uint16_t)sim->pawn[p].tile)  { continue; }
        g_pawn_prev[p] = (uint16_t)sim->pawn[p].tile;
        r  = world_sight_radius(world, (int)sim->pawn[p].tile);
        c0 = (int)sim->pawn[p].tile % WORLD_W;
        r0 = (int)sim->pawn[p].tile / WORLD_W;
        for (dy = -r; dy <= r; ++dy) {
            int dx;
            int y = r0 + dy;

            if ((y < 0) || (y >= WORLD_H)) { continue; }
            for (dx = -r; dx <= r; ++dx) {
                int x = c0 + dx;

                if ((x < 0) || (x >= WORLD_W)) { continue; }
                g_ever_insight[(y * WORLD_W) + x] = 1u;
            }
        }
    }
}

static void roam_tick(const sim_t *sim, const world_t *world)
{
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        const pawn_t *pw = &sim->pawn[p];
        int  sc;
        int  sr;
        int  tc;
        int  tr;
        int  d;

        if (pw->alive == 0u) { continue; }
        /* TAKE-UP, COUNTED WHERE IT HAPPENS. A pawn that has left
         * `EXPLORE_NONE` is one the order reached; counted once per pawn, not
         * per tick, because the question is how many took it and not how long
         * they held it. */
        if ((pw->explore_state != (uint8_t)EXPLORE_NONE) &&
            (g_roam_took[p] == 0u)) {
            g_roam_took[p] = 1u;
        }
        sc = (int)g_roam_spawn[p] % WORLD_W;
        sr = (int)g_roam_spawn[p] / WORLD_W;
        tc = (int)pw->tile % WORLD_W;
        tr = (int)pw->tile / WORLD_W;
        d  = ((tc > sc) ? (tc - sc) : (sc - tc))
           + ((tr > sr) ? (tr - sr) : (sr - tr));
        if ((uint32_t)d > g_roam_dist_max) { g_roam_dist_max = (uint32_t)d; }
        g_roam_dist_sum += (uint64_t)d;
        g_roam_dist_n++;

        roam_note_dest(p, pw, world);
    }
    roam_disperse(sim);
    roam_reach(sim);
    roam_sight(sim, world);
}

/*  *
 * It read: *the seen count is taken once at the end and that is sound because
 * fog does not re-close ... if fog ever became forgetful this scan would
 * silently start measuring something else.* FOG IS NOW FORGETFUL. Knowledge is
 * per colonist and ground leaves the map when its last living witness dies,
 * so this scan no longer counts the ever-seen set.
 *
 * SO THE NAME IS NOW WRONG BY ONE WORD AND THE MEANING IS STATED INSTEAD OF
 * RENAMED: `roam_seen_total` is WHAT THE COLONY KNOWS AT THE END, which is what
 * every check reading it actually wants -- how much map the player has. The
 * ever-seen set is a different question and `--dev-where`'s `dev: know` line
 * answers it, because it is the one that has to distinguish the two. */
static void roam_finish(scenario_obs_t *obs, const sim_t *sim,
                        const world_t *world)
{
    int i;
    uint32_t seen = 0u;

    for (i = 0; i < WORLD_CELLS; ++i) {
        if (vis_seen(world->vis, i, TW_VIEWER_COLONY)) { seen++; }
    }
    obs->roam_dist_max      = g_roam_dist_max;
    obs->roam_dist_mean_x100 =
        (g_roam_dist_n == 0uLL)
            ? 0u
            : (uint32_t)((g_roam_dist_sum * 100uLL) / g_roam_dist_n);
    obs->roam_seen_total    = seen;
    {
        int k;
        uint32_t ns = 0u;
        uint32_t un = 0u;
        uint32_t st = 0u;
        uint32_t co = 0u;
        uint32_t os = 0u;
        uint32_t ux = 0u;

        for (k = 0; k < WORLD_CELLS; ++k) {
            if (vis_seen(world->vis, k, TW_VIEWER_COLONY)) { continue; }
            ns++;
            if (g_ever_reach[k] == 0u) {
                un++;
                /* THE SPLIT BETWEEN UNWALKABLE AND CUT OFF. A tile that is not walkable
                 * ground cannot be "cut off" -- there is nothing there to walk
                 * on. `world_is_walkable` is asked rather than `kind` compared,
                 * so the predicate cannot drift from the one pathing uses. */
                if (!world_is_walkable(world, k)) { st++; } else { co++; }
            }
            else if (g_ever_insight[k] == 0u) { os++; }
            else                              { ux++; }
        }
        obs->roam_never_seen      = ns;
        obs->roam_ns_unreachable  = un;
        obs->roam_ns_stone        = st;
        obs->roam_ns_cutoff       = co;
        obs->roam_ns_out_of_sight = os;
        obs->roam_ns_unexplained  = ux;
    }
    obs->roam_explore_ends  = sim->explore_ends;
    obs->roam_explore_homes = sim->explore_homes;
    obs->roam_disp_mean_x100 =
        (g_roam_disp_n == 0uLL)
            ? 0u
            : (uint32_t)((g_roam_disp_sum * 100uLL) / g_roam_disp_n);
    obs->roam_fold_changed   = sim->fold_claim_changed;
    obs->roam_fold_decisions = sim->fold_decisions;
    obs->roam_pick_captures     = sim->explore_pick_captures;
    obs->roam_pick_frontier_max = sim->explore_pick_frontier_max;
    obs->roam_org_col      = (uint32_t)g_roam_org_c;
    obs->roam_org_row      = (uint32_t)g_roam_org_r;
    obs->roam_sectors_hit  = (uint32_t)roam_bits(g_roam_sect_hit);
    obs->roam_sectors_live = (uint32_t)roam_bits(g_roam_sect_live);
    obs->roam_pick_decisions    = sim->explore_pick_decisions;
    obs->roam_pick_changed      = sim->explore_pick_changed;
    obs->roam_deep_selected = g_roam_deep_sel;
    obs->roam_deep_arrived  = g_roam_deep_arr;
    obs->roam_dest_selected = g_roam_dest_n;
    {
        int q;
        uint32_t took = 0u;

        for (q = 0; q < SIM_MAX_PAWNS; ++q) {
            if (g_roam_took[q] != 0u) { took++; }
        }
        obs->roam_took_order = took;
    }
}
/* THE NO-DESIGNATIONS VARIANT.
 *
 * The check asks whether the map grows WITHOUT the player. The standing
 * scenario designates mining work, so its pawns cross the map because jobs
 * pull them and the fog opens as a side effect of hauling -- which looks
 * exactly like exploration and is not it. This flag removes the jobs so the
 * only thing that can move a pawn is the idle fold. */
static int     g_no_designations;
/* THE REGISTRATION VARIANT: the game with NO PLAYER INPUT AT ALL.
 *
 * `g_no_designations` still designates the STOCKPILE, because the exploration check
 * needs somewhere for disposition-at-rest to send a pawn. The GAME on a fresh
 * launch has no stockpile -- the player places it -- so the two are different
 * worlds and pawns walk differently in each.
 *
 * THAT MATTERS ONLY BECAUSE SOMETHING IS BEING REGISTERED AGAINST IT. The
 * expected appearance has to be written down before anyone looks, and an
 * expectation computed from the wrong scenario is not an expectation. */
static int     g_untouched;
static uint8_t g_pocket[WORLD_CELLS];

#define POCKET_RING  7   /* outer edge, walled */
#define POCKET_BAND  1u  /* interior band -- low, so any waterline above it
                          * would flood it if rock did not stop the water */

/* THE WALL'S BAND, NAMED BECAUSE CHANGING IT IS AN EXPERIMENT.
 *
 * At POCKET_BAND the ring stops water ONLY by being rock, so deleting the
 * rock rule floods the pocket and the sealed-pocket check fails. That is what makes the
 * pass mean something.
 *
 * SET IT TO world_band_count(world) - 1 AND THE CRITERION GOES BLIND. The ring then stops
 * water by ELEVATION -- the flood needs `band < waterline` and the waterline
 * never reaches 15 -- so the pocket is sealed whether or not rock stops water,
 * and every clause passes with the rock rule deleted. That was the first
 * version of the check, and it was blind to exactly that.
 *
 * Left as a named constant so the demonstration is one edit rather than an
 * anecdote. */
#define POCKET_WALL_BAND POCKET_BAND

static void observe_work_end(scenario_obs_t *obs, const sim_t *sim,
                             obs_state_t *st);
static void observe_stranding(scenario_obs_t *obs, const sim_t *sim,
                              const world_t *world, obs_state_t *st);
static int  has_earlier_wet_neighbour(int i);
static void score_c2(scenario_obs_t *obs);
static void score_withheld(scenario_obs_t *obs, int i, uint32_t bar);
static void score_c3(scenario_obs_t *obs);
static void observe_tide(scenario_obs_t *obs, const world_t *world,
                         uint32_t waterline);
static int  site_is_clear(const world_t *world, int orow, int ocol);
static int  find_pocket_site(const world_t *world, int *orow, int *ocol);
static void pocket_reach_check(const world_t *world, scenario_obs_t *obs);
static void wall_a_pocket(world_t *world, scenario_obs_t *obs);
static void count_low_veins(scenario_obs_t *obs, const world_t *world);
static void observe_start(scenario_obs_t *obs, const world_t *world);

/* One tick's worth of idle observation. Split out for the complexity limit,
 * the same reason advance_along_path() is its own function -- and it reads
 * better named: this is what a tick looks like from the outside.
 *
 * NULL obs collects nothing, which is how the hash and histogram callers get
 * a run that is byte-identical to an unobserved one. */
/* A walk's end, measured. Called when a pawn that had a path no longer has
 * one, which is the only signal the sim gives that a walk finished -- it is
 * also raised by a walk that was abandoned rather than completed, and that is
 * deliberate: an abandoned walk still consumed the ticks. */
static void observe_walks(scenario_obs_t *obs, const sim_t *sim, obs_state_t *st)
{
    int q;

    for (q = 0; q < SIM_MAX_PAWNS; ++q) {
        int have = (sim->pawn[q].path.len > 0) ? 1 : 0;

        if ((have != 0) && (st->walking[q] == 0u)) {
            st->walking[q] = 1u;
            st->walk_ticks[q] = 0u;
            obs->walk_len_total += (uint32_t)sim->pawn[q].path.len;
        } else if (have != 0) {
            st->walk_ticks[q]++;
        } else if (st->walking[q] != 0u) {
            obs->walks++;
            obs->walk_ticks_total += st->walk_ticks[q];
            if (st->walk_ticks[q] > obs->walk_ticks_max) {
                obs->walk_ticks_max = st->walk_ticks[q];
            }
            st->walking[q] = 0u;
        } else {
            (void)0;
        }
    }
}

/* THE TIDE'S HIGH-WATER MARKS, counted per tick rather than at the end,
 * because a falling tide drains: a run that flooded and receded ends
 * identical to one that never flooded and the end state cannot separate them.
 *
 * Three counts, not one. `wet_peak` says water arrived at all.
 * `wet_vein_peak` is the count of veins the tide reaches. `wet_wall_peak` is a CONTROL --
 * water standing on solid rock would mean the front spreads through walls,
 * and a sealed low room would not stay dry, which is the whole
 * reachability claim. It should be zero and is reported so a zero can be
 * seen rather than assumed. */
/* THE VEIN-REACH DENOMINATOR, COUNTED BEFORE THE RUN, NOT AFTER IT.
 *
 * Measured at run end this returns the UNDUG veins -- mining has removed the
 * rest -- and the first version did exactly that, reporting 8, where 8 is 117
 * minus the 109 dug. A number taken at the wrong moment wearing the right
 * name. A measurement carries its conditions, and this one's condition is
 * "against the world as worldgen left it". */
/* WHAT THE COLONY CAN SEE, THROUGH THE SEAM.
 *
 * `vis_seen` per tile rather than anything cheaper, because `tw_vis_t` is
 * opaque and there is deliberately no way to read the array. The cost is
 * WORLD_CELLS calls twice per run, which is nothing beside a 20000-tick loop.
 *
 * TW_VIEWER_COLONY, not a pawn. The map is the union over living pawns and
 * the colony viewer is the real case; a pawn viewer would be asking a
 * question the fog model does not pose. */
static void count_visible(const world_t *world, uint32_t *total, uint32_t *low)
{
    int i;

    *total = 0u;
    *low   = 0u;
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (!vis_seen(world->vis, i, TW_VIEWER_COLONY)) { continue; }
        (*total)++;
        /* THE LIVE VEIN BAND, ASKED OF THE GENERATOR. This
         * filtered on `TW_VEIN_BAND` (5) after ore moved to
         * `worldgen_vein_band` (8), so "ore ground the camp can see" was
         * counting a range holding NONE of the 68 veins that sit in band 8 at
         * seed 1234 -- the single most populated band in the distribution. */
        if (world_band(world, i) <= (uint8_t)worldgen_vein_band(world)) {
            (*low)++;
        }
    }
}

/* WHAT IS TRUE BEFORE THE FIRST TICK. Its own function for the same reason
 * `observe_tick` is one, and with the same NULL contract.
 *
 * THAT CONTRACT IS WHY THIS EXISTS. Both writes below sat inline in
 * `scenario_run` and dereferenced `obs` UNCONDITIONALLY, so `simhash`
 * segfaulted for eleven commits -- `scenario_hash` calls
 * `scenario_run(seed, ticks, NULL)` because it wants a hash and no
 * observations. `observe_tick` had the guard; these were added beside it
 * without it. Putting them behind a named observer with the guard at the top
 * is the arrangement that made `observe_tick` correct. */
static void observe_start(scenario_obs_t *obs, const world_t *world)
{
    if (obs == NULL) { return; }
    /* CRITERION 4's INIT TERM, sampled here because "before the tick loop" is
     * the definition of it. Anything after this is a sweep or a dig. */
    obs->conn_rebuilds_init = conn_rebuild_count();
    /* CRITERION 7(a) -- what the camp can see before anyone has moved. */
    obs->vis_low_band = worldgen_vein_band(world);
    count_visible(world, &obs->vis_start_n, &obs->vis_start_low_n);
}

static void count_low_veins(scenario_obs_t *obs, const world_t *world)
{
    int i;

    if (obs == NULL) { return; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((world->kind[i] == (uint8_t)K_VEIN) &&
            (world_band(world, i) < (uint16_t)world->site.tide_bands)) {
            obs->vein_below_ceiling++;
        }
    }
}

/* The veins as worldgen placed them, captured before the run. Mining rewrites
 * `kind`, so this is the only way to ask a question about ORE GROUND after
 * the colony has been digging in it. */
static uint8_t g_was_vein[WORLD_CELLS];
/* Set the first tick a tile is seen dry. What is left unset at the end is ore
 * ground the tide never uncovered. */
static uint8_t g_ever_dry[WORLD_CELLS];
/* THE SUBMERSION HISTORY. `g_sub_tick[i]` is the tick tile i FIRST went under,
 * 0 meaning never; `g_sub_sweep[i]` is which band step did it. Criteria 2, 3
 * and 6 are all joins against these two arrays. */
static uint32_t g_sub_tick[WORLD_CELLS];
static uint32_t g_sub_sweep[WORLD_CELLS];
/* THE ONCE-FLAG for exposed-unseen tiles. A tile can be uncovered by many tides; the
 * check asks how many TILES the tide exposed unseen, not how many times it
 * happened, so each is counted at most once. */
static uint8_t  g_exposed_unseen[WORLD_CELLS];
#define OBS_MAX_TICKS 20001
static uint8_t  g_moving[OBS_MAX_TICKS];   /* was a sweep in flight this tick */

static void observe_tide(scenario_obs_t *obs, const world_t *world,
                         uint32_t waterline)
{
    uint32_t w = 0u;
    uint32_t v = 0u;
    uint32_t k = 0u;
    uint32_t o = 0u;
    uint32_t pw = 0u;
    uint32_t dry_low = 0u;
    int      i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        if (world->wet[i] == 0u) {
            g_ever_dry[i] = 1u;
            /* Dry, and the water COULD have occupied it. Ground the
             * waterline covers that the water never got to.
             *
             * THROUGH `tide_water_reaches`'s OWN PREDICATE, not a copy of it.
             * The first version of this line spelled the rule out inline --
             * a third implementation, written an hour after the shared one
             * was added to stop exactly that. The sea is excluded here
             * because it is not ground, which is an accounting question
             * rather than part of the rule. */
            if ((tide_water_can_enter(world, i, (uint8_t)waterline) != 0) &&
                (world->kind[i] != (uint8_t)K_SEA)) {
                dry_low++;
            }
            continue;
        }
        if (g_pocket[i] != 0u) { pw++; }
        w++;
        if (world->kind[i] == (uint8_t)K_VEIN) { v++; }
        if (g_was_vein[i] != 0u) { o++; }
        if ((world->kind[i] == (uint8_t)K_WALL) ||
            (world->kind[i] == (uint8_t)K_CONSTRUCTED)) { k++; }
    }
    if (w > obs->wet_peak) {
        obs->wet_peak = w;
        obs->wet_peak_waterline = waterline;
        /* CRITERION 5 (b), SAMPLED AT THE MOMENT OF MOST WATER rather than at
         * the end. A run that flooded and receded ends with everything dry,
         * so an end-state count could not tell a sealed pocket from an empty
         * map. */
        obs->dry_below_line_peak = dry_low;
    }
    if (pw > obs->pocket_wet_peak) { obs->pocket_wet_peak = pw; }
    if (v > obs->wet_vein_peak) { obs->wet_vein_peak = v; }
    if (o > obs->wet_oreground_peak) { obs->wet_oreground_peak = o; }
    if (k > obs->wet_wall_peak) { obs->wet_wall_peak = k; }
}

/* WHEN WORK ACTUALLY ENDS. Recorded every tick the condition holds, so the
 * last write wins and no separate "has it stopped" flag is needed.
 *
 * TWO READINGS BECAUSE "OUT OF WORK" HAS TWO MEANINGS, and neither is the
 * mining span everyone has been dividing by. */
/* THE STRANDED HAULER, measured rather than reasoned about.
 *
 * THE DISTINCTION THAT MAKES IT WORTH MEASURING: a pawn who WALKS INTO water
 * and a pawn the water ARRIVES AT both read as "was dry, now wet" if you track
 * the pawn. Only tracking the pawn's TILE separates them -- if the pawn did
 * not move and its tile went dry -> wet, the water came to it. */
static void observe_stranding(scenario_obs_t *obs, const sim_t *sim,
                              const world_t *world, obs_state_t *st)
{
    int q;
    int i;

    for (q = 0; q < SIM_MAX_PAWNS; ++q) {
        int32_t t = sim->pawn[q].tile;

        if (sim->pawn[q].alive == 0u)                  { continue; }
        if ((t < 0) || (t >= WORLD_CELLS))             { continue; }
        if (world->wet[t] != 0u) { obs->pawn_ticks_wet++; }
        if ((st->have_prev != 0u) && (st->prev_tile[q] == t) &&
            (world->wet[t] != 0u) && (st->prev_wet[t] == 0u)) {
            obs->water_reached_pawn++;
        }
    }
    /* THE SUBMERSION HISTORY, recorded here because `prev_wet` already lives in
     * this observer -- a second snapshot would be a second copy of the same
     * state, which is the defect class this project spent a day on. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((world->wet[i] != 0u) && (st->prev_wet[i] == 0u) &&
            (g_sub_tick[i] == 0u)) {
            /* THE SENTINEL COLLISION, COUNTED RATHER THAN ASSUMED AWAY. 0
             * means never, and tick 0 is a real tick, so a submersion here
             * writes the sentinel and vanishes from every count that reads
             * it. Expected zero -- the first band step cannot land before
             * the first DERIVED step interval, `site_band_step_ticks`
             * (~428 ticks on a spring rise) -- and the whole
             * count rests on that, so it is observed rather than
             * argued. */
            if ((sim->tick == 0u) && (world->kind[i] != (uint8_t)K_SEA)) {
                obs->c3_tick0_submersions++;
            }
            g_sub_tick[i]  = sim->tick;
            g_sub_sweep[i] = world->tide.sweeps;
        }
        /* EXPOSED-UNSEEN TILES, COUNTED AT THE TRANSITION AND NOT AT RUN END.
         *
         * THE FIRST VERSION OF THIS COUNTED AT RUN END and read ZERO at all
         * three seeds -- "ever submerged AND now dry AND unseen". The cause
         * was not fog: at tick 20000 the waterline is at the CEILING and
         * `wet_end` equals `wet_peak`, so nothing had been re-exposed yet.
         * The instrument sampled the one moment in the cycle at which the
         * clause cannot be true, and reported a zero that looked like a
         * finding about knowledge. Same shape as the vein denominator
         * taken after mining had removed the veins: a number at the wrong
         * moment wearing the right name.
         *
         * A wet -> dry transition IS the tide exposing ground. Asking whether
         * the colony can see it AT THAT MOMENT is the question the fog model poses,
         * and a pawn arriving later does not retract it. */
        if ((world->wet[i] == 0u) && (st->prev_wet[i] != 0u) &&
            (g_exposed_unseen[i] == 0u) &&
            !vis_seen(world->vis, i, TW_VIEWER_COLONY)) {
            g_exposed_unseen[i] = 1u;
            obs->vis_tide_exposed_unseen++;
        }
    }
    if (sim->tick < (uint32_t)OBS_MAX_TICKS) {
        g_moving[sim->tick] = world->tide.sweeping;
    }
    for (q = 0; q < SIM_MAX_PAWNS; ++q) { st->prev_tile[q] = sim->pawn[q].tile; }
    for (i = 0; i < WORLD_CELLS; ++i)   { st->prev_wet[i] = world->wet[i]; }
    st->have_prev = 1u;
}

static void observe_work_end(scenario_obs_t *obs, const sim_t *sim,
                             obs_state_t *st)
{
    int q;

    if (sim->stockpiled != st->last_stockpiled) {
        obs->last_stockpile_tick = sim->tick;
        st->last_stockpiled = sim->stockpiled;
    }
    for (q = 0; q < SIM_MAX_PAWNS; ++q) {
        if ((sim->pawn[q].alive != 0u) && (sim->pawn[q].job >= 0)) {
            obs->last_job_tick = sim->tick;
            return;
        }
    }
}

static void observe_tick(scenario_obs_t *obs, const sim_t *sim,
                         const world_t *world, obs_state_t *st)
{
    int q;
    int n_idle = 0;

    if (obs == NULL) { return; }

    observe_work_end(obs, sim, st);
    observe_stranding(obs, sim, world, st);

    observe_submersions(obs, sim, world, st);
    observe_rungs(obs, sim, world, st);

    observe_tide(obs, world, (uint32_t)world->tide.waterline);
    if (world->tide.candidate_n > obs->candidate_peak) {
        obs->candidate_peak = world->tide.candidate_n;
    }
    for (q = 0; q < SIM_MAX_PAWNS; ++q) {
        int now_idle;

        if (sim->pawn[q].alive == 0u) { continue; }
        now_idle = (sim->pawn[q].job < 0) ? 1 : 0;
        if (now_idle != 0) {
            n_idle++;
            if (st->was_idle[q] == 0u) { obs->idle_entries++; }
        }
        if (sim->pawn[q].haul_state == (uint8_t)HAUL_WAITING) {
            obs->haul_waiting_ticks++;
        }
        st->was_idle[q] = (uint8_t)now_idle;
    }
    {
        int c;
        uint32_t places = 0u;

        for (c = 0; c < WORLD_CELLS; ++c) {
            if (world_is_place(world, c)) {
                places++;
            }
        }
        if ((obs->ticks_observed == 0u) || (places < obs->places_min)) {
            obs->places_min = places;
        }
        if (places > obs->places_max) { obs->places_max = places; }
        obs->places_sum += places;
    }
    obs->idle_hist[n_idle]++;
    obs->ticks_observed++;
    if (n_idle > 0) { obs->ticks_with_idle++; }
    observe_walks(obs, sim, st);
}

/* DISTINCT TILES THE LIVING ROSTER OCCUPIES. Split out for the complexity
 * limit, as place_cost was -- the loop is O(n^2) over at most SIM_MAX_PAWNS
 * and runs once, at the end of a run.
 *
 * IT EXISTS BECAUSE "SEVEN PAWNS ON FOUR TILES" AND "SEVEN PAWNS ON SEVEN
 * TILES" ARE THE SAME PICTURE and were the same in every count the harness
 * had. Asking a person to count glyphs on a handheld is not a measurement. */
static void roster_occupancy(const sim_t *sim, scenario_obs_t *obs);

static void roster_occupancy(const sim_t *sim, scenario_obs_t *obs)
{
    int a;

    obs->roster_alive = 0u;
    obs->roster_tiles_distinct = 0u;
    for (a = 0; a < SIM_MAX_PAWNS; ++a) {
        int seen = 0;
        int b;

        if (sim->pawn[a].alive == 0u) { continue; }
        obs->roster_alive++;
        for (b = 0; b < a; ++b) {
            if (sim->pawn[b].alive == 0u) { continue; }
            if (sim->pawn[b].tile == sim->pawn[a].tile) { seen = 1; break; }
        }
        if (seen == 0) { obs->roster_tiles_distinct++; }
    }
}

/* Two histories are the same history if they hold the same events. Compared
 * field by field rather than by memcmp of the struct: chron_event_t has a
 * `_pad` member, and padding compares as data. */
static int same_history(const dossier_t *a, const dossier_t *b);

static int same_history(const dossier_t *a, const dossier_t *b)
{
    int i;

    if (a->n_memory != b->n_memory) { return 0; }
    for (i = 0; i < a->n_memory; ++i) {
        if (a->memory[i].tick  != b->memory[i].tick)  { return 0; }
        if (a->memory[i].type  != b->memory[i].type)  { return 0; }
        if (a->memory[i].place != b->memory[i].place) { return 0; }
    }
    return 1;
}

/* THE TWO IDLE-FOLD CHECKS, both against ONE captured S.
 *
 * S IS CAPTURED ONCE, HERE, and every evaluation below uses that one array.
 * The set is emergent and breathes during a run, so
 * "pawn A and pawn B chose differently" would otherwise conflate differing
 * HISTORIES with differing SETS. Holding S fixed is what makes the comparison
 * mean what the check says it means.
 *
 * THE FOLD IS NOT RE-IMPLEMENTED HERE. sim_idle_fold() is the same function
 * the tick loop calls; a measurement that ranked places itself would be
 * measuring a copy, which is the parallel-copy defect in a verification mechanism -- the shape
 * that fails by CONFIRMING. */
static void criterion5(const sim_t *sim, const world_t *world,
                       scenario_obs_t *obs);

/* S's TWO COUNTS, from the class column rather than by re-deriving
 * membership. Re-testing the predicates here would be a SECOND implementation
 * of what S is, and the two could disagree about the set being measured --
 * which is the defect this measurement exists to prevent, arriving through
 * another door.
 *
 * Its own function for the complexity limit, the same reason observe_tick and
 * claim_around are. */
static void split_set_size(scenario_obs_t *obs, const uint8_t *cls, int n)
{
    int c;

    for (c = 0; c < n; ++c) {
        if (cls[c] == (uint8_t)S_FRONTIER) { obs->c5_set_frontier++; }
        else                               { obs->c5_set_places++; }
    }
}

static void criterion5(const sim_t *sim, const world_t *world,
                       scenario_obs_t *obs)
{
    static uint16_t  s[WORLD_CELLS];
    /* THE CLASS COLUMN TRAVELS WITH THE CAPTURED SET. The whole point is
     * that this measurement folds against the SAME S a pawn folds against; a
     * capture that dropped the classes would score every frontier tile as a
     * place and quietly measure a different fold. */
    static uint8_t   s_class[WORLD_CELLS];
    static dossier_t hist[SIM_MAX_PAWNS];
    static int32_t   chose[SIM_MAX_PAWNS];
    int              alive[SIM_MAX_PAWNS];
    int              n_alive = 0;
    int              s_n;
    int              i;
    int              j;

    s_n = sim_places_capture(world, s, s_class, WORLD_CELLS);
    obs->c5_set_size = (uint32_t)s_n;
    split_set_size(obs, s_class, s_n);
    if (s_n <= 0) { return; }

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        ent_ref_t ref;

        if (sim->pawn[i].alive == 0u) { continue; }
        (void)memset(&hist[i], 0, sizeof hist[i]);
        if (chron_ref_find(ent_key_make(chron_run_ordinal(), sim->pawn[i].id),
                           &ref)) {
            dossier_build_one(sim->chron_path, ref, &hist[i]);
        }
        if (hist[i].n_memory == 0) { obs->c5_empty_history++; }
        alive[n_alive] = i;
        n_alive++;
    }

    /* (a) The same pawn, the same S, twice. */
    for (i = 0; i < n_alive; ++i) {
        int p  = alive[i];
        int r1 = sim_idle_fold(hist[p].memory, hist[p].n_memory, s, s_class, NULL,
                               s_n, NULL);
        int r2 = sim_idle_fold(hist[p].memory, hist[p].n_memory, s, s_class, NULL,
                               s_n, NULL);

        chose[p] = (r1 >= 0) ? (int32_t)s[r1] : -1;
        obs->c5_evaluated++;
        if (r1 == r2) { obs->c5_deterministic++; }
    }

    /* (b) Every pair, and the differing-history subset is the one that counts. */
    for (i = 0; i < n_alive; ++i) {
        for (j = i + 1; j < n_alive; ++j) {
            int p = alive[i];
            int q = alive[j];

            obs->c5_pairs_total++;
            if (same_history(&hist[p], &hist[q]) != 0) { continue; }
            obs->c5_pairs_diff_history++;
            if (chose[p] != chose[q]) { obs->c5_pairs_diff_tile++; }
        }
    }
}

/* Everything the observer copies out of the finished run. Split from
 * scenario_run for the complexity limit, and it reads better here anyway: the
 * tick loop is one concern and what a caller is told about it is another. */
static void fill_obs(const sim_t *sim, const sim_profile_t *prof,
                     scenario_obs_t *obs);

static void fill_obs(const sim_t *sim, const sim_profile_t *prof,
                     scenario_obs_t *obs)
{
    int a;

    obs->prof               = *prof;
    obs->s_places_min       = sim->s_places_min;
    obs->s_places_max       = sim->s_places_max;
    obs->s_frontier_min     = sim->s_frontier_min;
    obs->s_frontier_max     = sim->s_frontier_max;
    obs->s_frontier_sum     = sim->s_frontier_sum;
    obs->s_captures         = sim->s_captures;
    obs->idle_folds         = sim->idle_folds;
    obs->idle_folds_empty   = sim->idle_folds_empty;
    obs->idle_ties          = sim->idle_ties;
    obs->idle_dest_n        = sim->idle_dest_n;
    obs->idle_dest_distinct = (uint32_t)sim->idle_dest_distinct;
    obs->c6_checks          = sim->c6_checks;
    obs->c6_writes          = sim->c6_writes;
    for (a = 0; a < sim->idle_dest_distinct; ++a) {
        obs->idle_dest[a] = sim->idle_dest[a];
    }
    roster_occupancy(sim, obs);
}

/* THE STANDING SCENARIO'S OPENING DESIGNATION, IN ONE BODY. The first 80
 * veins in index order, marked and jobbed -- what pulls pawns onto the low
 * flats. It exists as a public function because the device's --standing
 * viewing mode boots the same colony the scenario runs, and a second copy
 * of "which 80 tiles" is where the two would drift apart. The
 * stockpile and the every-2000-ticks waves are NOT here: the stockpile has
 * its own function below, and the waves belong to scenario_run's loop --
 * a viewing that outlives the first waves is watching a close cousin of
 * the measured run, and the mode's own print says so. */
int scenario_standing_designate(world_t *world, sim_t *sim)
{
    int idx;
    int jobs = 0;

    for (idx = 0; (idx < WORLD_CELLS) && (jobs < 80); ++idx) {
        if (world->kind[idx] == (uint8_t)K_VEIN) {
            world->desig[idx] = DESIG_MINE;
            sim_add_job(sim, (int32_t)idx);
            jobs++;
        }
    }
    return jobs;
}

/* THE STOCKPILE IS A FIXTURE, AND ITS PREMISE IS IN ITS SIGNATURE.
 *
 * The leader places a stockpile; there is no stockpile that appears on run
 * start, and the player's designation tool is the only path a run has to
 * `DESIG_STOCK`. So nothing here has a counterpart in the game -- this
 * reproduces A STATE A PLAYER CREATES, in the same class as loading a save at
 * a given tick -- and every scenario built on it is asking *"GIVEN a
 * stockpile, does the chain work"*. That premise is carried where it cannot be
 * lost: the caller hands over the pawns' positions, the count of pawns that
 * can reach a stockpile tile is returned, and the integration test names the
 * premise in the row and prints the count beside it.
 *
 * **THE TEST A FIXTURE LIKE THIS MUST PASS IS FAITHFULNESS TO WHAT THE PLAYER
 * WOULD DO, AND NO PLAYER DESIGNATES A STOCKPILE THEIR COLONY CANNOT WALK TO.**
 * Placement is: floor tiles reachable from EVERY position handed in, highest
 * band first (the ore is in the ground the tide uncovers, and stores on
 * low ground flood), index order within a band, up to STOCK_TILES of them.
 * No fallback to unreachable ground: a fixture that quietly supplies a store
 * the colony cannot use is the thing this replaced.
 *
 * `[WHAT THIS REPLACED, AND WHY EACH VERSION WAS WRONG.]`
 *
 * 1. "The highest floor, twelve tiles." Knew nothing about the colony. After
 *    the camp moved onto a platform, the highest floor was the levee crests,
 *    which the platform does not connect to: at one seed, twelve placed,
 *    twelve walkable, ZERO reachable by any pawn. Four test rows went red on
 *    one cause, and every earlier green had carried an unrecorded condition
 *    -- that the harness's store happened to be reachable.
 * 2. "Reachable from the first `K_PAWN` tile in index order." A proxy for the
 *    colony exactly as the highest floor had been a proxy for near it, and its
 *    counter reported which PASS ran rather than whether the property held.
 * 3. "Reachable from every `K_PAWN` tile." MEASURED INERT in every caller:
 *    `sim_init` converts each `K_PAWN` to `K_FLOOR` and all
 *    seven call sites placed the stockpile AFTER `sim_init`, so the scan found
 *    zero camps and fell through to version 1 on every seed. A marker the sim
 *    has already consumed is not a position; the positions live in the roster,
 *    so the roster is what is passed in. */
#define STOCK_TILES 12

static int reachable_from_all(const int32_t *from, int n, int idx)
{
    int i;

    for (i = 0; i < n; ++i) {
        if (!conn_reachable((int)from[i], idx)) { return 0; }
    }
    return 1;
}

static int designate_stockpile(world_t *world, const int32_t *from, int n)
{
    int placed = 0;
    int b;

    if (n <= 0) { return 0; }
    for (b = ((int)world_band_count(world) - 1);
         (b >= 0) && (placed < STOCK_TILES); --b) {
        int idx;

        for (idx = 0; (idx < WORLD_CELLS) && (placed < STOCK_TILES); ++idx) {
            if (world->kind[idx] != (uint8_t)K_FLOOR)       { continue; }
            if ((int)world_band(world, idx) != b)           { continue; }
            if (reachable_from_all(from, n, idx) == 0)      { continue; }
            world->desig[idx] = DESIG_STOCK;
            placed++;
        }
    }
    return placed;
}

/* THE NUMBER THAT CANNOT LIE: how many of the positions handed in can reach
 * at least one stockpile tile. Asked of the world AFTER placement, not read
 * back from the placement's own bookkeeping, so a placement that put tiles
 * somewhere else entirely would still be counted honestly. */
static int stock_reach_count(const world_t *world, const int32_t *from, int n)
{
    int i;
    int reach = 0;

    for (i = 0; i < n; ++i) {
        int idx;

        for (idx = 0; idx < WORLD_CELLS; ++idx) {
            if ((world->desig[idx] == DESIG_STOCK) &&
                conn_reachable((int)from[i], idx)) {
                reach++;
                break;
            }
        }
    }
    return reach;
}

/* The living roster's tiles, in pawn order. Returns the count. */
static int roster_tiles(const sim_t *sim, int32_t *out)
{
    int p;
    int n = 0;

    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim->pawn[p].alive != 0u) { out[n++] = sim->pawn[p].tile; }
    }
    return n;
}

int scenario_standing_stockpile(world_t *world, const sim_t *sim, int *tiles)
{
    int32_t from[SIM_MAX_PAWNS];
    int     n = roster_tiles(sim, from);
    int     placed = designate_stockpile(world, from, n);

    if (tiles != NULL) { *tiles = placed; }
    return stock_reach_count(world, from, n);
}

/* THE STOCKPILE, OR NOT. Whether the scenario has stores is a property of the
 * variant, not a branch in the middle of the run -- and what the fixture
 * supplied is recorded on the observation so the test can show it. */
static void setup_stockpile(world_t *world, const sim_t *sim,
                            scenario_obs_t *obs)
{
    int tiles = 0;
    int reach;

    if (g_untouched != 0) { return; }
    reach = scenario_standing_stockpile(world, sim, &tiles);
    if (obs != NULL) {
        obs->stock_tiles       = (uint16_t)tiles;
        obs->stock_reach_pawns = (uint16_t)reach;
    }
}

/* CRITERION 5's constructed pocket. A module flag rather than a parameter on
 * every entry point, because only one caller wants it and threading it through
 * scenario_hash and scenario_events would put a sealed-pocket concept into the
 * determinism path where it has no business. */
/* SEAL A LOW POCKET WITH ROCK.
 *
 * Written outright rather than searched for. Natural
 * enclosure ran 0 to 132 across five seeds -- a case that turns up by luck
 * cannot carry a check. Constructing it makes the case exist at every
 * seed.
 *
 * Placed at the first ring-sized block containing no sea and no pawn, scanned
 * in index order so it is a function of the world rather than of when it ran.
 * The interior is forced to floor at POCKET_BAND and the surrounding ring to
 * K_WALL, which is what `tide.c` and `terrain.c` both treat as stopping
 * water. */
/* Is this block clear to build in? No sea, because the pocket must not touch
 * open water, and no pawn, because sealing one inside a walled room is a
 * different scenario from the one being tested. */
static int site_is_clear(const world_t *world, int orow, int ocol)
{
    int r;

    for (r = 0; r < POCKET_RING; ++r) {
        int c;

        for (c = 0; c < POCKET_RING; ++c) {
            uint8_t k = world->kind[world_idx(ocol + c, orow + r)];

            if ((k == (uint8_t)K_SEA) || (k == (uint8_t)K_PAWN)) { return 0; }
        }
    }
    return 1;
}

/* First clear block in INDEX ORDER, so the site is a function of the world
 * rather than of when the search ran. */
static int find_pocket_site(const world_t *world, int *orow, int *ocol)
{
    int row;

    for (row = 1; (row + POCKET_RING) < (WORLD_H - 1); ++row) {
        int col;

        for (col = 1; (col + POCKET_RING) < (WORLD_W - 1); ++col) {
            if (site_is_clear(world, row, col) != 0) {
                *orow = row;
                *ocol = col;
                return 1;
            }
        }
    }
    return 0;
}

/* CRITERION 5 (a) -- BEFORE ANY TIDE RUNS. Asked at the highest waterline the
 * tide ever reaches, because "unreachable from open water" has to mean
 * unreachable at the worst moment rather than at a convenient one.
 *
 * A NON-ZERO HERE INVALIDATES (b). If the wall leaks, a dry pocket proves
 * nothing about reachability -- a pocket the water cannot enter and a pocket
 * the water did not get round to look identical from the outside. */
static void pocket_reach_check(const world_t *world, scenario_obs_t *obs)
{
    static uint8_t reach[WORLD_CELLS];
    int            i;

    if (obs == NULL) { return; }
    tide_water_reaches(world, world->site.tide_bands, reach);
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((g_pocket[i] != 0u) && (reach[i] != 0u)) { obs->pocket_reach_pre++; }
    }
}


/* ===================== THE DISCRIMINATION ARENA ==========
 *
 * A SCULPTED MAP, AND THE TECHNIQUE HAS FAILED THIS PROJECT BEFORE. It is
 * `wall_a_pocket`'s mechanism, and `wall_a_pocket`'s own comment records what
 * it produced: the sealed-pocket check PASSED WITH THE ROCK RULE DELETED, because
 * the pocket turned out to be sealed by ELEVATION rather than by the rule
 * under test. A sculpted arena satisfies its check by whatever mechanism
 * the sculpting happens to create, AND THAT CANNOT BE SEEN FROM INSIDE.
 *
 * So every property this arena is supposed to have is ASSERTED AT SETUP and
 * the build refuses to run if the sculpting did not deliver it. The assertions
 * are not tidiness; each one is the antidote to a specific way this test was
 * found capable of passing while testing nothing.
 *
 * THE GEOMETRY. A low corridor at band ARENA_LOW -- floods, and below the
 * ceiling -- with two safe plateaus at band ARENA_SAFE, one at each end and
 * nothing safe between them. Pawns stand in the corridor, some nearer the WEST
 * plateau and some nearer the EAST. THE REFUGE GOES ON THE EAST ONE ONLY.
 *
 * WHY THE REFUGE IS NOT ON THE NEAR PLATEAU, and this is blindness 5: if the
 * refuge sat where nearest-logic already sends them, "go to the refuge" and
 * "go to your nearest safe ground" would produce the SAME destination, every
 * pawn would converge under both rules, the negative control would still fire,
 * and NOTHING would have distinguished the chosen rule from a coincidence. The
 * discriminating observation is not "they converged" -- it is THE WEST PAWNS
 * WALKING PAST THE WEST PLATEAU to reach a marked tile in the east. That is
 * the only thing the refuge rule can produce and nearest-logic cannot. */


/* WHAT THE ARENA PROVED ABOUT ITSELF, reported rather than assumed. A caller
 * that gets ok == 0 has a FAILED RUN, not a result -- and these fields say
 * which assertion refused it, so the failure names itself instead of needing
 * a debugger. */
typedef struct {
    int ok;
    int safe_between;        /* must be 0 -- the plateaus are separated */
    int pawns_below_ceiling; /* must be ARENA_PAWNS -- nobody starts safe */
    int distinct_nearest;    /* must be >= 2 -- the control can scatter */
    int nearest_west;        /* must be > 0 -- someone must walk PAST safety */
    int nearest_east;
} arena_facts_t;

/* THE CORRIDOR'S BAND, CHOSEN FROM A MEASURED PROPERTY OF THE PHASE.
 *
 * IT WAS `2u` AND THE INVALIDATION CASE STOPPED BEING POSED. `ARENA_STRESS_PHASE`
 * puts the waterline at 3; `advance_along_path` refuses a step into water at
 * `SIM_WATER_BLOCK_DEPTH` (2) or more; depth is `waterline - band`. At band 2
 * that is 1, and the refusal cannot fire. Under sixteen bands the same corridor
 * saw depth 6, so this is the writer hazard through a third quantity -- not a
 * band written in the old scale, but a PHASE chosen to produce one.
 *
 * `waterline 3 - SIM_WATER_BLOCK_DEPTH 2 = 1.`
 *
 * `[WHY THIS IS NOT TUNING, AND THE DIFFERENCE IS THE GUARD RATHER THAN THE
 *   NUMBER.]` A value picked to make an assertion pass is tuning. A value picked
 * from a MEASURED property, with a check that fails loudly when the property
 * stops holding, is the shape seed 3 and the tussock's 0.42 already have.
 * `scenario_bell_t.corridor_depth_max` is that check: it counts the deepest
 * water the corridor ever held and `test_bell` refuses the run if it is under
 * `SIM_WATER_BLOCK_DEPTH`. THE CONSTANT CANNOT SILENTLY STOP PRODUCING THE
 * CASE.
 *
 * AND IT IS DERIVED OFFLINE ON PURPOSE. Reading the waterline at runtime was
 * tried and regressed: `world->tide.phase = ...` does not tick the tide, so the
 * waterline is still 0 there and the corridor went to the bottom. Ticking first
 * would flood the map before the run starts -- the confound
 * `ARENA_STRESS_PHASE`'s own comment says this scenario exists to avoid. */
#define ARENA_LOW        1u    /* corridor: floods, and below the ceiling */
/* THE PLATEAUX, TWO BANDS ABOVE THE SHIPPED SITE'S SPRING HIGH.
 *
 * STILL A LITERAL, AND THAT IS CORRECT HERE: this scenario SCULPTS a world
 * rather than generating one -- it writes bands by hand to build a corridor
 * between two plateaux -- so the number is part of the fixture, not a reading
 * of a site. What it must never become is a literal that has quietly stopped
 * being safe, so `arena_build` ASSERTS it against the live spring high instead
 * of a comment claiming the two agree. */
#define ARENA_SAFE       10u
#define ARENA_ROW        40    /* the corridor's row */
#define ARENA_HALF       3     /* plateau half-width */
#define ARENA_W_COL      20    /* west plateau centre */
#define ARENA_E_COL      76    /* east plateau centre */
#define ARENA_PAWNS      7
/* Phase at which the stress run starts: mid-flood, so the waterline climbs
 * through the corridor while the walk is under way. Not tuned against a pass --
 * it is "the tide is rising and has not yet arrived", and the assertions check
 * that both mechanisms fired, not that a particular number came out. */
#define ARENA_STRESS_PHASE 1300u

/* Where the pawns stand. Four west of centre and three east, so the no-refuge
 * control produces TWO destinations rather than one -- blindness 2, which a
 * single cluster would have hidden by converging for the wrong reason. */
static const int ARENA_PAWN_COL[ARENA_PAWNS] = { 26, 29, 32, 35, 66, 69, 72 };

static void arena_clear_strip(world_t *world)
{
    int col;
    int row;

    for (row = ARENA_ROW - 2; row <= (ARENA_ROW + 2); ++row) {
        for (col = 0; col < (int)WORLD_W; ++col) {
            int idx = world_idx(col, row);

            world->kind[idx]  = (uint8_t)K_FLOOR;
            world_set_band(world, idx, ARENA_LOW);
            world->desig[idx] = DESIG_NONE;
            world->ore[idx]   = 0u;
            world->wet[idx]   = 0u;
        }
    }
}

/* THE STRIP IS CONNECTED TO OPEN WATER, EXPLICITLY.
 *
 * A TILE IS SUBMERGED IF ITS BAND IS BELOW THE WATERLINE *AND* IT IS
 * REACHABLE FROM OPEN WATER. The arena satisfied the first condition and
 * INHERITED the second from the band count.
 *
 * MEASURED at the failing tick, default site, seed 1234:
 *
 *     t=200  band=2  waterline=3  wet=0   wet tiles in the world = 72
 *
 * BAND BELOW THE LINE AND `wet` ZERO IS A REACHABILITY FAILURE, not a band one.
 * The sea sits at rows 46-89, columns 0-2; the strip is rows 38-42. THEY NEVER
 * TOUCHED. Under sixteen bands the ground between them was below the waterline
 * and conducted the flood; under a per-site count that ground is band 40 and up,
 * and the front stops at the shore.
 *
 * SO THE SCENARIO'S WATER SUPPLY IS NOW PART OF THE SCENARIO. It was an
 * accident of the band count, exactly as the confinement was, and both are the
 * same defect: geometry that only worked because a global constant made the
 * rest of the map incidentally cooperative. */
static void arena_connect_sea(world_t *world);

static void arena_connect_sea(world_t *world)
{
    int best = -1;
    int bestd = 1 << 30;
    int i;
    int r;
    int c;

    for (i = 0; i < WORLD_CELLS; ++i) {
        int dr;
        int dc;
        int d;

        if (world->kind[i] != (uint8_t)K_SEA) { continue; }
        dr = (i / WORLD_W) - ARENA_ROW;
        dc = (i % WORLD_W) - 0;
        if (dr < 0) { dr = -dr; }
        if (dc < 0) { dc = -dc; }
        d = dr + dc;
        if (d < bestd) { bestd = d; best = i; }
    }
    if (best < 0) { return; }

    /* An L: along the strip's own row to the sea's column, then down or up its
     * column to the sea. Straight lines rather than a path search -- the tiles
     * are being AUTHORED, and a search would make the scenario depend on the
     * connectivity it is trying to establish. */
    r = best / WORLD_W;
    c = best % WORLD_W;
    {
        int step = (c > 0) ? 1 : -1;
        int col;

        for (col = 0; col != c; col += step) {
            int idx = world_idx(col, ARENA_ROW);

            world->kind[idx] = (uint8_t)K_FLOOR;
            world_set_band(world, idx, ARENA_LOW);
            world->wet[idx]  = 0u;
        }
    }
    {
        int step = (r > ARENA_ROW) ? 1 : -1;
        int row;

        for (row = ARENA_ROW; row != r; row += step) {
            int idx = world_idx(c, row);

            world->kind[idx] = (uint8_t)K_FLOOR;
            world_set_band(world, idx, ARENA_LOW);
            world->wet[idx]  = 0u;
        }
    }
}

static void arena_plateau(world_t *world, int centre)
{
    int col;
    int row;

    for (row = ARENA_ROW - 1; row <= (ARENA_ROW + 1); ++row) {
        for (col = centre - ARENA_HALF; col <= (centre + ARENA_HALF); ++col) {
            world_set_band(world, world_idx(col, row), ARENA_SAFE);
        }
    }
}

/* Nearest safe tile by WALKING, breadth-first -- the same measure the bell
 * uses, deliberately: a straight-line check could disagree with the thing
 * under test and the disagreement would look like a targeting failure. */
static int arena_nearest_safe(const world_t *world, int from)
{
    static uint8_t seen[WORLD_CELLS];
    static int32_t q[WORLD_CELLS];
    int head = 0;
    int tail = 0;

    (void)memset(seen, 0, sizeof seen);
    q[tail] = (int32_t)from;
    tail++;
    seen[from] = 1u;
    while (head < tail) {
        int idx = (int)q[head];
        int row = idx / WORLD_W;
        int col = idx % WORLD_W;
        int d;
        int nbr[4];

        head++;
        if (world_is_walkable(world, idx) &&
            (world_band(world, idx) >= (uint16_t)world->site.tide_bands)) {
            return idx;
        }
        nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
        nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
        nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
        nbr[3] = (col > 0)             ? (idx - 1)       : -1;
        for (d = 0; d < 4; ++d) {
            if (nbr[d] < 0)                        { continue; }
            if (seen[nbr[d]] != 0u)                { continue; }
            if (!world_is_walkable(world, nbr[d])) { continue; }
            seen[nbr[d]] = 1u;
            q[tail] = (int32_t)nbr[d];
            tail++;
        }
    }
    return -1;
}


/* BUILD THE ARENA AND REFUSE TO RUN IF IT IS NOT WHAT IT CLAIMS.
 *
 * Returns 0 on any failed assertion, and every caller treats that as a FAILED
 * RUN rather than a result. `want_refuge` selects the halves of the arena run: non-zero
 * marks the EAST plateau as a refuge; zero marks nothing, which is the
 * negative control.
 *
 * THE CAMP'S MARK IS ACTIVELY CLEARED IN BOTH HALVES (blindness 3). Under
 * the current rules the world begins with the camp already carrying a refuge designation,
 * so "do not set one" is NO LONGER the same as "there is not one" -- and a
 * control that merely declines to designate would leave the camp's mark
 * standing, never exercise the no-refuge path, and pass while proving nothing
 * about the half it exists to test. */
static void arena_place(world_t *world, int want_refuge)
{
    int i;

    arena_clear_strip(world);
    arena_connect_sea(world);
    arena_plateau(world, ARENA_W_COL);
    arena_plateau(world, ARENA_E_COL);

    /* BLINDNESS 3: clear EVERY refuge mark on the map, wherever the camp
     * put it, BEFORE deciding what this half carries. The world
     * begins with the camp already designated, so "do not set one" is no
     * longer the same as "there is not one" -- a control that merely declined
     * to designate would leave the camp's mark standing, never exercise the
     * no-refuge path, and pass while proving nothing about the half it exists
     * to test. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (world->desig[i] == DESIG_REFUGE) { world->desig[i] = DESIG_NONE; }
        if (world->kind[i] == (uint8_t)K_PAWN) {
            world->kind[i] = (uint8_t)K_FLOOR;
        }
    }
    for (i = 0; i < ARENA_PAWNS; ++i) {
        world->kind[world_idx(ARENA_PAWN_COL[i], ARENA_ROW)] = (uint8_t)K_PAWN;
    }
    if (want_refuge == 0) { return; }
    {
        int col;
        int row;

        for (row = ARENA_ROW - 1; row <= (ARENA_ROW + 1); ++row) {
            for (col = ARENA_E_COL - ARENA_HALF;
                 col <= (ARENA_E_COL + ARENA_HALF); ++col) {
                world->desig[world_idx(col, row)] = DESIG_REFUGE;
            }
        }
    }
}

/* BLINDNESS 1: the plateaus must be SEPARATED. A safe tile anywhere in the
 * corridor makes them one region wearing two names, and "walked past nearer
 * safety" becomes meaningless. */
static int arena_safe_between(const world_t *world)
{
    int n = 0;
    int col;

    for (col = ARENA_W_COL + ARENA_HALF + 1; col < (ARENA_E_COL - ARENA_HALF);
         ++col) {
        int row;

        for (row = ARENA_ROW - 2; row <= (ARENA_ROW + 2); ++row) {
            if (world_band(world, world_idx(col, row)) >= (uint16_t)world->site.tide_bands) {
                n++;
            }
        }
    }
    return n;
}

static int arena_count_distinct(const int *nearest, int n)
{
    int a;
    int distinct = 0;

    for (a = 0; a < n; ++a) {
        int b;
        int seen_before = 0;

        for (b = 0; b < a; ++b) {
            if (nearest[b] == nearest[a]) { seen_before = 1; }
        }
        if (seen_before == 0) { distinct++; }
    }
    return distinct;
}

/* EVERY PROPERTY THIS ARENA CLAIMS, CHECKED -- and the run refuses if any is
 * missing. Split from the sculpting because clang-tidy rejected them as one
 * function, the fourth time tonight that gate has caught real burial: the
 * assertions ARE the content here, and they were nested inside the builder. */
static int arena_assert(const world_t *world, arena_facts_t *f)
{
    int nearest[ARENA_PAWNS];
    int i;

    f->safe_between = arena_safe_between(world);
    if (f->safe_between != 0) { return 0; }

    for (i = 0; i < ARENA_PAWNS; ++i) {
        int tile = world_idx(ARENA_PAWN_COL[i], ARENA_ROW);

        /* BLINDNESS 6: a pawn sculpted onto safe ground has its OWN TILE as
         * its nearest safe ground, so the control is trivially satisfied for
         * it and the scatter half degrades ONE PAWN AT A TIME, invisibly. */
        if (world_band(world, tile) >= (uint16_t)world->site.tide_bands) { return 0; }
        f->pawns_below_ceiling++;
        nearest[i] = arena_nearest_safe(world, tile);
        if (nearest[i] < 0) { return 0; }
        if ((nearest[i] % WORLD_W) < ((ARENA_W_COL + ARENA_E_COL) / 2)) {
            f->nearest_west++;
        } else {
            f->nearest_east++;
        }
    }

    /* BLINDNESS 2: distinctness COMPUTED, not eyeballed. Two separated
     * plateaus prove nothing unless pawns actually resolve to different ones;
     * a single cluster converges under BOTH rules and the control fires for
     * the wrong reason. */
    f->distinct_nearest = arena_count_distinct(nearest, ARENA_PAWNS);
    if (f->distinct_nearest < 2) { return 0; }

    /* BLINDNESS 5: someone's nearest safe ground must be the WEST plateau, so
     * marking the EAST one forces them to walk PAST closer safety. Without
     * this the refuge sits where nearest-logic already sends them and the two
     * rules are indistinguishable. */
    if (f->nearest_west == 0) { return 0; }

    f->ok = 1;
    return 1;
}

static int arena_build(world_t *world, int want_refuge, arena_facts_t *f)
{
    (void)memset(f, 0, sizeof *f);
    /* THE PLATEAUX MUST GENUINELY BE SAFE AT THIS SITE. `ARENA_SAFE` is a
     * sculpted literal and the comment at it used to be the only thing saying
     * it cleared the tide; the spring high is the site's now, so the claim is
     * checked. A run that cannot build its own premise reports a failed run
     * rather than a misleading result -- which is what this whole scenario is
     * for. */
    if ((unsigned)ARENA_SAFE <= (unsigned)world->site.tide_bands) { return 0; }
    arena_place(world, want_refuge);
    return arena_assert(world, f);
}

static void wall_a_pocket(world_t *world, scenario_obs_t *obs)
{
    int row;
    int col;
    int orow;
    int ocol;

    (void)memset(g_pocket, 0, sizeof g_pocket);
    if (find_pocket_site(world, &orow, &ocol) == 0) { return; }

    for (row = 0; row < POCKET_RING; ++row) {
        for (col = 0; col < POCKET_RING; ++col) {
            int idx = world_idx(ocol + col, orow + row);
            int edge = ((row == 0) || (col == 0) ||
                        (row == (POCKET_RING - 1)) ||
                        (col == (POCKET_RING - 1)));

            if (edge != 0) {
                /* THE WALL SITS AT THE POCKET'S OWN LOW BAND, and the first
                 * version put it at world_band_count(world)-1.
                 *
                 * That version PASSED WITH THE ROCK RULE DELETED, which is
                 * the whole check answering the same way whether or not
                 * the thing it tests is true. A ring at band 15 stops water
                 * by ELEVATION -- the flood needs `band < waterline` and the
                 * waterline never reaches 15 -- so the pocket was sealed by
                 * height and the rock rule was never exercised.
                 *
                 * At the pocket's own band the only thing keeping the water
                 * out is that the ring is ROCK. Delete the rock test and the
                 * pocket floods, which is what makes a pass mean something.
                 * Found by deleting it. */
                world->kind[idx] = (uint8_t)K_WALL;
                world_set_band(world, idx, POCKET_WALL_BAND);
            } else {
                world->kind[idx] = (uint8_t)K_FLOOR;
                world_set_band(world, idx, POCKET_BAND);
                world->desig[idx] = DESIG_NONE;
                world->ore[idx] = 0u;
                g_pocket[idx] = 1u;
                if (obs != NULL) { obs->pocket_tiles++; }
            }
        }
    }
}

static int scenario_run(uint32_t seed, int ticks, scenario_obs_t *obs)
{
    world_t       *world = &g_world;
    sim_t         *sim = &g_sim;
    sim_profile_t  prof;
    int            idx;
    int            jobs = 0;
    int            t;
    obs_state_t    st;

    (void)memset(&prof, 0, sizeof prof);
    (void)memset(&st, 0, sizeof st);
    if (!world_init(world, seed)) { return 0; }
    if (!conn_init() || !path_init() || !chron_init()) { return 0; }
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);

    worldgen_build(world);
    conn_rebuild(world);

    /* THE VEIN-REACH DENOMINATOR, COUNTED BEFORE THE RUN, NOT AFTER IT.
     *
     * Measured at run end this returns the UNDUG veins -- mining has removed
     * the rest -- and the first version of it did exactly that, reporting 8
     * where 8 is 117 minus the 109 dug. A number taken at the wrong moment
     * wearing the right name, which is why the count sits here against the
     * world as worldgen left it. A measurement carries its conditions. */
    if (g_wall_pocket != 0) {
        wall_a_pocket(world, obs);
        conn_rebuild(world);
        pocket_reach_check(world, obs);
    }
    count_low_veins(obs, world);
    {
        int i;

        for (i = 0; i < WORLD_CELLS; ++i) {
            g_was_vein[i] = (world->kind[i] == (uint8_t)K_VEIN) ? 1u : 0u;
        }
        (void)memset(g_ever_dry, 0, sizeof g_ever_dry);
        (void)memset(g_sub_tick, 0, sizeof g_sub_tick);
        (void)memset(g_sub_sweep, 0, sizeof g_sub_sweep);
        (void)memset(g_exposed_unseen, 0, sizeof g_exposed_unseen);
        (void)memset(g_moving, 0, sizeof g_moving);
    }
    (void)sim_init(sim, world, "/dev/null");
    sim_join_all(sim);   /* the harness measures a colony, not strangers */

    /* A STOCKPILE, so the scenario exercises hauling. Without one, no haul
     * job is ever created and check-device -- the only gate that would
     * catch a cross-platform divergence in the new code -- would run over a
     * path that never executes.
     *
     * ON THE HIGHEST GROUND IT CAN FIND, and the rule underneath is
     * that the ore is in the ground the tide uncovers, so **a stockpile on
     * low ground floods and the ore in it is lost.** This picked "the first 12
     * K_FLOOR tiles in index order" and knew nothing about elevation, which
     * was harmless on a map that had none.
     *
     * IT MATTERS MORE HERE THAN IN THE GAME. This scenario is what the
     * determinism tests and `make check-device` run, so a stockpile the tide
     * would take is the terrain both platforms would agree about while the
     * colony drowned its own stores.
     *
     * STILL FULLY REPRODUCIBLE -- highest band first, index order within a
     * band -- which is the property the old rule was chosen for and the reason
     * it is a descending scan rather than a search.
     *
     * NOT THE FINAL RULE: "highest available" is not "above the ceiling". */
    /* THE STOCKPILE IS DESIGNATED IN BOTH VARIANTS, DELIBERATELY. The
     * no-designations variant removes MINING work, not the colony's stores: a stockpile is where
     * disposition-at-rest sends a pawn, and removing it would leave S empty of
     * places and make the frontier the only member -- which would guarantee
     * the check's own result by construction rather than testing it. */
    setup_stockpile(world, sim, obs);
    if (g_no_designations == 0) {
        jobs = scenario_standing_designate(world, sim);
    }
    observe_start(obs, world);

    /* WAVES. The first version designated 80 jobs once, and the colony ran out
     * of reachable work by tick ~4000 -- so 4000 and 20000 ticks produced
     * IDENTICAL output and the two-length check compared a run against itself.
     * A scenario that saturates cannot test behaviour at scale. */
    roam_reset(sim, world);
    /* THE ORDER IS ISSUED ONCE, BEFORE THE FIRST TICK, so the ordered
     * and unordered arms differ in exactly one call and nothing else. */
    if (g_explore_order != 0) { sim_explore_order(sim); }
    for (t = 0; t < ticks; ++t) {
        sim_tick(sim, world, &prof);
        roam_tick(sim, world);
        observe_tick(obs, sim, world, &st);
        if (((t % 2000) == 1999) && (jobs < 800) && (g_no_designations == 0)) {
            int added = 0;

            for (idx = 0; (idx < WORLD_CELLS) && (added < 40); ++idx) {
                if ((world->kind[idx] == (uint8_t)K_VEIN) &&
                    (world->desig[idx] == DESIG_NONE)) {
                    world->desig[idx] = DESIG_MINE;
                    sim_add_job(sim, (int32_t)idx);
                    added++;
                    jobs++;
                }
            }
        }
    }
    sim_finalise(sim);
    if (obs != NULL) { roam_finish(obs, sim, world); }
    if (obs != NULL) {
        fill_obs(sim, &prof, obs);
        criterion5(sim, world, obs);
        /* CRITERION 7(b) AND CRITERION 8's GROWTH.
         *
         * IT LIVES HERE, BESIDE THE START COUNT, AND IT USED TO LIVE IN
         * `scenario_observe`. That was wrong and the readout said so: the
         * no-designation variant reported `VISIBLE 187 -> 0`, which is
         * IMPOSSIBLE -- marking is monotone and bits are only ever set. The
         * end count was simply never written for any entry point except
         * `scenario_observe`, so `scenario_no_desig` and `scenario_pocket`
         * both reported a zero that looked like a measurement.
         *
         * A START COUNT IN ONE FUNCTION AND AN END COUNT IN ANOTHER is what
         * made that possible. Both are properties of a finished run and both
         * belong to the function that runs it. */
        count_visible(world, &obs->vis_end_n, &obs->vis_end_low_n);
        /* AND THE SAME DEFECT, FOUND AGAIN BY THE INTEGRATION
         * SCENARIO, in four more fields. These are properties of a FINISHED
         * RUN and were written only in `scenario_observe`, so
         * `scenario_no_desig`, `scenario_pocket` and `scenario_untouched`
         * reported ZERO for all four -- a zero that looks like a
         * measurement, which is exactly what the note above describes and
         * fixes for the visible count.
         *
         * They belong here for the reason stated above: BOTH HALVES OF A
         * RUN'S PROPERTY BELONG TO THE FUNCTION THAT RUNS IT. The integration
         * test asserted the control's tide had swept, got zero, and the zero
         * was the plumbing rather than the tide. */
        obs->tide_sweeps        = world->tide.sweeps;
        obs->tide_waterline_end = (uint32_t)world->tide.waterline;
        obs->conn_rebuilds      = conn_rebuild_count();
        obs->mine_dropped       = sim->mine_dropped;
    }
    return 1;
}

uint32_t scenario_events(uint32_t seed, int ticks, uint32_t *counts, int n_counts)
{
    chron_cursor_t cur;
    chron_event_t  ev;
    chron_filter_t filter;
    uint32_t       total = 0u;
    int            i;

    for (i = 0; i < n_counts; ++i) { counts[i] = 0u; }
    if (scenario_run(seed, ticks, NULL) == 0) { return 0u; }

    (void)memset(&filter, 0, sizeof filter);
    if (!chron_cursor_open(&cur, "/dev/null", &filter)) { return 0u; }
    while (chron_cursor_next(&cur, &ev)) {
        if ((int)ev.type < n_counts) { counts[ev.type]++; }
        total++;
    }
    chron_cursor_close(&cur);
    return total;
}

uint32_t scenario_hash(uint32_t seed, int ticks, uint32_t *parts)
{
    int i;

    /* Calls scenario_run rather than repeating it. The first version had two
     * copies of the scenario -- exactly the parallel-state hazard,
     * and in the one place where drift would silently invalidate
     * `make check-device`. */
    for (i = 0; i < WORLD_HASH_PARTS; ++i) { parts[i] = 0u; }
    if (scenario_run(seed, ticks, NULL) == 0) { return 0u; }
    world_hash_parts(&g_world, parts);
    return sim_hash(&g_sim, &g_world);
}

/* Roster state of the run scenario_hash just finished (the death-count
 * observable, and the extinction probe that explains a still world). Read
 * AFTER scenario_hash; meaningless before any run. */
void scenario_last_roster(uint32_t *deaths, int *living)
{
    int p;
    int alive = 0;

    for (p = 0; p < g_sim.pawn_n; ++p) {
        if (g_sim.pawn[p].alive != 0u) { alive++; }
    }
    *deaths = g_sim.deaths;
    *living = alive;
}

uint32_t scenario_observe(uint32_t seed, int ticks, scenario_obs_t *out)
{
    (void)memset(out, 0, sizeof *out);
    if (scenario_run(seed, ticks, out) == 0) { return 0u; }
    worldgen_spawn_report(&out->spawn_fallbacks, &out->spawn_lowest_band,
                          &out->spawn_unplaced);
    out->path_overflow = g_sim.path_overflow;
    out->contention    = g_sim.contention;
    out->blocked       = g_sim.blocked;
    out->reopened      = g_sim.reopened;
    out->pawn_n        = g_sim.pawn_n;
    out->deaths        = g_sim.deaths;   /* first_submersions accumulates in observe_tick */
    out->retreats      = g_sim.retreats;
    out->rose_at_feet  = g_sim.rose_at_feet;
    out->drown_start_walked = g_sim.drown_start_walked;
    out->drown_start_still  = g_sim.drown_start_still;
    out->first_wet_shallow  = g_sim.first_wet_shallow;
    out->first_wet_sealed   = g_sim.first_wet_sealed;
    out->drown_still_working = g_sim.drown_still_working;
    out->drown_still_moving  = g_sim.drown_still_moving;
    out->drown_still_idle    = g_sim.drown_still_idle;
    out->drown_at_idle_dst     = g_sim.drown_at_idle_dst;
    out->drown_at_frontier_dst = g_sim.drown_at_frontier_dst;
    out->drown_dst_known       = g_sim.drown_dst_known;
    out->drown_pre_working     = g_sim.drown_pre_working;
    out->drown_pre_moving      = g_sim.drown_pre_moving;
    out->drown_pre_idle        = g_sim.drown_pre_idle;
    out->tick_working          = g_sim.tick_working;
    out->tick_moving           = g_sim.tick_moving;
    out->tick_idle             = g_sim.tick_idle;
    out->drown_pre_mine        = g_sim.drown_pre_mine;
    out->drown_pre_haul        = g_sim.drown_pre_haul;
    out->tick_mine             = g_sim.tick_mine;
    out->tick_haul             = g_sim.tick_haul;
    out->drown_work_still      = g_sim.drown_work_still;
    out->drown_work_walk       = g_sim.drown_work_walk;
    out->tick_work_still       = g_sim.tick_work_still;
    out->tick_work_walk        = g_sim.tick_work_walk;
    out->tick_job_low          = g_sim.tick_job_low;
    out->tick_pawn_low         = g_sim.tick_pawn_low;
    out->tick_pawn_any         = g_sim.tick_pawn_any;
    out->linger_evictions      = g_sim.linger_evictions;
    out->linger_evict_working        = g_sim.linger_evict_working;
    out->path_calls    = path_calls();
    out->idle_picks    = g_sim.idle_picks;
    out->idle_walks_dropped = g_sim.idle_walks_dropped;
    out->stockpiled    = g_sim.stockpiled;
    out->haul_pickups  = g_sim.haul_pickups;
    out->haul_deposits = g_sim.haul_deposits;
    {
        int q;
        for (q = 0; q < SIM_MAX_PAWNS; ++q) {
            out->carried_at_end += (uint32_t)g_sim.pawn[q].carry;
        }
    }
    (void)memcpy(out->mine_stand, g_sim.mine_stand, sizeof out->mine_stand);
    (void)memcpy(out->mine_tile,  g_sim.mine_tile,  sizeof out->mine_tile);
    (void)memcpy(out->mine_pawn,  g_sim.mine_pawn,  sizeof out->mine_pawn);
    (void)memcpy(out->mine_yield, g_sim.mine_yield, sizeof out->mine_yield);
    (void)memcpy(out->mine_tick,  g_sim.mine_tick,  sizeof out->mine_tick);
    out->mine_n       = g_sim.mine_n;
    {
        int i;

        out->wet_end = 0u;
        for (i = 0; i < WORLD_CELLS; ++i) {
            if (g_world.wet[i] != 0u) { out->wet_end++; }
        }
    }
    {
        int i;

        out->oreground_never_dry = 0u;
        for (i = 0; i < WORLD_CELLS; ++i) {
            if ((g_was_vein[i] != 0u) && (g_ever_dry[i] == 0u)) {
                out->oreground_never_dry++;
            }
        }
    }
    score_c2(out);
    score_c3(out);
    {
        uint32_t d;

        for (d = 0u; d < g_sim.mine_n; ++d) {
            uint32_t t = g_sim.mine_tick[d];
            uint32_t tile = g_sim.mine_tile[d];

            if ((t < (uint32_t)OBS_MAX_TICKS) && (g_moving[t] != 0u)) {
                out->c6_digs_while_moving++;
            }
            if ((tile < (uint32_t)WORLD_CELLS) && (g_sub_tick[tile] != 0u) &&
                (g_sub_tick[tile] < t)) {
                out->c6_digs_on_submerged++;
            }
        }
    }
    /* tide_sweeps, tide_waterline_end, conn_rebuilds and mine_dropped USED
     * TO BE WRITTEN HERE and are now written in `scenario_run` beside the
     * visible count -- see the note there. Two writers of one field is the
     * parallel-copy shape; this function no longer has an opinion
     * about them. conn_rebuilds_init is written before the tick loop and is
     * not re-read. */
    return sim_hash(&g_sim, &g_world);
}

/* CRITERION 2's SECOND CLAUSE, per tile: did the water reach this tile from
 * somewhere it already was? A tile with no 4-neighbour that is sea or that
 * submerged EARLIER went under without the front arriving -- which is what a
 * global recompute looks like. */
static int has_earlier_wet_neighbour(int i)
{
    int row = i / WORLD_W;
    int col = i % WORLD_W;
    int nbr[4];
    int d;

    nbr[0] = (row > 0)             ? (i - WORLD_W) : -1;
    nbr[1] = (col < (WORLD_W - 1)) ? (i + 1)       : -1;
    nbr[2] = (row < (WORLD_H - 1)) ? (i + WORLD_W) : -1;
    nbr[3] = (col > 0)             ? (i - 1)       : -1;
    for (d = 0; d < 4; ++d) {
        int n = nbr[d];

        if (n < 0)                                     { continue; }
        if (g_world.kind[n] == (uint8_t)K_SEA)         { return 1; }
        if ((g_sub_tick[n] != 0u) &&
            (g_sub_tick[n] < g_sub_tick[i]))           { return 1; }
    }
    return 0;
}

/* CRITERION 2 -- the front is ordered IN TIME.
 *
 * The distinguishing property is temporal and nothing else: a global recompute
 * produces the same SET of submerged tiles, because flood fill from open water
 * is adjacent-only either way. So the quantity is ticks between the first and
 * last tile going under WITHIN ONE BAND STEP, and the second clause is that no
 * tile submerged before a 4-neighbour was already wet or was K_SEA. */
static void score_c2(scenario_obs_t *obs)
{
    static uint32_t lo[64];
    static uint32_t hi[64];
    int i;
    int sw;

    for (sw = 0; sw < 64; ++sw) { lo[sw] = 0u; hi[sw] = 0u; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        uint32_t t = g_sub_tick[i];
        uint32_t k = g_sub_sweep[i];

        if (t == 0u)  { continue; }
        obs->c2_tiles++;
        if (k >= 64u) { continue; }
        if ((lo[k] == 0u) || (t < lo[k])) { lo[k] = t; }
        if (t > hi[k])                    { hi[k] = t; }
    }
    for (sw = 0; sw < 64; ++sw) {
        if (lo[sw] == 0u) { continue; }
        if ((hi[sw] - lo[sw]) > obs->c2_spread_ticks) {
            obs->c2_spread_ticks = hi[sw] - lo[sw];
        }
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (g_sub_tick[i] == 0u)          { continue; }
        if (has_earlier_wet_neighbour(i) == 0) { obs->c2_order_violations++; }
    }
}

/* CRITERION 3 -- flood order is not elevation order.
 *
 * COUNTED IN TILES. A tile is INVERTED if
 * it submerged and some tile at a HIGHER band submerged STRICTLY EARLIER.
 *
 * IT REPLACES A BAND-PAIR COUNT AND THE TWO ARE NOT COMPARABLE. Band pairs
 * capped at 120, and one late outlier inverted its band against every band
 * above it. Tile PAIRS were rejected
 * too: inverting pairs between bands a and b are bounded by |a| x |b|, so the
 * count scales with band POPULATIONS rather than with structure. `[DERIVED]`
 * -- that bound is arithmetic about what a pair is and needs no map. Whether
 * populations DOMINATE here is unmeasured: nobody has counted them at any
 * seed. The
 * retired band-pair figures were 7/7/11, with their unit attached.
 *
 * THE TWO UNITS AGREE EXACTLY AT ZERO, which is why nothing already measured
 * is invalidated: some band pair inverts if and only if some tile does. The
 * check's reachable failure and its bearing both sit at zero and survive
 * the change intact. What changes is the resolution ABOVE zero.
 *
 * `c3_never_submerged` travels beside it, unchanged. A tile that never floods
 * has no submersion tick and cannot be inverted -- so the strongest evidence
 * for the learnable flood order, low ground the water never reaches,
 * contributes ZERO to the count that tests it. Reported together or the count reads as larger than it is.
 *
 * O(WORLD_CELLS + 16) AND NO SORT. */
/* WITHHELD: never submerged, and something STRICTLY HIGHER did. The mirror of
 * an inversion.
 *
 * THE CEILING DROPS OUT rather than being filtered against. A tile with
 * nothing above it that floods has `bar == UINT32_MAX` and is excluded with no
 * constant named, so nobody can tune the filter. Its own function for the
 * complexity limit, the same reason `split_set_size` is. */
static void score_withheld(scenario_obs_t *obs, int i, uint32_t bar)
{
    if (bar == UINT32_MAX)                      { return; }
    if (g_world.kind[i] == (uint8_t)K_SEA)      { return; }
    obs->c3_withheld++;
    /* ORE GROUND IS `g_was_vein`, NOT A BAND TEST, and the first version got
     * this wrong in a way its own reconciliation caught.
     *
     * It filtered on `band <= TW_VEIN_BAND`, which is LOW GROUND -- where
     * worldgen is ALLOWED to put ore -- rather than where ore actually IS.
     * The ore-ground figures count tiles worldgen placed as K_VEIN,
     * captured before the tick loop because `finish_mine` removes them.
     *
     * AND THE BAND TEST WAS VACUOUS BY CONSTRUCTION, which is the worse half.
     * A withheld tile needs some STRICTLY HIGHER band to have flooded; nothing
     * above the spring high minus one floods; so every withheld tile is already
     * at `band <= 5`. The subset was identically equal to the total at all
     * three seeds -- 139/139, 164/164, 124/124 -- and would have been at any
     * seed and any ceiling. A filter that cannot exclude anything is vacuous,
     * and it was caught only because the reconciliation had a number to fail
     * against. */
    if (g_was_vein[i] != 0u) { obs->c3_withheld_ore++; }
}

/* `[THESE ARRAYS WERE SIXTEEN LONG AND ASan FOUND IT.]`
 * `global-buffer-overflow ... in score_c3`, index 16 into a `uint32_t[16]`,
 * reached the moment the band count stopped being 16. THE WIDTH ASSERT IN
 * `world.h` CANNOT SEE THIS ONE: it guards fields of `world_t` joining
 * `WORLD_BYTE_ARRAYS`, and these are file-scope scratch in an observer. A
 * per-site quantity sized by a literal is the whole class, and the literal here
 * was `16` three times and its off-by-one partners `15` and `14`. */
static void score_c3(scenario_obs_t *obs)
{
    static uint32_t min_sub[WORLD_BANDS_MAX];
    static uint32_t earliest_above[WORLD_BANDS_MAX];
    int n = (int)world_band_count(&g_world);
    int i;
    int b;

    /* UINT32_MAX IS "NONE", NOT 0. The replaced code used 0 for both "unset"
     * and "never" -- the same sentinel collision `g_sub_tick` carries. A
     * descending minimum needs a real infinity, or every band inherits 0 and
     * no tile is ever inverted. */
    for (b = 0; b < n; ++b) { min_sub[b] = UINT32_MAX; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        uint16_t band = world_band(&g_world, i);

        if (g_sub_tick[i] == 0u) {
            if (g_world.kind[i] != (uint8_t)K_SEA) { obs->c3_never_submerged++; }
            continue;
        }
        if (g_sub_tick[i] < min_sub[band]) { min_sub[band] = g_sub_tick[i]; }
    }
    /* The earliest submersion ANYWHERE ABOVE each band, in one descending
     * pass. The TOP band has nothing above it, and which band that is now
     * depends on the site. */
    earliest_above[n - 1] = UINT32_MAX;
    for (b = n - 2; b >= 0; --b) {
        uint32_t above = earliest_above[b + 1];

        if (min_sub[b + 1] < above) { above = min_sub[b + 1]; }
        earliest_above[b] = above;
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        uint16_t band = world_band(&g_world, i);
        uint32_t bar  = earliest_above[band];

        if (g_sub_tick[i] == 0u) { score_withheld(obs, i, bar); continue; }
        if (bar == UINT32_MAX)   { continue; }
        /* STRICT. A tie is the front claiming both tiles in one tick and
         * carries no order information. `>=` here would count them and
         * nothing else in the tree would flag the change. */
        if (g_sub_tick[i] > bar) { obs->c3_inverted_tiles++; }
    }
}

/* CRITERION 8 -- THE MAP GROWS WITHOUT THE PLAYER.
 *
 * Same world, same seed, same everything, with the mining designations and
 * their waves removed. What is left is seven pawns, a stockpile, and the idle
 * fold, so any growth in the visible count is the colony choosing to go
 * somewhere rather than being sent. */
/* THE GAME AS IT LAUNCHES, WITH NOBODY TOUCHING IT. No mining designations and
 * no stockpile -- the state the registration is computed against. */
uint32_t scenario_untouched(uint32_t seed, int ticks, scenario_obs_t *out)
{
    uint32_t h;

    (void)memset(out, 0, sizeof *out);
    g_no_designations = 1;
    g_untouched = 1;
    h = (scenario_run(seed, ticks, out) == 0) ? 0u : 1u;
    g_untouched = 0;
    g_no_designations = 0;
    if (h == 0u) { return 0u; }
    out->pawn_n = g_sim.pawn_n;
    return sim_hash(&g_sim, &g_world);
}

uint32_t scenario_no_desig(uint32_t seed, int ticks, scenario_obs_t *out)
{
    uint32_t h;

    (void)memset(out, 0, sizeof *out);
    g_no_designations = 1;
    h = (scenario_run(seed, ticks, out) == 0) ? 0u : 1u;
    g_no_designations = 0;
    if (h == 0u) { return 0u; }
    out->pawn_n = g_sim.pawn_n;
    return sim_hash(&g_sim, &g_world);
}

void scenario_last_buckets(uint8_t *out)
{
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        if (vis_seen(g_world.vis, i, TW_VIEWER_COLONY)) { out[i] = 0u; }
        else if (g_ever_reach[i] == 0u)                 { out[i] = 1u; }
        else if (g_ever_insight[i] == 0u)               { out[i] = 2u; }
        else                                            { out[i] = 3u; }
    }
}

void scenario_last_map(uint8_t *out_seen, uint8_t *out_band)
{
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        if (out_seen != NULL) {
            out_seen[i] = vis_seen(g_world.vis, i, TW_VIEWER_COLONY) ? 1u : 0u;
        }
        if (out_band != NULL) {
            uint16_t b = world_band(&g_world, i);

            out_band[i] = (uint8_t)((b > 35u) ? 35u : b);
        }
    }
}

uint32_t scenario_explore(uint32_t seed, int ticks, scenario_obs_t *out)
{
    uint32_t h;

    (void)memset(out, 0, sizeof *out);
    g_explore_order = 1;
    h = (scenario_run(seed, ticks, out) == 0) ? 0u : 1u;
    g_explore_order = 0;
    if (h == 0u) { return 0u; }
    out->pawn_n = g_sim.pawn_n;
    return sim_hash(&g_sim, &g_world);
}

uint32_t scenario_pocket(uint32_t seed, int ticks, scenario_obs_t *out)
{
    uint32_t h;

    (void)memset(out, 0, sizeof *out);
    g_wall_pocket = 1;
    h = (scenario_run(seed, ticks, out) == 0) ? 0u : 1u;
    g_wall_pocket = 0;
    if (h == 0u) { return 0u; }
    out->pawn_n = g_sim.pawn_n;
    return sim_hash(&g_sim, &g_world);
}

/* ALIVE AND WORKING, counted in one place because the SAVE-TIME assertion and
 * the REPORTED preconditions must be the same question. Two copies of "is this
 * colony doing anything" could disagree, and the one that drifts is the one
 * that decides whether the file is worth comparing. */
static void savefile_counts(const sim_t *sim, int *holding, int *carrying);

static void savefile_counts(const sim_t *sim, int *holding, int *carrying)
{
    int i;

    *holding  = 0;
    *carrying = 0;
    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        if (sim->pawn[i].alive == 0u) { continue; }
        if (sim->pawn[i].job >= 0)    { (*holding)++; }
        if (sim->pawn[i].carry != 0u) { (*carrying)++; }
    }
}

/* See scenario.h for why the file is hashed and why the preconditions
 * are printed beside it. */
int scenario_save_hash(uint32_t seed, int ticks, const char *path,
                       scenario_savefile_t *out)
{
    world_t      *world = &g_world;
    sim_t        *sim   = &g_sim;
    sim_profile_t prof;
    int           t;
    FILE         *fh;

    (void)memset(out, 0, sizeof *out);
    (void)memset(&prof, 0, sizeof prof);
    arena_reset();
    if (!world_init(world, seed))                      { return 0; }
    if (!conn_init() || !path_init() || !chron_init()) { return 0; }
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(world);
    conn_rebuild(world);
    (void)sim_init(sim, world, "/dev/null");
    sim_join_all(sim);   /* the harness measures a colony, not strangers */
    (void)scenario_standing_designate(world, sim);
    out->stock_reach = scenario_standing_stockpile(world, sim, NULL);

    /* SAVED AT AN ASSERTION, NOT AT THE END, and the first version saved at
     * the end and PROVED the point it was written to make. The standing
     * scenario's colony is DEAD by tick 4000 -- SIMHASH's own line says
     * `deaths=7 living=0` -- so the file held an empty roster and the run
     * printed `holding=0 carrying=0`. That file hashes identically on both
     * machines while containing nothing the colony block added, which is exactly the
     * false AGREE the preconditions exist to expose. The instrument worked;
     * the recipe was wrong.
     *
     * So the run advances until the colony is genuinely doing something and
     * saves THERE. The tick is reported rather than chosen: it is derived
     * from the sim, both platforms must reach the same one, and a divergence
     * in WHEN the state arrives shows up as a different `at=` before the
     * hashes are even compared. */
    out->saved_at = (uint32_t)ticks;
    for (t = 0; t < ticks; ++t) {
        sim_tick(sim, world, &prof);
        savefile_counts(sim, &out->holding, &out->carrying);
        if ((out->holding >= 2) && (out->carrying >= 1)) {
            out->saved_at = (uint32_t)t;
            break;
        }
    }

    if (save_write(world, sim, path, tw_save_schema()) != SAVE_OK) {
        return 0;
    }

    /* THE FILE, BYTE BY BYTE. Read back from disk rather than hashed from the
     * buffer that wrote it -- a buffer hash would agree across platforms even
     * if the two wrote different numbers of bytes. */
    fh = fopen(path, "rb");
    if (fh == NULL) { return 0; }
    {
        uint32_t h = 2166136261u;
        int      c;

        while ((c = fgetc(fh)) != EOF) {
            h ^= (uint32_t)(unsigned char)c;
            h *= 16777619u;
            out->file_bytes++;
        }
        (void)fclose(fh);
        out->file_hash = h;
    }
    (void)remove(path);

    /* RE-COUNTED FROM THE STATE THAT WAS ACTUALLY WRITTEN, through the same
     * helper the loop used. If the assertion never held, these report what the
     * file really contains -- which is the case where both platforms must say
     * the comparison is worthless. */
    out->pawn_n = sim->pawn_n;
    savefile_counts(sim, &out->holding, &out->carrying);
    return 1;
}

const world_t *scenario_world(void)
{
    return &g_world;
}

/* THE ARENA RUN. Builds the arena, rings the bell, and reports where the colony
 * ended up -- split by plateau, because "converged" is not the observation.
 * THE OBSERVATION IS THE WEST PAWNS ENDING IN THE EAST.
 *
 * Duration is DERIVED, not chosen (blindness 7): the longest walk in this
 * arena is a west pawn crossing to the east plateau, and the caller passes
 * ticks computed from that distance rather than a round number. A scenario
 * that ends before arrival reports zero and reads as a targeting failure,
 * and a number picked to make the test pass is 43.1 with the duration as the
 * constant. */


/* Every living pawn standing on ground the tide never reaches -- the loop's
 * stop condition, split out for the complexity gate. */
static int arena_settled(const world_t *world, const sim_t *sim)
{
    int q;

    for (q = 0; q < SIM_MAX_PAWNS; ++q) {
        if (sim->pawn[q].alive == 0u) { continue; }
        if (world_band(world, (int)sim->pawn[q].tile) < (uint16_t)world->site.tide_bands) {
            return 0;
        }
    }
    return 1;
}

int scenario_bell(uint32_t seed, int ticks, int want_refuge,
                  int stress, scenario_bell_t *out)
{
    world_t *world = &g_world;
    sim_t   *sim   = &g_sim;
    sim_profile_t prof;
    arena_facts_t facts;
    int t;
    int i;

    (void)memset(out, 0, sizeof *out);
    (void)memset(&prof, 0, sizeof prof);
    /* THE ARENA ALLOCATOR IS RESET, and its absence is what the first run of
     * this scenario found. Without it a SECOND call allocates fresh from an
     * arena the first call already spent, `world_init` fails, and the caller
     * sees an all-zero result struct.
     *
     * WHICH READ AS "the setup assertions refused it" -- two different
     * failures producing one observation, in the harness built to stop exactly
     * that. `setup_failed` below is the repair: a caller can now tell an arena
     * that refused itself from a world that never got built. */
    arena_reset();
    if (!world_init(world, seed))                       { return 0; }
    if (!conn_init() || !path_init() || !chron_init())  { return 0; }
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(world);

    if (arena_build(world, want_refuge, &facts) == 0) {
        out->arena_ok           = 0;
        out->setup_failed       = 1;
        out->safe_between       = facts.safe_between;
        out->pawns_below_ceiling = facts.pawns_below_ceiling;
        out->distinct_nearest   = facts.distinct_nearest;
        out->nearest_west       = facts.nearest_west;
        return 0;
    }
    out->arena_ok            = 1;
    out->safe_between        = facts.safe_between;
    out->pawns_below_ceiling = facts.pawns_below_ceiling;
    out->distinct_nearest    = facts.distinct_nearest;
    out->nearest_west        = facts.nearest_west;
    out->nearest_east        = facts.nearest_east;

    conn_rebuild(world);
    (void)sim_init(sim, world, "/dev/null");
    sim_join_all(sim);   /* the harness measures a colony, not strangers */
    /* THE BELL RINGS AT TICK 0 HERE, AND THAT IS SAFE ONLY BECAUSE THIS IS
     * THE ARENA RUN RATHER THAN THE SURVIVAL RUN. The arena asks whether the rule DISCRIMINATES, and the
     * pawns are sculpted onto flooding ground and asserted below the ceiling,
     * so they are exposed from the first tick. The survival run's exposure assertion exists
     * because on the REAL map they start safe and only descend by working --
     * ringing at tick 0 there would test nothing. */
    world->recall = 1u;
    /* REQUIREMENT 4, FORCED BY THE REAL TIDE RATHER THAN BY A SCULPT -- and
     * the first two attempts sculpted `wet` directly and BOTH DID NOTHING.
     * `tide_tick` runs INSIDE `sim_tick` and recomputes `wet` from the phase
     * every tick, so a hand-set flood is erased before any pawn reads it. The
     * pawns saw dry ground and the forced cases returned two zeros that looked
     * exactly like "the mechanisms do not fire" -- the same failure this whole
     * scenario exists to make impossible, arriving in the instrument.
     *
     * So the stress run STARTS THE TIDE MID-FLOOD instead. The corridor sits
     * at ARENA_LOW and the waterline climbs through it while the colony is
     * still crossing, which is the real mechanism reaching the real trigger:
     * rising water at the feet is the local retreat, and deep water ahead of a
     * dry-footed pawn is advance_along_path's refusal. Nothing is faked. */
    if (stress != 0) { world->tide.phase = ARENA_STRESS_PHASE; }

    /* DURATION IS MEASURED, NOT CHOSEN (blindness 7). The loop stops as soon
     * as every living pawn stands on safe ground, and reports the tick it
     * happened at. `ticks` is a generous cap, not a threshold: a pass does not
     * depend on its value, and the number that gets recorded is the one the
     * walk actually took. Picking a duration that makes the test pass would be
     * 43.1 with the duration as the constant. */
    for (t = 0; t < ticks; ++t) {
        int settled;

        {   /* THE CORRIDOR'S DEEPEST WATER, sampled every tick on
             * the strip's own row. Counted rather than assumed -- see
             * scenario.h. */
            int col;

            for (col = 0; col < (int)WORLD_W; ++col) {
                int      idx = world_idx(col, ARENA_ROW);
                uint32_t d   = (uint32_t)world_water_depth(world, idx);

                if (d > out->corridor_depth_max) { out->corridor_depth_max = d; }
            }
        }


        /* BEFORE sim_tick, NOT AFTER -- and the first version had it after,
         * which is why it did nothing. `tide_tick` runs INSIDE sim_tick and
         * recomputes `wet` from its own schedule, so a sculpt applied after
         * the tick is erased before any pawn ever reads it. The pawns saw dry
         * ground every tick and the forced cases produced two zeros that
         * looked exactly like "the mechanisms do not fire". */
        sim_tick(sim, world, &prof);
        settled = arena_settled(world, sim);
        if (settled != 0) { out->ticks_used = (uint32_t)(t + 1); break; }
    }
    if (out->ticks_used == 0u) { out->ticks_used = (uint32_t)ticks; }

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        int tile;

        if (sim->pawn[i].alive == 0u) { continue; }
        tile = (int)sim->pawn[i].tile;
        out->living++;
        if (world_band(world, tile) < (uint16_t)world->site.tide_bands) {
            out->ended_low++;
        } else if ((tile % WORLD_W) < ((ARENA_W_COL + ARENA_E_COL) / 2)) {
            out->ended_west++;
        } else {
            out->ended_east++;
        }
    }
    out->interrupts   = sim->recall_interrupts;
    out->arrivals     = sim->recall_arrivals;
    out->invalidations = sim->recall_invalidations;
    out->deep_attempts = sim->recall_deep_attempts;
    return 1;
}

/* THE DESCENT AND THE REFUGE, split out for the complexity gate.
 *
 * MINING IS WHAT TAKES THE COLONY ONTO THE FLATS -- the flats are dangerous
 * because the WORK is there, which is the whole shape of the re-entry
 * diagnosis. The same 80 jobs the standing scenario designates, so the descent
 * is the one the 13-triggers/7-deaths baseline was measured on.
 *
 * The refuge is marked at SETUP rather than mid-run: the camp
 * starts marked and THAT BUILD DOES NOT EXIST YET, so this stands in for it
 * explicitly rather than leaning on a default that is unbuilt. */
/* HOW MANY DISTINCT REAL BANDS ARE CAPTURED RIGHT NOW.
 *
 * A BITSET OVER THE 16 BANDS, so the count is order-independent and cannot
 * double-count. Sentinels are excluded: NONE and UNSET are STATES, not heights.
 *
 * `[MUST BE READ WHILE THE BELL IS RINGING]` The first version computed this at
 * the END of the run and returned ZERO, because silencing the bell resets every
 * band on the next tick -- the same shape of error as reading `held` after the
 * silence. It is read where `held` is read, and at the end only when no silence
 * ever fired. */
static uint32_t count_distinct_bands(const world_t *world);

static uint32_t count_distinct_bands(const world_t *world)
{
    uint32_t seen = 0u;
    uint32_t n    = 0u;
    int      k;

    for (k = 0; k < SIM_MAX_PAWNS; ++k) {
        uint8_t b = world->recall_band[k];

        if (b >= (uint8_t)RECALL_BAND_NONE) { continue; }
        if (b >= world_band_count(world))      { continue; }
        seen |= (uint32_t)1u << b;
    }
    for (k = 0; k < (int)world_band_count(world); ++k) {
        if ((seen & ((uint32_t)1u << k)) != 0u) { n++; }
    }
    return n;
}

/* HOW MANY LIVING PAWNS THE BELL STILL HOLDS. Counted BEFORE a silence is
 * written, because clearing `recall` resets every band on the next tick and the
 * answer would be gone.
 *
 * A pawn is HELD if it is alive and its captured band has not yet cleared --
 * precisely the set a silence releases, which is what makes it the silence run's
 * absent-if-never-reached observable. */
static uint32_t count_held(const sim_t *sim, const world_t *world);

static uint32_t count_held(const sim_t *sim, const world_t *world)
{
    int      q;
    uint32_t n = 0;

    for (q = 0; q < SIM_MAX_PAWNS; ++q) {
        /* ASKS THE SIMULATION. This function used to carry its own copy of the
         * release test, and when the rising-tide hold was added the copy did
         * not follow -- it reported ZERO HELD while every pawn was held, which
         * is the parallel-copy problem with a plausible-looking number
         * as its symptom. Deleted rather than guarded. */
        if (sim->pawn[q].alive == 0u)            { continue; }
        if (!sim_recall_holds(world, q))         { continue; }
        n++;
    }
    return n;
}

/* `spread` PICKS THE DESIGNATION STRATEGY, and it exists because this scenario
 * is SHARED.
 *
 * `scenario_bell_survival` is called by the survival run (and its 13-retreats /
 * 7-deaths control), by the silence run (silence returns the colony to work), AND by
 * `BELLHASH` in `check-device`. Changing the designations outright would move
 * the recorded numbers of both -- including the baseline the survival run's whole meaning
 * rests on -- to improve the determinism run's coverage. That trade is not
 * available.
 *
 * SO THE CRITERIA PASS 0 AND KEEP EXACTLY THE RUN THEY WERE RECORDED AGAINST,
 * and only the determinism run passes 1. */
/* ONE TICK, WATCHING FOR THE SELF-STOP.
 *
 * THE SAMPLE IS TAKEN BEFORE THE TICK, so the numbers describe the bell's LAST
 * RINGING MOMENT rather than the silence after it -- `sim_tick` is where the
 * stop runs, and afterwards every band has been reset.
 *
 * Extracted from the run loop because clang-tidy's complexity check fired on
 * `scenario_bell_survival`; the loop is a sequence of independent per-tick
 * concerns and this is one of them. */
static void tick_watching_for_stop(sim_t *sim, world_t *world,
                                   sim_profile_t *prof, int t,
                                   scenario_survival_t *out);

static void tick_watching_for_stop(sim_t *sim, world_t *world,
                                   sim_profile_t *prof, int t,
                                   scenario_survival_t *out)
{
    uint32_t held_now;
    uint32_t distinct_now;

    if ((world->recall == 0u) || (out->stopped_tick != 0u)) {
        sim_tick(sim, world, prof);
        return;
    }
    held_now     = count_held(sim, world);
    distinct_now = count_distinct_bands(world);
    sim_tick(sim, world, prof);
    if (world->recall != 0u) { return; }
    out->stopped_tick = (uint32_t)t;
    /* ONLY IF NO MANUAL SILENCE HAS ALREADY CLAIMED THEM. A run with an
     * explicit silence is measuring the PLAYER'S RESUME path and its numbers
     * belong to that moment. */
    if (out->silenced == 0) {
        out->held_at_silence = held_now;
        out->distinct_bands  = distinct_now;
    }
}

static void survival_setup(world_t *world, sim_t *sim, scenario_survival_t *out,
                           int spread)
{
    int idx;
    int jobs = 0;

    if (spread == 0) {
        for (idx = 0; (idx < WORLD_CELLS) && (jobs < 80); ++idx) {
            if (world->kind[idx] == (uint8_t)K_VEIN) {
                world->desig[idx] = DESIG_MINE;
                sim_add_job(sim, (int32_t)idx);
                jobs++;
            }
        }
    } else {
        int band;

        /* ROUND-ROBIN OVER THE BANDS, LOWEST FIRST, so the designated set spans
         * heights instead of being whatever the first 80 indices happened to
         * be. `distinct=1` measured the consequence of the index order: all
         * seven pawns captured band 5, so the differential release -- high
         * ground first, the flats last -- was never exercised on either
         * platform. This is a scenario built to exercise the mechanic rather
         * than its degenerate case.
         *
         * IT DOES NOT GUARANTEE A SPREAD OF CAPTURED BANDS, and that is why
         * `distinct` is still printed rather than assumed: pawns take the
         * NEAREST job, so what they end up working depends on where they
         * start. Designating across bands makes a spread available; it does not
         * make it certain. */
        for (band = 0; (band < (int)world_band_count(world)) && (jobs < 80); ++band) {
            int taken = 0;

            for (idx = 0; (idx < WORLD_CELLS) && (jobs < 80) && (taken < 14);
                 ++idx) {
                if ((world->kind[idx] != (uint8_t)K_VEIN) ||
                    ((int)world_band(world, idx) != band)) {
                    continue;
                }
                world->desig[idx] = DESIG_MINE;
                sim_add_job(sim, (int32_t)idx);
                jobs++;
                taken++;
            }
        }
    }
    for (idx = 0; (idx < WORLD_CELLS) && (out->refuge_tiles < 9); ++idx) {
        if ((world_band(world, idx) >= (uint16_t)world->site.tide_bands) &&
            world_is_walkable(world, idx) &&
            (world->desig[idx] == DESIG_NONE)) {
            world->desig[idx] = DESIG_REFUGE;
            out->refuge_tiles++;
        }
    }
}

/* Living pawns standing where the tide can reach them. THE RUN'S LICENCE. */
static int survival_exposed(const world_t *world, const sim_t *sim)
{
    int n = 0;
    int i;

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        if (sim->pawn[i].alive == 0u) { continue; }
        if (world_band(world, (int)sim->pawn[i].tile) < (uint16_t)world->site.tide_bands) { n++; }
    }
    return n;
}

/* THE SURVIVAL RUN -- the local-retreat measurement, on the UNSCULPTED map.
 *
 * Its consequence 3, verbatim: "the standing scenario no longer wipes must be
 * MEASURED after the build, not assumed." Pre-build figure: 13 retreat
 * triggers, 7 deaths, every pawn dying mid-flee.
 *
 * NOT SCULPTED, AND THAT IS THE POINT. The arena proves the rule DISCRIMINATES and
 * needs an arena to do it. THIS proves it RUNS IN THE REAL GAME -- and its
 * number is only meaningful against the 13/7 baseline, which is a property of
 * the real map. Bending the map here would not make a worse test; it would
 * make a test of nothing in particular.
 *
 * THE EXPOSURE ASSERTION IS WHY THIS IS NOT A FORMALITY. Pawns spawn at
 * TW_SPAWN_BAND 9 and the spring high is 8, so THE COLONY STARTS ON GROUND
 * THE TIDE NEVER REACHES. Ring the bell before the descent and every pawn is
 * already safe, nothing is at risk, seven live, and this passes having
 * exercised nothing -- producing exactly the predicted number for none of the
 * predicted reasons. A seven from an unexposed colony is a VOID RUN. */
/* A SECOND PRECONDITION OF THE SILENCE RUN: HOW MUCH
 * DESIGNATED WORK IS LEFT, AND HOW MUCH OF IT A COLONIST COULD WALK TO.
 *
 * WHY IT EXISTS. The silence run asks whether silencing the recall returns the
 * colony to work, and reads that as mining COMPLETING. A colony the tide has
 * cut off from every designated tile completes nothing -- and "+0 mined" fills
 * in the same answer whether the recall failed or the island did. The run
 * already refuses to report when nobody was held; this
 * is the same doctrine one step out.
 *
 * IT IS MEASURED AT RUN END, AND THE MOMENT IS A CHOICE THAT HAS TO BE STATED.
 * At the silence itself the answer is USELESS: in the run that produced this,
 * eleven tiles were workable 200 ticks after the silence and none were 300
 * ticks later. The question "was this run able to test anything" cannot be
 * answered until the run is over, because the water can take the work away at
 * any point in it.
 *
 * ITS LIMIT, STATED RATHER THAN DISCOVERED: a run that was cut off for most of
 * its length and reconnected at the last tick reads as testable here. The tide
 * recedes, so that is reachable in principle. It has not been observed, and
 * this measures the END rather than the worst moment.
 *
 * THE DISCRIMINATOR IS *WORK REMAINS AND NONE OF IT CAN BE REACHED*, never
 * `workable == 0` alone -- a colony that MINED EVERYTHING also ends with zero
 * workable, and voiding that would throw away the passing case. */
static void survival_workable(const world_t *world, const sim_t *sim,
                              scenario_survival_t *out);

/* THE FOUR NEIGHBOURS, AS A TABLE. Written as nested ternaries first and the
 * linter was right to refuse them: an offset table says what it is. */
static const int STEP_C[4] = { -1,  1,  0,  0 };
static const int STEP_R[4] = {  0,  0, -1,  1 };

/* THE WALK ITSELF: every tile a living colonist can reach over
 * `world_is_walkable`, marked in `seen`. Returns how many tiles that is.
 *
 * SPLIT FROM THE COUNTING PASS BECAUSE THE TWO TOGETHER EXCEEDED THE
 * COGNITIVE-COMPLEXITY THRESHOLD. The threshold was not moved. Two functions
 * is also the honest shape: one answers *where can they go*, the other *is any
 * work there*, and only the second knows what a miner needs. */
static int survival_walk(const world_t *world, const sim_t *sim, uint8_t *seen,
                         int *queue);

static int survival_walk(const world_t *world, const sim_t *sim, uint8_t *seen,
                         int *queue)
{
    int qh = 0;
    int qt = 0;
    int k;
    int start = -1;

    for (k = 0; k < SIM_MAX_PAWNS; ++k) {
        if ((sim->pawn[k].alive != 0u) && (start < 0)) {
            start = (int)sim->pawn[k].tile;
        }
    }
    if (start < 0) { return 0; }
    seen[start] = 1u;
    queue[qt++] = start;
    while (qh < qt) {
        int cur = queue[qh++];
        int col = cur % WORLD_W;
        int row = cur / WORLD_W;
        int d;

        for (d = 0; d < 4; ++d) {
            int nc = col + STEP_C[d];
            int nr = row + STEP_R[d];
            int ni;

            if ((nc < 0) || (nc >= WORLD_W))           { continue; }
            if ((nr < 0) || (nr >= WORLD_H))           { continue; }
            ni = world_idx(nc, nr);
            if (seen[ni] != 0u)                        { continue; }
            if (!world_is_walkable(world, ni))         { continue; }
            seen[ni] = 1u;
            queue[qt++] = ni;
        }
    }
    return qt;
}

/* IS THIS DESIGNATED TILE ONE A MINER COULD STAND BESIDE? A miner works from a
 * walkable 4-neighbour rather than from the vein itself, which is the whole
 * reason `conn_reachable` answered a different question here. */
static int survival_beside(const uint8_t *seen, int tile);

static int survival_beside(const uint8_t *seen, int tile)
{
    int col = tile % WORLD_W;
    int row = tile / WORLD_W;
    int d;

    for (d = 0; d < 4; ++d) {
        int nc = col + STEP_C[d];
        int nr = row + STEP_R[d];

        if ((nc < 0) || (nc >= WORLD_W)) { continue; }
        if ((nr < 0) || (nr >= WORLD_H)) { continue; }
        if (seen[world_idx(nc, nr)] != 0u) { return 1; }
    }
    return 0;
}

static void survival_workable(const world_t *world, const sim_t *sim,
                              scenario_survival_t *out)
{
    static uint8_t seen[WORLD_CELLS];
    static int     queue[WORLD_CELLS];
    int k;

    (void)memset(seen, 0, sizeof seen);
    (void)survival_walk(world, sim, seen, queue);
    for (k = 0; k < WORLD_CELLS; ++k) {
        if (world->desig[k] != DESIG_MINE)                  { continue; }
        if (world_water_state(world, k) == WATER_SUBMERGED) { continue; }
        out->dry_desig_end++;
        out->workable_end += (uint32_t)survival_beside(seen, k);
    }
}

int scenario_bell_survival(uint32_t seed, int ring_tick, int silence_tick,
                           int ticks, scenario_survival_t *out, int spread)
{
    world_t *world = &g_world;
    sim_t   *sim   = &g_sim;
    sim_profile_t prof;
    int t;
    int i;

    (void)memset(out, 0, sizeof *out);
    (void)memset(&prof, 0, sizeof prof);
    arena_reset();
    if (!world_init(world, seed))                      { return 0; }
    if (!conn_init() || !path_init() || !chron_init()) { return 0; }
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(world);
    conn_rebuild(world);
    (void)sim_init(sim, world, "/dev/null");
    sim_join_all(sim);   /* the harness measures a colony, not strangers */
    survival_setup(world, sim, out, spread);

    for (t = 0; t < ticks; ++t) {
        int now = survival_exposed(world, sim);

        /* THE EXPOSURE WINDOW, SAMPLED THROUGHOUT RATHER THAN GUESSED AT.
         * The first survival run rang at tick 1200 and VOIDED -- nobody was below
         * the ceiling. Rather than move the tick until a number appeared,
         * which is tuning with the timing as the constant, the run now REPORTS
         * where the window actually is. Choosing the ring tick to maximise
         * EXPOSURE is legitimate -- the check wants "after the descent and
         * before the flood" and this finds that. Choosing it to maximise
         * SURVIVAL would not be. */
        if (now > out->peak_exposed) {
            out->peak_exposed = now;
            out->peak_tick    = (uint32_t)t;
        }
        if (t == ring_tick) {
            out->exposed_at_ring   = now;
            out->waterline_at_ring = world->tide.waterline;
            world->recall = 1u;
        }
        /* SILENCE RETURNS THE COLONY TO WORK, ASSERTED AS PROGRESS.
         * `mined` is sampled AT the silence and again at the end, so the
         * check reads work COMPLETING rather than a job being HELD.
         *
         * That distinction is the check's whole content: assign_jobs runs
         * every ten ticks and is NOT suspended by recall, so on every tenth
         * tick a RECALLED pawn genuinely holds a job. A job-assignment check
         * sampled on that tick passes with the bell still ringing and no work
         * happening -- a false pass available to the one check whose
         * subject is that work resumes. */
        if ((silence_tick >= 0) && (t == silence_tick)) {
            out->held_at_silence  = count_held(sim, world);
            out->distinct_bands   = count_distinct_bands(world);
            world->recall     = 0u;
            out->mined_at_silence = sim->mined;
            out->silenced         = 1;
        }
        /* SAMPLED BEFORE THE TICK THAT MIGHT CLEAR IT, so the numbers describe
         * the bell's last ringing moment rather than the silence after it.
         * `sim_tick` is where the stop runs. */
        tick_watching_for_stop(sim, world, &prof, t, out);
    }

    survival_workable(world, sim, out);

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        if (sim->pawn[i].alive != 0u) { out->living++; }
    }
    out->pawn_n        = sim->pawn_n;
    out->retreats      = sim->retreats;
    out->rose_at_feet  = sim->rose_at_feet;
    out->end_hash      = sim_hash(sim, world);
    /* ONLY IF NOTHING ELSE ALREADY CAPTURED IT, AND `silenced` ALONE WAS NOT
     * ENOUGH.
     *
     * `[DEFECT -- THIS LINE FABRICATED AN ANOMALY THAT COST AN INVESTIGATION]`
     * It guarded on `silenced` only, so a run with NO manual silence whose bell
     * STOPPED ITSELF had its real capture -- taken at the stop tick,
     * while the bell was ringing -- OVERWRITTEN HERE WITH ZERO, because by the
     * end of the run `recall` is clear and every band has been reset.
     *
     * The output was `held=5 distinct=0`, which cannot both be true: no real
     * band among the held pawns means they are all on the unset sentinel, and
     * that branch HOLDS. A plausible theory was built on it -- that the
     * low-ground quantity is destroyed by the pawns who leave first -- and the
     * trace refuted it: at the stop tick the state is `held=5 dist=2`, exactly
     * consistent, and released pawns KEEP their bands so nothing evaporates.
     *
     * THE CONTRADICTION WAS IN THE REPORTING, NOT IN THE SIMULATION. Guarding on
     * `stopped_tick` as well is the fix. */
    if ((out->silenced == 0) && (out->stopped_tick == 0u)) {
        out->distinct_bands = count_distinct_bands(world);
    }
    out->interrupts    = sim->recall_interrupts;
    out->arrivals      = sim->recall_arrivals;
    out->invalidations = sim->recall_invalidations;
    out->mined_end     = sim->mined;
    out->ran           = 1;
    return 1;
}

/* The simhash report. One print site shared by tools/simhash (host) and the
 * game's --simhash (device), so a cross-platform diff compares like with like. */
/* ---- the First Tide slice ------------------------------------------------ */

/* The `skip`th bare, dry floor tile reachable from `from` within `r`, in
 * rings outward and scan order within a ring; -1 if none. */
static int slice_near_floor(const world_t *world, const sim_t *sim, int from,
                            int r, int skip)
{
    int fc = from % WORLD_W;
    int fr = from / WORLD_W;
    int d;

    for (d = 1; d <= r; ++d) {
        int dr;

        for (dr = -d; dr <= d; ++dr) {
            int dc;

            for (dc = -d; dc <= d; ++dc) {
                int c = fc + dc;
                int rr = fr + dr;
                int t;

                if ((dc != -d) && (dc != d) && (dr != -d) && (dr != d)) { continue; }
                if ((c < 0) || (c >= WORLD_W) || (rr < 0) || (rr >= WORLD_H)) { continue; }
                t = world_idx(c, rr);
                if (world->kind[t] != (uint8_t)K_FLOOR)                  { continue; }
                if (world->prop[t] != (uint8_t)PROP_NONE)                { continue; }
                if (world->desig[t] != DESIG_NONE)                       { continue; }
                if (world_band(world, t) <= (uint16_t)world->site.tide_bands) { continue; }
                if (!conn_reachable(from, t))                            { continue; }
                if (sim_pawn_at(sim, (int32_t)t) >= 0)                   { continue; }
                if (sim_is_camp_tile(sim, (int32_t)t))                   { continue; }
                if (skip > 0) { skip--; continue; }
                return t;
            }
        }
    }
    return -1;
}

static int slice_rally(world_t *world, sim_t *sim, int want)
{
    int lead = (int)sim->pawn[sim->leader].tile;
    int n = 0;
    int p;

    for (p = 1; (p < sim->pawn_n) && (n < want); ++p) {
        int spot;

        if (sim->pawn[p].joined != 0u) { continue; }
        /* The harness walks the stranger over; rallying is what is under test. */
        spot = slice_near_floor(world, sim, lead, 1, 0);
        if (spot < 0) { break; }
        sim->pawn[p].tile     = (int32_t)spot;
        sim->pawn[p].path.len = 0;
        /* They join with no role, a general hand: marked work is their order. */
        if (sim_rally(sim, world, p)) { n++; }
    }
    return n;
}

/* Up to `max` tiles within `r` of the leader matching the kind of work. */
static void slice_designate(world_t *world, sim_t *sim, int r, int max, uint8_t desig)
{
    int lead = (int)sim->pawn[sim->leader].tile;
    int fc = lead % WORLD_W;
    int fr = lead / WORLD_W;
    int n = 0;
    int dr;

    for (dr = -r; (dr <= r) && (n < max); ++dr) {
        int dc;

        for (dc = -r; (dc <= r) && (n < max); ++dc) {
            int c = fc + dc;
            int rr = fr + dr;
            int t;

            if ((c < 1) || (c >= WORLD_W - 1) || (rr < 1) || (rr >= WORLD_H - 1)) { continue; }
            t = world_idx(c, rr);
            if (!conn_reachable(lead, t + 1) && !conn_reachable(lead, t - 1) &&
                !conn_reachable(lead, t + WORLD_W) && !conn_reachable(lead, t - WORLD_W)) {
                continue;
            }
            if ((desig == DESIG_CHOP) && (world->prop[t] != (uint8_t)PROP_TREE)) { continue; }
            if ((desig == DESIG_MINE) && (world->kind[t] != (uint8_t)K_WALL)) { continue; }
            if ((desig == DESIG_DIG) && (world->kind[t] != (uint8_t)K_VEIN)) { continue; }
            if ((desig == DESIG_CUT) && (world->prop[t] != (uint8_t)PROP_REEDS)) { continue; }
            if ((desig == DESIG_RAKE) && (world->prop[t] != (uint8_t)PROP_COCKLES)) { continue; }
            if ((desig == DESIG_GATHER) && (world->prop[t] != (uint8_t)PROP_SAMPHIRE)) { continue; }
            if (sim_designate(sim, world, (int32_t)t, desig) == 1) { n++; }
        }
    }
}

/* THE PEAK OF THE TWO FOOD STATES, sampled rather than read once at
 * the end. See `scenario.h`: raking and gathering leave a state that REGROWS,
 * so the count at the end says how long ago the colony last ate rather than
 * whether it ever did. */
#define SLICE_PROP_EVERY 500   /* TUNE: ticks between samples */

static void slice_prop_peak(const world_t *world, scenario_slice_t *out);

static void slice_prop_peak(const world_t *world, scenario_slice_t *out)
{
    uint32_t raked  = 0u;
    uint32_t picked = 0u;
    uint32_t cut    = 0u;
    uint32_t felled = 0u;
    uint32_t pits   = 0u;
    int      i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        uint8_t pr = world->prop[i];

        if (pr == (uint8_t)PROP_COCKLES_RAKED) { raked++; }
        if (pr == (uint8_t)PROP_SAMPHIRE_CUT)  { picked++; }
        if (pr == (uint8_t)PROP_REEDS_CUT)     { cut++; }
        if (pr == (uint8_t)PROP_STUMP)         { felled++; }
        if ((pr == (uint8_t)PROP_PIT) ||
            (pr == (uint8_t)PROP_PIT_SILTING)) { pits++; }
    }
    if (raked  > out->raked)    { out->raked    = raked; }
    if (picked > out->gathered) { out->gathered = picked; }
    if (cut    > out->cut)      { out->cut      = cut; }
    if (felled > out->felled)   { out->felled   = felled; }
    if (pits   > out->pits)     { out->pits     = pits; }
}

static int slice_camp_site(const world_t *world, const sim_t *sim)
{
    int lead = (int)sim->pawn[sim->leader].tile;
    int k;

    for (k = 0; k < 400; ++k) {
        int t = slice_near_floor(world, sim, lead, 12, k);

        if (t < 0) { return -1; }
        if (sim_camp_check(sim, world, (int32_t)t) == CAMP_OK) { return t; }
    }
    return -1;
}

uint32_t scenario_slice_hash(uint32_t seed, int ticks, scenario_slice_t *out)
{
    world_t      *world = &g_world;
    sim_t        *sim   = &g_sim;
    sim_profile_t prof;
    int           camp;
    int           s;
    int           t;
    int           i;

    (void)memset(out, 0, sizeof *out);
    (void)memset(&prof, 0, sizeof prof);
    arena_reset();
    if (!world_init(world, seed))                      { return 0u; }
    if (!conn_init() || !path_init() || !chron_init()) { return 0u; }
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(world);
    conn_rebuild(world);
    (void)sim_init(sim, world, NULL);
    sim_set_leader(sim, 0);

    out->rallied = slice_rally(world, sim, 3);
    /* The camp first, so the designations below cannot take its ground. */
    camp = slice_camp_site(world, sim);
    if ((camp < 0) || !sim_place_camp(sim, world, (int32_t)camp)) { return 0u; }
    slice_designate(world, sim, 10, 8, DESIG_CHOP);
    slice_designate(world, sim, 10, 3, DESIG_MINE);
    slice_designate(world, sim, 96, 6, DESIG_DIG);
    /* REEDS ARE FLATS WORK NOW, so their radius belongs with the other flats
     * work and not with the doorstep work. They used to grow wherever the
     * landform noise dipped the dry platform into the springs-only bands,
     * which put a stand within a dozen tiles of anybody; with the marsh a ramp
     * (`TW_SHORE_G_*`) they grow in the low marsh where the research puts
     * them, and on the shipped island the nearest stand to the leader is
     * twenty tiles. Twelve found none. */
    slice_designate(world, sim, 30, 6, DESIG_CUT);
    slice_designate(world, sim, 30, 8, DESIG_RAKE);
    /* Two patches, not six: at one meal a day three people's ceiling is
     * nine, and six patches (eighteen) met it before anybody raked, so the
     * rake assertion was reading the gathering, not the round. */
    slice_designate(world, sim, 30, 2, DESIG_GATHER);
    /* A stockpile with a start on the camp's needs; the work above adds to
     * it. */
    for (s = 0; s < 6; ++s) {
        int st = slice_near_floor(world, sim, (int)sim->pawn[0].tile, 8, 0);

        if (st < 0) { break; }
        if (sim_designate(sim, world, (int32_t)st, DESIG_STOCK) == 0) { break; }
        /* The recipe, not its base: the camp is sized for the colony. */
        if (s == 0) { world->wood[st] = (uint8_t)sim_camp_need(sim, ITEM_WOOD); }
        if (s == 1) { world->clay[st] = (uint8_t)sim_camp_need(sim, ITEM_CLAY); }
        if (s == 2) { world->reed[st] = (uint8_t)sim_camp_need(sim, ITEM_REED); }
        if (s == 3) { world->ore[st]  = (uint8_t)sim_camp_need(sim, ITEM_STONE); }
        /* SOMETHING TO EAT, AND NOT A LARDER. Eight was under a
         * colony of seven, whose daily ceiling (three days a head) was
         * 42 and never met, so the flats round ran all day. Three people wanted
         * 18 then (9 at one meal a day), and eight of it free plus one morning's gathering met the
         * ceiling before anybody raked -- the round stopped because it was
         * SUPPOSED to, and the scenario's rake assertion was reading the
         * colony's size rather than the round. Two keeps the first hours from
         * being a scramble and leaves the round something to do. */
        if (s == 4) { world->cockle[st] = 2u; }
    }
    /* Something left low for the sea to take: a reed pile on the first
     * floor tile below the neap high, in index order. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((world->kind[i] == (uint8_t)K_FLOOR) && (world_band(world, i) == 3u)) {
            world->reed[i] = 6u;
            break;
        }
    }

    out->fed_min = SIM_NEED_MAX;
    for (t = 0; t < ticks; ++t) {
        /* THE LEADER DRINKS AS A PLAYER WOULD, AND IT IS ITS OWN
         * CLAUSE because water is not at the camp. Thirst is the one need
         * whose place is somewhere else on the map, so the harness walks him
         * to the seep rather than into the hearth -- which is exactly the walk
         * the player has to make, and the reason the seam is obvious. */
        if (((t % 200) == 50) && (sim->pawn[0].need_act == (uint8_t)NEED_ACT_NONE) &&
            (sim->pawn[0].need[NEED_THIRST] < (uint16_t)SIM_NEED_SEEK)) {
            int at = sim_nearest_seep(world, (int)sim->pawn[0].tile);

            if (at >= 0) {
                sim_player_job_cancel(sim);
                sim->pawn[0].tile      = (int32_t)at;
                sim->pawn[0].prev_tile = (int32_t)at;
                (void)sim_leader_need(sim, world, NEED_ACT_DRINK);
            }
        }
        /* The leader eats and sleeps as a player would: when a need is low
         * he is walked (by the harness, as the strangers were) into the camp
         * and told to meet it. Warmth has no verb: standing in the camp by
         * its lit hearth is what warms him. */
        if (((t % 200) == 100) && (sim->camp.state == (uint8_t)CAMP_DONE) &&
            (sim->pawn[0].need_act == (uint8_t)NEED_ACT_NONE)) {
            int k;

            for (k = 0; k < 3; ++k) {
                static const int ACT[3] = { NEED_ACT_EAT, NEED_ACT_NONE, NEED_ACT_SLEEP };

                if (sim->pawn[0].need[k] >= (uint16_t)SIM_NEED_SEEK) { continue; }
                if (world_water_state(world, (int)sim->camp.centre) != WATER_DRY) { break; }
                sim_player_job_cancel(sim);
                sim->pawn[0].tile      = sim->camp.centre;
                sim->pawn[0].prev_tile = sim->camp.centre;
                if ((ACT[k] != NEED_ACT_NONE) && sim_leader_need(sim, world, ACT[k])) { break; }
            }
        }
        /* The leader works too: the nearest tree or rock he faces, if any. */
        if (((t % 200) == 0) && (sim->pawn[0].job < 0)) {
            int32_t f = sim_leader_faced_tile(sim, world);

            if ((f >= 0) && (sim_player_job_kind(sim, world, f) >= 0)) {
                (void)sim_player_job(sim, world, f);
            }
        }
        sim_tick(sim, world, &prof);
        if ((t % SLICE_PROP_EVERY) == 0) { slice_prop_peak(world, out); }
        for (i = 0; i < sim->pawn_n; ++i) {
            const pawn_t *pw = &sim->pawn[i];

            if ((pw->alive != 0u) && (pw->joined != 0u) &&
                ((uint32_t)pw->need[NEED_HUNGER] < out->fed_min)) {
                out->fed_min = (uint32_t)pw->need[NEED_HUNGER];
            }
        }
        {
            sim_event_t e;

            while (sim_events_pop(&sim->bus, &e)) {
                if (e.kind == (uint8_t)SEV_WAY_HOME_CLOSING) { out->way_home++; }
                if (e.kind == (uint8_t)SEV_NEED_LOW)         { out->need_low++; }
                if (e.kind == (uint8_t)SEV_DIED_OF_NEED)     { out->need_died++; }
            }
        }
    }

    slice_prop_peak(world, out);
    out->camp_state = (int)sim->camp.state;
    out->have_wood  = (uint32_t)sim->camp.have[ITEM_WOOD];
    out->have_stone = (uint32_t)sim->camp.have[ITEM_STONE];
    out->have_clay  = (uint32_t)sim->camp.have[ITEM_CLAY];
    out->have_reed  = (uint32_t)sim->camp.have[ITEM_REED];
    out->mined      = sim->mined;
    for (i = 0; i < ITEM_KINDS; ++i) { out->sea_lost += sim->sea_lost[i]; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (world->desig[i] == DESIG_STOCK) {
            out->food_stock += world_items(world, i, ITEM_COCKLES) +
                               world_items(world, i, ITEM_SAMPHIRE);
        }
        if (world->strand[i] != 0u)        { out->strand++; }
    }
    for (i = 0; i < sim->pawn_n; ++i) {
        if (sim->pawn[i].alive != 0u) { out->living++; }
    }
    out->hearth = (uint32_t)sim->camp.hearth;
    return sim_hash(sim, world);
}

void scenario_print_hashes(int ticks)
{
    uint32_t parts[WORLD_HASH_PARTS];
    uint32_t h;

    arena_reset();
    h = scenario_hash(1234u, ticks, parts);
    (void)printf("SIMHASH %08X ticks=%d seed=1234\n", h, ticks);
    /* THE WORLD, FOLDED SEPARATELY, AND IT HAS TO BE ITS OWN LINE.
     *
     * `world_hash` folds the SITE the run plays on and not the archipelago
     * around it, on `chan`'s precedent -- no sim rule reads another island, so
     * a divergence there cannot change a tick. That leaves the generator
     * itself outside the only instrument that compares ARM against x86, which
     * is exactly the shape of a check that would print agreement
     * about everything except the new thing. Three seeds, because a generator
     * that diverges on one world's arithmetic may not on another's. */
    {
        static overworld_t ow;
        static const uint32_t WSEEDS[3] = { 1234u, 77u, 7u };
        int k;

        (void)printf("  OVERWORLD");
        for (k = 0; k < 3; ++k) {
            overworld_generate(&ow, WSEEDS[k]);
            (void)printf(" %lu=%08X/%u/%u/%u",
                         (unsigned long)WSEEDS[k], overworld_hash(&ow),
                         (unsigned)ow.region_n, (unsigned)ow.site_n,
                         (unsigned)ow.home);
        }
        (void)printf("\n");
    }
    (void)printf("  parts" WORLD_PARTS_FMT "\n" WORLD_PARTS_ARGS);
    {
        uint32_t deaths = 0u;
        int      living = 0;

        scenario_last_roster(&deaths, &living);
        (void)printf("  deaths=%lu living=%d\n", (unsigned long)deaths, living);
    }
    {
        scenario_survival_t bs;

        arena_reset();
        if (scenario_bell_survival(1234u, 1200, -1, ticks, &bs, 1) == 0) {
            (void)printf("  BELLHASH RUN-FAILED\n");
        } else {
            (void)printf("  BELLHASH %08X held=%lu distinct=%lu stopped=%lu "
                         "arrivals=%lu living=%d\n",
                         bs.end_hash, (unsigned long)bs.held_at_silence,
                         (unsigned long)bs.distinct_bands,
                         (unsigned long)bs.stopped_tick,
                         (unsigned long)bs.arrivals, bs.living);
        }
    }
    {
        scenario_savefile_t sf;

        arena_reset();
        if (scenario_save_hash(1234u, ticks, "tw_savehash.tmp", &sf) == 0) {
            (void)printf("  SAVEHASH RUN-FAILED\n");
        } else {
            (void)printf("  SAVEHASH %08X bytes=%lu at=%lu pawns=%d "
                         "holding=%d carrying=%d stockreach=%d\n",
                         sf.file_hash, (unsigned long)sf.file_bytes,
                         (unsigned long)sf.saved_at,
                         sf.pawn_n, sf.holding, sf.carrying, sf.stock_reach);
        }
    }
    {
        uint32_t dparts[WORLD_HASH_PARTS];
        uint32_t dh;
        uint32_t ddeaths = 0u;
        int      dliving = 0;

        arena_reset();
        dh = scenario_hash(SCENARIO_DEATH_SEED, ticks, dparts);
        scenario_last_roster(&ddeaths, &dliving);
        (void)printf("  DEATHHASH %08X seed=%lu deaths=%lu living=%d\n",
                     dh, (unsigned long)SCENARIO_DEATH_SEED,
                     (unsigned long)ddeaths, dliving);
    }
    {
        scenario_slice_t sl;
        /* Six times as long: the slice needs a whole tide -- the flood that
         * takes what was left low and the ebb that gives the clay back. */
        uint32_t         sh = scenario_slice_hash(1234u, ticks * 6, &sl);

        (void)printf("  SLICEHASH %08X rallied=%d camp=%d wood=%lu clay=%lu reed=%lu "
                     "stone=%lu felled=%lu pits=%lu cut=%lu mined=%lu sea_lost=%lu "
                     "strand=%lu way_home=%lu living=%d\n"
                     "  SLICENEEDS raked=%lu gathered=%lu need_low=%lu need_died=%lu "
                     "fed_min=%lu hearth=%lu food_stock=%lu\n",
                     sh, sl.rallied, sl.camp_state, (unsigned long)sl.have_wood,
                     (unsigned long)sl.have_clay, (unsigned long)sl.have_reed,
                     (unsigned long)sl.have_stone, (unsigned long)sl.felled,
                     (unsigned long)sl.pits, (unsigned long)sl.cut,
                     (unsigned long)sl.mined, (unsigned long)sl.sea_lost,
                     (unsigned long)sl.strand, (unsigned long)sl.way_home, sl.living,
                     (unsigned long)sl.raked, (unsigned long)sl.gathered,
                     (unsigned long)sl.need_low, (unsigned long)sl.need_died,
                     (unsigned long)sl.fed_min, (unsigned long)sl.hearth,
                     (unsigned long)sl.food_stock);
    }
}
