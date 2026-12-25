/* FIRST TIDE: the slice's public sim API that is not part of the tick --
 * rallying strangers, designation, stock totals, the camp's placement and
 * status, and the tide gauge. The per-tick mechanics (chopping, fetching,
 * building, milling) live in sim.c beside the job system they extend.
 * The sim's header documents the API. */

#include <string.h>

#include "sim.h"
#include "sim_slice.h"
#include "tide.h"

/* ---- strangers and the rally ------------------------------------------- */

int sim_pawn_at(const sim_t *sim, int32_t tile)
{
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim->pawn[p].alive == 0u)  { continue; }
        if (sim->pawn[p].tile == tile) { return p; }
    }
    return -1;
}

bool sim_can_rally(const sim_t *sim, int pawn)
{
    const pawn_t *pw;
    const pawn_t *ld;
    int           dc;
    int           dr;

    if ((sim->leader < 0) || (pawn < 0) || (pawn >= sim->pawn_n)) { return false; }
    if (pawn == sim->leader)                                      { return false; }
    if (sim->run_over != 0u)                                      { return false; }
    pw = &sim->pawn[pawn];
    ld = &sim->pawn[sim->leader];
    if ((pw->alive == 0u) || (ld->alive == 0u) || (pw->joined != 0u)) {
        return false;
    }
    dc = ((int)pw->tile % WORLD_W) - ((int)ld->tile % WORLD_W);
    dr = ((int)pw->tile / WORLD_W) - ((int)ld->tile / WORLD_W);
    if (dc < 0) { dc = -dc; }
    if (dr < 0) { dr = -dr; }
    return (dc <= SIM_RALLY_REACH) && (dr <= SIM_RALLY_REACH);
}

bool sim_rally(sim_t *sim, world_t *world, int pawn)
{
    pawn_t *pw;

    if (!sim_can_rally(sim, pawn)) { return false; }
    pw = &sim->pawn[pawn];
    /* A newcomer rallied before anyone called them found is still learned of. */
    sim_arrival_learn(sim, pawn, sim->leader);
    /* WHAT A STRANGER BRINGS besides its patch of map: what it holds
     * goes to the colony's store like any colonist's load, and its fire
     * becomes the colony's loose fire if the colony has none burning (one
     * loose fire at a time); otherwise it is left to go out. Whatever errand
     * it was on ends: a colonist's needs are the colony's to meet now. */
    sim_need_cancel(sim, pawn);
    if (pw->carry > 0u) { pw->haul_state = (uint8_t)HAUL_TO_STOCK; }
    if (pw->sfire_fuel > 0u) {
        if (sim->fire.fuel == 0u) {
            sim->fire.tile = pw->sfire_tile;
            sim->fire.fuel = pw->sfire_fuel;
            /* EV_FIRE_LIT NAMES WHOEVER LIT
             * IT. `sim_light_fire` below is the leader's own verb and rightly
             * credits him; this is the OTHER way a colony gets its fire --
             * inheriting a stranger's own, lit before it ever joined -- and
             * until now that moment wrote no chronicle line at all. */
            sim_chron(sim, (uint8_t)EV_FIRE_LIT, pawn, -1, pw->sfire_tile, 0);
        }
        pw->sfire_fuel = 0u;
        pw->sfire_tile = -1;
    }
    pw->joined      = 1u;
    pw->joined_tick = sim->tick;
    /* It joins with no role, which makes it a general hand: it takes
     * any designated job in the queue. With nothing queued, and no explore
     * order, it keeps to the fire or to his side (idle_step). */
    pw->roles     = 0u;
    pw->path.len  = 0;
    pw->step      = 0;
    pw->idle_wait = 0u;
    /* WHAT THE NEWCOMER KNOWS IS THE COLONY'S FROM NOW ON, AND THAT
     * IS A PATCH RATHER THAN A CIRCLE. A stranger has been living here
     * since it woke and has been accumulating its own knowledge all along
     * (`move_pawns` observes for every living pawn, joined or not); joining
     * makes that person a MEMBER, and the union picks up everything they have
     * seen in one OR. Strangers know their own patch and bring it
     * with them when rallied. */
    vis_set_member(world->vis, pawn, true);
    world_observe(world, pawn, (int)pw->tile,
                  world_sight_radius(world, (int)pw->tile), TW_ROUTE_DIRECT);
    sim_tell(sim, (uint8_t)SEV_RALLIED, pawn, pw->tile, (int16_t)sim->leader);
    sim_chron(sim, (uint8_t)EV_RALLIED, pawn, sim->leader, pw->tile, 0);
    return true;
}

void sim_join_all(sim_t *sim)
{
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim->pawn[p].joined == 0u) { sim->pawn[p].joined_tick = sim->tick; }
        sim->pawn[p].joined = 1u;
    }
}

/* ---- work and designation ---------------------------------------------- */

int sim_player_job_kind(const sim_t *sim, const world_t *world, int32_t tile)
{
    uint8_t k;

    if ((tile < 0) || (tile >= (int32_t)WORLD_CELLS)) { return -1; }
    k = world->kind[tile];
    if (k == (uint8_t)K_VEIN)                     { return JOB_KIND_DIG; }
    if (k == (uint8_t)K_WALL)                     { return JOB_KIND_QUARRY; }
    if (world->prop[tile] == (uint8_t)PROP_TREE)  { return JOB_KIND_CHOP; }
    if (world->prop[tile] == (uint8_t)PROP_REEDS) { return JOB_KIND_CUT; }
    if (world->prop[tile] == (uint8_t)PROP_COCKLES)  { return JOB_KIND_RAKE; }
    if (world->prop[tile] == (uint8_t)PROP_SAMPHIRE) { return JOB_KIND_GATHER; }
    if (sim_camp_building(sim) && sim_is_camp_tile(sim, tile)) {
        return JOB_KIND_BUILD;
    }
    /* The leader can raise the pole himself, like any other work. */
    if ((sim->pole.state == (uint8_t)POLE_BLUEPRINT) && (sim->pole.tile == tile)) {
        return JOB_KIND_RAISE;
    }
    return -1;
}

/* Free job slots, and whether `tile` already has a job of `kind`. */
static int free_slots(const sim_t *sim)
{
    int j;
    int n = 0;

    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        if (sim->job[j].state == (uint8_t)JOB_FREE) { n++; }
    }
    return n;
}

static int has_job(const sim_t *sim, int32_t tile, uint8_t kind)
{
    int j;

    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        if (sim->job[j].state == (uint8_t)JOB_FREE) { continue; }
        if ((sim->job[j].tile == tile) && (sim->job[j].kind == kind)) { return 1; }
    }
    return 0;
}

/* MINE or CHOP: a mark and its job go together. A tile already marked but
 * without a job (older saves, a job freed elsewhere) gets its job back. The
 * last SIM_JOB_RESERVE slots are not for designations, so the camp's build and
 * fetch work always finds room; refused, nothing is marked. */
static int designate_work(sim_t *sim, world_t *world, int32_t tile,
                          uint8_t desig, uint8_t kind)
{
    if ((world->desig[tile] == desig) && has_job(sim, tile, kind)) { return 1; }
    if (free_slots(sim) <= SIM_JOB_RESERVE)                        { return 0; }
    world->desig[tile] = desig;
    sim_add_job_kind(sim, tile, kind);
    return 1;
}

/* Frees every unowned job standing on `tile`; owned work carries on. */
static void clear_open_jobs(sim_t *sim, int32_t tile)
{
    int j;

    for (j = 0; j < SIM_MAX_JOBS; ++j) {
        if (sim->job[j].state == (uint8_t)JOB_FREE)  { continue; }
        if (sim->job[j].tile != tile)                { continue; }
        if (sim->job[j].owner >= 0)                  { continue; }
        sim->job[j].state = (uint8_t)JOB_FREE;
        sim->job[j].was_blocked = 0u;
    }
}

/* THE MARK IS THE COLONY'S OWN DECISION, SO IT IS NOTED WHEREVER THE
 * DECISION LANDS. One wrapper rather than a line at each of the ten `return`s
 * below: a designation path added later gets the note for free, and the
 * alternative is ten chances to forget one. The note is unconditional because
 * it copies whatever `desig` now IS -- on a refusal that is the unchanged old
 * value, which is correct and costs one byte store. */
static int designate_apply(sim_t *sim, world_t *world, int32_t tile,
                           uint8_t desig);

int sim_designate(sim_t *sim, world_t *world, int32_t tile, uint8_t desig)
{
    int ok = designate_apply(sim, world, tile, desig);

    world_note_desig(world, (int)tile);
    return ok;
}

static int designate_apply(sim_t *sim, world_t *world, int32_t tile,
                           uint8_t desig)
{
    uint8_t k;

    if ((tile < 0) || (tile >= (int32_t)WORLD_CELLS)) { return 0; }
    k = world->kind[tile];
    switch (desig) {
    case DESIG_NONE:
        clear_open_jobs(sim, tile);
        world->desig[tile] = DESIG_NONE;
        return 1;
    case DESIG_MINE:
        if (k != (uint8_t)K_WALL) { return 0; }
        return designate_work(sim, world, tile, DESIG_MINE, (uint8_t)JOB_KIND_MINE);
    case DESIG_DIG:
        if (k != (uint8_t)K_VEIN) { return 0; }
        return designate_work(sim, world, tile, DESIG_DIG, (uint8_t)JOB_KIND_DIG);
    case DESIG_CHOP:
        if (world->prop[tile] != (uint8_t)PROP_TREE) { return 0; }
        return designate_work(sim, world, tile, DESIG_CHOP, (uint8_t)JOB_KIND_CHOP);
    case DESIG_CUT:
        if (world->prop[tile] != (uint8_t)PROP_REEDS) { return 0; }
        return designate_work(sim, world, tile, DESIG_CUT, (uint8_t)JOB_KIND_CUT);
    /* A food mark is a standing round: a bed growing back can be marked now
     * and gets its job when it has grown (sim.c: food_round). */
    case DESIG_RAKE:
        if (world->prop[tile] == (uint8_t)PROP_COCKLES_RAKED) { world->desig[tile] = desig; return 1; }
        if (world->prop[tile] != (uint8_t)PROP_COCKLES) { return 0; }
        return designate_work(sim, world, tile, DESIG_RAKE, (uint8_t)JOB_KIND_RAKE);
    case DESIG_GATHER:
        if (world->prop[tile] == (uint8_t)PROP_SAMPHIRE_CUT) { world->desig[tile] = desig; return 1; }
        if (world->prop[tile] != (uint8_t)PROP_SAMPHIRE) { return 0; }
        return designate_work(sim, world, tile, DESIG_GATHER, (uint8_t)JOB_KIND_GATHER);
    case DESIG_STOCK:
    case DESIG_REFUGE:
        if (k != (uint8_t)K_FLOOR)                   { return 0; }
        if ((desig == DESIG_STOCK) && sim_is_camp_tile(sim, tile)) { return 0; }
        world->desig[tile] = desig;
        return 1;
    default:
        return 0;
    }
}

/* ---- materials ---------------------------------------------------------- */

uint32_t sim_colony_stock(const sim_t *sim, const world_t *world, int kind)
{
    uint32_t sum = 0u;
    int      i;

    (void)sim;
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (world->desig[i] != DESIG_STOCK) { continue; }
        sum += world_items(world, i, kind);
    }
    return sum;
}

uint8_t sim_pawn_carry_kind(const sim_t *sim, int pawn)
{
    if ((pawn < 0) || (pawn >= SIM_MAX_PAWNS)) { return (uint8_t)ITEM_NONE; }
    if (sim->pawn[pawn].carry == 0u)           { return (uint8_t)ITEM_NONE; }
    return sim->pawn[pawn].carry_kind;
}

/* ---- the camp ----------------------------------------------------------- */

int sim_colony_found(const sim_t *sim)
{
    int found = 0;
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim->pawn[p].joined != 0u) { found++; }   /* joined stays set in death */
    }
    return found;
}

int sim_colony_living(const sim_t *sim)
{
    int living = 0;
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        if ((sim->pawn[p].joined != 0u) && (sim->pawn[p].alive != 0u)) { living++; }
    }
    return living;
}

/* Tenure is the only claim until the colony's assent is designed:
 * nobody has been named, so the one who has been here longest carries on. */
int sim_successor(const sim_t *sim)
{
    int best = -1;
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        const pawn_t *pw = &sim->pawn[p];

        if ((p == sim->leader) || (pw->joined == 0u) || (pw->alive == 0u)) { continue; }
        if ((best < 0) || (pw->joined_tick < sim->pawn[best].joined_tick)) { best = p; }
    }
    return best;
}

bool sim_camp_building(const sim_t *sim)
{
    return (sim->camp.state == (uint8_t)CAMP_BLUEPRINT) ||
           ((sim->camp.state == (uint8_t)CAMP_DONE) &&
            (sim->camp.screen == (uint8_t)SCREEN_BEGUN));
}

bool sim_can_screen(const sim_t *sim)
{
    return (sim->run_over == 0u) && (sim->leader >= 0) &&
           (sim->pawn[sim->leader].alive != 0u) &&
           (sim->camp.state == (uint8_t)CAMP_DONE) &&
           (sim->camp.screen == (uint8_t)SCREEN_NONE);
}

/* The finished camp's bill starts over as the windbreak's. */
bool sim_begin_screen(sim_t *sim)
{
    if (!sim_can_screen(sim)) { return false; }
    sim->camp.screen   = (uint8_t)SCREEN_BEGUN;
    sim->camp.progress = 0u;
    (void)memset(sim->camp.have, 0, sizeof sim->camp.have);
    sim->ready[FIRESIDE_REED] = 0u;
    sim->ready[FIRESIDE_CLAY] = 0u;
    sim_tell(sim, (uint8_t)SEV_SCREEN_BEGUN, sim->leader, sim->camp.centre, 0);
    return true;
}

int sim_camp_need(const sim_t *sim, int item)
{
    if ((sim->camp.state == (uint8_t)CAMP_DONE) && sim_camp_building(sim)) {
        if (item == ITEM_REED) { return (int)SIM_SCREEN_REED; }
        if (item == ITEM_CLAY) { return (int)SIM_SCREEN_CLAY; }
        return 0;
    }
    {
    int found = sim_colony_found(sim);
    int extra = (found > SIM_CAMP_HEADS_FREE) ? (found - SIM_CAMP_HEADS_FREE) : 0;

    if (item == ITEM_WOOD)  { return (int)SIM_CAMP_WOOD + (extra * (int)SIM_CAMP_WOOD_PER_HEAD); }
    if (item == ITEM_CLAY)  { return (int)SIM_CAMP_CLAY + (extra * (int)SIM_CAMP_CLAY_PER_HEAD); }
    if (item == ITEM_REED)  { return (int)SIM_CAMP_REED + (extra * (int)SIM_CAMP_REED_PER_HEAD); }
    if (item == ITEM_STONE) { return (int)SIM_CAMP_STONE; }
    }
    return 0;
}

bool sim_camp_supplied(const sim_t *sim)
{
    int k;

    if (sim->camp.state == (uint8_t)CAMP_NONE) { return false; }
    for (k = ITEM_NONE + 1; k < ITEM_KINDS; ++k) {
        if ((int)sim->camp.have[k] < sim_camp_need(sim, k)) { return false; }
    }
    return true;
}

bool sim_spring_reaches(const world_t *world, int32_t tile)
{
    if ((tile < 0) || (tile >= (int32_t)WORLD_CELLS)) { return false; }
    return world_band(world, (int)tile) < (uint16_t)world->site.tide_bands;
}

/* WHERE THE COLONY BELIEVES THE SPRING TIDES STOP.
 *
 * ONE SCALAR: the highest water anybody watched,
 * plus `SIM_SAFE_MARGIN`. `sim_spring_reaches` above is the same question
 * asked of the WORLD, and the two are deliberately different functions rather
 * than one with a flag -- the callers that must read truth (the water, the
 * drift, the way-home map) and the callers that must read belief (the bell,
 * the camp, where to lie down) are a fixed list, and a flag would let a new
 * caller pick by accident.
 *
 * `[IT INCLUDES THE TIDE THEY ARE WATCHING NOW, not only the marks they have
 * kept.]` `hw_mark` is the kept mark and only moves at the turn, because that
 * is when a tide is finished and can be counted; `watch_high` is the highest
 * water anybody has been looking at during THIS cycle. The belief is the
 * larger, which is the same set of observations `hw_mark` is built from,
 * merely believed as soon as it is seen rather than at the end of the tide --
 * a colonist who has just watched the water come higher than he has ever seen
 * it does not wait for the turn before deciding to stand further up. The pair
 * is monotonic across the turn, because the turn folds `watch_high` into
 * `hw_mark` before clearing it, so nothing the colony believes is ever
 * unlearned.
 *
 * `[BEFORE ANYBODY HAS SEEN THE WATER AT ALL THERE IS NO BELIEF, AND THAT IS
 * THE POINT.]` 0 here means every tile passes: the bell finds safe ground
 * underfoot, the camp is refused nowhere, and a colonist will bed down on the
 * strandline. A colony that has not looked at the sea does not know where it
 * comes to, and that consequence is built deliberately rather than
 * avoided. The local instinct is what remains, and it reads depth at the
 * feet, which needs no knowledge at all. In play it is a short window: the
 * first watch sample with anybody in sight of water ends it. */
uint8_t sim_safe_band(const sim_t *sim)
{
    unsigned band = sim->hw_mark;

    if ((unsigned)sim->watch_high > band) { band = sim->watch_high; }
    if (band == 0u) { return 0u; }
    band += (unsigned)SIM_SAFE_MARGIN;
    return (uint8_t)((band > 255u) ? 255u : band);
}

bool sim_believed_safe(const sim_t *sim, const world_t *world, int32_t tile)
{
    if ((tile < 0) || (tile >= (int32_t)WORLD_CELLS)) { return false; }
    return world_band(world, (int)tile) >= (uint16_t)sim_safe_band(sim);
}

/* THE TWO READINGS OF WHAT THE COLONY HOLDS.
 *
 * Both were the CHART's and both are here now, for the same reason: the sim
 * raises `overworld_t.know` off them, the chart draws off them, and a second
 * copy of either would be a second answer to the same question. Neither is
 * per-tick -- `sim_world_known` asks every `SIM_CHART_EVERY` ticks and the
 * chart asks when it is opened.
 *
 * LAND IS GROUND THE SEA DOES NOT OWN: `SITE_HYDRO_PERMANENT` is water at
 * every state of the tide, and the flats are land you can walk on at low
 * water. Counted over the PLAY AREA only, so the margin's frame is not part
 * of the island. */
int sim_home_known_pct(const world_t *world)
{
    int all   = 0;
    int known = 0;
    int row;

    for (row = WORLD_MARGIN; row < (WORLD_MARGIN + WORLD_PLAY_H); ++row) {
        int col;

        for (col = WORLD_MARGIN; col < (WORLD_MARGIN + WORLD_PLAY_W); ++col) {
            int t = world_idx(col, row);

            if (site_hydro_zone(&world->site, world_band(world, t)) ==
                SITE_HYDRO_PERMANENT) {
                continue;
            }
            all++;
            if (vis_seen(world->vis, t, TW_VIEWER_COLONY)) { known++; }
        }
    }
    return (all > 0) ? ((known * 100) / all) : 0;
}

/* THE EYE IS THE HIGHEST GROUND IN THE COLONY'S MAP, in
 * tenths of a metre -- not the island's relief, which is what they could see
 * from if they had climbed it, and not the leader's feet, which is where one
 * person happens to be standing. Known and not stood on, deliberately:
 * presence reveals a radius, so a hill on your map is a hill you have been
 * close enough to walk up. Tenths because a whole-metre eye moves in steps a
 * colony takes days to climb and the horizon's square root cannot see them. */
uint16_t sim_colony_eye_dm(const world_t *world)
{
    uint16_t top = 0u;
    int      t;

    for (t = 0; t < WORLD_CELLS; ++t) {
        if (world->height[t] <= top)                    { continue; }
        if (!vis_seen(world->vis, t, TW_VIEWER_COLONY)) { continue; }
        top = world->height[t];
    }
    return (uint16_t)(((uint32_t)top * (uint32_t)world->site.relief_m * 10u) /
                      (uint32_t)SITE_HEIGHT_SPAN_UNITS);
}

bool sim_is_camp_tile(const sim_t *sim, int32_t tile)
{
    int dc;
    int dr;

    if ((sim->camp.state == (uint8_t)CAMP_NONE) || (sim->camp.centre < 0)) {
        return false;
    }
    if ((tile < 0) || (tile >= (int32_t)WORLD_CELLS)) { return false; }
    dc = ((int)tile % WORLD_W) - ((int)sim->camp.centre % WORLD_W);
    dr = ((int)tile / WORLD_W) - ((int)sim->camp.centre / WORLD_W);
    return (dc >= -1) && (dc <= 1) && (dr >= -1) && (dr <= 1);
}

/* Is anything standing on `t` that a camp cannot be built over? */
static int camp_tile_blocked(const sim_t *sim, const world_t *world, int t)
{
    uint8_t k = world->kind[t];
    int     p;

    if ((k != (uint8_t)K_FLOOR) && (k != (uint8_t)K_RUBBLE)) { return 1; }
    if (world->prop[t] != (uint8_t)PROP_NONE)                { return 1; }
    if (world_items_all(world, t) != 0u)                     { return 1; }
    if ((world->desig[t] != DESIG_NONE) && (world->desig[t] != DESIG_REFUGE)) {
        return 1;
    }
    /* The leader stands inside his own camp to place it; anyone else in the
     * way blocks it. */
    for (p = 0; p < sim->pawn_n; ++p) {
        if (p == sim->leader)                     { continue; }
        if (sim->pawn[p].alive == 0u)             { continue; }
        if ((int)sim->pawn[p].tile == t)          { return 1; }
    }
    return 0;
}

int sim_camp_check(const sim_t *sim, const world_t *world, int32_t centre)
{
    int col;
    int row;
    int dr;
    int wet = 0;
    int blocked = 0;

    if (sim->camp.state != (uint8_t)CAMP_NONE)            { return CAMP_ERR_ALREADY; }
    if ((centre < 0) || (centre >= (int32_t)WORLD_CELLS)) { return CAMP_ERR_OFFMAP; }
    col = (int)centre % WORLD_W;
    row = (int)centre / WORLD_W;
    if ((col - 1 < WORLD_MARGIN) || (col + 1 >= WORLD_W - WORLD_MARGIN) ||
        (row - 1 < WORLD_MARGIN) || (row + 1 >= WORLD_H - WORLD_MARGIN)) {
        return CAMP_ERR_OFFMAP;
    }
    for (dr = -1; dr <= 1; ++dr) {
        int dc;

        for (dc = -1; dc <= 1; ++dc) {
            int t = world_idx(col + dc, row + dr);

            /* AS FAR AS THE COLONY KNOWS. The refusal says the
             * spring tides reach this ground and reads the colony's own mark,
             * not the site's true spring high, so a colony that has
             * not yet watched a spring will let its camp stand somewhere a
             * spring later covers. The words do not change: the colony is
             * stating what it believes, which is all a colony can state. */
            if (!sim_believed_safe(sim, world, (int32_t)t))        { wet = 1; }
            /* And a camp raised after a storm goes above what the storm did. */
            if (world_band(world, t) < (uint16_t)sim->storm_mark)  { wet = 1; }
            if (camp_tile_blocked(sim, world, t) != 0)             { blocked = 1; }
        }
    }
    if (wet != 0)     { return CAMP_ERR_TOO_WET; }
    if (blocked != 0) { return CAMP_ERR_BLOCKED; }
    return CAMP_OK;
}

bool sim_camp_gate_open(const sim_t *sim)
{
    if ((sim->first_wood == 0u) || (sim->first_stone == 0u) ||
        (sim->first_clay == 0u) || (sim->first_reed == 0u)) { return false; }
    if (sim->fire_ever == 0u)                                { return false; }
    /* Everyone found, alive or dead: a body found counts, so a stranger who
     * dies unseen is a walk to find, not a run with no camp. */
    {
        int p;

        for (p = 0; p < sim->pawn_n; ++p) {
            if (sim->pawn[p].joined != 0u)     { continue; }
            if (sim_body_found(sim, p))        { continue; }
            return false;
        }
    }
    return sim->tides_watched >= 1u;
}

bool sim_place_camp(sim_t *sim, world_t *world, int32_t centre)
{
    /* A finished run, or a dead leader, places nothing. With no leader at all
     * (a test harness) the camp is still allowed. */
    if (sim->run_over != 0u) { return false; }
    if ((sim->leader >= 0) && (sim->pawn[sim->leader].alive == 0u)) { return false; }
    if (sim_camp_check(sim, world, centre) != CAMP_OK) { return false; }
    (void)memset(&sim->camp, 0, sizeof sim->camp);
    sim->camp.centre = centre;
    sim->camp.state  = (uint8_t)CAMP_BLUEPRINT;
    sim_tell(sim, (uint8_t)SEV_CAMP_BEGUN, sim->leader, centre, 0);
    sim_chron(sim, (uint8_t)EV_CAMP_BEGUN, sim->leader, -1, centre, 0);
    return true;
}

/* ---- THE TIDE POLE ------------------------------------------------------
 *
 * The camp's shape at a quarter the size: check, place, supply, raise. What is
 * different is the SITING: a camp is
 * refused where the water reaches and a pole is refused where it does not. */

int sim_pole_need(int item)
{
    if (item == ITEM_WOOD)  { return (int)SIM_POLE_WOOD; }
    if (item == ITEM_STONE) { return (int)SIM_POLE_STONE; }
    return 0;
}

bool sim_pole_supplied(const sim_t *sim)
{
    int k;

    if (sim->pole.state == (uint8_t)POLE_NONE) { return false; }
    for (k = ITEM_NONE + 1; k < ITEM_KINDS; ++k) {
        if ((int)sim->pole.have[k] < sim_pole_need(k)) { return false; }
    }
    return true;
}

bool sim_pole_stands(const sim_t *sim)
{
    return sim->pole.state == (uint8_t)POLE_UP;
}

/* Is anything standing on `t` that a pole cannot be driven through? The camp's
 * own test, minus the leader exception -- he does not stand inside a one-tile
 * blueprint -- and plus the camp itself, because a pole in the hearth is not a
 * siting decision anybody meant to make. */
static int pole_tile_blocked(const sim_t *sim, const world_t *world, int t)
{
    uint8_t k = world->kind[t];
    int     p;

    if ((k != (uint8_t)K_FLOOR) && (k != (uint8_t)K_RUBBLE)) { return 1; }
    if (world->prop[t] != (uint8_t)PROP_NONE)                { return 1; }
    if (world_items_all(world, t) != 0u)                     { return 1; }
    if (world->desig[t] != DESIG_NONE)                       { return 1; }
    if (sim_is_camp_tile(sim, (int32_t)t))                   { return 1; }
    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim->pawn[p].alive == 0u)    { continue; }
        if ((int)sim->pawn[p].tile == t) { return 1; }
    }
    return 0;
}

int sim_pole_check(const sim_t *sim, const world_t *world, int32_t tile)
{
    int col;
    int row;
    site_hydro_zone_t zone;

    if (sim->pole.state != (uint8_t)POLE_NONE)          { return POLE_ERR_ALREADY; }
    if ((tile < 0) || (tile >= (int32_t)WORLD_CELLS))   { return POLE_ERR_OFFMAP; }
    col = (int)tile % WORLD_W;
    row = (int)tile / WORLD_W;
    if ((col < WORLD_MARGIN) || (col >= WORLD_W - WORLD_MARGIN) ||
        (row < WORLD_MARGIN) || (row >= WORLD_H - WORLD_MARGIN)) {
        return POLE_ERR_OFFMAP;
    }
    /* THE CAMP COMES FIRST, AS A RULE AND NOT AS A PRICE. Pricing the pole so
     * it comes after the camp makes an order LIKELY; six wood
     * and two stone is a bill a colony could meet on day one if it chose to,
     * and then the slice would be a colony with a tide gauge and nowhere to
     * sleep. The intent is the ordering, so the ordering is stated. */
    if (sim->camp.state != (uint8_t)CAMP_DONE)          { return POLE_ERR_NO_CAMP; }
    /* IT MUST STAND WHERE THE WATER COVERS IT. `site_hydro_zone` is the one
     * place that answers what the tide does to a band, so the refusal reads
     * the same rule the generator placed the ground by. */
    zone = site_hydro_zone(&world->site, world_band(world, (int)tile));
    if (zone == SITE_HYDRO_DRY)                         { return POLE_ERR_NEVER_WET; }
    if (zone == SITE_HYDRO_PERMANENT)                   { return POLE_ERR_NEVER_DRY; }
    if (pole_tile_blocked(sim, world, (int)tile) != 0)  { return POLE_ERR_BLOCKED; }
    return POLE_OK;
}

bool sim_place_pole(sim_t *sim, world_t *world, int32_t tile)
{
    if (sim->run_over != 0u) { return false; }
    if ((sim->leader >= 0) && (sim->pawn[sim->leader].alive == 0u)) { return false; }
    if (sim_pole_check(sim, world, tile) != POLE_OK) { return false; }
    (void)memset(&sim->pole, 0, sizeof sim->pole);
    sim->pole.tile  = tile;
    sim->pole.state = (uint8_t)POLE_BLUEPRINT;
    sim->pole.band  = (uint8_t)world_band(world, (int)tile);
    sim_tell(sim, (uint8_t)SEV_POLE_BEGUN, sim->leader, tile, 0);
    sim_chron(sim, (uint8_t)EV_POLE_BEGUN, sim->leader, -1, tile, 0);
    return true;
}

/* WHAT THE POLE SAYS. Between its foot and its top it is a ruler; outside
 * them it is a stick. The band it was footed on is the one recorded when it
 * was sited, not one read back off the ground each time -- the pole does not
 * move when a pit is dug beside it.
 *
 * `[IT READS THE WATER ON ITS OWN TILE, NOT THE WATERLINE.]` A tile is
 * submerged when its band is under the line AND the water can
 * REACH it, and that second condition is the whole game. A pole in a hollow
 * the flood never gets into would otherwise report water that is not there --
 * an instrument reading the tide clock instead of the sea.
 * `world_water_depth` is that rule already answered. */
int sim_pole_read(const sim_t *sim, const world_t *world, sim_pole_read_t *out)
{
    sim_pole_read_t r;
    unsigned        depth;

    (void)memset(&r, 0, sizeof r);
    r.reading = POLE_READ_NONE;
    if (sim->pole.state == (uint8_t)POLE_UP) {
        r.foot  = sim->pole.band;
        r.top   = (uint8_t)((unsigned)sim->pole.band + SIM_POLE_HEIGHT);
        depth   = (unsigned)world_water_depth(world, (int)sim->pole.tile);
        if (depth == 0u)                     { r.reading = POLE_READ_DRY; }
        else if (depth > SIM_POLE_HEIGHT)    { r.reading = POLE_READ_OVER; }
        else {
            r.reading = POLE_READ_ON;
            r.bands   = (uint8_t)depth;
        }
    }
    if (out != NULL) { *out = r; }
    return r.reading;
}

/* ---- the tide, as the gauge reads it ------------------------------------ */

void sim_tide_gauge(const world_t *world, sim_tide_gauge_t *out)
{
    uint32_t phase = world->tide.phase;
    uint32_t hc;       /* the cycle whose high water is next */
    uint32_t k;

    uint32_t half   = site_half_ticks(&world->site);
    uint32_t cyc    = (uint32_t)world->site.cycle_ticks;
    uint32_t period = (uint32_t)world->site.spring_period;

    out->rising = (phase < half) ? 1 : 0;
    if (phase < half) {
        out->ticks_to_high = half - phase;
        hc = world->tide.cycle;
    } else {
        out->ticks_to_high = (cyc - phase) + half;
        hc = world->tide.cycle + 1u;
    }
    out->next_is_spring = site_cycle_is_spring(&world->site, hc,
                                              world_moon_at_cycle(world, hc));
    k = (period - (hc % period)) % period;
    out->ticks_to_spring = out->ticks_to_high + (k * cyc);
}

/* ---- the run's tide-keyed moments, DERIVED FROM THE SITE ------------------
 *
 * The gauge's remaining moments are ARITHMETIC ON THE SITE, not a constant
 * with a compile-time check keeping it honest: a long-period site would
 * otherwise never unlock the gauge, and a short one would hand it over in
 * minutes, which is a fair description of a number written for one tide.
 * (The moment the colony learns the sea is not here at all: it is what the
 * colony has watched, counted below.)
 *
 * THE COMPILE-TIME CHECK BECAME THIS DERIVATION RATHER THAN A RUNTIME CHECK.
 * A guard asserting that a constant equals an expression is a way of keeping a
 * DUPLICATE correct; when the expression can be evaluated directly there is no
 * duplicate to keep, and the guard has nothing left to do. Same arithmetic,
 * same values at the shipped site -- 3000, 15000, 30000 -- and no second copy.
 *
 * `[WHAT THIS IS NOT.]` It does not COUNT SPRING CYCLES LIVED, with a counter
 * in `sim_t` and a save field. That would buy nothing today: the tide runs on
 * an exact period by construction, so cycles lived and ticks elapsed
 * are the same number divided by a constant. It becomes worth its schema field
 * the day something can pause or perturb the tide's clock. */

/* Cycle 0 is a spring on every site, so its high water is the first spring
 * high. A run that woke on the ebb had it before tick 0: 0. */
uint32_t sim_first_spring_high_tick(const world_t *world)
{
    uint32_t half  = site_half_ticks(&world->site);
    uint32_t start = world_tide_start_phase(world);

    return (start < half) ? (half - start) : 0u;
}

/* THE Nth SPRING CYCLE, FOUND BY ASKING THE MOON RATHER THAN BY
 * MULTIPLYING A PERIOD.
 *
 * It used to be `n * spring_period * cycle_ticks`, which was right while the
 * springs were evenly spaced. They are not: the lunar month is not a whole
 * multiple of two cycles (on purpose -- see `WORLD_MOON_HALFDAYS`), so at the
 * shipped site the springs fall on cycles 0, 3, 6, 10 and the gaps alternate.
 * A period times a count would name cycle 4 and there is no spring there.
 *
 * THE SCAN IS BOUNDED AND THE BOUND IS DERIVED, not picked: the longest gap a
 * site can have is `spring_period` cycles (that is what the field means now),
 * so `n + 1` periods is more than enough to hold `n` springs. Capped as well,
 * because a malformed site could make the period large.
 *
 * Returns 0 if it finds nothing, which is cycle 0 -- always a spring, since a
 * run begins at new moon. */
#define SIM_SPRING_SCAN_MAX 64u   /* TUNE: cycles the goal scan will look over */

static uint32_t nth_spring_cycle(const world_t *world, uint32_t n)
{
    uint32_t seen = 0u;
    uint32_t c;

    for (c = 0u; c < SIM_SPRING_SCAN_MAX; ++c) {
        if (site_cycle_is_spring(&world->site, c,
                                 world_moon_at_cycle(world, c)) != 0) {
            if (seen == n) { return c; }
            seen++;
        }
    }
    return 0u;
}

/* The first spring high that can meet the goal: the SIM_GOAL_FIRST_SPRINGth
 * spring the run sees, counting the one at cycle 0 as the first. */
uint32_t sim_goal_spring_tick(const world_t *world)
{
    return site_half_ticks(&world->site) +
           (nth_spring_cycle(world, SIM_GOAL_FIRST_SPRING - 1u)
            * (uint32_t)world->site.cycle_ticks)
           - world_tide_start_phase(world);
}

uint32_t sim_home_warn_ticks(const world_t *world)
{
    return (site_band_step_ticks(&world->site) * SIM_HOME_WARN_NUM)
           / SIM_HOME_WARN_DEN;
}

uint32_t sim_last_dig_ticks(const world_t *world)
{
    return (site_band_step_ticks(&world->site) * SIM_LAST_DIG_NUM)
           / SIM_LAST_DIG_DEN;
}

/* ---- WHAT THE COLONY HAS LEARNED OF THE TIDE -----------------------------
 *
 * THE STAGE IS STATE, NOT A PREDICATE OVER THE CLOCK. It is raised in
 * `tide_learning` (sim.c) at the moment a high water is watched, and read
 * here. A colony that slept
 * through its tides has the same tick as one that watched them and does not
 * know the same sea.
 *
 * `sim_sea_learned` KEEPS ITS NAME, ITS SIGNATURE AND ITS MEANING -- "the
 * colony can predict the tide" -- so the gauge's prediction half and every
 * caller are unchanged. It has simply stopped being a clock. The `world`
 * argument is now unused and is kept: the callers are the game's, the
 * question is about a place, and a signature change buys nothing here. */

int sim_tide_stage(const sim_t *sim)
{
    return (int)sim->tide_stage;
}

bool sim_sea_learned(const sim_t *sim, const world_t *world)
{
    (void)world;
    return sim->tide_stage >= (uint8_t)SIM_TIDE_LEARNED;
}

uint8_t sim_high_water_mark(const sim_t *sim)
{
    return sim->hw_mark;
}

/* WHICH SENTENCE THE PATTERN IS. The GATE is what was watched (`tide_learning`
 * counts it); this is the CONTENT, and the content is the site's regime.
 *
 * `[WHY THE REGIME IS READ AND NOT DERIVED FROM THE MARKS, STATED SO IT IS A
 * FILED LIMIT RATHER THAN AN OVERSIGHT.]` Telling a diurnal inequality from a
 * spring-neap swing by comparing watched high waters alone is defeated at this
 * generator by PHASE LOCK: the shipped site has `spring_period` 2 against two
 * cycles a day, so its springs and neaps alternate tide by tide and read
 * exactly like an inequality. `overworld.c` already knows this -- it forces an
 * ODD spring period on a MIXED sea because at an even period the inequality
 * and the spring rhythm lock -- which is the same fact from the other side.
 * So the honest split is: WHEN is watched, WHAT is the place. */
int sim_tide_rhythm(const world_t *world)
{
    if (world->site.tide_type == (uint8_t)SITE_TIDE_DIURNAL) {
        return SIM_RHYTHM_ONE_A_DAY;
    }
    if (world->site.tide_type == (uint8_t)SITE_TIDE_MIXED) {
        return SIM_RHYTHM_TWO_UNEQUAL;
    }
    return SIM_RHYTHM_TWO_EVEN;
}

/* ---- THE FIRE ------------------------------------------------------------
 *
 * The camp's shape at a tenth the size, and the point of it is that it has no
 * blueprint and no supply phase: a few wood and dry ground, and it is alight
 * the same tick. The thing that keeps people alive on the first
 * evening cannot itself be a project.
 *
 * WHERE IT MAY GO IS ALMOST NOWHERE REFUSED. Ground the tide
 * reaches gets a refusal that SAYS SO and still lets the player do it, because
 * the map does not state height and a hidden option teaches nobody; the
 * water then puts the fire out, which is the lesson arriving as a consequence
 * instead of as a rule. Only two things are hard refusals: ground that is
 * under water NOW, which cannot be lit at all, and a fire already burning. */

/* One of the nine tiles he can reach from where he stands, himself included,
 * or -1 off the map. `i` 0 is his own. */
static int32_t reach_tile(const sim_t *sim, int i)
{
    static const int8_t DC[9] = { 0, 0, 1, 0, -1, 1, 1, -1, -1 };
    static const int8_t DR[9] = { 0, -1, 0, 1, 0, -1, 1, 1, -1 };
    int32_t at  = sim->pawn[sim->leader].tile;
    int     col = ((int)at % WORLD_W) + (int)DC[i];
    int     row = ((int)at / WORLD_W) + (int)DR[i];

    if ((col < 0) || (row < 0) || (col >= WORLD_W) || (row >= WORLD_H)) { return -1; }
    return (int32_t)world_idx(col, row);
}

/* Wood the leader could put on a fire here: his own hands first (his
 * yield goes into his hands and nothing hauls for him), then the tile, then
 * whatever lies within his reach: wood he put down a step away is still his. */
static int fire_wood_in_reach(const sim_t *sim, const world_t *world, int32_t tile)
{
    const pawn_t *pw;
    int           n = 0;
    int           i;

    if ((sim->leader < 0) || (sim->leader >= sim->pawn_n)) { return 0; }
    pw = &sim->pawn[sim->leader];
    if ((pw->carry > 0u) && (pw->carry_kind == (uint8_t)ITEM_WOOD)) {
        n += (int)pw->carry;
    }
    if ((tile >= 0) && (tile < (int32_t)WORLD_CELLS)) {
        n += (int)world_items(world, (int)tile, ITEM_WOOD);
    }
    for (i = 0; i < 9; ++i) {
        int32_t at = reach_tile(sim, i);

        if ((at >= 0) && (at != tile)) { n += (int)world_items(world, (int)at, ITEM_WOOD); }
    }
    return n;
}

int sim_fire_wood(const sim_t *sim, const world_t *world, int32_t tile)
{
    return fire_wood_in_reach(sim, world, tile);
}

int32_t sim_fire_spot(const sim_t *sim, const world_t *world, int32_t tile)
{
    int     r = sim_fire_check(sim, world, tile);
    int32_t soft = -1;
    int     i;

    if ((r != FIRE_ERR_BLOCKED) && (r != FIRE_ERR_WET) && (r != FIRE_ERR_OFFMAP)) { return tile; }
    if ((sim->leader < 0) || (sim->leader >= sim->pawn_n)) { return tile; }
    for (i = 1; i < 9; ++i) {
        int32_t at = reach_tile(sim, i);

        if (at < 0) { continue; }
        r = sim_fire_check(sim, world, at);
        /* Short of wood is short everywhere; that is what he is told. */
        if ((r == FIRE_OK) || (r == FIRE_ERR_NO_WOOD)) { return at; }
        if ((r == FIRE_ERR_TOO_WET) && (soft < 0)) { soft = at; }
    }
    return (soft >= 0) ? soft : tile;
}

int sim_fire_check(const sim_t *sim, const world_t *world, int32_t tile)
{
    int col;
    int row;
    int p;

    if (sim->fire.fuel > 0u)                            { return FIRE_ERR_ALREADY; }
    if ((tile < 0) || (tile >= (int32_t)WORLD_CELLS))   { return FIRE_ERR_OFFMAP; }
    col = (int)tile % WORLD_W;
    row = (int)tile / WORLD_W;
    if ((col < WORLD_MARGIN) || (col >= WORLD_W - WORLD_MARGIN) ||
        (row < WORLD_MARGIN) || (row >= WORLD_H - WORLD_MARGIN)) {
        return FIRE_ERR_OFFMAP;
    }
    if ((world->kind[tile] != (uint8_t)K_FLOOR) &&
        (world->kind[tile] != (uint8_t)K_RUBBLE))       { return FIRE_ERR_BLOCKED; }
    if (world->prop[tile] != (uint8_t)PROP_NONE)        { return FIRE_ERR_BLOCKED; }
    if (world->desig[tile] != DESIG_NONE)               { return FIRE_ERR_BLOCKED; }
    if (sim_is_camp_tile(sim, tile))                    { return FIRE_ERR_BLOCKED; }
    for (p = 0; p < sim->pawn_n; ++p) {
        if (sim->pawn[p].alive == 0u)          { continue; }
        if (sim->pawn[p].tile == tile)         { return FIRE_ERR_BLOCKED; }
    }
    if (world_water_state(world, (int)tile) != WATER_DRY) { return FIRE_ERR_WET; }
    if (sim_storm_blowing(world))                       { return FIRE_ERR_WIND; }
    if (fire_wood_in_reach(sim, world, tile) < (int)SIM_FIRE_LIGHT_WOOD) {
        return FIRE_ERR_NO_WOOD;
    }
    /* THE SOFT ONE, AND IT IS LAST SO THE HARD REASONS SPEAK FIRST. What the
     * colony BELIEVES is safe, not the site's truth: a fire is somewhere
     * to sleep, and where a colony beds down already reads the mark. */
    if (!sim_believed_safe(sim, world, tile))           { return FIRE_ERR_TOO_WET; }
    return FIRE_OK;
}

bool sim_light_fire(sim_t *sim, world_t *world, int32_t tile)
{
    pawn_t  *pw;
    uint32_t want = SIM_FIRE_LIGHT_WOOD;
    int      r;

    if (sim->run_over != 0u)                                        { return false; }
    if ((sim->leader < 0) || (sim->pawn[sim->leader].alive == 0u))  { return false; }
    r = sim_fire_check(sim, world, tile);
    /* FIRE_ERR_TOO_WET is a WARNING and not a refusal: the menu says the
     * tide comes here and the player may light it anyway. */
    if ((r != FIRE_OK) && (r != FIRE_ERR_TOO_WET))                  { return false; }
    /* THE WOOD IS COUNTED BEFORE ANY OF IT IS TAKEN. `sim_fire_check` has
     * already said there is enough, and this says it again for the one reason
     * worth saying it twice: the taking below is in two steps, and a partial
     * take that then failed would burn wood and light nothing. */
    if (fire_wood_in_reach(sim, world, tile) < (int)SIM_FIRE_LIGHT_WOOD) { return false; }
    pw = &sim->pawn[sim->leader];
    /* His hands first, then the pile at his feet, as everywhere. */
    if ((pw->carry > 0u) && (pw->carry_kind == (uint8_t)ITEM_WOOD)) {
        uint32_t take = ((uint32_t)pw->carry < want) ? (uint32_t)pw->carry : want;

        pw->carry = (uint8_t)((uint32_t)pw->carry - take);
        if (pw->carry == 0u) { pw->haul_state = (uint8_t)HAUL_NONE; }
        want -= take;
    }
    if (want > 0u) {
        uint8_t *layer = world_item_layer(world, ITEM_WOOD);
        int      i;

        if (layer == NULL) { return false; }
        for (i = -1; (i < 9) && (want > 0u); ++i) {
            int32_t  at = (i < 0) ? tile : reach_tile(sim, i);
            uint32_t take;

            if (at < 0) { continue; }
            take = ((uint32_t)layer[at] < want) ? (uint32_t)layer[at] : want;
            layer[at] = (uint8_t)((uint32_t)layer[at] - take);
            want -= take;
        }
    }
    if (want > 0u) { return false; }   /* counted above: cannot happen */
    sim->fire.tile = tile;
    sim->fire.fuel = (uint16_t)(SIM_FIRE_LIGHT_WOOD * SIM_HEARTH_WOOD_TICKS);
    sim->wood_to_hearth += SIM_FIRE_LIGHT_WOOD;
    sim->fire_ever = 1u;
    sim_tell(sim, (uint8_t)SEV_FIRE_LIT, sim->leader, tile, 0);
    sim_chron(sim, (uint8_t)EV_FIRE_LIT, sim->leader, -1, tile, 0);
    return true;
}

/* MORE WOOD ON THE FIRE, from the leader's hands. A colonist keeps it fed
 * too (sim.c, `fire_feed_step`); this is the player's own way. */
bool sim_feed_fire(sim_t *sim, int32_t tile)
{
    pawn_t  *pw;
    uint32_t room;
    uint32_t put;

    if (sim->run_over != 0u)                                        { return false; }
    if ((sim->leader < 0) || (sim->pawn[sim->leader].alive == 0u))  { return false; }
    if ((sim->fire.fuel == 0u) || (sim->fire.tile != tile))         { return false; }
    pw = &sim->pawn[sim->leader];
    if ((pw->carry == 0u) || (pw->carry_kind != (uint8_t)ITEM_WOOD)) { return false; }
    room = ((uint32_t)SIM_FIRE_MAX_WOOD * SIM_HEARTH_WOOD_TICKS);
    if ((uint32_t)sim->fire.fuel >= room) { return false; }
    room = (room - (uint32_t)sim->fire.fuel) / SIM_HEARTH_WOOD_TICKS;
    if (room == 0u) { return false; }
    put = ((uint32_t)pw->carry < room) ? (uint32_t)pw->carry : room;
    pw->carry = (uint8_t)((uint32_t)pw->carry - put);
    if (pw->carry == 0u) { pw->haul_state = (uint8_t)HAUL_NONE; }
    sim->fire.fuel = (uint16_t)((uint32_t)sim->fire.fuel + (put * SIM_HEARTH_WOOD_TICKS));
    sim->wood_to_hearth += put;
    return true;
}
