/* THE LEADER CARRIES AND HAULS.
 *
 * The leader can lift and haul like a colonist. Until then only colonists had
 * hands: the leader's own yield went on the ground and a hauler came for it.
 *
 * WHAT THIS FILE ASSERTS IS THE PART A SCREENSHOT CANNOT SHOW. That he can be
 * OFFERED the verbs is the menu's business; what matters in the sim is that a
 * pile leaves the ground, that the load obeys the same cap and the same
 * one-kind rule a colonist's does, that it lands where it is meant to (the
 * stockpile, the camp's materials, the hearth's fuel), and that a drop never
 * puts it in the water. Each of those is a separate arm below.
 *
 * THE LOAD IS SAVED AND HASHED ALREADY, because it is pawn_t.carry and the
 * leader is a pawn -- so the last arm checks that rather than assuming it:
 * "the leader is just a pawn" is exactly the kind of claim that stops being
 * true silently. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "world.h"
#include "worldgen.h"

static world_t w;
static sim_t   s;
static world_t w2;
static sim_t   s2;
static int     fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

/* Dry, walkable floor within `r` of `from` that is not the camp and not a
 * stockpile: somewhere a pile can legitimately lie. -1 if there is none. */
static int dry_floor_near(int from, int r)
{
    int fc = from % WORLD_W;
    int fr = from / WORLD_W;
    int dc;
    int dr;

    for (dr = -r; dr <= r; ++dr) {
        for (dc = -r; dc <= r; ++dc) {
            int c = fc + dc;
            int q = fr + dr;
            int t;

            if ((c < 0) || (c >= WORLD_W) || (q < 0) || (q >= WORLD_H)) { continue; }
            t = world_idx(c, q);
            if (!world_is_walkable(&w, t))                       { continue; }
            if (world_water_state(&w, t) != WATER_DRY)           { continue; }
            if (w.desig[t] != DESIG_NONE)                        { continue; }
            if (world_items_all(&w, t) != 0u)                    { continue; }
            if (sim_is_camp_tile(&s, (int32_t)t))                { continue; }
            return t;
        }
    }
    return -1;
}

static int start(uint32_t seed)
{
    arena_reset();
    if (!world_init(&w, seed))                 { return 0; }
    if (!conn_init() || !path_init() || !chron_init()) { return 0; }
    worldgen_build(&w);
    conn_rebuild(&w);
    (void)sim_init(&s, &w, NULL);
    sim_set_leader(&s, 0);
    return 1;
}

/* HIS HANDS: what he lifts, how much of it, and that a second kind is
 * refused while the first is in them. */
static void arm_pick_up(int32_t home)
{
    uint8_t *wood = world_item_layer(&w, ITEM_WOOD);
    uint8_t *clay = world_item_layer(&w, ITEM_CLAY);

    wood[home] = (uint8_t)(SIM_HAUL_CAP + 5u);
    check(sim_leader_pick_kind(&s, &w, home) == ITEM_WOOD,
          "a pile under him is a pile he can lift");
    check(sim_leader_pick_up(&s, &w, home), "he lifts it");
    check(s.pawn[s.leader].carry == (uint8_t)SIM_HAUL_CAP,
          "A FULL LOAD IS SIM_HAUL_CAP, the same armful a colonist takes");
    check(s.pawn[s.leader].carry_kind == (uint8_t)ITEM_WOOD, "and it is wood");
    check(wood[home] == 5u, "what he could not carry stays on the ground");
    check(s.pawn[s.leader].haul_state == (uint8_t)HAUL_NONE,
          "NOTHING MOVES HIM FOR IT: he takes no haul state, so the load "
          "rides with the player rather than walking off to a stockpile");

    clay[home] = 3u;
    check(sim_leader_pick_kind(&s, &w, home) == ITEM_NONE,
          "ONE KIND AT A TIME: clay is refused while his hands hold wood");
    clay[home] = 0u;
    check(sim_leader_pick_kind(&s, &w, home) == ITEM_NONE,
          "and full hands lift nothing more, even of the same kind");
}

/* DROP: on the dry ground at his feet, never into the water. */
static void arm_drop(int32_t home)
{
    uint8_t *wood = world_item_layer(&w, ITEM_WOOD);
    uint32_t held = (uint32_t)s.pawn[s.leader].carry;
    uint32_t was  = (uint32_t)wood[home];
    int      t;
    int      landed = -1;

    check(sim_leader_put_kind(&s, &w, -1) == LEADER_PUT_GROUND,
          "with no tile named, the load goes on the ground");
    check(sim_leader_put_down(&s, &w, -1), "he puts it down");
    check(s.pawn[s.leader].carry == 0u, "his hands are empty");
    for (t = 0; t < WORLD_CELLS; ++t) {
        if ((t == (int)home) && ((uint32_t)wood[t] == (was + held))) { landed = t; }
        if ((t != (int)home) && (wood[t] > 0u) &&
            (world_items(&w, t, ITEM_WOOD) >= held) && (landed < 0)) { landed = t; }
    }
    check(landed >= 0, "the wood is on the ground where he stood, or beside it");
    if (landed >= 0) {
        check(world_water_state(&w, landed) == WATER_DRY,
              "NEVER INTO THE WATER: the same dry-ground rule the yield in "
              "hands uses");
    }
}

/* THE STOCKPILE takes it like a hauler's deposit. */
static void arm_stockpile(int32_t home)
{
    uint8_t *wood = world_item_layer(&w, ITEM_WOOD);
    int      pile = dry_floor_near((int)home, 1);

    check(pile >= 0, "PRECONDITION: dry floor beside him for a stockpile");
    if (pile < 0) { return; }
    check(sim_designate(&s, &w, (int32_t)pile, DESIG_STOCK) != 0, "a stockpile is marked");
    wood[home] = 4u;
    check(sim_leader_pick_up(&s, &w, home), "he picks the wood up again");
    check(sim_leader_put_kind(&s, &w, (int32_t)pile) == LEADER_PUT_STOCK,
          "the stockpile tile takes it");
    check(sim_leader_put_down(&s, &w, (int32_t)pile), "he stocks it");
    check(world_items(&w, pile, ITEM_WOOD) == 4u, "and it is in the stockpile");
    check(s.pawn[s.leader].carry == 0u, "his hands are empty again");
    (void)sim_designate(&s, &w, (int32_t)pile, DESIG_NONE);
}

/* THE CAMP counts his delivery exactly as it counts a colonist's, and the
 * finished camp's hearth burns what he brings it. */
static void arm_camp(void)
{
    uint8_t *clay = world_item_layer(&w, ITEM_CLAY);
    uint8_t *wood = world_item_layer(&w, ITEM_WOOD);
    int      centre = -1;
    int32_t  home;
    int      t;

    for (t = 0; t < WORLD_CELLS; ++t) {
        if (sim_camp_check(&s, &w, (int32_t)t) == CAMP_OK) { centre = t; break; }
    }
    check(centre >= 0, "PRECONDITION: somewhere the camp could stand");
    if (centre < 0) { return; }
    check(sim_place_camp(&s, &w, (int32_t)centre), "the blueprint is placed");
    /* He walks to it: his hands reach only where he stands. */
    s.pawn[s.leader].tile = (int32_t)centre;
    home = s.pawn[s.leader].tile;

    clay[home] = 5u;
    check(sim_leader_pick_up(&s, &w, home), "he picks up clay");
    check(sim_leader_put_kind(&s, &w, (int32_t)centre) == LEADER_PUT_CAMP,
          "a camp tile takes the material");
    check(sim_leader_put_down(&s, &w, (int32_t)centre), "he delivers it");
    check(s.camp.have[ITEM_CLAY] == 5u,
          "THE CAMP COUNTS IT LIKE A COLONIST'S DELIVERY -- the blueprint's "
          "own tally, not a pile on the floor");

    /* The hearth, once the camp stands: wood is fuel, not material. */
    s.camp.state  = (uint8_t)CAMP_DONE;
    s.camp.hearth = 0u;
    wood[home] = 2u;
    check(sim_leader_pick_up(&s, &w, home), "he picks up wood for the fire");
    check(sim_leader_put_kind(&s, &w, (int32_t)centre) == LEADER_PUT_HEARTH,
          "the standing camp's tile takes it as fuel");
    check(sim_leader_put_down(&s, &w, (int32_t)centre), "he feeds the hearth");
    check(s.camp.hearth == (uint16_t)(2u * SIM_HEARTH_WOOD_TICKS),
          "and the fire has two wood's worth of burning in it");
    check(sim_hearth_lit(&s), "the hearth is lit");
}

/* HIS LOAD IS SAVED AND HASHED, because he is a pawn like any other. */
static void arm_save(void)
{
    uint8_t *clay = world_item_layer(&w, ITEM_CLAY);
    int32_t  home = s.pawn[s.leader].tile;
    uint32_t h0;
    uint32_t h1;
    uint32_t gen = 7u;

    clay[home] = 6u;
    h0 = sim_hash(&s, &w);
    check(sim_leader_pick_up(&s, &w, home), "he takes a load to save with");
    h1 = sim_hash(&s, &w);
    check(h0 != h1, "THE LOAD IS IN THE HASH: two runs that differ only in "
                    "what he holds are not the same run");

    check(save_write(&w, &s, "build/test_carry.bin", 3u) == SAVE_OK, "it saves");
    arena_reset();
    check(world_init(&w2, w.seed) != 0, "a second world for the load");
    check(save_read(&w2, &s2, "build/test_carry.bin", &gen) == SAVE_OK, "it loads");
    check(s2.leader == s.leader, "the same leader comes back");
    if (s2.leader >= 0) {
        check(s2.pawn[s2.leader].carry == s.pawn[s.leader].carry,
              "with the same load in his hands");
        check(s2.pawn[s2.leader].carry_kind == s.pawn[s.leader].carry_kind,
              "and the same kind of it");
    }
}

int main(void)
{
    int32_t home;

    (void)printf("  test_carry: the leader's own hands\n");
    if (start(1234u) == 0) { (void)printf("    FAIL: arena too small\n"); return 1; }
    home = s.pawn[s.leader].tile;

    arm_pick_up(home);
    arm_drop(home);
    arm_stockpile(home);
    arm_camp();
    arm_save();

    if (fails != 0) { (void)printf("  test_carry: %d failed\n", fails); return 1; }
    (void)printf("  test_carry: OK -- he lifts a pile, holds one kind up to "
                 "the armful, stocks it, delivers it to the camp and the "
                 "hearth, drops it only on dry ground, and it saves with him\n");
    return 0;
}
