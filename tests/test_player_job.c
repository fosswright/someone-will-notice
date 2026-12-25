/* THE LEADER DOES THE WORK HIMSELF: player-initiated work.
 *
 * The leader is already a worker. What remains is the distinction between work
 * he was GIVEN and work the player CHOSE, and this is the observable half of
 * that: a job that exists, a tile that changes, and the leader's own hand on
 * it.
 *
 * THE THIRD CLAUSE IS THE ONE THAT MATTERS AND IT IS WHY THIS FILE EXISTS.
 * "The tile changed" passes whether the LEADER mined it or a colonist wandered
 * over and mined it first -- the vein disappears either way, `mined` rises
 * either way, and the test would report a pass for a feature that did nothing.
 * So the assertion is on the MINING LOG, which records WHICH PAWN
 * dug: `mine_pawn`. Nothing else in the sim distinguishes the two stories. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "sim.h"
#include "world.h"
#include "worldgen.h"

static int fails;

static void check(int cond, const char *what);

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

/* A vein the leader can actually get to, found rather than assumed: a K_VEIN
 * with a walkable neighbour that connectivity says he can reach from where he
 * stands. Returns -1 if the world has none, which is a precondition failure
 * rather than a pass. */
static int32_t reachable_vein(const world_t *w, int32_t from);

/* The four neighbours, in the same fixed N, E, S, W order `adjacent_stand`
 * uses -- so this finds a tile the sim would also accept, rather than a tile
 * that merely looks adjacent. */
static const int NBR_DC[4] = {  0,  1,  0, -1 };
static const int NBR_DR[4] = { -1,  0,  1,  0 };

static int stands_beside(const world_t *w, int i, int32_t from);

static int stands_beside(const world_t *w, int i, int32_t from)
{
    int col = i % WORLD_W;
    int row = i / WORLD_W;
    int d;

    for (d = 0; d < 4; ++d) {
        int c = col + NBR_DC[d];
        int r = row + NBR_DR[d];
        int n;

        if ((c < 0) || (c >= WORLD_W) || (r < 0) || (r >= WORLD_H)) { continue; }
        n = world_idx(c, r);
        if (!world_is_walkable(w, n))      { continue; }
        if (!conn_reachable((int)from, n)) { continue; }
        return 1;
    }
    return 0;
}

static int32_t reachable_vein(const world_t *w, int32_t from)
{
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        if (w->kind[i] != (uint8_t)K_VEIN) { continue; }
        if (stands_beside(w, i, from))     { return (int32_t)i; }
    }
    return -1;
}


/* THE TARGET IS THE TILE HE FACES, NOT THE ONE HE STANDS ON.
 *
 * FACING MUST PERSIST PAST THE RELEASE and that is the whole reason it is a
 * separate field from `leader_dcol`. He is not holding a direction when he
 * opens the menu -- if the target were derived from the HELD direction it
 * would be his own tile every time, which is wrong. */
static void check_facing(sim_t *s, world_t *w, int leader);

static void check_facing(sim_t *s, world_t *w, int leader)
{
    sim_profile_t prof;
    int32_t       here;
    int32_t       faced;
    int           t;

    (void)memset(&prof, 0, sizeof prof);

    /* BEFORE HE HAS WALKED ANYWHERE he must still face something. Zero would
     * make the faced tile his OWN, and the first menu would offer verbs for
     * the ground under his feet. */
    here  = s->pawn[leader].tile;
    faced = sim_leader_faced_tile(s, w);
    check(faced != here, "a leader who has not moved still faces a NEIGHBOUR, "
                         "not his own tile");
    check(faced == (int32_t)(here + WORLD_W),
          "and the default facing is SOUTH -- the pose the sprite is drawn in");

    /* Walk EAST, then LET GO. Facing must survive the release. */
    for (t = 0; t < SIM_MOVE_TICKS * 2; ++t) {
        sim_leader_hold(s, 1, 0);
        sim_tick(s, w, &prof);
    }
    for (t = 0; t < SIM_MOVE_TICKS * 3; ++t) {
        sim_leader_hold(s, 0, 0);
        sim_tick(s, w, &prof);
    }
    check((s->leader_dcol == 0) && (s->leader_drow == 0),
          "PRECONDITION: nothing is held -- this is the state he opens the "
          "menu in");
    here  = s->pawn[leader].tile;
    faced = sim_leader_faced_tile(s, w);
    (void)printf("      after walking east and releasing: tile %d, faces %d "
                 "(%+d)\n", (int)here, (int)faced, (int)(faced - here));
    check(faced == (here + 1),
          "FACING PERSISTS PAST THE RELEASE -- he still faces east with "
          "nothing held");

    /* And it follows a change of direction. */
    for (t = 0; t < SIM_MOVE_TICKS * 2; ++t) {
        sim_leader_hold(s, 0, -1);
        sim_tick(s, w, &prof);
    }
    sim_leader_hold(s, 0, 0);
    here  = s->pawn[leader].tile;
    faced = sim_leader_faced_tile(s, w);
    check(faced == (here - WORLD_W), "and it follows a turn");

    /* THE -1 CONTRACT, PINNED BEFORE ITS FIRST REAL CONSUMER EXISTS.
     *
     * `sim_leader_faced_tile` returns -1 for no leader and for a faced tile off
     * the map. Today the only callers are tests, so the contract is harmless
     * documentation. The highlight and the menu are the first real ones --
     * and a highlight that draws at `world_idx(-1)` is a MEMORY FAULT, not a
     * look defect, so it would not present as the render-path problem anyone
     * would be hunting.
     *
     * AND THE CASE IS REACHABLE BY A PLAYER ON THE FIRST SCREEN: standing on
     * row 0 and facing north. The tile is written directly here because
     * worldgen does not put a pawn there -- the harness is constructing a
     * position the game can reach, not one it invents. */
    {
        int32_t saved = s->pawn[leader].tile;

        /* EVERY CASE FIRST FACES SOMEWHERE IN BOUNDS, THEN TURNS OFF THE MAP.
         *
         * The first
         * draft asserted the off-map direction while the leader was
         * ALREADY facing that way -- so the assert was filled in identically
         * whether or not `sim_leader_hold` had updated facing at all. It
         * proved the BOUNDS TEST and nothing else, and the control run could
         * not show it because the control broke the bounds test, which is not
         * what those asserts depended on.
         *
         * With a contrasting facing first, a stale direction lands IN BOUNDS
         * and every assert has something to fail against. */

        s->pawn[leader].tile = (int32_t)world_idx(5, 0);
        sim_leader_hold(s, 0, 1);                 /* south: in bounds */
        sim_leader_hold(s, 0, -1);                /* turn north: off the map */
        check(sim_leader_faced_tile(s, w) == -1,
              "facing NORTH from row 0 is off the map and returns -1");

        s->pawn[leader].tile = (int32_t)world_idx(0, 5);
        sim_leader_hold(s, 1, 0);                 /* east: in bounds */
        sim_leader_hold(s, -1, 0);                /* turn west: off the map */
        check(sim_leader_faced_tile(s, w) == -1,
              "facing WEST from column 0 returns -1");

        /* LAST COLUMN BUT NOT THE LAST ROW. At the corner a facing stuck at
         * the SOUTH default is also off the map, and the assert would pass on
         * that instead. */
        s->pawn[leader].tile = (int32_t)world_idx(WORLD_W - 1, 5);
        sim_leader_hold(s, -1, 0);                /* west: in bounds */
        sim_leader_hold(s, 1, 0);                 /* turn east: off the map */
        check(sim_leader_faced_tile(s, w) == -1,
              "facing EAST from the last column returns -1");

        /* OFF THE EAST EDGE for the south case, so a stale EAST facing would
         * be in bounds. At the corner it would also be -1 and the assert would
         * pass on the wrong evidence. */
        /* `[THIS ONE CANNOT DISCRIMINATE A FACING THAT NEVER UPDATES, AND THE
         * LIMIT IS INHERENT RATHER THAN A GAP TO CLOSE.]` The default facing
         * IS south, so "facing south" and "facing was never set" are the same
         * state at this position, and no arrangement of holds separates them.
         * It still discriminates the bounds test, which is what it is for.
         * Stated rather than engineered around, because contriving a pass here
         * would hide that the case is weaker than the three above it. */
        s->pawn[leader].tile = (int32_t)world_idx(5, WORLD_H - 1);
        sim_leader_hold(s, 0, -1);                /* north: in bounds */
        sim_leader_hold(s, 0, 1);                 /* turn south: off the map */
        check(sim_leader_faced_tile(s, w) == -1,
              "facing SOUTH from the last row returns -1");

        s->pawn[leader].tile = saved;
        sim_leader_hold(s, 0, 1);
    }

    /* And with nobody driving at all. */
    {
        int was = s->leader;

        sim_set_leader(s, -1);
        check(sim_leader_faced_tile(s, w) == -1,
              "with no leader there is no faced tile");
        sim_set_leader(s, was);
    }
}

/* NIGHT: WHAT THE DARK REFUSES, AND THAT IT SAYS WHICH.
 *
 * THE CLAIM UNDER TEST IS NOT "night exists": a hidden option
 * teaches nobody, so every job the dark closes must come back with its OWN
 * refusal value -- the missing blue, the worksite that will not fit in three
 * lux, the edge a 2.7 Hz flicker will not hold. A single false, or one shared
 * "refused", would leave the screen with nothing to say and would PASS a test
 * written only against "he cannot do it".
 *
 * AND THE OTHER HALF: THE LEADER IS NOT REFUSED FOR BEING
 * ALONE OR FAR FROM THE FIRE. The player may continue work at night if they
 * want, but it comes with real danger. Those two are the COLONY's rules and
 * they are asked of `sim_night_colony_work`.
 *
 * The clock is wound by hand rather than played: this is about the hour, and
 * running 7,000 ticks of colony to reach it would make the case about
 * everything else that happens in a day. */
static void t_night(sim_t *s, world_t *w, int leader);

static void t_night(sim_t *s, world_t *w, int leader)
{
    int32_t here = s->pawn[leader].tile;
    int32_t tree = -1;
    int32_t clay = -1;
    int     i;

    /* Dawn first: the same tiles must be WORKABLE by day, or a refusal at
     * night says nothing about night. */
    s->tick = 100u;
    check(sim_is_night(s) == 0, "night: tick 100 is daylight");
    check(sim_dark_at(s, w, here) == 0u, "night: and nothing is dark in it");

    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((tree < 0) && (w->prop[i] == (uint8_t)PROP_TREE) &&
            vis_seen(w->vis, i, TW_VIEWER_COLONY) &&
            (stands_beside(w, i, here) != 0)) { tree = (int32_t)i; }
        if ((clay < 0) && (w->kind[i] == (uint8_t)K_VEIN) &&
            (stands_beside(w, i, here) != 0)) { clay = (int32_t)i; }
    }

    /* Sundown. `SIM_SLEEP_TICK` is past the dusk ramp and before the sleep
     * ends, so the light is fully gone. */
    s->tick = (uint32_t)SIM_SLEEP_TICK - 1u;
    check(sim_is_night(s) != 0, "night: the sun is down before they lie down");
    check(sim_dark_at(s, w, -1) > 0u, "night: and it is dark away from any fire");

    /* AND THEY ARE HIS TO TAKE AT NIGHT NOW, by the light the place
     * has. Under a full moon away from any fire, the tree and the clay bed
     * are his; the COLONY is still refused both, for the kind's own reason. */
    w->moon = (uint32_t)WORLD_MOON_HALF;
    if (clay >= 0) {
        check(sim_night_work(s, w, (uint8_t)JOB_KIND_DIG, clay) == NIGHT_WORK_NO_COLOUR,
              "night: the colony is still refused a clay bed BECAUSE FIRELIGHT "
              "HAS NO BLUE");
        check(sim_leader_night_work(s, w, (uint8_t)JOB_KIND_DIG, clay) == NIGHT_WORK_MOON,
              "night: the leader digs it by moonlight, at the moonlit rate");
        check(sim_player_job(s, w, clay) == PLAYER_JOB_OK,
              "night: and pointing him at it GIVES HIM THE WORK");
        sim_player_job_cancel(s);
    }
    if (tree >= 0) {
        check(sim_night_work(s, w, (uint8_t)JOB_KIND_CHOP, tree) == NIGHT_WORK_NO_EDGE,
              "night: the colony is still refused felling BECAUSE THE FLICKER "
              "WILL NOT HOLD AN EDGE");
        check(sim_player_job(s, w, tree) == PLAYER_JOB_OK,
              "night: the leader may fell it");
        sim_player_job_cancel(s);
    }
    {
        static const uint8_t kinds[] = {
            (uint8_t)JOB_KIND_CHOP, (uint8_t)JOB_KIND_CUT, (uint8_t)JOB_KIND_DIG,
            (uint8_t)JOB_KIND_MINE, (uint8_t)JOB_KIND_BUILD
        };
        unsigned k;

        for (k = 0u; k < (unsigned)(sizeof kinds / sizeof kinds[0]); ++k) {
            check(sim_night_closed(sim_night_work(s, w, kinds[k], here)) != 0,
                  "night: chop, cut, dig, mine and build stay closed to the colony");
            check(sim_night_rate_16(sim_leader_night_work(s, w, kinds[k], here)) ==
                      SIM_NIGHT_MOON_RATE_16,
                  "night: and are the leader's at the moonlit rate away from a fire");
        }
    }
    /* BESIDE A FIRE TOO: firelight won't carry an edge or a worksite,
     * so his chop, cut, dig, mine and build go at the moonlit rate there as
     * well -- with or without a moon. Hauling at the fire keeps the fire rate. */
    {
        static const uint8_t kinds[] = {
            (uint8_t)JOB_KIND_CHOP, (uint8_t)JOB_KIND_CUT, (uint8_t)JOB_KIND_DIG,
            (uint8_t)JOB_KIND_MINE, (uint8_t)JOB_KIND_BUILD
        };
        sim_fire_t was = s->fire;
        unsigned   k;
        unsigned   m;

        s->fire.tile = here;
        s->fire.fuel = (uint16_t)SIM_HEARTH_WOOD_TICKS;
        for (m = 0u; m < 2u; ++m) {
            w->moon = (m == 0u) ? (uint32_t)WORLD_MOON_HALF : 0u;
            for (k = 0u; k < (unsigned)(sizeof kinds / sizeof kinds[0]); ++k) {
                check(sim_leader_night_work(s, w, kinds[k], here) == NIGHT_WORK_MOON,
                      "night: beside a fire his chop/cut/dig/mine/build are open");
                check(sim_night_rate_16(sim_leader_night_work(s, w, kinds[k], here)) ==
                          SIM_NIGHT_MOON_RATE_16,
                      "night: and go at the moonlit rate, 6/16, not the fire's");
            }
            check(sim_night_rate_16(sim_leader_night_work(s, w, (uint8_t)JOB_KIND_HAUL,
                                                          here)) == SIM_NIGHT_FIRE_RATE_16,
                  "night: carrying at the fire keeps the fire rate");
        }
        s->fire = was;
        w->moon = (uint32_t)WORLD_MOON_HALF;
    }
    /* THE LIGHT STILL REFUSES HIM: a new moon away from the fire is the same
     * refusal a rake gets, and it names the dark, not the kind. */
    w->moon = 0u;
    if (tree >= 0) {
        sim_fire_t was = s->fire;

        /* With no fire anywhere a tree under his hand is the one exception:
         * a first night without wood has no other way out. */
        s->fire.fuel = 0u;
        check(sim_leader_night_work(s, w, (uint8_t)JOB_KIND_CHOP, tree) == NIGHT_WORK_MOON,
              "night: with no moon and no fire he can still fell a tree");
        check(sim_leader_night_work(s, w, (uint8_t)JOB_KIND_CUT, tree) == NIGHT_WORK_NO_MOON,
              "night: and only a tree");
        s->fire.tile = (tree > (int32_t)(WORLD_CELLS / 2)) ? world_idx(4, 4)
                                                          : world_idx(WORLD_W - 5, WORLD_H - 5);
        s->fire.fuel = (uint16_t)SIM_HEARTH_WOOD_TICKS;
        check(sim_player_job(s, w, tree) == PLAYER_JOB_NIGHT_DARK,
              "night: with no moon he is refused for the dark, not the edge");
        s->fire = was;
    }
    w->moon = (uint32_t)WORLD_MOON_HALF;

    /* THE COLONY HAS TWO MORE RULES AND THE PLAYER HAS NEITHER. With no fire
     * anywhere and nobody else free, the colony will not take moonlit work;
     * the leader is never told either of those things. */
    {
        night_work_t colony = sim_night_colony_work(s, w, (uint8_t)JOB_KIND_HAUL,
                                                    here);

        check((colony == NIGHT_WORK_ALONE) || (colony == NIGHT_WORK_TOO_FAR) ||
              (colony == NIGHT_WORK_NO_MOON),
              "night: the colony declines work away from a fire -- alone, too "
              "far, or with no moon to do it by");
    }

    /* And back to daylight: the same tiles are workable again, which is what
     * makes the refusals above about the HOUR and not about the tiles. */
    s->tick = 100u;
    if (clay >= 0) {
        check(sim_player_job(s, w, clay) == PLAYER_JOB_OK,
              "night: the clay bed the dark refused is workable at dawn");
        sim_player_job_cancel(s);
    }
    {
        uint32_t was = s->tick;

        s->tick = (uint32_t)SIM_SLEEP_TICK - 1u;
        (void)printf("      night: day tick %u, dark %u of %u away from a fire, "
                     "moon %u of %u\n",
                     (unsigned)(s->tick % SIM_DAY_TICKS),
                     sim_dark_at(s, w, -1), (unsigned)SIM_NIGHT_STEPS,
                     world_moon_light(w), (unsigned)WORLD_MOON_FULL);
        s->tick = was;
    }
}

/* SLOWER: ticks between his blows on a tree, starting the work at
 * `start`, under a full moon. 0 if he never gets four blows in. */
static uint32_t chop_gap(sim_t *s, world_t *w, sim_profile_t *prof, int leader,
                         int32_t tree, uint32_t start)
{
    uint32_t t;
    uint32_t t0 = 0u;
    unsigned w0 = 0u;

    s->tick = start;
    w->moon = (uint32_t)WORLD_MOON_HALF;
    if (sim_player_job(s, w, tree) != PLAYER_JOB_OK) { return 0u; }
    for (t = 0u; t < 4000u; ++t) {
        sim_tick(s, w, prof);
        if (s->pawn[leader].work > 0u) { break; }
    }
    t0 = s->tick;
    w0 = (unsigned)s->pawn[leader].work;
    for (t = 0u; t < 2000u; ++t) {
        sim_tick(s, w, prof);
        if ((unsigned)s->pawn[leader].work >= (w0 + 4u)) { break; }
    }
    sim_player_job_cancel(s);
    if ((unsigned)s->pawn[leader].work < (w0 + 4u) && s->pawn[leader].job >= 0) { return 0u; }
    return (s->tick - t0) / 4u;
}

int main(void)
{
    static world_t w;
    static sim_t   s;
    sim_profile_t  prof;
    int32_t        tile;
    int            leader;
    uint32_t       t;
    uint32_t       k;
    int            dug_by_leader = 0;
    int            job;

    (void)printf("test_player_job: the leader does the work himself\n");
    (void)memset(&prof, 0, sizeof prof);
    arena_reset();
    if (!world_init(&w, 1234u)) { (void)printf("    FAIL: world_init\n"); return 1; }
    if (!conn_init() || !path_init() || !chron_init()) {
        (void)printf("    FAIL: subsystem init\n");
        return 1;
    }
    worldgen_build(&w);
    conn_rebuild(&w);
    if (!sim_init(&s, &w, NULL)) { (void)printf("    FAIL: sim_init\n"); return 1; }

    /* NO LEADER IS A REFUSAL WITH ITS OWN NAME, checked BEFORE one is set --
     * so this arm is reached rather than assumed reachable. */
    check(sim_player_job(&s, &w, 0) == PLAYER_JOB_NO_LEADER,
          "with nobody driving, the verb refuses and says which refusal");

    for (leader = 0; leader < SIM_MAX_PAWNS; ++leader) {
        if (s.pawn[leader].alive != 0u) { break; }
    }
    check(leader < SIM_MAX_PAWNS, "PRECONDITION: a pawn exists to drive");
    if (leader >= SIM_MAX_PAWNS) { return 1; }
    sim_set_leader(&s, leader);

    /* THE LEADER'S OWN TILE IS NOT A VEIN, so this is the not-mineable arm
     * without needing to search for a counter-example. */
    check(sim_player_job(&s, &w, s.pawn[leader].tile) == PLAYER_JOB_NOT_MINEABLE,
          "pointing at ground that cannot be mined refuses, and says so");
    check(sim_player_job(&s, &w, -1) == PLAYER_JOB_NOT_MINEABLE,
          "a tile off the map refuses rather than indexing");

    check_facing(&s, &w, leader);

    tile = reachable_vein(&w, s.pawn[leader].tile);
    check(tile >= 0, "PRECONDITION: the world holds a vein he can reach");
    if (tile < 0) { return 1; }

    check(sim_player_job(&s, &w, tile) == PLAYER_JOB_OK,
          "pointing at a reachable vein GIVES HIM THE WORK");
    job = (int)s.pawn[leader].job;
    check(job >= 0, "the leader now holds a job");
    check(s.job[job].owner == (int16_t)leader, "and he OWNS it");
    check(s.job[job].tile == tile, "at the tile that was pointed at");
    check(s.job[job].state == (uint8_t)JOB_TAKEN, "taken, not left open");
    check(s.job[job].kind == (uint8_t)JOB_KIND_DIG, "as digging work (a clay bed)");
    check(w.desig[tile] == (uint8_t)DESIG_DIG, "and the tile is marked");

    /* HE WALKS TO IT AND DIGS IT OUT, through the same path a colonist uses.
     * Nothing here drives him: `step_pawn` dispatches on `job`, so the whole
     * of the world half is that he holds one. */
    for (t = 0u; t < 4000u; ++t) {
        sim_tick(&s, &w, &prof);
        if (w.kind[tile] != (uint8_t)K_VEIN) { break; }
    }
    check(w.kind[tile] != (uint8_t)K_VEIN,
          "THE TILE CHANGED -- the vein he was pointed at is dug out");

    /* AND THE CLAUSE THAT MAKES THE ONE ABOVE MEAN ANYTHING. A colonist
     * mining the same vein produces an identical world. The mining log is the
     * only record of WHOSE hand it was. */
    for (k = 0u; k < s.mine_n; ++k) {
        if (((int)s.mine_pawn[k] == leader) &&
            ((int32_t)s.mine_tile[k] == tile)) {
            dug_by_leader = 1;
        }
    }
    check(dug_by_leader != 0,
          "THE LEADER DUG IT HIMSELF -- the mining log names him, not a "
          "colonist who happened to reach the same vein");

    /* CANCELLING RETURNS THE CONTROLS. Without this the player is holding a
     * pawn that will not answer the stick until the work ends. */
    tile = reachable_vein(&w, s.pawn[leader].tile);
    check(tile >= 0, "PRECONDITION: another reachable vein for the cancel arm");
    if (tile >= 0) {
        check(sim_player_job(&s, &w, tile) == PLAYER_JOB_OK, "he takes a second job");
        job = (int)s.pawn[leader].job;
        sim_player_job_cancel(&s);
        check(s.pawn[leader].job < 0, "CANCEL hands the work back");
        check(s.job[job].owner < 0, "and the job has no owner");
        check(s.job[job].state == (uint8_t)JOB_OPEN,
              "it returns to the pool OPEN rather than vanishing -- the "
              "designation stands, which is filed as his to rule");
        check(w.desig[tile] == (uint8_t)DESIG_DIG,
              "and the mark he made is still there");
    }

    t_night(&s, &w, leader);

    /* AND AT NIGHT HE FELLS IT SLOWER: a blow takes the moonlit
     * rate's reciprocal of the daylight interval. */
    {
        int32_t  tree = -1;
        uint32_t day;
        uint32_t night;
        int      i;

        for (i = 0; i < WORLD_CELLS; ++i) {
            if ((w.prop[i] == (uint8_t)PROP_TREE) &&
                (stands_beside(&w, i, s.pawn[leader].tile) != 0)) { tree = (int32_t)i; break; }
        }
        check(tree >= 0, "PRECONDITION: a tree he can reach");
        if (tree >= 0) {
            day   = chop_gap(&s, &w, &prof, leader, tree, 100u);
            night = chop_gap(&s, &w, &prof, leader, tree, 6700u);
            (void)printf("      chop: a blow every %u ticks by day, %u by moonlight\n",
                         (unsigned)day, (unsigned)night);
            check(day == SIM_CHOP_BLOW_EVERY, "by day a blow lands every SIM_CHOP_BLOW_EVERY");
            check(night == SIM_CHOP_BLOW_EVERY *
                               ((16u + SIM_NIGHT_MOON_RATE_16 - 1u) / SIM_NIGHT_MOON_RATE_16),
                  "BY MOONLIGHT HE FELLS IT SLOWER, at the moonlit rate");
        }
    }

    if (fails != 0) { (void)printf("  test_player_job: %d failed\n", fails); return 1; }
    (void)printf("  test_player_job: OK -- pawn %d took the work he was "
                 "pointed at, dug it, and handed it back\n", leader);
    return 0;
}
