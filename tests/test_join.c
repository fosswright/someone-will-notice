/* A STRANGER ONCE RALLIED: no role, which makes it a general hand that
 * takes any designated job in the queue. With nothing queued and no explore
 * order it keeps to the fire if one burns, otherwise to his side. And a
 * colony nobody has given a role still keeps its fire fed.
 *
 * Every case is by day on a flat, dry world with every need full. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "sim_slice.h"
#include "world.h"
#include "vis.h"
#include "worldgen.h"

#define CHRON "build/test_join.chron"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

static world_t g_w;
static sim_t   g_s;

static int tile(int col, int row) { return world_idx(col, row); }

static int cheb(int32_t a, int32_t b)
{
    int dc = ((int)a % WORLD_W) - ((int)b % WORLD_W);
    int dr = ((int)a / WORLD_W) - ((int)b / WORLD_W);

    if (dc < 0) { dc = -dc; }
    if (dr < 0) { dr = -dr; }
    return (dc > dr) ? dc : dr;
}

static void top_up(void)
{
    int i;
    int k;

    for (i = 0; i < g_s.pawn_n; ++i) {
        for (k = 0; k < NEED_COUNT; ++k) { g_s.pawn[i].need[k] = (uint16_t)SIM_NEED_MAX; }
    }
}

static void run(int ticks)
{
    sim_profile_t prof;
    sim_event_t   e;
    int           t;

    (void)memset(&prof, 0, sizeof prof);
    for (t = 0; t < ticks; ++t) {
        top_up();
        sim_tick(&g_s, &g_w, &prof);
        while (sim_events_pop(&g_s.bus, &e)) { (void)0; }
    }
}

/* The leader at (30,30), strangers at (31,30) and (30,31), no fire. */
static void flat_world(void)
{
    int i;

    arena_reset();
    check(world_init(&g_w, 4242u), "flat: world allocates");
    check(conn_init() && path_init() && chron_init(), "flat: subsystems allocate");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    (void)remove(CHRON);
    worldgen_build(&g_w);
    for (i = 0; i < WORLD_CELLS; ++i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;
        int margin = (col < WORLD_MARGIN) || (row < WORLD_MARGIN) ||
                     (col >= WORLD_W - WORLD_MARGIN) || (row >= WORLD_H - WORLD_MARGIN);

        g_w.kind[i]     = (uint8_t)(margin ? K_SEA : K_FLOOR);
        g_w.desig[i]    = DESIG_NONE;
        g_w.ore[i]      = 0u;
        g_w.wood[i]     = 0u;
        g_w.clay[i]     = 0u;
        g_w.reed[i]     = 0u;
        g_w.cockle[i]   = 0u;
        g_w.samphire[i] = 0u;
        g_w.regrow[i]   = 0u;
        g_w.prop[i]     = (uint8_t)PROP_NONE;
        g_w.wet[i]      = 0u;
        g_w.moisture[i] = 0u;
        world_set_band(&g_w, i, 10u);
    }
    g_w.spawn_n = 0u;
    vis_clear(g_w.vis);
    g_w.kind[tile(30, 30)] = (uint8_t)K_PAWN;
    g_w.kind[tile(31, 30)] = (uint8_t)K_PAWN;
    g_w.kind[tile(30, 31)] = (uint8_t)K_PAWN;
    g_w.seep_n        = 1u;
    g_w.seep[0]       = (int32_t)tile(34, 34);
    g_w.seep_spoil[0] = 0u;
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, CHRON), "flat: sim_init");
    sim_set_leader(&g_s, 0);
    top_up();
    g_s.tick = 500u;   /* morning */
}

/* ---- 1. no role, and to the leader's side ------------------------------ */

static void t_follow(void)
{
    flat_world();
    check(g_s.pawn[1].roles != 0u, "follow: a stranger has its own ways before it joins");
    check(sim_rally(&g_s, &g_w, 1), "follow: rallied");
    check(g_s.pawn[1].roles == 0u, "NO ROLES: a stranger joins with none");

    g_s.pawn[0].tile = (int32_t)tile(50, 40);
    run(900);
    check(cheb(g_s.pawn[1].tile, g_s.pawn[0].tile) <= SIM_FOLLOW_NEAR,
          "FOLLOW: with no fire it goes to the leader's side");
    g_s.pawn[0].tile = (int32_t)tile(22, 55);
    run(1200);
    check(cheb(g_s.pawn[1].tile, g_s.pawn[0].tile) <= SIM_FOLLOW_NEAR,
          "follow: and keeps to it when he moves");
    check(g_s.pawn[1].tile != g_s.pawn[0].tile, "follow: beside him, not on him");
}

/* ---- 2. to the fire, if one burns --------------------------------------- */

static void t_fire(void)
{
    flat_world();
    g_s.fire.tile = (int32_t)tile(60, 50);
    g_s.fire.fuel = 30000u;
    check(sim_rally(&g_s, &g_w, 1), "fire: rallied");
    run(1200);
    check(sim_at_fire(&g_s, g_s.pawn[1].tile), "FIRE: with a fire built it goes to it, by day");
    check(cheb(g_s.pawn[1].tile, g_s.pawn[0].tile) > SIM_FOLLOW_NEAR,
          "fire: and not after the leader");
}

/* ---- 3. an order ends it ------------------------------------------------ */

static void t_order(void)
{
    int32_t tree = tile(40, 44);
    int     worked = 0;
    int     t;

    flat_world();
    check(sim_rally(&g_s, &g_w, 1), "order: rallied");
    g_w.prop[tree] = (uint8_t)PROP_TREE;
    conn_rebuild(&g_w);
    /* A role narrows: a hauler alone does not chop. */
    g_s.pawn[1].roles = sim_role_of(JOB_KIND_HAUL);
    (void)sim_designate(&g_s, &g_w, tree, DESIG_CHOP);
    run(400);
    check(g_s.pawn[1].job < 0, "order: a role that is not felling does not take the chop");

    /* No role is a general hand: the designation is the order. */
    g_s.pawn[1].roles = 0u;
    for (t = 0; (t < 20) && (worked == 0); ++t) {
        run(100);
        if (g_s.pawn[1].job >= 0) { worked = 1; }
    }
    check(worked != 0, "ORDER: with no role, it takes the designated work");

    /* And exploring is an order too. */
    flat_world();
    check(sim_rally(&g_s, &g_w, 1), "order: rallied again");
    run(200);
    sim_explore_order(&g_s);
    run(600);
    check(g_s.pawn[1].explore_state != (uint8_t)EXPLORE_NONE,
          "ORDER: sent exploring, it explores rather than following");
}

/* ---- 4. nobody has a role, and the fire is still kept -------------------- */

static void t_fire_kept(void)
{
    int32_t pile = tile(36, 30);
    int     fetched = 0;
    int     t;

    flat_world();
    check(sim_rally(&g_s, &g_w, 1), "kept: one rallied");
    check(sim_rally(&g_s, &g_w, 2), "kept: two rallied");
    check((g_s.pawn[1].roles | g_s.pawn[2].roles) == 0u, "kept: nobody has a role");
    g_s.fire.tile = (int32_t)tile(33, 33);
    g_s.fire.fuel = (uint16_t)SIM_HEARTH_WOOD_TICKS;   /* one wood left */
    g_w.desig[pile] = DESIG_STOCK;
    g_w.wood[pile]  = 6u;
    for (t = 0; t < 30; ++t) {
        run(50);
        if ((g_s.pawn[1].haul_state == (uint8_t)HAUL_FETCH_FIRE) ||
            (g_s.pawn[1].haul_state == (uint8_t)HAUL_TO_FIRE) ||
            (g_s.pawn[2].haul_state == (uint8_t)HAUL_FETCH_FIRE) ||
            (g_s.pawn[2].haul_state == (uint8_t)HAUL_TO_FIRE)) {
            fetched = 1;
        }
    }
    check(fetched != 0, "KEPT: a colonist with no role goes for the fire's wood");
    check(g_w.wood[pile] < 6u, "kept: wood was taken from the pile");
    check((uint32_t)g_s.fire.fuel > SIM_HEARTH_WOOD_TICKS, "KEPT: and the fire was fed");
}

/* ---- 5. the roles table covers the queue -------------------------------- */

static void t_roles(void)
{
    int k;

    for (k = 0; k < JOB_KIND_COUNT; ++k) {
        check(sim_role_of(k) != 0u, "ROLES: every kind of work has a role");
    }
    check(sim_role_kinds(0u) == sim_role_kinds(sim_roles_all()),
          "ROLES: no role and every role take the same work");
    check(sim_role_of(JOB_KIND_HAUL) == sim_role_of(JOB_KIND_SUPPLY),
          "ROLES: one role carries, whether hauling or fetching");
}

/* ---- 5b. practice: doing the work makes it faster ----------------------- */

/* Ticks for pawn 1, a woodcutter, to fell a tree 6 tiles off. */
static int fell_ticks(uint16_t prac)
{
    int32_t tree = tile(36, 36);
    int     r = 1;   /* CUT */
    int     t;

    flat_world();
    check(sim_rally(&g_s, &g_w, 1), "prac: rallied");
    g_s.pawn[1].roles   = sim_role_of(JOB_KIND_CHOP);
    g_s.prac[1][r] = prac;
    g_w.prop[tree] = (uint8_t)PROP_TREE;
    g_w.wood[tree] = 4u;
    conn_rebuild(&g_w);
    (void)sim_designate(&g_s, &g_w, tree, DESIG_CHOP);
    for (t = 0; t < 4000; ++t) {
        run(1);
        if (g_w.prop[tree] != (uint8_t)PROP_TREE) { return t; }
    }
    return -1;
}

static void t_practice(void)
{
    uint32_t unit = SIM_ROLES[1].prac_ticks;
    int      green;
    int      seasoned;
    uint16_t done;

    flat_world();
    check(sim_prac_step(&g_s, 1, 1) == 0, "PRAC: nobody starts practised");
    g_s.prac[1][1] = (uint16_t)(unit * SIM_PRAC_AT_1 - 1u);
    check(sim_prac_step(&g_s, 1, 1) == 0, "prac: one tick short is still green");
    g_s.prac[1][1] = (uint16_t)(unit * SIM_PRAC_AT_1);
    check(sim_prac_step(&g_s, 1, 1) == 1, "prac: the first step");
    g_s.prac[1][1] = (uint16_t)(unit * SIM_PRAC_AT_3);
    check(sim_prac_step(&g_s, 1, 1) == SIM_PRAC_TOP, "prac: the top step");
    check(strcmp(sim_prac_word(0), "NEW") == 0, "prac: new is a word");
    check(strcmp(sim_prac_word(SIM_PRAC_TOP), "SEASONED") == 0, "prac: seasoned is a word");
    check((SIM_PRAC_PCT_1 < 100u) && (SIM_PRAC_PCT_2 < SIM_PRAC_PCT_1) &&
          (SIM_PRAC_PCT_3 < SIM_PRAC_PCT_2) &&
          ((SIM_PRAC_PCT_1 - SIM_PRAC_PCT_2) < (100u - SIM_PRAC_PCT_1)) &&
          ((SIM_PRAC_PCT_2 - SIM_PRAC_PCT_3) < (SIM_PRAC_PCT_1 - SIM_PRAC_PCT_2)),
          "prac: each step gives less than the last");

    green = fell_ticks(0u);
    done  = g_s.prac[1][1];
    check(green > 0, "prac: a green hand fells the tree");
    check(done > 0u, "PRAC: felling it was practice at woodcutting");
    check(g_s.prac[1][0] == 0u, "prac: and at nothing else");
    seasoned = fell_ticks((uint16_t)(unit * SIM_PRAC_AT_3));
    check(seasoned > 0, "prac: a seasoned hand fells it");
    check((seasoned > 0) && (green > 0) &&
          ((seasoned * 100) < (green * 90)) && ((seasoned * 100) > (green * 50)),
          "PRAC: a seasoned hand fells it faster, but not for nothing");
    check(g_s.prac[1][1] == (uint16_t)(unit * SIM_PRAC_AT_3),
          "prac: the count stops at the top step");
    check(g_s.pawn[1].prac_told == (uint8_t)PRAC_TOLD_NONE,
          "prac: set there, not reached, so nothing is owed");
    (void)printf("    prac: a tree takes %d ticks green, %d seasoned\n", green, seasoned);

    /* Reaching the top by doing owes the fire one word. */
    (void)fell_ticks((uint16_t)(unit * SIM_PRAC_AT_3 - 1u));
    check(g_s.pawn[1].prac_told == (uint8_t)PRAC_TOLD_OWED,
          "PRAC: reaching the top step owes one remark");
}

/* ---- 6. the roles are sixteen wide, in the save too --------------------- */

static void t_roles_save(void)
{
    static const char *const SAV = "build/test_join_roles.sav";
    static uint8_t payload[SAVE_PAYLOAD_V38_MAX];
    save_header_t  head;
    FILE          *fh;
    size_t         len;
    size_t         tide_at = (size_t)WORLD_CELLS * 6u;
    size_t         colony_at;
    uint32_t       cand;
    uint32_t       h = 2166136261u;
    size_t         i;
    int            p;

    flat_world();
    check(SIM_ROLE_N <= SIM_ROLE_MAX, "WIDE: the table fits the mask");
    check(SIM_ROLE_MAX >= 16, "WIDE: room for a ninth role without a save change");
    g_s.pawn[1].roles  = sim_role_of(JOB_KIND_HAUL);
    g_s.pawn[2].roles  = (uint16_t)(1u << 12);   /* a bit a later role would use */
    g_s.pawn[0].belief = 50u;
    g_s.prac[1][4]   = 1234u;
    g_s.prac[1][15]  = 7u;
    g_s.pawn[2].prac_told = (uint8_t)PRAC_TOLD_SAID;
    check(save_write(&g_w, &g_s, SAV, 1u) == SAVE_OK, "WIDE: saved");
    for (p = 0; p < 3; ++p) {
        g_s.pawn[p].roles = 0u; g_s.pawn[p].belief = 0u;
        (void)memset(g_s.prac[p], 0, sizeof g_s.prac[p]);
        g_s.pawn[p].prac_told = 0u;
    }
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "WIDE: read");
    check(g_s.pawn[1].roles == sim_role_of(JOB_KIND_HAUL), "WIDE: HAULER comes back");
    check(g_s.pawn[2].roles == (uint16_t)(1u << 12), "WIDE: a high bit comes back");
    check(g_s.pawn[0].belief == 50u, "WIDE: belief comes back");
    check((g_s.prac[1][4] == 1234u) && (g_s.prac[1][15] == 7u),
          "PRAC SAVED: practice comes back, every role's slot");
    check(g_s.pawn[2].prac_told == (uint8_t)PRAC_TOLD_SAID, "prac saved: the remark stays said");

    /* The same file as schema 25 wrote it: no people block, roles in the
     * pawn record's byte [20]. The migration moves them across. */
    fh = fopen(SAV, "rb");
    check(fh != NULL, "v25: reopened");
    if (fh == NULL) { return; }
    check(fread(&head, sizeof head, 1u, fh) == 1u, "v25: header");
    len = (size_t)head.payload_bytes;
    check((len <= sizeof payload) && (fread(payload, len, 1u, fh) == 1u), "v25: payload");
    (void)fclose(fh);
    len -= SAVE_PEOPLE_BYTES + SAVE_PRACTICE_BYTES + SAVE_TENURE_BYTES + SAVE_SEASON_BYTES + SAVE_ARRIVAL_BYTES + SAVE_WRECK_BYTES + SAVE_STORM_BYTES + SAVE_TALE_BYTES;
    cand = (uint32_t)payload[tide_at + 12u] | ((uint32_t)payload[tide_at + 13u] << 8) |
           ((uint32_t)payload[tide_at + 14u] << 16) | ((uint32_t)payload[tide_at + 15u] << 24);
    colony_at = tide_at + (size_t)SAVE_TIDE_SCALARS + ((size_t)cand * 2u)
                + (size_t)SAVE_RECALL_BANDS;
    /* Schema 25's carrying bit was bit 7; 28 folds it into HAUL. */
    payload[colony_at + SAVE_COLONY_HEAD + (1u * SAVE_PAWN_BYTES) + 20u] = 0x80u;
    for (i = 0u; i < len; ++i) { h ^= (uint32_t)payload[i]; h *= 16777619u; }
    head.save_schema   = 25u;
    head.payload_bytes = (uint32_t)len;
    head.checksum      = h;
    fh = fopen(SAV, "wb");
    check(fh != NULL, "v25: rewritten");
    if (fh == NULL) { return; }
    check((fwrite(&head, sizeof head, 1u, fh) == 1u) && (fwrite(payload, len, 1u, fh) == 1u),
          "v25: bytes");
    (void)fclose(fh);
    g_s.pawn[1].roles  = 0u;
    g_s.pawn[0].belief = 0u;
    g_s.prac[1][4] = 99u;
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "v25: loads");
    check(g_s.prac[1][4] == 0u, "v25: migrated through 28, everyone is green");
    check(g_s.pawn[1].roles == sim_role_of(JOB_KIND_HAUL), "v25: the roles byte moves across");
    check(g_s.pawn[0].belief == (uint8_t)SIM_BELIEF_FULL, "v25: belief starts full");
    (void)remove(SAV);
}

/* ---- 7. schema 27's eight roles fold into the five activities ----------- */

static void put16(uint8_t *o, uint16_t v)
{
    o[0] = (uint8_t)(v & 0xFFu);
    o[1] = (uint8_t)(v >> 8);
}

static void t_roles_fold(void)
{
    static const char *const SAV = "build/test_join_fold.sav";
    static uint8_t payload[SAVE_PAYLOAD_V38_MAX];
    save_header_t  head;
    FILE          *fh;
    size_t         len;
    uint8_t       *people;
    uint8_t       *prac;
    uint8_t       *q;
    uint32_t       h = 2166136261u;
    size_t         i;
    int            dig = 0, cut = 1, gather = 2, build = 3, haul = 4;

    flat_world();
    check(SIM_ROLE_N == 5, "FIVE: five roles");
    check((sim_role_of(JOB_KIND_QUARRY) == (1u << dig)) &&
          (sim_role_of(JOB_KIND_DIG) == (1u << dig)) &&
          (sim_role_of(JOB_KIND_CHOP) == (1u << cut)) &&
          (sim_role_of(JOB_KIND_CUT) == (1u << cut)) &&
          (sim_role_of(JOB_KIND_RAKE) == (1u << gather)) &&
          (sim_role_of(JOB_KIND_GATHER) == (1u << gather)) &&
          (sim_role_of(JOB_KIND_BUILD) == (1u << build)) &&
          (sim_role_of(JOB_KIND_RAISE) == (1u << build)) &&
          (sim_role_of(JOB_KIND_HAUL) == (1u << haul)) &&
          (sim_role_of(JOB_KIND_SUPPLY) == (1u << haul)),
          "FIVE: DIG, CUT, GATHER, BUILD, HAUL take their kinds");
    check((SIM_ROLES[dig].prac_ticks == 5760u) && (SIM_ROLES[cut].prac_ticks == 3840u) &&
          (SIM_ROLES[gather].prac_ticks == 2560u),
          "five: a folded role's unit is its slowest kind's");

    check(save_write(&g_w, &g_s, SAV, 1u) == SAVE_OK, "fold: saved");
    fh = fopen(SAV, "rb");
    check(fh != NULL, "fold: reopened");
    if (fh == NULL) { return; }
    check(fread(&head, sizeof head, 1u, fh) == 1u, "fold: header");
    len = (size_t)head.payload_bytes;
    check((len <= sizeof payload) && (fread(payload, len, 1u, fh) == 1u), "fold: payload");
    (void)fclose(fh);
    /* As schema 27 held it: no tenure, and bits and counts in the eight
     * roles' order. */
    len   -= SAVE_TENURE_BYTES + SAVE_SEASON_BYTES + SAVE_ARRIVAL_BYTES + SAVE_WRECK_BYTES + SAVE_STORM_BYTES + SAVE_TALE_BYTES;
    prac   = &payload[len - SAVE_PRACTICE_BYTES];
    people = &payload[len - SAVE_PRACTICE_BYTES - SAVE_PEOPLE_BYTES];
    put16(&people[1u * SAVE_PEOPLE_PAWN], 0x14u);   /* CLAY DIGGER, RAKER */
    put16(&people[2u * SAVE_PEOPLE_PAWN], 0xC1u);   /* QUARRIER, BUILDER, HAULER */
    q = &prac[1u * SAVE_PRACTICE_PAWN];
    (void)memset(q, 0, 32u);
    put16(&q[0u * 2u], 100u);     /* QUARRIER: 100 of 5760 */
    put16(&q[2u * 2u], 5632u);    /* CLAY DIGGER: HANDY */
    put16(&q[3u * 2u], 15360u);   /* REED CUTTER: SEASONED (6 x 2560) */
    put16(&q[1u * 2u], 3000u);    /* WOODCUTTER: green, but more ticks */
    put16(&q[5u * 2u], 5760u);    /* GATHERER: PRACTISED (3 x 1920) */
    put16(&q[4u * 2u], 2560u);    /* RAKER: HANDY */
    put16(&q[7u * 2u], 1200u);    /* HAULER: HANDY */
    for (i = 0u; i < len; ++i) { h ^= (uint32_t)payload[i]; h *= 16777619u; }
    head.save_schema   = 27u;
    head.payload_bytes = (uint32_t)len;
    head.checksum      = h;
    fh = fopen(SAV, "wb");
    check(fh != NULL, "fold: rewritten");
    if (fh == NULL) { return; }
    check((fwrite(&head, sizeof head, 1u, fh) == 1u) && (fwrite(payload, len, 1u, fh) == 1u),
          "fold: bytes");
    (void)fclose(fh);
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "FOLD: a schema-27 file loads");
    check(g_s.pawn[1].roles == (uint16_t)((1u << dig) | (1u << gather)),
          "FOLD: clay digger and raker become DIG and GATHER");
    check(g_s.pawn[2].roles == (uint16_t)((1u << dig) | (1u << build) | (1u << haul)),
          "fold: quarrier, builder, hauler become DIG, BUILD, HAUL");
    check(g_s.prac[1][dig] == 5760u, "FOLD: DIG keeps the handy clay digger's step");
    check(sim_prac_step(&g_s, 1, cut) == SIM_PRAC_TOP,
          "FOLD: CUT keeps the reed cutter's top step, not the woodcutter's ticks");
    check(g_s.prac[1][cut] == 23040u, "fold: scaled to CUT's top");
    check(sim_prac_step(&g_s, 1, gather) == 2, "fold: GATHER keeps the gatherer's step");
    check(sim_prac_step(&g_s, 1, build) == 0, "fold: BUILD had nothing");
    check(sim_prac_step(&g_s, 1, haul) == 1, "fold: HAUL keeps the hauler's step");
    check((g_s.prac[1][5] == 0u) && (g_s.prac[1][7] == 0u), "fold: the old slots are cleared");
    (void)remove(SAV);
}

int main(void)
{
    (void)printf("  test_join (a rallied stranger: no role, the fire or the leader)\n");
    t_follow();
    t_fire();
    t_order();
    t_fire_kept();
    t_roles();
    t_practice();
    t_roles_save();
    t_roles_fold();
    if (fails != 0) {
        (void)printf("  test_join: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_join: OK\n");
    return 0;
}
