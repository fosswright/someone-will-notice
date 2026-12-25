#include <string.h>
#include <time.h>

#include "chron.h"
#include "conn.h"
#include "dossier.h"
#include "sim.h"
#include "worldgen.h"

#include "tide.h"
#include "sim_slice.h"

#define FNV_OFFSET 2166136261u
#define FNV_PRIME  16777619u
#define COST_MAX   0x7FFFFFFF

static uint64_t now_us(void);
static int      adjacent_stand(const world_t *world, int32_t tile,
                               int32_t from);
static int      manhattan_cost(int32_t a, int32_t b);
static int      best_job_for(const sim_t *sim, const world_t *world, int pawn_id,
                             int ignore_taken);
static void     reopen_blocked(sim_t *sim);
static int      nearest_camp_tile(const sim_t *sim, const world_t *world, int from);
static uint32_t camp_outstanding(const sim_t *sim, int kind, int except);
/* Declared here because sim_set_leader releases the incoming leader's job and
 * sits above the definition. Returns the tile it freed. */
static int32_t  release_job(sim_t *sim, int p);
static void     assign_jobs(sim_t *sim, const world_t *world);
static void     record_yield(sim_t *sim, int p, int wanted);
static void     try_haul(sim_t *sim, const world_t *world, int p);
static int      try_supply(sim_t *sim, const world_t *world, int p);
static void     ensure_build_jobs(sim_t *sim);
static void     supply_job_step(sim_t *sim, world_t *world, int p, int j,
                                int *paths_this_tick);
static void     finish_food(sim_t *sim, world_t *world, int p, int j);
static int      site_step(sim_t *sim, world_t *world, int p,
                          int *paths_this_tick);
static void     finish_chop(sim_t *sim, world_t *world, int p, int j);
static void     finish_dig(sim_t *sim, world_t *world, int p, int j);
static void     carry_home(sim_t *sim, world_t *world, int p, int kind);
static void     finish_cut(sim_t *sim, world_t *world, int p, int j);
static int      job_target_gone(const world_t *world, uint8_t kind, int32_t tile);
static int      food_bed_regrowing(const world_t *world, int32_t tile);
static int      shore_after_tide(sim_t *sim, world_t *world, int8_t dir0);
static int      nearest_build_tile(const sim_t *sim, const world_t *world,
                                   int from, int kind, int except);
static uint32_t want_for_build(const sim_t *sim, int kind, int except);
static void     finish_raise(sim_t *sim, world_t *world, int p, int j);
static void     home_news(sim_t *sim, world_t *world);
static int      home_step(sim_t *sim, const world_t *world, int p,
                          int *paths_this_tick);
static void     build_tick(sim_t *sim, world_t *world, int p, int j);
static void     need_material_check(sim_t *sim, const world_t *world);
static void     found_news(sim_t *sim, world_t *world);
static void     knowledge_spread(sim_t *sim, world_t *world);
static void     knowledge_record(sim_t *sim, world_t *world);
static void     world_known(sim_t *sim, world_t *world);
static int      at_hearth(const sim_t *sim, int32_t tile);
/* What a stranger looks for. */
enum { S_FOOD, S_BED, S_WOOD, S_TREE, S_FIRE_SPOT, S_REST_SPOT, S_SHADE, S_UNSEEN };
static int32_t  stranger_idle_spot(const sim_t *sim, const world_t *world, int p);
static int      s_seep(const sim_t *sim, const world_t *world, int p);
static int      s_nearest(const sim_t *sim, const world_t *world, int p, int what,
                          int anchor, int r);
static int      s_home(const pawn_t *pw);
static void     stranger_step(sim_t *sim, world_t *world, int p,
                              int *paths_this_tick);
static void     free_job(sim_t *sim, int p, int j);
static int      is_pile_of(const world_t *world, int idx, int kind);
static uint32_t stock_load(const world_t *world, int idx);
static void     drop_items(sim_t *sim, world_t *world, int idx, int kind,
                           uint32_t n);
static int      is_loose_pile(const world_t *world, int idx);
static int      pile_claimed(const sim_t *sim, int idx);
static int      nearest_loose_pile(const sim_t *sim, const world_t *world, int p, int from,
                                   int kind);
static int      nearest_stock(const world_t *world, int from, int need_room);
static void     move_pawns(sim_t *sim, world_t *world, sim_profile_t *prof);
static void     step_pawn(sim_t *sim, world_t *world, int p, int has_refuge,
                          int *paths_this_tick,
                          sim_profile_t *prof);
static void     emit(sim_t *sim, uint8_t type, int p, int32_t place, int16_t mag);
static void     emit_flagged(sim_t *sim, uint8_t type, int p, int32_t place,
                             int16_t mag, uint8_t flags);
static void     emit_pair(sim_t *sim, uint8_t type, int p, int other, int32_t place);
static int      weary(const pawn_t *pw);
static void     need_done(pawn_t *pw);
static int      need_step(sim_t *sim, world_t *world, int p, int *paths_this_tick);
static int      leader_need_step(sim_t *sim, world_t *world, int p, int *paths_this_tick);
static void     needs_tick(sim_t *sim, world_t *world);
static int      chebyshev(int32_t a, int32_t b);
static bool     death_heard(const sim_t *sim, const world_t *world, int p, int32_t tile);
static void     record_hearers(sim_t *sim, const world_t *world, int p, int32_t tile);
static void     learn_by_hearing(sim_t *sim, const world_t *world, int p);
static int      put_down_spot(const sim_t *sim, const world_t *world, int from,
                              uint16_t min_band, int empty);
static void     yield_to_hands(sim_t *sim, world_t *world, int p, int kind,
                               uint32_t n);
static void     pawn_die(sim_t *sim, world_t *world, int p);
static int      work_marked(const sim_t *sim, const world_t *world, uint8_t job_kind);
static int      nearest_fire_tile(const sim_t *sim, const world_t *world, int p);
static int      seat_taken(const sim_t *sim, int p, int t);
static int      fire_seat(const sim_t *sim, const world_t *world, int p, int32_t fire,
                          int from, int rmax, int hut);
static int      try_feed_fire(sim_t *sim, const world_t *world, int p);
static void     fire_feed_step(sim_t *sim, world_t *world, int p, int *paths_this_tick);
static int      sim_night_blind(const sim_t *sim, const world_t *world, int p);
static int      night_company(const sim_t *sim);
static int      night_has_company(const sim_t *sim, int p);
static uint32_t material_at_hand(const sim_t *sim, const world_t *world, int kind);
static uint32_t camp_in_transit(const sim_t *sim, int kind, int except);
static int      need_speaker(const sim_t *sim);
static int      fireside_step(sim_t *sim, world_t *world, int p, uint8_t was);
static void     evening_tick(sim_t *sim, world_t *world);
static int      at_loose_fire(const sim_t *sim, int32_t tile);
static int      s_seep(const sim_t *sim, const world_t *world, int p);
static int32_t  bed_water(const sim_t *sim, const world_t *world, int p);

/* The clock is read by the PROFILER ONLY and never by simulation logic.
 * Simulation that reads a clock is simulation that cannot be replayed, which
 * would defeat the determinism gate. */
static uint64_t now_us(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) { return 0u; }
    return ((uint64_t)ts.tv_sec * 1000000u) + ((uint64_t)ts.tv_nsec / 1000u);
}

#define KIND_BIT(k) ((uint16_t)(1u << (unsigned)(k)))

/* THE ROLES, BY WHAT THE HANDS DO. Each takes every job kind of one activity;
 * a new resource's job kind joins its activity by a bit in that line. */
/* A struck job's practice unit: SIM_PRAC_JOBS jobs' ticks by day. */
#define PRAC_UNIT(work, every) ((uint16_t)(SIM_PRAC_JOBS * (work) * (every)))
/* A role covering several kinds takes the slowest kind's unit, so no work
 * is learned in fewer jobs than it was alone; the quicker kinds take more. */
#define PRAC_MAX(a, b) ((uint16_t)(((a) > (b)) ? (a) : (b)))
#define UNIT_QUARRY PRAC_UNIT(SIM_ROCK_WORK, SIM_ROCK_BLOW_EVERY)
#define UNIT_CLAY   PRAC_UNIT(SIM_MINE_WORK, SIM_VEIN_BLOW_EVERY)
#define UNIT_CHOP   PRAC_UNIT(SIM_CHOP_WORK, SIM_CHOP_BLOW_EVERY)
#define UNIT_REED   PRAC_UNIT(SIM_CUT_WORK, SIM_CUT_BLOW_EVERY)
#define UNIT_RAKE   PRAC_UNIT(SIM_RAKE_WORK, SIM_RAKE_BLOW_EVERY)
#define UNIT_SAMPH  PRAC_UNIT(SIM_GATHER_WORK, SIM_GATHER_BLOW_EVERY)

const sim_role_t SIM_ROLES[] = {
    { "DIG, QUARRY",  (uint16_t)(KIND_BIT(JOB_KIND_QUARRY) | KIND_BIT(JOB_KIND_DIG)),
                PRAC_MAX(UNIT_QUARRY, UNIT_CLAY) },
    { "CHOP, CUT",    (uint16_t)(KIND_BIT(JOB_KIND_CHOP) | KIND_BIT(JOB_KIND_CUT)),
                PRAC_MAX(UNIT_CHOP, UNIT_REED) },
    { "RAKE, GATHER", (uint16_t)(KIND_BIT(JOB_KIND_RAKE) | KIND_BIT(JOB_KIND_GATHER)),
                PRAC_MAX(UNIT_RAKE, UNIT_SAMPH) },
    { "BUILD",  (uint16_t)(KIND_BIT(JOB_KIND_BUILD) | KIND_BIT(JOB_KIND_RAISE)),
                (uint16_t)SIM_PRAC_BUILD_TICKS },
    { "HAUL",   (uint16_t)(KIND_BIT(JOB_KIND_HAUL) | KIND_BIT(JOB_KIND_SUPPLY)),
                (uint16_t)SIM_PRAC_HAUL_TICKS },
};
const int SIM_ROLE_N = (int)(sizeof SIM_ROLES / sizeof SIM_ROLES[0]);
typedef char tw_role_mask_check[
    ((sizeof SIM_ROLES / sizeof SIM_ROLES[0]) <= SIM_ROLE_MAX) ? 1 : -1];
/* The longest top step (digging) still fits the u16 count. */
typedef char tw_prac_fits_check[
    (((SIM_PRAC_JOBS * SIM_ROCK_WORK * SIM_ROCK_BLOW_EVERY * SIM_PRAC_AT_3) <= 65535u) &&
     ((SIM_PRAC_JOBS * SIM_MINE_WORK * SIM_VEIN_BLOW_EVERY * SIM_PRAC_AT_3) <= 65535u)) ? 1 : -1];

static const uint8_t PRAC_AT[SIM_PRAC_STEPS]  = {
    0u, SIM_PRAC_AT_1, SIM_PRAC_AT_2, SIM_PRAC_AT_3 };
static const uint8_t PRAC_PCT[SIM_PRAC_STEPS] = {
    100u, SIM_PRAC_PCT_1, SIM_PRAC_PCT_2, SIM_PRAC_PCT_3 };
static const uint8_t PRAC_SLIP16[SIM_PRAC_STEPS] = {
    16u, SIM_PRAC_SLIP16_1, SIM_PRAC_SLIP16_2, SIM_PRAC_SLIP16_3 };
static const char *const PRAC_WORD[SIM_PRAC_STEPS] = {
    "NEW", "HANDY", "PRACTISED", "SEASONED" };

static uint32_t prac_need(int r, int step)
{
    return (uint32_t)SIM_ROLES[r].prac_ticks * (uint32_t)PRAC_AT[step];
}

int sim_prac_step(const sim_t *sim, int p, int r)
{
    int s;

    if ((r < 0) || (r >= SIM_ROLE_N) || (p < 0) || (p >= SIM_MAX_PAWNS)) { return 0; }
    for (s = SIM_PRAC_TOP; s > 0; --s) {
        if ((uint32_t)sim->prac[p][r] >= prac_need(r, s)) { return s; }
    }
    return 0;
}

const char *sim_prac_word(int step)
{
    if ((step < 0) || (step >= SIM_PRAC_STEPS)) { return ""; }
    return PRAC_WORD[step];
}

/* The index of the role that takes `kind`, or -1. */
static int role_index(int kind)
{
    int i;

    for (i = 0; i < SIM_ROLE_N; ++i) {
        if ((SIM_ROLES[i].kinds & KIND_BIT(kind)) != 0u) { return i; }
    }
    return -1;
}

/* One tick of role `r`'s work done. The count stops at the top step (it does
 * not fade, and there is nothing past it), and the first top step anyone
 * reaches owes one word at the fire. */
static void practise(sim_t *sim, int p, int r)
{
    pawn_t  *pw = &sim->pawn[p];
    uint32_t top;

    if ((r < 0) || (r >= SIM_ROLE_N) || (pw->joined == 0u)) { return; }
    top = prac_need(r, SIM_PRAC_TOP);
    if ((uint32_t)sim->prac[p][r] >= top) { return; }
    sim->prac[p][r] = (uint16_t)(sim->prac[p][r] + 1u);
    if (((uint32_t)sim->prac[p][r] >= top) && (pw->prac_told == (uint8_t)PRAC_TOLD_NONE)) {
        pw->prac_told = (uint8_t)PRAC_TOLD_OWED;
    }
}

/* The time work of `kind` takes this pawn, in percent of a green hand's. */
static uint32_t prac_pct(const sim_t *sim, int p, int kind)
{
    return PRAC_PCT[sim_prac_step(sim, p, role_index(kind))];
}

/* The practice step of a pawn out on RAKE or GATHER work, in the GATHER
 * role; 0 for anyone else. Only flats work reads the flats better, so a
 * gathering kind off the flats would not count here. */
static int flats_step(const sim_t *sim, int p)
{
    const pawn_t *pw = &sim->pawn[p];
    int           kind;

    if (pw->job < 0) { return 0; }
    kind = (int)sim->job[pw->job].kind;
    if ((kind != JOB_KIND_RAKE) && (kind != JOB_KIND_GATHER)) { return 0; }
    return sim_prac_step(sim, p, role_index(kind));
}

static uint32_t flats_slip16(const sim_t *sim, int p)
{
    return PRAC_SLIP16[flats_step(sim, p)];
}

uint16_t sim_role_kinds(uint16_t roles)
{
    uint16_t kinds = 0u;
    int      i;

    if (roles == 0u) { return (uint16_t)((1u << (unsigned)JOB_KIND_COUNT) - 1u); }
    for (i = 0; i < SIM_ROLE_N; ++i) {
        if ((roles & (uint16_t)(1u << (unsigned)i)) != 0u) {
            kinds = (uint16_t)(kinds | SIM_ROLES[i].kinds);
        }
    }
    return kinds;
}

int sim_pawn_takes(const pawn_t *pw, int kind)
{
    return (sim_role_kinds(pw->roles) & KIND_BIT(kind)) != 0u;
}

uint16_t sim_roles_all(void)
{
    return (uint16_t)((1u << (unsigned)SIM_ROLE_N) - 1u);
}

uint16_t sim_role_of(int kind)
{
    int i;

    for (i = 0; i < SIM_ROLE_N; ++i) {
        if ((SIM_ROLES[i].kinds & KIND_BIT(kind)) != 0u) {
            return (uint16_t)(1u << (unsigned)i);
        }
    }
    return 0u;
}

/* One pawn woken on `tile`, able for every kind of work, as the colony always
 * began; only pawn 0 -- the leader-to-be -- is joined, the rest wake as
 * strangers. */
static void init_pawn(sim_t *sim, world_t *world, int n, int32_t tile)
{
    pawn_t *pw = &sim->pawn[n];

    pw->tile       = tile;
    /* A pawn that has not moved came from where it stands (item 6). */
    pw->prev_tile  = tile;
    pw->stood_tile = tile;
    pw->wake_tile  = tile;
    pw->move_span  = 0u;
    pw->walk_phase = 0u;
    pw->slide_left = 0u;
    pw->alive      = 1u;
    pw->job        = -1;
    pw->roles      = sim_roles_all();
    pw->belief     = (uint8_t)SIM_BELIEF_FULL;
    pw->joined     = (n == 0) ? 1u : 0u;
    pw->carry_kind = (uint8_t)ITEM_NONE;
    pw->need[NEED_HUNGER] = (uint16_t)SIM_WAKE_HUNGER;
    pw->need[NEED_WARMTH] = (uint16_t)SIM_WAKE_WARMTH;
    pw->need[NEED_REST]   = (uint16_t)SIM_WAKE_REST;
    pw->need[NEED_THIRST] = (uint16_t)SIM_WAKE_THIRST;
    pw->need_tile  = -1;
    pw->sfire_tile = -1;
    pw->id         = chron_alloc_id();
    world->kind[tile] = (uint8_t)K_FLOOR;
}

bool sim_init(sim_t *sim, world_t *world, const char *chron_path)
{
    int idx;
    int n = 0;

    (void)memset(sim, 0, sizeof *sim);
    sim->chron_path = chron_path;
    /* A run lands in the island's mildest season. */
    sim->year_day0 = sim_season_landing_day(&world->site);

    /* The simulation's stream. Seeded from the same world seed as worldgen but
     * on a DIFFERENT PCG sequence, so the two never share draws: worldgen
     * takes sequence 54 (worldgen.c:186). Same seed in, same grades out --
     * variance is within a run across jobs, never across runs. */
    rng_seed(&sim->grade_rng, (uint64_t)world->seed, 79uLL);
    /* Sequence 101. worldgen is 54 and grades are 79; a third consumer gets a
     * third stream so none of them can shift another's draws. */
    for (idx = 0; idx < SIM_MAX_JOBS; ++idx) { sim->job[idx].owner = -1; }
    /* No pole. The memset above gives tile 0, which is a real tile; -1 is
     * the "nowhere" every other tile field in here uses. */
    sim->pole.tile = -1;
    sim->fire.tile = -1;

    /* THE TIDE STARTS WHERE THIS SITE'S STARTS. A run that wakes after cycle
     * 0's high water has had the spring that never counts for the goal: the
     * goal is still the next one, not the one after. */
    tide_init(world);
    if (world->tide.phase >= site_half_ticks(&world->site)) { sim->spring_highs = 1u; }

    /* Pawns come from the world's K_PAWN tiles: first in the order worldgen
     * woke them (leader first), then any others in index order, so pawn ids
     * are a function of the world rather than of discovery order. Each tile
     * becomes floor as it is taken, so none is taken twice. */
    {
        int k;

        for (k = 0; (k < (int)world->spawn_n) && (n < SIM_MAX_PAWNS); ++k) {
            int32_t t = world->spawn[k];

            if ((t < 0) || (t >= WORLD_CELLS))            { continue; }
            if (world->kind[t] != (uint8_t)K_PAWN)        { continue; }
            init_pawn(sim, world, n, t);
            n++;
        }
    }
    for (idx = 0; (idx < WORLD_CELLS) && (n < SIM_MAX_PAWNS); ++idx) {
        if (world->kind[idx] == (uint8_t)K_PAWN) {
            init_pawn(sim, world, n, (int32_t)idx);
            n++;
        }
    }
    sim->pawn_n = n;
    /* NOBODY IS THE PLAYER UNTIL SOMEBODY SAYS SO. The headless scenario never
     * calls sim_set_leader, so every leader branch stays unreached and the
     * determinism hashes do not move. */
    sim->leader      = -1;
    sim->leader_dcol = 0;
    sim->leader_drow = 0;
    sim->leader_tap_dcol = 0;
    sim->leader_tap_drow = 0;
    sim->leader_prev_dcol = 0;
    sim->leader_prev_drow = 0;
    sim->leader_dirs_prev = 0u;
    sim->leader_step_latched = 0u;
    /* THE LEADER FACES SOUTH BEFORE WALKING ANYWHERE. Zero would mean facing
     * NOTHING, and `sim_leader_faced_tile` would return his own tile -- so the
     * first menu opened would offer verbs for the ground under his feet. South
     * because that is the pose the sprite is drawn in. */
    sim->leader_face_dcol = 0;
    sim->leader_face_drow = 1;
    sim->camp.centre = -1;
    sim->camp.state  = (uint8_t)CAMP_NONE;

    /* The world no longer stores where pawns are -- the sim does. Leaving
     * K_PAWN tiles behind would make them solid to the pathfinder and draw
     * them twice, once where they started and once where they are. */
    for (idx = 0; idx < WORLD_CELLS; ++idx) {
        if (world->kind[idx] == (uint8_t)K_PAWN) { world->kind[idx] = (uint8_t)K_FLOOR; }
    }
    /* EVERYONE LOOKS AROUND WHERE THEY WOKE, BEFORE THE FIRST TICK.
     *
     * The opening view is revealed here, not in `worldgen_build`. The generator runs
     * before this function, so there are no pawn indices yet and nobody to attribute
     * the knowledge to. Knowledge without a knower belongs to the record, and a
     * colony that wakes with its wake patch already written down cannot lose it.
     *
     * So the reveal happens HERE, once identities exist, and each person's first
     * sight of the island is their own. It is the same radius through the same path
     * `move_pawns` uses, so the opening view and every later one are still one
     * statement. Strangers get theirs too and keep it to themselves until they are
     * rallied. */
    for (idx = 0; idx < sim->pawn_n; ++idx) {
        int32_t at = sim->pawn[idx].tile;

        if (sim->pawn[idx].alive == 0u)      { continue; }
        if ((at < 0) || (at >= WORLD_CELLS)) { continue; }
        vis_set_member(world->vis, idx, sim->pawn[idx].joined != 0u);
        world_observe(world, idx, (int)at, world_sight_radius(world, (int)at),
                      TW_ROUTE_DIRECT);
    }
    return n > 0;
}

/* A NEWCOMER WAKES AS THE FOUNDERS' WAKERS DID: a stranger, needs as at
 * waking, its own first look around kept to itself until it is rallied. */
int sim_wake_pawn(sim_t *sim, world_t *world, int32_t tile)
{
    int n = sim->pawn_n;

    if ((n <= 0) || (n >= SIM_MAX_PAWNS))  { return -1; }
    if ((tile < 0) || (tile >= WORLD_CELLS)) { return -1; }
    (void)memset(&sim->pawn[n], 0, sizeof sim->pawn[n]);
    init_pawn(sim, world, n, tile);
    sim->pawn_n = n + 1;
    vis_set_member(world->vis, n, false);
    world_observe(world, n, (int)tile, world_sight_radius(world, (int)tile),
                  TW_ROUTE_DIRECT);
    return n;
}

void sim_add_job(sim_t *sim, int32_t tile)
{
    int i;

    for (i = 0; i < SIM_MAX_JOBS; ++i) {
        if (sim->job[i].state == (uint8_t)JOB_FREE) {
            sim->job[i].tile = tile;
            sim->job[i].state = (uint8_t)JOB_OPEN;
            sim->job[i].owner = -1;
            /* EVERY FIELD OF A RECYCLED SLOT IS SET, and `kind` and `was_blocked` were not.
             * No site that FREES a job resets `kind`, so a slot that carried a haul job and
             * came back here would be a MINING designation still labelled JOB_KIND_HAUL, and
             * `has_haul_for` would match it against a vein tile.
             *
             * The gap is structural; whether it is reachable is not established (a probe of
             * 6,000 ticks with re-designation every 500 found no such slot, because both
             * creators scan from index 0 and the orderings did not interleave).
             *
             * Set anyway: the cost is two stores and the alternative is an invariant that
             * holds by luck. The haul creator already sets both explicitly. */
            sim->job[i].kind        = (uint8_t)JOB_KIND_MINE;
            sim->job[i].was_blocked = 0u;
            sim->job[i].item        = (uint8_t)ITEM_NONE;
            return;
        }
    }
}

void sim_add_job_kind(sim_t *sim, int32_t tile, uint8_t kind)
{
    int i;

    for (i = 0; i < SIM_MAX_JOBS; ++i) {
        if (sim->job[i].state != (uint8_t)JOB_FREE) { continue; }
        sim_add_job(sim, tile);
        sim->job[i].kind = kind;
        return;
    }
}

/* Where a pawn stands to mine a tile: the first walkable neighbour in the
 * fixed N, E, S, W order. Fixed for the same reason A* expands in a fixed
 * order. */
/* A PLACE TO STAND THAT THE ASKER CAN ACTUALLY GET TO.
 *
 * It used to return the first walkable neighbour in N/E/S/W order without asking
 * whose question it was. The caller then tested `conn_reachable` against the tile
 * THIS FUNCTION HAPPENED TO PICK, so a vein with several walkable neighbours was
 * refused whenever the first one in the order sat in a different component, even
 * with the asker standing on one of the others.
 *
 * Measured, seed 1234, tick 0, vein 3774 (col 30 row 39):
 *
 *   N  tile 3678  walkable=1 reachable=0   <-- what it returned
 *   E  tile 3775  walkable=1 reachable=1
 *   S  tile 3870  walkable=1 reachable=1
 *   W  tile 3773  walkable=0 reachable=0
 *
 * Three walkable neighbours, two reachable, and it picked the one that was not.
 * The player could stand at col 31 row 39, face west, and be told "HE CANNOT
 * REACH IT" while touching the vein.
 *
 * The refusal is invisible when correct and visible only when wrong: an honestly
 * unreachable vein has no walkable neighbour at all, so it cannot be faced from
 * walkable ground and the player never sees its message.
 *
 * The fix serves the colony too: `step_mine` asks the same question, so a pawn
 * was refused a vein it could work whenever the first neighbour sat across water.
 * Fixing only the player's path would have left two nearly identical
 * reachability tests free to drift.
 *
 * Order is still N, E, S, W and still total. The reachable pass runs first, the
 * plain pass is the fallback, and both walk the same fixed order, so the result
 * is a pure function of the world and the asker.
 *
 * The fallback is not dead code: when nothing adjacent is reachable it returns a
 * walkable-but-disconnected tile, and the caller's own `conn_reachable` test then
 * refuses the job. That is the honest refusal, and it stays invisible to the
 * player. */
static int adjacent_stand(const world_t *world, int32_t tile, int32_t from)
{
    int idx = (int)tile;
    int row = idx / WORLD_W;
    int col = idx % WORLD_W;
    int nbr[4];
    int n;

    nbr[0] = (row > 0) ? (idx - WORLD_W) : -1;
    nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1) : -1;
    nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
    nbr[3] = (col > 0) ? (idx - 1) : -1;

    /* ALREADY BESIDE IT: work from here. Without this a leader facing a tile
     * from its west side walked round to its north before starting. */
    for (n = 0; n < 4; ++n) {
        if ((nbr[n] == (int)from) && conn_walkable(world, nbr[n])) { return nbr[n]; }
    }
    for (n = 0; n < 4; ++n) {
        if ((nbr[n] < 0) || !conn_walkable(world, nbr[n])) { continue; }
        if (conn_reachable((int)from, nbr[n]))             { return nbr[n]; }
    }
    for (n = 0; n < 4; ++n) {
        if ((nbr[n] >= 0) && conn_walkable(world, nbr[n])) { return nbr[n]; }
    }
    return -1;
}

/* WORK THAT LIES IN THE FLATS: today a vein; whatever the flats yield later
 * goes through here too. */
static int is_flats_work(const world_t *world, int32_t tile)
{
    return (world->kind[tile] == (uint8_t)K_VEIN) &&
           (world_band(world, (int)tile) < (uint16_t)world->site.tide_bands);
}

/* A COLONIST WORKS THE FLATS FROM THE FLATS SIDE: the lowest dry neighbour it
 * can reach, not the dry bank, so the flood reaches the people doing the
 * work and their instinct to retreat is what saves them. Ties keep the tile
 * it stands on, then N, E, S, W. With no dry reachable neighbour it falls
 * back to adjacent_stand, whose honest refusals stay as they were. */
static int flats_stand(const world_t *world, int32_t tile, int32_t from)
{
    int idx = (int)tile;
    int row = idx / WORLD_W;
    int col = idx % WORLD_W;
    int nbr[4];
    int best = -1;
    int n;

    nbr[0] = (row > 0) ? (idx - WORLD_W) : -1;
    nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1) : -1;
    nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
    nbr[3] = (col > 0) ? (idx - 1) : -1;
    for (n = 0; n < 4; ++n) {
        if ((nbr[n] < 0) || !conn_walkable(world, nbr[n]))              { continue; }
        if (world_water_state(world, nbr[n]) != WATER_DRY)              { continue; }
        if (!conn_reachable((int)from, nbr[n]))                          { continue; }
        if ((best < 0) || (world->height[nbr[n]] < world->height[best]) ||
            ((world->height[nbr[n]] == world->height[best]) && (nbr[n] == (int)from))) {
            best = nbr[n];
        }
    }
    return (best >= 0) ? best : adjacent_stand(world, tile, from);
}

/* Where colonist `p` stands to work `tile`. The leader works from where he
 * faces it, so only the colony takes the flats side. */
static int work_stand(const sim_t *sim, const world_t *world, int32_t tile, int p)
{
    int32_t from = sim->pawn[p].tile;

    if ((p != sim->leader) &&
        (is_flats_work(world, tile) || (world->prop[tile] == (uint8_t)PROP_COCKLES))) {
        return flats_stand(world, tile, from);
    }
    return adjacent_stand(world, tile, from);
}

/* HOW MANY TIMES LONGER A BLOW TAKES HERE AND NOW, 1 by day. Rounded UP,
 * because a scale that rounded down to 1 would make night free. */
static uint32_t work_night_scale(const sim_t *sim, const world_t *world,
                                 int p, uint8_t kind, int32_t tile)
{
    unsigned rate = sim_night_rate_16(
        (p == sim->leader) ? sim_leader_night_work(sim, world, kind, tile)
                           : sim_night_work(sim, world, kind, tile));

    if (rate >= 16u) { return 1u; }
    if (rate == 0u)  { return 16u; }
    return (16u + rate - 1u) / rate;
}

/* Ticks between blows: work is slow enough to take a real slice of a tide
 * cycle, and the progress bar shows it moving. */
/* AND IT CARRIES THE NIGHT RATE. Work that continues after dark continues
 * SLOWLY -- at the fire because 19 lux at 40 cm is a familiar thing in your hands
 * and nothing more, away from it because moonlight is a hundred times less than
 * that again. The interval is the reciprocal of the rate, so a rate of 10/16
 * makes every blow take 16/10 as long. */
static uint32_t work_every(const sim_t *sim, const world_t *world, int p,
                           uint8_t kind, int32_t tile)
{
    uint32_t every = work_night_scale(sim, world, p, kind, tile);

    if (kind == (uint8_t)JOB_KIND_QUARRY) { return every * SIM_ROCK_BLOW_EVERY; }
    if (kind == (uint8_t)JOB_KIND_DIG)    { return every * SIM_VEIN_BLOW_EVERY; }
    if (kind == (uint8_t)JOB_KIND_CHOP)   { return every * SIM_CHOP_BLOW_EVERY; }
    if (kind == (uint8_t)JOB_KIND_CUT)    { return every * SIM_CUT_BLOW_EVERY; }
    if (kind == (uint8_t)JOB_KIND_RAKE)   { return every * SIM_RAKE_BLOW_EVERY; }
    if (kind == (uint8_t)JOB_KIND_GATHER) { return every * SIM_GATHER_BLOW_EVERY; }
    if (kind == (uint8_t)JOB_KIND_RAISE)  { return every * SIM_POLE_BLOW_EVERY; }
    return every;
}

static unsigned work_blows(uint8_t kind);

/* Blows the job takes THIS pawn: practice takes some off, rounded up so a
 * struck job never takes none. */
static unsigned pawn_blows(const sim_t *sim, int p, uint8_t kind)
{
    uint32_t b = (uint32_t)work_blows(kind);

    b = ((b * prac_pct(sim, p, (int)kind)) + 99u) / 100u;
    return (unsigned)b;
}

/* Blows a job takes; 0 for kinds that are not struck (build counts the camp). */
static unsigned work_blows(uint8_t kind)
{
    if (kind == (uint8_t)JOB_KIND_QUARRY) { return SIM_ROCK_WORK; }
    if (kind == (uint8_t)JOB_KIND_DIG)    { return (unsigned)SIM_MINE_WORK; }
    if (kind == (uint8_t)JOB_KIND_CHOP)   { return SIM_CHOP_WORK; }
    if (kind == (uint8_t)JOB_KIND_CUT)    { return SIM_CUT_WORK; }
    if (kind == (uint8_t)JOB_KIND_RAKE)   { return SIM_RAKE_WORK; }
    if (kind == (uint8_t)JOB_KIND_GATHER) { return SIM_GATHER_WORK; }
    if (kind == (uint8_t)JOB_KIND_RAISE)  { return SIM_POLE_WORK; }
    return 0u;
}

static int manhattan_cost(int32_t a, int32_t b)
{
    int ax = (int)a % WORLD_W;
    int ay = (int)a / WORLD_W;
    int bx = (int)b % WORLD_W;
    int by = (int)b / WORLD_W;
    int dx = (ax > bx) ? (ax - bx) : (bx - ax);
    int dy = (ay > by) ? (ay - by) : (by - ay);

    return dx + dy;
}

/* Cheapest open job by manhattan distance, ties broken by LOWER JOB ID.
 * `ignore_taken` asks what the pawn WOULD have picked with no competition --
 * that is how contention is detected rather than inferred. */
/* Only work the pawn can walk to is a candidate: a pawn across water from a
 * job would otherwise take it, block it, and take it again on every reopen.
 * The test is conn's labels only (no A*), and runs only for a job that would
 * beat the best so far. */
/* ROCK IS THE LAST RESORT: hard rock is slow, so any open tree, vein or
 * build job outranks it whatever the distance, and rock is taken only when
 * nothing else is open. Within a tier the nearest wins, as before. */
static int job_tier(const sim_t *sim, const world_t *world, int j)
{
    return ((sim->job[j].kind == (uint8_t)JOB_KIND_MINE) &&
            (world->kind[sim->job[j].tile] == (uint8_t)K_WALL)) ? 1 : 0;
}

/* Set by assign_jobs for its own turn: the way home at the next waterline
 * while a step up is near (flats_gate), else NULL. */
static const uint8_t *g_flats_gate;

/* Set by assign_jobs for its own turn: the store holds days' food already, so
 * no one is sent out on the round (food_full). */
static int g_food_full;

/* THE STORE IS FULL ENOUGH for SIM_FOOD_DAYS_FULL days of everyone living.
 * Counts what is stocked -- what the colony eats from -- not loose piles or
 * what is still in somebody's hands on the way home. */
static int food_full(const sim_t *sim, const world_t *world)
{
    uint32_t mouths = 0u;
    uint32_t food;
    int      p;

    for (p = 0; p < sim->pawn_n; ++p) {
        if ((sim->pawn[p].alive != 0u) && (sim->pawn[p].joined != 0u)) { mouths++; }
    }
    if (mouths == 0u) { return 0; }
    food = sim_colony_stock(sim, world, ITEM_COCKLES) +
           sim_colony_stock(sim, world, ITEM_SAMPHIRE);
    return (food >= (mouths * SIM_FOOD_PER_DAY * SIM_FOOD_DAYS_FULL)) ? 1 : 0;
}

static int is_food_work(uint8_t kind)
{
    return (kind == (uint8_t)JOB_KIND_RAKE) || (kind == (uint8_t)JOB_KIND_GATHER);
}

/* Clay and reeds lie below the spring high, so their work is what the tide
 * can cut off. */
static int is_shore_work(const sim_t *sim, const world_t *world, int j)
{
    uint8_t kind = sim->job[j].kind;

    /* Raising the pole is shore work by definition -- the pole stands
     * where the water covers it, so the way-home gate has to hold for it. */
    return (kind == (uint8_t)JOB_KIND_DIG) || (kind == (uint8_t)JOB_KIND_CUT) ||
           (kind == (uint8_t)JOB_KIND_RAKE) || (kind == (uint8_t)JOB_KIND_GATHER) ||
           (kind == (uint8_t)JOB_KIND_RAISE) ||
           ((kind == (uint8_t)JOB_KIND_MINE) &&
            (world->kind[sim->job[j].tile] == (uint8_t)K_VEIN));
}

/* WILL THE NIGHT LET THIS COLONIST TAKE THIS JOB?
 *
 * Four refusals, in the order they cost least to ask:
 *   - THE SLEEP. Between onset and waking the colony is asleep and takes no
 *     work at all. The LEADER is not covered by this -- `sim_player_job` is the
 *     player's own hands, and the player may always choose to work at night.
 *   - THE KIND. Tier C is closed whatever the moon (`sim_night_work`).
 *   - THE RANGE. Grantham's gleaners in the rough season stay closer to camp,
 *     so the colony will not work further than `SIM_NIGHT_REACH` from the fire.
 *   - THE COMPANY. They are reluctant to glean alone, so unless
 *     `SIM_NIGHT_COMPANY_N` of them are free, nobody goes. */
static int night_refuses_at(const sim_t *sim, const world_t *world, int pawn_id,
                            uint8_t kind, int32_t tile, int stand)
{
    night_work_t r;
    int32_t      fire;

    if (sim_is_night(sim) == 0)          { return 0; }
    if (pawn_id == sim->leader)          { return 0; }
    if (sim_is_sleeping_hours(sim) != 0) { return 1; }
    r = sim_night_work(sim, world, kind, tile);
    if (sim_night_closed(r) != 0)        { return 1; }
    if (r != NIGHT_WORK_MOON)            { return 0; }
    if (night_company(sim) == 0)         { return 1; }
    fire = sim_fire_tile(sim);
    if ((fire < 0) && sim_hearth_lit(sim)) { fire = sim->camp.centre; }
    if ((fire >= 0) && (stand >= 0) &&
        (chebyshev((int32_t)stand, fire) > SIM_NIGHT_REACH)) { return 1; }
    return 0;
}

static int night_refuses(const sim_t *sim, const world_t *world, int pawn_id,
                         int j, int stand)
{
    return night_refuses_at(sim, world, pawn_id, sim->job[j].kind,
                            sim->job[j].tile, stand);
}

/* NIGHT CARRYING IS TIER B LIKE THE REST: a load is not fetched
 * after dark from where `night_refuses_at` would not send a rake -- no moon,
 * unknown ground, no company, past the reach -- nor from ground the coming
 * step cuts off (`g_flats_gate`, as shore work). Asked of the tile the load
 * lies on, which is the job's tile and where the carrier stands to take it.
 * By day nothing here applies. */
static int night_carry_refused(const sim_t *sim, const world_t *world, int p,
                               uint8_t kind, int tile)
{
    if (sim_is_night(sim) == 0) { return 0; }
    if (night_refuses_at(sim, world, p, kind, (int32_t)tile, tile) != 0) { return 1; }
    return ((g_flats_gate != NULL) && (g_flats_gate[tile] == 0u)) ? 1 : 0;
}

static int best_job_for(const sim_t *sim, const world_t *world, int pawn_id,
                        int ignore_taken)
{
    int     best = -1;
    int     best_cost = COST_MAX;
    int     best_tier = 2;
    int32_t  from  = sim->pawn[pawn_id].tile;
    uint16_t takes = sim_role_kinds(sim->pawn[pawn_id].roles);
    int      j;

    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        int cost;
        int tier;
        int stand;
        int state = (int)sim->job[j].state;
        int kind  = (int)sim->job[j].kind;

        if (state == JOB_FREE)    { continue; }
        if (state == JOB_BLOCKED) { continue; }
        if ((takes & KIND_BIT(kind)) == 0u) { continue; }   /* not this pawn's work */
        if ((state == JOB_TAKEN) && (ignore_taken == 0)) { continue; }
        /* Carrying work is handed out by try_haul/try_supply, never here. */
        if ((state == JOB_OPEN) &&
            ((kind == JOB_KIND_HAUL) || (kind == JOB_KIND_SUPPLY))) { continue; }
        tier = job_tier(sim, world, j);
        if (tier > best_tier) { continue; }
        cost = manhattan_cost(from, sim->job[j].tile);
        if ((tier == best_tier) && (cost >= best_cost)) { continue; }
        stand = work_stand(sim, world, sim->job[j].tile, pawn_id);
        if ((stand < 0) || !conn_reachable((int)from, stand)) { continue; }
        /* Not sent out to work where the coming step would cut them off. */
        if ((g_flats_gate != NULL) && (g_flats_gate[stand] == 0u) &&
            is_shore_work(sim, world, j)) { continue; }
        /* Nor out on the round while the store is full: the mark stands and
         * the job stays open, waiting for the stores to come down. */
        if ((g_food_full != 0) && is_food_work(sim->job[j].kind)) { continue; }
        /* AND NOT AT ALL IF THE NIGHT HAS CLOSED THIS WORK,
         * nor out of the firelight without company and within reach of it.
         * The mark STANDS -- a job the dark refuses is still a job the morning
         * takes, which is the same disposition the full store gets. */
        if (night_refuses(sim, world, pawn_id, j, stand) != 0) { continue; }
        best_cost = cost;
        best_tier = tier;
        best = j;
    }
    return best;
}

/* THE COLONY STILL COUNTS WHAT IT CANNOT REACH. Open work nearer to `p` than
 * anything it can reach, and unreachable from where it stands, is marked
 * BLOCKED here -- the state it used to reach only after the pawn took the job
 * and failed at it, a wasted assignment cycle each time. The job carries
 * was_blocked, so the chronicle still hears PERSEVERED or ABANDONED. */
static void block_unreachable(sim_t *sim, const world_t *world, int p)
{
    int32_t from  = sim->pawn[p].tile;
    int     reach = best_job_for(sim, world, p, 0);
    int     limit = (reach >= 0) ? manhattan_cost(from, sim->job[reach].tile) : COST_MAX;
    int     j;

    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        int kind  = (int)sim->job[j].kind;
        int stand;

        if (sim->job[j].state != (uint8_t)JOB_OPEN)                   { continue; }
        if ((kind == JOB_KIND_HAUL) || (kind == JOB_KIND_SUPPLY))     { continue; }
        if (sim_pawn_takes(&sim->pawn[p], kind) == 0)                 { continue; }
        if (manhattan_cost(from, sim->job[j].tile) >= limit)          { continue; }
        stand = work_stand(sim, world, sim->job[j].tile, p);
        if ((stand >= 0) && conn_reachable((int)from, stand))         { continue; }
        sim->job[j].state       = (uint8_t)JOB_BLOCKED;
        sim->job[j].owner       = -1;
        sim->job[j].was_blocked = 1u;
        sim->blocked++;
    }
}

/* Blocked work gets another chance whenever the world may have changed shape:
 * a tide sweep, or any chop, mine or build finishing. best_job_for's
 * reachability test keeps a reopened job from being grabbed by a pawn that
 * still cannot reach it. */
static void reopen_blocked(sim_t *sim)
{
    int k;

    for (k = 0; k < SIM_MAX_JOBS; ++k) {
        if (sim->job[k].state == (uint8_t)JOB_BLOCKED) {
            sim->job[k].state = (uint8_t)JOB_OPEN;
            sim->reopened++;
        }
    }
}

/* Arbitration. Pawns are considered in ascending id order, which is the whole
 * tie-break: when two pawns want the same job, the lower id takes it and the
 * other re-picks. Deterministic, and the losing pawn is counted rather than
 * silently rerouted. */
/* A tile holding ore that is NOT itself a stockpile. Hauling from a stockpile
 * would be a pawn carrying ore in a circle for ever, which is the shape of a
 * bug that looks like activity. */
static int is_loose_pile(const world_t *world, int idx)
{
    return (world_items_all(world, idx) != 0u) &&
           (world->desig[idx] != DESIG_STOCK);
}

/* The first kind lying on a tile, in ITEM_* order, or ITEM_NONE. */
static int first_item_kind(const world_t *world, int idx)
{
    int k;

    for (k = ITEM_NONE + 1; k < ITEM_KINDS; ++k) {
        if (world_items(world, idx, k) != 0u) { return k; }
    }
    return ITEM_NONE;
}

/* A loose pile holding `kind`, or any kind when `kind` is ITEM_NONE. */
static int is_pile_of(const world_t *world, int idx, int kind)
{
    if (!is_loose_pile(world, idx)) { return 0; }
    if (kind == ITEM_NONE)          { return 1; }
    return world_items(world, idx, kind) != 0u;
}

/* What a stockpile tile holds, all kinds together. */
static uint32_t stock_load(const world_t *world, int idx)
{
    return world_items_all(world, idx);
}

/* Adds `n` of `kind` to a tile, clamped at WORLD_ORE_MAX. */
static void drop_items(sim_t *sim, world_t *world, int idx, int kind, uint32_t n)
{
    uint8_t *layer = world_item_layer(world, kind);
    uint32_t sum;

    if (layer == NULL) { return; }
    sum = (uint32_t)layer[idx] + n;
    if (sum > WORLD_ORE_MAX) {
        layer[idx] = (uint8_t)WORLD_ORE_MAX;
        sim->ore_saturated++;
    } else {
        layer[idx] = (uint8_t)sum;
    }
}

static int pile_claimed(const sim_t *sim, int idx)
{
    int j;

    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        if (sim->job[j].state == (uint8_t)JOB_FREE)     { continue; }
        if (sim->job[j].kind != (uint8_t)JOB_KIND_HAUL) { continue; }
        if ((int)sim->job[j].tile == idx)               { return 1; }
    }
    return 0;
}

/* NEAREST, by the same manhattan measure best_job_for uses for mining.
 * One linear pass over the grid; there is no pile index and adding one would
 * be a structure to maintain for a scan that costs 9216 comparisons on the
 * ticks a hauler actually needs work. */
/* LOW PILES FIRST: a pile on ground the coming high will flood is taken
 * before any pile the sea can't reach, nearest first within each. */
static int nearest_loose_pile(const sim_t *sim, const world_t *world, int p, int from,
                              int kind)
{
    uint16_t high   = (uint16_t)tide_next_high(world);
    int      best   = -1;
    int      best_d = COST_MAX;
    int      best_low = 0;
    int      idx;

    for (idx = 0; idx < WORLD_CELLS; ++idx) {
        int d;
        int low;

        if (!is_pile_of(world, idx, kind))     { continue; }
        if (pile_claimed(sim, idx))            { continue; }
        if (!conn_reachable(from, idx))        { continue; }
        if (night_carry_refused(sim, world, p, (uint8_t)JOB_KIND_HAUL, idx) != 0) { continue; }
        low = (world_band(world, idx) < high) ? 1 : 0;
        if (low < best_low)                    { continue; }
        d = manhattan_cost((int32_t)from, (int32_t)idx);
        if ((low > best_low) || (d < best_d)) { best_d = d; best = idx; best_low = low; }
    }
    return best;
}

/* A stockpile tile with room. `room` false means the stockpile is FULL, which
 * is what switches hauling off and strands a carrying hauler. */
static int nearest_stock(const world_t *world, int from, int need_room)
{
    int best = -1;
    int best_d = COST_MAX;
    int idx;

    for (idx = 0; idx < WORLD_CELLS; ++idx) {
        int d;

        if (world->desig[idx] != DESIG_STOCK)                    { continue; }
        if ((need_room != 0) &&
            (stock_load(world, idx) >= SIM_STOCK_PER_TILE))      { continue; }
        if (!conn_reachable(from, idx))                          { continue; }
        d = manhattan_cost((int32_t)from, (int32_t)idx);
        if (d < best_d) { best_d = d; best = idx; }
    }
    return best;
}

/* GIVE A JOBLESS PAWN A HAUL JOB, if it is a Hauler and there is anywhere for
 * the ore to go.
 *
 * Hauling exists when there is somewhere to put things down. No stockpile, or
 * every stockpile tile full, and no haul job is created -- the pawn simply has no
 * work, and the idle supplier will pick it up like any other jobless pawn. */
static void try_haul(sim_t *sim, const world_t *world, int p)
{
    int pile;
    int j;

    if (sim_pawn_takes(&sim->pawn[p], JOB_KIND_HAUL) == 0)  { return; }
    if (nearest_stock(world, (int)sim->pawn[p].tile, 1) < 0) { return; }

    pile = nearest_loose_pile(sim, world, p, (int)sim->pawn[p].tile,
                              (sim->pawn[p].carry > 0u)
                                  ? (int)sim->pawn[p].carry_kind : ITEM_NONE);
    if (pile < 0) {
        /* A part load with nothing left to add to it goes
         * to the stockpile rather than riding around in a jobless hand. */
        if (sim->pawn[p].carry > 0u) {
            sim->pawn[p].haul_state = (uint8_t)HAUL_TO_STOCK;
        }
        return;
    }

    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        if (sim->job[j].state != (uint8_t)JOB_FREE) { continue; }
        sim->job[j].tile        = (int32_t)pile;
        sim->job[j].state       = (uint8_t)JOB_TAKEN;
        sim->job[j].kind        = (uint8_t)JOB_KIND_HAUL;
        sim->job[j].item        = (uint8_t)ITEM_NONE;
        sim->job[j].was_blocked = 0u;
        sim->job[j].owner       = (int16_t)p;
        sim->pawn[p].job        = (int16_t)j;
        sim->pawn[p].path.len   = 0;
        sim->pawn[p].step       = 0;
        return;
    }
}

/* THE YIELD RECORD. Split out for the complexity limit; assign_jobs hit 27
 * against a threshold of 25 once hauling added a second assignment path.
 * Nothing about the rule changed. */
static void record_yield(sim_t *sim, int p, int wanted)
{
        /* First choice already belonged to a lower-id pawn. THIS is the
         * observable that proves arbitration was contended, and it was measured
         * 230 times a run before it was ever recorded. */
        sim->contention++;
        /* NOT every yield. 693 in 4000 ticks is a WORK UNIT, and recording
         * it made EV_YIELDED 87% of the ledger -- worse than the 75% of
         * blocked events it replaced. Record state changes a player would
         * narrate, not work units.
         *
         * The narratable thing is a PATTERN between two pawns. First yield
         * of a pair is the relationship forming; every tenth after that is
         * it deepening. Bounded by pairs rather than by events. */
        {
            int win = (int)sim->job[wanted].owner;

            if ((win >= 0) && (win < SIM_MAX_PAWNS)) {
                uint16_t n = sim->yields[p][win];

                sim->yields[p][win] = (uint16_t)(n + 1u);
                /* TWICE per pair, ever: once when it starts, once when it
                 * is established. "Every tenth" was still 44% of the
                 * ledger -- a work unit on a longer stride is still a work
                 * unit. Bounded at two events per pair rather than at a
                 * rate. */
                if ((n == 0u) || (n == 24u)) {
                    emit_pair(sim, (uint8_t)EV_YIELDED, p, win,
                              sim->job[wanted].tile);
                }
            }
        }
}

static const uint8_t *flats_gate(const sim_t *sim, const world_t *world);
static void ensure_raise_jobs(sim_t *sim);

static void assign_jobs(sim_t *sim, const world_t *world)
{
    int p;

    ensure_build_jobs(sim);
    ensure_raise_jobs(sim);
    g_flats_gate = flats_gate(sim, world);
    g_food_full  = food_full(sim, world);

    for (p = 0; p < SIM_MAX_PAWNS; ++p) {
        int wanted;
        int actual;

        if (sim->pawn[p].alive == 0u) { continue; }
        /* THE LEADER TAKES NO ASSIGNED WORK. The leader is never handed jobs
         * automatically from the job system: the player decides what he does.
         *
         * It is a SKIP rather than a role change, so his `roles` stay as they are and
         * nothing has to be put back if leadership ever passes to somebody else
         * (succession is unbuilt). There is no handing control back: the camera is only
         * ever on the leader.
         *
         * This does not mean the leader does not work. He is never handed work
         * AUTOMATICALLY; the player walks up to a resource and presses A, which routes
         * through `sim_player_job` and not through here. */
        if (p == sim->leader)         { continue; }
        if (sim->pawn[p].joined == 0u) { continue; }   /* strangers: no work */
        if (sim->pawn[p].homeward != 0u) { continue; } /* heading home on the tide */
        if (sim->pawn[p].need_act != (uint8_t)NEED_ACT_NONE) { continue; } /* eating, warming, sleeping */
        if (sim->pawn[p].job >= 0)    { continue; }
        /* A HAULER CARRYING ORE IS NOT AVAILABLE FOR WORK. It is walking to a
         * stockpile or waiting at one, and both are business rather than
         * idleness. Checked before the role gates because it is true whatever
         * the pawn's tags say. */
        /* Committed to the stockpile: no new work. Carrying and NOT committed
         * is still available for another pile, so this tests
         * haul_state and deliberately not `carry`. */
        if (sim->pawn[p].haul_state != (uint8_t)HAUL_NONE) { continue; }
        /* AND NOBODY IS GIVEN ANYTHING NEW WHILE THE COLONY SLEEPS.
         * Hauling and supplying are handed out below rather than by
         * `best_job_for`, so the sleep has to be refused here as well or the
         * night would stop the digging and leave the carrying running. The
         * LEADER is untouched: the player may always choose to work at night. */
        if ((p != sim->leader) && (sim_is_sleeping_hours(sim) != 0)) { continue; }

        /* THE FIRE BEFORE THE CAMP: it is what keeps them alive tonight. */
        if (try_feed_fire(sim, world, p) != 0) { continue; }

        /* THE CAMP FIRST. A hauler with empty hands fetches for the blueprint
         * before it takes labour, or a designation backlog starves the camp.
         * try_supply sends only as many as the outstanding need covers, so
         * the rest still work. */
        if (try_supply(sim, world, p) != 0) { continue; }

        /* A COLONIST WITH NO ROLE IS A GENERAL HAND: it takes any
         * designated job in the queue. Roles narrow it to their work, which
         * best_job_for and the carrying paths ask sim_pawn_takes about. */
        block_unreachable(sim, world, p);
        wanted = best_job_for(sim, world, p, 1);
        actual = best_job_for(sim, world, p, 0);
        if ((wanted >= 0) && (wanted != actual)) { record_yield(sim, p, wanted); }

        /* NO MINING WORK -> TRY HAULING. Mining wins when both are available,
         * which is arbitration handling two kinds without them competing: a
         * pawn takes haul work only when the acquisitive work has run out.
         * That is a decision about priority and it is stated here rather than
         * emerging from loop order. */
        if (actual < 0) {
            try_haul(sim, world, p);
            continue;
        }
        /* ROCK WAITS FOR THE HAULING: a colonist breaking rock while felled
         * wood lies where it fell starves the camp of both. */
        if (job_tier(sim, world, actual) != 0) {
            try_haul(sim, world, p);
            if ((sim->pawn[p].job >= 0) ||
                (sim->pawn[p].haul_state != (uint8_t)HAUL_NONE)) {
                continue;
            }
        }

        sim->job[actual].state = (uint8_t)JOB_TAKEN;
        sim->job[actual].owner = (int16_t)p;
        if (sim->pawn[p].had_job == 0u) {
            sim->pawn[p].had_job = 1u;
            emit(sim, (uint8_t)EV_FIRST_JOB, p, sim->job[actual].tile, 0);
        }
        sim->pawn[p].job = (int16_t)actual;
        /* THE WALK IS DROPPED HERE, and this line predates idle movement --
         * it existed so a pawn reassigned between jobs would re-path. It is
         * what makes "a jobless pawn that acquires a job drops its walk" true
         * by construction rather than by anything the idle path added. */
        if (sim->pawn[p].path.len > 0) { sim->idle_walks_dropped++; }
        sim->pawn[p].path.len = 0;
        sim->pawn[p].step = 0;
    }
    g_flats_gate = NULL;
    g_food_full  = 0;
}

/* THE FILTER, decided before reading a boring chronicle.
 *
 * Recorded: state changes a player would narrate. Not recorded: work units. A
 * tile mined is a work unit -- 72 in 4000 ticks measured, and a real colony
 * will mine thousands, so per-tile events would wrap the ring on rubble and
 * evict everything worth reading. A seam exhausted is a sentence. */
void sim_tell(sim_t *sim, uint8_t kind, int p, int32_t tile, int16_t other)
{
    sim_events_push(&sim->bus, sim->tick, kind, (int16_t)p, tile, other);
}

void sim_chron(sim_t *sim, uint8_t type, int p, int other, int32_t place,
               int16_t mag)
{
    if (other >= 0) {
        emit_pair(sim, type, p, other, place);
    } else {
        emit(sim, type, p, place, mag);
    }
}

static void emit(sim_t *sim, uint8_t type, int p, int32_t place, int16_t mag)
{
    chron_event_t ev;

    /* An arrival the colony has not learned of writes nothing yet. */
    if (sim_arrival_unlearned(sim, p)) { return; }
    (void)memset(&ev, 0, sizeof ev);
    ev.tick = sim->tick;
    ev.type = type;
    ev.magnitude = mag;
    ev.place = (uint16_t)place;
    if (p >= 0) {
        /* The key, not the bare id: a sealed chronicle read by a later colony
         * must not confuse this pawn with that colony's pawn of the same id. */
        ev.actor = chron_ref_for(ent_key_make(chron_run_ordinal(), sim->pawn[p].id));
    }
    chron_record(&ev, sim->chron_path);
    sim->events++;
}

/* THE SAME EVENT, WITH `flags` SET. The record should say whether a fact came
 * from presence or from hearsay, and `chron_event_t` has carried a `flags` byte
 * with nothing ever written into it. EV_DISCOVERED is its first writer.
 *
 * A SEPARATE FUNCTION RATHER THAN A SIXTH PARAMETER ON `emit`, because `emit`
 * has thirty-odd callers that all mean "no flags" and adding a zero to each of
 * them is thirty chances to write something else. */
static void emit_flagged(sim_t *sim, uint8_t type, int p, int32_t place,
                         int16_t mag, uint8_t flags)
{
    chron_event_t ev;

    if (sim_arrival_unlearned(sim, p)) { return; }
    (void)memset(&ev, 0, sizeof ev);
    ev.tick      = sim->tick;
    ev.type      = type;
    ev.flags     = flags;
    ev.magnitude = mag;
    ev.place     = (uint16_t)place;
    if (p >= 0) {
        ev.actor = chron_ref_for(ent_key_make(chron_run_ordinal(), sim->pawn[p].id));
    }
    chron_record(&ev, sim->chron_path);
    sim->events++;
}

/* Two actors. EV_YIELDED is the first event with a target, and it is the one
 * that seeds relationships: two pawns appearing together repeatedly is
 * exactly what co-occurrence reads. */
static void emit_pair(sim_t *sim, uint8_t type, int p, int other, int32_t place)
{
    chron_event_t ev;

    if (sim_arrival_unlearned(sim, p) || sim_arrival_unlearned(sim, other)) { return; }
    (void)memset(&ev, 0, sizeof ev);
    ev.tick = sim->tick;
    ev.type = type;
    ev.place = (uint16_t)place;
    ev.actor = chron_ref_for(ent_key_make(chron_run_ordinal(), sim->pawn[p].id));
    if (other >= 0) {
        ev.target = chron_ref_for(ent_key_make(chron_run_ordinal(),
                                               sim->pawn[other].id));
    }
    chron_record(&ev, sim->chron_path);
    sim->events++;
}

static int seam_exhausted(const world_t *world, int32_t tile);

/* The last VEIN of a contiguous seam, approximated by its 4-neighbourhood.
 * A true contiguous test would be a flood fill per mined tile; this is the
 * local version and it is an APPROXIMATION, recorded as such. */
static int seam_exhausted(const world_t *world, int32_t tile)
{
    int idx = (int)tile;
    int row = idx / WORLD_W;
    int col = idx % WORLD_W;
    int nbr[4];
    int n;

    nbr[0] = (row > 0) ? (idx - WORLD_W) : -1;
    nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1) : -1;
    nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
    nbr[3] = (col > 0) ? (idx - 1) : -1;

    for (n = 0; n < 4; ++n) {
        if ((nbr[n] >= 0) && (world->kind[nbr[n]] == (uint8_t)K_VEIN)) { return 0; }
    }
    return 1;
}

static int any_mining_designated(const world_t *world);

/* IS THERE OUTSTANDING WORK -- which is what this always meant, and what its
 * consumer needs. EV_DESIGNATION_DONE means "a whole designated area was
 * cleared", and it fires only when this goes false after a mine completes.
 *
 * It tested `desig != DESIG_NONE` -- any non-zero byte -- which was correct
 * while DESIG_MINE was the only value. A stockpile is a designation that is
 * NEVER CLEARED, so under the old test one would hold this true for the rest of
 * the run and the event could never fire again.
 *
 * The fix is semantic, not defensive: a stockpile is a PLACE, not WORK, and this
 * function was always asking about work. */
static int any_mining_designated(const world_t *world)
{
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((world->desig[i] == DESIG_MINE) || (world->desig[i] == DESIG_DIG)) { return 1; }
    }
    return 0;
}

static int  grade_roll(sim_t *sim);
static void finish_mine(sim_t *sim, world_t *world, int p, int j);

/* THE AUTHORED RATE.
 *
 * Seven of seven epithet axes lacked an authored rate, because every one counts
 * player-supplied work: how much a pawn mined is mostly how much the player
 * designated. A roll's distribution is a rate -- per-attempt quality is
 * invariant to how much was designated -- and this table is the first one in the
 * simulation.
 *
 * Weights are integers out of GRADE_WEIGHT_TOTAL. No floating point: <math.h>
 * is trapped in this tree because determinism here is byte-identical across x86
 * and ARM, and compilers may differ on rounding.
 *
 * EVERY PAWN DRAWS FROM THIS TABLE. There are no per-pawn rates: mastery as an
 * improbably sustained success rate only means something if a high performer is
 * IMPROBABLE rather than simply the one with better numbers. Draws are
 * independent per attempt; nothing accumulates.
 *
 * Shape:
 *   - ORDINARY is exactly half the mass, so an ordinary dig is the common case
 *     by construction rather than by leftover.
 *   - BARREN exists so that a dig can fail to pay. Without a zero the yield is
 *     a bonus rather than a variable, and every dig is at least as good as
 *     every other.
 *   - EXCEPTIONAL is 2/128, one attempt in 64. That number is constrained, not
 *     chosen freely: an exceptional roll must be exceptional, and a best outcome
 *     landing one attempt in five is not. At one in 64 a pawn drawing two of
 *     them in a run is genuinely improbable, which is what lets "improbably
 *     sustained" ever mean anything.
 *
 * PROVISIONAL BY CONSTRUCTION, for a different reason than the epithet bars. The
 * shape above is derived. The YIELD SCALE is not, and cannot be yet: nothing
 * establishes what a unit of ore is worth or how many a colony needs. The camp
 * now spends stone, and its yield comes from the ground (stone_yield), so the
 * grade only feeds the chronicle and the histogram. */
#define GRADE_WEIGHT_TOTAL 128u

/* Named so the table and the sum below cannot drift apart. Spelling the
 * literals twice would leave the assertion checking its own copy: editing a
 * weight would keep compiling, and the walk in grade_roll() would silently
 * stop being able to reach the last grade. */
#define GW_BARREN      10u
#define GW_POOR        28u
#define GW_ORDINARY    64u
#define GW_RICH        24u
#define GW_EXCEPTIONAL  2u

static const uint8_t GRADE_WEIGHT[GRADE_COUNT] = {
    GW_BARREN, GW_POOR, GW_ORDINARY, GW_RICH, GW_EXCEPTIONAL
};

/* ONE DRAW PER COMPLETED JOB. A second stream would double the determinism
 * surface for no gain, so the cumulative walk consumes exactly one value. */
static int grade_roll(sim_t *sim)
{
    uint32_t r = rng_below(&sim->grade_rng, GRADE_WEIGHT_TOTAL);
    uint32_t acc = 0u;
    int      g;

    for (g = 0; g < GRADE_COUNT; ++g) {
        acc += GRADE_WEIGHT[g];
        if (r < acc) { return g; }
    }
    /* Unreachable while the weights sum to the total, which is asserted at
     * compile time below -- but a fallthrough that returns a valid grade beats
     * one that indexes past the yield table. */
    return GRADE_ORDINARY;
}

/* The walk above is correct only if the weights sum to the bound the draw uses.
 * Division by zero at compile time if they ever stop agreeing. */
enum {
    GRADE_WEIGHTS_SUM_TO_TOTAL =
        1 / ((GW_BARREN + GW_POOR + GW_ORDINARY + GW_RICH +
             GW_EXCEPTIONAL) == GRADE_WEIGHT_TOTAL)
};

/* STONE COMES FROM THE GROUND, not from the roll: a vein in low ground (below
 * the spring high, where the tide works) gives SIM_VEIN_STONE, anything else
 * SIM_ROCK_STONE. The grade roll still happens, for the chronicle's
 * exceptional digs and the grade histogram. */
static uint8_t stone_yield(const world_t *world, int32_t tile)
{
    (void)world;
    (void)tile;
    return (uint8_t)SIM_ROCK_STONE;
}

static void finish_mine(sim_t *sim, world_t *world, int p, int j)
{
    int32_t tile  = sim->job[j].tile;
    uint8_t stone = stone_yield(world, tile);

    {
        int was_vein = (world->kind[tile] == (uint8_t)K_VEIN);

        world->kind[tile] = (uint8_t)K_FLOOR;
        world->desig[tile] = DESIG_NONE;

        if ((was_vein != 0) && (seam_exhausted(world, tile) != 0)) {
            emit(sim, (uint8_t)EV_SEAM_EXHAUSTED, p, tile, 0);
        }
        if (any_mining_designated(world) == 0) {
            emit(sim, (uint8_t)EV_DESIGNATION_DONE, p, tile, 0);
        }
    }
    if (sim->job[j].was_blocked != 0u) {
        emit(sim, (uint8_t)EV_PERSEVERED, p, tile, 0);
    }
    sim->job[j].state = (uint8_t)JOB_FREE;
    sim->job[j].owner = -1;
    sim->job[j].was_blocked = 0u;
    sim->pawn[p].job = -1;
    sim->pawn[p].work = 0u;
    sim->pawn[p].jobs_done++;
    {
        int grade = grade_roll(sim);

        sim->grade_hist[grade]++;
        sim->mined += stone;
        /* Not `+=`: the compound assignment promotes to int and narrows on
         * store, which -Wconversion rejects. Caught by the ARM cross build
         * (GCC 8.3) and NOT by the host build (GCC 14) at identical flags --
         * the cross build is not only a link check. */
        sim->pawn[p].grade_sum =
            (uint16_t)(sim->pawn[p].grade_sum + stone);

        /* The ore lands on the tile the pawn is standing on -- not
         * the tile it dug. adjacent_stand() already put the pawn on a walkable
         * tile, so there is no placement rule, no collision case and no
         * walled-in fallback: the pawn could not have mined from anywhere
         * else. BARREN yields 0, so a standing tile is not necessarily a pile.
         *
         * CLAMPS, DOES NOT WRAP. The pile ceiling is a safety limit rather than
         * a mechanic, and a uint8_t rolling over at 256 would turn a heavily
         * worked tile's pile into near-zero with nothing to notice. */
        /* The leader's own stone goes into his hands, since nobody is
         * hauling for him; a colonist's lands at its feet as before. */
        if ((p == sim->leader) && (stone > 0)) {
            yield_to_hands(sim, world, p, ITEM_STONE, (uint32_t)stone);
        } else {
            drop_items(sim, world, (int)sim->pawn[p].tile, ITEM_STONE,
                       (uint32_t)stone);
        }
        if (sim->first_stone == 0u) {
            sim->first_stone = 1u;
            sim_tell(sim, (uint8_t)SEV_FIRST_STONE, p, sim->pawn[p].tile,
                     (int16_t)stone);
            emit(sim, (uint8_t)EV_FIRST_STONE, p, sim->pawn[p].tile,
                 (int16_t)stone);
        }

        /* The pawn stands on its own tile while mining -- move_pawns only
         * increments `work` when pawn.tile == the stand tile -- so pawn.tile
         * IS the standing tile at completion. Recorded, not inferred. */
        if (sim->mine_n < (uint32_t)SIM_MINE_LOG) {
            sim->mine_stand[sim->mine_n] = (uint16_t)sim->pawn[p].tile;
            sim->mine_tile[sim->mine_n]  = (uint16_t)tile;
            sim->mine_pawn[sim->mine_n]  = (uint8_t)p;
            sim->mine_yield[sim->mine_n] = stone;
            /* sim->tick is incremented at the TOP of sim_tick, before
             * movement, so it already holds the tick this dig completed on
             * rather than the previous one. */
            sim->mine_tick[sim->mine_n]  = sim->tick;
            sim->mine_n++;
        } else {
            sim->mine_dropped++;
        }

        /* THE TAIL. Emitted here because this is the only place the grade
         * INDEX exists -- which grade a dig drew is discarded the moment
         * finish_mine returns.
         *
         * ONLY THE BEST GRADE, at an authored 2/128. "This dig was exceptional" is
         * worth keeping where "this dig was ordinary" is not, and the rarity is the
         * mechanic's own rather than a filter laid over it.
         *
         * An event per completion was the alternative: about 190 records against a
         * 281-event ledger, 40% of the result, which would trip the 40% ceiling on any
         * one kind's share. This is about 3 records, 1%.
         *
         * MAGNITUDE IS DELIBERATELY 0. The type already says which grade this was, so a
         * magnitude here would carry no information at all.
         *
         * This is the NUMERATOR only. A chronicle holding just exceptional digs has a
         * numerator and no attempts, and a fold over it would count player-supplied work
         * wearing a rate's clothes. The denominator is EV_MILESTONE's sampler, which is
         * a separate job. */
        if (grade == GRADE_EXCEPTIONAL) {
            emit(sim, (uint8_t)EV_EXCEPTIONAL_DIG, p, tile, 0);
        }
    }

    /* EV_MILESTONE IS A SAMPLER, NOT A BADGE.
     *
     * It used to fire at jobs_done 10 and 50 and carry jobs_done itself. Two
     * problems, and the second is the one that mattered.
     *
     * The magnitude was redundant: the milestone index is derivable from
     * context -- it is the Nth MILESTONE event for that pawn -- so the field
     * was spending sixteen bits restating the record's own ordering.
     *
     * The count was a readout of the PLAYER. Jobs done is work the designation
     * supplied, so a pawn with 100 attempts outscores one with 10 for reasons
     * that are about how much ore was marked and where, not about the pawn.
     * Mastery needs an improbably SUSTAINED rate, and a rate needs a denominator.
     * This is the only attempt counter the chronicle has, so it is the only place a
     * denominator can come from without adding one.
     *
     * Now: a fixed denominator of SIM_MILESTONE_EVERY attempts, with the
     * quality drawn over exactly those attempts in `magnitude`. Each record
     * reads N ATTEMPTS, THIS MUCH QUALITY, and "improbably sustained" becomes
     * several consecutive intervals above a bar -- a rate sampled at authored
     * intervals.
     *
     * The alternative was an event per completed dig: about 190 records against 272
     * existing, each individually justifiable and collectively a history about
     * ordinary digs. The guard is that folding any two pawns' events must give
     * different things, and the share of the ledger one kind may take is capped
     * separately. */
    if ((sim->pawn[p].jobs_done % SIM_MILESTONE_EVERY) == 0u) {
        emit(sim, (uint8_t)EV_MILESTONE, p, tile,
             (int16_t)sim->pawn[p].grade_sum);
        sim->pawn[p].grade_sum = 0u;
    }

    /* The world changed shape, so reachability did too. Blocked jobs get
     * another chance -- that is what makes "blocked" a state rather than a
     * death sentence, and it is why they are not retried every tick. */
    reopen_blocked(sim);
}

static void block_job(sim_t *sim, int p, int j);
/* Returns non-zero when the step was refused because the NEXT TILE has gone
 * deep -- see the body. A return value rather than a `sim_t *` parameter, and
 * that choice is load-bearing: this function's signature is what makes pawn
 * COLLISION IMPOSSIBLE BY CONSTRUCTION rather than merely absent, since it
 * cannot reach the roster. Handing it `sim` to increment a counter would buy
 * one statistic and spend a structural guarantee. */
static int advance_along_path(const world_t *world, pawn_t *pawn);
static void record_s_classes(sim_t *sim);
/* THE CLAIMS THE FOLD SHOULD SEE, WHICH IS NONE WITHOUT AN ORDER.
 *
 * Extracted so the gate is one named thing rather than a conditional inside a
 * six-argument call -- the complexity limit asked, and a ternary buried in an
 * argument list is where a reader stops seeing that the term is gated at all.
 *
 * NULL IS THE UNDISCOUNTED RANKING and is the same value the measurement passes
 * deliberately, so the gated-off path and the measurement path are the same
 * path rather than two that must be kept in step. */
static const uint8_t *claims_for(const sim_t *sim)
{
    return (sim->explore != 0u) ? sim->place_claim : NULL;
}

/* DID THE CLAIM TERM CHANGE THIS CHOICE? Extracted for the
 * complexity limit, and the extraction is not cosmetic: the counting is a
 * MEASUREMENT and the function it came out of is a DECISION, and running them
 * together was what pushed the decision past the threshold.
 *
 * IT CALLS THE REAL FOLD AGAIN WITH THE TERM OFF, against the same captured
 * set, and compares the returned INDEX. The fold is public (see sim.h) so a
 * measurement need not re-implement the ranking; a copy of the ranking would
 * measure the copy.
 *
 * THE ARGMAX IS THE QUANTITY, NOT THE SCORE: a term that moves scores without
 * changing any choice has done nothing to the world.
 *
 * COST IS ONE EXTRA FOLD PER IDLE REPICK, `SIM_IDLE_REPICK` ticks apart per
 * pawn. Not a per-tick path. */
static void count_claim_effect(sim_t *sim, const dossier_t *hist, int n,
                               int chosen)
{
    int j = sim_idle_fold(hist->memory, hist->n_memory, sim->place,
                          sim->place_class, NULL, n, NULL);

    /* THE DENOMINATOR IS DECISIONS EVALUATED, ORDERED OR NOT, so the ratio is
     * comparable across the gate rather than only within one arm. Without an order
     * the term cannot fire at all, so an unordered run reports 0 over its full
     * decision count -- which is the correct reading and not a void. */

    sim->fold_decisions++;
    if (j != chosen) { sim->fold_claim_changed++; }
}

/* WHICH TILES IN `S` SOMEBODY ELSE IS ALREADY WALKING TO.
 *
 * "Another pawn than this one" is the whole point and is why this is rebuilt
 * PER DECIDING PAWN rather than once per tick: a pawn must not be discounted
 * off its own destination, which would make it abandon a target it is already
 * walking to every time it repicked.
 *
 * A DEAD PAWN CLAIMS NOTHING, and neither does one with no destination. */
static void mark_claims(sim_t *sim, int p, int n)
{
    int i;
    int q;

    for (i = 0; i < n; ++i) { sim->place_claim[i] = 0u; }
    for (q = 0; q < sim->pawn_n; ++q) {
        int32_t dst;

        if (q == p)                      { continue; }
        if (sim->pawn[q].alive == 0u)    { continue; }
        dst = sim->pawn[q].idle_dst;
        if (dst < 0)                     { continue; }
        for (i = 0; i < n; ++i) {
            if ((int32_t)sim->place[i] == dst) {
                sim->place_claim[i] = 1u;
                break;
            }
        }
    }
}

static int32_t idle_destination(sim_t *sim, const world_t *world, int p);
static int nearest_shade_tile(const sim_t *sim, const world_t *world, int from);
static int32_t idle_where(sim_t *sim, const world_t *world, int p);
static void idle_step(sim_t *sim, const world_t *world, int p, int *paths_this_tick,
                      sim_profile_t *prof);
static void haul_step(sim_t *sim, world_t *world, int p, int *paths_this_tick);
static void haul_job_step(sim_t *sim, world_t *world, int p, int j, int *paths_this_tick);

/* THE ONE PLACE A PAWN'S POSITION CHANGES, AND IT EXISTS BECAUSE THERE WERE
 * TWO AND ONLY ONE OF THEM KNEW ABOUT DRAWING.
 *
 * `advance_along_path` wrote FIVE fields to move a pawn one tile; `escape_step`
 * wrote TWO for the same act, and `prev_tile`, `move_span` and `walk_phase`
 * kept whatever the last PATHED step had left in them. Neither field is read by
 * the simulation (see sim.h), so nothing failed, nothing hashed differently,
 * and the checks stayed green for as long as the defect existed.
 *
 * What it cost, measured by `test_slide` on seed 1234:
 *
 *   prev_tile stale  -> the renderer interpolates from wherever the pawn was
 *                       before its last pathed step. A slide across arbitrary
 *                       distance, drawing a pawn streaking across the map.
 *   move_span stale  -> a pawn whose last pathed step was a WADING one keeps a
 *                       span of 14; retreat moves it onto dry ground and
 *                       charges a wait of 4, and the renderer divides by 14.
 *                       It slides at a quarter speed and then snaps.
 *
 * The landform change did not cause it -- it made RETREAT fire far more often,
 * and the step-hint count went from 14,183 to 20,990 on the same seed and tick
 * budget. The exposure is what changed.
 *
 * `escape_step` WRITES `pawn->tile`, so any list of things that READ it is too
 * narrow. The concept is everything that participates in where the pawn is.
 *
 * `step` IS NOT HERE ON PURPOSE. It is the PATH CURSOR, not drawing state, and
 * only a pathed step advances it -- `escape_step` has already cleared the path.
 * Folding it in would have made this helper wrong for the caller it was written
 * for. */
static void pawn_move_to(pawn_t *pawn, int32_t next, uint8_t wait);

static void pawn_move_to(pawn_t *pawn, int32_t next, uint8_t wait)
{
    pawn->prev_tile  = pawn->tile;
    pawn->move_wait  = wait;
    pawn->move_span  = wait;
    pawn->slide_left = wait;
    pawn->walk_phase = (uint8_t)(pawn->walk_phase ^ 1u);
    pawn->tile       = next;
}

/* One step every SIM_MOVE_TICKS -- times SIM_WATER_MOVE_MULT when the step
 * lands in STANDING water (depth slows movement). Split out for the
 * complexity limit, and it reads better as a named thing: movement runs
 * every tick, and this is how much of a tile a tick buys.
 *
 * A STALE PATH DOES NOT WALK INTO DEEP WATER. Paths are computed against
 * the world as it stood; the tide moves under them. A step whose target has
 * gone deep clears the path instead of taking it -- the pawn repaths on its
 * next turn through A*, whose walkability now excludes deep water, so the
 * new route goes around or the job blocks. Without this the pawn blunders
 * under the surface on state that was true when the route was drawn: a stored
 * copy of the world consulted after the world moved. */
static int advance_along_path(const world_t *world, pawn_t *pawn)
{
    int32_t next;

    if (pawn->step >= pawn->path.len) {
        pawn->path.len = 0;
        return 0;
    }
    if (pawn->move_wait > 0u) {
        pawn->move_wait--;
        return 0;
    }
    next = pawn->path.step[pawn->step];
    /* A fire lit since this route was drawn: take a way round if one exists,
     * otherwise cross, so a fire in a one-tile gap strands nobody. */
    if (path_fire_at((int)next) && ((pawn->step + 1) < pawn->path.len)) {
        path_t alt;

        if (path_find(world, (int)pawn->tile, (int)pawn->path.step[pawn->path.len - 1], &alt) &&
            (alt.len > 0) && (alt.step[0] != next)) {
            pawn->path = alt;
            pawn->step = 0;
            next = pawn->path.step[0];
        }
    }
    /* Deep water is the usual case, but anything no longer walkable counts:
     * a pit that silted back into a clay bed on the route is not a step. */
    if (!world_is_walkable(world, (int)next)) {
        /* THE THIRD WAY A RECALLED PAWN STOPS MOVING, and it is invisible to
         * both instruments that existed before this line reported itself.
         * Retreat is depth rising at the pawn's OWN FEET; arrival is standing
         * on a target; THIS is deep water AHEAD, with the pawn standing dry and
         * `fleeing` never set. Uncounted, it reads exactly like "the bell did
         * nothing" -- and on a flooding map it is the state most naturally
         * produced, because it needs only water on the route rather than water
         * underfoot. */
        pawn->path.len = 0;
        return 1;
    }
    /* THE TAX COMES FROM THE EFFECTS TABLE, not from a ternary
     * here. Identical today -- dry is multiplier 1 -- and the point is that a
     * second effect is a field there rather than another branch here. */
    {
        int wait = SIM_MOVE_TICKS * (int)sim_water_effect(world, (int)next).move_mult;

        /* A low need drags the feet. */
        if (weary(pawn)) { wait = (wait * (int)SIM_NEED_SLOW_NUM) / (int)SIM_NEED_SLOW_DEN; }
        pawn->move_wait = (uint8_t)(wait - 1);
    }
    /* THE DRAWING HINT, WRITTEN WHERE THE STEP IS TAKEN because this is the
     * only place that knows both ends of it (item 6). `move_span` is the
     * DENOMINATOR the renderer needs -- a wading step is several times longer
     * than a dry one, so a single constant would slide the pawn at the wrong
     * speed in exactly the water the tax exists to make visible. Neither field
     * is read by the simulation; see sim.h. */
    pawn_move_to(pawn, next, pawn->move_wait);
    pawn->step++;
    return 0;
}

/* THE PLAYER'S STEP, EXPRESSED AS A ONE-STEP PATH.
 *
 * THE WHOLE POINT IS WHAT THIS FUNCTION DOES NOT DO: it never writes
 * `pawn->tile`. It puts the destination in the pawn's path and lets
 * `advance_along_path` spend it, so the movement clock, the standing-water
 * multiplier and the refusal to walk into deep water all apply to the player
 * BY CONSTRUCTION rather than by being re-implemented here and kept in step by
 * hand. `main.c` already moves a cursor by writing col/row directly, and that
 * is the pattern this deliberately avoids.
 *
 * Returns nothing: a refused step -- edge of the map, or unwalkable ground --
 * is simply no path, and the pawn stands still. */
static void leader_set_step(sim_t *sim, const world_t *world, int p)
{
    pawn_t *pawn = &sim->pawn[p];
    int     col  = (int)pawn->tile % WORLD_W;
    int     row  = (int)pawn->tile / WORLD_W;
    int     ncol = col + (int)sim->leader_dcol;
    int     nrow = row + (int)sim->leader_drow;
    int     next;

    if ((ncol < 0) || (ncol >= WORLD_W) || (nrow < 0) || (nrow >= WORLD_H)) {
        return;
    }
    next = world_idx(ncol, nrow);
    if (!world_is_walkable(world, next)) { return; }
    /* Nobody walks into a burning fire; the leader stops beside it. */
    if (sim_fire_burns_on(sim, (int32_t)next)) { return; }

    pawn->path.step[0] = (int32_t)next;
    pawn->path.len     = 1;
    pawn->step         = 0;
}

/* REFILL BEFORE ADVANCING, AND THE ORDER IS THE LOAD-BEARING PART.
 *
 * `advance_along_path` returns early WITHOUT decrementing `move_wait` when the
 * path is spent. So refilling after the advance costs one tick per step: the
 * pawn steps, the next tick clears the exhausted path and spends nothing, and
 * the step after that starts its wait from cold. That is SIX ticks per tile on
 * dry ground where an AI pawn takes FIVE -- the player would move measurably
 * slower than his own colonists, through the same function, and the cause would
 * be invisible at the call site.
 *
 * Refilling first means a held direction always presents a non-empty path, so
 * `move_wait` decrements on every tick exactly as it does for a pawn walking a
 * long route. The cadence to preserve is 5 ticks dry against 15 in standing
 * water, and this ordering is what makes the number come out equal to the AI's
 * rather than merely close to it. */
static void leader_walk(sim_t *sim, const world_t *world, int p)
{
    pawn_t *pawn = &sim->pawn[p];

    /* THE DIRECTION IS READ AT THE INSTANT THE STEP IS TAKEN, NOT BEFORE.
     *
     * `move_wait > 0` means the previous step is still being paid for. Without
     * this clause `leader_set_step` COMMITTED the next step into the path as
     * soon as the old one was spent -- and `advance_along_path` then took that
     * committed step whenever the wait expired, however long afterwards and
     * whatever the player had pressed in between.
     *
     * That is a stale direction, and it is not the latch: frame-accurate tracing
     * on the device showed `dcol=1` (east held) at the tick that moved the leader
     * NORTH, because the path already held `len=1 step=0` from the north he had
     * let go of. It reads as coming FROM A STANDSTILL because it does: he is
     * standing on a tile paying off `move_wait`, which looks exactly like standing
     * still.
     *
     * This is the established shape rather than a new mechanism -- poll the
     * held direction and remember nothing that is not currently true. A step
     * committed in advance is precisely something remembered that has stopped
     * being true. */
    if (pawn->step >= pawn->path.len) {
        /* HELD WINS, THEN THE LATCH. A held direction is a continuing walk and
         * must not be overridden by a stale tap; an empty hold with a latched
         * tap is a press that happened mid-step and would otherwise be lost.
         *
         * THE LATCH IS SPENT WHEN THE STEP IS TAKEN, NOT WHEN IT IS
         * COMMITTED, and the difference is what makes cancel-on-release safe.
         *
         * Committing is not acting: a step sits in the path for up to five
         * ticks before `advance_along_path` spends it, and the release below
         * CANCELS it. Clearing the latch at commit time would therefore
         * discard a press that never moved the leader -- the exact defect
         * the latch exists to prevent.
         *
         * A tap kept across a refusal would otherwise fire later, from a tile the
         * player was no longer standing on. It cannot: the latch is cleared the instant
         * a step is taken, so it never outlives a move -- and a tap refused by a wall
         * fires once at the next boundary from THE SAME TILE, because a refusal is
         * precisely the case where the leader did not go anywhere. */
        if ((sim->leader_dcol != 0) || (sim->leader_drow != 0)) {
            sim->leader_step_latched = 0u;
            leader_set_step(sim, world, p);
        } else if ((sim->leader_tap_dcol != 0) || (sim->leader_tap_drow != 0)) {
            int8_t hc = sim->leader_dcol;
            int8_t hr = sim->leader_drow;

            sim->leader_dcol = sim->leader_tap_dcol;
            sim->leader_drow = sim->leader_tap_drow;
            sim->leader_tap_dcol = 0;
            sim->leader_tap_drow = 0;
            leader_set_step(sim, world, p);
            sim->leader_dcol = hc;
            sim->leader_drow = hr;
            sim->leader_step_latched = 1u;
        } else {
            (void)0;
        }
    } else if ((sim->leader_dcol != 0) || (sim->leader_drow != 0)) {
        /* Reached only with a step PENDING -- the branch above owns the spent
         * case -- so the pending test the first version spelled out here is
         * implied by the structure and the lint said so. */
        /* THE COMMITTED STEP IS RE-AIMED WHILE IT IS STILL BEING PAID FOR.
         *
         * A step is committed as soon as the previous one is spent, but it
         * is not TAKEN until `move_wait` reaches zero -- five ticks later on dry
         * ground, fifteen wading. Between those two moments the player can
         * press anything, and the committed step did not care: it was taken as
         * written. That is the stale direction found on the device.
         *
         * Frame-accurate tracing identified it, and it is not the latch: `dcol=1` (east
         * held) at the tick that moved the leader NORTH, because the path already held
         * `len=1 step=0` from the north he had let go of. It reads as coming from a
         * STANDSTILL because paying off `move_wait` looks exactly like standing still.
         *
         * THE PATH IS CLEARED BEFORE RE-AIMING so a refused direction leaves
         * NOTHING rather than the stale step. `leader_set_step` declines a
         * wall or the map edge silently; without the clear, pressing into a
         * wall would take the OLD step instead, which is the same defect
         * wearing a different trigger.
         *
         * `move_wait` is untouched: the tile still costs what it costs, and
         * the wading tax is not avoidable by turning.
         *
         * THE GUARD IS NOT "STILL WAITING". At the tick where `move_wait` reaches zero
         * the step is pending AND the wait is over, so a `move_wait > 0` guard skipped
         * exactly the tick that takes it and the stale step went through untouched. */
        pawn->path.len = 0;
        pawn->step     = 0;
        sim->leader_step_latched = 0u;
        leader_set_step(sim, world, p);
    } else {
        /* LET GO, SO THE STEP NOT YET TAKEN IS CANCELLED.
         *
         * A step is committed as soon as the previous one is spent, but it
         * is not TAKEN until `move_wait` reaches zero. Between those moments
         * the player can let go -- and this branch used to do nothing, so the step
         * went through anyway. Traced in the game's own frame order: a step
         * NORTH taken on a tick where the sim saw `dc=0 dr=0`, with nothing
         * held at all.
         *
         * WHY IT MAY BE CANCELLED WITHOUT CHEATING THE CLOCK: `advance_along_path`
         * moves `tile` and THEN charges `move_wait`. So the wait being spent here
         * belongs to the step ALREADY TAKEN -- the leader is standing on its
         * destination, being drawn sliding onto it. The pending entry is a FUTURE step
         * that has cost nothing yet.
         *
         * IT FIRES ONLY ON A GAP. Rolling a thumb from one direction to the next never
         * releases, so the re-aim branch above owns that case and turns the leader in
         * two frames. Lifting off and pressing again is what reaches here -- and it is
         * invisible when the two directions match, which is the right behaviour: any
         * button combination other than the same one should turn him.
         *
         * A LATCHED STEP IS NOT CANCELLED. The latch fires precisely BECAUSE
         * nothing is held, so "nothing is held" cannot also be the reason to
         * throw its step away -- that would spend the tap and then discard it
         * one tick later, losing the press twice over. */
        if (sim->leader_step_latched == 0u) {
            pawn->path.len = 0;
            pawn->step     = 0;
        }
    }
    /* THE LEADER'S OWN CLOCK DRAIN, the second line of a two-line fix.
     *
     * `advance_along_path` returns on the spent-path branch WITHOUT
     * decrementing `move_wait` -- correct for an AI pawn, whose spent path
     * means it arrived. But cancelling above leaves the leader with an empty
     * path and a running clock, so the wait would FREEZE and he would pay up
     * to four stale ticks on his next press.
     *
     * THE SHARED FUNCTION IS NOT TOUCHED. Draining there would change every
     * AI pawn's cadence and move `SIMHASH`; this is the player's clock and
     * nothing else reads it. */
    if (pawn->path.len == 0) {
        if (pawn->move_wait > 0u) { pawn->move_wait--; }
    }
    {
        int32_t was = pawn->tile;

        (void)advance_along_path(world, pawn);
        /* THE LATCH IS SPENT HERE -- see the branch above. A taken step is the
         * only thing that proves the press was ACTED ON. */
        if (pawn->tile != was) {
            sim->leader_tap_dcol = 0;
            sim->leader_tap_drow = 0;
            sim->leader_step_latched = 0u;
        }
    }
}

void sim_set_leader(sim_t *sim, int p)
{
    if ((p < -1) || (p >= SIM_MAX_PAWNS)) { return; }
    /* NEITHER SIDE OF THE HANDOVER KEEPS A PATH.
     *
     * The outgoing leader keeps nothing: a half-walked player path left on a
     * pawn handed back to the job system is a stale intent the job system did
     * not author and cannot see -- a stored copy of the world, one tick from
     * being overwritten anyway and confusing for the tick it survives.
     *
     * THE INCOMING PAWN KEEPS NOTHING FOR THE SAME REASON, MIRRORED: it
     * carries whatever route `assign_jobs` gave it, and `leader_walk` only
     * refills when a path is SPENT -- so after the handover the player's own
     * body walks out the AI's remaining route before the first press does
     * anything. Press R2 and your character strolls off on business you did
     * not give him.
     *
     * A single 1-tick step in the cadence log, the instant control changed hands,
     * was the symptom. The 1 tick itself was not the defect -- a pawn standing
     * with `move_wait` at 0 steps as soon as it has a path, and the cost is
     * charged after the move, so an immediate first step is correct clock
     * behaviour. What was wrong is WHOSE route it walked. */
    if ((sim->leader >= 0) && (sim->leader != p)) {
        sim->pawn[sim->leader].path.len = 0;
        sim->pawn[sim->leader].step     = 0;
    }
    if (p >= 0) {
        /* OWNERSHIP CHANGED, SO EVERY FIELD OWNERSHIP IMPLIES
         * IS UNVERIFIED IN THE SAME INSTANT -- the same shape as a changed size
         * invalidating every ratio. The list is walked here rather than trusted,
         * and the ones that CROSS carry their reason, because a list with
         * reasoned exceptions is still a list.
         *
         * CLEARED -- these are INTENTS the player did not author:
         *   job         RELEASED, and this was a real defect: assign_jobs skips
         *               the leader, so a job held at the moment of handover is
         *               never worked and never reassigned. It would sit owned
         *               by a pawn who will not do it FOR THE REST OF THE RUN.
         *   work        progress on the job being released
         *   haul_state  a committed trip to a stockpile he did not choose
         *   fleeing     instinct authored for an AI pawn; it re-fires next tick
         *               from the depth at his feet if the water is still rising
         *   path, step  above
         *
         * CROSS, and each for a reason:
         *   tile, alive, id     physical facts; control does not teleport or
         *                       resurrect anyone
         *   move_wait           THE DELIBERATE EXCEPTION. It is the cost of
         *                       OCCUPYING the tile he stands on, not an
         *                       intent. Clearing it would let him step instantly
         *                       off a tile he just entered -- bypassing the clock.
         *   carry               he is holding ore; taking control does not empty
         *                       his hands
         *   drown, seen_depth   physical state and an observation at his feet.
         *                       Clearing drown would grant a moment's immunity
         *   roles               deliberate, per the note above: handing control
         *                       back returns a working colonist
         *   had_job, jobs_done, grade_sum   biography, and history does not
         *                       belong to whoever is steering
         *   idle_wait           only read when jobless AND not the leader */
        (void)release_job(sim, p);
        need_done(&sim->pawn[p]);
        sim->pawn[p].work       = 0u;
        sim->pawn[p].haul_state = (uint8_t)HAUL_NONE;
        sim->pawn[p].fleeing    = 0u;
        sim->pawn[p].path.len   = 0;
        sim->pawn[p].step       = 0;
    }
    if ((p >= 0) && (sim->pawn[p].joined == 0u)) {
        sim->pawn[p].joined      = 1u;
        sim->pawn[p].joined_tick = sim->tick;
    }
    sim->leader      = p;
    sim->leader_dcol = 0;
    sim->leader_drow = 0;
    sim->leader_tap_dcol = 0;
    sim->leader_tap_drow = 0;
    sim->leader_prev_dcol = 0;
    sim->leader_prev_drow = 0;
    sim->leader_dirs_prev = 0u;
    sim->leader_step_latched = 0u;
    /* THE LEADER FACES SOUTH BEFORE WALKING ANYWHERE. Zero would mean facing
     * NOTHING, and `sim_leader_faced_tile` would return his own tile -- so the
     * first menu opened would offer verbs for the ground under his feet.
     * South because that is the pose the sprite is drawn in. */
    sim->leader_face_dcol = 0;
    sim->leader_face_drow = 1;
}

static int8_t clamp_dir(int d)
{
    if (d > 0) { return 1; }
    if (d < 0) { return -1; }
    return 0;
}

/* THE HELD DIRECTION AS A SINGLE BIT, so "is the winner still down" is one
 * test. Order matches `first_dir` below and the neighbour order used elsewhere. */
static uint8_t dir_bit(int8_t dcol, int8_t drow);

static uint8_t dir_bit(int8_t dcol, int8_t drow)
{
    if (drow < 0) { return (uint8_t)SIM_DIR_UP; }
    if (dcol > 0) { return (uint8_t)SIM_DIR_RIGHT; }
    if (drow > 0) { return (uint8_t)SIM_DIR_DOWN; }
    if (dcol < 0) { return (uint8_t)SIM_DIR_LEFT; }
    return 0u;
}

/* FIRST IN N, E, S, W -- the neighbour order used elsewhere, reused rather than
 * reinvented. It settles the same-frame tie and the release fallback. */
static uint8_t first_dir(uint8_t dirs);

static uint8_t first_dir(uint8_t dirs)
{
    if ((dirs & (uint8_t)SIM_DIR_UP)    != 0u) { return (uint8_t)SIM_DIR_UP; }
    if ((dirs & (uint8_t)SIM_DIR_RIGHT) != 0u) { return (uint8_t)SIM_DIR_RIGHT; }
    if ((dirs & (uint8_t)SIM_DIR_DOWN)  != 0u) { return (uint8_t)SIM_DIR_DOWN; }
    if ((dirs & (uint8_t)SIM_DIR_LEFT)  != 0u) { return (uint8_t)SIM_DIR_LEFT; }
    return 0u;
}

/* THE GAME IS FOUR-DIRECTIONAL AND THE LAST PRESS WINS.
 *
 * What this fixes, measured on the device and then in a trace. There was no
 * resolution anywhere: `main.c` set the two axes from independent button tests,
 * and `leader_set_step` took the pair literally, so a held UP+RIGHT targeted
 * the DIAGONAL tile.
 *
 *   - A PHYSICAL D-PAD IS A ROCKER. Rolling a thumb from up to right passes
 *     THROUGH up-right; both buttons are down for some frames. Swept across the
 *     full 15-frame step cycle by overlap 1-12 frames, 78 of 180 roll shapes
 *     took a diagonal step -- 43%, and phase-dependent, which is why the same
 *     motion behaved differently each time.
 *   - AND A BLOCKED CORNER STOPPED THE LEADER DEAD. Seed 1234, tile 1: east
 *     walkable, south walkable, south-east NOT. Holding both refused the step, so
 *     no path was ever set, `move_wait` never started, and he stood still
 *     INDEFINITELY with the reticle parked on a corner nobody had chosen.
 *
 * It is not `SOCD` and must not be named that. `SOCD` is OPPOSING cardinals --
 * left+right. This is PERPENDICULAR -- up+right -- which is a diagonal. The
 * literature is adjacent and not the same problem, and a successor who looks up
 * the wrong term will find the wrong answers.
 *
 * Four choices made here and written down, because the unstated choice is the one
 * that drifts:
 *
 *   1. RELEASE FALLBACK -- the winner is released with another direction still
 *      down. It falls back to the still-held one rather than to nothing, or he
 *      would stop with a button pressed.
 *   2. SAME-FRAME TIE -- both arrive in one poll, "last" has no meaning, and an
 *      absolute rule is needed. It is the N, E, S, W order used elsewhere. The
 *      choice among the four is arbitrary; REUSING THE ORDER THE PROJECT ALREADY
 *      FIXED is not, because a second canonical order would be free to drift from
 *      the first.
 *   3. TRUE OPPOSING PAIRS -- left+right, up+down -- resolve by the SAME rule
 *      rather than a special case. They reach here intact because the platform
 *      layer passes the four buttons and does not collapse the axes itself.
 *   4. WHERE IT LIVES -- HERE, not in `main.c`. Resolving in the caller would
 *      leave this function ACCEPTING a diagonal with only convention against
 *      one, and the tests would then have to forbid what the API permits.
 *
 * CHOSEN LIMIT, NOT AN OVERSIGHT: the fallback is CANONICAL rather than a
 * press-order stack, so with THREE directions down it returns the first in
 * N/E/S/W rather than the most recent survivor. Holding three at once needs
 * three simultaneous contacts on a four-way rocker. If an input device where
 * three directions are comfortably held appears -- an analogue stick mapped to
 * four bits, or a keyboard -- this wants a real press stack. */
void sim_leader_buttons(sim_t *sim, uint8_t dirs)
{
    uint8_t newly = (uint8_t)(dirs & (uint8_t)~sim->leader_dirs_prev);
    uint8_t cur   = dir_bit(sim->leader_dcol, sim->leader_drow);
    uint8_t win;

    if (newly != 0u) {
        /* A FRESH PRESS ALWAYS WINS. This is the turn, and it happens on the
         * press rather than on the release -- which is what stops the rocker's
         * overlap frames from ever aiming at a corner. */
        win = first_dir(newly);
    } else if ((cur != 0u) && ((dirs & cur) != 0u)) {
        win = cur;                  /* nothing new, the winner is still down */
    } else {
        win = first_dir(dirs);      /* the winner was released: fall back */
    }
    sim->leader_dirs_prev = dirs;

    sim->leader_dcol = 0;
    sim->leader_drow = 0;
    if ((win & (uint8_t)SIM_DIR_RIGHT) != 0u) { sim->leader_dcol =  1; }
    if ((win & (uint8_t)SIM_DIR_LEFT)  != 0u) { sim->leader_dcol = -1; }
    if ((win & (uint8_t)SIM_DIR_DOWN)  != 0u) { sim->leader_drow =  1; }
    if ((win & (uint8_t)SIM_DIR_UP)    != 0u) { sim->leader_drow = -1; }

    /* ARMED ON A CHANGE, NOT ON A STATE, and the difference is the whole fix.
     *
     * A release must not clear the latch -- that erases the tap it exists to
     * preserve. But arming from held state re-arms on every tick the button is
     * down, so the latch is still loaded when the player lets go and the next
     * boundary spends it: ONE EXTRA STEP ON EVERY RELEASE. That is what the
     * first version did, and the device found it in one sitting.
     *
     * A TAP IS A PRESS THAT WAS NEVER ACTED ON. A sustained hold is acted on at
     * its own boundary, so only a CHANGE of input -- a fresh press, or a turn
     * -- can arm. */
    if (((sim->leader_dcol != 0) || (sim->leader_drow != 0)) &&
        ((sim->leader_dcol != sim->leader_prev_dcol) ||
         (sim->leader_drow != sim->leader_prev_drow))) {
        sim->leader_tap_dcol = sim->leader_dcol;
        sim->leader_tap_drow = sim->leader_drow;
    }
    sim->leader_prev_dcol = sim->leader_dcol;
    sim->leader_prev_drow = sim->leader_drow;
    /* FACING PERSISTS PAST THE RELEASE, which is the whole point of it being a
     * separate field: the menu is opened with nothing held. It is single-axis by
     * construction now -- `win` is one bit -- so the reticle can no longer sit
     * on a corner. */
    if ((sim->leader_dcol != 0) || (sim->leader_drow != 0)) {
        sim->leader_face_dcol = sim->leader_dcol;
        sim->leader_face_drow = sim->leader_drow;
    }
}

/* A CARDINAL PAIR, EXPRESSED AS BUTTONS. Kept because most callers have a
 * direction rather than a button set, and because it guarantees there is no
 * second resolution: a caller that passes a diagonal gets it resolved by the
 * one rule above rather than honoured. */
void sim_leader_hold(sim_t *sim, int dcol, int drow)
{
    /* Clamped rather than trusted: a caller passing a two-tile delta would get
     * a pawn teleporting past a wall, because the walkability test in
     * leader_set_step checks the DESTINATION and there is no line between here
     * and there. */
    int8_t  c = clamp_dir(dcol);
    int8_t  r = clamp_dir(drow);
    uint8_t dirs = 0u;

    if (c > 0) { dirs |= (uint8_t)SIM_DIR_RIGHT; }
    if (c < 0) { dirs |= (uint8_t)SIM_DIR_LEFT; }
    if (r > 0) { dirs |= (uint8_t)SIM_DIR_DOWN; }
    if (r < 0) { dirs |= (uint8_t)SIM_DIR_UP; }
    sim_leader_buttons(sim, dirs);
}

int32_t sim_leader_faced_tile(const sim_t *sim, const world_t *world)
{
    int col;
    int row;

    (void)world;
    if (sim->leader < 0) { return -1; }
    col = ((int)sim->pawn[sim->leader].tile % WORLD_W) + (int)sim->leader_face_dcol;
    row = ((int)sim->pawn[sim->leader].tile / WORLD_W) + (int)sim->leader_face_drow;
    if ((col < 0) || (col >= WORLD_W) || (row < 0) || (row >= WORLD_H)) {
        return -1;
    }
    return (int32_t)world_idx(col, row);
}

/* The world half of the player's work. See sim.h for what this is and is not. */
player_job_t sim_player_job(sim_t *sim, world_t *world, int32_t tile)
{
    int p = sim->leader;
    int stand;
    int slot;
    int i;

    int kind;

    /* A dead leader or a finished run takes no orders. */
    if ((p < 0) || (sim->pawn[p].alive == 0u) || (sim->run_over != 0u)) {
        return PLAYER_JOB_NO_LEADER;
    }
    kind = sim_player_job_kind(sim, world, tile);
    if (kind < 0)                                  { return PLAYER_JOB_NOT_MINEABLE; }
    if ((kind == JOB_KIND_BUILD) && !sim_camp_supplied(sim)) {
        return PLAYER_JOB_NEEDS_MATERIAL;
    }
    /* THE SAME TWO REFUSALS FOR THE POLE. Without them RAISE returned
     * PLAYER_JOB_OK on an unsupplied or flooded pole, which the game renders
     * as NOTHING: the job was taken and freed again on the next tick by
     * `work_job`'s guard, and the player was told neither "NOT ALL THE
     * MATERIAL IS IN YET" nor "IT'S UNDER WATER. WAIT FOR THE EBB." Standing
     * in the water is the ordinary answer half of every cycle out there. */
    if ((kind == JOB_KIND_RAISE) && !sim_pole_supplied(sim)) {
        return PLAYER_JOB_NEEDS_MATERIAL;
    }
    if (((kind == JOB_KIND_DIG) || (kind == JOB_KIND_RAKE) ||
         (kind == JOB_KIND_GATHER) || (kind == JOB_KIND_RAISE)) &&
        (world->wet[tile] != 0u)) {
        return PLAYER_JOB_UNDER_WATER;
    }

    /* WHAT THE DARK WILL NOT LET THE LEADER DO, AND WHY.
     *
     * The player may choose to continue work at night, at real danger. So this
     * refuses only what the LIGHT refuses -- unseen ground, and away from the fire
     * with no moon on it. Tier C's kinds are open to the leader at night too,
     * slower. It does NOT refuse him for being alone or for being far from the
     * fire: those are the COLONY's rules, and the point is that the player may take
     * the risk the colony will not. */
    {
        night_work_t nw = sim_leader_night_work(sim, world, (uint8_t)kind, tile);

        switch (nw) {
        case NIGHT_WORK_NO_COLOUR:      return PLAYER_JOB_NIGHT_COLOUR;
        case NIGHT_WORK_NO_WORKSITE:    return PLAYER_JOB_NIGHT_WORKSITE;
        case NIGHT_WORK_NO_EDGE:        return PLAYER_JOB_NIGHT_EDGE;
        case NIGHT_WORK_NO_MOON:        return PLAYER_JOB_NIGHT_DARK;
        case NIGHT_WORK_UNKNOWN_GROUND: return PLAYER_JOB_NIGHT_UNKNOWN;
        default:                        break;
        }
    }

    /* REACHABILITY IS ASKED, NOT ASSUMED, and it is asked the way the mining
     * step asks it -- a place to stand, and a route to that place from where
     * he is now. Refusing here is what stops the player pointing across water
     * and getting a leader who walks into it. */
    stand = adjacent_stand(world, tile, sim->pawn[p].tile);
    if (stand < 0)                                 { return PLAYER_JOB_UNREACHABLE; }
    if (!conn_reachable((int)sim->pawn[p].tile, stand)) {
        return PLAYER_JOB_UNREACHABLE;
    }

    /* SOMEONE ELSE'S WORK IS NOT TAKEN FROM THEM. A colonist already standing
     * at this vein keeps it; the refusal is the honest answer rather than a
     * silent steal that would strand the colonist mid-swing. */
    /* Building is shared work: several hands on one blueprint, so a colonist
     * at the same tile does not refuse him. An unowned job already standing
     * at the tile (a designation) is the one he takes, rather than a twin. */
    slot = -1;
    for (i = 0; i < SIM_MAX_JOBS; ++i) {
        if (sim->job[i].state == (uint8_t)JOB_FREE)   { continue; }
        if (sim->job[i].tile != tile)                 { continue; }
        if (sim->job[i].kind != (uint8_t)kind)        { continue; }
        if ((sim->job[i].owner >= 0) && ((int)sim->job[i].owner != p)) {
            if (kind == JOB_KIND_BUILD) { continue; }
            return PLAYER_JOB_HELD;
        }
        if (slot < 0) { slot = i; }
    }
    if (slot < 0) {
        for (i = 0; i < SIM_MAX_JOBS; ++i) {
            if (sim->job[i].state == (uint8_t)JOB_FREE) { slot = i; break; }
        }
    }
    if (slot < 0)                                  { return PLAYER_JOB_NO_SLOT; }

    need_done(&sim->pawn[p]);
    /* HIS PREVIOUS WORK IS RELEASED FIRST. Pointing at a second tile is a
     * change of mind, not a second job -- a pawn holds one. */
    if (sim->pawn[p].job != (int16_t)slot) { (void)release_job(sim, p); }

    if (kind == JOB_KIND_MINE) { world->desig[tile] = (uint8_t)DESIG_MINE; }
    if (kind == JOB_KIND_DIG)  { world->desig[tile] = (uint8_t)DESIG_DIG; }
    if (kind == JOB_KIND_CHOP) { world->desig[tile] = (uint8_t)DESIG_CHOP; }
    if (kind == JOB_KIND_CUT)  { world->desig[tile] = (uint8_t)DESIG_CUT; }
    /* RAKE and GATHER leave no mark: a food mark is a standing round for the
     * colony, and his own mouthful of work is not an order to them. */
    sim->job[slot].tile        = tile;
    sim->job[slot].state       = (uint8_t)JOB_TAKEN;
    sim->job[slot].owner       = (int16_t)p;
    sim->job[slot].kind        = (uint8_t)kind;
    sim->job[slot].item        = (uint8_t)ITEM_NONE;
    sim->job[slot].was_blocked = 0u;
    if (sim->pawn[p].had_job == 0u) {
        sim->pawn[p].had_job = 1u;
        emit(sim, (uint8_t)EV_FIRST_JOB, p, tile, 0);
    }
    sim->pawn[p].job  = (int16_t)slot;
    sim->pawn[p].work = 0u;
    /* THE WALK IS DROPPED, exactly as `assign_jobs` drops it: the player's
     * held direction and a job's path would otherwise fight over the same
     * pawn, which is the defect the leader's assign_jobs skip exists to
     * prevent. */
    sim->pawn[p].path.len = 0;
    sim->pawn[p].step     = 0;
    return PLAYER_JOB_OK;
}

int sim_pawn_work(const sim_t *sim, const world_t *world, int p, int *pct)
{
    const pawn_t *pw;
    int           j;
    uint8_t       kind;
    unsigned      need;
    unsigned      done;

    if (pct != NULL) { *pct = 0; }
    if ((p < 0) || (p >= SIM_MAX_PAWNS) || (sim->pawn[p].alive == 0u)) { return -1; }
    pw = &sim->pawn[p];
    j  = (int)pw->job;
    if ((j < 0) || (pw->fleeing != 0u))                     { return -1; }
    if ((pw->path.len > 0) && (pw->step < pw->path.len))    { return -1; }   /* walking */
    kind = sim->job[j].kind;
    (void)world;
    if (kind == (uint8_t)JOB_KIND_BUILD) {
        need = SIM_CAMP_BUILD_WORK;
        done = sim->camp.progress;
    } else if (work_blows(kind) != 0u) {
        need = pawn_blows(sim, p, kind);
        done = pw->work;
    } else {
        return -1;
    }
    if (done > need) { done = need; }
    if (pct != NULL) { *pct = (int)((done * 100u) / need); }
    return (int)kind;
}

int sim_leader_work(const sim_t *sim, const world_t *world, int *pct)
{
    if (pct != NULL) { *pct = 0; }
    if (sim->leader < 0) { return -1; }
    return sim_pawn_work(sim, world, sim->leader, pct);
}

void sim_player_job_cancel(sim_t *sim)
{
    if (sim->leader < 0) { return; }
    (void)release_job(sim, sim->leader);
    need_done(&sim->pawn[sim->leader]);
    sim->pawn[sim->leader].work     = 0u;
    sim->pawn[sim->leader].path.len = 0;
    sim->pawn[sim->leader].step     = 0;
}


/* Marking a job unreachable, in one place because it happens on two paths --
 * no stand tile, and A* failing after conn said it was reachable. The
 * EV_JOB_BLOCKED guard is here so neither path can forget it. */
static void block_job(sim_t *sim, int p, int j)
{
    sim->job[j].state = (uint8_t)JOB_BLOCKED;
    sim->job[j].owner = -1;
    sim->pawn[p].job = -1;
    sim->blocked++;
    /* Recorded as a FLAG, not an event. Blocks are overwhelmingly transient --
     * 147 against 139 reopenings measured -- and only a block that never resolves
     * is history. The flag decides which of EV_PERSEVERED or EV_ABANDONED this
     * job eventually produces. */
    sim->job[j].was_blocked = 1u;
}

/* THE SUPPLIER SEAM.
 *
 * A jobless pawn asks for a tile and walks there. MOVEMENT DOES NOT KNOW WHY
 * THE TILE WAS CHOSEN, and that separation is the whole point of the seam:
 * when selection becomes need-driven, only this function changes.
 *
 * SELECTION IS A FOLD OVER THE PAWN'S OWN HISTORY, NOT A DRAW.
 * `idle_destination` below captures the destination set S with
 * `sim_places_capture` and hands `(history, S)` to `sim_idle_fold`. There is
 * no RNG on this path.
 *
 * A PLACE IS A PROPERTY OF THE WORLD: a tile is a place if
 * `desig == DESIG_STOCK` or `ore > 0`. REACHABILITY IS NOT MEMBERSHIP. It is
 * a feasibility check applied here at the caller -- a chosen destination that
 * cannot be walked to falls through to the next preference, which is the walk
 * down S in the loop below, rather than being excluded from S up front.
 *
 * THE FOLD READS NO POSITION AT ALL -- not `from`, not `sim->pawn[p].tile`,
 * not a distance to anything. This is a constraint, not tidiness. The checks
 * all evaluate against ONE captured S; if reachability were membership then
 * S = S(from), the shared set is gone, and "two pawns, different histories,
 * same S" would conflate history with POSITION. Contention moved 1198 -> 1609
 * on that effect alone with no change to job logic.
 *
 * S IS NOT A CONSTANT. It is 12-69 measured and it breathes during a run:
 * mining drops piles and hauling collects them, so its size is a function of
 * where the run is rather than of the map. */
/* THE DESTINATION SET S, materialised from the world.
 *
 * ONE implementation, and it is the same rule the counter and idlestats read:
 * world_is_place(). Building S here rather than testing membership inline is
 * what lets the checks CAPTURE it -- "pawn A's fold evaluated against pawn B's
 * set" is a call with different arguments only if the set is a value. */
/* EVERY job_t FIELD AND EVERY pawn_t.job, folded. Criterion 6's instrument.
 *
 * FIELD BY FIELD RATHER THAN A memcmp OF THE ARRAY: job_t has padding between
 * `kind` and `owner`, and padding is not state -- hashing it would make this
 * check fail on a compiler's layout choice rather than on a write.
 *
 * IT COVERS `owner` AND `pawn_t.job`, THE TWO HALVES OF AN ASSIGNMENT. A
 * disposition that quietly took a job would have to move one of them. */
static uint32_t job_state_hash(const sim_t *sim);

static uint32_t job_state_hash(const sim_t *sim)
{
    uint32_t h = 2166136261u;
    int      i;

    for (i = 0; i < SIM_MAX_JOBS; ++i) {
        h ^= (uint32_t)sim->job[i].tile;             h *= 16777619u;
        h ^= (uint32_t)sim->job[i].state;            h *= 16777619u;
        h ^= (uint32_t)sim->job[i].was_blocked;      h *= 16777619u;
        h ^= (uint32_t)sim->job[i].kind;             h *= 16777619u;
        h ^= (uint32_t)(uint16_t)sim->job[i].owner;  h *= 16777619u;
    }
    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        h ^= (uint32_t)(uint16_t)sim->pawn[i].job;   h *= 16777619u;
    }
    return h;
}

/* S = places U frontier, BUILT IN ONE ASCENDING PASS THAT CLASSIFIES EACH
 * TILE -- not two passes concatenated, and this is the single most likely
 * thing to get wrong here.
 *
 * THE FOLD'S TIE-BREAK DEPENDS ON IT. That tie-break is documented as "ties go
 * to the lowest index in `places`, which build_places fills in ascending tile
 * order -- so ties go to the lowest TILE index." Appending the frontier after
 * the places would destroy that SILENTLY: S stops being in tile order, the
 * documented tie-break quietly becomes a CLASS-order tie-break, every test
 * still passes, and the sentence above stays in the file describing something
 * that is no longer true. One pass keeps tile order true by construction.
 *
 * A TILE CAN SATISFY BOTH PREDICATES -- a stockpile at the edge of the known
 * map is a place AND a frontier tile. PLACE WINS, tested first. It is the
 * stronger claim: the colony has a reason to go there that does not depend on
 * what it has not seen, and scoring it as frontier would add the bias to a
 * destination that has earned its distance honestly. */
int sim_places_capture(const world_t *world, uint16_t *out, uint8_t *class_out,
                       int max)
{
    int k;
    int n = 0;

    for (k = 0; (k < WORLD_CELLS) && (n < max); ++k) {
        uint8_t cls;

        if (world_is_place(world, k))         { cls = (uint8_t)S_PLACE; }
        else if (world_is_frontier(world, k)) { cls = (uint8_t)S_FRONTIER; }
        else                                  { continue; }

        out[n] = (uint16_t)k;
        if (class_out != NULL) { class_out[n] = cls; }
        n++;
    }
    return n;
}

/* THE FOLD. Returns an INDEX INTO `places`, or -1.
 *
 * PURE, and the parameter list is the constraint made structural. It receives
 * the pawn's remembered events and the destination set and NOTHING ELSE --
 * no `sim`, no `world`, no RNG, and above all NO POSITION.
 *
 * WHY NO POSITION, because it is the one a careless edit would undo. A fold that
 * ranks by distance FROM THE PAWN makes "two pawns with different histories
 * chose differently" a statement about where they were standing -- a pawn
 * standing somewhere else is a different input to a distance function -- and
 * contention moved 1198 -> 1609 on that effect alone with no change to job
 * logic.
 *
 * SO THE DISTANCE IS HISTORY-TO-S, NEVER PAWN-TO-S. `from` is not in scope
 * here and that is deliberate; adding it back is the defect.
 *
 * MANHATTAN, and it is not a compromise: a true path cost is measured FROM the
 * pawn, which is barred. Manhattan is blind to walls, which is the CALLER's
 * problem -- reachability is feasibility, applied there.
 *
 * MINIMUM ACROSS THE REMEMBERED EVENTS, NOT SUM. A sum collapses toward the
 * CENTROID of a pawn's history: for one worked seam that is the seam, but for
 * two it is the midpoint, which is somewhere the pawn has never been. Minimum
 * always returns somewhere it has a reason to be, which is what reads on
 * screen.
 *
 * NOT WEIGHTED BY THE MEMORY WEIGHTS. Those weight NOTABILITY; using them as a
 * spatial multiplier would put how memorable an event was and how much it
 * should pull into one number, and two quantities in one number is how a bar
 * stops meaning anything.
 *
 * WHY DISTANCE AND NOT A COUNT AT THE TILE, which is the fold anyone would
 * write first: mining emits at the MINED tile and ore lands on the STAND tile
 * (a miner drops its yield where it stood), so a pawn's events and the
 * piles it created are SYSTEMATICALLY ONE TILE APART AND NEVER EQUAL. "Count
 * my events at this tile" returns zero for every pawn and every member of S,
 * forever: deterministic, but with a tie-break identical across all pawns,
 * implemented-looking and discriminating nothing. The adjacency is a property
 * of the mechanic, not a coincidence, so distance works exactly where equality
 * cannot.
 *
 * TIES GO TO THE LOWEST INDEX IN `places`, which build_places fills in
 * ascending tile order -- so ties go to the lowest TILE index. Deterministic.
 *
 *   > RISK: tile index is row-major, so lowest-index systematically favours the
 *   > TOP-LEFT of the map in every tie, and Manhattan over a set of 12-69 ties
 *   > often. Pawns quietly drifting toward one corner is the class that passes
 *   > every automated check and is obvious to a person in seconds.
 *
 * EMPTY MEMORY takes index 0 rather than refusing to move. Every pawn with no
 * history gets the same answer, which is the fold working and not degeneracy:
 * pawns with DIFFERENT histories should differ, and these have identical --
 * empty -- ones. Refusing instead would leave a history-less pawn standing
 * still. */
/* THE TWO SCORE ADJUSTMENTS, TOGETHER, BECAUSE THEY ARE THE SAME KIND OF THING
 * AND THE COMPLEXITY LIMIT ASKED. Both add to a score where LOWEST WINS, so both
 * make a tile LESS attractive.
 *
 * THE FRONTIER'S PRICE: a frontier tile scores its distance-to-history plus a
 * constant, so it competes with places on the same scale rather than on a rule
 * of its own.
 *
 * THE CLAIM PENALTY -- "don't go where someone's already going", and it is the
 * FIRST INTER-PAWN TERM THIS FOLD HAS EVER HAD. Every earlier option scored a
 * tile on one pawn's own view alone, which is why the frontier constant could
 * not express coordination however it was valued.
 *
 * "Scores lower" is a larger number here, and the sign inverts between the
 * design sentence and this code. Reading the phrase straight into the
 * comparison would produce a colony that CONVERGES on claimed tiles -- the exact
 * opposite of the intent, and a defect that would still satisfy a check asking
 * only whether the term changed anything.
 *
 * `claims` AND `classes` ARE BOTH PART OF THE SET, which is what keeps the fold
 * pure: it still reads only `memory` and what it was handed. A NULL `claims` is
 * the undiscounted ranking, which the measurement calls for. */
static int fold_adjust(int d_min, const uint8_t *classes,
                       const uint8_t *claims, int i)
{
    if ((classes != NULL) && (classes[i] == (uint8_t)S_FRONTIER)) {
        d_min += FOLD_FRONTIER_BIAS;
    }
    if ((claims != NULL) && (claims[i] != 0u)) {
        d_min += FOLD_CLAIM_PENALTY;
    }
    return d_min;
}

int sim_idle_fold(const chron_event_t *memory, int n_memory,
                  const uint16_t *places, const uint8_t *classes,
                  const uint8_t *claims, int n_places, int *ties_out)
{
    int best   = -1;
    int best_d = 1 << 30;
    int ties   = 0;
    int i;

    if (ties_out != NULL) { *ties_out = 0; }
    if (n_places <= 0) { return -1; }
    if (n_memory <= 0) { return 0; }

    for (i = 0; i < n_places; ++i) {
        int pc    = (int)places[i] % WORLD_W;
        int pr    = (int)places[i] / WORLD_W;
        int d_min = 1 << 30;
        int k;

        for (k = 0; k < n_memory; ++k) {
            int hc = (int)memory[k].place % WORLD_W;
            int hr = (int)memory[k].place / WORLD_W;
            int dc = pc - hc;
            int dr = pr - hr;
            int d  = ((dc < 0) ? -dc : dc) + ((dr < 0) ? -dr : dr);

            if (d < d_min) { d_min = d; }
        }
        /* THE FRONTIER'S PRICE. A frontier tile scores its
         * distance-to-history plus a constant, so it competes with places on
         * the same scale rather than on a rule of its own.
         *
         * THE CLASS COMES FROM S, NOT FROM THE WORLD. That is what keeps this
         * function pure: it still reads `memory` and the set it was handed,
         * and `classes` is part of the set. */
        d_min = fold_adjust(d_min, classes, claims, i);
        /* STRICTLY LESS-THAN, so the FIRST member at the minimum wins and the
         * tie-break is "lowest tile index". `ties` counts how many members
         * shared that minimum -- an OUTPUT ONLY. It does not reach the return
         * value, and the fold stays a pure function of (memory, places): the
         * constraint is about what the fold READS, and this reads nothing new. */
        if (d_min < best_d) { best_d = d_min; best = i; ties = 1; }
        else if (d_min == best_d) { ties++; }
        else { (void)0; }
    }
    if (ties_out != NULL) { *ties_out = ties; }
    return best;
}

/* THE CALLER. Builds S, resolves the pawn's history, folds, and applies
 * FEASIBILITY -- which belongs here and not in the rule.
 *
 * THE HISTORY LOOKUP MUST NOT CREATE A REF. chron_ref_for() interns on miss,
 * and this runs in the tick loop: a pawn that has never emitted would acquire
 * a ref from an idle decision, and the ref table is written into the chronicle
 * prologue at the next flush. That would make what lands on disk a function of
 * how pawns idled. chron_ref_find() answers without writing, and a pawn with
 * no ref simply has no history -- which is the empty-memory case the fold
 * already handles.
 *
 * REJECTED CANDIDATES FALL THROUGH TO THE NEXT PREFERENCE rather than ending
 * the pick. The compaction preserves ascending tile order so the
 * documented tie-break stays true across retries. */
/* S's TWO CLASSES AT ONE CAPTURE. Split out for the complexity limit, and it
 * reads better named: this is what the fold was handed. */
static void record_s_classes(sim_t *sim)
{
    uint32_t places   = 0u;
    uint32_t frontier = 0u;
    int      i;

    for (i = 0; i < sim->place_n; ++i) {
        if (sim->place_class[i] == (uint8_t)S_FRONTIER) { frontier++; }
        else                                            { places++; }
    }
    if ((sim->s_captures == 0u) || (places < sim->s_places_min)) {
        sim->s_places_min = places;
    }
    if ((sim->s_captures == 0u) || (frontier < sim->s_frontier_min)) {
        sim->s_frontier_min = frontier;
    }
    if (places > sim->s_places_max)     { sim->s_places_max = places; }
    if (frontier > sim->s_frontier_max) { sim->s_frontier_max = frontier; }
    sim->s_frontier_sum += frontier;
    sim->s_captures++;
}


/* WHERE A COLONIST WITH NO JOB GOES, WHICH IS NOW USUALLY NOWHERE.
 *
 * Idle means not doing anything: a jobless colonist no longer drifts toward the
 * frontier. Idle and Explore had been one behaviour reached by two routes
 * (idle pawns drifted to the frontier because they had nothing else to do), and
 * scoring tweaks failed to separate them. This stops them being the same code
 * path.
 *
 * THE ORDER IS WHAT BUYS THE DRIFT NOW. A pawn explores while it is under an
 * explore order and has not finished; otherwise it stands where it is. Its
 * needs are met before it is ever idle (need_step, through the needs seam).
 *
 * The minimal reading was taken: standing still is what falls out of REMOVING
 * the drift. "Stay put near home" and "walk somewhere first and then stop" would
 * each require ADDING behaviour; they are open alternatives, not rejected ones. */
/* WHERE AN EXPLORER GOES, WHICH IS NO LONGER WHERE AN IDLE PAWN WOULD.
 *
 * Measured at eight of eight seeds, the order gave up frontier ground and
 * gained interior ground -- the opposite of what an explore verb should do.
 * `idle_destination` scores a frontier tile by distance from THAT PAWN'S OWN
 * HISTORY, so a pawn that has been somewhere new recently is happy anywhere;
 * nothing in it points away from home.
 *
 * SO AN EXPLORER PICKS THE REACHABLE FRONTIER TILE FURTHEST FROM `pawn[0]`'s
 * CURRENT TILE. Distance from a shared anchor is the term that was missing.
 *
 * Known weaknesses of that anchor, not fixed here:
 *
 * (a) THE ANCHOR MOVES. There is no colony-start tile in `sim_t` at all, and
 * `pawn[0].tile` is a live position, so "furthest" is measured from a point that
 * walks around during the run and the target's meaning drifts with it.
 *
 * (b) `pawn[0]` IS NOT THE LEADER. `sim->leader` is its own field. The anchor is
 * whichever pawn happens to be first in the roster.
 *
 * The bearing term below replaces the shared anchor; whatever replaces it must
 * state its anchor explicitly.
 *
 * THE CLAIM DISCOUNT IS KEPT. A tile another pawn is already walking to costs
 * `FOLD_CLAIM_PENALTY` in tiles of distance, so two explorers still spread
 * rather than following each other -- but the penalty can no longer pull a pawn
 * INWARD past a nearer free tile, because nearer is now worse.
 *
 * The order has no mechanism of its own beyond this: furthest-frontier is the
 * smallest thing that points outward. */
/* THE PICKER'S RANKING, ONE PASS, WITH THE CLAIM TERM ON OR OFF.
 *
 * SPLIT OUT SO THE CLAIM-TERM QUESTION CAN BE ASKED OF THE PICKER BY CALLING THE
 * REAL RANKING TWICE, not by modelling it. sim.h states the rule where the fold
 * is made public: a measurement that re-implemented the ranking would be
 * measuring a copy. It holds here for the same reason. */
/* HOW FAR ONE BEARING SITS FROM ANOTHER, IN 45-DEGREE STEPS.
 *
 * The sectors are a RING, so the distance between 0 and 7 is one step, not
 * seven. Getting that wrong would make two adjacent headings look like the
 * furthest possible pair. Runs 0 to 4. */
static int bearing_gap(int a, int b)
{
    int d = a - b;

    if (d < 0) { d = -d; }
    if (d > 4) { d = 8 - d; }
    return d;
}

/* Set by idle_where for its own turn: where an explorer may go (explore_near). */
static const uint8_t *g_explore_near;
/* colony_side is worked out at most once a tick; sim_tick clears this. */
static int g_side_fresh;
static int g_side_dry;

static int explore_rank(const sim_t *sim, int n, int hc, int hr,
                        int use_claim, int head)
{
    int  best = -1;
    long best_score = 0L;
    int  from = (hr * WORLD_W) + hc;
    int  i;

    for (i = 0; i < n; ++i) {
        int  c;
        int  r;
        int  sect;
        long d;

        if (sim->place_class[i] != (uint8_t)S_FRONTIER) { continue; }
        /* ONLY GROUND HE CAN WALK TO NOW. Furthest-first favours frontier seen
         * across water -- a cut-off bar, a stranger's far patch -- and an
         * unreachable pick has no path, so he stood and re-picked the same
         * tile every repick, for good. The idle fold has always tested this. */
        if ((int)sim->place[i] == from)                   { continue; }
        if (!conn_reachable(from, (int)sim->place[i]))    { continue; }
        if ((g_explore_near != NULL) && (g_explore_near[sim->place[i]] == 0u)) { continue; }
        c = (int)sim->place[i] % WORLD_W;
        r = (int)sim->place[i] / WORLD_W;
        d = (long)((c > hc) ? (c - hc) : (hc - c))
          + (long)((r > hr) ? (r - hr) : (hr - r));
        /* THE BEARING TERM. `hc`/`hr` is THIS explorer's own tile, so
         * the sector is the direction it would be walking, and the penalty
         * holds it to the heading its roster index gave it. */
        sect = world_sector(c, r, hc, hr);
        if (sect >= 0) {
            d -= (long)EXPLORE_BEARING_PENALTY * (long)bearing_gap(sect, head);
        }
        if ((use_claim != 0) && (sim->place_claim[i] != 0u)) {
            d -= (long)FOLD_CLAIM_PENALTY;
        }
        /* Ground on the wrong bearing scores below nothing and still counts. */
        if ((best < 0) || (d > best_score)) { best_score = d; best = i; }
    }
    return best;
}

/* WHAT THE PICKER WAS HANDED, AND WHETHER THE CLAIM TERM MOVED IT.
 *
 * These are not the idle fold's numbers and must not be read as them.
 * `fold_decisions` and `fold_claim_changed` count what the IDLE FOLD did, and
 * an ordered colonist no longer reaches the fold -- measured at 12,000 ticks
 * across eight seeds: 25 to 447 fold decisions before the explore picker, ZERO
 * after it. Feeding the picker's decisions into the fold's counters would
 * refill an existing series with a different population wearing the old name.
 * Separate counters, and `tools/roam.c` prints them on their own line. */
static void explore_note(sim_t *sim, int n, int hc, int hr, int best,
                         int head)
{
    uint32_t frontier = 0u;
    int      i;

    for (i = 0; i < n; ++i) {
        if (sim->place_class[i] == (uint8_t)S_FRONTIER) { frontier++; }
    }
    if (frontier > sim->explore_pick_frontier_max) {
        sim->explore_pick_frontier_max = frontier;
    }
    /* NO FRONTIER MEANS NO PICK TO CHANGE. Counting it as a decision would put
     * the claim term's rate over a denominator that includes the ticks it
     * could not have acted on. */
    if (frontier == 0u) { return; }
    sim->explore_pick_decisions++;
    if (explore_rank(sim, n, hc, hr, 0, head) != best) {
        sim->explore_pick_changed++;
    }
}

static int32_t explore_destination(sim_t *sim, const world_t *world, int p)
{
    int n = sim->place_n;
    int best;
    int hc;
    int hr;
    int head;

    (void)world;
    if (n < 1) { return -1; }
    mark_claims(sim, p, n);
    sim->explore_pick_captures++;
    /* THE ANCHOR IS THIS EXPLORER'S OWN TILE, not `pawn[0]`'s. One shared anchor
     * made every explorer rank identically; the colony took one side of the map and
     * abandoned the other. */
    hc = (int)sim->pawn[p].tile % WORLD_W;
    hr = (int)sim->pawn[p].tile / WORLD_W;
    /* THE HEADING IS THE ROSTER INDEX SPREAD ROUND THE RING. Derived rather
     * than stored, so nothing is added to `sim_t` and the save format is
     * untouched.
     *
     * `p % 8` stopped working when the colony became three. At seven it handed out
     * headings 0..6 and the colony fanned across seven of the eight sectors. At
     * three it hands out 0, 1 and 2: three ADJACENT sectors, ninety degrees of the
     * compass, every explorer walking much the same way. The criterion is the
     * largest-sector share falling, and the mechanism would have gone on running
     * while measuring nothing.
     *
     * `(p * 8) / pawn_n` spreads whatever roster there is over the whole ring:
     * three gives 0, 2, 5 -- a hundred and thirty-five degrees apart at the
     * narrowest -- and SEVEN GIVES 0..6 AGAIN, exactly what it did before, so
     * this is the old rule generalised rather than a new one. */
    head = (sim->pawn_n > 0) ? ((p * 8) / sim->pawn_n) % 8 : (p % 8);
    best = explore_rank(sim, n, hc, hr, 1, head);
    /* NOTED BEFORE THE EARLY RETURN, not after it. The picker returning -1 is "fog
     * left no frontier" and is exactly the case the max must be able to report as a
     * real zero -- noting it below the `best < 0` line would count only the ticks
     * that found something. */
    explore_note(sim, n, hc, hr, best, head);
    if (best < 0) { return -1; }
    return (int32_t)sim->place[best];
}

/* A COLONIST WITH NO ORDER YET: joined, not the leader, given no role and no
 * explore. Such a colonist is a general hand, so a designated job in
 * the queue IS its order: assign_jobs hands it one before this is ever asked,
 * and this only decides where it stands while the queue has nothing for it --
 * at the fire, or at the leader's side. */
static int unordered(const sim_t *sim, int p)
{
    const pawn_t *pw = &sim->pawn[p];

    return (p != sim->leader) && (pw->joined != 0u) && (pw->roles == 0u) &&
           (sim->explore == 0u);
}

/* A free place by the leader: the ring next to him stays clear, and from there
 * out every other tile is taken, the nearest to where `p` is. */
static int32_t side_seat(const sim_t *sim, const world_t *world, int p, int32_t him)
{
    int from = (int)sim->pawn[p].tile;
    int hc   = (int)him % WORLD_W;
    int hr   = (int)him / WORLD_W;
    int r;

    for (r = 2; r <= SIM_FOLLOW_NEAR; ++r) {
        int best   = -1;
        int best_d = COST_MAX;
        int dr;

        for (dr = -r; dr <= r; ++dr) {
            int dc;

            for (dc = -r; dc <= r; ++dc) {
                int c  = hc + dc;
                int rr = hr + dr;
                int t;
                int d;

                if ((dc != -r) && (dc != r) && (dr != -r) && (dr != r))       { continue; }
                if ((((dc + r) ^ (dr + r)) & 1) != 0)                        { continue; }
                if ((c < 0) || (rr < 0) || (c >= WORLD_W) || (rr >= WORLD_H)) { continue; }
                t = world_idx(c, rr);
                d = manhattan_cost((int32_t)from, (int32_t)t);
                if ((d >= best_d) || !world_is_walkable(world, t) ||
                    (world_water_state(world, t) != WATER_DRY) || seat_taken(sim, p, t) ||
                    !conn_reachable(from, t))                                 { continue; }
                best = t;
                best_d = d;
            }
        }
        if (best >= 0) { return (int32_t)best; }
    }
    /* No room out there: any free tile round him, as round a fire. */
    return (int32_t)fire_seat(sim, world, p, him, from, SIM_FOLLOW_NEAR, 0);
}

/* Where it goes: to the fire if one burns, otherwise to the leader's side,
 * standing once it is there. */
static int32_t follow_where(const sim_t *sim, const world_t *world, int p)
{
    int32_t here = sim->pawn[p].tile;
    int32_t him;
    int     fire = nearest_fire_tile(sim, world, p);

    if (fire >= 0)                                                  { return (int32_t)fire; }
    if ((sim->leader < 0) || (sim->pawn[sim->leader].alive == 0u)) { return -1; }
    him = sim->pawn[sim->leader].tile;
    if (chebyshev(here, him) <= SIM_FOLLOW_NEAR)                    { return -1; }
    return side_seat(sim, world, p, him);
}

static const uint8_t *explore_near(const sim_t *sim, const world_t *world);

static int32_t idle_where(sim_t *sim, const world_t *world, int p)
{
    /* Needs outrank idling and an explore order's walks alike: need_step runs
     * before a jobless pawn gets here. */
    /* Needs are met before a pawn is ever idle (need_step, through the needs
     * seam `need_destination`), so an idle pawn with no order stands. */
    if (sim->explore == 0u) {
        return -1;
    }
    if (sim->pawn[p].explore_state == (uint8_t)EXPLORE_DONE) {
        return -1;
    }
    {
        int32_t e;

        sim->place_n = sim_places_capture(world, sim->place, sim->place_class,
                                          WORLD_CELLS);
        g_explore_near = explore_near(sim, world);
        e = explore_destination(sim, world, p);
        if (e >= 0) { g_explore_near = NULL; return e; }
        /* All that is left lies across ground the tide will take: done. */
        if (g_explore_near != NULL) { g_explore_near = NULL; return -1; }
    }
    /* NO FRONTIER LEFT IS WHAT ENDS AN EXPLORE ORDER, and the idle
     * fold is what reports it by returning -1. */
    return idle_destination(sim, world, p);
}

static int32_t idle_destination(sim_t *sim, const world_t *world, int p)
{
    dossier_t hist;
    ent_ref_t ref;
    int32_t   from = sim->pawn[p].tile;
    int       n;

    sim->idle_folds++;
    sim->place_n = sim_places_capture(world, sim->place, sim->place_class,
                                      WORLD_CELLS);
    record_s_classes(sim);
    if (sim->place_n == 0) { return -1; }

    (void)memset(&hist, 0, sizeof hist);
    if (chron_ref_find(ent_key_make(chron_run_ordinal(), sim->pawn[p].id), &ref)) {
        dossier_build_one(sim->chron_path, ref, &hist);
    }
    if (hist.n_memory == 0) { sim->idle_folds_empty++; }

    n = sim->place_n;
    while (n > 0) {
        int     ties = 0;
        int     i;

        /* THE DISCOUNT APPLIES ONLY UNDER ORDERS: the colony coordinates only when
         * ordered.
         *
         * WITHOUT THIS GATE THE TERM APPLIES TO EVERY IDLE PICK, so an ordered
         * colony and an unordered one both improve and any comparison of exactly those
         * two arms stays at zero however well the mechanism works. Measured before the
         * gate: coverage rose at six of eight seeds in BOTH arms and their difference
         * stayed nothing.
         *
         * The gate is admittedly artificial: there is no in-world reason colonists only
         * stop treading on each other's toes when told to. */
        mark_claims(sim, p, n);
        i = sim_idle_fold(hist.memory, hist.n_memory, sim->place,
                          sim->place_class, claims_for(sim), n, &ties);
        /* THE SAME FOLD AGAIN WITH THE TERM OFF, AGAINST THE SAME
         * CAPTURED SET, AND THE COMPARISON IS OF THE RETURNED INDEX.
         *
         * IT CALLS THE REAL FUNCTION TWICE RATHER THAN MODELLING THE
         * UNDISCOUNTED RANKING. The fold is public (see sim.h) for exactly this: a
         * measurement that re-implemented the ranking would be measuring a copy. The
         * obvious way to write this row is the copy, and it would pass every check
         * while measuring nothing real.
         *
         * THE ARGMAX IS THE QUANTITY, NOT THE SCORE. A term that shifts scores
         * without changing any choice has done nothing to the world.
         *
         * THE COST IS ONE EXTRA FOLD PER IDLE REPICK, and a repick is
         * `SIM_IDLE_REPICK` ticks apart per pawn -- not a per-tick path. */
        count_claim_effect(sim, &hist, n, i);
        int32_t dst;

        if (i < 0) { return -1; }
        dst = (int32_t)sim->place[i];
        if ((dst != from) && conn_reachable((int)from, (int)dst)) {
            int d;

            if (ties > 1) { sim->idle_ties++; }
            sim->idle_dest_n++;
            for (d = 0; d < sim->idle_dest_distinct; ++d) {
                if (sim->idle_dest[d] == (uint16_t)dst) { break; }
            }
            if ((d == sim->idle_dest_distinct) &&
                (sim->idle_dest_distinct < 32)) {
                sim->idle_dest[sim->idle_dest_distinct] = (uint16_t)dst;
                sim->idle_dest_distinct++;
            }
            return dst;
        }
        if (i < (n - 1)) {
            /* BOTH COLUMNS, OR S SILENTLY DESYNCHRONISES. Compacting `place`
             * without `place_class` leaves every entry past `i` carrying the
             * class of its neighbour -- a parallel array that stopped being
             * updated, and one that would misprice retries rather
             * than crash. */
            (void)memmove(&sim->place[i], &sim->place[i + 1],
                          (size_t)((n - 1) - i) * sizeof sim->place[0]);
            (void)memmove(&sim->place_class[i], &sim->place_class[i + 1],
                          (size_t)((n - 1) - i) * sizeof sim->place_class[0]);
        }
        n--;
    }
    return -1;
}

/* One tick for a pawn the job system has no work for.
 *
 * DISPOSITION FILLS GAPS AND NEVER OVERRIDES: this runs only where
 * move_pawns() previously did nothing at all, and it touches no job state. A
 * pawn that acquires a job mid-walk drops the walk -- assign_jobs() already
 * clears `path.len` and `step` when it assigns, so that holds by construction
 * rather than by anything added here.
 *
 * A leftover path from a job blocked mid-walk is WALKED OUT rather than
 * discarded. It is a real path to a real reachable tile; mining only ever
 * turns wall into floor, and the one thing that CAN make a stale path
 * unwalkable -- the tide going deep over it -- is caught at the
 * step by advance_along_path, which clears the path instead of taking it.
 * Noted because it means the first idle walk after a block was not the
 * supplier's choice. */
static void idle_step(sim_t *sim, const world_t *world, int p, int *paths_this_tick,
                      sim_profile_t *prof)
{
    pawn_t *pawn = &sim->pawn[p];
    int32_t dst;

    if (pawn->idle_wait > 0u) {
        pawn->idle_wait--;
        if (pawn->path.len > 0) { (void)advance_along_path(world, pawn); }
        return;
    }
    /* Idle pathing takes from the same per-tick budget as job pathing and
     * yields to it: this runs after the job loop has had its turn. An idle
     * pawn that cannot get a slot simply waits out another period. */
    if (*paths_this_tick >= SIM_PATH_CAP) {
        sim->path_overflow++;
        return;
    }
    {
        /* THE FIRST FILE I/O IN THE TICK LOOP, bracketed for that reason.
         * An earlier chronicle read had a cost that lay in how often it was called;
         * this one is per repick rather than per frame, which is an argument and not a
         * measurement until the bracket reports. */
        uint64_t t0 = now_us();
        uint32_t j0 = job_state_hash(sim);

        dst = idle_where(sim, world, p);
        /* AND AT NIGHT THE FIRE IS WHERE THEY GO. Work slows or stops and people come
         * to the fire; that needs no second pathfinder: the drift already walks to a
         * tile, so night changes WHICH tile and nothing else. */
        if (unordered(sim, p) != 0) {
            dst = follow_where(sim, world, p);
        } else if (sim_is_night(sim) != 0) {
            int at_fire = nearest_fire_tile(sim, world, p);

            if (at_fire >= 0) { dst = (int32_t)at_fire; }
        } else if ((sim->explore == 0u) && (sim_heat_on(sim, world) != 0)) {
            /* AND IN THE HEAT OF THE DAY, THE SHADE. Same drift, a different
             * tile: out of the sun, thirst runs slower (sim_thirst_16). */
            int shade = nearest_shade_tile(sim, world, (int)pawn->tile);

            if (shade >= 0) { dst = (int32_t)shade; }
        }

        /* Measured AT THE CALL rather than argued from a reading: immediately before and
         * immediately after, within the tick. */
        sim->c6_checks++;
        if (job_state_hash(sim) != j0) { sim->c6_writes++; }

        prof->us_idle_fold += (uint32_t)(now_us() - t0);
    }
    /* THE PICK IS RECORDED HERE BECAUSE HERE IS WHERE IT IS ANSWERABLE.
     * `world_is_frontier` requires walkability, and the tile is walkable NOW --
     * at the drowning it will not be, which is what made the one-point version
     * of this measurement vacuous. A destination of -1 clears the record so a
     * stale pick cannot be read as a fresh one. */
    pawn->idle_dst = dst;
    pawn->idle_dst_frontier = ((dst >= 0)
                               && world_is_frontier(world, (int)dst)) ? 1u : 0u;
    /* A COLONIST UNDER ORDERS CHOOSES AGAIN SOONER THAN AN IDLE ONE. It does not
     * need to be as responsive as the immediate order: about 15 seconds.
     *
     * THE SAME TIMER THAT DELAYED THE ORDER ITSELF, ONE STEP LATER. Clearing
     * `idle_wait` in `sim_explore_order` made the ORDER instant; nothing
     * cleared it BETWEEN LEGS, so a colonist walked, arrived, and then stood
     * for the full 1,500 ticks before choosing again.
     *
     * ORDERED ONLY. An idle colonist keeps `SIM_IDLE_REPICK` exactly as it was. */
    pawn->idle_wait = (uint16_t)(((sim->explore != 0u)
                                  && (pawn->explore_state
                                      != (uint8_t)EXPLORE_DONE))
                                 ? SIM_EXPLORE_REPICK : SIM_IDLE_REPICK);
    if (unordered(sim, p) != 0) { pawn->idle_wait = (uint16_t)SIM_FOLLOW_REPICK; }
    /* THE ORDER RIDES THE DRIFT THAT WAS ALREADY HERE.
     *
     * Explore reuses this movement rather than getting its own: a colonist under
     * orders and a colonist with nothing to do walk to the same tile by the same
     * rule -- the order changes who drifts and when, not where they go. The verb
     * then means "be idle on purpose". NOTHING IS DUPLICATED, which matters because
     * duplicated rules are a defect class this codebase has produced repeatedly.
     *
     * SO THERE IS NO SECOND PATHFINDER AND NO SECOND FRONTIER PREDICATE HERE.
     * `idle_destination` already scores `S_FRONTIER` tiles against places, on a bias
     * chosen for that purpose (see sim.h).
     *
     * WHAT THE ORDER ADDS IS AN ENDING, WHICH THE DRIFT HAS NEVER HAD.
     * `dst < 0` means the fold offered nothing -- no place and no frontier
     * left to walk toward. That is the local form of "the fog stopped
     * retreating", and it is where the order finishes and the walk home
     * begins. */
    if (sim->explore != 0u) {
        if (pawn->explore_state == (uint8_t)EXPLORE_NONE) {
            pawn->explore_state = (uint8_t)EXPLORE_OUT;
        }
        if ((pawn->explore_state == (uint8_t)EXPLORE_OUT) && (dst < 0)) {
            /* COUNTED HERE BECAUSE THE ENDING IS THE ABSENT OBSERVABLE. A run
             * where the order ended and the pawn is not yet home reads exactly
             * like a run where it never ended, unless the end is recorded when
             * it happens -- arrivals alone cannot separate them (16.5b). */
            pawn->explore_state = (uint8_t)EXPLORE_HOME;
            sim->explore_ends++;
        }
    }
    if (pawn->explore_state == (uint8_t)EXPLORE_HOME) {
        /* WHEN THEY HAVE FINISHED THAT THEY RETURN TO THE LEADER -- the only genuinely
         * new movement here.
         *
         * THE LEADER IS A MOVING DESTINATION, so this is re-asked every repick
         * rather than stored as a waypoint. No leader is not an error: the
         * headless scenario never sets one, and a pawn with nowhere to return
         * to simply stops exploring rather than standing forever in a state
         * that cannot end. */
        if (sim->leader < 0) {
            pawn->explore_state = (uint8_t)EXPLORE_DONE;
            return;
        }
        dst = sim->pawn[sim->leader].tile;
        if (chebyshev(dst, pawn->tile) <= SIM_FOLLOW_NEAR) {
            pawn->explore_state = (uint8_t)EXPLORE_DONE;
            sim->explore_homes++;
            return;
        }
    }
    if (dst < 0) { return; }
    (*paths_this_tick)++;
    /* BRACKETED INTO us_path, like the job-side call. It was not at first, so
     * us_path covered 79.4% of A* calls and the missing fifth sat inside
     * movement. An A* call is an A* call whoever asked for it. */
    {
        uint64_t t0 = now_us();
        int      ok = path_find(world, (int)pawn->tile, (int)dst, &pawn->path);

        prof->us_path += (uint32_t)(now_us() - t0);
        if (ok) {
            pawn->step = 0;
            sim->idle_picks++;
        }
    }
}

/* WHERE TO PUT SOMETHING DOWN: the nearest tile, walking from `from`, that is
 * dry now, open floor (not a stockpile or the camp), and at or above
 * `min_band`; with `empty`, nothing lies there yet. Breadth-first in
 * N, E, S, W order, so it is deterministic. -1 if there is none.
 *
 * THE THRESHOLD IS A BAND AND NOT A FLAG, because its two callers want two
 * different answers to "high enough": a dropped load wants ground the
 * sea will not take it off (the SITE's spring high, truth), and somewhere to
 * lie down wants ground the colony BELIEVES is safe. A boolean would have made
 * one of those silently wrong. 0 asks for no height at all. */
static int put_down_spot(const sim_t *sim, const world_t *world, int from,
                         uint16_t min_band, int empty)
{
    static uint16_t stamp[WORLD_CELLS];
    static uint16_t cur;
    static int32_t  queue[WORLD_CELLS];
    int             head = 0;
    int             tail = 0;

    cur++;
    if (cur == 0u) { (void)memset(stamp, 0, sizeof stamp); cur = 1u; }
    queue[tail++] = (int32_t)from;
    stamp[from] = cur;
    while (head < tail) {
        int     idx = (int)queue[head++];
        int     row = idx / WORLD_W;
        int     col = idx % WORLD_W;
        uint8_t k   = world->kind[idx];
        int     nbr[4];
        int     d;

        if (((k == (uint8_t)K_FLOOR) || (k == (uint8_t)K_RUBBLE)) &&
            (world_water_state(world, idx) == WATER_DRY) &&
            (world->desig[idx] != DESIG_STOCK) && !sim_is_camp_tile(sim, (int32_t)idx) &&
            (world_band(world, idx) >= min_band) &&
            ((empty == 0) || (world_items_all(world, idx) == 0u))) {
            return idx;
        }
        nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
        nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
        nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
        nbr[3] = (col > 0)             ? (idx - 1)       : -1;
        for (d = 0; d < 4; ++d) {
            int n = nbr[d];

            if ((n < 0) || (stamp[n] == cur))  { continue; }
            if (!world_is_walkable(world, n))  { continue; }
            stamp[n] = cur;
            queue[tail++] = (int32_t)n;
        }
    }
    return -1;
}

/* A CARRIER THAT HAS WAITED LONG ENOUGH puts its load down on dry high ground
 * near where it waits, and is free for work again: the load is a loose pile
 * the haulers take once a stockpile has room. Returns 1 while it is at it. */
static int put_down_load(sim_t *sim, world_t *world, int p, int *paths_this_tick)
{
    pawn_t *pawn = &sim->pawn[p];
    int     spot = put_down_spot(sim, world, (int)pawn->tile,
                                 (uint16_t)world->site.tide_bands, 1);

    if (spot < 0) { spot = put_down_spot(sim, world, (int)pawn->tile, 0u, 1); }
    if (spot < 0) { return 0; }
    if ((pawn->path.len > 0) && (pawn->path.step[pawn->path.len - 1] == (int32_t)spot)) {
        (void)advance_along_path(world, pawn);
        return 1;
    }
    if (spot == (int)pawn->tile) {
        drop_items(sim, world, spot, (int)pawn->carry_kind, (uint32_t)pawn->carry);
        pawn->carry      = 0u;
        pawn->haul_state = (uint8_t)HAUL_NONE;
        pawn->full_told  = 0u;
        return 1;
    }
    if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return 1; }
    (*paths_this_tick)++;
    if (path_find(world, (int)pawn->tile, spot, &pawn->path)) { pawn->step = 0; }
    return 1;
}

/* A CARRYING PAWN, walking to a stockpile or waiting at one.
 *
 * It is deliberately NOT a job: there is no work here, only a pawn with
 * something in its hands and somewhere to be. And it is deliberately not idle --
 * idle_step must not touch a pawn in this state, or a hauler would be sent
 * wandering with ore in hand by a system built for pawns that have nothing to
 * do. */
static void haul_step(sim_t *sim, world_t *world, int p, int *paths_this_tick)
{
    pawn_t *pawn = &sim->pawn[p];
    int     dest;

    /* The fire's carrier is dispatched before the camp's re-check below,
     * which would otherwise claim its wood for the blueprint mid-walk. */
    if ((pawn->haul_state == (uint8_t)HAUL_FETCH_FIRE) ||
        (pawn->haul_state == (uint8_t)HAUL_TO_FIRE)) {
        fire_feed_step(sim, world, p, paths_this_tick);
        return;
    }
    /* A load the camp still needs goes back to the camp once it can be
     * walked to -- a carrier sent to the stockpile because the camp was cut
     * off (or left waiting at a full one) re-checks rather than waiting for
     * ever. The camp's reachability is conn's labels only; cheap per tick. */
    if ((pawn->haul_state != (uint8_t)HAUL_TO_SITE) && (pawn->carry > 0u) &&
        (want_for_build(sim, (int)pawn->carry_kind, p) > 0u) &&
        (nearest_build_tile(sim, world, (int)pawn->tile,
                            (int)pawn->carry_kind, p) >= 0)) {
        pawn->haul_state = (uint8_t)HAUL_TO_SITE;
        pawn->path.len   = 0;
        pawn->full_told  = 0u;
        pawn->idle_wait  = 0u;   /* site_step's backoff; clear of idle leftovers */
    }
    if (pawn->haul_state == (uint8_t)HAUL_TO_SITE) {
        if (site_step(sim, world, p, paths_this_tick) != 0) { return; }
        /* The camp no longer wants it: it goes to the stockpile. */
        pawn->haul_state = (uint8_t)HAUL_TO_STOCK;
        pawn->path.len   = 0;
    }
    if (pawn->carry == 0u) { pawn->haul_state = (uint8_t)HAUL_NONE; return; }
    dest = nearest_stock(world, (int)pawn->tile, 1);
    if (dest < 0) {
        if (pawn->full_told == 0u) {
            pawn->full_told = 1u;
            pawn->idle_wait = (uint16_t)SIM_FULL_WAIT_TICKS;
            sim_tell(sim, (uint8_t)SEV_STOCKPILE_FULL, p, pawn->tile, 0);
        }
        /* EVERY STOCKPILE TILE IS FULL. The pawn holds what it has and waits
         * at the stockpile for SIM_FULL_WAIT_TICKS (idle_wait is free while
         * it carries), then puts the load down nearby rather than standing
         * there for ever. */
        pawn->haul_state = (uint8_t)HAUL_WAITING;
        if (pawn->idle_wait == 0u) {
            (void)put_down_load(sim, world, p, paths_this_tick);
            return;
        }
        pawn->idle_wait--;
        dest = nearest_stock(world, (int)pawn->tile, 0);
        if (dest < 0) { return; }          /* no stockpile at all: stand still */
        if ((int)pawn->tile == dest) { return; }   /* already at the edge */
    } else {
        pawn->haul_state = (uint8_t)HAUL_TO_STOCK;
        pawn->full_told  = 0u;
        if ((int)pawn->tile == dest) {
            /* DEPOSIT. Ore in a stockpile is ore ON THAT TILE -- the same
             * array mining drops into -- so capacity comes from area and falls out of the
             * per-tile limit, and clearing a stockpile returns its ore to the ground with
             * no code at all: removing the designation leaves the piles where they are. */
            uint32_t room = SIM_STOCK_PER_TILE - stock_load(world, dest);
            uint32_t put  = ((uint32_t)pawn->carry < room)
                            ? (uint32_t)pawn->carry : room;

            drop_items(sim, world, dest, (int)pawn->carry_kind, put);
            pawn->carry = (uint8_t)((uint32_t)pawn->carry - put);
            sim->stockpiled += put;
            sim->haul_deposits++;
            if (pawn->carry == 0u) { pawn->haul_state = (uint8_t)HAUL_NONE; }
            return;
        }
    }

    if (pawn->path.len == 0) {
        if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return; }
        if (!conn_reachable((int)pawn->tile, dest)) { return; }
        (*paths_this_tick)++;
        if (path_find(world, (int)pawn->tile, dest, &pawn->path)) { pawn->step = 0; }
        return;
    }
    (void)advance_along_path(world, pawn);
}

/* ONE TICK OF A HAUL JOB. Split out for the complexity limit -- the same
 * reason advance_along_path() and observe_walks() are their own functions --
 * and it reads better named: move_pawns dispatches on job kind and this is
 * what the haul kind means.
 *
 * A HAUL JOB IS WALKED TO AND STOOD ON, not stood BESIDE. You mine a wall
 * from next to it; you pick a pile up from on top of it. */
static void haul_job_step(sim_t *sim, world_t *world, int p, int j,
                          int *paths_this_tick)
{
        int target = (int)sim->job[j].tile;

        /* THE PILE MAY BE GONE. Another hauler could have taken it, or the
         * player could have cleared it. Release the job rather than
         * standing on an empty tile waiting for ore that is not coming. */
        if (!is_loose_pile(world, target)) {
            sim->job[j].state = (uint8_t)JOB_FREE;
            sim->job[j].owner = -1;
            sim->pawn[p].job = -1;
            sim->pawn[p].path.len = 0;
            return;
        }
        if ((int)sim->pawn[p].tile == target) {
            /* ONE KIND IN HAND. An empty hand takes the first kind there. */
            int      kind = (sim->pawn[p].carry > 0u)
                                ? (int)sim->pawn[p].carry_kind
                                : first_item_kind(world, target);
            uint8_t *layer = world_item_layer(world, kind);

            if (layer == NULL) {
                free_job(sim, p, j);
                return;
            }
            uint32_t room = SIM_HAUL_CAP - (uint32_t)sim->pawn[p].carry;
            uint32_t take = ((uint32_t)layer[target] < room)
                            ? (uint32_t)layer[target] : room;

            layer[target] = (uint8_t)((uint32_t)layer[target] - take);
            sim->pawn[p].carry = (uint8_t)((uint32_t)sim->pawn[p].carry + take);
            if (sim->pawn[p].carry > 0u) { sim->pawn[p].carry_kind = (uint8_t)kind; }
            sim->haul_pickups++;
            sim->job[j].state = (uint8_t)JOB_FREE;
            sim->job[j].owner = -1;
            sim->pawn[p].job = -1;
            sim->pawn[p].path.len = 0;
            /* FILLS ACROSS SEVERAL PILES BEFORE DEPOSITING: the pawn
             * only enters the carrying state when it is FULL. Below
             * capacity it stays available, and assign_jobs hands it the
             * next nearest pile. Deposits when full or when no pile
             * remains -- the second half is try_haul finding nothing
             * and haul_step taking over. */
            if ((uint32_t)sim->pawn[p].carry >= SIM_HAUL_CAP) {
                sim->pawn[p].haul_state = (uint8_t)HAUL_TO_STOCK;
            }
            /* What the camp wants goes straight to it. */
            if ((sim->pawn[p].carry > 0u) &&
                (camp_outstanding(sim, (int)sim->pawn[p].carry_kind, p) > 0u) &&
                (nearest_camp_tile(sim, world, (int)sim->pawn[p].tile) >= 0)) {
                sim->pawn[p].haul_state = (uint8_t)HAUL_TO_SITE;
                sim->pawn[p].idle_wait  = 0u;
            }
            return;
        }
        if (sim->pawn[p].path.len == 0) {
            if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return; }
            if (!conn_reachable((int)sim->pawn[p].tile, target)) {
                block_job(sim, p, j);
                return;
            }
            (*paths_this_tick)++;
            if (path_find(world, (int)sim->pawn[p].tile, target,
                          &sim->pawn[p].path)) {
                sim->pawn[p].step = 0;
            }
            return;
        }
        (void)advance_along_path(world, &sim->pawn[p]);
}

/* ONE PAWN, ONE TICK. Split out for the complexity limit -- move_pawns hit
 * 31 against a threshold of 25 once hauling gave a pawn a third thing it
 * could be doing -- and it names the dispatch honestly: a pawn is working a
 * job, carrying something, or idle, and this decides which. */
/* RELEASE A PAWN'S JOB BACK TO THE POOL: JOB_OPEN, or JOB_FREE for a haul
 * -- the job is fine, the pawn is not. ONE BODY for the three paths that
 * give a job up mid-hold -- death, submerged escape, and retreat --
 * because the third copy is where a disposition drifts (pawn_die
 * and escape_step already carried two). */
/* RETURNS THE TILE IT RELEASED, or -1 if there was no job.
 *
 * Each pawn is released when its own working ground clears, and this function
 * DESTROYS that ground. Two destructions, not one -- `pawn->job = -1` cuts the
 * link for both kinds, and A HAUL JOB'S STATE BECOMES `JOB_FREE`, which returns
 * the slot to the pool where the next hauler OVERWRITES `tile`. For a hauler the
 * ground is recyclable memory the moment the bell rings, not merely unreachable.
 *
 * SO THE CAPTURE MUST PRECEDE THE RELEASE, IN THE SAME TICK. A comment saying
 * so is only discipline, and two statements at a call site are two statements a
 * reorder can separate.
 *
 * RETURNING THE TILE MAKES THE ORDER UNEXPRESSIBLE WRONG: the caller cannot
 * obtain the ground except BY releasing, so there is no sequence in which it
 * reads a destroyed value. The dependency runs through the data rather than
 * through anyone's memory. */
static int32_t release_job(sim_t *sim, int p)
{
    pawn_t *pawn = &sim->pawn[p];
    int32_t tile;

    if (pawn->job < 0) { return -1; }
    {
        job_t *job = &sim->job[pawn->job];

        tile       = job->tile;
        job->owner = -1;
        /* Carrying work (a haul, a fetch for the camp) belongs to the pawn
         * that took it and is re-derived from need; left OPEN it could be
         * taken by any pawn, including one with its hands full. */
        job->state = (uint8_t)(((job->kind == (uint8_t)JOB_KIND_HAUL) ||
                                (job->kind == (uint8_t)JOB_KIND_SUPPLY))
                                   ? JOB_FREE : JOB_OPEN);
    }
    pawn->job = -1;
    return tile;
}

/* A SUBMERGED PAWN TRIES TO GET OUT. Overrides everything else the
 * pawn was doing: its job is released back to the pool (JOB_OPEN, or
 * JOB_FREE for a haul -- the same disposition a death gives it, because in
 * both cases the job is fine and the pawn is not), its path is dropped, and
 * it steps toward the shallowest standable neighbour at wading pace.
 *
 * ESCAPE IS LOCAL, DELIBERATELY. Deep water blocks entry
 * (world_is_walkable), so a submerged pawn can only ever move to a
 * neighbour at depth 0 or 1 -- there is no swimming, and one mechanism among
 * several is the seam swimming would arrive through. A pawn with no such
 * neighbour is CUT OFF: nowhere to stand, nowhere it can move, and the
 * drown counter is running. Carry is kept -- a hauler wading out with ore
 * still has it, and a stranded hauler drowns holding it.
 *
 * Tie-break is scan order (N, E, S, W), the same determinism convention as
 * every neighbour loop in the tree. */
static void escape_step(sim_t *sim, const world_t *world, int p)
{
    pawn_t *pawn = &sim->pawn[p];
    int     row  = (int)pawn->tile / WORLD_W;
    int     col  = (int)pawn->tile % WORLD_W;
    int     nbr[4];
    int     best = -1;
    uint8_t best_depth = (uint8_t)SIM_WATER_BLOCK_DEPTH;
    int     d;

    /* READ BEFORE `fleeing` IS SET BELOW: the retreat path increments ONCE
     * per episode because its whole block is guarded by `fleeing == 0u`, and
     * this must match it or the two entry points count different things.
     * `escape_step` RUNS EVERY TICK a pawn is over its head, so an unguarded
     * increment here reads 100 where the retreat path would read 2 -- measured,
     * and it made the failing row green for the wrong reason. */
    uint8_t was_fleeing = pawn->fleeing;

    (void)release_job(sim, p);
    pawn->path.len = 0;
    pawn->work = 0u;
    /* Getting out of over-the-head water IS retreating: once the
     * escape reaches standable water, the flee logic carries the pawn the
     * rest of the way to dry ground rather than dropping it back to work
     * waist-deep in a flooding pocket. */
    pawn->fleeing = 1u;
    /* AND THE COUNTER FOLLOWS THE SENTENCE ABOVE, WHICH IT DID NOT.
     *
     * Retreat has TWO entry points -- shallow water rising at the feet, and water
     * already over the head -- and `sim->retreats` was incremented at only the
     * first. The four lines above are IDENTICAL to the retreat path's; the comment
     * already called this retreating; the tally disagreed with both.
     *
     * Measured on the old terrain before the repair, so this is a defective counter
     * repaired and not a counter widened the day a row went red: entries into lethal
     * water while standing ran 17 / 13 / 14 / 11 / 4 / 13 / 13 / 13 across eight
     * seeds and `retreats` counted NONE of them, while reading a healthy-looking
     * 16 / 7 / 7 / 10 / 8 / 13 / 4 / 4 from the shallow path alone.
     *
     * `recall_interrupts` IS DELIBERATELY NOT INCREMENTED HERE. The interrupt is a
     * bell-specific quantity and whether a deep-water escape counts as one is a
     * separate question. Widening two counters at once is how a repair becomes a
     * change. */
    if (was_fleeing == 0u) { sim->retreats++; }

    if (pawn->move_wait > 0u) {
        pawn->move_wait--;
        return;
    }

    nbr[0] = (row > 0)             ? ((int)pawn->tile - WORLD_W) : -1;
    nbr[1] = (col < (WORLD_W - 1)) ? ((int)pawn->tile + 1)       : -1;
    nbr[2] = (row < (WORLD_H - 1)) ? ((int)pawn->tile + WORLD_W) : -1;
    nbr[3] = (col > 0)             ? ((int)pawn->tile - 1)       : -1;
    for (d = 0; d < 4; ++d) {
        uint8_t dep;

        if (nbr[d] < 0)                             { continue; }
        if (!world_is_walkable(world, nbr[d]))      { continue; }
        dep = world_water_depth(world, nbr[d]);
        if (dep < best_depth) { best = nbr[d]; best_depth = dep; }
    }
    if (best < 0) { return; }   /* cut off; the drown counter is running */

    pawn_move_to(pawn, (int32_t)best,
                 (uint8_t)((SIM_MOVE_TICKS
                     * (int)sim_water_effect(world, best).move_mult) - 1));
}

/* THE NEAREST DRY STANDABLE TILE, breadth-first through walkable ground
 * from `from`. Deep water is unwalkable, so the search wades only
 * where a pawn can wade; FIFO order with the N/E/S/W neighbour convention
 * keeps it deterministic. Returns -1 when no dry tile is reachable --
 * which is a pawn whose whole pocket is wet, and the drowning rules are
 * the answer to that, not this search. */
enum { GROUND_DRY = 0, GROUND_HIGHEST, GROUND_ABOVE };
static int search_ground(const world_t *world, int from, int want, int height);

static int nearest_dry(const world_t *world, int from)
{
    return search_ground(world, from, GROUND_DRY, 0);
}

/* The nearest dry tile no lower than `height`. */
static int nearest_above(const world_t *world, int from, int height)
{
    return search_ground(world, from, GROUND_ABOVE, height);
}

/* THE HIGHEST GROUND IT CAN WADE TO, when none of it is dry: the nearest of
 * the shallowest. -1 when that is where it stands. */
static int highest_in_reach(const world_t *world, int from)
{
    int top = search_ground(world, from, GROUND_HIGHEST, 0);

    return (world_band(world, top) > world_band(world, from)) ? top : -1;
}

static int search_ground(const world_t *world, int from, int want, int height)
{
    static uint8_t  seen[WORLD_CELLS];
    int             top = from;
    static int32_t  queue[WORLD_CELLS];
    int             head = 0;
    int             tail = 0;

    (void)memset(seen, 0, sizeof seen);
    queue[tail] = (int32_t)from;
    tail++;
    seen[from] = 1u;
    while (head < tail) {
        int idx = (int)queue[head];
        int row = idx / WORLD_W;
        int col = idx % WORLD_W;
        int nbr[4];
        int d;

        head++;
        if ((want != GROUND_HIGHEST) && (world_water_state(world, idx) == WATER_DRY) &&
            world_is_walkable(world, idx) &&
            ((want == GROUND_DRY) || ((int)world_band(world, idx) >= height))) {
            return idx;
        }
        if (world_band(world, idx) > world_band(world, top)) { top = idx; }
        nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
        nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
        nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
        nbr[3] = (col > 0)             ? (idx - 1)       : -1;
        for (d = 0; d < 4; ++d) {
            if (nbr[d] < 0)                        { continue; }
            if (seen[nbr[d]] != 0u)                { continue; }
            if (!world_is_walkable(world, nbr[d])) { continue; }
            seen[nbr[d]] = 1u;
            queue[tail] = (int32_t)nbr[d];
            tail++;
        }
    }
    return (want == GROUND_HIGHEST) ? top : -1;
}

/* ONE TICK OF RETREAT. The pawn is in standing water it has seen
 * rise; it walks to the nearest dry ground and resumes its life there.
 * Movement goes through the same path machinery as everything else --
 * wading cost, deep-step refusal, and the per-tick path budget all apply;
 * a pawn that cannot get a path slot this tick stands wading for one more
 * tick, which the derived step interval (~429 ticks a band at worst)
 * makes survivable. */
static void flee_step(sim_t *sim, const world_t *world, int p, int *paths_this_tick)
{
    pawn_t *pawn = &sim->pawn[p];

    if (world_water_state(world, (int)pawn->tile) == WATER_DRY) {
        pawn->fleeing  = 0u;
        pawn->path.len = 0;
        return;
    }
    if (pawn->path.len > 0) {
        int32_t dest = pawn->path.step[pawn->path.len - 1];

        /* The tide moves under a flight to safety like under any other
         * path: a destination that has since gone wet is re-planned, not
         * walked to. */
        if (world_water_state(world, (int)dest) == WATER_DRY) {
            (void)advance_along_path(world, pawn);
            return;
        }
        pawn->path.len = 0;
    }
    if (*paths_this_tick >= SIM_PATH_CAP) {
        sim->path_overflow++;
        return;
    }
    {
        int dry = nearest_dry(world, (int)pawn->tile);

        if (dry < 0) { return; }   /* a wet pocket; the water decides */
        (*paths_this_tick)++;
        if (path_find(world, (int)pawn->tile, dry, &pawn->path)) {
            pawn->step = 0;
        }
    }
}

/* IS THIS TILE A RECALL TARGET? One predicate, used by the search, the
 * arrival test and the re-plan test, so those three can never disagree about
 * what "arrived" means -- 16.5d's shape avoided by construction rather than by
 * discipline. */
/* WHAT THE BELL CAN ASK FOR ON THIS MAP -- see `world_refuge_mode`. */
#define REFUGE_NONE   0
#define REFUGE_ANY    1
#define REFUGE_INSIDE 2
#define REFUGE_FIRE   3   /* safe ground in the warmth of the colony's fire */

static int refuge_interior(const world_t *world, int idx);
static int by_colony_fire(const sim_t *sim, int32_t tile);

static int recall_target_here(const sim_t *sim, const world_t *world, int self, int idx,
                              int want_refuge)
{
    if (!world_is_walkable(world, idx))    { return 0; }
    /* INSIDE THE REFUGE. The strict mode is what
     * makes ARRIVAL agree with the SEARCH -- if this accepted any refuge tile
     * while the search aimed at the interior, a colonist would stop the moment
     * it touched the rim and never reach what it was walking to. The three
     * callers share this predicate for exactly that reason. */
    if (want_refuge == REFUGE_INSIDE)     { return refuge_interior(world, idx); }
    if (want_refuge == REFUGE_ANY)        { return (world->desig[idx] == DESIG_REFUGE) ? 1 : 0; }
    if ((want_refuge == REFUGE_FIRE) && !by_colony_fire(sim, (int32_t)idx)) { return 0; }
    /* THE COLONY'S OWN IDEA OF SAFE, NOT THE SITE'S. This was
     * `band >= site.tide_bands` -- the true spring high -- and safe still means
     * above the spring high; what has changed is WHOSE spring
     * high. `sim_safe_band` is the highest water the colony has watched plus a
     * margin, so a colony that has watched only neaps sends its
     * people to ground a spring will cover, learns that when the sea beats the
     * mark, and sends them higher next time. A marked refuge is the player's
     * own decision and is untouched by this: he may shelter wherever he
     * likes. */
    if (!sim_believed_safe(sim, world, (int32_t)idx)) { return 0; }
    /* A warned colonist has been told the ground it stood on is going under,
     * whatever the colony's mark says, so that band is not home to it. */
    if ((self >= 0) && (world_band(world, idx) < (uint16_t)sim->pawn[self].home_floor)) {
        return 0;
    }
    return 1;
}

/* IS THERE A REFUGE ANYWHERE? The rule is "refuge if marked, else nearest",
 * and "if marked" is a property of the MAP rather than of the pawn: one marked
 * refuge sends the whole colony to it. Scanned rather than cached, because a
 * cache would be a parallel copy of `desig` -- the player can clear the mark at
 * any tick and a stale cache would send pawns to a refuge that no longer exists. */
/* INSIDE THE REFUGE, NOT ON ITS EDGE. A refuge tile whose four neighbours are
 * also refuge. Erosion: it names the band that has a rim around it, which is the
 * plain reading of "inside the refuge spot".
 *
 * THE ALTERNATIVE WAS SEEN AND NOT TAKEN: "inside" could have meant NEAREST THE
 * BELL -- the bell's anchor is the only defined point in a region -- which with
 * the claim rule below gives seven distinct tiles huddled around it. That is not
 * a pile, but it is a MORE SPECIFIC ARRANGEMENT than "inside and not piled",
 * which is spread-out-within. Chosen as the plain reading, not derived and not
 * forced; if gathering at the bell is wanted, the alternative is described here
 * rather than rediscovered. */
static int refuge_interior(const world_t *world, int idx)
{
    int col = idx % WORLD_W;
    int row = idx / WORLD_W;

    if (world->desig[idx] != DESIG_REFUGE)                        { return 0; }
    if ((col < 1) || (col >= (WORLD_W - 1)))                      { return 0; }
    if ((row < 1) || (row >= (WORLD_H - 1)))                      { return 0; }
    if (world->desig[idx - 1] != DESIG_REFUGE)                    { return 0; }
    if (world->desig[idx + 1] != DESIG_REFUGE)                    { return 0; }
    if (world->desig[idx - WORLD_W] != DESIG_REFUGE)              { return 0; }
    if (world->desig[idx + WORLD_W] != DESIG_REFUGE)              { return 0; }
    return 1;
}

/* WHAT THE BELL CAN ASK FOR ON THIS MAP: `REFUGE_INSIDE` when the marked
 * region has an interior, `REFUGE_ANY` when it is marked but too thin to have
 * one, `REFUGE_NONE` when nothing is marked at all.
 *
 * THE THIN CASE IS NOT A HYPOTHETICAL AND IT IS WHY THIS IS A MODE RATHER THAN
 * A FLAG. The player may mark a single tile, or a one-wide strip; erosion
 * leaves those with NO interior, and a bell that then found no target would
 * hold the whole colony where it stood in a rising tide. FALLING BACK TO THE
 * RIM IS THE ONLY SANE READING: the aim is for them to be inside a refuge, not
 * for the bell to stop working on a refuge with no inside. */
static int world_refuge_mode(const world_t *world);

static int world_refuge_mode(const world_t *world)
{
    int i;
    int any = REFUGE_NONE;

    for (i = 0; i < WORLD_CELLS; ++i) {
        if (world->desig[i] != DESIG_REFUGE)   { continue; }
        any = REFUGE_ANY;
        if (refuge_interior(world, i))         { return REFUGE_INSIDE; }
    }
    return any;
}

static int by_colony_fire(const sim_t *sim, int32_t tile)
{
    if ((sim->fire.fuel > 0u) && (sim->fire.tile >= 0) &&
        (chebyshev(tile, sim->fire.tile) <= SIM_WARM_R)) { return 1; }
    return (sim_hearth_lit(sim) && (sim->camp.centre >= 0) &&
            (chebyshev(tile, sim->camp.centre) <= SIM_WARM_R)) ? 1 : 0;
}

static int sea_at_the_door(const world_t *world, int tile);

/* WHERE THE BELL CALLS THEM. In a storm with no refuge marked, the nearest dry
 * ground is a place to stand in the rain; COME IN means to the fire, if one
 * burns on ground they trust. */
static int recall_mode(const sim_t *sim, const world_t *world)
{
    int mode = world_refuge_mode(world);

    if ((mode != REFUGE_NONE) || (sim->blowing == 0u)) { return mode; }
    /* Nor down to a fire the sea is about to put out. */
    if (sim_hearth_lit(sim) && (sim->camp.centre >= 0) &&
        (sea_at_the_door(world, (int)sim->camp.centre) == 0) &&
        sim_believed_safe(sim, world, sim->camp.centre)) { return REFUGE_FIRE; }
    if ((sim->fire.fuel > 0u) && (sim->fire.tile >= 0) &&
        (sea_at_the_door(world, (int)sim->fire.tile) == 0) &&
        sim_believed_safe(sim, world, sim->fire.tile))   { return REFUGE_FIRE; }
    return REFUGE_NONE;
}

/* THE NEAREST RECALL TARGET, breadth-first over walkable ground -- so "nearest"
 * means nearest BY WALKING, not by straight line. `nearest_dry` above is the
 * same shape and the same reason.
 *
 * TWO PREDICATES, ONE SEARCH: with a refuge marked anywhere, the target
 * is the nearest REFUGE TILE; with none, the nearest ground the tide never
 * reaches. `want_refuge` is decided once per tick by the caller rather than
 * per pawn, so every pawn agrees about which rule is in force.
 *
 * SAFE MEANS ABOVE THE SPRING HIGH: `band >= site.tide_bands`, ground
 * the water never reaches on any tide -- a FIXED destination rather than one
 * that moves as the water rises. The spring high is a placeholder (see tide.h)
 * and this is its second consumer; that is correct by construction, since
 * "safe" should mean safe against whatever the tide actually is. */
/* DON'T GO WHERE SOMEONE IS ALREADY GOING -- the claim rule, reused.
 *
 * IT IS REQUIRED RATHER THAN A REFINEMENT, AND THAT IS WHAT MEASUREMENT SHOWED:
 * seven colonists standing together each asked for the nearest tile and
 * SEVEN OF THEM LANDED ON TWO, four sharing one. Interior targets alone would
 * not have fixed that -- seven pawns near each other compute the same nearest
 * INTERIOR tile just as readily as the same nearest rim tile.
 *
 * NO NEW STATE, AND THAT IS DELIBERATE. A claim table beside the pawns would be
 * a parallel copy of where they are going; a walking pawn already
 * carries its destination as the last step of its path, and a standing one
 * occupies its own tile. Both are read here rather than recorded.
 *
 * IT IS ADVISORY, NOT AN ARRIVAL RULE. `recall_target_here` is untouched by it,
 * so a colonist that has arrived is not un-arrived by somebody else stepping
 * nearby -- which would be a pawn oscillating on another pawn's movement. */
static int recall_tile_taken(const sim_t *sim, int self, int idx);
/* THE SAME QUESTION ASKED OF EARLIER PAWNS ONLY -- see the arrival test. */
static int recall_tile_taken_by_prior(const sim_t *sim, int self, int idx);

static int recall_tile_taken_by_prior(const sim_t *sim, int self, int idx)
{
    int i;

    for (i = 0; i < self; ++i) {
        if (sim->pawn[i].alive == 0u)    { continue; }
        if ((int)sim->pawn[i].tile == idx) { return 1; }
    }
    return 0;
}

static int recall_tile_taken(const sim_t *sim, int self, int idx)
{
    int i;

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        const pawn_t *o = &sim->pawn[i];

        if ((i == self) || (o->alive == 0u))       { continue; }
        if ((int)o->tile == idx)                   { return 1; }
        if ((o->path.len > 0) &&
            ((int)o->path.step[o->path.len - 1] == idx)) { return 1; }
    }
    return 0;
}

static int nearest_recall_target(const sim_t *sim, int self,
                                 const world_t *world, int from, int want_refuge,
                                 const uint8_t *side)
{
    static uint8_t  seen[WORLD_CELLS];
    static int32_t  queue[WORLD_CELLS];
    int             head = 0;
    int             tail = 0;

    (void)memset(seen, 0, sizeof seen);
    queue[tail] = (int32_t)from;
    tail++;
    seen[from] = 1u;
    while (head < tail) {
        int idx = (int)queue[head];
        int row = idx / WORLD_W;
        int col = idx % WORLD_W;
        int nbr[4];
        int d;

        head++;
        if (((side == NULL) || (side[idx] != 0u)) &&
            recall_target_here(sim, world, self, idx, want_refuge) &&
            !recall_tile_taken(sim, self, idx)) {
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
            queue[tail] = (int32_t)nbr[d];
            tail++;
        }
    }
    return -1;
}

/* ONE TICK OF ANSWERING THE BELL.
 *
 * IT DOES NOT APPEAR BEFORE THE RETREAT BLOCK IN step_pawn, AND THAT PLACEMENT
 * IS DELIBERATE. The retreat block returns early while `fleeing` is set, and
 * `flee_step` clears `fleeing` the moment the pawn reaches depth 0 -- so
 * instinct INTERRUPTS the walk to the refuge and the bell RESUMES it once the
 * pawn is clear. The behaviour falls out of the existing structure; moving this
 * call above the retreat block would silently implement the opposite. */
/* "The low ground": the LOWEST band any pawn was actually working at the
 * ring. Resolved at release time rather than at the ring, because a pawn can
 * capture on a later tick than another -- a fleeing pawn's `recall_step`
 * returns early and captures nothing until its flight ends.
 *
 * Returns `RECALL_BAND_NONE` when no pawn has a real band -- see the PLACEHOLDER
 * at the caller. */
static uint8_t recall_low_band(const world_t *world);
static int     recall_released(const world_t *world, int p);
static int     recall_holds(const world_t *world, int p);

/* DOES THE BELL TAKE THIS PAWN? `recall_holds` answers the BELL'S rule and
 * takes a `world`, so it cannot see who is being driven; this adds the one
 * pawn the rule does not reach.
 *
 * IT IS A FUNCTION RATHER THAN AN `&&` AT THE CALL SITE, and the reason is
 * recorded so nobody reads intent into it: inline it took `step_pawn` to a
 * cognitive complexity of 26 against a threshold of 25. THE THRESHOLD WAS NOT
 * MOVED. It is the better shape anyway -- the exemption is a rule about the
 * bell and now has a name rather than being a clause. */
static int     bell_holds_pawn(const sim_t *sim, const world_t *world, int p);

static int bell_holds_pawn(const sim_t *sim, const world_t *world, int p)
{
    if (p == sim->leader) { return 0; }
    if (sim->pawn[p].joined == 0u) { return 0; }   /* strangers never hear it */
    return recall_holds(world, p);
}

static uint8_t recall_low_band(const world_t *world)
{
    int     i;
    uint8_t low = (uint8_t)RECALL_BAND_NONE;

    for (i = 0; i < WORLD_MAX_PAWNS; ++i) {
        uint8_t b = world->recall_band[i];

        if (b >= (uint8_t)RECALL_BAND_NONE) { continue; }   /* both sentinels */
        if ((low == (uint8_t)RECALL_BAND_NONE) || (b < low)) { low = b; }
    }
    return low;
}

/* HAS THIS PAWN'S GROUND CLEARED? Applies to a pawn that was working and to one
 * that was not.
 *
 * SUBMERGENCE IS `band < waterline` (worldgen's own header says the same), so
 * ground at band B is clear exactly when `waterline <= B`. Written that way round
 * rather than as `waterline > B` negated, because the submerged condition is the
 * one stated and the inverted form is where an off-by-one would hide. */
/* THE WHOLE QUESTION IN ONE PREDICATE: is this pawn still held by the bell?
 * Bell silent, or this pawn's ground already clear, and it works.
 *
 * FOLDED INTO ONE FUNCTION RATHER THAN LEFT AS TWO TESTS AT THE CALL SITE
 * because clang-tidy's cognitive-complexity check fired on `step_pawn` -- the
 * checker was right here. The
 * dispatch is a long chain of early returns and the reader gains nothing from
 * seeing the bell's two conditions spelled out inside it. */
int sim_refuge_interior(const world_t *world, int tile)
{
    if ((tile < 0) || (tile >= WORLD_CELLS)) { return 0; }
    return refuge_interior(world, tile);
}

int sim_recall_holds(const world_t *world, int pawn)
{
    return recall_holds(world, pawn);
}

/* THE EXPLORE ORDER'S TWO REACTIONS TO A FLIGHT, AS FUNCTIONS.
 *
 * THEY ARE FUNCTIONS FOR ONE REASON, RECORDED SO NOBODY READS INTENT INTO IT:
 * inline, they took `step_pawn` to cognitive complexity 29 against a
 * threshold of 25 and the gate went red. The threshold was not moved. Same
 * remedy as `dirs_from_held` in `main.c` and `place_one` / `spawn_candidate` in
 * `worldgen.c`, for the same cause.
 *
 * They also read better than the blocks did: the two moments -- the flight
 * starting and the flight ending -- now have those names on them. */
static void explore_flight_began(sim_t *sim, int p);
static void explore_flight_ended(sim_t *sim, const world_t *world, int p);

static void explore_flight_began(sim_t *sim, int p)
{
    /* SUSPENDED, NOT CANCELLED. "flee instinct > safe ground > wait": the order
     * survives the flight and the decide-step below is what ends or resumes
     * it. */
    if (sim->pawn[p].explore_state != (uint8_t)EXPLORE_OUT) { return; }
    sim->pawn[p].explore_state = (uint8_t)EXPLORE_WAITING;
    sim->explore_waits++;
}

static void explore_flight_ended(sim_t *sim, const world_t *world, int p)
{
    /* REACHED ONLY ONCE THE FLIGHT IS OVER -- `flee_step` clears `fleeing` at
     * depth 0 and the caller returns while it is set, so arriving here IS
     * "safe ground": dry, now. Not the never-covered ground, which is the bell's
     * destination and has never been the instinct's. */
    if (sim->pawn[p].explore_state != (uint8_t)EXPLORE_WAITING) { return; }
    if (sim_explore_decide(world, p, NULL) == 0) { return; }
    sim->pawn[p].explore_state = (uint8_t)EXPLORE_OUT;
    sim->explore_resumes++;
}

/* THE DECIDE-STEP. The explorer's sequence ends here:
 *
 *   ... flee instinct > safe ground > WAIT > decide based on what the tide is
 *   doing to continue fleeing or resume exploration
 *
 * `dir` IS +1 RISING AND -1 FALLING (`world.h`), derived from the cycle
 * phase every tick, with `tide_tick` the one writer. So "what the
 * tide is doing" is a field, not a computation, and nothing needs storing.
 *
 * AND THE TEST IS NOT NEW: `recall_holds` above makes it for the bell -- they
 * stay until the tide turns. This is that rule applied to a second order rather
 * than a rule invented for this one.
 *
 * WHY IT IS A CONDITION AND NOT A TIMER. A count of interruptions would need a
 * threshold nobody can derive, which is the invented number this project
 * refuses. The tide's direction is observable state and needs none.
 *
 * `knowledge` IS UNUSED TODAY. See `sim.h` -- it is a parameter rather than a
 * lookup because the chronicle is file-backed and cannot be read in the pawn
 * loop, and the ledger is meant to become part of this decision. Do not delete
 * it to silence a warning; the seam is the point. */
static int explore_decide(const world_t *world, const void *knowledge);

static int explore_decide(const world_t *world, const void *knowledge)
{
    (void)knowledge;
    /* STILL COMING IN: HOLD. Going back out now walks into the water that just
     * moved this pawn -- the yo-yo to avoid. */
    if (world->tide.dir > 0) { return 0; }
    return 1;
}

/* ISSUE THE COLONY'S EXPLORE ORDER.
 *
 * IT CLEARS EVERY PAWN'S STATE, AND THAT IS WHAT MAKES THE ORDER RE-ISSUABLE.
 * `EXPLORE_DONE` is terminal by design so a returned colonist stops rather
 * than walking out again forever; the only thing that lifts it is a new order,
 * and this is that. Without this line the second EXPLORE would move nobody who
 * answered the first, WHICH WOULD LOOK EXACTLY LIKE THE BUTTON NOT WORKING.
 *
 * IT IS A FUNCTION RATHER THAN A FLAG WRITE AT THE MENU because the reset is
 * part of issuing and a caller that set the flag alone would be subtly wrong
 * -- the same reason `sim_set_leader` exists rather than an assignment. */
void sim_explore_order(sim_t *sim)
{
    int i;

    sim->explore = 1u;
    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        sim->pawn[i].explore_state = (uint8_t)EXPLORE_NONE;
        /* AN ORDER WAKES THEM. Waiting about a minute at the device for a colony to
         * react to this call was far too slow.
         *
         * Measured before the fix, by two routes: an order given at tick 237 moved
         * nobody until tick 1,502 -- 1,265 ticks, 57.6 seconds in the run's own time
         * base. Worst case is `SIM_IDLE_REPICK` entire, 1,500 ticks or 68 seconds.
         *
         * THE CAUSE. `idle_step` sets `idle_wait` to `SIM_IDLE_REPICK` after
         * EVERY consultation, including one that returned -1. A jobless
         * colonist with no order asks "anything to do?", is told no, and does
         * not ask again for 1,500 ticks. An order arriving inside that window
         * waits out the timer.
         *
         * WHY THIS LINE AND NOT A SMALLER SIM_IDLE_REPICK. Shortening the
         * interval makes every jobless colonist re-consult more often, and once
         * an order is running with no frontier left that path reaches
         * `idle_destination` -- a capture over `WORLD_CELLS` and a chronicle
         * read per consultation. It would pay the cost on every tick of every
         * run to fix a latency that only exists at the moment an order is
         * given. `SIM_IDLE_REPICK` is also the cadence the fold counts are
         * banked against.
         *
         * NO NEW CONSTANT. The value is zero because the order is an EVENT -- there is
         * nothing here to tune.
         *
         * WHY NO HOST MEASUREMENT CAUGHT IT: the scenarios all issue the order BEFORE
         * TICK ZERO, so no pawn is ever mid-wait when it arrives. The latency cannot
         * occur in any scenario we measure with; a person at the device saw it in one
         * sitting. */
        sim->pawn[i].idle_wait = 0u;
    }
}

int sim_explore_decide(const world_t *world, int pawn, const void *knowledge)
{
    (void)pawn;
    return explore_decide(world, knowledge);
}

static int recall_holds(const world_t *world, int p)
{
    if (world->recall == 0u) { return 0; }
    /* THEY STAY UNTIL THE TIDE TURNS. While the water is RISING the bell
     * holds everyone, threatened or not: every pawn drops work and
     * walks to safety, unqualified. Only once the tide has turned does the
     * per-pawn release arm.
     *
     * WITHOUT THIS LINE THE BELL HELD NOBODY. Measured: every pawn captured
     * band 5 with the waterline at 3, so its ground was already clear and the
     * release cancelled the DEPARTURE. The release answers "when do they come back";
     * it was being asked "do they go at all".
     *
     * AND IT MAKES THE BELL ANTICIPATE. A bell that engaged only once water reached
     * a pawn's feet was REACTION. The player rings because they can see the tide
     * coming, and this is the line that makes the ring mean something before the
     * water arrives.
     *
     * THE ARMING MOMENT AND THE RELEASE AFTER IT ARE ONE RULE AND NEITHER IS
     * COMPLETE ALONE. A successor reading the release by itself would delete this
     * line and rebuild the defect. */
    if (world->tide.dir > 0) { return 1; }
    return recall_released(world, p) ? 0 : 1;
}

static int recall_released(const world_t *world, int p)
{
    uint8_t band = world->recall_band[p];

    /* NOT CAPTURED YET IS NOT RELEASED. This pawn reaches `recall_step` this
     * tick and captures there; releasing it now would be releasing it before
     * anyone asked what its ground was. */
    if (band == (uint8_t)RECALL_BAND_UNSET) { return 0; }

    if (band == (uint8_t)RECALL_BAND_NONE) {
        uint8_t low = recall_low_band(world);

        /* PLACEHOLDER -- THE EDGE OF THE EDGE: NOBODY
         * HAS A REAL BAND. Every pawn was fleeing or idle at the ring, so there
         * is no "lowest ground anyone works" to hold against.
         *
         * Chosen: HOLD. A colony where nothing was being worked has nothing to
         * hurry back to, and holding cannot drown anyone -- early release is the
         * dangerous direction.
         *
         * FALSIFIED BY: a run where the bell is rung with every pawn idle and
         * the colony never resumes work for the rest of the tide, which is a
         * stall rather than a delay. If that is observed, the fix is a decision about
         * what "low ground" means with no workers, NOT a smaller number here. */
        if (low == (uint8_t)RECALL_BAND_NONE) { return 0; }
        band = low;
    }
    return (world->tide.waterline <= band) ? 1 : 0;
}

/* NOT const ANY MORE, AND THE LOSS IS THE POINT. This took a `const world_t *`
 * until it started WRITING `recall_band`. The signature now tells the truth: the
 * bell is no longer a pure reader of the world, it records something in it.
 *
 * A successor tempted to restore the const should note that the ground is
 * destroyed by `release_job` in this very function, so capturing it anywhere
 * else is capturing it too late. */
static void recall_step(sim_t *sim, world_t *world, int p, int want_refuge,
                        int *paths_this_tick)
{
    pawn_t *pawn = &sim->pawn[p];
    int     tgt;

    /* INSTINCT OUTRANKS THE BELL, TESTED HERE RATHER THAN IMPLIED BY POSITION.
     * This looks redundant -- the caller's retreat block returns before
     * reaching this line -- AND THAT REDUNDANCY IS THE POINT.
     *
     * Without it, the rule is implemented by nothing but where the call
     * sits in step_pawn: reorder those statements and the bell always wins,
     * which is the wrong behaviour. That reorder compiles, passes every
     * check, and produces behaviour that reads as working -- nobody diagnosing
     * "pawns drowned obeying the bell" would suspect statement order.
     *
     * The ordering dependency is dissolved rather than documented, so a reorder
     * becomes harmless instead of catastrophic and the rule is readable at the site
     * instead of inferred from layout.
     *
     * The residual if this ever does run first: a pawn steps toward the refuge
     * on the tick before `fleeing` is set. One tick, bounded -- against being
     * the wrong rule, permanently and silently. */
    /* THE CAPTURE HAPPENS BEFORE THE FLEEING DEFERRAL, AND THAT ORDER IS A
     * DEFECT FIX.
     *
     * IT USED TO SIT BELOW `if (pawn->fleeing) return;`, SO A PAWN FLEEING WHEN
     * THE BELL RANG NEVER CAPTURED AT ALL. Its band stayed `UNSET`,
     * `recall_released` treats `UNSET` as not-released, and it was therefore
     * HELD FOREVER -- which made the bell's stop unreachable, because the bell
     * can only switch off when nobody is held.
     *
     * So it broke two rules at once: a pawn fleeing at the ring is held UNTIL THE
     * LOW GROUND CLEARS, and it was held until the end of the world; and the bell
     * stops when everyone is back, which it could not.
     *
     * It does not make the bell override instinct. Capturing is not acting -- it
     * records what the pawn's ground was and changes nothing about its behaviour.
     * The deferral is one line below and still returns before any recall movement.
     *
     * A FLEEING PAWN CAPTURES `NONE` BY CONSTRUCTION: the retreat released its job
     * when it set `fleeing`, so `release_job` returns -1 here.
     *
     * THE ORDERING CONSTRAINT IS DISSOLVED: `release_job` RETURNS the tile it
     * released, so the band is derived from the release rather than read before it.
     * There is no ordering here to get wrong.
     *
     * CAPTURED ONCE PER RING. `RECALL_BAND_UNSET` is the reset value, written
     * whenever the bell is silent (see `sim_tick`), so the first recalled tick
     * captures and every tick after finds a value already there. No transition
     * detection is needed and none would survive a load anyway.
     *
     * NO JOB MEANS `RECALL_BAND_NONE`, NOT BAND ZERO. A pawn fleeing or
     * idle at the ring is held until the LOW ground clears, and it is a
     * distinct state rather than a low number -- band 0 is a real band a real
     * job can sit on. */
    if (world->recall_band[p] == (uint8_t)RECALL_BAND_UNSET) {
        int32_t ground = release_job(sim, p);

        /* NARROWED DELIBERATELY. `recall_band` is a byte in the saved payload and
         * `SITE_BANDS_MAX` is 254 precisely so every real band fits
         * below the two sentinels -- see site.h. */
        world->recall_band[p] = (ground >= 0)
                                    ? (uint8_t)world_band(world, ground)
                                    : (uint8_t)RECALL_BAND_NONE;
    } else {
        (void)release_job(sim, p);
    }

    if (pawn->fleeing != 0u) { return; }

    pawn->work = 0u;

    /* ARRIVAL IS NOT "I AM ON A VALID TILE" ANY MORE, AND THE MEASUREMENT IS
     * WHY. It was, and that is what built the pile. A colonist walking
     * deeper stops the moment it STEPS ON a target -- so with the interior
     * requirement in, several entering the region from the same side all stop
     * on the FIRST interior tile they meet, which is the same tile. Measured:
     * seven inside on THREE tiles, four sharing one, WITH the search's claim
     * rule already working. THE PILE FORMS ON ARRIVAL, NOT ON SELECTION, so a
     * claim on the search alone could never have reached it.
     *
     * LOWER INDEX WINS, AND THAT IS WHAT STOPS IT OSCILLATING. If arrival
     * simply required an unoccupied tile, two colonists standing together would
     * each see the other and both walk off, every tick, forever. Ranking by
     * roster index makes the tie deterministic: the earlier pawn has arrived,
     * the later one has not and keeps looking. No new state, and the same
     * lowest-id tie-break the neighbouring claim rule uses.
     *
     * THE SEARCH STILL CONSIDERS EVERY OTHER PAWN, not only earlier ones --
     * choosing a tile somebody later is walking to would just move the
     * collision rather than avoid it. */
    if (recall_target_here(sim, world, p, (int)pawn->tile, want_refuge) &&
        !recall_tile_taken_by_prior(sim, p, (int)pawn->tile)) {
        /* ARRIVED. Counted once per tick standing on a target, which is what
         * makes the pair in sim_t a discriminator: arrivals climbing means
         * pawns are getting there, interrupts climbing without arrivals is
         * the accepted oscillation. */
        sim->recall_arrivals++;
        /* Come in to the fire is not up from the water, so it isn't called. */
        if ((pawn->high_ground == 0u) && (want_refuge != REFUGE_FIRE)) {
            pawn->high_ground = 1u;
            sim_tell(sim, (uint8_t)SEV_HIGH_GROUND, p, pawn->tile, 0);
        }
        pawn->path.len = 0;
        return;
    }
    if (pawn->path.len > 0) {
        int32_t dest = pawn->path.step[pawn->path.len - 1];

        /* A destination that stopped being a target is re-planned rather than
         * walked to -- the player can clear a refuge mid-walk, and the tide can
         * take the ground under a fallback target. flee_step's precedent. */
        if (recall_target_here(sim, world, p, (int)dest, want_refuge)) {
            /* COUNTED HERE, and it is the only site that counts it: this is a
             * RECALLED pawn refused a step by water ahead. The third state the
             * discriminator was missing -- no arrival, no interrupt, and the
             * pawn standing dry while its route dissolves in front of it.
             *
             * Uninstrumented, that returns zero arrivals and zero interrupts
             * and reads identically to "the bell did nothing", which is a
             * different finding with a different response. */
            /* THE ATTEMPT, COUNTED BEFORE THE OUTCOME. See
             * sim.h: without it "no invalidation" cannot distinguish a
             * scenario that never posed the case from a mechanism that
             * failed. */
            if (pawn->step < pawn->path.len) {
                int nxt = (int)pawn->path.step[pawn->step];

                if (world_water_depth(world, nxt)
                    >= (uint8_t)SIM_WATER_BLOCK_DEPTH) {
                    sim->recall_deep_attempts++;
                }
            }
            if (advance_along_path(world, pawn) != 0) {
                sim->recall_invalidations++;
            }
            return;
        }
        pawn->path.len = 0;
    }
    if (*paths_this_tick >= SIM_PATH_CAP) {
        sim->path_overflow++;
        return;
    }
    tgt = nearest_recall_target(sim, p, world, (int)pawn->tile, want_refuge, NULL);
    /* NO TARGET IS NOT AN ERROR AND IS NOT SPECIFIED. The safe-ground rule says
     * what safe means; it does not say what happens when no tile satisfies it, and
     * neither does the refuge rule. The pawn stands. Recorded as open rather than
     * resolved by the fallback that happened to be easiest to write. */
    if (tgt < 0) { return; }
    (*paths_this_tick)++;
    if (path_find(world, (int)pawn->tile, tgt, &pawn->path)) {
        pawn->step = 0;
    }
}

/* WHAT A PAWN WITH NO JOB DOES. Lifted out of step_pawn when the leader
 * branch pushed that function past the cognitive-complexity limit -- the
 * checker was RIGHT here rather than merely loud: this is a self-contained
 * three-way choice about jobless pawns and it reads better named than as a
 * third nested block inside the dispatch. */
static void step_jobless(sim_t *sim, world_t *world, int p,
                         int *paths_this_tick, sim_profile_t *prof, uint8_t fside_was)
{
    /* THE PLAYER'S BODY WALKS WHERE HE IS TOLD. He reaches here because
     * assign_jobs skips him, so he is permanently jobless BY CONSTRUCTION
     * rather than by luck.
     *
     * THIS SITS BELOW THE SUBMERSION, INSTINCT AND BELL BLOCKS IN step_pawn,
     * WHICH IS DELIBERATE: the leader is one of the seven, so drowning, retreat and
     * the bell reach him exactly as they reach anyone. Whether the player should be
     * ABLE to walk into water that his own body then flees from is an open design
     * question, not settled here. */
    /* ONCE PER SIM TICK, LIKE EVERY OTHER BODY IN THE WORLD. A pace
     * counter stood here and ran this once per TICK BATCH, so the player's
     * legs were the one thing in the game measured in real seconds while the
     * tide, the needs and his own colonists were measured in ticks. */
    if (p == sim->leader) {
        leader_walk(sim, world, p);
        return;
    }
    /* A CARRYING PAWN IS NOT IDLE. Checked before idling, because idle_step
     * would otherwise send a hauler with ore in hand off to a random
     * reachable tile -- the carrying state broken by the supplier seam, which is
     * exactly the interaction worth guarding explicitly rather than by
     * ordering luck.
     *
     * haul_state ALONE, not `carry != 0`. The broader test sent every
     * partially-loaded pawn to the stockpile one tick after pickup, before
     * assign_jobs could hand it another pile -- ONE PILE PER TRIP, observed on
     * the device. Chaining now happens at pickup time in haul_job_step,
     * so by the time a pawn reaches this branch it is genuinely committed. */
    /* A part load with no stockpile room anywhere will never be added to (no
     * haul is handed out without room), so it is carried to the stockpile to
     * wait there like a full one, rather than held while idling. */
    if ((sim->pawn[p].haul_state == (uint8_t)HAUL_NONE) && (sim->pawn[p].carry > 0u) &&
        (nearest_stock(world, (int)sim->pawn[p].tile, 1) < 0)) {
        sim->pawn[p].haul_state = (uint8_t)HAUL_TO_STOCK;
        sim->pawn[p].path.len   = 0;
    }
    if (sim->pawn[p].haul_state != (uint8_t)HAUL_NONE) {
        haul_step(sim, world, p, paths_this_tick);
    } else if (fireside_step(sim, world, p, fside_was) == 0) {
        /* At the fire after dark, the evening's work comes before the
         * drift; with none to do, they sit (the drift brought them here). */
        idle_step(sim, world, p, paths_this_tick, prof);
    }
}

/* WHAT THIS PAWN WAS DOING AND WHERE, STASHED BEFORE THE PRE-EMPT.
 *
 * IT IS A FUNCTION FOR THE USUAL REASON AND THE REASON IS RECORDED: inline it
 * took `step_pawn` to cognitive complexity 41 against a threshold of 25. The
 * threshold was not moved.
 *
 * WHY IT MUST RUN HERE AND NOT AT THE DROWNING: the submersion sweep runs after
 * every pawn has moved, so `escape_step` has already
 * done `release_job(); path.len = 0; work = 0`. Read there, every drowning pawn
 * reads as idle, always -- which is what the first version of this measurement
 * reported before it was retracted.
 *
 * THE POPULATION TOTALS ARE COUNTED HERE TOO, because a subset without its
 * denominator is a count and not a finding. */
/* THE DEPTH WATER FIRST REACHED THIS PAWN'S TILE, counted above the
 * pre-empt because the pre-empt returns. Two terms: water is here now, and it
 * was not here at the end of last tick on this tile. A third term comparing
 * `stood_tile` to `tile` was considered and DROPPED -- at this point in
 * `step_pawn` it is a tautology, and a guard that cannot fail is a parallel
 * copy of an invariant. */
static void count_first_wet(sim_t *sim, const world_t *world, int p);

static void count_first_wet(sim_t *sim, const world_t *world, int p)
{
    uint8_t d0 = world_water_depth(world, (int)sim->pawn[p].tile);

    if ((d0 == 0u) || (sim->pawn[p].seen_depth != 0u)) { return; }
    if (d0 == 1u) { sim->first_wet_shallow++; }
    else          { sim->first_wet_sealed++; }
}

/* WHAT THE DROWNED PAWN WAS DOING, AND WHERE IT HAD BEEN SENT.
 *
 * EVERY FIELD READ HERE WAS STASHED EARLIER AND THAT IS THE DESIGN.
 * `escape_step` has already cleared the job, the path and `work` by the time
 * this sweep runs, so the LIVE values would say "idle" for every drowning pawn
 * whatever was true -- which is exactly what the first version of this
 * measurement reported before it was retracted and reversed.
 *
 * EXTRACTED FOR THE COMPLEXITY LIMIT, WHICH `drown_sweep` HIT AT 50 AGAINST 25.
 * The threshold was not moved. */
static void classify_drowning(sim_t *sim, int p);

static void classify_drowning(sim_t *sim, int p)
{
    /* CONST BECAUSE IT ONLY READS THE PAWN. Everything it writes is a counter
     * on `sim`; every pawn field here was stashed earlier, and the compiler
     * saying so is a second statement of that design. */
    const pawn_t *pawn = &sim->pawn[p];

    if (pawn->idle_dst >= 0) { sim->drown_dst_known++; }
    if (pawn->idle_dst == pawn->tile) {
        sim->drown_at_idle_dst++;
        if (pawn->idle_dst_frontier != 0u) { sim->drown_at_frontier_dst++; }
    }
    if (pawn->pre_state == 2u) { sim->drown_pre_moving++; return; }
    if (pawn->pre_state != 1u) { sim->drown_pre_idle++;   return; }
    sim->drown_pre_working++;
    if ((pawn->pre_job_kind == (uint8_t)JOB_KIND_MINE) ||
        (pawn->pre_job_kind == (uint8_t)JOB_KIND_DIG)) { sim->drown_pre_mine++; }
    else                                               { sim->drown_pre_haul++; }
    if (pawn->pre_walking != 0u) { sim->drown_work_walk++; }
    else                         { sim->drown_work_still++; }
}

static void stash_pre_state(sim_t *sim, const world_t *world, int p);

static void stash_pre_state(sim_t *sim, const world_t *world, int p)
{
    pawn_t *pawn = &sim->pawn[p];

    sim->tick_pawn_any++;
    if (world_band(world, (int)pawn->tile) < (uint16_t)world->site.tide_bands) {
        sim->tick_pawn_low++;
    }
    pawn->pre_job_kind = 255u;
    if (pawn->job < 0) {
        pawn->pre_state = (pawn->path.len > 0) ? 2u : 0u;
        if (pawn->path.len > 0) { sim->tick_moving++; } else { sim->tick_idle++; }
        return;
    }
    pawn->pre_state    = 1u;
    pawn->pre_job_kind = sim->job[pawn->job].kind;
    pawn->pre_walking  = (pawn->path.len > 0) ? 1u : 0u;
    sim->tick_working++;
    if ((pawn->pre_job_kind == (uint8_t)JOB_KIND_MINE) ||
        (pawn->pre_job_kind == (uint8_t)JOB_KIND_DIG)) { sim->tick_mine++; }
    else                                               { sim->tick_haul++; }
    if (world_band(world, (int)sim->job[pawn->job].tile)
        < (uint16_t)world->site.tide_bands) {
        sim->tick_job_low++;
    }
    if (pawn->pre_walking != 0u) { sim->tick_work_walk++; }
    else                         { sim->tick_work_still++; }
}

/* A COLONIST MAY CROSS STANDING WATER BUT NOT STOP IN IT.
 *
 * The scope is "not stand in it to work or idle". SO THE
 * TEST IS "IS THIS PAWN ABOUT TO STOP HERE", WHICH IS `path.len == 0` -- a
 * pawn mid-crossing has a path and is left alone. Crossing is allowed; stopping
 * is not.
 *
 * IT IS NOT A COLONY TIDE-CHECK AND MUST NOT GROW INTO ONE. A colonist declining
 * to STOP is the intended behaviour; a colony declining to SEND someone is not.
 * Nothing here reads the tide's phase or asks whether a destination will flood.
 *
 * IT REUSES `nearest_dry` RATHER THAN A SECOND TARGET RULE, and it does NOT set
 * `fleeing`: this is not a retreat and must not be counted as one, or the
 * retreat instruments stop meaning what they say.
 *
 * Returns non-zero when it has taken the pawn's tick. */
static int linger_step(sim_t *sim, const world_t *world, int p,
                       int *paths_this_tick);

static int linger_step(sim_t *sim, const world_t *world, int p,
                       int *paths_this_tick)
{
    pawn_t *pawn = &sim->pawn[p];
    int     dry;

    if (world_water_state(world, (int)pawn->tile) == WATER_DRY) { return 0; }
    if (pawn->path.len > 0)                                     { return 0; }
    if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return 1; }
    dry = nearest_dry(world, (int)pawn->tile);
    /* NO DRY GROUND IS NOT AN ERROR AND IS NOT SPECIFIED. `flee_step` reaches the
     * same case and stands; a pawn in a wet pocket has nowhere to be sent and
     * the water decides. Recorded as open rather than resolved by whatever
     * fallback was easiest. */
    if (dry < 0) { return 0; }
    (*paths_this_tick)++;
    if (path_find(world, (int)pawn->tile, dry, &pawn->path) != 0) {
        pawn->step = 0;
        sim->linger_evictions++;
        if (pawn->job >= 0) { sim->linger_evict_working++; }
    }
    return 1;
}

/* ONE TICK OF A COLONIST'S DAY, put in the bucket that names it. Read in
 * step_pawn's own dispatch order so the count says what the code did. The
 * leader is not counted: his hours are the player's. */
static void ptime_count(sim_t *sim, const world_t *world, int p)
{
    const pawn_t *pw = &sim->pawn[p];
    int           b;

    if ((p == sim->leader) || (pw->joined == 0u) || (pw->alive == 0u)) { return; }
    if ((pw->fleeing != 0u) || (pw->homeward != 0u) || (world->recall != 0u)) {
        b = PTIME_DANGER;
    } else if (pw->need_act != (uint8_t)NEED_ACT_NONE) {
        b = PTIME_NEED;
    } else if ((pw->haul_state != (uint8_t)HAUL_NONE) ||
               ((pw->job >= 0) &&
                ((sim->job[pw->job].kind == (uint8_t)JOB_KIND_HAUL) ||
                 (sim->job[pw->job].kind == (uint8_t)JOB_KIND_SUPPLY)))) {
        b = PTIME_HAUL;
    } else if ((pw->job < 0) && (pw->fside != (uint8_t)FIRESIDE_NONE)) {
        b = PTIME_WORK;   /* the evening's work at the fire */
    } else if (pw->job < 0) {
        b = PTIME_IDLE;
    } else {
        /* STILL WALKING is the path's own test (advance_along_path): a pawn
         * standing at its work keeps a spent path until something clears it,
         * so `path.len > 0` alone would book every blow as a walk. */
        b = (pw->step < pw->path.len) ? PTIME_WALK : PTIME_WORK;
    }
    sim->ptime[b]++;
}

static void step_pawn_body(sim_t *sim, world_t *world, int p, int has_refuge,
                           int *paths_this_tick, sim_profile_t *prof,
                           uint8_t fside_was);

/* THE EVENING'S WORK IS HELD ONLY WHILE IT IS DONE. `fside` is cleared
 * before every step and set again by `fireside_step` if the pawn is still at
 * it, so every other branch of the step -- a need, the tide, the bell, a job --
 * ends it by construction rather than by each remembering to. `work` is the
 * unit's ticks, so a unit left unfinished is put down: zeroed. */
static void step_pawn(sim_t *sim, world_t *world, int p, int has_refuge,
                      int *paths_this_tick, sim_profile_t *prof)
{
    pawn_t *pw = &sim->pawn[p];
    uint8_t was;
    int32_t from;
    int     from_step;

    if (pw->alive == 0u) { return; }
    ptime_count(sim, world, p);
    /* A hauler's work is the laden walk. */
    if ((pw->carry > 0u) && (pw->step < pw->path.len)) {
        practise(sim, p, role_index(JOB_KIND_HAUL));
    }
    from      = pw->tile;
    from_step = pw->step;
    was      = pw->fside;
    pw->fside = (uint8_t)FIRESIDE_NONE;
    /* A job handed out since: its blows start from nothing. */
    if ((was != (uint8_t)FIRESIDE_NONE) && (pw->job >= 0)) { pw->work = 0u; }
    step_pawn_body(sim, world, p, has_refuge, paths_this_tick, prof, was);
    /* A practised hauler walks a load faster: a laden path step just taken
     * waits pct of its time. The fraction is spread over the path's steps so
     * a walk sums to wait * pct / 100 exactly. */
    if ((pw->carry > 0u) && (pw->tile != from) && (pw->step == from_step + 1)) {
        int pct  = (int)prac_pct(sim, p, JOB_KIND_HAUL);
        int wait = (int)pw->move_wait + 1;

        wait = ((wait * pct * (from_step + 1)) / 100) - ((wait * pct * from_step) / 100);
        if (wait < 1) { wait = 1; }
        pw->move_wait = (uint8_t)(wait - 1);
        pw->move_span = pw->move_wait;
    }
    if ((was != (uint8_t)FIRESIDE_NONE) && (pw->fside == (uint8_t)FIRESIDE_NONE) &&
        (pw->job < 0)) {
        pw->work = 0u;
    }
}

/* CUT OFF IN THE SLEEP BLOCK, A COLONIST SLEEPS ON ITS SAFE GROUND
 * rather than stand there awake waiting for the turn. A homeward colonist
 * (not one following the leader: that order is the player's) in the block,
 * standing on ground it would stop at (`recall_target_here`: believed safe
 * and above where it was warned). */
static int cut_off_in_block(const sim_t *sim, const world_t *world, int p,
                            int32_t at)
{
    const pawn_t *pw = &sim->pawn[p];

    if (pw->homeward == (uint8_t)SIM_HOMEWARD_NONE)          { return 0; }
    if (pw->homeward == (uint8_t)SIM_HOMEWARD_FOLLOW)        { return 0; }
    if (sim_is_sleeping_hours(sim) == 0)                     { return 0; }
    if ((at < 0) || (at >= (int32_t)WORLD_CELLS))            { return 0; }
    return recall_target_here(sim, world, p, (int)at, REFUGE_NONE);
}

/* An errand under way that ends off that safe ground: the bed or the water it
 * was walking to before the news, which the cut-off has taken from it. */
static int errand_off_safe(const sim_t *sim, const world_t *world, int p)
{
    const pawn_t *pw = &sim->pawn[p];

    if (pw->need_act == (uint8_t)NEED_ACT_NONE) { return 0; }
    if ((pw->need_tile < 0) || (pw->need_tile >= (int32_t)WORLD_CELLS)) { return 1; }
    return recall_target_here(sim, world, p, (int)pw->need_tile, REFUGE_NONE) ? 0 : 1;
}

/* Its needs run before the wait: an errand that ended off its safe ground is
 * dropped and the night chosen again from where it stands (`sleep_bed`: a hut
 * or fire seat it can still reach, on safe ground, else the ground here).
 * A need it cannot meet on safe ground (one gone critical) leaves the wait in
 * charge, as before, and is asked again after SIM_NEED_RETRY. Returns 1 when
 * the needs used the tick. */
static int cut_off_needs(sim_t *sim, world_t *world, int p, int *paths_this_tick)
{
    pawn_t *pw = &sim->pawn[p];
    int     used;

    if (errand_off_safe(sim, world, p) != 0) { need_done(pw); }
    used = need_step(sim, world, p, paths_this_tick);
    if (errand_off_safe(sim, world, p) != 0) {
        need_done(pw);
        pw->need_timer = (uint16_t)SIM_NEED_RETRY;
        pw->path.len   = 0;
        used = 0;
    }
    return used;
}

/* The lowest ground a storm can't drown anybody on: at its height the sea
 * there is still for wading. */
static int storm_footing(const world_t *world)
{
    return ((int)world->tide.surge_high - (int)SIM_WATER_BLOCK_DEPTH) + 1;
}

/* Is a storm's sea on this tile, or within a step of it and still to rise over
 * it? Waiting for wet feet is too late: the water can fill a dry creek all at
 * once, and the high ground may be a long walk off. Where the sea has no way
 * in, going up costs a while in the cold and nothing else. */
static int sea_at_the_door(const world_t *world, int tile)
{
    int band = (int)world_band(world, tile);

    if (band >= storm_footing(world))            { return 0; }
    if (world_water_depth(world, tile) != 0u)    { return 1; }
    return (((int)world->tide.waterline + 1) >= band) ? 1 : 0;
}

/* Where to stand: the nearest ground this storm can't drown him on, which the
 * old drift line has shown since the first day; failing that above where the
 * sea is now, then anything dry, then the highest there is. -1 is to stay. */
static int storm_ground(const world_t *world, int from)
{
    int to = nearest_above(world, from, storm_footing(world));

    if (to < 0) { to = nearest_above(world, from, (int)world->tide.waterline + 1); }
    if (to < 0) { to = nearest_dry(world, from); }
    /* Dry but no higher is a hollow the sea has not found yet. */
    if ((to < 0) || (world_band(world, to) <= world_band(world, from))) {
        to = highest_in_reach(world, from);
    }
    return to;
}

/* IN A STORM THE SEA COMES WHERE IT NEVER HAS, a camp's floor included, and
 * then beds, fires and stores are all under water and every errand pulls a
 * different way. So while the wind blows, the sea at the door outranks all of
 * them: up to ground it won't reach, and stand on it. Returns 1 when it used
 * the tick. */
static int storm_climb(sim_t *sim, const world_t *world, int p, int *paths_this_tick)
{
    pawn_t *pw = &sim->pawn[p];
    int     to;

    if (sim->blowing == 0u)                                      { return 0; }
    /* The leader is the player's: a held direction or work in hand wins. Left
     * standing or asleep he climbs like the rest, or he would drown in bed. */
    if ((p == sim->leader) &&
        ((sim->leader_dcol != 0) || (sim->leader_drow != 0) || (pw->job >= 0) ||
         ((pw->need_act != (uint8_t)NEED_ACT_NONE) &&
          (pw->need_act != (uint8_t)NEED_ACT_SLEEP) &&
          (world_water_depth(world, (int)pw->tile) < (uint8_t)SIM_WATER_BLOCK_DEPTH)))) { return 0; }
    if (sea_at_the_door(world, (int)pw->tile) == 0) {
        /* And nobody on safe ground walks down to it, for a bed or a load. */
        if ((pw->step >= pw->path.len) ||
            (sea_at_the_door(world, (int)pw->path.step[pw->step]) == 0)) { return 0; }
        (void)release_job(sim, p);
        need_done(pw);
        pw->need_timer = (uint16_t)SIM_NEED_RETRY;
        pw->path.len   = 0;
        pw->step       = 0;
        return 1;
    }
    (void)release_job(sim, p);
    need_done(pw);
    pw->fleeing = 0u;
    pw->work    = 0u;
    if (pw->path.len > pw->step) {
        int32_t dest = pw->path.step[pw->path.len - 1];

        if (world_band(world, (int)dest) > world_band(world, (int)pw->tile)) {
            (void)advance_along_path(world, pw);
            return 1;
        }
    }
    pw->path.len = 0;
    if ((pw->step != 0) || (((sim->tick + (uint32_t)p) % SIM_CLIMB_LOOK) == 0u)) {
        pw->step = 0;
        if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return 1; }
        to = storm_ground(world, (int)pw->tile);
        if (to < 0) { return 1; }
        (*paths_this_tick)++;
        (void)path_find(world, (int)pw->tile, to, &pw->path);
    }
    return 1;
}

static void step_pawn_body(sim_t *sim, world_t *world, int p, int has_refuge,
                           int *paths_this_tick, sim_profile_t *prof,
                           uint8_t fside_was)
{
    int j = (int)sim->pawn[p].job;
    int stand;
    int needs_done = 0;

    /* THE DEPTH THE WATER ARRIVED AT, COUNTED BEFORE THE PRE-EMPT
     * BELOW BECAUSE THE PRE-EMPT RETURNS. That ordering is exactly why
     * `rose_at_feet`, which sits after it, can only ever see depth 1 -- and
     * why it cannot tell "no water arrived" from "it arrived lethal".
     *
     * TWO TERMS, AND A THIRD WAS CONSIDERED AND DROPPED. `seen_depth` is
     * written at the END of the previous tick at the pawn's post-move tile, so
     * `seen_depth == 0` already carries the walked-in exclusion by itself --
     * `sim.h`: "water it walked into itself was recorded at the step and
     * triggers nothing". Adding `stood_tile == tile` here would look like a
     * discriminator and be a TAUTOLOGY: `stood_tile` is assigned from `tile`
     * immediately before this call, so at this point it cannot differ. A guard
     * that cannot fail is a parallel copy of an invariant, and `stood_tile`'s
     * own comment describes a reader running AFTER the step -- a different
     * site, where the same equality means something. */
    /* STASHED HERE, ABOVE THE PRE-EMPT, BECAUSE BELOW IT THE ANSWER IS
     * FORCED. Also counted into the population totals, which are the
     * denominator the drowning subset is meaningless without. */
    stash_pre_state(sim, world, p);
    count_first_wet(sim, world, p);
    /* Water over your head pre-empts work. Checked before every job
     * and idle branch so no path of the dispatch below can keep a submerged
     * pawn at its task. */
    if (world_water_state(world, (int)sim->pawn[p].tile) ==
        WATER_SUBMERGED) {
        escape_step(sim, world, p);
        return;
    }
    if (storm_climb(sim, world, p, paths_this_tick) != 0) { return; }
    /* RETREAT BY INSTINCT: standing water RISING at this pawn's
     * feet -- deeper now than when it last stood still, on the tile it is
     * standing on -- sends it to dry ground. Water it walked into itself
     * was recorded at the step and triggers nothing; falling water
     * triggers nothing; that is depth-plus-direction, read entirely at
     * the feet. The check precedes work dispatch and idling both, so a
     * working pawn downs tools and an idle one stops loitering. */
    {
        uint8_t d = world_water_depth(world, (int)sim->pawn[p].tile);

        /* THE CONDITION, COUNTED BEFORE THE GUARD THAT SUPPRESSES IT. See
         * `rose_at_feet` in sim.h: this separates "the water never rose under
         * a standing pawn" from "it rose and no retreat followed". */
        if ((d != 0u) && (d > sim->pawn[p].seen_depth)) {
            sim->rose_at_feet++;
            /* AND WAS THIS GROUND THE COLONY CALLED SAFE? The water
             * arriving where a member believed it never comes is the case the colony's
             * safe-ground rule exists for, so it is counted at the moment it happens. */
            if ((sim->pawn[p].joined != 0u) &&
                sim_believed_safe(sim, world, sim->pawn[p].tile)) {
                sim->safe_wrong++;
            }
            /* THE SHOUT: water rising at my feet, while the tide comes in. */
            if ((world->tide.dir > 0) &&
                ((sim->pawn[p].water_told == 0u) ||
                 ((sim->tick - sim->pawn[p].water_told) >= SIM_WATER_TELL_GAP))) {
                sim->pawn[p].water_told = sim->tick;
                sim_tell(sim, (uint8_t)SEV_WATER_AT_FEET, p,
                         sim->pawn[p].tile, (int16_t)d);
            }
        }
        /* AND IN THE DARK, AWAY FROM THE FIRE, HE DOES NOT SEE
         * IT COMING. A blind pawn does not turn at the first wetting -- only
         * once the water is deep enough to stop him, which may be too late.
         * The way-home shout still fires, and that is what makes this
         * fair rather than a hidden rule. */
        if ((sim->pawn[p].fleeing == 0u) && (d != 0u) &&
            (d > sim->pawn[p].seen_depth) &&
            ((sim_night_blind(sim, world, p) == 0) ||
             (d >= (uint8_t)SIM_WATER_BLOCK_DEPTH))) {
            (void)release_job(sim, p);
            sim->pawn[p].fleeing  = 1u;
            sim->pawn[p].path.len = 0;
            sim->pawn[p].work     = 0u;
            sim->retreats++;
            /* THE BELL'S INTERRUPT, counted where it happens. A pawn taken by
             * instinct while the bell was ringing is the case whose repeated
             * form is the accepted oscillation -- counting it here rather than
             * inferring it later is what lets the report show oscillation instead of
             * having it hide inside a death figure. */
            if (world->recall != 0u) { sim->recall_interrupts++; }
            /* an explorer taken by instinct enters the wait. */
            explore_flight_began(sim, p);
        }
        if (sim->pawn[p].fleeing != 0u) {
            flee_step(sim, world, p, paths_this_tick);
            return;
        }
        /* THE WAIT AND THE DECIDE, REACHED ONLY ONCE THE FLIGHT IS
         * OVER -- `flee_step` clears `fleeing` at depth 0 and the block above
         * returns while it is set, so arriving here IS "safe ground":
         * dry, now.
         *
         * IT SITS INSIDE THE INSTINCT BLOCK AND ABOVE THE BELL DELIBERATELY.
         * A waiting explorer that the bell then claims should answer the bell
         * -- the bell is the player's hand and the explore order is not -- so this must
         * not return early, and it does not: it only changes state. */
        explore_flight_ended(sim, world, p);
    }
    /* THE BELL, AFTER INSTINCT AND BEFORE WORK.
     *
     * AFTER the retreat block because instinct interrupts and the bell resumes: the
     * block above returns while `fleeing` is set, and flee_step
     * clears `fleeing` at depth 0, so the walk to the refuge is suspended by
     * rising water and taken up again once the pawn is clear.
     *
     * THE POSITION IS NO LONGER THE ONLY THING IMPLEMENTING THAT RULE, and
     * it must not become so again: `recall_step` tests `fleeing` itself, so a
     * reorder is harmless rather than catastrophic. Both belong here -- the
     * position states the intent, the test enforces it. A comment alone would be
     * discipline where a control is wanted.
     *
     * BEFORE work dispatch because the bell means "drop what you are doing".
     * The retreat sits in the same place for the same reason. */
    /* THE BELL NO LONGER HOLDS EVERY PAWN FOR AS LONG AS IT RINGS.
     * A pawn whose own ground has cleared goes back to work while the bell is
     * still ringing for the others -- there is no single release moment: high work
     * resumes first, the low flats last.
     *
     * THE TEST IS PER-PAWN AND IT IS HERE, not inside `recall_step`, because a
     * released pawn must fall through to the work dispatch below rather than
     * take the recall path and return. */
    /* THE BELL DOES NOT HOLD THE LEADER.
     *
     * The objection is that the leader is PART of the colony rather than separate
     * from it, and a bell that moves everyone except him makes him exempt from the
     * thing he is supposed to be inside. Taken anyway, on the ground that the bell
     * is an emergency and the moment the tide is coming is the worst possible
     * moment to take his character away from the player.
     *
     * WHAT IT RULES IS ABOUT CONTROL, NOT ABOUT MEMBERSHIP. The leader is not
     * separate from the colony; the bell just does not take the controller out of
     * the player's hands. A successor reading this as "the leader is exempt from
     * colony systems" would be generalising too far -- HE NOW HAS TWO EXEMPTIONS AND
     * THEY DIFFER IN KIND: the job loop skips him (never handed work automatically)
     * and the bell leaves him alone (this). ONE IS ABOUT WORK AND ONE IS ABOUT
     * CONTROL.
     *
     * THE BELL IS UNCHANGED FOR EVERYONE ELSE: they still recall to the refuge,
     * or to their own nearest high ground where none is marked.
     *
     * `recall_holds` IS NOT TOUCHED AND STILL ANSWERS THE BELL'S RULE. It takes
     * a `world` and cannot see who the leader is; the exemption is about a pawn
     * the PLAYER is driving, which is a fact about the sim rather than about the
     * bell. Every scenario and every test runs with `leader < 0`, so no bell
     * baseline moves: `sim_init` leaves the leader unset and no bell scenario sets
     * one.
     *
     * Measured before: driven RIGHT for 200 ticks, the leader moved 16 tiles
     * with the bell silent and ZERO with it ringing, `sim_recall_holds` 1. */
    if (bell_holds_pawn(sim, world, p)) {
        recall_step(sim, world, p, has_refuge, paths_this_tick);
        return;
    }
    /* AFTER THE BELL AND BEFORE WORK. The bell is the player's hand and
     * outranks this; work does not, because a colonist may not stand in water TO
     * WORK. */
    if (linger_step(sim, world, p, paths_this_tick) != 0) { return; }
    /* A STRANGER mills about where it woke. */
    if (sim->pawn[p].joined == 0u) {
        stranger_step(sim, world, p, paths_this_tick);
        return;
    }
    if ((sim->pawn[p].homeward != 0u) && (p != sim->leader)) {
        /* CUT OFF IN THE SLEEP BLOCK, ON ITS SAFE GROUND: the sleep
         * runs instead of the wait for the turn. */
        if (cut_off_in_block(sim, world, p, sim->pawn[p].tile) != 0) {
            if (cut_off_needs(sim, world, p, paths_this_tick) != 0) { return; }
            needs_done = 1;
        }
        if (home_step(sim, world, p, paths_this_tick) != 0) { return; }
    }
    /* THE NEEDS, after the tide, the bell and the way home, before work. */
    if (p == sim->leader) {
        if (leader_need_step(sim, world, p, paths_this_tick) != 0) { return; }
    } else if ((needs_done == 0) && (need_step(sim, world, p, paths_this_tick) != 0)) {
        return;
    }
    j = (int)sim->pawn[p].job;   /* a need may have put the work down */
    if (j < 0) {
        step_jobless(sim, world, p, paths_this_tick, prof, fside_was);
        return;
    }

    if (sim->job[j].kind == (uint8_t)JOB_KIND_HAUL) {
        haul_job_step(sim, world, p, j, paths_this_tick);
        return;
    }
    if (sim->job[j].kind == (uint8_t)JOB_KIND_SUPPLY) {
        supply_job_step(sim, world, p, j, paths_this_tick);
        return;
    }
    /* A clay bed marked the old way (MINE, from sim_add_job or an older
     * save) is DIG work. */
    if ((sim->job[j].kind == (uint8_t)JOB_KIND_MINE) &&
        (world->kind[sim->job[j].tile] == (uint8_t)K_VEIN)) {
        sim->job[j].kind = (uint8_t)JOB_KIND_DIG;
    }
    /* WORK THAT HAS GONE AWAY: a felled tree, cut reeds, a dug bed, broken
     * rock, a camp no longer waiting. */
    if (job_target_gone(world, sim->job[j].kind, sim->job[j].tile)) {
        uint8_t d = world->desig[sim->job[j].tile];

        if (((d == DESIG_CHOP) || (d == DESIG_CUT) || (d == DESIG_DIG) ||
             (d == DESIG_MINE) || (d == DESIG_RAKE) || (d == DESIG_GATHER)) &&
            !food_bed_regrowing(world, sim->job[j].tile)) {
            world->desig[sim->job[j].tile] = DESIG_NONE;
        }
        free_job(sim, p, j);
        return;
    }
    if ((sim->job[j].kind == (uint8_t)JOB_KIND_BUILD) &&
        (!sim_camp_building(sim) || !sim_camp_supplied(sim))) {
        free_job(sim, p, j);
        return;
    }
    /* AND THE DARK CLOSES WORK ALREADY IN HAND, not only work not yet
     * given out. A colonist felling a tree at sunset would otherwise go on
     * swinging at full speed all night, which is the rule applying to the
     * ASSIGNER and not to the work -- and would read as the tier being
     * decorative. The job goes back OPEN with its designation standing, which
     * is `night_refuses`' disposition and the morning takes it.
     *
     * THE LEADER IS NOT RELEASED. The player may always choose to work at night,
     * and `sim_player_job` has already told him what the light will and will not
     * carry. */
    if ((p != sim->leader) && (sim_is_night(sim) != 0) &&
        (sim_night_closed(sim_night_work(sim, world, sim->job[j].kind,
                                         sim->job[j].tile)) != 0)) {
        (void)release_job(sim, p);
        return;
    }
    /* A pole the sea has taken, or one not yet supplied, is not raised. */
    if ((sim->job[j].kind == (uint8_t)JOB_KIND_RAISE) &&
        ((sim->pole.state != (uint8_t)POLE_BLUEPRINT) ||
         (sim->job[j].tile != sim->pole.tile) || !sim_pole_supplied(sim))) {
        free_job(sim, p, j);
        return;
    }
    /* A CLAY BED OR REEDS UNDER WATER ARE NOT WORKED: the flats are worked
     * between tides. The job waits blocked, and the tide's next sweep reopens
     * it. */
    if (((sim->job[j].kind == (uint8_t)JOB_KIND_DIG) ||
         (sim->job[j].kind == (uint8_t)JOB_KIND_CUT) ||
         (sim->job[j].kind == (uint8_t)JOB_KIND_RAKE) ||
         (sim->job[j].kind == (uint8_t)JOB_KIND_GATHER) ||
         /* And a pole is not driven into standing water. */
         (sim->job[j].kind == (uint8_t)JOB_KIND_RAISE)) &&
        (world->wet[sim->job[j].tile] != 0u)) {
        block_job(sim, p, j);
        return;
    }

    stand = work_stand(sim, world, sim->job[j].tile, p);
    /* ONCE per job. The colony trying and failing is history; retrying is
     * not, and a re-block after a reopen would flood the ring. */
    if ((stand < 0) || !conn_reachable((int)sim->pawn[p].tile, stand)) {
        block_job(sim, p, j);
        return;
    }

    if ((int)sim->pawn[p].tile == stand) {
        uint8_t kind = sim->job[j].kind;

        practise(sim, p, role_index((int)kind));
        /* The sound of the work keeps its own cadence, whatever the work. */
        if (((sim->tick + (uint32_t)p) % SIM_WORK_HIT_TICKS) == 0u) {
            sim_tell(sim, (uint8_t)SEV_WORK_HIT, p, sim->job[j].tile,
                     (int16_t)kind);
        }
        if ((sim->tick % work_every(sim, world, p, kind, sim->job[j].tile)) != 0u) {
            return;   /* a blow lands every few ticks */
        }
        /* ... and one in SIM_NEED_SLOW_BLOW falls idle while a need is low. */
        if (weary(&sim->pawn[p]) &&
            (((sim->tick / work_every(sim, world, p, kind, sim->job[j].tile)) % SIM_NEED_SLOW_BLOW) == 0u)) {
            return;
        }
        sim->pawn[p].work++;
        if (kind == (uint8_t)JOB_KIND_BUILD) {
            build_tick(sim, world, p, j);
        } else if ((unsigned)sim->pawn[p].work < pawn_blows(sim, p, kind)) {
            (void)0;
        } else if (kind == (uint8_t)JOB_KIND_CHOP) {
            finish_chop(sim, world, p, j);
        } else if (kind == (uint8_t)JOB_KIND_CUT) {
            finish_cut(sim, world, p, j);
        } else if (kind == (uint8_t)JOB_KIND_RAISE) {
            finish_raise(sim, world, p, j);
        } else if ((kind == (uint8_t)JOB_KIND_RAKE) || (kind == (uint8_t)JOB_KIND_GATHER)) {
            finish_food(sim, world, p, j);
        } else {
            uint64_t t0 = now_us();

            if (kind == (uint8_t)JOB_KIND_DIG) {
                finish_dig(sim, world, p, j);
                carry_home(sim, world, p, ITEM_CLAY);
            } else {
                finish_mine(sim, world, p, j);
            }
            conn_rebuild(world);
            prof->us_conn += (uint32_t)(now_us() - t0);
        }
        return;
    }

    if (sim->pawn[p].path.len == 0) {
        uint64_t t0;

        /* The per-tick path cap. Overflow queues to the next tick rather than
         * letting one tick pay for every pawn's search at once. */
        if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return; }
        (*paths_this_tick)++;
        t0 = now_us();
        if (!path_find(world, (int)sim->pawn[p].tile, stand, &sim->pawn[p].path)) {
            block_job(sim, p, j);
        } else if (sim->pawn[p].path.len >= SIM_LONG_HAUL) {
            emit(sim, (uint8_t)EV_LONG_HAUL, p, (int32_t)stand,
                 (int16_t)sim->pawn[p].path.len);
        } else {
            (void)0;
        }
        prof->us_path += (uint32_t)(now_us() - t0);
        sim->pawn[p].step = 0;
        return;
    }

    (void)advance_along_path(world, &sim->pawn[p]);
}

/* SPLASH (a dry-to-water step) and CUT OFF (in water with no walkable way to
 * dry ground), read after the pawn has stepped. The entrapment test is the
 * same search the flight uses (`nearest_dry`), staggered per pawn because it
 * is a flood fill; it is told once and re-armed on dry ground. */
static void water_news(sim_t *sim, const world_t *world, int p)
{
    pawn_t *pawn = &sim->pawn[p];
    uint8_t d    = pawn->seen_depth;

    if ((pawn->tile != pawn->stood_tile) && (pawn->stood_tile >= 0) && (d != 0u) &&
        (world_water_depth(world, (int)pawn->stood_tile) == 0u)) {
        sim_tell(sim, (uint8_t)SEV_SPLASH, p, pawn->tile, (int16_t)d);
    }
    if (d == 0u) { pawn->cut_off = 0u; return; }
    if (pawn->cut_off != 0u) { return; }
    if (((sim->tick + (uint32_t)p) % SIM_CUTOFF_EVERY) != 0u) { return; }
    if (nearest_dry(world, (int)pawn->tile) >= 0) { return; }
    pawn->cut_off = 1u;
    sim_tell(sim, (uint8_t)SEV_CUT_OFF, p, pawn->tile, (int16_t)d);
}

/* THE WATER A WAKING COLONIST CAN SEE IS THE WATER THE COLONY REMEMBERS.
 * The memory is otherwise written only inside the sight radius, so water the
 * map drew live out to `SIM_WATCH_R` reverted to whatever was last seen up
 * close the moment the watcher walked off -- the tide vanished from known
 * ground behind him. Same eyes as `tide_watched`: alive, joined, awake. Only
 * the water byte, and only on ground the colony has already looked at. */
static void water_watch(const sim_t *sim, world_t *world)
{
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        const pawn_t *pw = &sim->pawn[p];
        int           r;
        int           col;
        int           row;
        int           dr;

        if ((pw->alive == 0u) || (pw->joined == 0u))     { continue; }
        if (sim_pawn_need_act(sim, p) == NEED_ACT_SLEEP) { continue; }
        if ((pw->tile < 0) || (pw->tile >= WORLD_CELLS)) { continue; }
        r   = world_sight_radius(world, (int)pw->tile);
        if (r < SIM_WATCH_R) { r = SIM_WATCH_R; }
        col = (int)pw->tile % WORLD_W;
        row = (int)pw->tile / WORLD_W;
        for (dr = -r; dr <= r; ++dr) {
            int rr = row + dr;
            int dc;

            if ((rr < 0) || (rr >= WORLD_H)) { continue; }
            for (dc = -r; dc <= r; ++dc) {
                int cc = col + dc;
                int t;

                if ((cc < 0) || (cc >= WORLD_W)) { continue; }
                t = world_idx(cc, rr);
                if (!vis_seen(world->vis, t, TW_VIEWER_COLONY)) { continue; }
                vis_remember_water(world->vis, t, world_cell_now(world, t).water);
            }
        }
    }
}

static void move_pawns(sim_t *sim, world_t *world, sim_profile_t *prof)
{
    uint32_t path0 = prof->us_path;
    uint32_t conn0 = prof->us_conn;
    uint64_t t_enter = now_us();
    uint64_t know0;
    int p;
    int paths_this_tick = 0;
    /* ONCE PER TICK, AND THE COMMENT IN recall_step USED TO CLAIM THIS WHILE
     * THE CODE DID IT PER PAWN. `world_has_refuge` walks all 9,216 cells, so
     * inside the loop it ran seven times a tick while the bell was ringing --
     * 64,512 reads per tick, for an answer that cannot change between pawns
     * because the player cannot designate mid-tick.
     *
     * Hoisting it makes the every-pawn-agrees property TRUE BY CONSTRUCTION
     * rather than true by accident. Not a measured cost, but a per-tick full-map
     * scan multiplied by the roster is the kind of thing that is cheap at seven
     * pawns and is not a reason to leave it there. */
    int has_refuge = (world->recall != 0u) ? recall_mode(sim, world) : REFUGE_NONE;

    /* THE BANDS RESET WHILE THE BELL IS SILENT, every tick, unconditionally.
     *
     * THIS IS WHAT MAKES THE CAPTURE NEED NO TRANSITION DETECTION. `recall_step`
     * captures only into `RECALL_BAND_UNSET`, so if silence guarantees UNSET
     * then the first tick of the next ring captures and the rest find a value
     * already there. Nobody has to notice the bell being rung.
     *
     * AND NO TRANSITION DETECTION WOULD SURVIVE A LOAD ANYWAY. A load replaces
     * the world under a running sim -- that defect is narrowed, not closed -- so
     * any "did it just change?" state kept beside this would be a stale parallel
     * copy. Deriving it from the silence costs 32 bytes of memset per tick and
     * cannot go stale. */
    if (world->recall == 0u) {
        (void)memset(world->recall_band, (int)RECALL_BAND_UNSET,
                     sizeof world->recall_band);
        for (p = 0; p < SIM_MAX_PAWNS; ++p) { sim->pawn[p].high_ground = 0u; }
    }

    for (p = 0; p < SIM_MAX_PAWNS; ++p) {
        /* BEFORE THE STEP, NOT AFTER. `stood_tile` must hold
         * where the pawn was when this tick BEGAN, or a later reader in the
         * same tick sees it equal to the current tile and can never observe a
         * move. Written after the step it is always equal -- which was a bug,
         * caught by `drown_start_walked` reading zero
         * at all eight seeds, an impossible-looking clean result. */
        if (sim->pawn[p].alive != 0u) {
            sim->pawn[p].stood_tile = sim->pawn[p].tile;
        }
        step_pawn(sim, world, p, has_refuge, &paths_this_tick, prof);
        /* The observation, recorded AFTER the pawn has stepped: what the
         * pawn saw at its feet where it now stands. One writer, here, so
         * water the pawn walked into itself reads as already-seen next tick
         * and only the TIDE deepening a tile under a standing pawn can make
         * current depth exceed it. */
        if (sim->pawn[p].alive != 0u) {
            sim->pawn[p].seen_depth =
                world_water_depth(world, (int)sim->pawn[p].tile);
            water_news(sim, world, p);
        }
    }

    /* THE BELL STOPS WHEN EVERYONE IS BACK.
     *
     * The stop was specified and NOTHING EVER CLEARED IT -- the release was
     * built and the stop was not, so the bell rang until the player pressed
     * RESUME. Seen at the device: the colonists did a few things and then came back
     * to the refuge, and the player had to select resume. A pawn released on the
     * falling tide was re-held the moment the tide turned, because the bell was
     * still ringing.
     *
     * AFTER THE PAWN LOOP, so this tick's releases count. Before it, a pawn
     * released this tick would still read as held and the bell would linger a
     * tick past its condition.
     *
     * IT CANNOT SELF-CANCEL ON THE TICK IT IS RUNG. Bands are UNSET then, and
     * `recall_released` treats UNSET as not-released -- so every living pawn is
     * held on the first tick whichever way the tide is running.
     *
     * A COLONY WITH NO LIVING PAWNS CLEARS IT, and that is correct rather than
     * an edge: a bell sheltering nobody has finished, and leaving it set would
     * be a permanently untrue state. */
    if (world->recall != 0u) {
        int p2;
        int still_held = 0;

        for (p2 = 0; p2 < SIM_MAX_PAWNS; ++p2) {
            if (sim->pawn[p2].alive == 0u)   { continue; }
            /* Only those the bell actually holds: not the leader, whose band
             * is never captured, and not strangers, who never hear it. */
            if (!bell_holds_pawn(sim, world, p2)) { continue; }
            still_held = 1;
            break;
        }
        if (still_held == 0) { world->recall = 0u; }
    }

    /* PRESENCE MARKS A RADIUS. Observed means A PAWN HAS
     * BEEN THERE, so this is the whole of what reveals ground during a run.
     *
     * EVERY TICK AND UNCONDITIONALLY, not on a tile change. Marking is
     * MONOTONE -- bits are only ever set -- so re-marking the tile a standing
     * pawn is on writes the same bits and the resulting bitmap is identical
     * either way. A "did it move" test would need the previous tile kept
     * somewhere, which is a parallel copy of state that has to be maintained
     * in step to buy a result that is already equal.
     *
     * AND IT IS PRESENCE, NOT MOVEMENT. A pawn standing still on a ridge is seeing
     * from there.
     *
     * AFTER the step loop, so a pawn reveals from where it now IS rather than
     * from where it began the tick -- the same ordering argument the tide
     * takes in sim_tick, where the water moves before the pawns walk.
     *
     * THROUGH THE SEAM, at the band-scaled radius, which is the one marking
     * path -- `world_reveal_spawns` uses it too, so the opening view and every
     * later reveal are the same statement. */
    know0 = now_us();
    /* WHO IS WATCHING, THIS TICK AND NOT A TICK LONGER. Cleared before the
     * loop that re-sets it, so the answer is a function of where the living
     * stand and never a stale bit from a colonist who has walked away. */
    vis_watch_clear(world->vis);
    for (p = 0; p < SIM_MAX_PAWNS; ++p) {
        int32_t t = sim->pawn[p].tile;

        /* WHO COUNTS TOWARD THE COLONY'S MAP, RE-ASSERTED EVERY TICK. Alive
         * and joined. `vis_set_member` does work only on a transition, so
         * this is 32 byte compares for the property that the union can never
         * be stale -- see its comment. */
        vis_set_member(world->vis, p,
                       (sim->pawn[p].alive != 0u) && (sim->pawn[p].joined != 0u));
        if (sim->pawn[p].alive == 0u)            { continue; }
        if ((t < 0) || (t >= WORLD_CELLS))       { continue; }
        /* A STRANGER SEES TOO, AND KEEPS IT TO ITSELF. Its eyes are
         * not the colony's until it joins -- that rule lives in MEMBERSHIP rather than
         * in this loop. The patch a stranger has been living on accumulates in its OWN
         * knowledge all along, so the rally hands the colony a piece of map
         * rather than one sight radius. */
        world_observe(world, p, (int)t, world_sight_radius(world, (int)t),
                      TW_ROUTE_DIRECT);
    }
    found_news(sim, world);
    knowledge_spread(sim, world);
    knowledge_record(sim, world);
    world_known(sim, world);
    water_watch(sim, world);
    prof->us_know += (uint32_t)(now_us() - know0);
    {
        uint32_t elapsed = (uint32_t)(now_us() - t_enter);
        uint32_t inner   = (prof->us_path - path0) + (prof->us_conn - conn0);

        prof->us_move_only += (elapsed > inner) ? (elapsed - inner) : 0u;
    }
}

/* A BELIEVER WHO FINDS THE DEAD LOSES A STEP OF BELIEF: most who are left
 * here die, and a body is that fact in front of them. No clock, no other
 * cause; nobody else's value is ever read. */
static void wear_belief(sim_t *sim, const world_t *world, int p)
{
    pawn_t *pw = &sim->pawn[p];

    if (!sim_origin_believes(sim_pawn_origin(world, p))) { return; }
    pw->belief = (pw->belief > (uint8_t)SIM_BELIEF_STEP)
                     ? (uint8_t)(pw->belief - (uint8_t)SIM_BELIEF_STEP) : 0u;
}

/* A STRANGER SEEN IS A STRANGER FOUND. The first time a colonist has one in
 * sight, it calls out, once per stranger, and the ground the stranger mills
 * on is revealed so the leader can walk there. One the leader sees himself
 * is found without a word. */
static void found_news(sim_t *sim, world_t *world)
{
    int s;

    if (sim->run_over != (uint8_t)SIM_RUN_ON) { return; }
    for (s = 0; s < SIM_MAX_PAWNS; ++s) {
        pawn_t *st = &sim->pawn[s];
        int     finder = -1;
        int     f;

        if ((st->joined != 0u) || (st->found != 0u))       { continue; }
        if ((st->tile < 0) || (st->tile >= WORLD_CELLS))    { continue; }
        /* A STRANGER WHO DIED BEFORE ANYONE CAME. Nobody knew;
         * the body is how the colony learns it. It does not call out, so it is
         * found by SIGHT alone, and what killed it is read off it
         * (`sim_pawn_death_need`, or the sea's `drown`). The chronicle wrote
         * the death when it happened, as it writes every death. */
        if (st->alive == 0u) {
            if (s >= sim->pawn_n) { continue; }   /* never woke: not a body */
            for (f = 0; f < SIM_MAX_PAWNS; ++f) {
                const pawn_t *fw = &sim->pawn[f];

                if ((fw->alive == 0u) || (fw->joined == 0u))    { continue; }
                if ((fw->tile < 0) || (fw->tile >= WORLD_CELLS)) { continue; }
                if (chebyshev(fw->tile, st->tile) >
                    world_sight_radius(world, (int)fw->tile))     { continue; }
                st->found = 1u;
                sim->bodies_found++;
                sim_arrival_learn(sim, s, f);
                world_observe(world, f, (int)st->tile, 1, TW_ROUTE_DIRECT);
                /* NAMED IN THE RECORD, NOT JUST COUNTED: who found
                 * the body, and where. */
                sim_chron(sim, (uint8_t)EV_STRANGER_FOUND_DEAD, f, s,
                          st->tile, 0);
                wear_belief(sim, world, f);
                break;
            }
            continue;
        }
        for (f = 0; f < SIM_MAX_PAWNS; ++f) {
            const pawn_t *fw = &sim->pawn[f];
            int           dc;
            int           dr;
            int           r;

            if ((fw->alive == 0u) || (fw->joined == 0u))       { continue; }
            if ((fw->tile < 0) || (fw->tile >= WORLD_CELLS))    { continue; }
            dc = ((int)fw->tile % WORLD_W) - ((int)st->tile % WORLD_W);
            dr = ((int)fw->tile / WORLD_W) - ((int)st->tile / WORLD_W);
            if (dc < 0) { dc = -dc; }
            if (dr < 0) { dr = -dr; }
            /* Seen, or heard: the stranger hails whoever comes near. */
            r  = world_sight_radius(world, (int)fw->tile);
            {
                int call = (st->arrived == 0u) ? SIM_STRANGER_CALL_R : SIM_ARRIVAL_CALL_R;

                if (r < call) { r = call; }
            }
            if ((dc > r) || (dr > r)) { continue; }
            if (f == sim->leader) { finder = f; break; }
            if (finder < 0)       { finder = f; }
        }
        if (finder < 0) { continue; }
        st->found = 1u;
        sim_arrival_learn(sim, s, finder);
        /* WHAT THE FINDER LEARNS, AND HOW. The stranger is in front of them,
         * so that ground is PRESENCE; where it has been living is the
         * stranger SAYING SO, which is the indirect route and the first
         * place in the game it occurs. Both go to the finder, not to the
         * colony at large: the news spreads from them like any other. */
        if ((st->wake_tile >= 0) && (st->wake_tile < WORLD_CELLS)) {
            world_observe(world, finder, (int)st->wake_tile,
                          SIM_STRANGER_MILL_R, TW_ROUTE_TOLD);
        }
        world_observe(world, finder, (int)st->tile, 1, TW_ROUTE_DIRECT);
        sim_chron(sim, (uint8_t)EV_STRANGER_FOUND_ALIVE, finder, s,
                  st->tile, 0);
        /* The leader gets the line and arrow too: a call from past the edge
         * of the screen is no use to a player who is told nothing. */
        sim_tell(sim, (uint8_t)SEV_FOUND_STRANGER, finder, st->tile,
                 (int16_t)s);
    }
}


/* ---- knowledge: how it spreads, and what gets written down --------------
 *
 * Knowledge lands here and in `vis.c` and nowhere else. Jobs, hauling,
 * pathing, the tide and the bell all still read the WORLD. This file's
 * knowledge code decides what is SHOWN and what the colony can plan with,
 * which keeps the game playable. */

/* IS THIS GROUND WORTH SAYING OUT LOUD? The weighting as a number:
 *
 *   3  the ground around the camp -- where everyone is going anyway
 *   2  where the food and the material are: clay, reeds, cockles, samphire,
 *      trees, rock
 *   1  a creek -- the water that cuts people off, and the way home past it
 *   0  plain ground. Told last, and mostly not at all: the budget runs out
 *      long before a roving window gets round to the far corners.
 *
 * IT READS THE WORLD, NOT MEMORY, AND THAT IS CORRECT RATHER THAN A SHORTCUT.
 * The speaker is being asked how important a place it KNOWS is; the importance
 * is a fact about the place. The listener still only ever receives tiles the
 * speaker actually knows -- that test is in `tell_one` and it is the one that
 * matters. */
static int tell_priority(const sim_t *sim, const world_t *world, int tile)
{
    uint8_t prop;

    if ((sim->camp.centre >= 0) &&
        (chebyshev(sim->camp.centre, (int32_t)tile) <= SIM_TELL_CAMP_R)) {
        return 3;
    }
    if ((world->kind[tile] == (uint8_t)K_VEIN) ||
        (world->kind[tile] == (uint8_t)K_WALL)) { return 2; }
    prop = world->prop[tile];
    if ((prop == (uint8_t)PROP_TREE) || (prop == (uint8_t)PROP_REEDS) ||
        (prop == (uint8_t)PROP_COCKLES) || (prop == (uint8_t)PROP_SAMPHIRE)) {
        return 2;
    }
    if (world->chan[tile] != 0u) { return 1; }
    return 0;
}

/* Alive, joined, and on the map: the people who have a colony to talk to. */
static int talks(const sim_t *sim, int p)
{
    const pawn_t *pw = &sim->pawn[p];

    if ((pw->alive == 0u) || (pw->joined == 0u))    { return 0; }
    return ((pw->tile >= 0) && (pw->tile < WORLD_CELLS)) ? 1 : 0;
}

/* AT THE FIRE is `at_hearth`, declared at the top with the rest: the camp has
 * to be BUILT -- a blueprint is not a hearth -- so everything before the camp
 * is finished is a field conversation, which is most of the first tide and is
 * the point. */

/* ONE CONVERSATION. `from` tells `to` what it does not know, most relevant
 * first, up to `budget` tiles. `floor_prio` is 0 at every caller today and the
 * parameter stays because it is the knob that would make a kind of ground
 * un-tellable -- which is a rule about the WORLD and not about conversation,
 * so it should arrive as data rather than as an edit here.
 *
 * TWO PASSES, AND THE FIRST ONE IS FIXED GROUND. The camp's surroundings are
 * scanned every time, so "where we live" reaches a newcomer in one or two
 * conversations however the roving pass happens to be positioned. The roving
 * pass then walks a window from the LISTENER's cursor, in falling priority, so
 * over many conversations it covers the map without ever paying for a
 * whole-map scan.
 *
 * THE CURSOR IS THE LISTENER'S, NOT THE PAIR'S. Thirty-two cursors, not a
 * thousand; and it is the right one, because what a person has not been told
 * yet is a property of that person. */
static int tell_one(sim_t *sim, world_t *world, int from, int to,
                    int floor_prio, int budget)
{
    int passed = 0;
    int prio;
    int at;
    int n;

    if (budget <= 0) { return 0; }
    if ((sim->camp.centre >= 0) && (passed < budget)) {
        int dr;
        int c0 = (int)sim->camp.centre % WORLD_W;
        int r0 = (int)sim->camp.centre / WORLD_W;

        for (dr = -SIM_TELL_CAMP_R; (dr <= SIM_TELL_CAMP_R) && (passed < budget); ++dr) {
            int dc;
            int r = r0 + dr;

            if ((r < 0) || (r >= WORLD_H)) { continue; }
            for (dc = -SIM_TELL_CAMP_R; (dc <= SIM_TELL_CAMP_R) && (passed < budget); ++dc) {
                int c = c0 + dc;
                int t;

                if ((c < 0) || (c >= WORLD_W)) { continue; }
                t = (r * WORLD_W) + c;
                if (!vis_seen(world->vis, t, TW_VIEWER_PAWN(from))) { continue; }
                if (vis_seen(world->vis, t, TW_VIEWER_PAWN(to)))    { continue; }
                vis_learn(world->vis, t, to, TW_ROUTE_TOLD);
                passed++;
            }
        }
    }
    at = (int)vis_tell_cursor(world->vis, to);
    for (prio = 2; (prio >= floor_prio) && (passed < budget); --prio) {
        for (n = 0; (n < SIM_TELL_SCAN) && (passed < budget); ++n) {
            int t = (at + n) % WORLD_CELLS;

            if (!vis_seen(world->vis, t, TW_VIEWER_PAWN(from)))     { continue; }
            if (vis_seen(world->vis, t, TW_VIEWER_PAWN(to)))        { continue; }
            if (tell_priority(sim, world, t) != prio)               { continue; }
            vis_learn(world->vis, t, to, TW_ROUTE_TOLD);
            passed++;
        }
    }
    vis_set_tell_cursor(world->vis, to,
                        (uint16_t)((at + SIM_TELL_SCAN) % WORLD_CELLS));
    return passed;
}

static void knowledge_spread(sim_t *sim, world_t *world)
{
    int to;

    if (sim->run_over != (uint8_t)SIM_RUN_ON)  { return; }
    if ((sim->tick % SIM_TELL_EVERY) != 0u)    { return; }
    for (to = 0; to < SIM_MAX_PAWNS; ++to) {
        int from;
        int speaker = -1;
        int both_in;

        if (!talks(sim, to)) { continue; }
        for (from = 0; from < SIM_MAX_PAWNS; ++from) {
            if (from == to)                                  { continue; }
            if (!talks(sim, from))                           { continue; }
            /* TOGETHER: the same tile or next to it, or both at the fire. */
            if ((chebyshev(sim->pawn[from].tile, sim->pawn[to].tile) > 1) &&
                !(at_hearth(sim, sim->pawn[from].tile) && at_hearth(sim, sim->pawn[to].tile))) { continue; }
            speaker = from;
            break;
        }
        if (speaker < 0) { continue; }
        both_in = at_hearth(sim, sim->pawn[speaker].tile) &&
                  at_hearth(sim, sim->pawn[to].tile);
        (void)tell_one(sim, world, speaker, to, 0,
                       both_in ? SIM_TELL_HEARTH : SIM_TELL_BUDGET);
    }
}

/* IS THIS A FIND? Without a discovery event the chronicle's whole vocabulary
 * would be work done, and nothing the colony LEARNED would have a line in the
 * record.
 *
 * ALREADY-RECORDED GROUND IS NOT A FIND, which is what keeps a forty-tile seam
 * from becoming forty entries: the first entry records the patch. */
static int worth_recording(const world_t *world, int tile)
{
    uint8_t prop;

    if (vis_recorded(world->vis, tile))        { return 0; }
    if ((world->kind[tile] == (uint8_t)K_VEIN) ||
        (world->kind[tile] == (uint8_t)K_WALL)) { return 1; }
    prop = world->prop[tile];
    /* TREES ARE NOT A FIND, AND THAT IS MEASURED RATHER THAN AESTHETIC.
     * They are the commonest prop on a generated island, so with them in this
     * list almost every tile is within `SIM_RECORD_R` of one and three
     * quarters of everything the colony saw came out permanent (seed 7). A forest is scenery; a clay bed, a rock face, a cockle bed, a
     * reed stand and samphire are the four things somebody walks back to. */
    return ((prop == (uint8_t)PROP_REEDS) ||
            (prop == (uint8_t)PROP_COCKLES) || (prop == (uint8_t)PROP_SAMPHIRE))
           ? 1 : 0;
}

/* The find's kind for the event's flags: the same test as worth_recording. */
static uint8_t find_flags(const world_t *world, int tile)
{
    uint8_t code = (uint8_t)CHRON_FIND_NONE;

    if (world->kind[tile] == (uint8_t)K_VEIN)               { code = (uint8_t)CHRON_FIND_CLAY; }
    else if (world->kind[tile] == (uint8_t)K_WALL)          { code = (uint8_t)CHRON_FIND_ROCK; }
    else if (world->prop[tile] == (uint8_t)PROP_REEDS)      { code = (uint8_t)CHRON_FIND_REEDS; }
    else if (world->prop[tile] == (uint8_t)PROP_COCKLES)    { code = (uint8_t)CHRON_FIND_COCKLES; }
    else if (world->prop[tile] == (uint8_t)PROP_SAMPHIRE)   { code = (uint8_t)CHRON_FIND_SAMPHIRE; }
    return (uint8_t)(code << CHRON_F_FIND_SHIFT);
}

/* ONE ENTRY AT MOST PER `SIM_DISCOVER_EVERY` TICKS, AND THE GATE IS THE CLOCK
 * RATHER THAN A STORED DEADLINE. `tick % N` needs no field, so it needs no
 * schema bump and cannot desynchronise across a save -- and it is the same
 * rule either way, because what is being bounded is the rate.
 *
 * WHO WRITES IT DOWN, AND FROM WHERE. In the field a colonist records what is
 * in front of it. At the fire it records from a wider circle, because that is
 * where there is something to write on and time to do it -- and that is
 * the case in which the entry can be HEARSAY, written by somebody who has
 * never stood there. The route goes in the event's flags, so the record says
 * how it was known. */
static void knowledge_record(sim_t *sim, world_t *world)
{
    int p;

    if (sim->run_over != (uint8_t)SIM_RUN_ON)    { return; }
    if ((sim->tick % SIM_DISCOVER_EVERY) != 0u)  { return; }
    for (p = 0; p < SIM_MAX_PAWNS; ++p) {
        int radius;
        int c0;
        int r0;
        int dr;

        if (!talks(sim, p)) { continue; }
        radius = at_hearth(sim, sim->pawn[p].tile) ? (SIM_TELL_CAMP_R * 2)
                                   : world_sight_radius(world, (int)sim->pawn[p].tile);
        c0 = (int)sim->pawn[p].tile % WORLD_W;
        r0 = (int)sim->pawn[p].tile / WORLD_W;
        for (dr = -radius; dr <= radius; ++dr) {
            int dc;
            int r = r0 + dr;

            if ((r < 0) || (r >= WORLD_H)) { continue; }
            for (dc = -radius; dc <= radius; ++dc) {
                int c = c0 + dc;
                int t;

                if ((c < 0) || (c >= WORLD_W)) { continue; }
                t = (r * WORLD_W) + c;
                if (!vis_seen(world->vis, t, TW_VIEWER_PAWN(p))) { continue; }
                if (!worth_recording(world, t))                  { continue; }
                {
                    int told = vis_told(world->vis, t, p) ? 1 : 0;

                    vis_record(world->vis, t, SIM_RECORD_R);
                    emit_flagged(sim, (uint8_t)EV_DISCOVERED, p, t,
                                 (int16_t)world->kind[t],
                                 (uint8_t)((told ? (uint8_t)CHRON_F_TOLD : 0u) |
                                           find_flags(world, t)));
                    sim->discoveries++;
                    if (told != 0) { sim->discoveries_told++; }
                    sim_tell(sim, (uint8_t)SEV_DISCOVERED, p, (int32_t)t,
                             (int16_t)told);
                }
                return;   /* one entry per gate: see above */
            }
        }
    }
}

/* WHAT THE COLONY HAS COME TO KNOW OF ITS WORLD, WRITTEN INTO
 * THE WORLD RECORD.
 *
 * `overworld_t.know` was set once, on the first morning, and never again: the
 * chart worked out everything after that each time it was opened, off the fog
 * as it stood. Two things were wrong with that and they are the same thing.
 * A NAME CAME AND WENT -- a drowning took one colony from 31% of its island to
 * 19% and the cartouche went back to reading THIS SHORE, so the colony forgot
 * what it calls home because one person died. And NONE OF IT WAS SAVED: the
 * improved sight of the neighbouring islands lived in the screen, so a reload
 * was a colony that had never climbed anything.
 *
 * SO IT IS RAISED HERE, IN THE SIM, INTO THE SAVED RECORD, AND ONLY EVER
 * RAISED. A death can pull the shape of a place back into fog, but not
 * un-name it. The per-tile fog still contracts when its last witness dies
 * and the island's outline still narrows with it -- what does not go is the
 * fact that the colony once knew this place well enough to name it, which is
 * an act it performed and which the chart is a record of.
 *
 * TWO CLAUSES, ONE PASS:
 *   HOME  reaches SKETCHED at `SIM_HOME_NAME_PCT` of its land, with its moment
 *         in the chronicle. It never reaches CHARTED, which is "we have walked
 *         it" and belongs to travel.
 *   THE REST  take the best `overworld_quality_from` the colony's eye has ever
 *         reached, so a glimpse improved from the ridge STAYS improved.
 *
 * COST: one pass over the play area and one over the islands, every
 * `SIM_CHART_EVERY` ticks. Neither answer can turn over faster than that.
 * NOT IN `world_hash`, which deliberately does not fold the archipelago:
 * no sim rule reads another island. */
static void world_known(sim_t *sim, world_t *world)
{
    overworld_t *o = &world->over;
    uint16_t     eye;
    uint16_t     home;
    int          i;

    if ((sim->tick % SIM_CHART_EVERY) != 0u) { return; }
    if (o->site_n == 0u)                     { return; }
    home = o->home;
    if (home >= o->site_n)                   { return; }
    /* THE HOME ISLAND NO LONGER NAMES ITSELF, AND THIS IS WHERE IT
     * DID. A clause stood here that raised `know[home]` to `SKETCHED` the
     * moment the colony had walked `SIM_HOME_NAME_PCT` of its land, and the
     * chart then called the place by a name taken from the seed. People in
     * survival mode are not interested in naming islands: a name is an act the
     * colony performs, and it waits for the colony's assent -- the first use of
     * that mechanism when it is built. Until then the chart says THIS SHORE.
     *
     * THE MACHINERY IT WROTE INTO IS LEFT STANDING, DELIBERATELY. `know[home]`
     * is still the saved place a name lives, still raised and never lowered,
     * and the chart still reads it (a name once given stays, and a death
     * cannot un-name a place). `SIM_HOME_NAME_PCT`, `sim_home_known_pct`,
     * `EV_SHORE_NAMED` and `SEV_SHORE_NAMED` are all kept: what is gone is the
     * colony deciding on its own, from a percentage, that it has a home. When
     * assent lands, the leader proposes and they answer, and it raises this
     * same byte and fires these same two lines. */
    eye = sim_colony_eye_dm(world);
    for (i = 0; i < (int)o->site_n; ++i) {
        uint8_t q;

        if (i == (int)home) { continue; }
        q = overworld_quality_from(o, home, (uint16_t)i, eye);
        if (q > o->know[i]) { o->know[i] = q; }
    }
}

/* DEATH IS THREE EFFECTS IN ONE TICK -- alive cleared, held job
 * released, carried ore dropped where the pawn stood. A fourth effect
 * (clearing a K_PAWN tile) would be void: sim_init consumed every K_PAWN
 * tile at spawn and a pawn's position is sim state.
 *
 * JOB RELEASE IS BY KIND. A mining job returns to OPEN for the next pawn --
 * the designation still wants working. A haul job is FREED outright: they
 * are created on demand, one per hauler (job_t's own comment), so an
 * orphaned OPEN haul job would be a job nothing re-creates and no logic
 * expects to find. The sweep test asserts no job keeps pointing at the dead. */
static void pawn_die(sim_t *sim, world_t *world, int p);

static void pawn_die(sim_t *sim, world_t *world, int p)
{
    pawn_t *pawn = &sim->pawn[p];

    pawn->alive = 0u;
    /* AND ITS RELEASE BAND GOES WITH IT.
     *
     * A pawn that dies while held must not keep the bell ringing forever. Two ways
     * it could:
     *
     *   - `recall_low_band` takes only the world, so it CANNOT see aliveness.
     *     A dead pawn's band would go on defining "the lowest ground anyone
     *     works" for fleeing-and-idle pawns -- and a corpse works nothing.
     *   - and any future reader of the array that forgets to check `alive`
     *     inherits the same bug.
     *
     * CLEARING IT AT THE DEATH FIXES BOTH AT ONE SITE, which is why it is here
     * rather than as an `alive` test inside every consumer. The array now means
     * "bands of pawns who are coming back", and a corpse is not. */
    world->recall_band[p] = (uint8_t)RECALL_BAND_UNSET;
    (void)release_job(sim, p);
    if (pawn->carry > 0u) {
        /* A load with no kind recorded is stone, the only thing there was. */
        drop_items(sim, world, (int)pawn->tile,
                   (pawn->carry_kind == (uint8_t)ITEM_NONE) ? ITEM_STONE
                                                            : (int)pawn->carry_kind,
                   (uint32_t)pawn->carry);
        pawn->carry = 0u;
    }
    pawn->haul_state = (uint8_t)HAUL_NONE;
    /* AND THE GROUND ONLY THIS PERSON KNEW GOES WITH THEM.
     *
     * The tiles leave the map unless somebody else has walked them or the
     * colony wrote them down. Recoverable by walking them again -- the cost is
     * time and exposure and there is no unrecoverable state. This is the thing a
     * single shared bitmap could not do, and the whole reason the shared fog was
     * replaced. */
    vis_forget_pawn(world->vis, p);
    sim->deaths++;
    /* The lead itself passes in `settle_succession`, once every death of
     * this tick is in. */
    if ((p == sim->leader) && (sim->run_over == (uint8_t)SIM_RUN_ON)) {
        sim_tell(sim, (uint8_t)SEV_LEADER_DIED, p, pawn->tile, 0);
        emit(sim, (uint8_t)EV_LEADER_DIED, p, pawn->tile, 0);
    }
}

/* THE LEADER'S DEATH PASSES THE LEAD ON, after the tick's other deaths, so
 * an heir who dies on the same tick is never named. Whoever `sim_successor`
 * names leads from this tick: the player steers them, and the camera and
 * orders follow `leader`. With nobody left the lead stays with the dead and
 * the fall ends the run. */
static void settle_succession(sim_t *sim)
{
    int dead = sim->leader;
    int next;

    if ((dead < 0) || (sim->pawn[dead].alive != 0u))   { return; }
    if (sim->run_over != (uint8_t)SIM_RUN_ON)          { return; }
    next = sim_successor(sim);
    if (next < 0) { return; }
    sim_set_leader(sim, next);
    sim_tell(sim, (uint8_t)SEV_SUCCEEDED, next, sim->pawn[next].tile, (int16_t)dead);
    sim_chron(sim, (uint8_t)EV_SUCCEEDED, next, dead, sim->pawn[next].tile, 0);
}

/* DEPTH AND ENTRAPMENT, NOT CONTACT. A living pawn
 * SUBMERGED -- depth >= SIM_WATER_BLOCK_DEPTH, water over its head -- at
 * the end of a tick runs its drown counter; any shallower tick resets it;
 * SIM_DROWN_TICKS of it kill. One sweep, after both the water and the
 * pawns have moved, so walked-into and closed-over run the SAME test on
 * the same tick -- the exposure definition is this line and no other, and
 * deaths no longer equal first submersions, they equal the observer's
 * independent count of pawns it saw submerged for the full duration
 * (scenario.c).
 *
 * "AND CUT OFF" IS EMERGENT, NOT TESTED HERE. A submerged pawn with
 * anywhere to stand escapes through escape_step in at most
 * SIM_MOVE_TICKS * SIM_WATER_MOVE_MULT ticks per step -- far inside
 * SIM_DROWN_TICKS -- so the counter only ever completes on a pawn with no
 * way out. The death condition (submerged AND cut off, over time) has
 * entrapment expressed by the escape that did not happen rather than by a
 * reachability query this sweep would have to trust: the question is "did it
 * get out", and this counts exactly that. */
static void drown_sweep(sim_t *sim, world_t *world)
{
    int p;
    int living = 0;

    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim->pawn[p].alive == 0u)                 { continue; }
        if (world_water_depth(world, (int)sim->pawn[p].tile) <
            (uint8_t)SIM_WATER_BLOCK_DEPTH) {
            sim->pawn[p].drown = 0u;
            continue;
        }
        /* THE TICK LETHAL WATER BEGINS, SPLIT BY HOW THE PAWN GOT THERE.
         * `prev_tile` is where it stood at the end of last tick, so a
         * different tile now means it WALKED in and the same tile means the
         * water CAME to it. The retreat instinct only ever fires on the second,
         * so the split says whether the instinct guards the way people
         * actually die. Counted once per drowning episode, at its start. */
        if (sim->pawn[p].drown == 0u) {
            /* A NEGATIVE `stood_tile` IS "NEVER STEPPED" AND COUNTS AS STILL,
             * which is the same branch as "same tile" -- written as one
             * condition rather than two arms with identical bodies. */
            if ((sim->pawn[p].stood_tile >= 0) &&
                (sim->pawn[p].tile != sim->pawn[p].stood_tile)) {
                sim->drown_start_walked++;
            } else {
                sim->drown_start_still++;
                /* AND WHAT IT WAS DOING, at this same tick. */
                classify_drowning(sim, p);
            }
        }
        sim->pawn[p].drown++;
        if (sim->pawn[p].drown < (uint16_t)SIM_DROWN_TICKS) { continue; }
        /* The chronicle line lands HERE, at the site that knows the cause,
         * not in pawn_die -- when a second way to die arrives, its own site
         * emits its own type and pawn_die stays the cause-blind common tail.
         * Emitted BEFORE the death so the actor ref still resolves against a
         * living pawn; magnitude is the water over its head, the quantity the
         * tide-derived axes want. */
        learn_by_hearing(sim, world, p);
        emit_flagged(sim, (uint8_t)EV_DROWNED, p, sim->pawn[p].tile,
                    (int16_t)world_water_depth(world, (int)sim->pawn[p].tile),
                    death_heard(sim, world, p, sim->pawn[p].tile) ? (uint8_t)CHRON_F_HEARD : 0u);
        record_hearers(sim, world, p, sim->pawn[p].tile);
        sim_tell(sim, (uint8_t)SEV_DROWNED, p, sim->pawn[p].tile,
                 (int16_t)world_water_depth(world, (int)sim->pawn[p].tile));
        pawn_die(sim, world, p);
    }
    /* The needs' deaths came first this tick; all of them are in now. */
    settle_succession(sim);
    /* THE COLONY IS THE FOUND, and the run is over when the last of them
     * dies, whoever else still lives. The found guard keeps a world that never
     * had a colony -- the artlab, a bare harness world -- from being born over.
     * Set once. */
    if ((sim->run_over == (uint8_t)SIM_RUN_ON) && (sim_colony_found(sim) > 0) &&
        (sim_colony_living(sim) == 0)) {
        sim->run_over = (uint8_t)SIM_RUN_COLONY_FELL;
        sim_tell(sim, (uint8_t)SEV_COLONY_FELL, -1, -1, 0);
    }
    /* THE FALL: nobody alive on the island at all.
     * It freezes pawn simulation, so it waits for the strangers too: a
     * stranger outliving the colony goes on living. The pawn_n guard keeps a
     * world that never had pawns from being born fallen. Set once, never
     * cleared. */
    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim->pawn[p].alive != 0u) { living++; }
    }
    if ((sim->pawn_n > 0) && (living == 0) && (world->fall == 0u)) {
        world->fall = 1u;
        if (sim->run_over == (uint8_t)SIM_RUN_ON) {
            sim->run_over = (uint8_t)SIM_RUN_COLONY_FELL;
            sim_tell(sim, (uint8_t)SEV_COLONY_FELL, -1, -1, 0);
        }
    }
}

/* EV_WOKE for everyone, on the first tick rather than in sim_init: a
 * loaded save never reaches tick 1, so nobody wakes twice. */
static void chronicle_waking(sim_t *sim)
{
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim->pawn[p].alive == 0u) { continue; }
        emit(sim, (uint8_t)EV_WOKE, p, sim->pawn[p].wake_tile, 0);
    }
}

/* HIGH WATER, THE TURN, AND THE SLICE GOAL. High water is the
 * tick the tide's direction flips to falling; the turn is the first band the
 * water gives back after it. A spring high from the SIM_GOAL_FIRST_SPRING-th
 * on, passing with the camp standing, the leader and a colonist alive, and
 * EVERYONE found (joined, living or dead) meets the goal, once. The first
 * spring high comes too soon to be a fair test.
 *
 * It used to be "at least SIM_GOAL_FOUND (4) of the seven". With a colony of
 * three that bar cannot be met at all, so the clause would have gone from a rule
 * to a wall. Everyone found is the same intent at the new size, and it is asked
 * of `pawn_n` -- the roster that actually woke -- so a site that placed one
 * fewer person is still winnable. */
static void check_goal(sim_t *sim, const world_t *world)
{
    int p;
    int others = 0;
    int found  = sim_colony_found(sim);   /* the camp's recipe reads the same count */

    (void)world;
    if (sim->goal != 0u) { return; }
    if (sim->spring_highs < (uint16_t)SIM_GOAL_FIRST_SPRING) { return; }
    if (sim->camp.state != (uint8_t)CAMP_DONE) { return; }
    if ((sim->leader < 0) || (sim->pawn[sim->leader].alive == 0u)) { return; }
    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim->pawn[p].joined == 0u)       { continue; }
        if (p == sim->leader)                { continue; }
        if (sim->pawn[p].alive == 0u)        { continue; }
        others++;
    }
    if ((others == 0) || (found < sim->pawn_n)) { return; }
    sim->goal = 1u;
    sim->card_owed |= (uint8_t)CARD_OWED_SPRING;
    sim_tell(sim, (uint8_t)SEV_SPRING_SURVIVED, sim->leader, sim->camp.centre, 0);
    emit(sim, (uint8_t)EV_SPRING_SURVIVED, sim->leader, sim->camp.centre,
         (int16_t)others);
}

static int need_speaker(const sim_t *sim);

/* THE FLATS ARE OUT. The clay beds lie between the neap floor and the neap
 * high, so every ebb gives them back: told once per low, when the falling
 * water reaches the neap floor with a clay bed dry; the next rise past the
 * floor re-arms it. `tile` = the dry bed nearest the leader, `other` = how
 * many are dry. */
static void flats_news(sim_t *sim, const world_t *world, uint8_t wl0)
{
    uint8_t wl = world->tide.waterline;
    int32_t from;
    int     best = -1;
    int     best_d = COST_MAX;
    int     n = 0;
    int     i;
    int     who;

    if (wl > world->site.neap_floor_band) { sim->flats_told = 0u; return; }
    if ((sim->flats_told != 0u) || (wl >= wl0))  { return; }
    if (sim->run_over != (uint8_t)SIM_RUN_ON)    { return; }
    who  = need_speaker(sim);
    from = (sim->leader >= 0) ? sim->pawn[sim->leader].tile : 0;
    for (i = 0; i < WORLD_CELLS; ++i) {
        int d;

        if (!is_flats_work(world, (int32_t)i)) { continue; }
        if (world->wet[i] != 0u)               { continue; }
        n++;
        d = manhattan_cost(from, (int32_t)i);
        if (d < best_d) { best_d = d; best = i; }
    }
    if (best < 0) { return; }
    sim->flats_told = 1u;
    sim_tell(sim, (uint8_t)SEV_FLATS_OUT, who, (int32_t)best,
             (int16_t)((n > 32767) ? 32767 : n));
}

/* WAS ANYBODY THERE TO SEE IT?
 *
 * THE WHOLE WITNESSING RULE, IN ONE FUNCTION, because a rule spread over three
 * call sites is a rule that will disagree with itself. A tide counts when, at
 * the moment it turned, at least one person was
 *
 *   - ALIVE and a MEMBER of the colony. A stranger has not thrown in with
 *     these people yet, so what it saw is its own until it is rallied --
 *     at which point its knowledge arrives in one OR like any other member's,
 *     but the tides it watched alone do not retroactively join the colony's
 *     count.
 *   - AWAKE. `sim_pawn_need_act(p) == NEED_ACT_SLEEP` is being asleep, not
 *     walking to bed, so a colonist crossing the flats on its way to the hut
 *     still sees the water.
 *   - IN A POSITION TO SEE THE WATER: some wet tile within `SIM_WATCH_R`, or
 *     within the fog's own radius where that is longer. It is NOT the fog's
 *     radius alone, and `SIM_WATCH_R` carries the measurement that says why --
 *     the same shape of finding `SIM_STRANGER_CALL_R` was added for.
 *
 * COST: at most SIM_MAX_PAWNS x (2r+1)^2 byte reads every SIM_WATCH_EVERY
 * ticks, returning on the first person who can see -- so the common case is
 * one pawn and a few rows. Bounded, and nowhere near a per-tick system. */
static int tide_watched(const sim_t *sim, const world_t *world)
{
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        const pawn_t *pw = &sim->pawn[p];
        int           r;
        int           col;
        int           row;
        int           dr;

        if ((pw->alive == 0u) || (pw->joined == 0u))          { continue; }
        if (sim_pawn_need_act(sim, p) == NEED_ACT_SLEEP)      { continue; }
        r   = world_sight_radius(world, (int)pw->tile);
        if (r < SIM_WATCH_R) { r = SIM_WATCH_R; }
        col = (int)pw->tile % WORLD_W;
        row = (int)pw->tile / WORLD_W;
        for (dr = -r; dr <= r; ++dr) {
            int rr = row + dr;
            int dc;

            if ((rr < 0) || (rr >= WORLD_H)) { continue; }
            for (dc = -r; dc <= r; ++dc) {
                int cc = col + dc;

                if ((cc < 0) || (cc >= WORLD_W))         { continue; }
                if (world->wet[world_idx(cc, rr)] != 0u) { return 1; }
            }
        }
    }
    return 0;
}

/* ONE LOOK: is anybody watching the water now, and how high is it?
 *
 * Sampled through the cycle rather than at the turn -- see SIM_WATCH_EVERY for
 * the measurement that forced it. `watch_high` is what makes the mark honest:
 * it is the highest waterline SOMEBODY WAS LOOKING AT, so a colony that heeds
 * the way-home shout and is indoors by the top of the tide keeps a mark short
 * of where the sea really goes, and has to stand somewhere and watch on
 * purpose to correct it. That is the under-warning arriving as play, and it is
 * where a watch duty will attach when it is built. */
static void tide_watch(sim_t *sim, const world_t *world)
{
    if (!tide_watched(sim, world)) { return; }
    sim->watch_seen = 1u;
    if (world->tide.waterline > sim->watch_high) {
        sim->watch_high = world->tide.waterline;
    }
}

/* One stage on, with its moment in the chronicle. `at` is where the leader
 * stood, so the line has a place like every other. */
static void tide_stage_up(sim_t *sim, uint8_t stage, uint8_t ev, int16_t mag)
{
    int32_t at = (sim->leader >= 0) ? sim->pawn[sim->leader].tile : -1;

    sim->tide_stage = stage;
    if (sim->run_over != (uint8_t)SIM_RUN_ON) { return; }
    sim_tell(sim, (uint8_t)SEV_TIDE_LEARNED, sim->leader, at, (int16_t)stage);
    /* THE LAST STAGE STILL RAISES `SEV_SEA_LEARNED`. It is what the gauge,
     * the alerts and the playtest scripts have always listened for; the staged
     * learning changes when it arrives rather than what it means. */
    if (stage == (uint8_t)SIM_TIDE_LEARNED) {
        sim_tell(sim, (uint8_t)SEV_SEA_LEARNED, sim->leader, at, 0);
    }
    emit(sim, ev, sim->leader, at, mag);
}

/* ONE WATCHED HIGH WATER, AND WHAT IT TEACHES.
 *
 * Called at the turn, after the watch test. The ladder is cumulative and one
 * rung a tide: a colony that has been watching all along still learns the
 * stages in order, because each one rests on the one below it.
 *
 * THE MARK IS KEPT FROM THE FIRST WATCHED TIDE, before the stage that names
 * it. The flood warning is read off the highest water they have watched, and a
 * colony that has seen the water knows how far up it came whether or not it has
 * thought to call that a mark yet. What the STAGE adds is that the mark is kept,
 * drawn and beatable. */
static void tide_learning(sim_t *sim, const world_t *world, int spring)
{
    uint8_t  mark = sim->watch_high;
    uint32_t day  = sim->tick / SIM_DAY_TICKS;
    int      seen = (sim->watch_seen != 0u);
    int      later;
    uint8_t  rung;

    /* The window closes here and the next one opens: what was seen between
     * this high water and the last is what this tide taught. */
    sim->watch_seen = 0u;
    sim->watch_high = 0u;
    /* A storm's water teaches the tide no more than a spring would. */
    if ((world->tide.surge_high != 0u) && (world->tide.cycle == world->tide.surge_cycle) &&
        (mark > world->site.tide_bands)) {
        mark = (uint8_t)world->site.tide_bands;
    }

    /* THE DAY CLOSES WHEN A HIGH FALLS IN A NEW ONE. A day is WHOLE when no
     * high water in it went unwatched -- which needs no count of how many a
     * day has, and so stays right on a site with one tide a day or three. */
    if (day != sim->watch_day) {
        if ((sim->day_highs > 0u) && (sim->day_missed == 0u) &&
            (sim->days_watched < 0xFFFFu)) {
            sim->days_watched++;
        }
        sim->watch_day  = day;
        sim->day_highs  = 0u;
        sim->day_missed = 0u;
    }
    if (seen == 0) { sim->day_missed = 1u; return; }
    if (sim->day_highs < 127u)     { sim->day_highs++; }
    if (sim->tides_watched < 0xFFFFu)   { sim->tides_watched++; }
    if ((spring != 0) && (sim->springs_watched < 0xFFFFu)) { sim->springs_watched++; }

    /* THE MARK, AND THE SEA BEATING IT. Provisional by construction. */
    if (mark > sim->hw_mark) {
        uint8_t was = sim->hw_mark;

        sim->hw_mark = mark;
        if ((was != 0u) && (sim->tide_stage >= (uint8_t)SIM_TIDE_MARK) &&
            (sim->run_over == (uint8_t)SIM_RUN_ON)) {
            int32_t at = (sim->leader >= 0) ? sim->pawn[sim->leader].tile : -1;

            sim->mark_beaten++;
            sim_tell(sim, (uint8_t)SEV_MARK_BEATEN, sim->leader, at, (int16_t)mark);
            emit(sim, (uint8_t)EV_MARK_BEATEN, sim->leader, at, (int16_t)mark);
        }
    }

    /* READ BEFORE THE LADDER MOVES, AND SAID ONLY ON A HIGH NO RUNG FIRES ON:
     * the message line holds one thing, so a rung's line and this one on the
     * same tick would lose one of them. A cycle that divides the day (an old
     * save's 6,000) brings the water at the same hours for ever, and the colony
     * must not say otherwise. */
    rung  = sim->tide_stage;
    later = (sim->tide_later_told == 0u) &&
            (sim->tide_stage >= (uint8_t)SIM_TIDE_RHYTHM) &&
            (sim->days_watched >= (uint16_t)SIM_RHYTHM_DAYS) &&
            (world->site.cycle_ticks != 0u) &&
            ((SIM_DAY_TICKS % (uint32_t)world->site.cycle_ticks) != 0u);

    switch (sim->tide_stage) {
    case SIM_TIDE_NOTHING: {
        /* THE RHYTHM. On a coast whose tides are unequal the unit is the DAY
         * and not the tide: you cannot see an inequality in one high water. */
        int got = (sim_tide_rhythm(world) == SIM_RHYTHM_TWO_UNEQUAL)
                      ? (sim->days_watched >= (uint16_t)SIM_RHYTHM_DAYS)
                      : (sim->tides_watched >= (uint16_t)SIM_RHYTHM_TIDES);

        if (got) {
            tide_stage_up(sim, (uint8_t)SIM_TIDE_RHYTHM,
                          (uint8_t)EV_TIDE_RHYTHM,
                          (int16_t)sim_tide_rhythm(world));
        }
        break;
    }
    case SIM_TIDE_RHYTHM:
        /* THE MARK IS NAMED at the next watched high after the pattern: the
         * colony now knows what it is looking at and starts keeping it. */
        tide_stage_up(sim, (uint8_t)SIM_TIDE_MARK,
                      (uint8_t)EV_HIGH_WATER_MARK, (int16_t)sim->hw_mark);
        break;
    case SIM_TIDE_MARK:
        if (sim->springs_watched >= (uint16_t)SIM_LEARN_SPRINGS) {
            tide_stage_up(sim, (uint8_t)SIM_TIDE_LEARNED,
                          (uint8_t)EV_SEA_LEARNED, 0);
        }
        break;
    default:
        break;
    }

    if ((later != 0) && (sim->tide_stage == rung) &&
        (sim->run_over == (uint8_t)SIM_RUN_ON)) {
        int32_t at = (sim->leader >= 0) ? sim->pawn[sim->leader].tile : -1;

        sim->tide_later_told = 1u;
        sim_tell(sim, (uint8_t)SEV_TIDE_LATER, sim->leader, at, 0);
        emit(sim, (uint8_t)EV_TIDE_LATER, sim->leader, at, 0);
    }
}

/* AND THIS IS WHY `tide_events` TOOK A NON-CONST WORLD. It promised
 * not to change the world and now it does, once a cycle, in one place: the sea
 * getting into a seep is a thing the tide DOES to the ground, and the high
 * water is where that is already being counted. */
static void seeps_at_high_water(world_t *world);
static void seeps_touch_tick(world_t *world, int blowing);

static void tide_events(sim_t *sim, world_t *world, int8_t dir0,
                        uint8_t wl0)
{
    if ((sim->tick % SIM_WATCH_EVERY) == 0u) { tide_watch(sim, world); }
    flats_news(sim, world, wl0);
    seeps_touch_tick(world, sim->blowing != 0u);   /* every tick sees the sea, not just the turn */
    if ((dir0 > 0) && (world->tide.dir < 0)) {
        int spring = site_cycle_is_spring(&world->site, world->tide.cycle,
                                          world_moon_at_cycle(world, world->tide.cycle));

        sim_tell(sim, (uint8_t)SEV_HIGH_TIDE, -1, -1, (int16_t)spring);
        seeps_at_high_water(world);   /* salt in, and salt slowly out */
        sim->turn_pending = 1u;
        tide_learning(sim, world, spring);
        if (spring != 0) {
            sim->spring_highs++;
            check_goal(sim, world);
        }
        sim_storm_at_high(sim, world);
    }
    if ((sim->turn_pending != 0u) && (world->tide.waterline < wl0)) {
        sim->turn_pending = 0u;
        sim_tell(sim, (uint8_t)SEV_TIDE_TURNING, -1, -1, 0);
    }
}

void sim_tick(sim_t *sim, world_t *world, sim_profile_t *prof)
{
    uint64_t t_start = now_us();
    uint64_t t0;

    /* THE ORDER IS A CONTROL, NOT A COMMENT. A load replaces `kind`
     * and `band` under `conn`'s group labels, and the mechanism of a pawn
     * re-planning a route to the job it still holds runs through `conn_reachable`
     * at the mining and haul sites in sim.c. Pathing
     * before the rebuild answers from the PREVIOUS world's labels: a colonist
     * declared unreachable, or worse declared reachable, against terrain that
     * is no longer there.
     *
     * REFUSING HERE IS SILENT AND COUNTED. This returns early and increments a
     * counter, and nothing else happens. `conn_stale_refusals()` is an observable
     * for a TEST, not for a person -- in play, an unaccounted-for refusal is a world
     * that simply stops. The loudness lives in `main.c`'s message line:
     * `bar_text()` reports the halt and why.
     *
     * It does not advance the clock, so nothing downstream sees a half-run
     * tick. In the game it should never fire: `main.c` rebuilds immediately
     * after a successful load, and the guard is for the caller that stops. */
    if (conn_stale()) {
        conn_note_stale_refusal();
        return;
    }

    g_side_fresh = 0;
    sim->tick++;
    {
        int32_t fires[PATH_FIRE_MAX];
        int     nf = 0;
        int     q;

        fires[nf++] = sim_fire_tile(sim);
        if (sim_hearth_lit(sim)) { fires[nf++] = sim_hearth_tile(sim); }
        for (q = 0; (q < sim->pawn_n) && (nf < PATH_FIRE_MAX); ++q) {
            fires[nf++] = sim_stranger_fire(sim, q);
        }
        path_set_fires(fires, nf);
    }
    if (sim->tick == 1u) { chronicle_waking(sim); }
    {
        int p;

        /* The drawing hint drains before anyone moves, so a walking pawn's
         * slide matches its move_wait tick for tick (sim.h: slide_left). */
        for (p = 0; p < sim->pawn_n; ++p) {
            if (sim->pawn[p].slide_left > 0u) { sim->pawn[p].slide_left--; }
        }
    }
    /* THE SEA IS NO LONGER LEARNED ON A TICK. The announcement stood
     * here, keyed to `sim_sea_learned_tick`; it is raised at the turn of a
     * WATCHED tide now (`tide_learning`), with the three stages before it. */

    /* THE FALL REFUSES PAWN SIMULATION, NOT THE TICK. A fallen world's sim_tick
     * still advances the tide and rebuilds connectivity -- the water keeps sweeping
     * over the dead colony -- and skips assignment, movement and the drown sweep, so
     * pawn and job state is frozen BY THIS FLAG and not by anyone ceasing to call.
     * The proof form is: N post-fall calls, pawn state frozen, wet advancing. */
    if (world->fall != 0u) {
        int8_t  dir0 = world->tide.dir;
        uint8_t wl0  = world->tide.waterline;

        t0 = now_us();
        if (tide_tick(world) != 0) {
            conn_rebuild(world);
        }
        tide_events(sim, world, dir0, wl0);
        if (shore_after_tide(sim, world, dir0) != 0) { conn_rebuild(world); }
        prof->us_tide  += (uint32_t)(now_us() - t0);
        prof->us_total += (uint32_t)(now_us() - t_start);
        return;
    }

    sim_storm_tick(sim, world);
    /* Dawn: does anyone new come to the island? */
    sim_arrival_tick(sim, world);
    /* And is a wreck on its way; has anyone come upon one? */
    sim_wreck_tick(sim, world);
    /* The night's sleep filed at sunset, and the evening's check. */
    evening_tick(sim, world);
    /* And what is said at the fire, if anything. */
    sim_talk_tick(sim, world);

    /* Job assignment every 10 ticks, movement every tick. Whether
     * those cadences survive contact is a measured result, not an assumption. */
    if ((sim->tick % 10u) == 0u) {
        t0 = now_us();
        assign_jobs(sim, world);
        prof->us_assign += (uint32_t)(now_us() - t0);
    }

    /* THE TIDE, BEFORE MOVEMENT. A pawn should walk on the world as the
     * water left it this tick, not as it was last tick -- otherwise the
     * first tick after a sweep routes pawns through tiles that are already
     * under water.
     *
     * ONE conn_rebuild CALL SITE, AND THIS IS IT. tide_tick
     * returns non-zero on the tick a sweep completes and on no other, so
     * "connectivity is rebuilt once per sweep, not once per tile" is
     * checkable by reading this line rather than by trusting that nothing
     * inside the tide calls it too. The natural implementation -- mutate a
     * tile, rebuild -- is the wrong one and does not look wrong while you
     * write it, which is why the seam is a return value.
     *
     * A SWEEP IS ONE BAND STEP. See tide.h. */
    t0 = now_us();
    {
        int8_t  dir0 = world->tide.dir;
        uint8_t wl0  = world->tide.waterline;

        if (tide_tick(world) != 0) {
            conn_rebuild(world);
            reopen_blocked(sim);
        }
        tide_events(sim, world, dir0, wl0);
        if (shore_after_tide(sim, world, dir0) != 0) {
            conn_rebuild(world);
            reopen_blocked(sim);
        }
    }
    prof->us_tide += (uint32_t)(now_us() - t0);

    t0 = now_us();
    move_pawns(sim, world, prof);
    prof->us_move += (uint32_t)(now_us() - t0);

    needs_tick(sim, world);
    drown_sweep(sim, world);
    need_material_check(sim, world);

    prof->us_total += (uint32_t)(now_us() - t_start);
}

void sim_finalise(sim_t *sim)
{
    int j;

    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        if (sim->job[j].state == (uint8_t)JOB_BLOCKED) {
            int owner = (sim->job[j].owner >= 0) ? (int)sim->job[j].owner : -1;

            emit(sim, (uint8_t)EV_ABANDONED, owner, sim->job[j].tile, 0);
        }
    }
}

uint32_t sim_hash(const sim_t *sim, const world_t *world)
{
    uint32_t hash = world_hash(world);
    int      i;

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        hash ^= (uint32_t)sim->pawn[i].tile;      hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].alive;     hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].work;      hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].move_wait; hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].idle_wait; hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].roles;     hash *= FNV_PRIME;
        hash ^= sim->pawn[i].id.v;                hash *= FNV_PRIME;
        hash ^= (uint32_t)(sim->pawn[i].job + 1); hash *= FNV_PRIME;
        /* Added with the MILESTONE sampler, and the hash value changes because of it.
         *
         * These two decide WHEN MILESTONE fires and WHAT IT CARRIES, and
         * neither was hashed -- `jobs_done` never has been, which was harmless
         * while it only tripped two fixed thresholds and is not now.
         *
         * Without them check-device can pass while the two platforms emit
         * DIFFERENT LEDGERS: grade_hist is a colony-wide histogram, so an
         * identical histogram can be reached through a different per-pawn
         * attribution of the same draws, and every MILESTONE magnitude would
         * differ with the hash still matching. That is a check that fills in the
         * same answer whether or not the thing it is supposed to cover diverged.
         * The chronicle is not hashed at all, so this is the only place the
         * divergence could surface. */
        hash ^= (uint32_t)sim->pawn[i].jobs_done; hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].grade_sum; hash *= FNV_PRIME;
        /* Death converts `carry` into hashed world->ore, so an unhashed
         * cross-platform carry divergence would surface only AT the drop, as a
         * mystery in the ore array. Hash the source, not just the destination. */
        hash ^= (uint32_t)sim->pawn[i].carry;      hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].haul_state; hash *= FNV_PRIME;
        /* The drown counter decides when `alive` flips, so
         * an unhashed cross-platform divergence in it would surface only AT
         * the death -- hash the source, not just the outcome (same as carry). */
        hash ^= (uint32_t)sim->pawn[i].drown;      hash *= FNV_PRIME;
        /* The observation and the flee state decide job
         * release and every step of a retreat -- same argument. */
        hash ^= (uint32_t)sim->pawn[i].seen_depth; hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].fleeing;    hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].joined;     hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].carry_kind; hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].wake_tile;  hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].found;      hash *= FNV_PRIME;
        /* A stranger's fire decides where it warms and sleeps. */
        if (sim->pawn[i].sfire_fuel > 0u) {
            hash ^= (uint32_t)sim->pawn[i].sfire_tile; hash *= FNV_PRIME;
            hash ^= (uint32_t)sim->pawn[i].sfire_fuel; hash *= FNV_PRIME;
        }
        /* The evening's work in hand and the nights' sleep decide
         * who readies what and when the colony is stable. Folded only when
         * set, so a run with no night in it hashes as it always did. */
        if ((sim->pawn[i].fside | sim->pawn[i].slept_now | sim->pawn[i].slept_last) != 0) {
            hash ^= (uint32_t)sim->pawn[i].fside;      hash *= FNV_PRIME;
            hash ^= (uint32_t)sim->pawn[i].slept_now;  hash *= FNV_PRIME;
            hash ^= (uint32_t)sim->pawn[i].slept_last; hash *= FNV_PRIME;
        }
        /* Practice decides how fast the work goes and how safe the flats
         * are. Folded only where some has been done. */
        {
            int r;

            for (r = 0; r < SIM_ROLE_MAX; ++r) {
                if (sim->prac[i][r] != 0u) {
                    hash ^= (uint32_t)(r + 1);                 hash *= FNV_PRIME;
                    hash ^= (uint32_t)sim->prac[i][r];         hash *= FNV_PRIME;
                }
            }
            if (sim->pawn[i].prac_told != 0u) {
                hash ^= (uint32_t)sim->pawn[i].prac_told;      hash *= FNV_PRIME;
            }
        }
    }
    for (i = 0; i < FIRESIDE_KINDS; ++i) {
        if (sim->ready[i] != 0u) {
            hash ^= (uint32_t)(i + 1);          hash *= FNV_PRIME;
            hash ^= (uint32_t)sim->ready[i];    hash *= FNV_PRIME;
        }
    }
    if ((sim->stable_run | sim->stable_reached) != 0) {
        hash ^= (uint32_t)sim->stable_run;      hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->stable_reached;  hash *= FNV_PRIME;
    }
    /* What has been said at the fire, folded only once something has. */
    if (sim->talk_night != 0u) {
        hash ^= (uint32_t)sim->talk_night;      hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->talk_last;       hash *= FNV_PRIME;
        for (i = 0; i < 5; ++i) {
            hash ^= (uint32_t)sim->talk_said[i]; hash *= FNV_PRIME;
        }
        /* The two bytes the new origins' lines added fold only once set, so a
         * colony that has said none of them hashes as it always did. */
        for (i = 5; i < SIM_TALK_SAID_BYTES; ++i) {
            if (sim->talk_said[i] != 0u) {
                hash ^= (uint32_t)sim->talk_said[i]; hash *= FNV_PRIME;
            }
        }
    }
    /* Folded only once set, so a run with no short spell told hashes as before. */
    if (sim->talk_short_told != 0u) {
        hash ^= 0x5137u;                         hash *= FNV_PRIME;
    }
    /* The night's stories, folded only once one has been told. */
    if (sim->tale_night != 0u) {
        hash ^= (uint32_t)sim->tale_night;      hash *= FNV_PRIME;
        for (i = 0; i < SIM_MAX_PAWNS; ++i) {
            hash ^= (uint32_t)sim->tale[i];     hash *= FNV_PRIME;
        }
    }
    for (i = 0; i < SIM_MAX_JOBS; ++i) {
        hash ^= (uint32_t)sim->job[i].tile;        hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->job[i].state;       hash *= FNV_PRIME;
        hash ^= (uint32_t)(sim->job[i].owner + 1); hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->job[i].kind;        hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->job[i].item;        hash *= FNV_PRIME;
    }
    hash ^= sim->tick;   hash *= FNV_PRIME;
    /* The year's origin decides every day's season, so the weather: hash the
     * source, not just what it moves. */
    hash ^= (uint32_t)sim->year_day0; hash *= FNV_PRIME;
    /* The arrival clock sets tomorrow's odds. */
    hash ^= (uint32_t)sim->arr_wait;  hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->arr_count; hash *= FNV_PRIME;
    /* So does the wreckage clock; the pieces are where the sea left them. */
    hash ^= (uint32_t)sim->wreck_wait;    hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->wreck_count;   hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->wreck_pending; hash *= FNV_PRIME;
    for (i = 0; i < SIM_WRECK_MAX; ++i) {
        hash ^= (uint32_t)sim->wreck[i].tile;  hash *= FNV_PRIME;
        hash ^= ((uint32_t)sim->wreck[i].kind << 8) | (uint32_t)sim->wreck[i].state;
        hash *= FNV_PRIME;
    }
    hash ^= sim->mined;  hash *= FNV_PRIME;
    for (i = 0; i < GRADE_COUNT; ++i) {
        hash ^= sim->grade_hist[i]; hash *= FNV_PRIME;
    }
    hash ^= sim->stockpiled;    hash *= FNV_PRIME;
    hash ^= sim->ore_saturated; hash *= FNV_PRIME;
    hash ^= sim->idle_picks; hash *= FNV_PRIME;
    hash ^= sim->idle_walks_dropped; hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->camp.centre;   hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->camp.state;    hash *= FNV_PRIME;
    for (i = 0; i < ITEM_KINDS; ++i) {
        hash ^= (uint32_t)sim->camp.have[i]; hash *= FNV_PRIME;
    }
    hash ^= (uint32_t)sim->camp.progress; hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->run_over;      hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->goal;          hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->first_wood;    hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->first_stone;   hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->turn_pending;  hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->spring_highs;  hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->flats_told;    hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->first_clay;    hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->first_reed;    hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->sea_told;      hash *= FNV_PRIME;
    for (i = 0; i < ITEM_KINDS; ++i) {
        hash ^= sim->sea_lost[i]; hash *= FNV_PRIME;
    }
    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        hash ^= (uint32_t)sim->pawn[i].home_told; hash *= FNV_PRIME;
        hash ^= (uint32_t)sim->pawn[i].homeward;  hash *= FNV_PRIME;
        /* Folded only once set, so a run nobody is warned in keeps its hash. */
        if (sim->pawn[i].home_floor != 0u) {
            hash ^= ((uint32_t)i << 8) | (uint32_t)sim->pawn[i].home_floor;
            hash *= FNV_PRIME;
        }
    }
    if (sim->camp.screen != (uint8_t)SCREEN_NONE) {
        hash ^= 0x5C00u | (uint32_t)sim->camp.screen; hash *= FNV_PRIME;
    }
    if ((sim->storm_on != 0u) || (sim->storm_mornings != 0u)) {
        hash ^= ((uint32_t)sim->storm_on << 16) | ((uint32_t)sim->storm_mornings << 8) |
                (uint32_t)sim->storm_fire_out;
        hash *= FNV_PRIME;
        hash ^= ((uint32_t)sim->storm_took[ITEM_WOOD] << 16) | (uint32_t)sim->storm_took[ITEM_REED];
        hash *= FNV_PRIME;
    }
    /* Folded only once a storm has been lived through. */
    if (sim->storms_lived != 0u) {
        hash ^= ((uint32_t)sim->storms_lived << 8) | (uint32_t)sim->storm_mark;
        hash *= FNV_PRIME;
    }
    hash ^= (uint32_t)sim->danger;        hash *= FNV_PRIME;
    /* Chunk A: the needs and the hearth. And the fire, which is a
     * second thing warmth and a cooked meal can come from, so a divergence in
     * it is a divergence in who lives. */
    hash ^= (uint32_t)sim->camp.hearth;   hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->fire.fuel;     hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->fire.tile;     hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->fire_ever;     hash *= FNV_PRIME;
    /* AND THE SEEPS, which the sim reads to decide who can drink. They
     * live in `world_t` and are folded HERE rather than in `world_hash`
     * because `world_hash`'s fold is per-tile arrays and this is a list --
     * the same reason the camp and the pole are folded here. */
    hash ^= (uint32_t)world->seep_n;      hash *= FNV_PRIME;
    for (i = 0; i < (int)world->seep_n; ++i) {
        hash ^= (uint32_t)world->seep[i];       hash *= FNV_PRIME;
        hash ^= (uint32_t)world->seep_spoil[i]; hash *= FNV_PRIME;
    }
    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        const pawn_t *pw = &sim->pawn[i];
        int           k;

        for (k = 0; k < NEED_COUNT; ++k) {
            hash ^= (uint32_t)pw->need[k]; hash *= FNV_PRIME;
        }
        hash ^= (uint32_t)pw->need_empty;  hash *= FNV_PRIME;
        hash ^= (uint32_t)pw->need_act;    hash *= FNV_PRIME;
        hash ^= (uint32_t)pw->need_told;   hash *= FNV_PRIME;
        hash ^= (uint32_t)pw->need_timer;  hash *= FNV_PRIME;
        hash ^= (uint32_t)pw->need_tile;   hash *= FNV_PRIME;
        hash ^= (uint32_t)pw->need_cooked; hash *= FNV_PRIME;
    }
    /* WHAT THE COLONY HAS WATCHED. Inside the determinism surface
     * because the stage gates what the interface shows and -- through the
     * chronicle -- what the record holds, and because a divergence in WHO WAS
     * WATCHING is a divergence in where pawns stood, which belongs inside the
     * hash. */
    hash ^= (uint32_t)sim->tide_stage;      hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->hw_mark;         hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->tides_watched;   hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->springs_watched; hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->days_watched;    hash *= FNV_PRIME;
    hash ^= sim->watch_day;                 hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->day_highs;       hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->day_missed;      hash *= FNV_PRIME;
    /* Only once set, so a run before the line hashes as it always did. */
    if (sim->tide_later_told != 0u) {
        hash ^= (uint32_t)sim->tide_later_told; hash *= FNV_PRIME;
    }
    hash ^= (uint32_t)sim->watch_seen;      hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->watch_high;      hash *= FNV_PRIME;
    /* The pole: a build site and a losable structure, so every field of
     * it is play the two architectures must agree about. */
    hash ^= (uint32_t)sim->pole.tile;       hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->pole.state;      hash *= FNV_PRIME;
    hash ^= (uint32_t)sim->pole.band;       hash *= FNV_PRIME;
    for (i = 0; i < ITEM_KINDS; ++i) {
        hash ^= (uint32_t)sim->pole.have[i]; hash *= FNV_PRIME;
    }
    return hash;
}

/* ======================================================================
 * FIRST TIDE: chopping, the camp's supply and build, and strangers.
 * ====================================================================== */

static void free_job(sim_t *sim, int p, int j)
{
    sim->job[j].state = (uint8_t)JOB_FREE;
    sim->job[j].owner = -1;
    sim->job[j].was_blocked = 0u;
    if ((p >= 0) && (sim->pawn[p].job == (int16_t)j)) {
        sim->pawn[p].job      = -1;
        sim->pawn[p].work     = 0u;
        sim->pawn[p].path.len = 0;
    }
}

/* A TREE FELLED: it becomes a stump and its wood drops where the feller
 * stands, a loose pile the haulers take like any other. THE LEADER HAS NO
 * HAULER FOLLOWING HIM, so his own wood goes into his hands instead. */
static void finish_chop(sim_t *sim, world_t *world, int p, int j)
{
    int32_t tile  = sim->job[j].tile;
    int32_t stand = sim->pawn[p].tile;

    world->prop[tile] = (uint8_t)PROP_STUMP;
    if (world->desig[tile] == DESIG_CHOP) { world->desig[tile] = DESIG_NONE; }
    sim->wood_cut += SIM_CHOP_YIELD;
    if (p == sim->leader) {
        yield_to_hands(sim, world, p, ITEM_WOOD, SIM_CHOP_YIELD);
    } else {
        drop_items(sim, world, (int)stand, ITEM_WOOD, SIM_CHOP_YIELD);
    }
    free_job(sim, p, j);
    reopen_blocked(sim);
    sim->pawn[p].jobs_done++;
    if (sim->first_wood == 0u) {
        sim->first_wood = 1u;
        sim_tell(sim, (uint8_t)SEV_FIRST_WOOD, p, stand, (int16_t)SIM_CHOP_YIELD);
        emit(sim, (uint8_t)EV_FIRST_WOOD, p, stand, (int16_t)SIM_CHOP_YIELD);
    }
}

/* THE LAST DIG BEFORE THE TIDE: when the water will be over the digger's
 * stand before another bed could be dug, or it has heard the way home is
 * closing, it lifts the clay at its feet and carries it home rather than
 * leaving it for the sea. */
static void carry_home(sim_t *sim, world_t *world, int p, int kind)
{
    pawn_t  *pw    = &sim->pawn[p];
    int      t     = (int)pw->tile;
    uint8_t *layer = world_item_layer(world, kind);
    uint32_t take;

    if ((layer == NULL) || (layer[t] == 0u))                          { return; }
    if (world->desig[t] == DESIG_STOCK)                               { return; }
    if (sim_pawn_takes(pw, JOB_KIND_HAUL) == 0)                       { return; }
    if ((pw->carry > 0u) && ((int)pw->carry_kind != kind))            { return; }
    if ((pw->home_told == 0u) &&
        (tide_ticks_to_cover(world, world_band(world, t)) >
         sim_last_dig_ticks(world))) { return; }
    if ((nearest_stock(world, t, 1) < 0) &&
        ((camp_outstanding(sim, kind, p) == 0u) ||
         (nearest_camp_tile(sim, world, t) < 0)))                     { return; }
    take = SIM_HAUL_CAP - (uint32_t)pw->carry;
    if (take > (uint32_t)layer[t]) { take = (uint32_t)layer[t]; }
    if (take == 0u) { return; }
    layer[t]       = (uint8_t)((uint32_t)layer[t] - take);
    pw->carry      = (uint8_t)((uint32_t)pw->carry + take);
    pw->carry_kind = (uint8_t)kind;
    pw->haul_state = (uint8_t)HAUL_TO_STOCK;
    pw->path.len   = 0;
    pw->step       = 0;
    sim->carried_home++;
}

/* WHAT THE WORK YIELDS GOES INTO THE WORKER'S HANDS: whoever has room carries
 * it away, as a person would, rather than leaving it on ground the next tide
 * takes. A colonist then walks it to the stockpile or the camp; THE LEADER
 * JUST HOLDS IT -- nothing moves him, so his load rides with him until
 * the player puts it down. Full hands put it on the nearest dry ground
 * instead; never in the water. */
static void yield_to_hands(sim_t *sim, world_t *world, int p, int kind, uint32_t n)
{
    pawn_t *pw = &sim->pawn[p];
    int     spot;

    if (((pw->carry == 0u) || ((int)pw->carry_kind == kind)) &&
        (((uint32_t)pw->carry + n) <= SIM_HAUL_CAP)) {
        pw->carry      = (uint8_t)((uint32_t)pw->carry + n);
        pw->carry_kind = (uint8_t)kind;
        if (p != sim->leader) {
            pw->haul_state = (uint8_t)HAUL_TO_STOCK;
            pw->full_told  = 0u;
        }
        sim->haul_pickups++;   /* lifted, as a hauler lifts a pile */
        return;
    }
    spot = put_down_spot(sim, world, (int)pw->tile, 0u, 0);
    drop_items(sim, world, (spot >= 0) ? spot : (int)pw->tile, kind, n);
}

/* A CLAY BED DUG: it becomes a pit, its clay goes home in the digger's hands,
 * and the pit silts back into a bed under the tide (shore_high). */
static void finish_dig(sim_t *sim, world_t *world, int p, int j)
{
    int32_t tile  = sim->job[j].tile;
    int32_t stand = sim->pawn[p].tile;

    world->kind[tile]   = (uint8_t)K_FLOOR;
    world->prop[tile]   = (uint8_t)PROP_PIT;
    world->regrow[tile] = 0u;
    if ((world->desig[tile] == DESIG_DIG) || (world->desig[tile] == DESIG_MINE)) {
        world->desig[tile] = DESIG_NONE;
    }
    if (seam_exhausted(world, tile) != 0) {
        emit(sim, (uint8_t)EV_SEAM_EXHAUSTED, p, tile, 0);
    }
    if (any_mining_designated(world) == 0) {
        emit(sim, (uint8_t)EV_DESIGNATION_DONE, p, tile, 0);
    }
    if (sim->job[j].was_blocked != 0u) {
        emit(sim, (uint8_t)EV_PERSEVERED, p, tile, 0);
    }
    /* `mined` and the dig log count what comes out of the ground, clay or
     * stone. */
    sim->mined += SIM_DIG_CLAY;
    if (sim->mine_n < (uint32_t)SIM_MINE_LOG) {
        sim->mine_stand[sim->mine_n] = (uint16_t)stand;
        sim->mine_tile[sim->mine_n]  = (uint16_t)tile;
        sim->mine_pawn[sim->mine_n]  = (uint8_t)p;
        sim->mine_yield[sim->mine_n] = (uint8_t)SIM_DIG_CLAY;
        sim->mine_tick[sim->mine_n]  = sim->tick;
        sim->mine_n++;
    } else {
        sim->mine_dropped++;
    }
    yield_to_hands(sim, world, p, ITEM_CLAY, SIM_DIG_CLAY);
    free_job(sim, p, j);
    reopen_blocked(sim);
    sim->pawn[p].jobs_done++;
    if (sim->first_clay == 0u) {
        sim->first_clay = 1u;
        sim_tell(sim, (uint8_t)SEV_FIRST_CLAY, p, stand, (int16_t)SIM_DIG_CLAY);
        emit(sim, (uint8_t)EV_FIRST_CLAY, p, stand, (int16_t)SIM_DIG_CLAY);
    }
}

/* REEDS CUT: stubble is left to grow back, the reed goes home in the
 * cutter's hands. */
static void finish_cut(sim_t *sim, world_t *world, int p, int j)
{
    int32_t tile  = sim->job[j].tile;
    int32_t stand = sim->pawn[p].tile;

    world->prop[tile]   = (uint8_t)PROP_REEDS_CUT;
    world->regrow[tile] = 0u;
    if (world->desig[tile] == DESIG_CUT) { world->desig[tile] = DESIG_NONE; }
    yield_to_hands(sim, world, p, ITEM_REED, SIM_CUT_YIELD);
    free_job(sim, p, j);
    reopen_blocked(sim);
    sim->pawn[p].jobs_done++;
    if (sim->first_reed == 0u) {
        sim->first_reed = 1u;
        sim_tell(sim, (uint8_t)SEV_FIRST_REED, p, stand, (int16_t)SIM_CUT_YIELD);
        emit(sim, (uint8_t)EV_FIRST_REED, p, stand, (int16_t)SIM_CUT_YIELD);
    }
}

/* FOOD TAKEN: a raked bed or gathered patch grows back by the day, and the
 * food goes home in the worker's hands like reed. */
static void finish_food(sim_t *sim, world_t *world, int p, int j)
{
    int32_t tile = sim->job[j].tile;
    int     rake = (sim->job[j].kind == (uint8_t)JOB_KIND_RAKE);

    world->prop[tile]   = (uint8_t)(rake ? PROP_COCKLES_RAKED : PROP_SAMPHIRE_CUT);
    world->regrow[tile] = 0u;
    /* The mark stays: a food bed is a standing round, worked again when it
     * grows back (food_round). */
    yield_to_hands(sim, world, p, rake ? ITEM_COCKLES : ITEM_SAMPHIRE,
                   rake ? SIM_RAKE_YIELD : SIM_GATHER_YIELD);
    free_job(sim, p, j);
    reopen_blocked(sim);
    sim->pawn[p].jobs_done++;
}

/* The thing a work job was for is no longer there. */
static int job_target_gone(const world_t *world, uint8_t kind, int32_t tile)
{
    if (kind == (uint8_t)JOB_KIND_CHOP)   { return world->prop[tile] != (uint8_t)PROP_TREE; }
    if (kind == (uint8_t)JOB_KIND_CUT)    { return world->prop[tile] != (uint8_t)PROP_REEDS; }
    if (kind == (uint8_t)JOB_KIND_RAKE)   { return world->prop[tile] != (uint8_t)PROP_COCKLES; }
    if (kind == (uint8_t)JOB_KIND_GATHER) { return world->prop[tile] != (uint8_t)PROP_SAMPHIRE; }
    if (kind == (uint8_t)JOB_KIND_DIG)    { return world->kind[tile] != (uint8_t)K_VEIN; }
    if (kind == (uint8_t)JOB_KIND_QUARRY) { return world->kind[tile] != (uint8_t)K_WALL; }
    return 0;
}

/* Camp material in haulers' hands on its way to the blueprint, not counting
 * pawn `except`. */
static uint32_t camp_in_transit(const sim_t *sim, int kind, int except)
{
    uint32_t sum = 0u;
    int      q;

    for (q = 0; q < SIM_MAX_PAWNS; ++q) {
        const pawn_t *o = &sim->pawn[q];

        if ((q == except) || (o->alive == 0u))            { continue; }
        if (o->haul_state != (uint8_t)HAUL_TO_SITE)       { continue; }
        if ((int)o->carry_kind != kind)                   { continue; }
        sum += (uint32_t)o->carry;
    }
    return sum;
}

/* How much more of `kind` the camp can take now: the blueprint's recipe, or
 * wood for the finished camp's hearth. */
static uint32_t camp_room(const sim_t *sim, int kind)
{
    /* The finished camp's windbreak takes no wood: that goes to the hearth. */
    if ((sim->camp.state == (uint8_t)CAMP_BLUEPRINT) ||
        (sim_camp_building(sim) && (kind != ITEM_WOOD))) {
        uint32_t need = (uint32_t)sim_camp_need(sim, kind);

        return (need > (uint32_t)sim->camp.have[kind]) ? (need - (uint32_t)sim->camp.have[kind]) : 0u;
    }
    if ((sim->camp.state == (uint8_t)CAMP_DONE) && (kind == ITEM_WOOD) &&
        !((sim->storm_on != 0u) && (sim->camp.hearth == 0u) &&    /* nothing takes in that wind, */
          ((sim->blowing != 0u) || (sim->camp.wet != 0u)))) {     /* nor on a floor under water */
        uint32_t held = ((uint32_t)sim->camp.hearth + SIM_HEARTH_WOOD_TICKS - 1u)
                        / SIM_HEARTH_WOOD_TICKS;

        return (held < SIM_HEARTH_MAX_WOOD) ? (SIM_HEARTH_MAX_WOOD - held) : 0u;
    }
    return 0u;
}

/* THE SAME TWO QUESTIONS FOR THE POLE. It is one tile and one small
 * bill, so there is nothing to generalise into a table: two functions beside
 * the camp's two, and `want_for_build` below is the only place that has to
 * know there are two build sites at all. */
static uint32_t pole_room(const sim_t *sim, int kind)
{
    uint32_t need;

    if (sim->pole.state != (uint8_t)POLE_BLUEPRINT) { return 0u; }
    need = (uint32_t)sim_pole_need(kind);
    return (need > (uint32_t)sim->pole.have[kind])
               ? (need - (uint32_t)sim->pole.have[kind]) : 0u;
}

static uint32_t camp_in_transit(const sim_t *sim, int kind, int except);

/* WHAT THE CAMP WANTS BROUGHT, BEFORE ANYTHING ON ITS WAY IS COUNTED: what the
 * blueprint lacks, or, once built, wood for a hearth burning below
 * SIM_HEARTH_LOW_WOOD. Split out of `camp_outstanding` because the POLE has to
 * ask it too -- see `pole_outstanding`. */
static uint32_t camp_wants(const sim_t *sim, int kind)
{
    uint32_t room = camp_room(sim, kind);

    if (room == 0u) { return 0u; }
    /* In a storm the wind eats it, and it is kept as high as it will go. */
    if ((sim->camp.state == (uint8_t)CAMP_DONE) && (kind == ITEM_WOOD) &&
        (sim->blowing == 0u) && (sim->camp.hearth >= (uint16_t)(SIM_HEARTH_LOW_WOOD * SIM_HEARTH_WOOD_TICKS))) {
        return 0u;
    }
    return room;
}

static uint32_t camp_outstanding(const sim_t *sim, int kind, int except)
{
    uint32_t want = camp_wants(sim, kind);
    uint32_t moving;

    if (want == 0u) { return 0u; }
    moving = camp_in_transit(sim, kind, except);
    return (want > moving) ? (want - moving) : 0u;
}

/* AND FOR THE POLE -- WITH THE ONE IN-TRANSIT TOTAL SPENT ON THE CAMP
 * FIRST, WHICH IS HOW IT WILL ACTUALLY BE DELIVERED.
 *
 * `camp_in_transit` counts loads by `haul_state`, and a carrier does not say
 * where it is bound; `build_target` decides that at the door, camp first. So
 * subtracting the SAME total from both sites -- which this did -- counted every
 * load twice and under-reported the colony's real need: camp wanting 3, pole
 * wanting 6 and 2 on the way came out as 1 + 4 = 5 against a true 7. Worse, it
 * let wood walking to the HEARTH silence the pole's own "WE NEED MORE" shout
 * while the pole was genuinely starved. Here the load fills the camp's
 * want first and only the surplus is owed to the pole, so the two agree with
 * where the material is going to end up. */
static uint32_t pole_outstanding(const sim_t *sim, int kind, int except)
{
    uint32_t room = pole_room(sim, kind);
    uint32_t want;
    uint32_t moving;
    uint32_t spare;

    if (room == 0u) { return 0u; }
    want   = camp_wants(sim, kind);
    moving = camp_in_transit(sim, kind, except);
    spare  = (moving > want) ? (moving - want) : 0u;
    return (room > spare) ? (room - spare) : 0u;
}

/* WHAT THE COLONY'S BUILDING WANTS OF `kind`, CAMP FIRST.
 *
 * One number for the fetch to aim at, and the DESTINATION is decided at
 * delivery (`site_step`) by asking the camp first and the pole second. So a
 * load fetched while the camp still wanted it goes to the camp even if the
 * pole would take it, and nothing can be fetched for a pole that the camp
 * needs. The camp is what the colony is for; the pole is what it makes once it
 * has one. */
static uint32_t want_for_build(const sim_t *sim, int kind, int except)
{
    uint32_t want   = camp_wants(sim, kind) + pole_room(sim, kind);
    uint32_t moving = camp_in_transit(sim, kind, except);

    return (want > moving) ? (want - moving) : 0u;
}

/* WHICH OF THE TWO A LOAD OF `kind` GOES TO, AND HOW MUCH IT TAKES.
 * `BUILD_CAMP` / `BUILD_POLE` / -1 for neither, with the amount in `*room`.
 *
 * THE ORDER IS WANTS FIRST, ROOM SECOND, AND THAT DISTINCTION IS A BUG THIS
 * FUNCTION EXISTS TO HOLD. `camp_room` is what the camp can TAKE and
 * `camp_outstanding` is what it WANTS BROUGHT, and a finished camp's hearth
 * can nearly always take another wood -- it burns it. Asking "room" first
 * therefore sent every log fetched FOR THE POLE onto the fire instead, and the
 * pole would have starved for as long as the hearth was below its cap. So:
 * what the camp actually wants, then what the pole wants, and only then the
 * camp's spare room, which is the old top-up behaviour for a carrier passing
 * the hearth with a load nobody else needs.
 *
 * With no pole every branch below collapses to `camp_room`. */
enum { BUILD_CAMP = 0, BUILD_POLE };

static int build_target(const sim_t *sim, int kind, int except, uint32_t *room)
{
    uint32_t n;

    n = camp_outstanding(sim, kind, except);
    if (n > 0u) { *room = camp_room(sim, kind);  return BUILD_CAMP; }
    n = pole_room(sim, kind);
    if (n > 0u) { *room = n;                     return BUILD_POLE; }
    n = camp_room(sim, kind);
    if (n > 0u) { *room = n;                     return BUILD_CAMP; }
    *room = 0u;
    return -1;
}

/* The nearest reachable stockpile tile holding `kind`, or -1. */
static int nearest_stock_with(const sim_t *sim, const world_t *world, int p,
                              int from, int kind)
{
    int best = -1;
    int best_d = COST_MAX;
    int idx;

    for (idx = 0; idx < WORLD_CELLS; ++idx) {
        int d;

        if (world->desig[idx] != DESIG_STOCK)          { continue; }
        if (world_items(world, idx, kind) == 0u)       { continue; }
        if (!conn_reachable(from, idx))                { continue; }
        if (night_carry_refused(sim, world, p, (uint8_t)JOB_KIND_SUPPLY, idx) != 0) {
            continue;
        }
        d = manhattan_cost((int32_t)from, (int32_t)idx);
        if (d < best_d) { best_d = d; best = idx; }
    }
    return best;
}

/* A HAULER WITH EMPTY HANDS FETCHES FOR THE CAMP before it tidies loose piles:
 * the camp is what the colony is for. One pending fetch per load's worth of
 * need, so seven haulers do not all set off for the same six stone. */
static int try_supply(sim_t *sim, const world_t *world, int p)
{
    static const int KINDS[4] = { ITEM_WOOD, ITEM_CLAY, ITEM_REED, ITEM_STONE };
    pawn_t *pw = &sim->pawn[p];
    int     k;

    if (sim_pawn_takes(pw, JOB_KIND_SUPPLY) == 0)     { return 0; }
    if (pw->carry > 0u)                               { return 0; }
    if ((sim->camp.state == (uint8_t)CAMP_NONE) &&
        (sim->pole.state != (uint8_t)POLE_BLUEPRINT)) { return 0; }
    /* A site this pawn cannot walk to is not fetched for: the load would only
     * go back to the stockpile, and the next idle tick would fetch it again.
     * The pole stands on ground the tide covers, so this is false for half of
     * every cycle and the fetch simply waits for the ebb. */
    if (nearest_build_tile(sim, world, (int)pw->tile, -1, p) < 0) { return 0; }
    for (k = 0; k < 4; ++k) {
        int      kind    = KINDS[k];
        uint32_t want    = want_for_build(sim, kind, -1);
        uint32_t pending = 0u;
        int      src;
        int      j;

        /* Fetches under way: held by a living pawn that still holds it. */
        for (j = 0; j < SIM_MAX_JOBS; ++j) {
            int o = (int)sim->job[j].owner;

            if (sim->job[j].state != (uint8_t)JOB_TAKEN)      { continue; }
            if (sim->job[j].kind != (uint8_t)JOB_KIND_SUPPLY) { continue; }
            if ((int)sim->job[j].item != kind)                { continue; }
            if ((o < 0) || (o >= SIM_MAX_PAWNS))              { continue; }
            if ((sim->pawn[o].alive == 0u) || (sim->pawn[o].job != (int16_t)j)) {
                continue;
            }
            pending += SIM_HAUL_CAP;
        }
        if (want <= pending) { continue; }
        src = nearest_stock_with(sim, world, p, (int)pw->tile, kind);
        /* The camp takes what it needs where it lies, too: labour outranks
         * tidying loose piles, and the camp (and its fire) can't wait. */
        if (src < 0) {
            int pile = nearest_loose_pile(sim, world, p, (int)pw->tile, kind);

            if ((pile >= 0) && (sim_pawn_takes(pw, JOB_KIND_HAUL) != 0)) {
                for (j = 0; j < SIM_MAX_JOBS; ++j) {
                    if (sim->job[j].state != (uint8_t)JOB_FREE) { continue; }
                    sim->job[j].tile        = (int32_t)pile;
                    sim->job[j].state       = (uint8_t)JOB_TAKEN;
                    sim->job[j].kind        = (uint8_t)JOB_KIND_HAUL;
                    sim->job[j].item        = (uint8_t)ITEM_NONE;
                    sim->job[j].was_blocked = 0u;
                    sim->job[j].owner       = (int16_t)p;
                    pw->job      = (int16_t)j;
                    pw->path.len = 0;
                    pw->step     = 0;
                    return 1;
                }
            }
            continue;
        }
        if (src < 0)         { continue; }
        for (j = 0; j < SIM_MAX_JOBS; ++j) {
            if (sim->job[j].state != (uint8_t)JOB_FREE) { continue; }
            sim->job[j].tile        = (int32_t)src;
            sim->job[j].state       = (uint8_t)JOB_TAKEN;
            sim->job[j].kind        = (uint8_t)JOB_KIND_SUPPLY;
            sim->job[j].item        = (uint8_t)kind;
            sim->job[j].was_blocked = 0u;
            sim->job[j].owner       = (int16_t)p;
            pw->job      = (int16_t)j;
            pw->path.len = 0;
            pw->step     = 0;
            return 1;
        }
        return 0;
    }
    return 0;
}

/* ONE TICK OF A FETCH: walk to the stockpile, take what the camp still needs
 * (up to a load), and turn for the blueprint. */
static void supply_job_step(sim_t *sim, world_t *world, int p, int j,
                            int *paths_this_tick)
{
    pawn_t *pw     = &sim->pawn[p];
    int     target = (int)sim->job[j].tile;
    int     kind   = (int)sim->job[j].item;
    uint32_t want  = want_for_build(sim, kind, p);

    /* Never fetch into full hands: the take below would overwrite them. */
    if ((pw->carry > 0u) || (want == 0u) || (world->desig[target] != DESIG_STOCK) ||
        (world_items(world, target, kind) == 0u)) {
        free_job(sim, p, j);
        return;
    }
    if ((int)pw->tile == target) {
        uint8_t *layer = world_item_layer(world, kind);
        uint32_t take  = (uint32_t)layer[target];

        if (take > SIM_HAUL_CAP) { take = SIM_HAUL_CAP; }
        if (take > want)         { take = want; }
        layer[target]  = (uint8_t)((uint32_t)layer[target] - take);
        pw->carry      = (uint8_t)take;
        pw->carry_kind = (uint8_t)kind;
        free_job(sim, p, j);
        pw->haul_state = (uint8_t)HAUL_TO_SITE;
        pw->idle_wait  = 0u;     /* site_step's backoff; clear of idle leftovers */
        return;
    }
    if (pw->path.len == 0) {
        if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return; }
        if (!conn_reachable((int)pw->tile, target)) { free_job(sim, p, j); return; }
        (*paths_this_tick)++;
        if (path_find(world, (int)pw->tile, target, &pw->path)) {
            pw->step = 0;
        } else {
            free_job(sim, p, j);
        }
        return;
    }
    (void)advance_along_path(world, pw);
}

/* The nearest camp tile a pawn can walk to, or -1. */
static int nearest_camp_tile(const sim_t *sim, const world_t *world, int from)
{
    int best = -1;
    int best_d = COST_MAX;
    int dr;

    for (dr = -1; dr <= 1; ++dr) {
        int dc;

        for (dc = -1; dc <= 1; ++dc) {
            int t = (int)sim->camp.centre + (dr * WORLD_W) + dc;
            int d;

            if ((t < 0) || (t >= WORLD_CELLS))  { continue; }
            if (!world_is_walkable(world, t))   { continue; }
            if (!conn_reachable(from, t))       { continue; }
            d = manhattan_cost((int32_t)from, (int32_t)t);
            if (d < best_d) { best_d = d; best = t; }
        }
    }
    return best;
}

/* WHICH BUILD SITE A LOAD OF `kind` IS FOR, AND THE TILE TO WALK TO.
 * The camp is asked first and the pole second, which is what makes "the camp
 * comes first" true of the colony's HANDS and not only of the siting rule.
 * `kind` of -1 asks only whether either site can be reached at all. */
/* `[THE `except` IS NOT OPTIONAL, AND LEAVING IT OUT DEADLOCKED A CARRIER.]`
 * `site_step` decides WHAT to deliver WHERE with `build_target(kind, p)` and
 * this decides WHERE TO WALK; if the two ask with a different `except` they
 * can answer differently, because a carrier in `HAUL_TO_SITE` is counted in
 * `camp_in_transit` by everyone but itself. Camp wanting 6 wood and a hauler
 * holding 10: `build_target(kind, p)` says CAMP, `build_target(kind, -1)` says
 * the camp's want is already covered and sends it to the POLE. The pawn walked
 * out onto the flats, arrived, refused to unload (`to_pole` was 0), re-pathed
 * to the tile it was standing on, and `site_step` returned 1 for ever -- so it
 * never fell through to the stockpile either. The colony's whole wood haul
 * parked on intertidal ground with the tide coming in. */
static int nearest_build_tile(const sim_t *sim, const world_t *world,
                              int from, int kind, int except)
{
    uint32_t room  = 0u;
    int      which = BUILD_CAMP;

    if (kind >= 0) { which = build_target(sim, kind, except, &room); }
    if (which < 0) { return -1; }
    /* `kind < 0` asks only whether EITHER can be reached at all. */
    if ((kind < 0) || (which == BUILD_CAMP)) {
        int at = nearest_camp_tile(sim, world, from);

        if ((at >= 0) || (kind >= 0)) { return at; }
    }
    if (sim->pole.state == (uint8_t)POLE_BLUEPRINT) {
        int t = (int)sim->pole.tile;

        if ((t >= 0) && world_is_walkable(world, t) && conn_reachable(from, t)) {
            return t;
        }
    }
    return -1;
}

/* CARRYING TO THE BLUEPRINT. Returns 0 when neither the camp nor the pole
 * wants what the pawn holds -- the caller sends it to the stockpile instead.
 * Delivery happens on stepping onto any camp tile, or onto the pole's own
 * tile; anything neither can use goes back. */
static int site_step(sim_t *sim, world_t *world, int p, int *paths_this_tick)
{
    pawn_t  *pw   = &sim->pawn[p];
    int      kind = (int)pw->carry_kind;
    uint32_t need;
    uint32_t have;
    int      to_pole = 0;

    if (pw->carry == 0u) { pw->haul_state = (uint8_t)HAUL_NONE; return 1; }
    to_pole = (build_target(sim, kind, p, &need) == BUILD_POLE) ? 1 : 0;
    if (need == 0u) { return 0; }
    if ((to_pole != 0) && ((int)pw->tile == (int)sim->pole.tile)) {
        uint32_t put = need;

        if (put > (uint32_t)pw->carry) { put = (uint32_t)pw->carry; }
        have = (uint32_t)sim->pole.have[kind];
        sim->pole.have[kind] = (uint8_t)(have + put);
        pw->carry = (uint8_t)((uint32_t)pw->carry - put);
        pw->path.len = 0;
        pw->haul_state = (uint8_t)((pw->carry == 0u) ? HAUL_NONE : HAUL_TO_STOCK);
        return 1;
    }
    if ((to_pole == 0) && sim_is_camp_tile(sim, pw->tile)) {
        uint32_t put = need;

        if (put > (uint32_t)pw->carry) { put = (uint32_t)pw->carry; }
        if ((sim->camp.state == (uint8_t)CAMP_DONE) && (kind == ITEM_WOOD)) {
            /* Wood for the hearth: it burns from here. */
            sim->camp.hearth = (uint16_t)((uint32_t)sim->camp.hearth + (put * SIM_HEARTH_WOOD_TICKS));
            sim->wood_to_hearth += put;
        } else {
            have = (uint32_t)sim->camp.have[kind];
            sim->camp.have[kind] = (uint8_t)(have + put);
            if (kind == ITEM_WOOD) { sim->wood_to_camp += put; }
        }
        pw->carry = (uint8_t)((uint32_t)pw->carry - put);
        pw->path.len = 0;
        pw->haul_state = (uint8_t)((pw->carry == 0u) ? HAUL_NONE : HAUL_TO_STOCK);
        return 1;
    }
    if (pw->path.len == 0) {
        int dest;

        /* Backing off after a failed search (idle_wait is free while a pawn
         * carries), so one stuck carrier cannot spend the tick's path budget
         * on the same failure every tick. */
        if (pw->idle_wait > 0u) { pw->idle_wait--; return 1; }
        if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return 1; }
        dest = nearest_build_tile(sim, world, (int)pw->tile, kind, p);
        if (dest < 0) { return 0; }
        (*paths_this_tick)++;
        if (path_find(world, (int)pw->tile, dest, &pw->path)) {
            pw->step = 0;
        } else {
            pw->idle_wait = (uint16_t)SIM_SITE_RETRY_TICKS;
        }
        return 1;
    }
    (void)advance_along_path(world, pw);
    return 1;
}

/* Once the blueprint holds every material, it offers build work: one job on
 * each of a few of its tiles, so several colonists can build at once. */
static void ensure_build_jobs(sim_t *sim)
{
    static const int OFF[5] = { -WORLD_W, -1, 1, WORLD_W, 0 };
    int i;

    if (!sim_camp_building(sim)) { return; }
    if (!sim_camp_supplied(sim)) { return; }
    for (i = 0; (i < SIM_CAMP_BUILDERS) && (i < 5); ++i) {
        int32_t t = sim->camp.centre + (int32_t)OFF[i];
        int     j;
        int     have = 0;

        for (j = 0; j < SIM_MAX_JOBS; ++j) {
            if (sim->job[j].state == (uint8_t)JOB_FREE)      { continue; }
            if (sim->job[j].kind != (uint8_t)JOB_KIND_BUILD) { continue; }
            if (sim->job[j].tile != t)                       { continue; }
            /* A blocked build job is not "there": give it another go. */
            if (sim->job[j].state == (uint8_t)JOB_BLOCKED) {
                sim->job[j].state = (uint8_t)JOB_OPEN;
                sim->reopened++;
            }
            have = 1;
            break;
        }
        if (have == 0) { sim_add_job_kind(sim, t, (uint8_t)JOB_KIND_BUILD); }
    }
}

/* A SUPPLIED POLE OFFERS ONE JOB, on its own tile. One staff, one pair
 * of hands: unlike the camp, there is nothing for three people to do at once. */
static void ensure_raise_jobs(sim_t *sim)
{
    int j;

    if (sim->pole.state != (uint8_t)POLE_BLUEPRINT) { return; }
    if (!sim_pole_supplied(sim))                    { return; }
    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        if (sim->job[j].state == (uint8_t)JOB_FREE)      { continue; }
        if (sim->job[j].kind != (uint8_t)JOB_KIND_RAISE) { continue; }
        if (sim->job[j].tile != sim->pole.tile)          { continue; }
        if (sim->job[j].state == (uint8_t)JOB_BLOCKED) {
            sim->job[j].state = (uint8_t)JOB_OPEN;
            sim->reopened++;
        }
        return;
    }
    sim_add_job_kind(sim, sim->pole.tile, (uint8_t)JOB_KIND_RAISE);
}

/* THE POLE STANDS. From here the colony can read how high the water is
 * NOW -- and only that: predicting the turn is the last learning stage and is
 * watched rather than built. */
static void finish_raise(sim_t *sim, world_t *world, int p, int j)
{
    (void)world;
    sim->pole.state = (uint8_t)POLE_UP;
    free_job(sim, p, j);
    sim_tell(sim, (uint8_t)SEV_POLE_UP, p, sim->pole.tile, 0);
    emit(sim, (uint8_t)EV_POLE_UP, p, sim->pole.tile, (int16_t)sim->pole.band);
}

static void end_build_jobs(sim_t *sim)
{
    int j;

    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        if (sim->job[j].state == (uint8_t)JOB_FREE)      { continue; }
        if (sim->job[j].kind != (uint8_t)JOB_KIND_BUILD) { continue; }
        free_job(sim, (int)sim->job[j].owner, j);
    }
}

/* THE WINDBREAK STANDS. */
static void complete_screen(sim_t *sim, int p)
{
    sim->camp.screen = (uint8_t)SCREEN_UP;
    sim->ready[FIRESIDE_REED] = 0u;
    sim->ready[FIRESIDE_CLAY] = 0u;
    end_build_jobs(sim);
    sim_tell(sim, (uint8_t)SEV_SCREEN_UP, p, sim->camp.centre, 0);
    emit(sim, (uint8_t)EV_SCREEN_UP, p, sim->camp.centre, 0);
}

/* THE CAMP STANDS. It becomes the refuge: the 3x3 and a one-tile ring
 * are marked, so the 3x3 is the refuge's inside and the bell sends the colony
 * there. Every build job ends. */
static void complete_camp(sim_t *sim, world_t *world, int p)
{
    int dr;

    sim->camp.state  = (uint8_t)CAMP_DONE;
    sim->camp.hearth = (uint16_t)(SIM_HEARTH_START_WOOD * SIM_HEARTH_WOOD_TICKS);
    sim->ready[FIRESIDE_REED] = 0u;   /* nothing left to thatch or daub */
    sim->ready[FIRESIDE_CLAY] = 0u;
    end_build_jobs(sim);
    for (dr = -2; dr <= 2; ++dr) {
        int dc;

        for (dc = -2; dc <= 2; ++dc) {
            int t = (int)sim->camp.centre + (dr * WORLD_W) + dc;
            int inner = (dr >= -1) && (dr <= 1) && (dc >= -1) && (dc <= 1);

            if ((t < 0) || (t >= WORLD_CELLS))            { continue; }
            if (world->kind[t] == (uint8_t)K_SEA)         { continue; }
            if (inner || (world->desig[t] == DESIG_NONE)) {
                world->desig[t] = DESIG_REFUGE;
            }
        }
    }
    reopen_blocked(sim);
    sim_tell(sim, (uint8_t)SEV_CAMP_DONE, p, sim->camp.centre, 0);
    emit(sim, (uint8_t)EV_CAMP_DONE, p, sim->camp.centre, 0);
}

/* One pawn-tick of building. Progress is the camp's, shared by every hand. */
static void build_tick(sim_t *sim, world_t *world, int p, int j)
{
    uint32_t step = 1u;
    uint32_t pct  = prac_pct(sim, p, JOB_KIND_BUILD);
    int      k;

    (void)j;
    /* A practised builder's tick carries 100/pct of a green one's: the spare
     * is spread evenly over the ticks, from the tick alone, so it keeps no
     * state. */
    if (((sim->tick * (100u - pct)) % pct) < (100u - pct)) { step++; }
    /* A BUNDLE OF REED OR A LUMP OF DAUB READIED AT LAST NIGHT'S FIRE
     * GOES ON WITH ITS PREPARATION ALREADY DONE: one a blow, carrying the
     * build ticks the evening spent on it. Never more than was delivered. */
    for (k = FIRESIDE_REED; k <= FIRESIDE_CLAY; ++k) {
        int item = (k == FIRESIDE_REED) ? ITEM_REED : ITEM_CLAY;

        if (sim->ready[k] > sim->camp.have[item]) { sim->ready[k] = sim->camp.have[item]; }
        if (sim->ready[k] > 0u) {
            sim->ready[k]--;
            step += SIM_PREP_BUILD_SAVE;
            break;
        }
    }
    if (sim->camp.progress < (uint16_t)SIM_CAMP_BUILD_WORK) {
        uint32_t left = (uint32_t)SIM_CAMP_BUILD_WORK - (uint32_t)sim->camp.progress;

        sim->camp.progress = (uint16_t)(sim->camp.progress + ((step < left) ? step : left));
    }
    if (sim->camp.progress >= (uint16_t)SIM_CAMP_BUILD_WORK) {
        if (sim->camp.state == (uint8_t)CAMP_DONE) { complete_screen(sim, p); }
        else                                       { complete_camp(sim, world, p); }
    }
}

/* Somewhere near where a stranger woke: dry, walkable and reachable. A pure
 * function of the tick and the pawn, so it needs no RNG stream and no save. */
static int32_t mill_spot(const sim_t *sim, const world_t *world, int p)
{
    /* Keyed by the pawn's INDEX, not its entity id: the id depends on how many
     * ids earlier runs handed out, so the same seed milled differently after
     * a return to the title. p + 1 is the id a fresh run gives pawn p, so a
     * first run mills exactly as it did when this read the id. */
    uint32_t h = (sim->tick * 2654435761u) ^ ((uint32_t)(p + 1) * 40503u);
    int      home = (int)sim->pawn[p].wake_tile;
    int      span = (2 * SIM_STRANGER_MILL_R) + 1;
    int      k;

    if ((home < 0) || (home >= WORLD_CELLS)) { home = (int)sim->pawn[p].tile; }
    for (k = 0; k < 8; ++k) {
        int dc;
        int dr;
        int c;
        int r;
        int t;

        h ^= h >> 13;
        h *= 2246822519u;
        h ^= h >> 16;
        dc = (int)(h % (uint32_t)span) - SIM_STRANGER_MILL_R;
        dr = (int)((h >> 8) % (uint32_t)span) - SIM_STRANGER_MILL_R;
        c  = (home % WORLD_W) + dc;
        r  = (home / WORLD_W) + dr;
        if ((c < 0) || (c >= WORLD_W) || (r < 0) || (r >= WORLD_H)) { continue; }
        t = world_idx(c, r);
        if (!world_is_walkable(world, t))                     { continue; }
        if (world_water_state(world, t) != WATER_DRY)         { continue; }
        if (!conn_reachable((int)sim->pawn[p].tile, t))       { continue; }
        return (int32_t)t;
    }
    return -1;
}

/* A STRANGER LIVES ON ITS OWN. Water is handled before this
 * (instinct). Its needs come first, through the colonists' own seam from what
 * it knows; between errands it stands about near where it woke, now and then
 * taking a few steps, and in the shade on a hot day. It gets on with its own
 * life while the leader is about -- one that froze whenever he was near was
 * only ever seen idle -- and turns to him only once he is close enough to
 * speak to (SIM_STRANGER_HEED_R), as a person would, unless it is dying.
 * Its fire is not idle wandering, though: lighting or feeding it, already
 * under way or about to be needed, is not something it drops to stand and face
 * him -- only once there is no fire business waiting does it freeze. */
static void stranger_step(sim_t *sim, world_t *world, int p,
                          int *paths_this_tick)
{
    pawn_t *pw = &sim->pawn[p];
    int32_t dst;

    if (sim_can_rally(sim, p) &&
        (chebyshev(pw->tile, sim->pawn[sim->leader].tile) <= SIM_STRANGER_HEED_R) &&
        (pw->need_act != (uint8_t)NEED_ACT_WARM) &&
        (pw->need[NEED_WARMTH] >= (uint16_t)SIM_NEED_SEEK)) {
        int k;
        int crit = 0;

        for (k = 0; k < NEED_COUNT; ++k) {
            if (pw->need[k] < (uint16_t)SIM_NEED_CRIT) { crit = 1; }
        }
        if (crit == 0) { pw->path.len = 0; return; }
    }

    if (need_step(sim, world, p, paths_this_tick) != 0) { return; }
    if (pw->path.len > 0) { (void)advance_along_path(world, pw); return; }
    if (pw->idle_wait > 0u) { pw->idle_wait--; return; }
    if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return; }
    pw->idle_wait = (uint16_t)SIM_STRANGER_MILL_TICKS;
    /* A castaway who knows of no fresh water goes looking for it as thirst
     * comes on, before it is a need: waiting for SEEK left a stranger a day's
     * walk from a seep with too little time to find it (test_strangers). */
    dst = -1;
    if ((pw->need[NEED_THIRST] < (uint16_t)SIM_STRANGER_WATER_LOOK) &&
        (s_seep(sim, world, p) < 0)) {
        dst = (int32_t)s_nearest(sim, world, p, S_UNSEEN, s_home(pw), SIM_STRANGER_SEARCH_R);
        if (dst >= 0) { pw->idle_wait = 0u; }
    }
    if (dst < 0) { dst = stranger_idle_spot(sim, world, p); }
    if (dst < 0) { dst = mill_spot(sim, world, p); }
    if ((dst < 0) || (dst == pw->tile)) { return; }
    (*paths_this_tick)++;
    if (path_find(world, (int)pw->tile, (int)dst, &pw->path)) { pw->step = 0; }
}

/* ---- the camp waiting on material --------------------------------------- */

/* Can a living joined colonist walk to this tile? */
static int colony_reaches(const sim_t *sim, int idx)
{
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        if ((sim->pawn[p].alive == 0u) || (sim->pawn[p].joined == 0u)) { continue; }
        if (conn_reachable((int)sim->pawn[p].tile, idx))                 { return 1; }
    }
    return 0;
}

/* `kind` the colony has in hand for the camp: in piles, stocked or loose,
 * that a colonist can walk to, and in hands not already bound for the
 * blueprint. A pile nobody can reach is not in hand. */
static uint32_t material_at_hand(const sim_t *sim, const world_t *world, int kind)
{
    uint32_t sum = 0u;
    int      i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        uint32_t n = world_items(world, i, kind);

        if ((n != 0u) && colony_reaches(sim, i)) { sum += n; }
    }
    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        const pawn_t *o = &sim->pawn[i];

        if ((o->alive == 0u) || (o->carry == 0u))         { continue; }
        if ((int)o->carry_kind != kind)                   { continue; }
        if ((o->haul_state == (uint8_t)HAUL_TO_SITE) ||
            (o->haul_state == (uint8_t)HAUL_TO_FIRE))     { continue; }
        sum += (uint32_t)o->carry;
    }
    return sum;
}

/* The kind a job really is: a MINE job on a clay bed (old saves) is DIG. */
static uint8_t job_effective_kind(const sim_t *sim, const world_t *world, int j)
{
    if ((sim->job[j].kind == (uint8_t)JOB_KIND_MINE) &&
        (world->kind[sim->job[j].tile] == (uint8_t)K_VEIN)) {
        return (uint8_t)JOB_KIND_DIG;
    }
    return sim->job[j].kind;
}

/* Marked work of this kind that someone can get on with quiets the call for
 * its material: taken, or open and reachable by a joined colonist. Blocked
 * or unreachable marks are not work the colony can do. */
static int work_marked(const sim_t *sim, const world_t *world, uint8_t job_kind)
{
    int j;

    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        int p;

        if ((sim->job[j].state != (uint8_t)JOB_OPEN) &&
            (sim->job[j].state != (uint8_t)JOB_TAKEN)) { continue; }
        if (job_effective_kind(sim, world, j) != job_kind) { continue; }
        if (sim->job[j].state == (uint8_t)JOB_TAKEN)       { return 1; }
        for (p = 0; p < sim->pawn_n; ++p) {
            int stand;

            if ((sim->pawn[p].alive == 0u) || (sim->pawn[p].joined == 0u)) { continue; }
            stand = work_stand(sim, world, sim->job[j].tile, p);
            if ((stand >= 0) && conn_reachable((int)sim->pawn[p].tile, stand)) { return 1; }
        }
    }
    return 0;
}

/* The joined colonist nearest the leader, who is the likeliest to be heard;
 * the leader himself when nobody else has joined. */
static int need_speaker(const sim_t *sim)
{
    int best = -1;
    int best_d = COST_MAX;
    int p;

    if ((sim->leader < 0) || (sim->pawn[sim->leader].alive == 0u)) { return -1; }
    for (p = 0; p < sim->pawn_n; ++p) {
        int d;

        if ((p == sim->leader) || (sim->pawn[p].alive == 0u) ||
            (sim->pawn[p].joined == 0u)) {
            continue;
        }
        d = manhattan_cost(sim->pawn[p].tile, sim->pawn[sim->leader].tile);
        if (d < best_d) { best_d = d; best = p; }
    }
    return (best >= 0) ? best : sim->leader;
}

int sim_speaker(const sim_t *sim) { return need_speaker(sim); }

/* A CAMP THAT CANNOT BE FINISHED SAYS SO. While the blueprint waits on wood
 * (or stone), nothing is marked to chop (or no vein to mine), and what the colony has in
 * hand will not cover it, a colonist says so. Checked every
 * SIM_NEED_TELL_EVERY ticks from the tick alone, so it needs no saved state;
 * the game decides how often the leader hears it. */
static void need_material_check(sim_t *sim, const world_t *world)
{
    static const int     KINDS[4] = { ITEM_WOOD, ITEM_CLAY, ITEM_REED, ITEM_STONE };
    static const uint8_t WORK[4]  = { (uint8_t)JOB_KIND_CHOP, (uint8_t)JOB_KIND_DIG,
                                      (uint8_t)JOB_KIND_CUT, (uint8_t)JOB_KIND_QUARRY };
    int k;

    if ((sim->tick % SIM_NEED_TELL_EVERY) != 0u)      { return; }
    if (sim->run_over != (uint8_t)SIM_RUN_ON)         { return; }
    /* THE HEARTH BURNING LOW, with no wood coming and none to hand: the fire
     * asks in a line of its own, so the player can tell it from the camp's
     * WE NEED MORE WOOD. Said at the haulers' own line: five wood in use is
     * time to mark a tree and have it felled. */
    if ((sim->camp.state == (uint8_t)CAMP_DONE) &&
        (sim->camp.hearth < (uint16_t)(SIM_HEARTH_LOW_WOOD * SIM_HEARTH_WOOD_TICKS)) &&
        !work_marked(sim, world, (uint8_t)JOB_KIND_CHOP) &&
        (material_at_hand(sim, world, ITEM_WOOD) == 0u) &&
        (camp_in_transit(sim, ITEM_WOOD, -1) == 0u)) {
        int who = need_speaker(sim);

        if (who >= 0) {
            sim_tell(sim, (uint8_t)SEV_HEARTH_LOW, who, sim->pawn[who].tile,
                     (int16_t)ITEM_WOOD);
        }
        return;
    }
    /* AND THE POLE SAYS SO TOO. It is a blueprint the colony supplies,
     * so it starves the same way and for the same reason -- measured twice on
     * the shipped island, a colony that has just finished its camp has ONE
     * stone left of the four it ever quarried and the pole's footing wants
     * two. Without this the pole simply stands there half-supplied and
     * nothing says why, which is the silence this shout exists to end. */
    if (!sim_camp_building(sim) &&
        (sim->pole.state == (uint8_t)POLE_BLUEPRINT)) {
        for (k = 0; k < 4; ++k) {
            uint32_t short_by = pole_outstanding(sim, KINDS[k], -1);
            int      who;

            if (short_by == 0u)                                     { continue; }
            if (work_marked(sim, world, WORK[k]))                   { continue; }
            if (material_at_hand(sim, world, KINDS[k]) >= short_by) { continue; }
            who = need_speaker(sim);
            if (who < 0) { return; }
            sim_tell(sim, (uint8_t)SEV_NEED_MATERIAL, who, sim->pawn[who].tile,
                     (int16_t)KINDS[k]);
        }
    }
    if (!sim_camp_building(sim))                      { return; }
    for (k = 0; k < 4; ++k) {
        uint32_t short_by = camp_outstanding(sim, KINDS[k], -1);
        int      who;

        if (short_by == 0u)                                     { continue; }
        if (work_marked(sim, world, WORK[k]))                   { continue; }
        if (material_at_hand(sim, world, KINDS[k]) >= short_by) { continue; }
        who = need_speaker(sim);
        if (who < 0) { return; }
        sim_tell(sim, (uint8_t)SEV_NEED_MATERIAL, who, sim->pawn[who].tile,
                 (int16_t)KINDS[k]);
    }
}

/* ---- THE SHORE: pits and stubble, drift, the way home ------------------- */

/* The next tide's regrowth, at each high water: a pit the water covers silts
 * a tide further, stubble grows a tide further, and strand marks fade.
 * Returns 1 if a pit became a clay bed again (connectivity changed). */
static int shore_high(sim_t *sim, world_t *world)
{
    int changed = 0;
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        uint8_t prop = world->prop[i];

        if (world->strand[i] > 0u) { world->strand[i]--; }
        if ((prop != (uint8_t)PROP_PIT) && (prop != (uint8_t)PROP_PIT_SILTING)) { continue; }
        if (world->wet[i] == 0u) { continue; }
        if (world->regrow[i] < 255u) { world->regrow[i]++; }
        if (world->regrow[i] >= (uint8_t)SIM_PIT_SILTING_AT) {
            world->prop[i] = (uint8_t)PROP_PIT_SILTING;
        }
        if (world->regrow[i] < (uint8_t)SIM_PIT_SILT_TIDES) { continue; }
        /* A bed again, unless someone stands in it or it is marked for
         * something else; then it waits for the next tide. */
        if ((sim_pawn_at(sim, (int32_t)i) >= 0) || (world_items_all(world, i) != 0u) ||
            ((world->desig[i] != DESIG_NONE) && (world->desig[i] != DESIG_DIG))) {
            continue;
        }
        world->kind[i]   = (uint8_t)K_VEIN;
        world->prop[i]   = (uint8_t)PROP_NONE;
        world->regrow[i] = 0u;
        world->desig[i]  = DESIG_NONE;
        changed = 1;
    }
    return changed;
}

/* WHAT GROWS, GROWS BY THE DAY, not by the tide: every SIM_GROW_STEP_TICKS,
 * cut stubble grows a step toward standing reeds again. */
static void grow_step(world_t *world)
{
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        uint8_t prop = world->prop[i];
        uint8_t back;
        uint8_t steps;

        if (prop == (uint8_t)PROP_REEDS_CUT) {
            back = (uint8_t)PROP_REEDS;         steps = (uint8_t)SIM_REED_REGROW;
        } else if (prop == (uint8_t)PROP_COCKLES_RAKED) {
            back = (uint8_t)PROP_COCKLES;       steps = (uint8_t)SIM_COCKLE_REGROW;
        } else if (prop == (uint8_t)PROP_SAMPHIRE_CUT) {
            back = (uint8_t)PROP_SAMPHIRE;      steps = (uint8_t)SIM_SAMPHIRE_REGROW;
        } else {
            continue;
        }
        if (world->regrow[i] < 255u) { world->regrow[i]++; }
        if (world->regrow[i] >= steps) {
            world->prop[i]   = back;
            world->regrow[i] = 0u;
        }
    }
}

/* A raked bed or picked samphire, growing back: its standing mark stays. */
static int food_bed_regrowing(const world_t *world, int32_t tile)
{
    return (world->prop[tile] == (uint8_t)PROP_COCKLES_RAKED) ||
           (world->prop[tile] == (uint8_t)PROP_SAMPHIRE_CUT);
}

/* THE DAILY ROUND ON THE FLATS: a RAKE or GATHER mark stands, and a bed that
 * has grown back under one gets its job again, so the colony goes back out at
 * low water without being told. The job reserve is respected (sim_designate):
 * a bed refused for want of a slot is asked for again next growth step. */
static void food_round(sim_t *sim, world_t *world)
{
    int i;

    /* THE ROUND STOPS WHILE THE STORE IS FULL. No job is opened, so no
     * slot is held either; the marks stand and the beds go on growing, and
     * the next growth step after the store falls opens them again. */
    if (food_full(sim, world) != 0) { return; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        uint8_t d = world->desig[i];

        if ((d != DESIG_RAKE) && (d != DESIG_GATHER)) { continue; }
        if (food_bed_regrowing(world, (int32_t)i))    { continue; }
        (void)sim_designate(sim, world, (int32_t)i, d);
    }
}

/* The joined colonist nearest a tile, the leader included, or -1. */
static int nearest_colonist(const sim_t *sim, int32_t tile)
{
    int best = -1;
    int best_d = COST_MAX;
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        int d;

        if ((sim->pawn[p].alive == 0u) || (sim->pawn[p].joined == 0u)) { continue; }
        d = manhattan_cost(sim->pawn[p].tile, tile);
        if (d < best_d) { best_d = d; best = p; }
    }
    return best;
}

/* WHERE THE SEA LEAVES WHAT IT CARRIES: the nearest tile, through water this
 * tide's high reaches, that stays dry at that high -- open ground, not a
 * stockpile or the camp -- within SIM_DRIFT_REACH. -1 if there is none. */
static int strand_spot(const sim_t *sim, const world_t *world, int from, uint8_t high)
{
    static uint16_t stamp[WORLD_CELLS];
    static uint16_t cur;
    static int32_t  queue[WORLD_CELLS];
    int             head = 0;
    int             tail = 0;

    cur++;
    if (cur == 0u) { (void)memset(stamp, 0, sizeof stamp); cur = 1u; }
    queue[tail++] = (int32_t)from;
    stamp[from] = cur;
    while (head < tail) {
        int idx = (int)queue[head++];
        int row = idx / WORLD_W;
        int col = idx % WORLD_W;
        int nbr[4];
        int d;

        if ((idx != from) && (world_band(world, idx) >= (uint16_t)high)) {
            uint8_t k = world->kind[idx];

            if (((k == (uint8_t)K_FLOOR) || (k == (uint8_t)K_RUBBLE)) &&
                (world->desig[idx] != DESIG_STOCK) && !sim_is_camp_tile(sim, idx)) {
                return idx;
            }
            continue;   /* dry ground the water can't carry past */
        }
        nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
        nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
        nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
        nbr[3] = (col > 0)             ? (idx - 1)       : -1;
        for (d = 0; d < 4; ++d) {
            int n = nbr[d];

            if ((n < 0) || (stamp[n] == cur))                     { continue; }
            if (manhattan_cost(from, n) > SIM_DRIFT_REACH)        { continue; }
            if (world->kind[n] == (uint8_t)K_WALL)                { continue; }
            if (world->kind[n] == (uint8_t)K_CONSTRUCTED)         { continue; }
            stamp[n] = cur;
            queue[tail++] = (int32_t)n;
        }
    }
    return -1;
}

/* THE SEA TAKES WHAT'S LEFT LOW: every stack on a tile the water stands on
 * loses its share and the rest washes up at this tide's high-water line. */
static void shore_drift(sim_t *sim, world_t *world)
{
    uint8_t high  = tide_high_waterline(world);
    int     storm = (world->tide.surge_high != 0u) &&
                    (world->tide.cycle == world->tide.surge_cycle);
    int     i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        int dest;
        int k;

        if (world_items_all(world, i) == 0u)                               { continue; }
        if (world_water_depth(world, i) < (uint8_t)SIM_DRIFT_DEPTH)        { continue; }
        dest = strand_spot(sim, world, i, high);
        for (k = ITEM_NONE + 1; k < ITEM_KINDS; ++k) {
            uint8_t *layer = world_item_layer(world, k);
            uint32_t n     = (uint32_t)layer[i];
            uint32_t lost;

            if (n == 0u) { continue; }
            /* A storm comes over ground nobody thought low: what floats goes,
             * and stone and clay lie where they were put. */
            if ((storm != 0) && ((k == ITEM_STONE) || (k == ITEM_CLAY))) { continue; }
            lost = ((n * SIM_DRIFT_LOST_NUM) + SIM_DRIFT_LOST_DEN - 1u) / SIM_DRIFT_LOST_DEN;
            if (dest < 0) { lost = n; }
            layer[i] = 0u;
            sim->sea_lost[k] += lost;
            if ((storm != 0) && ((uint32_t)sim->storm_took[k] + lost <= 0xFFFFu)) {
                sim->storm_took[k] = (uint16_t)((uint32_t)sim->storm_took[k] + lost);
            }
            if (n > lost) {
                drop_items(sim, world, dest, k, n - lost);
                world->strand[dest] = (uint8_t)SIM_STRAND_TIDES;
            }
            if ((lost > 0u) && ((sim->sea_told & (uint8_t)(1u << k)) == 0u) &&
                (sim->run_over == (uint8_t)SIM_RUN_ON)) {
                int who = nearest_colonist(sim, (int32_t)i);

                sim->sea_told = (uint8_t)(sim->sea_told | (uint8_t)(1u << k));
                if (who >= 0) {
                    sim_tell(sim, (uint8_t)SEV_SEA_TOOK, who, (int32_t)i, (int16_t)k);
                }
            }
        }
    }
}

/* WHAT THE SEA BRINGS BACK: driftwood at the strandline, at every high water.
 *
 * The wrack line is real and so is what people do with it: driftwood washes
 * onto shores and is gathered where the tide drops it, at the spring mark for
 * the haulers to pick up like any other loose pile. It is the same line
 * SEA_TOOK strews with what the flats lost, drawn by the same `strand` mark,
 * and it answers the pressure on wood: fuel the tide delivers, so the hearth is
 * not always bidding against the camp for the same trees.
 *
 * WHERE. The first band the water does not cover at this high -- the line it
 * reached -- on open walkable ground with nothing on it, nearest the camp (or
 * the leader) so the colony comes across it rather than having to comb the
 * whole shore. Low ground, so a pile left there long enough is taken back by
 * the next tide that covers it, which keeps the fetching on the tide's
 * clock rather than making fuel free.
 *
 * HOW MUCH is site-scoped in truth and a placeholder here; see sim.h. */
static void shore_driftwood(sim_t *sim, world_t *world, int spring)
{
    uint8_t high = tide_high_waterline(world);
    int32_t from = -1;
    int     want = spring ? SIM_DRIFT_WOOD_SPRING : SIM_DRIFT_WOOD_SPOTS;
    int32_t best[SIM_DRIFT_WOOD_MAX];
    int     best_d[SIM_DRIFT_WOOD_MAX];
    int     n = 0;
    int     i;

    if (sim->run_over != (uint8_t)SIM_RUN_ON) { return; }
    if (sim->camp.centre >= 0)                { from = sim->camp.centre; }
    else if (sim->leader >= 0)                { from = sim->pawn[sim->leader].tile; }
    if (want > SIM_DRIFT_WOOD_MAX)            { want = SIM_DRIFT_WOOD_MAX; }
    if ((from < 0) || (want <= 0))            { return; }
    for (i = 0; i < want; ++i) { best[i] = -1; best_d[i] = COST_MAX; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        int d;
        int k;

        if (world_band(world, i) != (uint16_t)high)         { continue; }
        if (!world_is_walkable(world, i))                   { continue; }
        if (world->prop[i] != (uint8_t)PROP_NONE)           { continue; }
        if (world->desig[i] != DESIG_NONE)                  { continue; }
        if (world_items_all(world, i) != 0u)                { continue; }
        if (sim_is_camp_tile(sim, (int32_t)i))              { continue; }
        if (sim_pawn_at(sim, (int32_t)i) >= 0)              { continue; }
        if (!conn_reachable((int)from, i))                  { continue; }
        d = manhattan_cost(from, (int32_t)i);
        /* Insertion into a list of `want`, nearest first; the map is walked in
         * index order, so ties break the same way at every seed and platform. */
        for (k = 0; k < want; ++k) {
            if (d < best_d[k]) {
                int m;

                for (m = want - 1; m > k; --m) {
                    best[m]   = best[m - 1];
                    best_d[m] = best_d[m - 1];
                }
                best[k]   = (int32_t)i;
                best_d[k] = d;
                break;
            }
        }
    }
    for (i = 0; i < want; ++i) {
        if (best[i] < 0) { continue; }
        drop_items(sim, world, (int)best[i], ITEM_WOOD, SIM_DRIFT_WOOD_EACH);
        world->strand[best[i]] = (uint8_t)SIM_STRAND_TIDES;
        sim->wood_drift += SIM_DRIFT_WOOD_EACH;
        n++;
    }
    (void)n;
}

/* Is this walkable tile still passable once the waterline is `level`?
 * `reach` says where the water gets to at that level. */
static int passable_at(const world_t *world, const uint8_t *reach, int idx,
                       uint8_t level)
{
    uint8_t  k = world->kind[idx];
    unsigned units;

    /* The same kinds `world_is_walkable` admits; clay beds included. */
    if ((k != (uint8_t)K_FLOOR) && (k != (uint8_t)K_RUBBLE) && (k != (uint8_t)K_PAWN) &&
        (k != (uint8_t)K_VEIN)) {
        return 0;
    }
    if (reach[idx] == 0u) { return 1; }
    units = (unsigned)site_band_units(&world->site);
    if (units < 1u) { units = 1u; }
    /* SUBMERGED is water deeper than one band (world_water_state). */
    return ((unsigned)level * units) <= ((unsigned)world->height[idx] + units);
}

/* A colonist within SIM_FOLLOW_R of the living leader. */
static int near_leader(const sim_t *sim, int p)
{
    const pawn_t *ld;
    int           dc;
    int           dr;

    if ((sim->leader < 0) || (p == sim->leader)) { return 0; }
    ld = &sim->pawn[sim->leader];
    if (ld->alive == 0u) { return 0; }
    dc = ((int)ld->tile % WORLD_W) - ((int)sim->pawn[p].tile % WORLD_W);
    dr = ((int)ld->tile / WORLD_W) - ((int)sim->pawn[p].tile / WORLD_W);
    if (dc < 0) { dc = -dc; }
    if (dr < 0) { dr = -dr; }
    return (dc <= SIM_FOLLOW_R) && (dr <= SIM_FOLLOW_R);
}

static const uint8_t *home_map(const sim_t *sim, const world_t *world, uint8_t level);

/* Ticks of work left on the job a pawn is working where it stands. */
static uint32_t work_left(const sim_t *sim, const world_t *world, int p)
{
    const pawn_t *pw = &sim->pawn[p];
    uint8_t       kind = sim->job[pw->job].kind;
    unsigned      need;
    unsigned      done;

    if (kind == (uint8_t)JOB_KIND_BUILD) {
        need = SIM_CAMP_BUILD_WORK;
        done = sim->camp.progress;
    } else {
        need = pawn_blows(sim, p, kind);
        done = pw->work;
    }
    if (done >= need) { return 0u; }
    return (uint32_t)(need - done) * work_every(sim, world, p, kind, sim->job[pw->job].tile);
}

/* The walk, in ticks at the pace the water sets now, from `from` to the
 * nearest tile of `home`, or -1 if it takes more than `cap` ticks. A bucket
 * queue by cost: a step is SIM_MOVE_TICKS, or that times the wading tax. */
static uint32_t home_walk_cap(void);
/* RAISED FROM 64 FOR `SIM_HOME_WARN_TILES`. A bucket is one `SIM_MOVE_TICKS`
 * of cost and a waded tile costs `SIM_WATER_MOVE_MULT` of them, so 64 buckets
 * capped every walk at twenty-one waded tiles -- shorter than the flats are
 * wide now, and a cap reads as "he cannot get there" rather than as "the
 * search gave up". Sized so the warning's own limit fits. */
#define HOME_WALK_BUCKETS ((int)(SIM_HOME_WARN_TILES * SIM_WATER_MOVE_MULT) + 2)
#define HOME_WALK_ENTRIES 16384
/* The longest walk the search can answer for, in ticks: the warning's own
 * limit, read from the same constant the buckets are sized by so the two
 * cannot come apart. */
static uint32_t home_walk_cap(void)
{
    return (uint32_t)SIM_HOME_WARN_TILES * (uint32_t)SIM_MOVE_TICKS
           * (uint32_t)SIM_WATER_MOVE_MULT;
}

static int walk_home_ticks(const world_t *world, const uint8_t *home, int from, uint32_t cap)
{
    static uint8_t cost[WORLD_CELLS];
    static int32_t ent_tile[HOME_WALK_ENTRIES];
    static int32_t ent_next[HOME_WALK_ENTRIES];
    int32_t        bucket[HOME_WALK_BUCKETS];
    int            capu = (int)(cap / (uint32_t)SIM_MOVE_TICKS);
    int            used = 0;
    int            u;

    if (capu >= HOME_WALK_BUCKETS) { capu = HOME_WALK_BUCKETS - 1; }
    for (u = 0; u < HOME_WALK_BUCKETS; ++u) { bucket[u] = -1; }
    (void)memset(cost, 0xFF, sizeof cost);
    cost[from] = 0u;
    ent_tile[used] = (int32_t)from;
    ent_next[used] = -1;
    bucket[0] = used++;
    for (u = 0; u <= capu; ++u) {
        while (bucket[u] >= 0) {
            int e   = (int)bucket[u];
            int idx = (int)ent_tile[e];
            int row = idx / WORLD_W;
            int col = idx % WORLD_W;
            int nbr[4];
            int d;

            bucket[u] = ent_next[e];
            if ((int)cost[idx] != u) { continue; }   /* reached cheaper since */
            if (home[idx] != 0u) { return u * SIM_MOVE_TICKS; }
            nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
            nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
            nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
            nbr[3] = (col > 0)             ? (idx - 1)       : -1;
            for (d = 0; d < 4; ++d) {
                int n = nbr[d];
                int c;

                if ((n < 0) || !world_is_walkable(world, n)) { continue; }
                c = u + (int)sim_water_effect(world, n).move_mult;
                if ((c > capu) || (c >= (int)cost[n])) { continue; }
                if (used >= HOME_WALK_ENTRIES) { return -1; }
                cost[n] = (uint8_t)c;
                ent_tile[used] = (int32_t)n;
                ent_next[used] = bucket[c];
                bucket[c] = used++;
            }
        }
    }
    return -1;
}

/* Nearly done, and the rest of the work and the walk out still fit before
 * the next step closes the way: staying to finish it. `ttr` is ticks to that
 * step, `*home` the way home at it (filled on first need). */
static int finishing(const sim_t *sim, const world_t *world, int p, uint32_t ttr,
                     const uint8_t **home)
{
    int      pct = 0;
    int      walk;
    uint32_t left;

    if (sim_pawn_work(sim, world, p, &pct) < 0) { return 0; }
    if (pct < SIM_HOME_FINISH_PCT)             { return 0; }
    /* Not near the step at all. THE WINDOW IS THE WARNING'S OWN, margin plus
     * the longest walk it allows for: a pawn is told as soon as its walk stops
     * fitting, which can be a long way before the margin, and a guard still
     * written at the margin turned finish-first off entirely -- measured
     * in `test_shore`, the digger left a bed it was three quarters through. */
    if (ttr > (sim_home_warn_ticks(world) + home_walk_cap())) { return 0; }
    left = work_left(sim, world, p) + SIM_HOME_FINISH_MARGIN;
    if (left >= ttr) { return 0; }
    if (*home == NULL) {
        *home = home_map(sim, world, (uint8_t)(world->tide.waterline + 1u));
    }
    walk = walk_home_ticks(world, *home, (int)sim->pawn[p].tile, ttr - left);
    return walk >= 0;
}

/* WHAT A WARNED COLONIST DOES, by the colony's standing order for danger:
 * the SIM_HOMEWARD_* it should be on, or NONE while it finishes the work in
 * hand first. The one place the orders differ; a new order is a new case. */
static uint8_t danger_response(const sim_t *sim, const world_t *world, int p, uint32_t ttr,
                               const uint8_t **home)
{
    uint8_t go = (uint8_t)SIM_HOMEWARD_HOME;

    switch (sim->danger) {
    case SIM_DANGER_FOLLOW:
        /* Once at his side it stays there, wherever he goes, until the turn. */
        if (((sim->pawn[p].homeward == (uint8_t)SIM_HOMEWARD_FOLLOW) ||
             near_leader(sim, p)) && (sim->leader >= 0) &&
            (sim->pawn[sim->leader].alive != 0u)) {
            return (uint8_t)SIM_HOMEWARD_FOLLOW;
        }
        break;
    case SIM_DANGER_CAMP:
        /* One already bound for safe ground (no way to the refuge, or sent
         * before the order changed) keeps going there. */
        if (sim->pawn[p].homeward != (uint8_t)SIM_HOMEWARD_HOME) {
            go = (uint8_t)SIM_HOMEWARD_REFUGE;
        }
        break;
    case SIM_DANGER_HOME:
    default:
        break;
    }
    if ((sim->pawn[p].homeward == (uint8_t)SIM_HOMEWARD_NONE) &&
        finishing(sim, world, p, ttr, home)) {
        return (uint8_t)SIM_HOMEWARD_NONE;
    }
    return go;
}

/* Put a warned colonist on `go`: from work, it drops the job (the mark
 * stays); already on the move, it turns to the new way. */
static void start_home(sim_t *sim, int p, uint8_t go)
{
    pawn_t *pw = &sim->pawn[p];

    if (go == pw->homeward) { return; }
    if (pw->homeward == (uint8_t)SIM_HOMEWARD_NONE) {
        (void)release_job(sim, p);
        pw->work = 0u;
    }
    pw->homeward = go;
    pw->path.len = 0;
    pw->step     = 0;
}

bool sim_set_danger(sim_t *sim, uint8_t order)
{
    int32_t at = -1;

    if ((order >= (uint8_t)SIM_DANGER_COUNT) || (order == sim->danger)) { return false; }
    sim->danger = order;
    if (sim->leader >= 0) { at = sim->pawn[sim->leader].tile; }
    emit(sim, (uint8_t)EV_DANGER_ORDER, sim->leader, (at < 0) ? 0 : at, (int16_t)order);
    return true;
}

/* WHERE THE WATER WILL BE at waterline `level`: spread, as the tide's own
 * front spreads, from the sea AND from every tile wet now. A pond the ebb
 * left behind a ridge rises with the tide too, which a fill from the sea
 * alone (tide_water_reaches) misses. */
static void water_at(const world_t *world, uint8_t level, uint8_t *out)
{
    static int32_t stack[WORLD_CELLS];
    int            top = 0;
    int            i;

    (void)memset(out, 0, (size_t)WORLD_CELLS);
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((world->kind[i] == (uint8_t)K_SEA) ||
            ((world->wet[i] != 0u) && tide_water_can_enter(world, i, level))) {
            out[i] = 1u;
            stack[top++] = (int32_t)i;
        }
    }
    while (top > 0) {
        int idx = (int)stack[--top];
        int row = idx / WORLD_W;
        int col = idx % WORLD_W;
        int nbr[4];
        int d;

        nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
        nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
        nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
        nbr[3] = (col > 0)             ? (idx - 1)       : -1;
        for (d = 0; d < 4; ++d) {
            int n = nbr[d];

            if ((n < 0) || (out[n] != 0u))                { continue; }
            if (tide_water_can_enter(world, n, level) == 0) { continue; }
            out[n] = 1u;
            stack[top++] = (int32_t)n;
        }
    }
}

/* EVERY TILE WITH A WAY HOME when the waterline stands at `level`: walkable
 * ground still passable then, connected to ground above the spring high, the
 * refuge or the camp. Fills and returns a buffer shared by its callers, which
 * each use it within their own turn of the tick. */
static const uint8_t *home_map(const sim_t *sim, const world_t *world, uint8_t level)
{
    static uint8_t reach[WORLD_CELLS];
    static uint8_t home[WORLD_CELLS];
    static int32_t queue[WORLD_CELLS];
    int            head = 0;
    int            tail = 0;
    int            i;

    water_at(world, level, reach);
    (void)memset(home, 0, sizeof home);
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (!passable_at(world, reach, i, level)) { continue; }
        /* AND THIS ONE STAYS ON THE SITE'S OWN TRUTH, which is a
         * boundary rather than an omission. The shout answers a question about
         * the NEXT STEP OF THE WATER -- a thing anybody standing there can see
         * coming -- and the map it is answered on is the tide's own flood
         * fill; what the colony BELIEVES governs where they then walk to
         * (`recall_target_here`) and where they may build and lie down. The
         * mismatch is one-sided and in the safe direction: a colony whose mark
         * is short walks to nearer ground than the shout allowed for, which is
         * the under-warning arriving as a drowning rather than as a late
         * shout. The flood warning is defined on the mark, so moving this too is a
         * design decision, not one to infer. */
        if (!sim_spring_reaches(world, (int32_t)i) || (world->desig[i] == DESIG_REFUGE) ||
            sim_is_camp_tile(sim, (int32_t)i)) {
            home[i] = 1u;
            queue[tail++] = (int32_t)i;
        }
    }
    while (head < tail) {
        int idx = (int)queue[head++];
        int row = idx / WORLD_W;
        int col = idx % WORLD_W;
        int nbr[4];
        int d;

        nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
        nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
        nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
        nbr[3] = (col > 0)             ? (idx - 1)       : -1;
        for (d = 0; d < 4; ++d) {
            int n = nbr[d];

            if ((n < 0) || (home[n] != 0u))              { continue; }
            if (!passable_at(world, reach, n, level))    { continue; }
            home[n] = 1u;
            queue[tail++] = (int32_t)n;
        }
    }
    return home;
}

/* Where the colony lives: the camp, else a fire, else the leader. */
static int32_t colony_base(const sim_t *sim)
{
    int32_t fire = sim_fire_tile(sim);

    if (sim->camp.state != (uint8_t)CAMP_NONE) { return sim->camp.centre; }
    if (fire >= 0)                             { return fire; }
    return (sim->leader >= 0) ? sim->pawn[sim->leader].tile : -1;
}

/* THE COLONY'S SIDE OF THE WATER: ground still joined to its base on foot at
 * the next high tide. Any high ground is safe from drowning, but the wrong
 * side of a channel holds a person for days when the tides grow small, and an
 * explorer died of thirst there with three springs at home. NULL when there is
 * no base, or the base itself goes under: then nothing is ruled out. */
static const uint8_t *colony_side(const sim_t *sim, const world_t *world)
{
    static uint8_t reach[WORLD_CELLS];
    static uint8_t side[WORLD_CELLS];
    static int32_t queue[WORLD_CELLS];
    int32_t        base  = colony_base(sim);
    uint8_t        level = tide_high_waterline(world);
    int            head  = 0;
    int            tail  = 0;

    if (g_side_fresh != 0) { return (g_side_dry != 0) ? side : NULL; }
    g_side_fresh = 1;
    g_side_dry   = 0;
    if ((base < 0) || (base >= (int32_t)WORLD_CELLS)) { return NULL; }
    if (tide_next_high(world) > level) { level = tide_next_high(world); }
    water_at(world, level, reach);
    if (!passable_at(world, reach, (int)base, level)) { return NULL; }
    g_side_dry = 1;
    (void)memset(side, 0, sizeof side);
    side[base] = 1u;
    queue[tail++] = base;
    while (head < tail) {
        int idx = (int)queue[head++];
        int row = idx / WORLD_W;
        int col = idx % WORLD_W;
        int nbr[4];
        int d;

        nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
        nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
        nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
        nbr[3] = (col > 0)             ? (idx - 1)       : -1;
        for (d = 0; d < 4; ++d) {
            int n = nbr[d];

            if ((n < 0) || (side[n] != 0u) || !passable_at(world, reach, n, level)) { continue; }
            side[n] = 1u;
            queue[tail++] = (int32_t)n;
        }
    }
    return side;
}

/* The colony's side, when `p` is off it and can walk there before the water
 * next rises; NULL when he is on it already, or can't. */
static const uint8_t *side_in_time(const sim_t *sim, const world_t *world, int p)
{
    const uint8_t *side = colony_side(sim, world);

    if ((side == NULL) || (side[sim->pawn[p].tile] != 0u)) { return NULL; }
    if (walk_home_ticks(world, side, (int)sim->pawn[p].tile, tide_ticks_to_rise(world)) < 0) {
        return NULL;
    }
    return side;
}

/* Where an explorer may go: the colony's side, and on a falling tide the flats
 * within SIM_EXPLORE_OUT steps of it. NULL is anywhere. */
static const uint8_t *explore_near(const sim_t *sim, const world_t *world)
{
    static uint8_t near_it[WORLD_CELLS];
    static int32_t queue[WORLD_CELLS];
    const uint8_t *side = colony_side(sim, world);
    int            head = 0;
    int            tail = 0;
    int            i;

    if (side == NULL) { return NULL; }
    /* On a rising tide nobody sets out for the flats at all. */
    if (world->tide.dir > 0) { return side; }
    /* 1 is on that side, 2 a step off it, and so on. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        near_it[i] = side[i];
        if (side[i] != 0u) { queue[tail++] = (int32_t)i; }
    }
    while (head < tail) {
        int idx = (int)queue[head++];
        int row = idx / WORLD_W;
        int col = idx % WORLD_W;
        int nbr[4];
        int d;

        if ((int)near_it[idx] > SIM_EXPLORE_OUT) { continue; }
        nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
        nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
        nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
        nbr[3] = (col > 0)             ? (idx - 1)       : -1;
        for (d = 0; d < 4; ++d) {
            int n = nbr[d];

            if ((n < 0) || (near_it[n] != 0u) || !world_is_walkable(world, n)) { continue; }
            near_it[n] = (uint8_t)(near_it[idx] + 1u);
            queue[tail++] = (int32_t)n;
        }
    }
    return near_it;
}

/* THE CREEK CLOSES BEHIND YOU. While the tide rises, or a step's front is
 * still spreading (the last step of a high lands just after the turn), find
 * everyone below the spring-high band whose way home -- to ground above the
 * spring high, the refuge or the camp -- will be under water when the
 * waterline next steps, and tell them before they are wet. */
static void home_news(sim_t *sim, world_t *world)
{
    const uint8_t *home = NULL;
    uint32_t       ttr;
    uint8_t        level;
    int            any  = 0;
    int            p;

    if ((sim->tick % SIM_HOME_CHECK_EVERY) != SIM_SHORE_PHASE) { return; }
    if ((world->tide.dir <= 0) && (world->tide.sweeping == 0u)) { return; }
    ttr = tide_ticks_to_rise(world);
    /* Told already: one finishing the work goes once it no longer fits, and
     * everyone out there answers a changed order (or, under FOLLOW ME, the
     * leader coming near). */
    for (p = 0; p < sim->pawn_n; ++p) {
        pawn_t *pw = &sim->pawn[p];

        if ((pw->alive == 0u) || (pw->joined == 0u) || (p == sim->leader)) { continue; }
        if (pw->home_told == 0u)                                           { continue; }
        if (!sim_spring_reaches(world, pw->tile) &&
            (pw->homeward != (uint8_t)SIM_HOMEWARD_FOLLOW))                { continue; }
        {
            uint8_t go = danger_response(sim, world, p, ttr, &home);

            if (go != (uint8_t)SIM_HOMEWARD_NONE) { start_home(sim, p, go); }
        }
    }
    /* THE WINDOW IS THE MARGIN PLUS THE LONGEST WALK THE WARNING ALLOWS FOR
     * (`SIM_HOME_WARN_TILES`). The verdict inside it is unchanged -- the map
     * at the next step's waterline does not move while the waterline does not
     * -- so this asks the same question EARLIER, and how much earlier is then
     * decided per pawn by the walk it actually has to make. */
    if (ttr <= (sim_home_warn_ticks(world) + home_walk_cap())) {
        level = (uint8_t)(world->tide.waterline + 1u);
    } else if (world->tide.sweeping != 0u) {
        level = world->tide.waterline;
        ttr   = 0u;
    } else {
        return;
    }
    for (p = 0; p < sim->pawn_n; ++p) {
        const pawn_t *pw = &sim->pawn[p];

        if ((pw->alive == 0u) || (pw->joined == 0u) || (pw->home_told != 0u)) { continue; }
        if (sim_spring_reaches(world, pw->tile)) { any = 1; break; }
    }
    if (any == 0) { return; }

    home = home_map(sim, world, level);
    for (p = 0; p < sim->pawn_n; ++p) {
        pawn_t *pw = &sim->pawn[p];

        if ((pw->alive == 0u) || (pw->joined == 0u) || (pw->home_told != 0u)) { continue; }
        if (!sim_spring_reaches(world, pw->tile)) { continue; }
        /* Judged by its own way: where it stands, or the walk it is on (its
         * next step and where it is going). A neighbour that leads home is no
         * help to a pawn whose work, or instinct, takes it the other way. */
        if (home[pw->tile] != 0u) { continue; }
        if ((pw->step < pw->path.len) && (home[pw->path.step[pw->step]] != 0u) &&
            (home[pw->path.step[pw->path.len - 1]] != 0u)) {
            continue;
        }
        /* AND HE IS TOLD WHEN THE WALK NO LONGER FITS, not a fixed number of
         * ticks before the step. Inside the fixed margin everybody is told,
         * which is the old rule kept as the floor. */
        if (ttr > sim_home_warn_ticks(world)) {
            int fits = walk_home_ticks(world, home, (int)pw->tile,
                                       ttr - sim_home_warn_ticks(world));

            if (fits >= 0) { continue; }
        }
        pw->home_told = 1u;
        sim_tell(sim, (uint8_t)SEV_WAY_HOME_CLOSING, p, pw->tile,
                 (int16_t)((ttr > 32767u) ? 32767u : ttr));
        if (p == sim->leader) { continue; }   /* he is never moved */
        {
            uint32_t fl = (uint32_t)world_band(world, (int)pw->tile) + SIM_SAFE_MARGIN;

            pw->home_floor = (uint8_t)((fl > 255u) ? 255u : fl);
        }
        {
            uint8_t go = danger_response(sim, world, p, ttr, &home);

            if (go != (uint8_t)SIM_HOMEWARD_NONE) { start_home(sim, p, go); }
        }
    }
}

/* THE FLATS CLOSE TO NEW WORK: while the next step up is due within
 * `sim_home_warn_ticks`, the way home at that step's waterline, or NULL when no
 * step is due. Flats work whose stand has no way home then is not handed out. */
static const uint8_t *flats_gate(const sim_t *sim, const world_t *world)
{
    if (tide_ticks_to_rise(world) > sim_home_warn_ticks(world)) { return NULL; }
    return home_map(sim, world, (uint8_t)(world->tide.waterline + 1u));
}

static int chebyshev(int32_t a, int32_t b)
{
    int dc = ((int)a % WORLD_W) - ((int)b % WORLD_W);
    int dr = ((int)a / WORLD_W) - ((int)b / WORLD_W);

    if (dc < 0) { dc = -dc; }
    if (dr < 0) { dr = -dr; }
    return (dc > dr) ? dc : dr;
}

/* HEARD, OR ALONE: is any OTHER living, joined colonist close
 * enough at `tile` to have heard `p` die. Recorded with the death itself
 * (CHRON_F_HEARD) rather than left to the shout bus, which is not saved.
 * The reach is today's earshot from the dying to the hearer, the one the
 * shout bus reads; Chebyshev, as every other reach in this file is measured. */
static bool hears_death(const sim_t *sim, const world_t *world, int f, int p,
                        int32_t tile)
{
    const pawn_t *fw = &sim->pawn[f];

    if (f == p)                                     { return false; }
    if ((fw->alive == 0u) || (fw->joined == 0u))     { return false; }
    if ((fw->tile < 0) || (fw->tile >= WORLD_CELLS)) { return false; }
    return chebyshev(fw->tile, tile) <= sim_earshot_between(sim, world, tile, fw->tile);
}

static bool death_heard(const sim_t *sim, const world_t *world, int p, int32_t tile)
{
    int f;

    for (f = 0; f < sim->pawn_n; ++f) {
        if (hears_death(sim, world, f, p, tile)) { return true; }
    }
    return false;
}

/* A NEWCOMER HEARD DYING IS A NEWCOMER THE COLONY KNOWS OF: the first
 * hearer learns of the arrival before the death is written. */
static void learn_by_hearing(sim_t *sim, const world_t *world, int p)
{
    int f;

    if (!sim_arrival_unlearned(sim, p)) { return; }
    for (f = 0; f < sim->pawn_n; ++f) {
        if (hears_death(sim, world, f, p, sim->pawn[p].tile)) {
            sim_arrival_learn(sim, p, f);
            return;
        }
    }
}

/* PRESENT AT A DEATH: each colonist who heard `p` die keeps it as a
 * deed, with the dead as its target. Written after the death's own line. */
static void record_hearers(sim_t *sim, const world_t *world, int p, int32_t tile)
{
    int f;

    for (f = 0; f < sim->pawn_n; ++f) {
        if (hears_death(sim, world, f, p, tile)) {
            sim_chron(sim, (uint8_t)EV_HEARD_DEATH, f, p, tile, 0);
        }
    }
}

/* FOLLOW ME: to within SIM_FOLLOW_CLOSE of the leader, re-planned when he
 * moves off the end of the walk. With no leader, or no way to him, it heads
 * home instead. Always uses the tick. */
static int follow_step(sim_t *sim, const world_t *world, int p, int *paths_this_tick)
{
    pawn_t *pw = &sim->pawn[p];
    int32_t lt;

    if ((sim->leader < 0) || (sim->pawn[sim->leader].alive == 0u)) {
        pw->homeward = (uint8_t)SIM_HOMEWARD_HOME;
        pw->path.len = 0;
        return 1;
    }
    lt = sim->pawn[sim->leader].tile;
    if (chebyshev(pw->tile, lt) <= SIM_FOLLOW_CLOSE) {
        pw->path.len = 0;
        return 1;
    }
    if ((pw->path.len > 0) && (pw->step < pw->path.len) &&
        (chebyshev(pw->path.step[pw->path.len - 1], lt) <= SIM_FOLLOW_CLOSE)) {
        (void)advance_along_path(world, pw);
        return 1;
    }
    pw->path.len = 0;
    if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return 1; }
    (*paths_this_tick)++;
    if (conn_reachable((int)pw->tile, (int)lt) &&
        path_find(world, (int)pw->tile, (int)lt, &pw->path)) {
        pw->step = 0;
    } else {
        pw->homeward = (uint8_t)SIM_HOMEWARD_HOME;
    }
    return 1;
}

/* A walk to the nearest free refuge tile over ground the spring tides never
 * reach, so going on to the camp from safe ground never leads back into the
 * flats. Breadth-first; false when there is no such walk. */
static bool high_walk_to_refuge(const sim_t *sim, const world_t *world, int self, int want,
                                path_t *out)
{
    static uint8_t seen[WORLD_CELLS];
    static int32_t from_of[WORLD_CELLS];
    static int32_t queue[WORLD_CELLS];
    int            head = 0;
    int            tail = 0;
    int            start = (int)sim->pawn[self].tile;

    (void)memset(seen, 0, sizeof seen);
    queue[tail++] = (int32_t)start;
    seen[start]    = 1u;
    from_of[start] = -1;
    while (head < tail) {
        int idx = (int)queue[head++];
        int row = idx / WORLD_W;
        int col = idx % WORLD_W;
        int nbr[4];
        int d;

        if (recall_target_here(sim, world, self, idx, want) && !recall_tile_taken(sim, self, idx)) {
            int n = 0;
            int at = idx;

            while ((at != start) && (n < PATH_CELLS_MAX)) { n++; at = (int)from_of[at]; }
            if (at != start) { return false; }
            out->len = n;
            at = idx;
            while (n > 0) { out->step[--n] = (int32_t)at; at = (int)from_of[at]; }
            return true;
        }
        nbr[0] = (row > 0)             ? (idx - WORLD_W) : -1;
        nbr[1] = (col < (WORLD_W - 1)) ? (idx + 1)       : -1;
        nbr[2] = (row < (WORLD_H - 1)) ? (idx + WORLD_W) : -1;
        nbr[3] = (col > 0)             ? (idx - 1)       : -1;
        for (d = 0; d < 4; ++d) {
            int m = nbr[d];

            if ((m < 0) || (seen[m] != 0u))                          { continue; }
            /* OVER GROUND THE SPRING TIDES NEVER REACH -- as the
             * colony understands that. The walk on to the refuge is the bell's
             * own rule and reads the same belief its destination does;
             * the two disagreeing would give a target the walk to it refuses
             * to cross. */
            if (!world_is_walkable(world, m) || !sim_believed_safe(sim, world, (int32_t)m)) {
                continue;
            }
            seen[m]    = 1u;
            from_of[m] = (int32_t)idx;
            queue[tail++] = (int32_t)m;
        }
    }
    return false;
}

/* A colonist heading home on the news: to the nearest ground the colony
 * believes safe and above the band it was warned on, where it waits for the turn (under TO THE CAMP, then on to the
 * refuge when one is marked); or at the leader's side. Returns 1 when it used
 * the tick. */
static int home_step(sim_t *sim, const world_t *world, int p, int *paths_this_tick)
{
    pawn_t *pw = &sim->pawn[p];
    int     want = REFUGE_NONE;
    int     tgt;

    switch (pw->homeward) {
    case SIM_HOMEWARD_FOLLOW: return follow_step(sim, world, p, paths_this_tick);
    case SIM_HOMEWARD_REFUGE:
        /* Off the flats first, by the nearest way (the warning is timed for
         * that walk), then on to the refuge. */
        /* "Off the flats first" is off the ground the colony BELIEVES
         * the springs reach; then on to the refuge. */
        if (recall_target_here(sim, world, p, (int)pw->tile, REFUGE_NONE)) {
            want = world_refuge_mode(world);
        }
        break;
    case SIM_HOMEWARD_HOME:
    default:                  break;
    }
    /* A knob that looks high enough is no place to stop while there is still
     * time to walk to the colony's side: one stood on such a knob, a third of
     * the way through the time he had, until the sea came over it. */
    if (recall_target_here(sim, world, p, (int)pw->tile, want) &&
        ((want != REFUGE_NONE) || (side_in_time(sim, world, p) == NULL))) {
        pw->path.len = 0;
        return 1;
    }
    if (pw->path.len > 0) {
        int32_t dest = pw->path.step[pw->path.len - 1];

        if (recall_target_here(sim, world, p, (int)dest, want)) {
            (void)advance_along_path(world, pw);
            return 1;
        }
        pw->path.len = 0;
    }
    if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return 1; }
    if (want != REFUGE_NONE) {
        /* On safe ground now: on to the refuge by high ground, or stay. */
        (*paths_this_tick)++;
        if (high_walk_to_refuge(sim, world, p, want, &pw->path)) {
            pw->step = 0;
        } else {
            pw->homeward = (uint8_t)SIM_HOMEWARD_HOME;
        }
        return 1;
    }
    /* To the colony's own side while there is time to walk there, or he sits
     * out the tide across the water from everything he needs. */
    {
        const uint8_t *side = side_in_time(sim, world, p);

        tgt = (side == NULL) ? -1
                             : nearest_recall_target(sim, p, world, (int)pw->tile, want, side);
    }
    if (tgt < 0) { tgt = nearest_recall_target(sim, p, world, (int)pw->tile, want, NULL); }
    if (tgt < 0) { return 0; }
    (*paths_this_tick)++;
    if (path_find(world, (int)pw->tile, tgt, &pw->path)) { pw->step = 0; }
    return 1;
}

/* The shore's turn of each tick, after the tide has moved. Returns 1 if the
 * ground changed under the pawns. */
/* THE SEA CAN TAKE IT.
 *
 * ONE RULE, NOT TWO. A tide that overtops the pole, or the drift rule, can carry
 * it away, and they are the same measurement taken at two heights. The drift
 * rule lifts what the water stands SIM_DRIFT_DEPTH deep over; a planted pole is
 * not lifted by water at its foot, it is lifted when the water is over its TOP.
 * So this is the drift rule measured at the top of the staff instead of at the
 * ground, and the timber it was made of goes through the drift machinery itself
 * -- the same share lost, the rest washed up at the strandline for a hauler to
 * find.
 *
 * CHECKED ON THE DRIFT RULE'S OWN CADENCE, beside `shore_drift`, which is what
 * makes "the same rule" true of the CODE and not only of the comment: every
 * SIM_DRIFT_EVERY ticks, one comparison. It cannot be done at the turn alone,
 * because the front is still spreading then and the water may not have reached
 * the pole yet -- which would have made a pole taken or spared by how far it
 * stood from the channel that feeds it, a rule nobody chose. */
static void pole_drift(sim_t *sim, world_t *world)
{
    int      at;
    int      dest;
    int      k;

    if (sim->pole.state == (uint8_t)POLE_NONE) { return; }
    at = (int)sim->pole.tile;
    /* The water STANDING ON IT, not the waterline: reachability is the
     * rule everywhere else and a pole in an unreachable hollow is not taken by
     * a tide that never got to it. Same reading `sim_pole_read` gives. */
    if ((unsigned)world_water_depth(world, at) <= SIM_POLE_HEIGHT) { return; }

    dest = strand_spot(sim, world, at, tide_high_waterline(world));
    for (k = ITEM_NONE + 1; k < ITEM_KINDS; ++k) {
        uint32_t n = (uint32_t)sim->pole.have[k];
        uint32_t lost;

        /* A raised pole is the whole bill again: the staff and its footing
         * are still there to be carried off, whether or not the blueprint
         * ever finished being supplied. */
        if (sim->pole.state == (uint8_t)POLE_UP) { n = (uint32_t)sim_pole_need(k); }
        if (n == 0u) { continue; }
        lost = ((n * SIM_DRIFT_LOST_NUM) + SIM_DRIFT_LOST_DEN - 1u) / SIM_DRIFT_LOST_DEN;
        if (dest < 0) { lost = n; }
        sim->sea_lost[k] += lost;
        if (n > lost) {
            drop_items(sim, world, dest, k, n - lost);
            world->strand[dest] = (uint8_t)SIM_STRAND_TIDES;
        }
    }
    {
        int who = nearest_colonist(sim, (int32_t)at);

        if (sim->run_over == (uint8_t)SIM_RUN_ON) {
            sim_tell(sim, (uint8_t)SEV_POLE_LOST, who, (int32_t)at,
                     (int16_t)tide_high_waterline(world));
            emit(sim, (uint8_t)EV_POLE_LOST, who, (int32_t)at,
                 (int16_t)tide_high_waterline(world));
        }
    }
    (void)memset(&sim->pole, 0, sizeof sim->pole);
    sim->pole.tile  = -1;
    sim->pole.state = (uint8_t)POLE_NONE;
}

static int shore_after_tide(sim_t *sim, world_t *world, int8_t dir0)
{
    int changed = 0;

    if ((dir0 > 0) && (world->tide.dir < 0)) {
        int p;

        changed = shore_high(sim, world);
        /* After shore_high, which ages the strand marks: what lands now is
         * fresh wrack and keeps its full count of tides. */
        shore_driftwood(sim, world,
                        (site_cycle_is_spring(&world->site, world->tide.cycle,
                                              world_moon_at_cycle(world, world->tide.cycle)) != 0));
        /* And, rarely, what a wreck left: after the drift, on the same line. */
        sim_wreck_land(sim, world);
        sim->sea_told = 0u;
        for (p = 0; p < SIM_MAX_PAWNS; ++p) {
            sim->pawn[p].home_told  = 0u;
            sim->pawn[p].homeward   = 0u;
            sim->pawn[p].home_floor = 0u;
        }
    }
    /* The last step of a high lands just after the turn, and news of it is
     * forgotten once the water is going down, not a whole tide later. */
    if ((world->tide.dir < 0) && (world->tide.waterline < tide_high_waterline(world))) {
        int p;

        for (p = 0; p < SIM_MAX_PAWNS; ++p) {
            sim->pawn[p].home_told  = 0u;
            sim->pawn[p].homeward   = 0u;
            sim->pawn[p].home_floor = 0u;
        }
    }
    if ((sim->tick % SIM_GROW_STEP_TICKS) == 0u) {
        grow_step(world);
        food_round(sim, world);
    }
    if ((sim->tick % SIM_DRIFT_EVERY) == SIM_SHORE_PHASE) {
        shore_drift(sim, world);
        pole_drift(sim, world);
    }
    home_news(sim, world);
    return changed;
}

/* ======================================================================
 * CHUNK A: THE NEEDS -- hunger, warmth, rest, and the hearth.
 * ====================================================================== */

/* A per-day rate spread over the day's ticks with no remainder lost: the sum
 * over a whole day is exactly `per_day`, whatever the rate. */
static uint32_t per_tick(uint32_t per_day, uint32_t tick)
{
    uint64_t a = ((uint64_t)per_day * (uint64_t)tick) / (uint64_t)SIM_DAY_TICKS;
    uint64_t b = ((uint64_t)per_day * ((uint64_t)tick + 1u)) / (uint64_t)SIM_DAY_TICKS;

    return (uint32_t)(b - a);
}

static void need_sub(pawn_t *pw, int k, uint32_t n)
{
    pw->need[k] = (uint16_t)(((uint32_t)pw->need[k] > n) ? ((uint32_t)pw->need[k] - n) : 0u);
}

static void need_add(pawn_t *pw, int k, uint32_t n)
{
    uint32_t v = (uint32_t)pw->need[k] + n;

    pw->need[k] = (uint16_t)((v > SIM_NEED_MAX) ? SIM_NEED_MAX : v);
}

/* A need below SIM_NEED_LOW slows a pawn. */
static int weary(const pawn_t *pw)
{
    int k;

    for (k = 0; k < NEED_COUNT; ++k) {
        if (pw->need[k] < (uint16_t)SIM_NEED_LOW) { return 1; }
    }
    return 0;
}

bool sim_pawn_weary(const sim_t *sim, int p)
{
    if ((p < 0) || (p >= SIM_MAX_PAWNS) || (sim->pawn[p].alive == 0u)) { return false; }
    return weary(&sim->pawn[p]) != 0;
}

bool sim_hearth_lit(const sim_t *sim)
{
    return (sim->camp.state == (uint8_t)CAMP_DONE) && (sim->camp.hearth > 0u);
}

/* At the hearth: in or beside the finished camp. */
static int at_hearth(const sim_t *sim, int32_t tile)
{
    return (sim->camp.state == (uint8_t)CAMP_DONE) && (tile >= 0) &&
           (chebyshev(tile, sim->camp.centre) <= SIM_HEARTH_R);
}

/* THE LOOSE FIRE, AND THE ONE QUESTION THE NEEDS ASK.
 *
 * Everything below used to read `sim_hearth_lit(sim) && at_hearth(sim, tile)`,
 * which is "the camp is finished and its hearth burns". That conjunction was
 * the gate that had to go: there was no other way to be warm, no other way
 * to cook, and nothing a colony could DO about either before the camp stood.
 * It is one function now, and a fire on the ground satisfies it. */
static int at_loose_fire(const sim_t *sim, int32_t tile)
{
    return (sim->fire.fuel > 0u) && (sim->fire.tile >= 0) && (tile >= 0) &&
           (chebyshev(tile, sim->fire.tile) <= SIM_FIRE_R);
}

/* A STRANGER'S OWN FIRE. It warms the one who lit it and nobody
 * else: it is drawn and lights the night, but it is not the colony's until
 * the rally hands it over. */
static int own_fire_at(const sim_t *sim, int p, int32_t tile)
{
    const pawn_t *pw = &sim->pawn[p];

    return (pw->sfire_fuel > 0u) && (pw->sfire_tile >= 0) && (tile >= 0) &&
           (chebyshev(tile, pw->sfire_tile) <= SIM_FIRE_R);
}

/* The needs' one question, asked for a person: any colony fire, or their own. */
static int pawn_at_fire(const sim_t *sim, int p, int32_t tile)
{
    return sim_at_fire(sim, tile) || (own_fire_at(sim, p, tile) != 0);
}

bool sim_body_found(const sim_t *sim, int p)
{
    if ((p < 0) || (p >= SIM_MAX_PAWNS)) { return false; }
    return (sim->pawn[p].alive == 0u) && (sim->pawn[p].found != 0u);
}

int32_t sim_hearth_tile(const sim_t *sim)
{
    if ((sim->camp.state != (uint8_t)CAMP_DONE) || (sim->camp.centre < 0)) { return -1; }
    return sim->camp.centre + 1;
}

bool sim_fire_burns_on(const sim_t *sim, int32_t tile)
{
    int p;

    if (tile < 0) { return false; }
    if (sim_fire_tile(sim) == tile) { return true; }
    if (sim_hearth_lit(sim) && (sim_hearth_tile(sim) == tile)) { return true; }
    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim_stranger_fire(sim, p) == tile) { return true; }
    }
    return false;
}

int32_t sim_stranger_fire(const sim_t *sim, int p)
{
    if ((p < 0) || (p >= SIM_MAX_PAWNS) || (sim->pawn[p].sfire_fuel == 0u)) { return -1; }
    return sim->pawn[p].sfire_tile;
}

/* THE FIRE IS OUT, for one of two reasons, and the record keeps them apart.
 * `why` is SEV_FIRE_OUT (the wood ran out) or SEV_FIRE_DROWNED (the water got
 * to it); the chronicle type follows it. */
static void fire_out(sim_t *sim, uint8_t why)
{
    int32_t at = sim->fire.tile;
    uint8_t ev = (why == (uint8_t)SEV_FIRE_DROWNED)     ? (uint8_t)EV_FIRE_DROWNED
                 : (why == (uint8_t)SEV_STORM_FIRE_OUT) ? (uint8_t)EV_STORM_FIRE_OUT
                                                        : (uint8_t)EV_FIRE_OUT;

    sim->fire.fuel = 0u;
    sim->fire.tile = -1;
    if (sim->run_over != (uint8_t)SIM_RUN_ON) { return; }
    sim_tell(sim, why, -1, at, 0);
    sim_chron(sim, ev, -1, -1, at, 0);
}

bool sim_any_fire_lit(const sim_t *sim)
{
    return sim_hearth_lit(sim) || (sim->fire.fuel > 0u);
}

bool sim_at_fire(const sim_t *sim, int32_t tile)
{
    return (sim_hearth_lit(sim) && (at_hearth(sim, tile) != 0)) ||
           (at_loose_fire(sim, tile) != 0);
}

int32_t sim_fire_tile(const sim_t *sim)
{
    return (sim->fire.fuel > 0u) ? sim->fire.tile : -1;
}

/* Is `t` somebody else's place at a fire: another living pawn stands there,
 * is bound there on a need, or is walking there to sit. */
static int seat_taken(const sim_t *sim, int p, int t)
{
    int q;

    for (q = 0; q < sim->pawn_n; ++q) {
        const pawn_t *o = &sim->pawn[q];

        if ((q == p) || (o->alive == 0u))                     { continue; }
        if (o->tile == (int32_t)t)                            { return 1; }
        if ((o->need_act != (uint8_t)NEED_ACT_NONE) &&
            (o->need_tile == (int32_t)t))                     { return 1; }
        if ((o->path.len > 0) && (o->idle_dst == (int32_t)t)) { return 1; }
    }
    return 0;
}

/* WHERE TO SIT AT A FIRE: around it, never on it. People spread over the free
 * tiles of the innermost ring that has one, out to `rmax`, nearest `from`
 * first; with every tile taken they share the nearest on ring one. `hut` is
 * the camp, whose ring one is the hut round its hearth. Fixed scan order, so
 * ties break the same way on every machine. -1 when none can be reached. */
static int fire_seat(const sim_t *sim, const world_t *world, int p, int32_t fire,
                     int from, int rmax, int hut)
{
    int fc;
    int fr;
    int shared = -1;
    int shared_d = COST_MAX;
    int r;

    if ((fire < 0) || (fire >= (int32_t)WORLD_CELLS)) { return -1; }
    fc = (int)fire % WORLD_W;
    fr = (int)fire / WORLD_W;
    for (r = 1; r <= rmax; ++r) {
        int best = -1;
        int best_d = COST_MAX;
        int dr;

        for (dr = -r; dr <= r; ++dr) {
            int dc;

            for (dc = -r; dc <= r; ++dc) {
                int c  = fc + dc;
                int rr = fr + dr;
                int t;
                int d;

                if ((dc != -r) && (dc != r) && (dr != -r) && (dr != r))      { continue; }
                if ((c < 0) || (rr < 0) || (c >= WORLD_W) || (rr >= WORLD_H)) { continue; }
                t = world_idx(c, rr);
                if (!world_is_walkable(world, t))                             { continue; }
                if ((hut == 0) && (world_water_state(world, t) != WATER_DRY)) { continue; }
                if (!conn_reachable(from, t))                                 { continue; }
                d = manhattan_cost((int32_t)from, (int32_t)t);
                if ((r == 1) && (d < shared_d)) { shared = t; shared_d = d; }
                if ((d >= best_d) || seat_taken(sim, p, t))                   { continue; }
                best = t;
                best_d = d;
            }
        }
        if (best >= 0) { return best; }
    }
    return shared;
}

/* WHERE PAWN `p` WALKS TO BE AT A FIRE: a seat at the nearer of the camp's
 * hearth and the loose fire. -1 when neither burns or neither can be reached. */
static int nearest_fire_tile(const sim_t *sim, const world_t *world, int p)
{
    int from = (int)sim->pawn[p].tile;
    int best = -1;
    int best_d = COST_MAX;

    if (sim_hearth_lit(sim)) {
        best = fire_seat(sim, world, p, sim->camp.centre, from, 1, 1);
        if (best >= 0) { best_d = manhattan_cost((int32_t)from, (int32_t)best); }
    }
    if ((sim->fire.fuel > 0u) && (sim->fire.tile >= 0)) {
        int seat = fire_seat(sim, world, p, sim->fire.tile, from, SIM_FIRE_R, 0);

        if ((seat >= 0) && (manhattan_cost((int32_t)from, (int32_t)seat) < best_d)) {
            best = seat;
        }
    }
    return best;
}

/* HOW WARM A FIRE KEEPS `tile`, per day, for pawn `p`: full on the ring beside
 * the nearest fire that warms it, a SIM_WARM_R-th less each ring out, nothing
 * beyond. A stranger's own fire warms only the one who lit it. */
static uint32_t fire_warmth(const sim_t *sim, int p, int32_t tile)
{
    const pawn_t *pw = &sim->pawn[p];
    int           d  = SIM_WARM_R + 1;

    if (tile < 0) { return 0u; }
    if ((sim->fire.fuel > 0u) && (sim->fire.tile >= 0) &&
        (chebyshev(tile, sim->fire.tile) < d)) {
        d = chebyshev(tile, sim->fire.tile);
    }
    if (sim_hearth_lit(sim) && (sim->camp.centre >= 0) &&
        (chebyshev(tile, sim->camp.centre) < d)) {
        d = chebyshev(tile, sim->camp.centre);
    }
    if ((pw->sfire_fuel > 0u) && (pw->sfire_tile >= 0) &&
        (chebyshev(tile, pw->sfire_tile) < d)) {
        d = chebyshev(tile, pw->sfire_tile);
    }
    if (d > SIM_WARM_R) { return 0u; }
    if (d < 1)          { d = 1; }
    return (SIM_WARM_PER_DAY * (uint32_t)(SIM_WARM_R + 1 - d)) / (uint32_t)SIM_WARM_R;
}

/* ---- THE LOOSE FIRE IS KEPT BY THE COLONY ---------------------------------
 *
 * One colonist at a time fetches wood for it once it has burned below
 * SIM_FIRE_FEED_WOOD. Its load is its own: HAUL_FETCH_FIRE / HAUL_TO_FIRE are
 * counted in neither the camp's nor the pole's in-transit, so the build's
 * arithmetic cannot see it, and it lifts only what the fire lacks at that
 * moment -- anything left when it gets there (the leader fed it meanwhile)
 * goes to the stockpile like any other load. */

/* Whole wood the loose fire has room for now; 0 when it is out or full. */
static uint32_t fire_room_wood(const sim_t *sim)
{
    uint32_t cap = SIM_FIRE_MAX_WOOD * SIM_HEARTH_WOOD_TICKS;

    if ((sim->fire.fuel == 0u) || (sim->fire.tile < 0) ||
        ((uint32_t)sim->fire.fuel >= cap)) {
        return 0u;
    }
    return (cap - (uint32_t)sim->fire.fuel) / SIM_HEARTH_WOOD_TICKS;
}

/* Wood in hands on its way to the fire, not counting pawn `except`. */
static uint32_t fire_in_transit(const sim_t *sim, int except)
{
    uint32_t sum = 0u;
    int      q;

    for (q = 0; q < SIM_MAX_PAWNS; ++q) {
        const pawn_t *o = &sim->pawn[q];

        if ((q == except) || (o->alive == 0u))      { continue; }
        if (o->haul_state != (uint8_t)HAUL_TO_FIRE) { continue; }
        sum += (uint32_t)o->carry;
    }
    return sum;
}

/* What the fire still wants brought: its room, once it is below the line,
 * less what is already on its way. */
static uint32_t fire_outstanding(const sim_t *sim, int except)
{
    uint32_t want;
    uint32_t moving;

    if ((uint32_t)sim->fire.fuel >= (SIM_FIRE_FEED_WOOD * SIM_HEARTH_WOOD_TICKS)) { return 0u; }
    want   = fire_room_wood(sim);
    moving = fire_in_transit(sim, except);
    return (want > moving) ? (want - moving) : 0u;
}

/* Is anyone but `except` already fetching for, or carrying to, the fire. */
static int fire_feeder_busy(const sim_t *sim, int except)
{
    int q;

    for (q = 0; q < SIM_MAX_PAWNS; ++q) {
        const pawn_t *o = &sim->pawn[q];

        if ((q == except) || (o->alive == 0u)) { continue; }
        if ((o->haul_state == (uint8_t)HAUL_FETCH_FIRE) ||
            (o->haul_state == (uint8_t)HAUL_TO_FIRE)) {
            return 1;
        }
    }
    return 0;
}

/* The nearest wood a colonist may take for the fire: on a stockpile, or a dry
 * loose pile no hauler has claimed. -1 if none can be reached. */
static int fire_wood_source(const sim_t *sim, const world_t *world, int from)
{
    int best = -1;
    int best_d = COST_MAX;
    int idx;

    for (idx = 0; idx < WORLD_CELLS; ++idx) {
        int d;

        if (world_items(world, idx, ITEM_WOOD) == 0u)            { continue; }
        if (world_water_state(world, idx) != WATER_DRY)          { continue; }
        if ((world->desig[idx] != DESIG_STOCK) &&
            (!is_pile_of(world, idx, ITEM_WOOD) || pile_claimed(sim, idx))) {
            continue;
        }
        d = manhattan_cost((int32_t)from, (int32_t)idx);
        if ((d >= best_d) || !conn_reachable(from, idx))         { continue; }
        best = idx;
        best_d = d;
    }
    return best;
}

/* An idle colonist with empty hands takes the fire's errand if it wants wood,
 * nobody else has it, and both the wood and the fire can be walked to. No role
 * is asked for: a colony that has been given none must still keep its fire. */
static int try_feed_fire(sim_t *sim, const world_t *world, int p)
{
    pawn_t *pw = &sim->pawn[p];

    if ((pw->carry > 0u) || (fire_outstanding(sim, -1) == 0u))             { return 0; }
    if (fire_feeder_busy(sim, p))                                          { return 0; }
    if (fire_wood_source(sim, world, (int)pw->tile) < 0)                   { return 0; }
    if (fire_seat(sim, world, p, sim->fire.tile, (int)pw->tile, 1, 0) < 0) { return 0; }
    pw->haul_state = (uint8_t)HAUL_FETCH_FIRE;
    pw->path.len   = 0;
    pw->step       = 0;
    pw->idle_wait  = 0u;
    return 1;
}

/* The errand ends: wood still in hand goes to the stockpile as any load. */
static void fire_feed_end(pawn_t *pw)
{
    pw->haul_state = (uint8_t)((pw->carry > 0u) ? HAUL_TO_STOCK : HAUL_NONE);
    pw->path.len   = 0;
}

/* ONE TICK OF THE FIRE'S ERRAND: to the wood, lift what the fire lacks, to the
 * fire, and put it on from beside it -- arm's reach, as the leader does. */
static void fire_feed_step(sim_t *sim, world_t *world, int p, int *paths_this_tick)
{
    pawn_t *pw = &sim->pawn[p];
    int     dest;

    if (pw->haul_state == (uint8_t)HAUL_FETCH_FIRE) {
        uint32_t want = fire_outstanding(sim, p);

        if ((pw->carry > 0u) || (want == 0u)) { fire_feed_end(pw); return; }
        dest = fire_wood_source(sim, world, (int)pw->tile);
        if (dest < 0) { fire_feed_end(pw); return; }
        if ((int)pw->tile == dest) {
            uint8_t *layer = world_item_layer(world, ITEM_WOOD);
            uint32_t take  = (uint32_t)layer[dest];

            if (take > want)         { take = want; }
            if (take > SIM_HAUL_CAP) { take = SIM_HAUL_CAP; }
            layer[dest]    = (uint8_t)((uint32_t)layer[dest] - take);
            pw->carry      = (uint8_t)take;
            pw->carry_kind = (uint8_t)ITEM_WOOD;
            pw->haul_state = (uint8_t)HAUL_TO_FIRE;
            pw->path.len   = 0;
            sim->haul_pickups++;
            return;
        }
    } else {
        uint32_t room = fire_room_wood(sim);

        if ((pw->carry == 0u) || (pw->carry_kind != (uint8_t)ITEM_WOOD) || (room == 0u)) {
            fire_feed_end(pw);
            return;
        }
        if (chebyshev(pw->tile, sim->fire.tile) <= 1) {
            uint32_t put = ((uint32_t)pw->carry < room) ? (uint32_t)pw->carry : room;

            sim->fire.fuel = (uint16_t)((uint32_t)sim->fire.fuel + (put * SIM_HEARTH_WOOD_TICKS));
            sim->wood_to_hearth += put;
            pw->carry = (uint8_t)((uint32_t)pw->carry - put);
            fire_feed_end(pw);
            return;
        }
        dest = fire_seat(sim, world, p, sim->fire.tile, (int)pw->tile, 1, 0);
        if (dest < 0) { fire_feed_end(pw); return; }
    }
    if (pw->path.len == 0) {
        if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return; }
        if (!conn_reachable((int)pw->tile, dest)) { fire_feed_end(pw); return; }
        (*paths_this_tick)++;
        if (path_find(world, (int)pw->tile, dest, &pw->path)) {
            pw->step = 0;
        } else {
            fire_feed_end(pw);
        }
        return;
    }
    (void)advance_along_path(world, pw);
}

/* ======================================================================
 * NIGHT: THE LIGHT, THE TIERS AND THE DANGER.
 *
 * `sim.h` carries the shape of a night and every number. What is here is the
 * three questions the rest of the build asks: how dark is it where I am, may I
 * do this here at this hour, and what does it cost me to be out in it.
 * ====================================================================== */

uint32_t sim_day_tick(const sim_t *sim)
{
    return sim->tick % SIM_DAY_TICKS;
}

int sim_is_night(const sim_t *sim)
{
    uint32_t t = sim_day_tick(sim);

    return (t >= SIM_SUNSET_TICK) ? 1 : 0;
}

int sim_is_sleeping_hours(const sim_t *sim)
{
    uint32_t t = sim_day_tick(sim);

    return ((t >= SIM_SLEEP_TICK) && (t < SIM_WAKE_TICK)) ? 1 : 0;
}

int sim_is_cold_nadir(const sim_t *sim)
{
    uint32_t t = sim_day_tick(sim);

    return (t >= SIM_WAKE_TICK) ? 1 : 0;
}

/* ======================================================================
 * EXPOSURE: the site's climate, read at this hour.
 * ====================================================================== */

/* THE WEATHER SEAM. Cloud, rain and cold snaps move the felt temperature
 * here, in axis units, and everything below follows. Deliberately no wind:
 * nothing on the island can block it yet, and a windbreak is what would make
 * it a decision rather than a tax.
 * THE SEASON: the site's value is its yearly average, and the year
 * swings it colder and warmer by an amount its climate sets. */
static int weather_felt_offset(const sim_t *sim, const world_t *world)
{
    return sim_season_felt_on(sim_year_day(sim), site_climate_region(&world->site));
}

int sim_felt_temp(const sim_t *sim, const world_t *world)
{
    uint16_t b_lo;
    uint16_t b_hi;
    uint16_t t_lo;
    uint16_t t_hi;
    uint16_t p_lo;
    uint16_t p_hi;
    int      felt = (int)world->site.temperature;

    /* An arid site swings: dry, cloudless air lets the day's heat straight
     * back out after dark. Nowhere else does the swing flip which danger is
     * live, so nowhere else gets one (the cold nadir still applies). */
    if (site_climate_region(&world->site) == SITE_CLIMATE_ARID) {
        int swing;

        site_climate_box(SITE_CLIMATE_BOREAL, &b_lo, &b_hi, &p_lo, &p_hi);
        site_climate_box(SITE_CLIMATE_TROPICAL, &t_lo, &t_hi, &p_lo, &p_hi);
        swing = (SIM_ARID_HALF_SWING_C * ((int)t_lo - (int)b_hi)) / SIM_KOPPEN_SPAN_C;
        felt += (sim_is_night(sim) != 0) ? -swing : swing;
    }
    felt += weather_felt_offset(sim, world);
    if (felt < 0)                  { felt = 0; }
    if (felt > (int)SITE_AXIS_MAX) { felt = (int)SITE_AXIS_MAX; }
    return felt;
}

uint32_t sim_cold_16(const sim_t *sim, const world_t *world)
{
    int      felt;
    uint32_t c;

    if ((site_climate_region(&world->site) != SITE_CLIMATE_ARID) &&
        (world->site.temperature >= SIM_COLD_SITE_T)) { return 0u; }
    felt = sim_felt_temp(sim, world);
    if (felt >= SIM_COLD_CEIL_T) { return 0u; }
    c = (16u * (uint32_t)(SIM_COLD_CEIL_T - felt)) /
        (uint32_t)(SIM_COLD_CEIL_T - SITE_DEF_TEMP);
    return (c > SIM_COLD_MAX_16) ? SIM_COLD_MAX_16 : c;
}

int sim_heat_on(const sim_t *sim, const world_t *world)
{
    uint16_t t_lo;
    uint16_t t_hi;
    uint16_t p_lo;
    uint16_t              p_hi;
    site_climate_region_t c = site_climate_region(&world->site);

    /* Heat is the tropical and arid coasts' danger. A warm temperate summer
     * can now reach the cut; whether it brings the heat is undecided, so it
     * does not. */
    if ((c != SITE_CLIMATE_TROPICAL) && (c != SITE_CLIMATE_ARID)) { return 0; }
    if (sim_is_night(sim) != 0) { return 0; }
    site_climate_box(SITE_CLIMATE_TROPICAL, &t_lo, &t_hi, &p_lo, &p_hi);
    return (sim_felt_temp(sim, world) >= (int)t_lo) ? 1 : 0;
}

int sim_is_shaded(const sim_t *sim, const world_t *world, int32_t tile)
{
    int col;
    int row;
    int dc;
    int dr;

    if ((tile < 0) || (tile >= (int32_t)WORLD_CELLS)) { return 0; }
    if (at_hearth(sim, tile))                         { return 1; }
    col = (int)tile % WORLD_W;
    row = (int)tile / WORLD_W;
    for (dr = -1; dr <= 1; ++dr) {
        for (dc = -1; dc <= 1; ++dc) {
            int c = col + dc;
            int r = row + dr;

            if ((c < 0) || (r < 0) || (c >= WORLD_W) || (r >= WORLD_H)) { continue; }
            if (world->prop[world_idx(c, r)] == (uint8_t)PROP_TREE)     { return 1; }
        }
    }
    return 0;
}

uint32_t sim_thirst_16(const sim_t *sim, const world_t *world, int32_t tile)
{
    if (sim_heat_on(sim, world) == 0) { return 16u; }
    return 16u + ((sim_is_shaded(sim, world, tile) != 0) ? SIM_HEAT_SHADE_16
                                                          : SIM_HEAT_SUN_16);
}

/* WHERE AN IDLE COLONIST GOES TO GET OUT OF THE SUN: the nearest shaded, dry,
 * safe tile it can reach within SIM_SHADE_SEEK_R, scanned in a fixed order so
 * ties break the same way on every machine. -1 for none. */
static int nearest_shade_tile(const sim_t *sim, const world_t *world, int from)
{
    int col = from % WORLD_W;
    int row = from / WORLD_W;
    int best = -1;
    int best_d = COST_MAX;
    int dr;
    int dc;

    if (sim_is_shaded(sim, world, (int32_t)from)) { return from; }
    for (dr = -SIM_SHADE_SEEK_R; dr <= SIM_SHADE_SEEK_R; ++dr) {
        for (dc = -SIM_SHADE_SEEK_R; dc <= SIM_SHADE_SEEK_R; ++dc) {
            int c = col + dc;
            int r = row + dr;
            int t;
            int d;

            if ((c < 0) || (r < 0) || (c >= WORLD_W) || (r >= WORLD_H)) { continue; }
            t = world_idx(c, r);
            if (!world_is_walkable(world, t) ||
                (world_water_state(world, t) != WATER_DRY) ||
                !sim_is_shaded(sim, world, (int32_t)t))                 { continue; }
            d = manhattan_cost((int32_t)from, (int32_t)t);
            if ((d >= best_d) ||
                !sim_believed_safe(sim, world, (int32_t)t) ||
                !conn_reachable(from, t))                               { continue; }
            best = t;
            best_d = d;
        }
    }
    return best;
}

/* HOW FAR INTO THE DARK, in 1/256ths: 0 in daylight, 256 in the dead of it,
 * ramped across dusk and dawn so the picture does not switch. */
static uint32_t night_fraction(const sim_t *sim)
{
    uint32_t t = sim_day_tick(sim);

    if (t < SIM_SUNSET_TICK)                     { return 0u; }
    if (t < (SIM_SUNSET_TICK + SIM_TWILIGHT_TICKS)) {
        return ((t - SIM_SUNSET_TICK) * 256u) / SIM_TWILIGHT_TICKS;
    }
    if (t < (SIM_DAY_TICKS - SIM_TWILIGHT_TICKS)) { return 256u; }
    return ((SIM_DAY_TICKS - t) * 256u) / SIM_TWILIGHT_TICKS;
}

/* THE FIRE'S LIGHT, IN STEPS GIVEN BACK. It is a falloff and
 * not a circle because 19 lux at 40 cm and 3 lux at two metres is a six-fold loss
 * in one pace, so the light dies fast and the step count says so. A fire gives
 * everything back at its own tile and one step less each ring out. */
static unsigned fire_light_steps(const sim_t *sim, int32_t tile)
{
    int32_t at = -1;
    int     d;

    if (tile < 0) { return 0u; }
    if ((sim->fire.fuel > 0u) && (sim->fire.tile >= 0)) { at = sim->fire.tile; }
    if (sim_hearth_lit(sim) && (sim->camp.centre >= 0) &&
        ((at < 0) || (chebyshev(tile, sim->camp.centre) < chebyshev(tile, at)))) {
        at = sim->camp.centre;
    }
    /* A stranger's fire is a fire: it lights the night as the colony's does. */
    for (d = 0; d < sim->pawn_n; ++d) {
        int32_t sf = sim_stranger_fire(sim, d);

        if ((sf >= 0) && ((at < 0) || (chebyshev(tile, sf) < chebyshev(tile, at)))) {
            at = sf;
        }
    }
    if (at < 0) { return 0u; }
    d = chebyshev(tile, at);
    /* NEVER THE WHOLE WAY BACK TO DAYLIGHT. 19 lux at arm's length is about
     * 190 times a full moon and still 26-79 times SHORT of a workbench,
     * so a fire lights a patch of night -- it does not make a patch
     * of day, and the picture should not say it does. */
    if (d >= (int)SIM_NIGHT_STEPS) { return 0u; }
    return (unsigned)((int)SIM_NIGHT_STEPS - 1 - d);
}

unsigned sim_dark_at(const sim_t *sim, const world_t *world, int32_t tile)
{
    uint32_t frac = night_fraction(sim);
    uint32_t moon;
    uint32_t steps256;
    unsigned lit;
    unsigned dark;

    if (frac == 0u) { return 0u; }
    /* THE MOON GIVES BACK WHOLE STEPS, so a full-moon night is visibly a
     * different night from a dark one rather than a shade of it. */
    moon = (uint32_t)world_moon_light(world);
    steps256 = (uint32_t)SIM_NIGHT_STEPS * 256u;
    steps256 -= ((uint32_t)SIM_MOON_LIFT_STEPS * 256u * moon)
                / (uint32_t)WORLD_MOON_FULL;
    dark = (unsigned)(((steps256 * frac) / 256u + 128u) / 256u);
    lit  = fire_light_steps(sim, tile);
    if (lit >= dark) { return 0u; }
    return dark - lit;
}

/* WHICH TIER A KIND OF WORK IS IN, AND THE REASON IT IS CLOSED.
 *
 * The mapping from the light physics to the verbs this game has:
 *
 *   DIG     a clay bed is told from mud BY ITS COLOUR, and firelight at
 *           1800-1900 K has almost no blue in it.
 *   MINE    quarrying, BUILD and RAISE all need the whole worksite in view,
 *   BUILD   and 3 lux at two metres does not show one -- the fire also blocks
 *   RAISE   the view across itself.
 *   CHOP    an axe and a reed-knife are EDGES YOU WATCH MOVE, and firelight
 *   CUT     flickers at about 2.7 Hz.
 *
 * What is left -- RAKE, GATHER, HAUL, SUPPLY -- is gleaning and carrying:
 * work with a familiar thing in your hands or over ground you know. That is
 * tier A at the fire and tier B away from it, and it is exactly the list the
 * record supports (Timor-Leste gleaners by moonlight; mending and stores at
 * the hearth).
 *
 * THE FIT IS AN ARGUMENT, NOT A CITATION: the fireside-work record is
 * early-modern European households and the Inuit qulliq, not mobile foragers.
 * Three castaways with a permanent hearth are nearer a winter household than a
 * mobile camp. */
static night_work_t night_kind_closed(uint8_t kind)
{
    if (kind == (uint8_t)JOB_KIND_DIG)   { return NIGHT_WORK_NO_COLOUR; }
    if ((kind == (uint8_t)JOB_KIND_MINE) ||
        (kind == (uint8_t)JOB_KIND_BUILD) ||
        (kind == (uint8_t)JOB_KIND_RAISE)) { return NIGHT_WORK_NO_WORKSITE; }
    if ((kind == (uint8_t)JOB_KIND_CHOP) ||
        (kind == (uint8_t)JOB_KIND_CUT)) { return NIGHT_WORK_NO_EDGE; }
    return NIGHT_WORK_OPEN;
}

int sim_night_closed(night_work_t r)
{
    return (r >= NIGHT_WORK_NO_COLOUR) ? 1 : 0;
}

unsigned sim_night_rate_16(night_work_t r)
{
    if (r == NIGHT_WORK_FIRE) { return SIM_NIGHT_FIRE_RATE_16; }
    if (r == NIGHT_WORK_MOON) { return SIM_NIGHT_MOON_RATE_16; }
    return 16u;
}

/* IS THERE FIRELIGHT AT THIS TILE, for the night-work tiers:
 * the colony's own fire, or a stranger's -- drawn and lit the same as the
 * colony's (`fire_light_steps` already counts it for the picture), so the
 * work rule must count it too, or the two disagree at a stranger's camp. */
static int night_fire_at(const sim_t *sim, int32_t tile)
{
    int p;

    if (sim_at_fire(sim, tile)) { return 1; }
    for (p = 0; p < sim->pawn_n; ++p) {
        if (own_fire_at(sim, p, tile) != 0) { return 1; }
    }
    return 0;
}

/* What the light at this tile allows work the kind does not close. */
static night_work_t night_light_at(const sim_t *sim, const world_t *world,
                                   int32_t tile)
{
    /* AT THE FIRE IS ITS OWN TIER, and it is the fire's reach that says so --
     * the same SIM_FIRE_R every other fireside question uses. */
    if ((tile >= 0) && night_fire_at(sim, tile)) { return NIGHT_WORK_FIRE; }
    /* AWAY FROM IT, GROUND NOBODY HAS SEEN IS CLOSED. The fourth reason:
     * travel over ground the colony does not know. By day the leader can look
     * at it; in the dark he cannot, and neither can they. */
    if ((tile >= 0) && !vis_seen(world->vis, (int)tile, TW_VIEWER_COLONY)) {
        return NIGHT_WORK_UNKNOWN_GROUND;
    }
    /* AND THE MOON IS THE GATE. */
    if (world_moon_light(world) < (unsigned)SIM_MOON_WORK_MIN) {
        return NIGHT_WORK_NO_MOON;
    }
    return NIGHT_WORK_MOON;
}

night_work_t sim_night_work(const sim_t *sim, const world_t *world,
                            uint8_t kind, int32_t tile)
{
    night_work_t closed;

    if (sim_is_night(sim) == 0)              { return NIGHT_WORK_OPEN; }
    closed = night_kind_closed(kind);
    if (closed != NIGHT_WORK_OPEN)           { return closed; }
    return night_light_at(sim, world, tile);
}

/* THE LEADER MAY DO THE WORK THE LIGHT WILL NOT CARRY. The kind no
 * longer closes it for him, and away from the fire he pays the night's slip
 * like any other work out there. Unseen ground and a moonless night away from
 * the fire still refuse him, as they refuse him a rake. The colony keeps every
 * refusal it had.
 *
 * A KIND THE LIGHT WOULD CLOSE GOES AT THE MOONLIT RATE EVEN BESIDE
 * A FIRE: firelight won't carry an edge or a worksite, so it is no
 * better than the moon for these. Work the fire does carry keeps its rate. */
night_work_t sim_leader_night_work(const sim_t *sim, const world_t *world,
                                   uint8_t kind, int32_t tile)
{
    night_work_t light;

    if (sim_is_night(sim) == 0) { return NIGHT_WORK_OPEN; }
    light = night_light_at(sim, world, tile);
    if ((light == NIGHT_WORK_FIRE) &&
        (night_kind_closed(kind) != NIGHT_WORK_OPEN)) { return NIGHT_WORK_MOON; }
    /* WITH NO FIRE ANYWHERE HE CAN STILL FELL A TREE HE HAS HIS HAND ON, moon
     * or none: it is the only way out of a first night without wood. */
    if ((light == NIGHT_WORK_NO_MOON) && (kind == (uint8_t)JOB_KIND_CHOP) &&
        !sim_any_fire_lit(sim)) { return NIGHT_WORK_MOON; }
    return light;
}

night_work_t sim_night_colony_work(const sim_t *sim, const world_t *world,
                                   uint8_t kind, int32_t tile)
{
    night_work_t r = sim_night_work(sim, world, kind, tile);
    int32_t      fire;

    if (r != NIGHT_WORK_MOON)    { return r; }
    if (night_company(sim) == 0) { return NIGHT_WORK_ALONE; }
    fire = sim_fire_tile(sim);
    if ((fire < 0) && sim_hearth_lit(sim)) { fire = sim->camp.centre; }
    if ((fire >= 0) && (tile >= 0) &&
        (chebyshev(tile, fire) > SIM_NIGHT_REACH)) { return NIGHT_WORK_TOO_FAR; }
    return r;
}

/* THE TIDE COMING IN BEHIND YOU, IN THE DARK. Three of night's four hazards
 * are documented: gleaners are injured slipping on wet rock and cut on coral;
 * a sea cannot be read at distance without light, which is the one hazard
 * genuinely worse after dark because its information is visual; and the
 * temperature nadir is measured. THE FOURTH IS A DESIGN CHOICE AND NO SOURCE
 * SUPPORTS IT. No forager record documents fear of tidal cut-off, and
 * archaeology cannot resolve gathering to a time of day. The sea can kill you
 * in the dark, and it is in the game because the island already has a sea, not
 * because anybody measured one.
 *
 * SO IT IS DECLARED-AS-CHOSEN AND CARRIES ITS FALSIFIER: if a colony
 * that works the flats on a moonless night is drowned NO MORE OFTEN than one
 * that works them at noon, this rule is doing nothing and should go; if the
 * only way to survive a night is never to leave the fire, it has eaten the
 * player's option to keep working and should shrink.
 *
 * HOW IT WORKS: away from the fire in the dark, a pawn does not see the water
 * coming. The way-home shout still fires -- that warning is what makes this
 * fair -- but the pawn's OWN notice of water at its feet is
 * suppressed, so it learns from the shout or from the wet. Returns 1 when this
 * pawn is blind to the water right now. */
static int sim_night_blind(const sim_t *sim, const world_t *world, int p)
{
    int32_t at = sim->pawn[p].tile;

    if (sim_is_night(sim) == 0)    { return 0; }
    if (at < 0)                    { return 0; }
    if (sim_at_fire(sim, at))      { return 0; }
    /* Someone seasoned on these flats knows how this tide comes in. */
    if (flats_step(sim, p) >= SIM_PRAC_READS_TIDE) { return 0; }
    /* A lit night is not a blind one: the moon that opens the work is the
     * moon that lets you see the water, which is what makes the DARK spring
     * night the worst night in the game rather than every night. */
    return (world_moon_light(world) < (unsigned)SIM_MOON_WORK_MIN) ? 1 : 0;
}

/* HAS THE COLONY ENOUGH PEOPLE FREE TO SEND ANYBODY OUT? Grantham's
 * gleaners are reluctant to glean alone, so at night the colony either
 * sends SIM_NIGHT_COMPANY_N or it sends nobody. At three pawns that is half of
 * them, which is the decision rather than a number the player cannot see. */
static int night_company(const sim_t *sim)
{
    int n = 0;
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim->pawn[p].alive == 0u)  { continue; }
        if (sim->pawn[p].joined == 0u) { continue; }
        if (p == sim->leader)          { continue; }
        n++;
    }
    return (n >= SIM_NIGHT_COMPANY_N) ? 1 : 0;
}

/* Is a companion near enough to halve the risk? */
static int night_has_company(const sim_t *sim, int p)
{
    int32_t at = sim->pawn[p].tile;
    int     q;

    if (at < 0) { return 0; }
    for (q = 0; q < sim->pawn_n; ++q) {
        if (q == p)                      { continue; }
        if (sim->pawn[q].alive == 0u)    { continue; }
        if (sim->pawn[q].tile < 0)       { continue; }
        if (chebyshev(at, sim->pawn[q].tile) <= SIM_NIGHT_COMPANY_R) { return 1; }
    }
    return 0;
}

/* ======================================================================
 * THE EVENING AT THE FIRE, AND STABLE.
 * ====================================================================== */

/* A unit's ticks fit the pawn's `work` byte. */
enum {
    FIRESIDE_UNIT_FITS = 1 / (int)((((SIM_READY_FOOD_SAVE * 16u) / SIM_NIGHT_FIRE_RATE_16) < 255u) &&
                                   (((SIM_PREP_BUILD_SAVE * 16u) / SIM_NIGHT_FIRE_RATE_16) < 255u))
};

int sim_is_fireside_hours(const sim_t *sim)
{
    return ((sim_is_night(sim) != 0) && (sim_is_sleeping_hours(sim) == 0)) ? 1 : 0;
}

int sim_pawn_fireside(const sim_t *sim, int p)
{
    if ((p < 0) || (p >= SIM_MAX_PAWNS)) { return FIRESIDE_NONE; }
    return (int)sim->pawn[p].fside;
}

bool sim_colony_stable(const sim_t *sim)
{
    return sim->stable_run >= (uint8_t)SIM_STABLE_HOLD;
}

unsigned sim_stable_run(const sim_t *sim)
{
    return (unsigned)sim->stable_run;
}

static uint32_t colony_mouths(const sim_t *sim)
{
    uint32_t n = 0u;
    int      p;

    for (p = 0; p < sim->pawn_n; ++p) {
        if ((sim->pawn[p].alive != 0u) && (sim->pawn[p].joined != 0u)) { n++; }
    }
    return n;
}

static uint32_t colony_food(const sim_t *sim, const world_t *world)
{
    return sim_colony_stock(sim, world, ITEM_COCKLES) +
           sim_colony_stock(sim, world, ITEM_SAMPHIRE);
}

uint32_t sim_colony_food(const sim_t *sim, const world_t *world)
{
    return colony_food(sim, world);
}

uint32_t sim_colony_mouths(const sim_t *sim)
{
    return colony_mouths(sim);
}

uint32_t sim_colony_food_days(const sim_t *sim, const world_t *world)
{
    uint32_t daily = colony_mouths(sim) * SIM_FOOD_PER_DAY;

    if (daily == 0u) { return UINT32_MAX; }
    return colony_food(sim, world) / daily;
}

/* The fire a tile is at: the loose one, else the camp's hearth. */
static int32_t fire_here(const sim_t *sim, int32_t tile)
{
    return (at_loose_fire(sim, tile) != 0) ? sim->fire.tile : sim->camp.centre;
}

/* One item on the stockpile within SIM_FIRESIDE_REACH of the fire. */
static uint32_t stock_near(const world_t *world, int32_t fire, int item)
{
    int      col = (int)fire % WORLD_W;
    int      row = (int)fire / WORLD_W;
    uint32_t n = 0u;
    int      dr;

    for (dr = -SIM_FIRESIDE_REACH; dr <= SIM_FIRESIDE_REACH; ++dr) {
        int dc;

        for (dc = -SIM_FIRESIDE_REACH; dc <= SIM_FIRESIDE_REACH; ++dc) {
            int c = col + dc;
            int r = row + dr;
            int t;

            if ((c < 0) || (c >= WORLD_W) || (r < 0) || (r >= WORLD_H)) { continue; }
            t = world_idx(c, r);
            if (world->desig[t] != DESIG_STOCK) { continue; }
            n += world_items(world, t, item);
        }
    }
    return n;
}

/* Food on the stockpile within SIM_FIRESIDE_REACH of the fire. */
static uint32_t food_near(const world_t *world, int32_t fire)
{
    return stock_near(world, fire, ITEM_COCKLES) + stock_near(world, fire, ITEM_SAMPHIRE);
}

/* HOW MANY UNITS OF THIS WORK TOMORROW CAN USE, from this fire. Food: a day's
 * eating for everyone, of what is stocked to hand. Reed and clay: what has been
 * delivered to a camp still waiting to be built, if it stands to hand, or
 * before any camp, what is stocked to hand for one. */
static uint32_t fireside_cap(const sim_t *sim, const world_t *world, int kind,
                             int32_t fire)
{
    if (kind == FIRESIDE_FOOD) {
        uint32_t want = colony_mouths(sim) * SIM_FOOD_PER_DAY;
        uint32_t near = food_near(world, fire);

        return (near < want) ? near : want;
    }
    /* BEFORE ANY CAMP IS PLACED, the reed and clay stocked to hand
     * at the loose fire, up to what a camp will take. The readied count is
     * kept on the stock itself (sim->ready, clamped to what the colony still
     * holds) and goes to the camp with it when one is placed. */
    if (sim->camp.state == (uint8_t)CAMP_NONE) {
        int      item = (kind == FIRESIDE_REED) ? ITEM_REED : ITEM_CLAY;
        uint32_t want = (uint32_t)sim_camp_need(sim, item);
        uint32_t near = stock_near(world, fire, item);

        return (near < want) ? near : want;
    }
    if (!sim_camp_building(sim))                                   { return 0u; }
    if (chebyshev(sim->camp.centre, fire) > SIM_FIRESIDE_REACH)    { return 0u; }
    return (uint32_t)sim->camp.have[(kind == FIRESIDE_REED) ? ITEM_REED : ITEM_CLAY];
}

/* Readied reed and clay with no camp yet can never outrun the stock
 * they were readied from. */
static void ready_clamp_stock(sim_t *sim, const world_t *world)
{
    int k;

    if (sim->camp.state != (uint8_t)CAMP_NONE) { return; }
    for (k = FIRESIDE_REED; k <= FIRESIDE_CLAY; ++k) {
        uint32_t have = sim_colony_stock(sim, world,
                                         (k == FIRESIDE_REED) ? ITEM_REED : ITEM_CLAY);

        if ((uint32_t)sim->ready[k] > have) { sim->ready[k] = (uint8_t)have; }
    }
}

/* Is there a unit of this left for pawn `p` -- not readied, and not already
 * in somebody else's hands? */
static int fireside_room(const sim_t *sim, const world_t *world, int kind,
                         int32_t fire, int p)
{
    uint32_t taken = (uint32_t)sim->ready[kind];
    int      q;

    for (q = 0; q < sim->pawn_n; ++q) {
        if ((q != p) && (sim->pawn[q].alive != 0u) &&
            (sim->pawn[q].fside == (uint8_t)kind)) { taken++; }
    }
    return (fireside_cap(sim, world, kind, fire) > taken) ? 1 : 0;
}

/* Ticks at the fire to ready one unit: the daylight ticks it saves, at the
 * fire's rate. */
static uint32_t fireside_unit_ticks(int kind)
{
    uint32_t save = (kind == FIRESIDE_FOOD) ? SIM_READY_FOOD_SAVE : SIM_PREP_BUILD_SAVE;

    return ((save * 16u) + SIM_NIGHT_FIRE_RATE_16 - 1u) / SIM_NIGHT_FIRE_RATE_16;
}

/* ONE TICK OF THE EVENING'S WORK. A colonist with nothing else to do, AT a
 * fire in the awake dark, readies what tomorrow will use: the unit in hand if
 * there is still room for it, else the first of food, reed, clay that has
 * room. Returns 1 if the tick was spent so, 0 to let the pawn idle. */
static int fireside_step(sim_t *sim, world_t *world, int p, uint8_t was)
{
    pawn_t *pw = &sim->pawn[p];
    int32_t fire;
    int     kind = (int)was;

    if (sim_is_fireside_hours(sim) == 0)                    { return 0; }
    if (pw->tile < 0)                                       { return 0; }
    if (!sim_at_fire(sim, pw->tile)) {
        /* NOT AT IT YET: if the nearest fire has work waiting, the evening's
         * drift to it (idle_step) is taken now rather than at the next
         * repick, which can be most of the evening away. Nothing else moves:
         * the walk is the drift's own. */
        int dst = nearest_fire_tile(sim, world, p);
        int k;

        if (dst < 0) { return 0; }
        if ((pw->idle_dst == (int32_t)dst) && (pw->path.len > 0)) { return 0; }
        fire = fire_here(sim, (int32_t)dst);
        for (k = FIRESIDE_FOOD; k < FIRESIDE_KINDS; ++k) {
            if (fireside_room(sim, world, k, fire, p) != 0) { pw->idle_wait = 0u; break; }
        }
        return 0;
    }
    fire = fire_here(sim, pw->tile);
    if ((kind != FIRESIDE_NONE) && (fireside_room(sim, world, kind, fire, p) == 0)) {
        kind = FIRESIDE_NONE;
    }
    if (kind == FIRESIDE_NONE) {
        int k;

        pw->work = 0u;
        for (k = FIRESIDE_FOOD; k < FIRESIDE_KINDS; ++k) {
            if (fireside_room(sim, world, k, fire, p) != 0) { kind = k; break; }
        }
        if (kind == FIRESIDE_NONE) { return 0; }
    }
    pw->fside    = (uint8_t)kind;
    pw->path.len = 0;
    pw->work     = (uint8_t)(pw->work + 1u);
    sim->fireside_ticks++;
    if ((uint32_t)pw->work >= fireside_unit_ticks(kind)) {
        pw->work = 0u;
        if (sim->ready[kind] < 255u) { sim->ready[kind]++; }
        sim->fireside_units[kind]++;
        if (kind == FIRESIDE_FOOD) {
            uint32_t food = colony_food(sim, world);

            if ((uint32_t)sim->ready[kind] > food) { sim->ready[kind] = (uint8_t)food; }
        } else {
            ready_clamp_stock(sim, world);
        }
    }
    return 1;
}

/* ONCE AN EVENING, AS THE COLONY LIES DOWN: did the three stable-sleep
 * conditions hold? At sunset each pawn's night of sleep is filed as last
 * night's. */
/* AN EXPLORE ORDER IS FOR THE DAY. Left standing, it sent whoever ran out of
 * work days later off across the island alone. */
static void explore_ends_today(sim_t *sim)
{
    int p;

    if (sim->explore == 0u) { return; }
    sim->explore = 0u;
    for (p = 0; p < sim->pawn_n; ++p) {
        pawn_t *pw = &sim->pawn[p];

        pw->explore_state = (uint8_t)EXPLORE_NONE;
        pw->idle_wait     = 0u;
        if ((pw->alive != 0u) && (pw->joined != 0u) && (p != sim->leader) && (pw->job < 0) &&
            (pw->homeward == 0u) && (pw->haul_state == (uint8_t)HAUL_NONE) &&
            (pw->need_act == (uint8_t)NEED_ACT_NONE)) {
            pw->path.len = 0;
            pw->step     = 0;
        }
    }
}

/* Whoever is still far from camp: nobody heard them, but anybody can count. */
static void not_back(sim_t *sim)
{
    int32_t base = colony_base(sim);
    int     out[SIM_MAX_PAWNS];
    int     n = 0;
    int     p;

    if ((base < 0) || (sim->leader < 0)) { return; }
    for (p = 0; p < sim->pawn_n; ++p) {
        const pawn_t *pw = &sim->pawn[p];

        if ((pw->alive == 0u) || (pw->joined == 0u) || (p == sim->leader)) { continue; }
        if (chebyshev(pw->tile, base) <= SIM_NOT_BACK_R)                   { continue; }
        if (chebyshev(pw->tile, sim->pawn[sim->leader].tile) <= SIM_NOT_BACK_R) { continue; }
        out[n++] = p;
    }
    /* One line for them all: `other` is how many more there are. */
    for (p = 0; p < n; ++p) {
        sim_tell(sim, (uint8_t)SEV_NOT_BACK, out[p], sim->pawn[out[p]].tile,
                 (p == 0) ? (int16_t)(n - 1) : (int16_t)-1);
    }
}

static void evening_tick(sim_t *sim, world_t *world)
{
    uint32_t t = sim_day_tick(sim);
    uint32_t mouths;
    uint32_t food;
    int      fire_ok;
    int      food_ok;
    int      sleep_ok = 1;
    int      p;

    if ((t == (SIM_SUNSET_TICK + SIM_NOT_BACK_AFTER)) || (t == SIM_WAKE_TICK)) { not_back(sim); }
    if (t == SIM_SUNSET_TICK) {
        for (p = 0; p < SIM_MAX_PAWNS; ++p) {
            sim->pawn[p].slept_last = sim->pawn[p].slept_now;
            sim->pawn[p].slept_now  = 0u;
        }
        explore_ends_today(sim);
        return;
    }
    if (t == SIM_WAKE_TICK) {
        /* AND WAKING AT THE BLOCK'S END. `need_at` holds a colonist
         * or a stranger asleep through the whole block regardless of how
         * rested it is; this is what lets go of them there rather than
         * however far short of SATED an open-ground night left them. The
         * leader's own sleep is untouched -- it was never held by the
         * block in the first place. */
        for (p = 0; p < sim->pawn_n; ++p) {
            pawn_t *pw = &sim->pawn[p];

            if ((pw->alive == 0u) || (p == sim->leader)) { continue; }
            if (pw->need_act == (uint8_t)NEED_ACT_SLEEP) { need_done(pw); }
        }
        return;
    }
    if (t != SIM_SLEEP_TICK) { return; }
    /* THE BLOCK HOLDS A SLEEPER DOWN TILL WAKING, so one already asleep as it
     * opens (an early night, a nap run long) is checked as if turning in now:
     * under SEEK with water it can reach, it gets up and drinks, and lies
     * back down once sated (need_step's turn-in). */
    for (p = 0; p < sim->pawn_n; ++p) {
        pawn_t *pw = &sim->pawn[p];
        int32_t seep;

        if ((pw->alive == 0u) || (pw->need_act != (uint8_t)NEED_ACT_SLEEP)) { continue; }
        seep = bed_water(sim, world, p);
        if (seep < 0) { continue; }
        pw->need_act   = (uint8_t)NEED_ACT_DRINK;
        pw->need_tile  = seep;
        pw->need_timer = 0u;
        pw->path.len   = 0;
        pw->step       = 0;
    }
    mouths = colony_mouths(sim);
    for (p = 0; p < sim->pawn_n; ++p) {
        const pawn_t *pw = &sim->pawn[p];

        if ((pw->alive == 0u) || (pw->joined == 0u)) { continue; }
        if (pw->slept_last != (uint8_t)SLEPT_WARM)    { sleep_ok = 0; }
    }
    food = colony_food(sim, world);
    /* The readied counts can never outrun what they were readied from. */
    if ((uint32_t)sim->ready[FIRESIDE_FOOD] > food) { sim->ready[FIRESIDE_FOOD] = (uint8_t)food; }
    /* Reed and clay readied before a camp is placed are kept for it; once
     * one stands, only its windbreak is left to weave and daub. */
    if ((sim->camp.state == (uint8_t)CAMP_DONE) && !sim_camp_building(sim)) {
        sim->ready[FIRESIDE_REED] = 0u;
        sim->ready[FIRESIDE_CLAY] = 0u;
    }
    ready_clamp_stock(sim, world);
    fire_ok = sim_any_fire_lit(sim) ? 1 : 0;
    food_ok = ((mouths > 0u) && (food >= (mouths * SIM_FOOD_PER_DAY))) ? 1 : 0;
    if (mouths == 0u) { sleep_ok = 0; }
    sim->evening_checks++;
    if (fire_ok == 0)  { sim->evening_fail_fire++; }
    if (food_ok == 0)  { sim->evening_fail_food++; }
    if (sleep_ok == 0) { sim->evening_fail_sleep++; }
    if ((fire_ok != 0) && (food_ok != 0) && (sleep_ok != 0)) {
        if (sim->stable_run < 255u) { sim->stable_run++; }
    } else {
        sim->stable_run = 0u;
    }
    if (sim->stable_run < (uint8_t)SIM_STABLE_HOLD) { return; }
    sim->stable_evenings++;
    if (sim->stable_reached != 0u) { return; }
    sim->stable_reached    = 1u;
    sim->stable_first_tick = sim->tick;
    {
        int32_t at = sim_fire_tile(sim);

        if ((at < 0) && sim_hearth_lit(sim)) { at = sim->camp.centre; }
        sim_chron(sim, (uint8_t)EV_COLONY_STABLE, sim->leader, -1, at,
                  (int16_t)sim->stable_run);
    }
}

/* ---- FRESH WATER ------------------------------------------- */

bool sim_seep_drinkable(const world_t *world, int k)
{
    if ((k < 0) || (k >= (int)world->seep_n))              { return false; }
    if (world->seep_spoil[k] != 0u)                        { return false; }
    /* The sea standing on it now is spoiled now, before any tide has counted:
     * the countdown starts at the high water, and a colonist walking into the
     * flood to drink would otherwise get a mouthful of it. */
    return world_water_depth(world, (int)world->seep[k]) == 0u;
}

bool sim_seep_here(const world_t *world, int32_t tile)
{
    /* The list is at most WORLD_MAX_SEEPS long, so this is a walk over
     * sixteen and not a lookup. `worldgen.h` owns the walk because it owns the
     * list's shape; declaring it here would be a second description. */
    int k = worldgen_seep_at(world, (int)tile);

    return (k >= 0) && sim_seep_drinkable(world, k);
}

/* A drinkable seep at `at` or in the ring around it (arm's reach), or
 * -1. ONE RULE FOR BOTH: the colonist who walked onto the seep and the leader
 * standing beside the one he faces are both AT the water, and a second rule
 * for the second case is how the two go out of step. */
static int seep_in_arm(const world_t *world, int32_t at)
{
    int col = (int)at % WORLD_W;
    int row = (int)at / WORLD_W;
    int dr;

    for (dr = -1; dr <= 1; ++dr) {
        int dc;

        for (dc = -1; dc <= 1; ++dc) {
            int c = col + dc;
            int r = row + dr;

            if ((c < 0) || (c >= WORLD_W) || (r < 0) || (r >= WORLD_H)) { continue; }
            if (sim_seep_here(world, (int32_t)world_idx(c, r))) { return world_idx(c, r); }
        }
    }
    return -1;
}

int sim_leader_water(const sim_t *sim, const world_t *world)
{
    int col;
    int row;
    int k;

    if ((sim->leader < 0) || (sim->pawn[sim->leader].alive == 0u)) { return 0; }
    if (seep_in_arm(world, sim->pawn[sim->leader].tile) >= 0) { return 1; }
    col = (int)sim->pawn[sim->leader].tile % WORLD_W;
    row = (int)sim->pawn[sim->leader].tile / WORLD_W;
    for (k = 0; k < (int)world->seep_n; ++k) {
        int dc = ((int)world->seep[k] % WORLD_W) - col;
        int dr = ((int)world->seep[k] / WORLD_W) - row;

        if ((dc >= -1) && (dc <= 1) && (dr >= -1) && (dr <= 1)) { return -1; }
    }
    return 0;
}

int sim_nearest_seep(const world_t *world, int from)
{
    int best = -1;
    int best_d = COST_MAX;
    int k;

    for (k = 0; k < (int)world->seep_n; ++k) {
        int t = (int)world->seep[k];
        int d;

        if (!sim_seep_drinkable(world, k))     { continue; }
        if (!world_is_walkable(world, t))      { continue; }
        if (!conn_reachable(from, t))          { continue; }
        d = manhattan_cost((int32_t)from, (int32_t)t);
        if (d < best_d) { best_d = d; best = t; }
    }
    return best;
}

/* THE SEA TOUCHING A SEEP, SAMPLED EVERY TICK, NOT ONLY AT THE TURN.
 * The front that floods a tile takes ticks to cross the ground
 * (`TIDE_EDGE_TICKS`, tide.h) and the ebb that follows is unpaced and instant
 * (tide.c: `step_waterline`), so a seep just inside a spring tide's reach can
 * be dry at the exact tick `world->tide.dir` turns and wet on ticks either
 * side of it. Called every tick from `tide_events`, fall or no fall, so
 * nothing has to sample faster than this to catch the touch. */
static void seeps_touch_tick(world_t *world, int blowing)
{
    int k;

    for (k = 0; k < (int)world->seep_n; ++k) {
        if (world_water_depth(world, (int)world->seep[k]) != 0u) {
            world->seep_touched[k] = 1u;
        } else if ((blowing == 0) &&
                   (world_band(world, (int)world->seep[k]) >= (uint16_t)world->site.tide_bands)) {
            /* ONLY A STORM REACHES THIS ONE, and a storm brings a night of
             * rain: it runs clean again as the wind drops. Salt for two tides
             * more, it outlasted everyone's thirst. */
            world->seep_touched[k] = 0u;
            world->seep_spoil[k]   = 0u;
        }
    }
}

/* THE SPRING TIDE SPOILS WHAT IT REACHES, counted at each high water so the
 * unit is TIDES and not ticks -- the same clock the pit silting and the strand
 * are counted on, because it is the same event doing the work.
 *
 * SPOILS ON A TOUCH ANYWHERE IN THE TIDE JUST PASSED, not only the
 * sea standing on the seep at this exact tick -- `seeps_touch_tick` has
 * already sampled every tick since the last turn, including this one, so the
 * OR below only widens what an instant-only check would have missed. The
 * accumulator is consumed and cleared here whether or not it fired, so the
 * next tide starts counting from nothing. */
static void seeps_at_high_water(world_t *world)
{
    int k;

    for (k = 0; k < (int)world->seep_n; ++k) {
        int touched = (world->seep_touched[k] != 0u) ||
                      (world_water_depth(world, (int)world->seep[k]) != 0u);

        if (touched) {
            world->seep_spoil[k] = (uint8_t)SIM_SEEP_CLEAR_TIDES;
        } else if (world->seep_spoil[k] > 0u) {
            world->seep_spoil[k]--;
        }
        world->seep_touched[k] = 0u;
    }
}

static int food_on(const world_t *world, int idx)
{
    return (world_items(world, idx, ITEM_COCKLES) != 0u) ||
           (world_items(world, idx, ITEM_SAMPHIRE) != 0u);
}

/* Food the colony keeps: stockpile tiles holding food that `from` can walk
 * to, nearest the camp (or `from`, with no camp) first. -1 if none. */
static int stock_food(const sim_t *sim, const world_t *world, int from)
{
    int best = -1;
    int best_d = COST_MAX;
    int idx;

    for (idx = 0; idx < WORLD_CELLS; ++idx) {
        int d;

        if (world->desig[idx] != DESIG_STOCK)   { continue; }
        if (!food_on(world, idx))               { continue; }
        if (!conn_reachable(from, idx))         { continue; }
        d = manhattan_cost((sim->camp.centre >= 0) ? sim->camp.centre : (int32_t)from,
                           (int32_t)idx);
        if (d < best_d) { best_d = d; best = idx; }
    }
    return best;
}

/* The nearest dry pile with food on it, stocked or loose, that `from` can
 * walk to. -1 if none. */
static int food_pile(const world_t *world, int from)
{
    int best = -1;
    int best_d = COST_MAX;
    int idx;

    for (idx = 0; idx < WORLD_CELLS; ++idx) {
        int d;

        if (!food_on(world, idx))                              { continue; }
        if (world_water_state(world, idx) != WATER_DRY)        { continue; }
        if (!conn_reachable(from, idx))                        { continue; }
        d = manhattan_cost((int32_t)from, (int32_t)idx);
        if (d < best_d) { best_d = d; best = idx; }
    }
    return best;
}

/* Food within arm's reach of `tile`: the tile, then N, E, S, W, then the
 * corners. -1 if none. */
static int food_at_hand(const world_t *world, int32_t tile)
{
    static const int DC[9] = { 0, 0, 1, 0, -1, -1, 1, 1, -1 };
    static const int DR[9] = { 0, -1, 0, 1, 0, -1, -1, 1, 1 };
    int col = (int)tile % WORLD_W;
    int row = (int)tile / WORLD_W;
    int k;

    for (k = 0; k < 9; ++k) {
        int c = col + DC[k];
        int r = row + DR[k];
        int t;

        if ((c < 0) || (c >= WORLD_W) || (r < 0) || (r >= WORLD_H)) { continue; }
        t = world_idx(c, r);
        if (food_on(world, t) && (world_water_state(world, t) == WATER_DRY)) { return t; }
    }
    return -1;
}

/* Standing at the stockpile: on or beside a stockpile tile. The stockpile is
 * one store, so its food is to hand from any of its tiles. */
static int at_stockpile(const world_t *world, int32_t tile)
{
    int col = (int)tile % WORLD_W;
    int row = (int)tile / WORLD_W;
    int dr;

    for (dr = -1; dr <= 1; ++dr) {
        int dc;

        for (dc = -1; dc <= 1; ++dc) {
            int c = col + dc;
            int r = row + dr;

            if ((c < 0) || (c >= WORLD_W) || (r < 0) || (r >= WORLD_H)) { continue; }
            if (world->desig[world_idx(c, r)] == DESIG_STOCK) { return 1; }
        }
    }
    return 0;
}

static int carries_food(const pawn_t *pw)
{
    return (pw->carry > 0u) && ITEM_IS_FOOD((int)pw->carry_kind);
}

int sim_nearest_food(const sim_t *sim, const world_t *world, int from)
{
    int stock = stock_food(sim, world, from);
    int loose = food_pile(world, from);

    if (stock < 0) { return loose; }
    if (loose < 0) { return stock; }
    return (manhattan_cost((int32_t)from, (int32_t)stock) <=
            manhattan_cost((int32_t)from, (int32_t)loose)) ? stock : loose;
}

/* AND WOOD, THE SAME WAY. The harness guessed the
 * stockpile sat at a fixed offset from the camp to fetch wood for the loose
 * fire (`make_fire`/`feed_fire`, tools/autoplay.py) -- the same class of
 * defect as for food: a harness that has to reconstruct
 * where a thing is will reconstruct it wrongly, and it did, almost every
 * time. IT EXISTS FOR THE HARNESS: no sim rule reads it. */
static int stock_wood(const sim_t *sim, const world_t *world, int from)
{
    int best = -1;
    int best_d = COST_MAX;
    int idx;

    for (idx = 0; idx < WORLD_CELLS; ++idx) {
        int d;

        if (world->desig[idx] != DESIG_STOCK)              { continue; }
        if (world_items(world, idx, ITEM_WOOD) == 0u)      { continue; }
        if (!conn_reachable(from, idx))                    { continue; }
        d = manhattan_cost((sim->camp.centre >= 0) ? sim->camp.centre : (int32_t)from,
                           (int32_t)idx);
        if (d < best_d) { best_d = d; best = idx; }
    }
    return best;
}

/* The nearest dry pile with wood on it, stocked or loose (felled and not yet
 * hauled), that `from` can walk to. -1 if none. */
static int wood_pile(const world_t *world, int from)
{
    int best = -1;
    int best_d = COST_MAX;
    int idx;

    for (idx = 0; idx < WORLD_CELLS; ++idx) {
        int d;

        if (world_items(world, idx, ITEM_WOOD) == 0u)           { continue; }
        if (world_water_state(world, idx) != WATER_DRY)         { continue; }
        if (!conn_reachable(from, idx))                         { continue; }
        d = manhattan_cost((int32_t)from, (int32_t)idx);
        if (d < best_d) { best_d = d; best = idx; }
    }
    return best;
}

int sim_nearest_wood(const sim_t *sim, const world_t *world, int from)
{
    int stock = stock_wood(sim, world, from);
    int loose = wood_pile(world, from);

    if (stock < 0) { return loose; }
    if (loose < 0) { return stock; }
    return (manhattan_cost((int32_t)from, (int32_t)stock) <=
            manhattan_cost((int32_t)from, (int32_t)loose)) ? stock : loose;
}

/* Somewhere to sleep in the open: here if it is dry ground the spring tides
 * never reach, else the nearest such ground. -1 if none.
 *
 * AND "NEVER REACH" IS THE COLONY'S OWN RECKONING. Lying down for the
 * night is sheltering, so it reads the mark like the bell and the camp do: a
 * colony that has watched nothing will bed down on the strandline. */
static int open_bed(const sim_t *sim, const world_t *world, int from)
{
    if ((world_water_state(world, from) == WATER_DRY) &&
        sim_believed_safe(sim, world, (int32_t)from) &&
        !sim_is_camp_tile(sim, from)) {
        return from;
    }
    return put_down_spot(sim, world, from, sim_safe_band(sim), 0);
}

/* WHERE A COLONIST SLEEPS: the camp's hut once it stands, else
 * the nearest fire, else the open ground -- open only before the camp exists
 * or once rest itself is critical. Shared by the ordinary need round below
 * and the forced sleep, so the three rungs can only ever be told one
 * way.
 *
 * AND IN THE SLEEP BLOCK, OPEN TO ONE CUT OFF FROM ITS BED. Reaching
 * the open-ground line in the block means no hut seat and no fire seat can be
 * walked to from here (`fire_seat` asks `conn_reachable`), so the colonist
 * sleeps on believed-safe dry ground at the ground rung, camp or no camp, and
 * rejoins at waking. */
static int sleep_bed(const sim_t *sim, const world_t *world, int p)
{
    const pawn_t *pw   = &sim->pawn[p];
    int           from = (int)pw->tile;
    int           dst  = -1;

    /* In the hut round its hearth, and never on the hearth itself. */
    if (sim->camp.state == (uint8_t)CAMP_DONE) {
        dst = fire_seat(sim, world, p, sim->camp.centre, from, 1, 1);
    }
    /* AND BESIDE THE FIRE BEFORE THE HUT EXISTS. Sleeping rough
     * stays possible and stays worse (SIM_SLEEP_OPEN_PER_DAY); a fire is the
     * middle rung, and it is the one a colony can have on its first evening. */
    if (dst < 0) { dst = nearest_fire_tile(sim, world, p); }
    if ((dst < 0) && ((sim->camp.state != (uint8_t)CAMP_DONE) ||
                      (pw->need[NEED_REST] < (uint16_t)SIM_NEED_CRIT) ||
                      (sim_is_sleeping_hours(sim) != 0))) {
        dst = open_bed(sim, world, from);
    }
    return dst;
}

/* DRINK BEFORE BED. A sleep that runs into the block holds the colonist
 * down until waking, so a colonist turning in under the SEEK line (at the
 * block's onset or for an early night) goes to the water first and lies down
 * once it has drunk. SEEK, not LOW: a block's drain from SEEK still wakes it
 * above CRIT; from LOW it wakes nearly empty. With no water it can reach from
 * where it stands (none known, spoiled, or cut off) it turns in thirsty, as
 * before, and nothing new decides how far is too far. The walk keeps the
 * night as it stands: the tide's instinct and the way home still outrank it. */
static int32_t turn_in(const sim_t *sim, const world_t *world, int p, uint8_t *act)
{
    int32_t seep = bed_water(sim, world, p);

    if (seep >= 0) {
        *act = (uint8_t)NEED_ACT_DRINK;
        return seep;
    }
    *act = (uint8_t)NEED_ACT_SLEEP;
    return (int32_t)sleep_bed(sim, world, p);
}

/* AFTER SUNSET ANY WALK TO WATER KEEPS TO WHAT NIGHT WORK
 * KEEPS TO: the seep within SIM_NIGHT_REACH of its own fire (the colony's, or
 * a stranger's; no fire, no reach), and not out where the coming step would
 * cut it off (flats_gate, asked fresh). Not the moon or the company: those
 * govern sending hands out to work by moonlight, and a drink is one body's
 * need -- a lone colonist or a stranger would never drink after dark at all.
 * The pawn's own fire, or -1. */
static int32_t night_water_fire(const sim_t *sim, int p)
{
    const pawn_t *pw = &sim->pawn[p];
    int32_t       fire;

    if (pw->joined != 0u) {
        fire = sim_fire_tile(sim);
        if ((fire < 0) && sim_hearth_lit(sim)) { fire = sim->camp.centre; }
        return fire;
    }
    return (pw->sfire_fuel > 0u) ? pw->sfire_tile : -1;
}

/* THE WATER `p` WOULD WALK TO NOW, or -1: the nearest drinkable seep
 * it can reach -- a colonist's any the colony could walk to, a stranger's only
 * one it has seen itself -- and, after dark, the nearest of those the night
 * lets it go to. Reachable is enough: a night seep need not be seen ground.
 * Every drink a colonist or stranger chooses goes through here (the
 * ordinary need round and `bed_water`), so the night is told one way. When
 * every seep fails it goes without, and `need_step`'s retry asks again. */
static int32_t drink_seep(const sim_t *sim, const world_t *world, int p)
{
    const pawn_t  *pw    = &sim->pawn[p];
    int            from  = (int)pw->tile;
    int            night = sim_is_night(sim);
    int32_t        fire  = night ? night_water_fire(sim, p) : -1;
    const uint8_t *gate  = NULL;
    int            gated = 0;
    int            best   = -1;
    int            best_d = COST_MAX;
    int            k;

    for (k = 0; k < (int)world->seep_n; ++k) {
        int t = (int)world->seep[k];
        int d;

        if (!sim_seep_drinkable(world, k))                     { continue; }
        if ((pw->joined == 0u) && !vis_seen(world->vis, t, TW_VIEWER_PAWN(p))) { continue; }
        /* The leader is the player's eyes: he goes to no water they were not shown. */
        if ((p == sim->leader) && !vis_seen(world->vis, t, TW_VIEWER_COLONY)) { continue; }
        if (!world_is_walkable(world, t) || !conn_reachable(from, t)) { continue; }
        d = manhattan_cost((int32_t)from, (int32_t)t);
        if (d >= best_d) { continue; }
        /* The leader is not brought home when the tide turns, so on his own he
         * keeps to the ground the night allows, by day too. */
        if ((night != 0) || (p == sim->leader)) {
            if ((night != 0) && (fire >= 0) &&
                (chebyshev((int32_t)t, fire) > SIM_NIGHT_REACH)) { continue; }
            if (gated == 0) { gate = flats_gate(sim, world); gated = 1; }
            if ((gate != NULL) && (gate[t] == 0u)) { continue; }
        }
        best_d = d;
        best   = t;
    }
    return (int32_t)best;
}

/* The water anyone but the leader drinks at before lying down, or -1: under
 * the SEEK line only, at `drink_seep`'s water. Refused, it sleeps thirsty. */
static int32_t bed_water(const sim_t *sim, const world_t *world, int p)
{
    const pawn_t *pw = &sim->pawn[p];
    int32_t       seep;

    if ((p == sim->leader) || (pw->need[NEED_THIRST] >= (uint16_t)SIM_NEED_SEEK)) {
        return -1;
    }
    seep = drink_seep(sim, world, p);
    /* Cut off in the block, it does not leave its safe ground for it. */
    if ((seep >= 0) && (cut_off_in_block(sim, world, p, pw->tile) != 0) &&
        !recall_target_here(sim, world, p, (int)seep, REFUGE_NONE)) { return -1; }
    return seep;
}

/* DRINK BEFORE DARK: the water anyone but the leader drinks at
 * now, work or no work, or -1. Under SIM_THIRST_DUSK, the line that won't last
 * the night, by day, once sunset is nearer than the walk to `drink_seep`'s
 * water and back (dry steps from where it stands): wait any longer and the
 * drink is asked after sunset, when water past the night's reach is refused
 * until dawn. Nothing new decides how far is too far, and with no water it can
 * reach it carries on as before. */
static int32_t dusk_water(const sim_t *sim, const world_t *world, int p)
{
    const pawn_t *pw = &sim->pawn[p];
    uint32_t      t  = sim_day_tick(sim);
    uint32_t      left;
    int32_t       seep;

    if ((p == sim->leader) || (pw->need[NEED_THIRST] >= (uint16_t)SIM_THIRST_DUSK) ||
        (t >= SIM_SUNSET_TICK)) {
        return -1;
    }
    left = SIM_SUNSET_TICK - t;
    if (left > 2u * (uint32_t)(WORLD_W + WORLD_H) * (uint32_t)SIM_MOVE_TICKS) { return -1; }
    seep = drink_seep(sim, world, p);
    if (seep < 0) { return -1; }
    if (left > 2u * (uint32_t)manhattan_cost(pw->tile, seep) * (uint32_t)SIM_MOVE_TICKS) {
        return -1;
    }
    return seep;
}

/* The line need `k` is met under, when the rest are met under `below`: rest
 * has its own lower SEEK line, and CRIT stays shared. */
static uint16_t need_line(int k, uint16_t below)
{
    if ((k == NEED_REST) && (below > (uint16_t)SIM_REST_SEEK)) { return (uint16_t)SIM_REST_SEEK; }
    return below;
}

/* The food `p` would walk to now, or -1. `cooked` when it is a fire's meal. */
static int food_destination(const sim_t *sim, const world_t *world, int p, uint8_t *cooked)
{
    int from = (int)sim->pawn[p].tile;

    if (carries_food(&sim->pawn[p])) { return from; }
    /* COOKED AT ANY FIRE, not only at the camp's hearth. The
     * stock has to be reachable from where the fire is, which is what
     * the second test is: a fire out on the flats cooks nothing. */
    if (sim_any_fire_lit(sim)) {
        int dst = nearest_fire_tile(sim, world, p);

        if ((dst >= 0) && (stock_food(sim, world, dst) >= 0)) {
            *cooked = 1u;
            return dst;
        }
    }
    return food_pile(world, from);
}

/* THE NEEDS SEAM, FILLED. Where colonist `p` should go to meet its
 * neediest need below `below`, and what it will do there (NEED_ACT_*), or -1
 * for "nothing it can do about it now". The neediest need with a place wins.
 *   HUNGER  food in its own hands; else a cooked meal at the lit hearth from
 *           the colony's stock; else raw, at the nearest dry pile.
 *   WARMTH  a lit fire, once it is low: the fire does the rest. Without this
 *           people froze at their work with one burning a short walk off.
 *   REST    the camp's hut; a lit fire; else, in the open on ground the
 *           spring tides never reach.
 *   THIRST  the nearest drinkable seep. There is nothing else: no vessel, no
 *           store, and salt water is not water. */
static int32_t need_destination(const sim_t *sim, const world_t *world, int p,
                                uint16_t below, uint8_t *act, uint8_t *cooked)
{
    const pawn_t *pw   = &sim->pawn[p];
    uint8_t       tried = 0u;
    int           round;

    for (round = 0; round < NEED_COUNT; ++round) {
        int k;
        int best = -1;
        int dst  = -1;

        for (k = 0; k < NEED_COUNT; ++k) {
            if ((tried & (uint8_t)(1u << k)) != 0u)  { continue; }
            if (pw->need[k] >= need_line(k, below))  { continue; }
            if ((best < 0) || (pw->need[k] < pw->need[best])) { best = k; }
        }
        if (best < 0) { return -1; }
        tried = (uint8_t)(tried | (uint8_t)(1u << best));
        *cooked = 0u;
        if (best == NEED_HUNGER) {
            *act = (uint8_t)NEED_ACT_EAT;
            dst = food_destination(sim, world, p, cooked);
        } else if (best == NEED_WARMTH) {
            *act = (uint8_t)NEED_ACT_WARM;
            dst = (pw->need[NEED_WARMTH] < (uint16_t)SIM_NEED_LOW)
                      ? nearest_fire_tile(sim, world, p) : -1;
        } else if (best == NEED_THIRST) {
            *act = (uint8_t)NEED_ACT_DRINK;
            dst = (int)drink_seep(sim, world, p);   /* the night's gates */
        } else {
            dst = (int)turn_in(sim, world, p, act);
        }
        if (dst >= 0) { return (int32_t)dst; }
    }
    return -1;
}

static void need_done(pawn_t *pw)
{
    pw->need_act    = (uint8_t)NEED_ACT_NONE;
    pw->need_tile   = -1;
    pw->need_timer  = 0u;
    pw->need_cooked = 0u;
}

void sim_need_cancel(sim_t *sim, int p)
{
    if ((p < 0) || (p >= SIM_MAX_PAWNS)) { return; }
    need_done(&sim->pawn[p]);
}

/* ONE MOUTHFUL: a unit of food from the hands, the pile at hand, or (at a lit
 * hearth) the colony's stock, cooked. Returns 0 when there was none. */
#define EAT_FROM_HANDS (-2)

/* WHERE THE NEXT MOUTHFUL COMES FROM: EAT_FROM_HANDS, a tile, or -1. */
static int eat_source(const sim_t *sim, const world_t *world, int p)
{
    const pawn_t *pw = &sim->pawn[p];
    int           src;

    if (carries_food(pw)) { return EAT_FROM_HANDS; }
    if (pw->need_cooked != 0u) {
        if (!sim_at_fire(sim, pw->tile)) { return -1; }
        return stock_food(sim, world, (int)pw->tile);
    }
    src = food_at_hand(world, pw->tile);
    /* A stranger eats what lies loose, never the colony's store. */
    if ((pw->joined == 0u) && (src >= 0) && (world->desig[src] != DESIG_NONE)) {
        src = -1;
    }
    if ((src < 0) && (pw->joined != 0u) && at_stockpile(world, pw->tile)) {
        src = stock_food(sim, world, (int)pw->tile);
    }
    return src;
}

/* IS THE NEXT MOUTHFUL ONE THE EVENING READIED? Only the colony's
 * store is readied -- what is in a hand or lying loose was never at the fire. */
static int eat_ready(const sim_t *sim, const world_t *world, int p)
{
    int src;

    if ((sim->ready[FIRESIDE_FOOD] == 0u) || (sim->pawn[p].joined == 0u)) { return 0; }
    src = eat_source(sim, world, p);
    return (src >= 0) && (world->desig[src] == DESIG_STOCK);
}

/* ONE MOUTHFUL: a unit of food from the hands, the pile at hand, or (at a lit
 * hearth) the colony's stock, cooked. `ready` spends a readied unit. Returns
 * 0 when there was none. */
static int eat_one(sim_t *sim, world_t *world, int p, int ready)
{
    pawn_t  *pw = &sim->pawn[p];
    int      src = eat_source(sim, world, p);
    int      kind;
    uint8_t *layer;

    if (src == EAT_FROM_HANDS) {
        pw->carry = (uint8_t)(pw->carry - 1u);
        if (pw->carry == 0u) { pw->haul_state = (uint8_t)HAUL_NONE; }
        need_add(pw, NEED_HUNGER, (pw->need_cooked != 0u) ? SIM_EAT_COOKED : SIM_EAT_RAW);
        return 1;
    }
    if (src < 0) { return 0; }
    kind  = (world_items(world, src, ITEM_COCKLES) != 0u) ? ITEM_COCKLES : ITEM_SAMPHIRE;
    layer = world_item_layer(world, kind);
    layer[src] = (uint8_t)(layer[src] - 1u);
    if ((ready != 0) && (sim->ready[FIRESIDE_FOOD] > 0u)) { sim->ready[FIRESIDE_FOOD]--; }
    need_add(pw, NEED_HUNGER, (pw->need_cooked != 0u) ? SIM_EAT_COOKED : SIM_EAT_RAW);
    return 1;
}

/* AT THE PLACE: eating goes a mouthful at a time; warming and sleeping are
 * restored in needs_tick. Ends when the need is met or the place fails. */
static void need_at(sim_t *sim, world_t *world, int p)
{
    pawn_t *pw = &sim->pawn[p];

    if (pw->need_act == (uint8_t)NEED_ACT_EAT) {
        int ready;

        /* A readied mouthful is eaten at SIM_EAT_READY_TICKS; any
         * other at SIM_EAT_TICKS. Asked on the tick it could end, so two
         * eaters cannot both spend the last readied unit. */
        if (++pw->need_timer < (uint16_t)SIM_EAT_READY_TICKS) { return; }
        ready = eat_ready(sim, world, p);
        if ((ready == 0) && (pw->need_timer < (uint16_t)SIM_EAT_TICKS)) { return; }
        pw->need_timer = 0u;
        if (eat_one(sim, world, p, ready) == 0) {
            need_done(pw);
        } else {
            if (pw->joined == 0u) { sim->stranger_meals++; }
            if (pw->need[NEED_HUNGER] >= (uint16_t)SIM_NEED_SATED) { need_done(pw); }
        }
    } else if (pw->need_act == (uint8_t)NEED_ACT_WARM) {
        if (!pawn_at_fire(sim, p, pw->tile) ||
            (pw->need[NEED_WARMTH] >= (uint16_t)SIM_NEED_SATED)) {
            need_done(pw);
        }
    } else if (pw->need_act == (uint8_t)NEED_ACT_DRINK) {
        /* A DRAUGHT AT A TIME, the way eating is a mouthful at a time, and it
         * stops the moment the water goes salt under him. */
        if (++pw->need_timer < (uint16_t)SIM_DRINK_TICKS) { return; }
        pw->need_timer = 0u;
        if (seep_in_arm(world, pw->tile) < 0) { need_done(pw); return; }
        need_add(pw, NEED_THIRST, SIM_DRINK);
        if (pw->joined == 0u) { sim->stranger_drinks++; }
        if (pw->need[NEED_THIRST] >= (uint16_t)SIM_NEED_SATED) { need_done(pw); }
    } else if (pw->need_act == (uint8_t)NEED_ACT_SLEEP) {
        /* THE BLOCK DOES NOT LET GO EARLY. A colonist or a
         * stranger sleeping through the sleep hours stays down however
         * rested it already is -- `evening_tick` wakes it at the block's
         * end. The leader's own sleep is unaffected: it is only ever
         * his to end, standing still or walking off, so it still ends the
         * moment he is rested. */
        if ((p != sim->leader) && (sim_is_sleeping_hours(sim) != 0)) { return; }
        if (pw->need[NEED_REST] >= (uint16_t)SIM_NEED_SATED) { need_done(pw); }
    } else {
        need_done(pw);
    }
}

/* Is the errand still worth going on with? */
static int need_still_there(const sim_t *sim, const pawn_t *pw)
{
    if (pw->need_act == (uint8_t)NEED_ACT_DRINK) {
        /* The seep he set out for may have gone salt while he walked.
         * `need_still_there` takes no world, and the tile is all this needs:
         * the SPOIL flag lives in the world and the caller has it. */
        return 1;
    }
    /* A stranger's errand for warmth may be the walk to fell the wood
     * for a fire that does not exist yet; what it finds there decides. */
    if (pw->joined == 0u) { return 1; }
    if (pw->need_act == (uint8_t)NEED_ACT_WARM) { return sim_any_fire_lit(sim); }
    if ((pw->need_act == (uint8_t)NEED_ACT_EAT) && (pw->need_cooked != 0u)) {
        return sim_any_fire_lit(sim);
    }
    return 1;
}

/* ======================================================================
 * A STRANGER KEEPS ITSELF ALIVE.
 *
 * THE SAME NEEDS SEAM AS A COLONIST'S, with two things changed and nothing
 * else: WHERE it looks, and WHAT IT DOES when the place needs working.
 *
 *   WHERE. Only at what it has seen with its own eyes (`TW_VIEWER_PAWN(p)`):
 *   its knowledge is its own until it joins. Nothing the colony
 *   holds -- no stockpile, no pile or bed or tree the colony has marked, no
 *   job. With nothing it knows of, it walks to the nearest ground it has not
 *   seen, and looks again.
 *   WHAT. A colonist is handed food, wood and a lit fire by the colony's
 *   work. A stranger has only its hands: it rakes a cockle bed or gathers
 *   samphire where it stands, fells a tree for three wood, and lights its
 *   own fire on ground it can see is dry.
 *
 * Its HOME is where it woke (above the spring high by construction): it
 * lights its fire and beds down as near there as it can, and mills there
 * between errands. It reads the sea only as anyone can -- the water at its
 * feet (instinct) and ground the tide has lately wetted (`moisture`); it has
 * no mark, because the colony's watching is not its own.
 * ====================================================================== */

/* Ground a stranger can see the sea has not lately been on: dry now and not
 * wetted by a recent tide. Its whole reading of "the tide does not come here". */
static int s_dry_ground(const world_t *world, int t)
{
    return world_is_walkable(world, t) &&
           (world_water_state(world, t) == WATER_DRY) &&
           (world->moisture[t] == 0u);
}

/* Is `t` what a stranger looking for `what` wants? Truth about the place, as
 * a colonist's needs read it; WHETHER it knows the place is the caller's. */
static int s_wants(const sim_t *sim, const world_t *world, int what, int t)
{
    uint8_t prop = world->prop[t];

    switch (what) {
    case S_FOOD:
        return food_on(world, t) && (world->desig[t] == DESIG_NONE) &&
               (world_water_state(world, t) == WATER_DRY);
    case S_BED:
        return ((prop == (uint8_t)PROP_COCKLES) || (prop == (uint8_t)PROP_SAMPHIRE)) &&
               (world->desig[t] == DESIG_NONE) && world_is_walkable(world, t) &&
               (world_water_state(world, t) == WATER_DRY);
    case S_WOOD:
        return (world_items(world, t, ITEM_WOOD) != 0u) &&
               (world->desig[t] == DESIG_NONE) &&
               (world_water_state(world, t) == WATER_DRY);
    case S_TREE:
        return (prop == (uint8_t)PROP_TREE) && (world->desig[t] == DESIG_NONE) &&
               world_is_walkable(world, t);
    case S_FIRE_SPOT:
        return s_dry_ground(world, t) && (world->kind[t] != (uint8_t)K_PAWN) &&
               (prop == (uint8_t)PROP_NONE) && (world->desig[t] == DESIG_NONE) &&
               !sim_is_camp_tile(sim, t) && (t != (int)sim->fire.tile);
    case S_REST_SPOT:
        return s_dry_ground(world, t) && !sim_is_camp_tile(sim, t);
    case S_SHADE:
        return s_dry_ground(world, t) && sim_is_shaded(sim, world, (int32_t)t);
    default:
        return world_is_walkable(world, t) &&
               (world_water_state(world, t) == WATER_DRY);
    }
}

/* The nearest place of kind `what` to `anchor` that stranger `p` knows (or,
 * for S_UNSEEN, does NOT know) and can walk to from where it stands, within
 * `r` tiles of `anchor` (Chebyshev). -1 for none. One bounded scan; the
 * expensive tests run only on a candidate that would win. */
static int s_nearest(const sim_t *sim, const world_t *world, int p, int what,
                     int anchor, int r)
{
    int from = (int)sim->pawn[p].tile;
    int ac   = anchor % WORLD_W;
    int ar   = anchor / WORLD_W;
    int best = -1;
    int best_d = COST_MAX;
    int r0 = (ar - r < 0) ? 0 : ar - r;
    int r1 = (ar + r >= WORLD_H) ? WORLD_H - 1 : ar + r;
    int c0 = (ac - r < 0) ? 0 : ac - r;
    int c1 = (ac + r >= WORLD_W) ? WORLD_W - 1 : ac + r;
    int row;

    for (row = r0; row <= r1; ++row) {
        int col;

        for (col = c0; col <= c1; ++col) {
            int  t = world_idx(col, row);
            int  d;
            bool known;

            d = manhattan_cost((int32_t)anchor, (int32_t)t);
            /* A SEARCH CIRCLES OUT FROM HOME: nearest home first, and of
             * those, nearest where it stands, so it walks the ring round
             * rather than across it -- nearest-to-here alone swept the map
             * in rows and found a seep 20 tiles off only as it died. */
            if (what == S_UNSEEN) {
                d = (SIM_SEARCH_HOME_W * d) + manhattan_cost((int32_t)from, (int32_t)t);
            }
            if (d >= best_d)                                       { continue; }
            /* The cheaper test first: most ground is not a bed or a tree,
             * and most ground near a searcher is ground it has seen. */
            if ((what != S_UNSEEN) && !s_wants(sim, world, what, t)) { continue; }
            known = vis_seen(world->vis, t, TW_VIEWER_PAWN(p));
            if ((what == S_UNSEEN) ? known : !known)               { continue; }
            if ((what == S_UNSEEN) && !s_wants(sim, world, what, t)) { continue; }
            if (!conn_reachable(from, t))                          { continue; }
            if (((what == S_FOOD) || (what == S_WOOD)) && pile_claimed(sim, t)) { continue; }
            best = t;
            best_d = d;
        }
    }
    return best;
}

/* The nearest drinkable seep this stranger has seen and can walk to. */
static int s_seep(const sim_t *sim, const world_t *world, int p)
{
    int from = (int)sim->pawn[p].tile;
    int best = -1;
    int best_d = COST_MAX;
    int k;

    for (k = 0; k < (int)world->seep_n; ++k) {
        int t = (int)world->seep[k];
        int d;

        if (!sim_seep_drinkable(world, k))                     { continue; }
        if (!vis_seen(world->vis, t, TW_VIEWER_PAWN(p)))       { continue; }
        if (!world_is_walkable(world, t) || !conn_reachable(from, t)) { continue; }
        d = manhattan_cost((int32_t)from, (int32_t)t);
        if (d < best_d) { best_d = d; best = t; }
    }
    return best;
}

/* Where a stranger calls home: where it woke, or where it stands if that is lost. */
static int s_home(const pawn_t *pw)
{
    return ((pw->wake_tile >= 0) && (pw->wake_tile < WORLD_CELLS)) ? (int)pw->wake_tile
                                                                   : (int)pw->tile;
}

/* `need_destination`'s stranger half: the same neediest-first order and the
 * same acts, over what this one person knows. With a need and nowhere known
 * to meet it, the walk is to unseen ground, under the neediest need's act. */
static int32_t stranger_destination(const sim_t *sim, const world_t *world, int p,
                                    uint16_t below, uint8_t *act)
{
    const pawn_t *pw   = &sim->pawn[p];
    int           from = (int)pw->tile;
    int           home = s_home(pw);
    uint8_t       tried = 0u;
    uint8_t       first_act = 0u;
    int           round;

    for (round = 0; round < NEED_COUNT; ++round) {
        int k;
        int best = -1;
        int dst  = -1;
        int all  = WORLD_W + WORLD_H;

        for (k = 0; k < NEED_COUNT; ++k) {
            if ((tried & (uint8_t)(1u << k)) != 0u)  { continue; }
            if (pw->need[k] >= need_line(k, below))  { continue; }
            if ((best < 0) || (pw->need[k] < pw->need[best])) { best = k; }
        }
        if (best < 0) { break; }
        tried = (uint8_t)(tried | (uint8_t)(1u << best));
        if (best == NEED_HUNGER) {
            *act = (uint8_t)NEED_ACT_EAT;
            if (carries_food(pw)) { return (int32_t)from; }
            dst = s_nearest(sim, world, p, S_FOOD, from, all);
            if (dst < 0) { dst = s_nearest(sim, world, p, S_BED, from, all); }
        } else if (best == NEED_THIRST) {
            *act = (uint8_t)NEED_ACT_DRINK;
            dst = (int)drink_seep(sim, world, p);
            /* Water it knows of that the night will not let it walk
             * to: it goes without, and this is not the search for water
             * unseen ground is walked for. The next need is asked instead. */
            if ((dst < 0) && (s_seep(sim, world, p) >= 0)) { continue; }
        } else if (best == NEED_WARMTH) {
            *act = (uint8_t)NEED_ACT_WARM;
            if (pw->sfire_fuel > 0u) {
                dst = fire_seat(sim, world, p, pw->sfire_tile, from, SIM_FIRE_R, 0);
            } else if ((pw->carry >= (uint8_t)SIM_FIRE_LIGHT_WOOD) &&
                       (pw->carry_kind == (uint8_t)ITEM_WOOD)) {
                dst = s_nearest(sim, world, p, S_FIRE_SPOT, home, all);
            } else {
                dst = s_nearest(sim, world, p, S_WOOD, from, all);
                if (dst < 0) { dst = s_nearest(sim, world, p, S_TREE, from, all); }
            }
        } else {
            /* An early night drinks first, as at the block. */
            int32_t seep = bed_water(sim, world, p);

            if (seep >= 0) {
                *act = (uint8_t)NEED_ACT_DRINK;
                dst = (int)seep;
            } else {
                *act = (uint8_t)NEED_ACT_SLEEP;
                dst = (pw->sfire_fuel > 0u)
                          ? fire_seat(sim, world, p, pw->sfire_tile, from, SIM_FIRE_R, 0)
                          : s_nearest(sim, world, p, S_REST_SPOT, home, all);
            }
        }
        if ((dst >= 0) && !conn_reachable(from, dst)) { dst = -1; }
        if (dst >= 0) { return (int32_t)dst; }
        if (first_act == 0u) { first_act = *act; }
        /* A need it is dying of, with nowhere known to meet it, is looked
         * for before a lesser need is met: a colonist in that state is
         * waiting on the colony; a stranger has nobody to wait on. */
        if (pw->need[best] < (uint16_t)SIM_NEED_CRIT) { break; }
    }
    if (first_act == 0u) { return -1; }
    *act = first_act;
    return (int32_t)s_nearest(sim, world, p, S_UNSEEN, home, SIM_STRANGER_SEARCH_R);
}

/* THE FORCED SLEEP, ON A STRANGER'S OWN TERMS: its own fire
 * or a rest spot it has already seen, if either is reachable -- else the
 * same search outward `stranger_destination` falls back to when nothing
 * about a need is known. */
static int32_t stranger_sleep_spot(const sim_t *sim, const world_t *world, int p)
{
    const pawn_t *pw   = &sim->pawn[p];
    int           from = (int)pw->tile;
    int           home = s_home(pw);
    int           dst  = (pw->sfire_fuel > 0u)
                            ? fire_seat(sim, world, p, pw->sfire_tile, from, SIM_FIRE_R, 0)
                            : s_nearest(sim, world, p, S_REST_SPOT, home, WORLD_W + WORLD_H);

    if ((dst >= 0) && !conn_reachable(from, dst)) { dst = -1; }
    if (dst >= 0) { return (int32_t)dst; }
    return (int32_t)s_nearest(sim, world, p, S_UNSEEN, home, SIM_STRANGER_SEARCH_R);
}

/* A stranger turns in as a colonist does: under SEEK, to water first. */
static int32_t stranger_turn_in(const sim_t *sim, const world_t *world, int p, uint8_t *act)
{
    int32_t seep = bed_water(sim, world, p);

    if (seep >= 0) {
        *act = (uint8_t)NEED_ACT_DRINK;
        return seep;
    }
    *act = (uint8_t)NEED_ACT_SLEEP;
    return stranger_sleep_spot(sim, world, p);
}

/* What a stranger's hands find within arm's reach of `at`. */
static int s_in_arm(const sim_t *sim, const world_t *world, int what, int32_t at)
{
    int col = (int)at % WORLD_W;
    int row = (int)at / WORLD_W;
    int dr;

    for (dr = -1; dr <= 1; ++dr) {
        int dc;

        for (dc = -1; dc <= 1; ++dc) {
            int c = col + dc;
            int r = row + dr;

            if ((c < 0) || (c >= WORLD_W) || (r < 0) || (r >= WORLD_H)) { continue; }
            if (s_wants(sim, world, what, world_idx(c, r))) { return world_idx(c, r); }
        }
    }
    return -1;
}

/* Into a stranger's hands. One kind at a time, as anyone's: what it held of
 * another kind is put down where it stands. Not a haul -- it keeps it. */
static void s_take(sim_t *sim, world_t *world, int p, int kind, uint32_t n)
{
    pawn_t  *pw = &sim->pawn[p];
    uint32_t room;

    if ((pw->carry > 0u) && ((int)pw->carry_kind != kind)) {
        drop_items(sim, world, (int)pw->tile, (int)pw->carry_kind, (uint32_t)pw->carry);
        pw->carry = 0u;
    }
    room = SIM_HAUL_CAP - (uint32_t)pw->carry;
    if (n > room) {
        drop_items(sim, world, (int)pw->tile, kind, n - room);
        n = room;
    }
    pw->carry      = (uint8_t)((uint32_t)pw->carry + n);
    pw->carry_kind = (uint8_t)kind;
    pw->haul_state = (uint8_t)HAUL_NONE;
}

/* HANDS AT WORK: one tick towards `total`. Returns 1 on the tick it is done. */
static int s_work(pawn_t *pw, uint32_t total)
{
    pw->need_timer = (uint16_t)(pw->need_timer + 1u);
    if ((uint32_t)pw->need_timer < total) { return 0; }
    pw->need_timer = 0u;
    return 1;
}

/* `need_at`'s stranger half, for the two acts whose place may need working
 * first. Returns 1 when it handled the tick, 0 to let `need_at` do the rest
 * (eating what it holds, drinking, warming at a fire, sleeping). */
static int stranger_need_at(sim_t *sim, world_t *world, int p)
{
    pawn_t *pw = &sim->pawn[p];
    int     t;

    if (pw->need_act == (uint8_t)NEED_ACT_EAT) {
        int rake;

        if (carries_food(pw)) { return 0; }
        t = food_at_hand(world, pw->tile);
        if ((t >= 0) && (world->desig[t] == DESIG_NONE)) { return 0; }
        t = s_in_arm(sim, world, S_BED, pw->tile);
        if (t < 0) { need_done(pw); return 1; }
        rake = (world->prop[t] == (uint8_t)PROP_COCKLES);
        if (s_work(pw, rake ? (SIM_RAKE_WORK * SIM_RAKE_BLOW_EVERY)
                            : (SIM_GATHER_WORK * SIM_GATHER_BLOW_EVERY)) == 0) {
            return 1;
        }
        world->prop[t]   = (uint8_t)(rake ? PROP_COCKLES_RAKED : PROP_SAMPHIRE_CUT);
        world->regrow[t] = 0u;
        sim->stranger_forages++;
        s_take(sim, world, p, rake ? ITEM_COCKLES : ITEM_SAMPHIRE,
               rake ? SIM_RAKE_YIELD : SIM_GATHER_YIELD);
        return 1;
    }
    /* A search leg ends where it ends: no water here is no reason to stand. */
    if (pw->need_act == (uint8_t)NEED_ACT_DRINK) {
        if (seep_in_arm(world, pw->tile) < 0) { need_done(pw); return 1; }
        return 0;
    }
    if (pw->need_act != (uint8_t)NEED_ACT_WARM) { return 0; }
    if (pawn_at_fire(sim, p, pw->tile)) {
        /* At its own fire with wood in hand: on it goes, up to what a fire holds. */
        if ((own_fire_at(sim, p, pw->tile) != 0) && (pw->carry > 0u) &&
            (pw->carry_kind == (uint8_t)ITEM_WOOD) &&
            (((uint32_t)pw->sfire_fuel + SIM_HEARTH_WOOD_TICKS) <=
             ((uint32_t)SIM_FIRE_MAX_WOOD * SIM_HEARTH_WOOD_TICKS))) {
            pw->carry = (uint8_t)(pw->carry - 1u);
            pw->sfire_fuel = (uint16_t)((uint32_t)pw->sfire_fuel + SIM_HEARTH_WOOD_TICKS);
        }
        return 0;
    }
    if ((pw->carry >= (uint8_t)SIM_FIRE_LIGHT_WOOD) &&
        (pw->carry_kind == (uint8_t)ITEM_WOOD)) {
        int k;
        int taken = 0;

        /* Lit where it stands, if the ground will take a fire; else it looks again. */
        for (k = 0; k < sim->pawn_n; ++k) {
            if ((k != p) && (sim->pawn[k].alive != 0u) && (sim->pawn[k].tile == pw->tile)) {
                taken = 1;
            }
        }
        if ((taken == 0) && (world->prop[pw->tile] == (uint8_t)PROP_NONE) &&
            (world->desig[pw->tile] == DESIG_NONE) && s_dry_ground(world, (int)pw->tile) &&
            !sim_is_camp_tile(sim, pw->tile) && (pw->tile != sim->fire.tile)) {
            pw->carry = (uint8_t)(pw->carry - (uint8_t)SIM_FIRE_LIGHT_WOOD);
            pw->sfire_tile = pw->tile;
            pw->sfire_fuel = (uint16_t)(SIM_FIRE_LIGHT_WOOD * SIM_HEARTH_WOOD_TICKS);
            sim->stranger_fires++;
            need_done(pw);   /* and it sits beside the fire, not on it */
            return 1;
        }
        need_done(pw);
        return 1;
    }
    t = s_in_arm(sim, world, S_WOOD, pw->tile);
    if (t >= 0) {
        uint8_t *layer = world_item_layer(world, ITEM_WOOD);
        uint32_t have  = ((pw->carry > 0u) && (pw->carry_kind == (uint8_t)ITEM_WOOD))
                             ? (uint32_t)pw->carry : 0u;
        uint32_t want  = (have < SIM_FIRE_LIGHT_WOOD) ? (SIM_FIRE_LIGHT_WOOD - have) : 0u;
        uint32_t take  = ((uint32_t)layer[t] < want) ? (uint32_t)layer[t] : want;

        layer[t] = (uint8_t)((uint32_t)layer[t] - take);
        s_take(sim, world, p, ITEM_WOOD, take);
        need_done(pw);
        return 1;
    }
    t = s_in_arm(sim, world, S_TREE, pw->tile);
    if (t < 0) { need_done(pw); return 1; }
    if (s_work(pw, SIM_CHOP_WORK * SIM_CHOP_BLOW_EVERY) == 0) { return 1; }
    world->prop[t] = (uint8_t)PROP_STUMP;
    sim->stranger_fells++;
    s_take(sim, world, p, ITEM_WOOD, SIM_CHOP_YIELD);
    need_done(pw);
    return 1;
}

/* Between errands, a stranger on a hot day goes into the shade near home. */
static int32_t stranger_idle_spot(const sim_t *sim, const world_t *world, int p)
{
    if (sim_heat_on(sim, world) != 0) {
        return (int32_t)s_nearest(sim, world, p, S_SHADE, s_home(&sim->pawn[p]),
                                  SIM_SHADE_SEEK_R);
    }
    return -1;
}

/* To the place an errand was set for, and the errand. 1 when it used the tick. */
static int need_walk(sim_t *sim, world_t *world, int p, int *paths_this_tick)
{
    pawn_t *pw = &sim->pawn[p];

    if (!need_still_there(sim, pw)) {
        need_done(pw);
        return 0;
    }
    if (pw->tile == pw->need_tile) {
        pw->path.len = 0;
        if ((pw->joined == 0u) && (stranger_need_at(sim, world, p) != 0)) { return 1; }
        need_at(sim, world, p);
        return 1;
    }
    if (pw->path.len == 0) {
        if (*paths_this_tick >= SIM_PATH_CAP) { sim->path_overflow++; return 1; }
        if (!conn_reachable((int)pw->tile, (int)pw->need_tile)) {
            need_done(pw);
            pw->need_timer = (uint16_t)SIM_NEED_RETRY;
            return 0;
        }
        (*paths_this_tick)++;
        if (path_find(world, (int)pw->tile, (int)pw->need_tile, &pw->path)) {
            pw->step = 0;
        } else {
            need_done(pw);
            pw->need_timer = (uint16_t)SIM_NEED_RETRY;
        }
        return 1;
    }
    (void)advance_along_path(world, pw);
    return 1;
}

/* A COLONIST'S NEEDS. After the tide's instinct, the bell and the way home,
 * before work: one with nothing to do goes to meet a need below SEEK, one
 * below CRIT puts its work down for it. Returns 1 when it used the tick. */
static int need_step(sim_t *sim, world_t *world, int p, int *paths_this_tick)
{
    pawn_t *pw = &sim->pawn[p];

    if (pw->need_act == (uint8_t)NEED_ACT_NONE) {
        uint16_t below = (pw->job >= 0) ? (uint16_t)SIM_NEED_CRIT : (uint16_t)SIM_NEED_SEEK;
        uint8_t  act = 0u;
        uint8_t  cooked = 0u;
        int32_t  dst;
        int      k;
        int      any = 0;
        int      crit = 0;
        int      sleep_now;
        int32_t  dusk;

        if (pw->need_timer > 0u) { pw->need_timer--; return 0; }
        for (k = 0; k < NEED_COUNT; ++k) {
            if (pw->need[k] < need_line(k, below)) { any = 1; }
            if (pw->need[k] < (uint16_t)SIM_NEED_CRIT) { crit = 1; }
        }
        dusk = dusk_water(sim, world, p);
        if (dusk >= 0) { any = 1; }
        /* THE SLEEP BLOCK IS NOT A NAP THRESHOLD. Through it, a
         * joined colonist or a stranger goes to bed whether or not rest
         * itself has run low yet -- ONE unbroken sleep, not a nap taken
         * only once rest runs out. A need already below CRIT (real danger:
         * a failing thirst, and the like) still gets them up instead. The
         * leader never reaches `need_step` (sleep is his own call),
         * so this cannot touch him. */
        sleep_now = ((sim_is_sleeping_hours(sim) != 0) && (crit == 0)) ? 1 : 0;
        if ((any == 0) && (sleep_now == 0)) { return 0; }
        /* A trip under way (to a stockpile or the camp) is finished first,
         * unless the load is food and the need is hunger, or a need is
         * critical: a carrier waiting at a full stockpile, or holding camp
         * material for a camp it can't reach, must not starve with it. The
         * load comes along and the trip resumes after. */
        if ((pw->haul_state != (uint8_t)HAUL_NONE) && (crit == 0) &&
            !(carries_food(pw) && (pw->need[NEED_HUNGER] < below))) {
            return 0;
        }
        if (sleep_now != 0) {
            act = (uint8_t)NEED_ACT_SLEEP;
            dst = (pw->joined != 0u) ? turn_in(sim, world, p, &act)
                                     : stranger_turn_in(sim, world, p, &act);
        } else if (dusk >= 0) {
            act = (uint8_t)NEED_ACT_DRINK;
            dst = dusk;
        } else {
            /* The one fork: where a stranger looks is what it knows. */
            dst = (pw->joined != 0u) ? need_destination(sim, world, p, below, &act, &cooked)
                                     : stranger_destination(sim, world, p, below, &act);
        }
        if (dst < 0) { pw->need_timer = (uint16_t)SIM_NEED_RETRY; return 0; }
        if ((pw->haul_state != (uint8_t)HAUL_NONE) && (crit == 0) &&
            ((act != (uint8_t)NEED_ACT_EAT) || !carries_food(pw))) {
            return 0;
        }
        (void)release_job(sim, p);
        pw->work        = 0u;
        pw->path.len    = 0;
        pw->step        = 0;
        pw->need_act    = act;
        pw->need_tile   = dst;
        pw->need_cooked = cooked;
        pw->need_timer  = 0u;
    }
    return need_walk(sim, world, p, paths_this_tick);
}

/* Where the leader would go for himself: the lower of thirst and hunger that
 * is under the line, else the other, or -1. Not to bed: when to sleep stays
 * the player's. */
static int32_t leader_errand(const sim_t *sim, const world_t *world, int p, uint8_t *act,
                             uint8_t *cooked)
{
    const pawn_t *pw    = &sim->pawn[p];
    int           first = (pw->need[NEED_HUNGER] < pw->need[NEED_THIRST]) ? NEED_HUNGER
                                                                          : NEED_THIRST;
    int           i;

    for (i = 0; i < 2; ++i) {
        int k   = (i == 0) ? first : ((first == NEED_HUNGER) ? NEED_THIRST : NEED_HUNGER);
        int dst;

        if (pw->need[k] >= (uint16_t)SIM_NEED_LOW) { continue; }
        *cooked = 0u;
        *act    = (uint8_t)((k == NEED_HUNGER) ? NEED_ACT_EAT : NEED_ACT_DRINK);
        dst     = (k == NEED_HUNGER) ? food_destination(sim, world, p, cooked)
                                     : (int)drink_seep(sim, world, p);
        if ((dst >= 0) && conn_reachable((int)pw->tile, dst)) { return (int32_t)dst; }
    }
    return -1;
}

int32_t sim_leader_errand(const sim_t *sim, const world_t *world, int *act)
{
    uint8_t what   = (uint8_t)NEED_ACT_NONE;
    uint8_t cooked = 0u;
    int32_t dst;

    *act = NEED_ACT_NONE;
    if ((sim->leader < 0) || (sim->pawn[sim->leader].alive == 0u)) { return -1; }
    dst = leader_errand(sim, world, sim->leader, &what, &cooked);
    if (dst >= 0) { *act = (int)what; }
    return dst;
}

int32_t sim_leader_spring(const sim_t *sim, const world_t *world, int *state)
{
    int32_t from = (sim->leader >= 0) ? sim->pawn[sim->leader].tile : -1;
    int32_t best = -1;
    int     best_rank = SPRING_NONE;
    int     best_d = COST_MAX;
    int     k;

    *state = SPRING_NONE;
    if (from < 0) { return -1; }
    for (k = 0; k < (int)world->seep_n; ++k) {
        int32_t t = world->seep[k];
        int     rank;
        int     d;

        if (!vis_seen(world->vis, (int)t, TW_VIEWER_COLONY)) { continue; }
        rank = (world_water_depth(world, (int)t) != 0u) ? SPRING_UNDER
               : (world->seep_spoil[k] != 0u)           ? SPRING_SALT
               : (world_is_walkable(world, (int)t) && conn_reachable((int)from, (int)t))
                                                         ? SPRING_FRESH : SPRING_CUT_OFF;
        d = manhattan_cost(from, t);
        if ((rank < best_rank) || ((rank == best_rank) && (d >= best_d))) { continue; }
        best = t;
        best_rank = rank;
        best_d = d;
    }
    *state = best_rank;
    return best;
}

/* THE LEADER'S NEEDS are the player's: he eats, warms and sleeps where he
 * stands when told to (sim_leader_need), and a step ends it. LEFT ALONE, he is
 * a colonist like the rest and will not stand there and die: nobody at the
 * stick for SIM_LEADER_FENDS ticks, nothing in hand, and thirst or hunger low,
 * and he goes to the water or the food the colony has. */
static int leader_need_step(sim_t *sim, world_t *world, int p, int *paths_this_tick)
{
    pawn_t *pw     = &sim->pawn[p];
    int     driven = ((sim->leader_dcol != 0) || (sim->leader_drow != 0) ||
                      (sim->leader_tap_dcol != 0) || (sim->leader_tap_drow != 0)) ? 1 : 0;

    if (pw->need_act == (uint8_t)NEED_ACT_NONE) {
        uint8_t act    = 0u;
        uint8_t cooked = 0u;
        int32_t dst;

        if ((pw->need[NEED_THIRST] >= (uint16_t)SIM_NEED_LOW) &&
            (pw->need[NEED_HUNGER] >= (uint16_t)SIM_NEED_LOW)) { return 0; }
        if ((driven != 0) || (pw->job >= 0)) {
            pw->need_timer = (uint16_t)SIM_LEADER_FENDS;
            return 0;
        }
        if (pw->need_timer > 0u) { pw->need_timer--; return 0; }
        dst = leader_errand(sim, world, p, &act, &cooked);
        if (dst < 0) { pw->need_timer = (uint16_t)SIM_NEED_RETRY; return 0; }
        pw->work        = 0u;
        pw->path.len    = 0;
        pw->step        = 0;
        pw->need_act    = act;
        pw->need_tile   = dst;
        pw->need_cooked = cooked;
        pw->need_timer  = 0u;
        return need_walk(sim, world, p, paths_this_tick);
    }
    if (driven != 0) {
        need_done(pw);
        pw->need_timer = (uint16_t)SIM_LEADER_FENDS;
        return 0;
    }
    /* Asleep and failing for want of water he knows of: he gets up. */
    if ((pw->need_act == (uint8_t)NEED_ACT_SLEEP) && ((sim->tick % SIM_NEED_RETRY) == 0u) &&
        ((pw->need[NEED_THIRST] < (uint16_t)SIM_NEED_CRIT) ||
         (pw->need[NEED_HUNGER] < (uint16_t)SIM_NEED_CRIT))) {
        uint8_t act    = 0u;
        uint8_t cooked = 0u;

        if (leader_errand(sim, world, p, &act, &cooked) >= 0) { need_done(pw); return 0; }
    }
    if ((pw->need_act == (uint8_t)NEED_ACT_SLEEP) && (pw->tile != pw->need_tile)) {
        need_done(pw);
        return 0;
    }
    return need_walk(sim, world, p, paths_this_tick);
}


/* What the leader could do about a need where he stands. For EAT, `cooked`
 * says whether it is a meal at the hearth. */
static int leader_need_offer(const sim_t *sim, const world_t *world, int act, uint8_t *cooked)
{
    const pawn_t *pw;

    *cooked = 0u;
    if ((sim->leader < 0) || (sim->pawn[sim->leader].alive == 0u) ||
        (sim->run_over != (uint8_t)SIM_RUN_ON)) {
        return 0;
    }
    pw = &sim->pawn[sim->leader];
    /* DRINK IS OFFERED AT ANY FRESH SEEP, FULL OR NOT. It was held back while
     * the need was nearly full, like the rest: a new player who found the
     * seep on the first morning stood beside it, saw no DRINK, walked off
     * and died of thirst (a play-test, 2026-12-24). */
    if ((act == NEED_ACT_DRINK) && (seep_in_arm(world, pw->tile) >= 0)) { return 1; }
    /* Offered once the need wants meeting, not while it is nearly full. */
    if ((act > NEED_ACT_NONE) && (act < NEED_ACT_COUNT) &&
        (pw->need[act - 1] >= (uint16_t)SIM_NEED_OFFER)) {
        return 0;
    }
    if (act == NEED_ACT_EAT) {
        /* FOOD IN HIS OWN HANDS COMES FIRST, and this was a hole.
         * `eat_one` has always taken from the carried load before
         * anything else, and this function never offered it: a leader holding
         * the cockles he had just raked could not eat them, anywhere, and the
         * menu gave him no reason why. Found in playtest -- a leader starved
         * with food in the world -- and it is the class of defect where a need
         * cannot be met for a reason the player cannot see. */
        if (carries_food(pw)) { return 1; }
        if (sim_at_fire(sim, pw->tile) &&
            (stock_food(sim, world, (int)pw->tile) >= 0)) {
            *cooked = 1u;
            return 1;
        }
        return (food_at_hand(world, pw->tile) >= 0) ||
               (at_stockpile(world, pw->tile) && (stock_food(sim, world, (int)pw->tile) >= 0));
    }
    /* Warmth is not offered: standing near a fire is the whole of it. */
    if (act == NEED_ACT_DRINK) {
        /* At the seep or beside it: arm's reach, as everything else he
         * does with his hands. */
        return (seep_in_arm(world, pw->tile) >= 0) ? 1 : 0;
    }
    if (act == NEED_ACT_SLEEP) {
        /* The hut, else a fire, else the ground: three rungs, and the
         * leader is offered whichever he is standing on. */
        if (at_hearth(sim, pw->tile) || at_loose_fire(sim, pw->tile)) { return 1; }
        return (world_water_state(world, (int)pw->tile) == WATER_DRY) &&
               sim_believed_safe(sim, world, pw->tile);
    }
    return 0;
}

bool sim_leader_can_need(const sim_t *sim, const world_t *world, int act)
{
    uint8_t cooked;

    return leader_need_offer(sim, world, act, &cooked) != 0;
}

bool sim_leader_need(sim_t *sim, world_t *world, int act)
{
    uint8_t cooked;
    pawn_t *pw;

    (void)world;
    if (leader_need_offer(sim, world, act, &cooked) == 0) { return false; }
    pw = &sim->pawn[sim->leader];
    (void)release_job(sim, sim->leader);
    pw->work        = 0u;
    pw->path.len    = 0;
    pw->step        = 0;
    pw->need_act    = (uint8_t)act;
    pw->need_tile   = pw->tile;
    pw->need_cooked = cooked;
    pw->need_timer  = 0u;
    return true;
}

/* ---- THE LEADER CARRIES AND HAULS ---------------------------- */

/* The living leader of a run still on, or -1. */
static int leader_body(const sim_t *sim)
{
    if ((sim->leader < 0) || (sim->pawn[sim->leader].alive == 0u) ||
        (sim->run_over != (uint8_t)SIM_RUN_ON)) {
        return -1;
    }
    return sim->leader;
}

/* ORDERS ARE GIVEN FROM WHERE HE STANDS, and so are his hands:
 * he reaches his own tile and the ring around it, which is where the HERE
 * menu's faced tile always is. */
static int within_arm(const sim_t *sim, int p, int32_t tile)
{
    return (tile >= 0) && (tile < WORLD_CELLS) &&
           (chebyshev(sim->pawn[p].tile, tile) <= 1);
}

int sim_leader_pick_kind(const sim_t *sim, const world_t *world, int32_t tile)
{
    const pawn_t *pw;
    int           p = leader_body(sim);
    int           k;

    if ((p < 0) || !within_arm(sim, p, tile)) { return ITEM_NONE; }
    pw = &sim->pawn[p];
    if ((uint32_t)pw->carry >= SIM_HAUL_CAP) { return ITEM_NONE; }
    /* One kind at a time: with something in his hands, only more of it. */
    if (pw->carry > 0u) {
        return (world_items(world, (int)tile, (int)pw->carry_kind) > 0u)
               ? (int)pw->carry_kind : ITEM_NONE;
    }
    /* The top of the heap, as it is drawn: the last kind laid on it. */
    for (k = ITEM_KINDS - 1; k > ITEM_NONE; --k) {
        if (world_items(world, (int)tile, k) > 0u) { return k; }
    }
    return ITEM_NONE;
}

bool sim_leader_pick_up(sim_t *sim, world_t *world, int32_t tile)
{
    int      kind = sim_leader_pick_kind(sim, world, tile);
    pawn_t  *pw;
    uint8_t *layer;
    uint32_t take;

    if (kind == ITEM_NONE) { return false; }
    pw    = &sim->pawn[sim->leader];
    layer = world_item_layer(world, kind);
    if (layer == NULL) { return false; }
    take = SIM_HAUL_CAP - (uint32_t)pw->carry;
    if (take > (uint32_t)layer[tile]) { take = (uint32_t)layer[tile]; }
    if (take == 0u) { return false; }
    layer[tile]    = (uint8_t)((uint32_t)layer[tile] - take);
    pw->carry      = (uint8_t)((uint32_t)pw->carry + take);
    pw->carry_kind = (uint8_t)kind;
    sim->haul_pickups++;   /* lifted, as a hauler lifts a pile */
    return true;
}

int sim_leader_put_kind(const sim_t *sim, const world_t *world, int32_t tile)
{
    int p = leader_body(sim);
    int kind;

    if (p < 0)                        { return LEADER_PUT_NONE; }
    if (sim->pawn[p].carry == 0u)     { return LEADER_PUT_NONE; }
    kind = (int)sim->pawn[p].carry_kind;
    if (within_arm(sim, p, tile)) {
        if (sim_is_camp_tile(sim, tile) && (camp_room(sim, kind) > 0u)) {
            return ((sim->camp.state == (uint8_t)CAMP_DONE) && (kind == ITEM_WOOD))
                   ? LEADER_PUT_HEARTH : LEADER_PUT_CAMP;
        }
        if ((world->desig[tile] == DESIG_STOCK) &&
            (world_items_all(world, (int)tile) < SIM_STOCK_PER_TILE)) {
            return LEADER_PUT_STOCK;
        }
    }
    return LEADER_PUT_GROUND;
}

/* The camp takes it exactly as a colonist's delivery does (site_step): the
 * blueprint's materials while it is going up, the hearth's fuel once it
 * stands. */
static bool leader_put_camp(sim_t *sim, int kind)
{
    pawn_t  *pw  = &sim->pawn[sim->leader];
    uint32_t put = camp_room(sim, kind);

    if (put > (uint32_t)pw->carry) { put = (uint32_t)pw->carry; }
    if (put == 0u) { return false; }
    if ((sim->camp.state == (uint8_t)CAMP_DONE) && (kind == ITEM_WOOD)) {
        sim->camp.hearth =
            (uint16_t)((uint32_t)sim->camp.hearth + (put * SIM_HEARTH_WOOD_TICKS));
        sim->wood_to_hearth += put;
    } else {
        sim->camp.have[kind] = (uint8_t)((uint32_t)sim->camp.have[kind] + put);
        if (kind == ITEM_WOOD) { sim->wood_to_camp += put; }
    }
    pw->carry = (uint8_t)((uint32_t)pw->carry - put);
    return true;
}

bool sim_leader_put_down(sim_t *sim, world_t *world, int32_t tile)
{
    int     what = sim_leader_put_kind(sim, world, tile);
    pawn_t *pw;
    int     kind;

    if (what == LEADER_PUT_NONE) { return false; }
    pw   = &sim->pawn[sim->leader];
    kind = (int)pw->carry_kind;
    if ((what == LEADER_PUT_CAMP) || (what == LEADER_PUT_HEARTH)) {
        return leader_put_camp(sim, kind);
    }
    if (what == LEADER_PUT_STOCK) {
        uint32_t room = SIM_STOCK_PER_TILE - world_items_all(world, (int)tile);
        uint32_t put  = ((uint32_t)pw->carry < room) ? (uint32_t)pw->carry : room;

        if (put == 0u) { return false; }
        drop_items(sim, world, (int)tile, kind, put);
        pw->carry = (uint8_t)((uint32_t)pw->carry - put);
        sim->stockpiled += put;
        sim->haul_deposits++;
        return true;
    }
    {
        /* Never into the water: the same dry-ground rule the yield in hands
         * uses. With nowhere dry to put it, he keeps hold of it. */
        int spot = put_down_spot(sim, world, (int)pw->tile, 0u, 0);

        if (spot < 0) { return false; }
        drop_items(sim, world, spot, kind, (uint32_t)pw->carry);
        pw->carry = 0u;
    }
    return true;
}

int sim_pawn_need_act(const sim_t *sim, int p)
{
    if ((p < 0) || (p >= SIM_MAX_PAWNS) || (sim->pawn[p].alive == 0u)) { return NEED_ACT_NONE; }
    if (sim->pawn[p].tile != sim->pawn[p].need_tile) { return NEED_ACT_NONE; }
    return (int)sim->pawn[p].need_act;
}

/* need_told: bits 0-3 say which needs have been said low; bits 4-6 hold which
 * need emptied first (+1), the one that kills.
 *
 * THE FIRST-NEED FIELD WIDENED FROM TWO BITS TO THREE when thirst made
 * four needs, because +1 of four wants values 1..4. IT IS BACKWARD COMPATIBLE
 * BY ARITHMETIC AND NOT BY LUCK: bits 6 and 7 were unused and written zero, so
 * an older save byte holding 1..3 in bits 4..5 reads as the same 1..3 here. */
#define NEED_TOLD_FIRST_SHIFT 4u
#define NEED_TOLD_FIRST_MASK  (7u << NEED_TOLD_FIRST_SHIFT)
typedef char tw_need_told_fits[((NEED_COUNT <= 4) && (NEED_COUNT <= 7)) ? 1 : -1];

/* HOW LONG AN EMPTY NEED TAKES TO KILL, WHICH IS NOT ONE NUMBER ANY
 * MORE: each need's window sets where it falls in the killing order; sim.h
 * has the arithmetic. */
typedef char tw_need_death_fits[(SIM_NEED_DEATH_TICKS < 0xFFFFu) ? 1 : -1];
static uint16_t need_death_ticks(int k)
{
    if (k == NEED_THIRST) { return (uint16_t)SIM_THIRST_DEATH_TICKS; }
    if (k == NEED_WARMTH) { return (uint16_t)SIM_WARMTH_DEATH_TICKS; }
    return (uint16_t)SIM_NEED_DEATH_TICKS;
}

/* Which need is counting toward a death, from need_told's high bits. -1 when
 * nothing is empty. */
static int need_first_empty(const pawn_t *pw)
{
    if ((pw->need_told & NEED_TOLD_FIRST_MASK) == 0u) { return -1; }
    return (int)((pw->need_told & NEED_TOLD_FIRST_MASK) >> NEED_TOLD_FIRST_SHIFT) - 1;
}

int sim_pawn_death_need(const sim_t *sim, int p)
{
    const pawn_t *pw;

    if ((p < 0) || (p >= SIM_MAX_PAWNS)) { return -1; }
    pw = &sim->pawn[p];
    {
        int first = need_first_empty(pw);

        if ((pw->alive != 0u) || (first < 0))         { return -1; }
        if (pw->need_empty < need_death_ticks(first)) { return -1; }
        return first;
    }
}

int sim_need_pct(const sim_t *sim, int p, int need)
{
    if ((p < 0) || (p >= SIM_MAX_PAWNS) || (need < 0) || (need >= NEED_COUNT)) { return 0; }
    return (int)(((uint32_t)sim->pawn[p].need[need] * 100u) / SIM_NEED_MAX);
}

/* DEATH BY AN EMPTY NEED: the need that emptied first names it. */
static void need_death(sim_t *sim, world_t *world, int p)
{
    static const uint8_t EV[NEED_COUNT] = { (uint8_t)EV_DIED_HUNGER, (uint8_t)EV_DIED_COLD,
                                            (uint8_t)EV_DIED_EXHAUSTION,
                                            (uint8_t)EV_DIED_THIRST };
    pawn_t *pw = &sim->pawn[p];
    int     k;
    int     cause = NEED_HUNGER;

    /* The need that emptied first, noted in need_told's high bits when it
     * did; else the first empty one. */
    if (need_first_empty(pw) >= 0) {
        cause = need_first_empty(pw);
    } else {
        for (k = NEED_COUNT - 1; k >= 0; --k) {
            if (pw->need[k] == 0u) { cause = k; }
        }
    }
    if ((cause < 0) || (cause >= NEED_COUNT)) { cause = NEED_HUNGER; }
    learn_by_hearing(sim, world, p);
    emit_flagged(sim, EV[cause], p, pw->tile, 0,
                death_heard(sim, world, p, pw->tile) ? (uint8_t)CHRON_F_HEARD : 0u);
    record_hearers(sim, world, p, pw->tile);
    sim_tell(sim, (uint8_t)SEV_DIED_OF_NEED, p, pw->tile, (int16_t)cause);
    need_done(pw);
    pawn_die(sim, world, p);
}

/* What a need is worth saying: low when it first goes low and every
 * SIM_NEED_LOW_TELL_EVERY while it stays so; empty when it empties and again
 * halfway to death. */
static void need_news(sim_t *sim, int p)
{
    pawn_t *pw = &sim->pawn[p];
    int     k;
    int     worst = -1;

    for (k = 0; k < NEED_COUNT; ++k) {
        uint8_t bit = (uint8_t)(1u << k);

        if (pw->need[k] >= (uint16_t)(SIM_NEED_LOW + (SIM_NEED_LOW / 6u))) {
            pw->need_told = (uint8_t)(pw->need_told & (uint8_t)~bit);
            continue;
        }
        if (pw->need[k] >= (uint16_t)SIM_NEED_LOW) { continue; }
        if ((worst < 0) || (pw->need[k] < pw->need[worst])) { worst = k; }
        if ((pw->need_told & bit) == 0u) {
            pw->need_told = (uint8_t)(pw->need_told | bit);
            sim_tell(sim, (uint8_t)SEV_NEED_LOW, p, pw->tile, (int16_t)k);
        }
    }
    if ((worst >= 0) &&
        (((sim->tick + ((uint32_t)p * 131u)) % SIM_NEED_LOW_TELL_EVERY) == 0u)) {
        sim_tell(sim, (uint8_t)SEV_NEED_LOW, p, pw->tile, (int16_t)worst);
    }
    if ((worst >= 0) && (pw->need[worst] == 0u) &&
        ((pw->need_empty == 1u) ||
         (pw->need_empty == (uint16_t)(need_death_ticks(worst) / 2u)))) {
        sim_tell(sim, (uint8_t)SEV_NEED_FAILING, p, pw->tile, (int16_t)worst);
    }
}

/* Someone is at this fire eating a cooked meal, warming or sleeping.
 * `which` 0 is the camp's hearth, 1 the loose fire. */
static int fire_tended(const sim_t *sim, int which)
{
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        const pawn_t *pw = &sim->pawn[p];

        if ((pw->alive == 0u) || (pw->joined == 0u))            { continue; }
        if ((pw->need_act == (uint8_t)NEED_ACT_NONE) ||
            (pw->tile != pw->need_tile))                         { continue; }
        if ((pw->need_act == (uint8_t)NEED_ACT_EAT) && (pw->need_cooked == 0u)) { continue; }
        if (which ? (at_loose_fire(sim, pw->tile) != 0)
                  : (at_hearth(sim, pw->tile) != 0))              { return 1; }
    }
    return 0;
}

/* WHAT A FIRE BURNS THIS TICK: hot while someone is at it, a quarter while
 * banked, and in a storm whatever the wind takes. */
static uint32_t fire_draw(const sim_t *sim, int tended, int screened)
{
    if (sim->blowing != 0u) { return screened ? SIM_BLOW_BURN_SCREEN : SIM_BLOW_BURN; }
    return (tended || ((sim->tick % SIM_HEARTH_BANKED_EVERY) == 0u)) ? 1u : 0u;
}

static void storm_hearth_out(sim_t *sim, int drowned)
{
    int told = (sim->storm_fire_out == (uint8_t)STORM_FIRE_OUT);

    sim->storm_fire_out = (uint8_t)STORM_FIRE_OUT;
    if ((sim->run_over != (uint8_t)SIM_RUN_ON) || (told != 0)) { return; }
    if (drowned != 0) {
        sim_tell(sim, (uint8_t)SEV_FIRE_DROWNED, -1, sim->camp.centre, 1);
        sim_chron(sim, (uint8_t)EV_FIRE_DROWNED, -1, -1, sim->camp.centre, 1);
        return;
    }
    sim_tell(sim, (uint8_t)SEV_STORM_FIRE_OUT, -1, sim->camp.centre, 1);
    sim_chron(sim, (uint8_t)EV_STORM_FIRE_OUT, -1, -1, sim->camp.centre, 1);
}

/* ONE TICK OF EVERY JOINED PAWN'S NEEDS, after the pawns have moved. The
 * hearth burns; needs drain, or are restored where they are being met; an
 * empty need counts toward death. Strangers hold what they woke with. */
static void needs_tick(sim_t *sim, world_t *world)
{
    uint32_t t = sim->tick;
    uint32_t cold16 = sim_cold_16(sim, world);
    int      p;

    /* The fire burns hot while someone eats, warms or sleeps by it, and is
     * banked (a quarter the rate) while nobody does. BOTH FIRES BURN BY THE
     * SAME RULE: the camp's hearth and the loose one are the same thing kept
     * in two places, and one burn rule is what makes that true rather than
     * merely said. */
    if ((sim->camp.state == (uint8_t)CAMP_DONE) && (sim->camp.hearth > 0u)) {
        uint32_t burn = fire_draw(sim, fire_tended(sim, 0),
                                  (sim->camp.screen == (uint8_t)SCREEN_UP) ? 1 : 0);

        if (burn > (uint32_t)sim->camp.hearth) { burn = (uint32_t)sim->camp.hearth; }
        sim->camp.hearth = (uint16_t)((uint32_t)sim->camp.hearth - burn);
        sim->hearth_burnt += burn;
        /* And a storm's sea over the floor drowns it. */
        if ((sim->storm_on != 0u) &&
            (world_water_depth(world, (int)sim->camp.centre) != 0u)) {
            sim->camp.hearth = 0u;
            storm_hearth_out(sim, 1);
        } else if ((sim->camp.hearth == 0u) && (sim->blowing != 0u)) {
            storm_hearth_out(sim, 0);
        }
    }
    if (sim->fire.fuel > 0u) {
        /* AND THE WATER PUTS IT OUT, before it burns anything else
         * this tick. A fire is not refused on ground the tide reaches (the refusal
         * SAYS why and the player may still do it), so a
         * fire lit low is a fire lost on the flood, which is the lesson. */
        if (world_water_depth(world, (int)sim->fire.tile) != 0u) {
            fire_out(sim, (uint8_t)SEV_FIRE_DROWNED);
        } else {
            uint32_t burn = fire_draw(sim, fire_tended(sim, 1), 0);

            if (burn > (uint32_t)sim->fire.fuel) { burn = (uint32_t)sim->fire.fuel; }
            sim->fire.fuel = (uint16_t)((uint32_t)sim->fire.fuel - burn);
            sim->hearth_burnt += burn;
            if (sim->fire.fuel == 0u) {
                /* The wind took the fire only if there is no other: with the
                 * camp's still burning, a spare one going out is no news. */
                int last = ((sim->blowing != 0u) && !sim_hearth_lit(sim)) ? 1 : 0;

                if (last != 0) { sim->storm_fire_out = (uint8_t)STORM_FIRE_OUT; }
                fire_out(sim, (last != 0) ? (uint8_t)SEV_STORM_FIRE_OUT
                                                   : (uint8_t)SEV_FIRE_OUT);
            }
        }
    }
    /* A STRANGER'S FIRE BURNS BY THE SAME RULE, and the water puts it
     * out the same way -- silently: nobody of the colony is there to see. */
    for (p = 0; p < sim->pawn_n; ++p) {
        pawn_t *pw = &sim->pawn[p];

        if (pw->sfire_fuel == 0u) { continue; }
        if ((pw->sfire_tile < 0) || (world_water_depth(world, (int)pw->sfire_tile) != 0u)) {
            pw->sfire_fuel = 0u;
        } else if (((pw->alive != 0u) && (pw->need_act != (uint8_t)NEED_ACT_NONE) &&
                    (pw->tile == pw->need_tile) && (own_fire_at(sim, p, pw->tile) != 0)) ||
                   ((t % SIM_HEARTH_BANKED_EVERY) == 0u)) {
            pw->sfire_fuel--;
        }
        if (pw->sfire_fuel == 0u) { pw->sfire_tile = -1; }
    }
    for (p = 0; p < sim->pawn_n; ++p) {
        pawn_t *pw = &sim->pawn[p];
        int     here;
        int     k;
        int     empty = 0;

        /* STRANGERS TOO. They used to hold what they woke with
         * until they joined, which is a person waiting to be found. */
        if (pw->alive == 0u) { continue; }
        here = (pw->need_act != (uint8_t)NEED_ACT_NONE) && (pw->tile == pw->need_tile);
        need_sub(pw, NEED_HUNGER, per_tick(SIM_HUNGER_PER_DAY, t));
        /* THIRST DRAINS WHATEVER HE IS DOING, and there is no state in
         * which it does not: it is restored only by the draught in `need_at`,
         * which is a place on the map. */
        if (!(here && (pw->need_act == (uint8_t)NEED_ACT_DRINK))) {
            /* Heat shortens thirst's clock; it has no death of its own. */
            need_sub(pw, NEED_THIRST,
                     per_tick((SIM_THIRST_PER_DAY * sim_thirst_16(sim, world, pw->tile)) / 16u, t));
        }
        {
            /* THE COLD AT NIGHT'S END, which is where the sleep block puts the
             * waking: the temperature nadir is the hour before dawn, and it is
             * the one hazard of the four that reaches a colonist who never
             * left the camp but let the fire go out. */
            uint32_t gain = per_tick(fire_warmth(sim, p, pw->tile), t);
            int      rain = (sim->blowing != 0u) && (gain == 0u);
            uint32_t felt = (rain && (cold16 < SIM_BLOW_COLD_16)) ? SIM_BLOW_COLD_16 : cold16;
            uint32_t rate = (rain || (world_water_depth(world, (int)pw->tile) != 0u))
                                ? SIM_WARMTH_WET_PER_DAY : SIM_WARMTH_PER_DAY;
            uint32_t loss;

            /* The site's cold: none at all on a warm enough site, wet or dry,
             * but a storm's rain is cold anywhere. */
            rate = (rate * felt) / 16u;
            if (sim_is_cold_nadir(sim) != 0) {
                rate = (rate * SIM_NIGHT_COLD_16) / 16u;
            }
            /* Near a fire its heat is set against the site's cold, so the
             * colder the site the smaller the fire's useful reach. */
            loss = per_tick(rate, t);
            if (gain >= loss) { need_add(pw, NEED_WARMTH, gain - loss); }
            else              { need_sub(pw, NEED_WARMTH, loss - gain); }
        }
        /* FOOTING ON WET ROCK. Grantham's gleaners are injured
         * slipping on rock and cut on coral; in the dark, off the firelight
         * and on ground the sea has been over, a colonist goes down. It costs
         * time and a soaking rather than a life -- the killing is the sea's, and
         * everything else about night costs rather than kills.
         * COMPANY HALVES IT, which is the mitigation being worth
         * something rather than being a line of flavour. */
        if ((sim_is_night(sim) != 0) && (pw->tile >= 0) &&
            !pawn_at_fire(sim, p, pw->tile) &&
            (world->moisture[pw->tile] != 0u)) {
            uint32_t every = SIM_NIGHT_SLIP_EVERY
                             * ((night_has_company(sim, p) != 0) ? 2u : 1u);

            /* Someone who knows these flats keeps their feet on them. */
            every = (every * flats_slip16(sim, p)) / 16u;

            if (((sim->tick + (uint32_t)p) % every) == 0u) {
                /* A soaking chills only where the site is cold. */
                need_sub(pw, NEED_WARMTH, (SIM_NIGHT_SLIP_WARMTH * cold16) / 16u);
                if (pw->move_wait < (uint8_t)SIM_NIGHT_SLIP_TICKS) {
                    pw->move_wait = (uint8_t)SIM_NIGHT_SLIP_TICKS;
                }
                sim->night_slips++;
            }
        }
        if (here && (pw->need_act == (uint8_t)NEED_ACT_SLEEP)) {
            /* THREE RUNGS: the hut, a fire to lie beside, the bare
             * ground. Sleeping rough stays possible and stays the worst of
             * the three. */
            int      lead = (p == sim->leader);
            uint32_t rate = lead ? SIM_LEADER_SLEEP_OPEN_PER_DAY : SIM_SLEEP_OPEN_PER_DAY;
            int      rough = 1;

            if (at_hearth(sim, pw->tile)) {
                rate  = lead ? SIM_LEADER_SLEEP_HUT_PER_DAY : SIM_SLEEP_HUT_PER_DAY;
                rough = 0;
            } else if (at_loose_fire(sim, pw->tile) || own_fire_at(sim, p, pw->tile)) {
                rate  = lead ? SIM_LEADER_SLEEP_FIRE_PER_DAY : SIM_SLEEP_FIRE_PER_DAY;
                rough = 0;
            }
            need_add(pw, NEED_REST, per_tick(rate, t));
            /* AND WHERE THEY SLEPT TONIGHT, for "stable". */
            if (sim_is_night(sim) != 0) {
                pw->slept_now = (uint8_t)(pw->slept_now | (rough ? SLEPT_ROUGH : SLEPT_WARM));
            }
        } else {
            need_sub(pw, NEED_REST,
                     per_tick(SIM_REST_PER_DAY + ((pw->job >= 0) ? SIM_REST_WORK_PER_DAY : 0u), t));
        }
        for (k = NEED_COUNT - 1; k >= 0; --k) {
            if (pw->need[k] == 0u) { empty = k + 1; }
        }
        if (empty != 0) {
            int first = need_first_empty(pw);

            /* RE-BLAME WHEN THE NAMED NEED
             * RECOVERS BUT ANOTHER IS STILL EMPTY. `need_empty` only asks
             * "is anything empty" and only resets on "nothing is", so it
             * kept counting under the ORIGINAL name after that need itself
             * came back -- a colonist whose warmth recovered while hunger
             * stayed empty was still blamed for cold on hunger's clock.
             * `need_death` blamed a need that was no longer the reason,
             * which is what `mixed_coast` did at tick 37,294: warmth read
             * 68% the sample before it "died of cold". The comment above
             * says the clock and the cause must be the same need; a changed
             * cause gets a fresh clock, the same way the first emptying
             * does below. */
            if ((pw->need_empty != 0u) && (first >= 0) && (pw->need[first] != 0u)) {
                pw->need_empty = 0u;
            }
            if (pw->need_empty == 0u) {
                pw->need_told = (uint8_t)((pw->need_told & (uint8_t)~NEED_TOLD_FIRST_MASK) |
                                          (uint8_t)(empty << NEED_TOLD_FIRST_SHIFT));
            }
            if (pw->need_empty < 0xFFFFu) { pw->need_empty++; }
        } else {
            pw->need_empty = 0u;
            pw->need_told  = (uint8_t)(pw->need_told & (uint8_t)~NEED_TOLD_FIRST_MASK);
        }
        if (sim->run_over == (uint8_t)SIM_RUN_ON) { need_news(sim, p); }
        /* THE WINDOW IS THE FIRST-EMPTIED NEED'S, not this tick's.
         * `need_told`'s high bits are what `need_death` blames, so the clock
         * and the cause must be the same need or a person could die of thirst
         * on hunger's slower clock. */
        {
            int first = need_first_empty(pw);

            if ((first >= 0) && (pw->need_empty >= need_death_ticks(first))) {
                need_death(sim, world, p);
            }
        }
    }
}
