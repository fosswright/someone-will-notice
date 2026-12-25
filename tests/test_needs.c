/* CHUNK A -- the needs (hunger, warmth, rest), the hearth, and the food the
 * flats give. Most cases run on a FLAT world, levelled dry above the spring
 * high and cleared, so a case's geometry is its own. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "overworld.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "tide.h"
#include "world.h"
#include "vis.h"
#include "worldgen.h"

#define CHRON "build/test_needs.chron"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

static world_t g_w;
static sim_t   g_s;
static uint32_t    g_seen[SEV_KIND_COUNT];
static sim_event_t g_last[SEV_KIND_COUNT];

static void drain(void)
{
    sim_event_t e;

    while (sim_events_pop(&g_s.bus, &e)) {
        if (e.kind < (uint8_t)SEV_KIND_COUNT) {
            g_seen[e.kind]++;
            g_last[e.kind] = e;
        }
    }
}

static void run(int ticks)
{
    sim_profile_t prof;
    int           t;

    (void)memset(&prof, 0, sizeof prof);
    for (t = 0; t < ticks; ++t) {
        sim_tick(&g_s, &g_w, &prof);
        drain();
    }
}

#define FLAT_BAND 10u

static int tile(int col, int row) { return world_idx(col, row); }

/* A levelled world with pawns on `at[0..n)` (index order), all joined, pawn 0
 * the leader, every need full. */
static void flat_world(const int *at, int n)
{
    int i;

    arena_reset();
    check(world_init(&g_w, 4242u), "flat: world allocates");
    check(conn_init() && path_init() && chron_init(), "flat: subsystems allocate");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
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
        world_set_band(&g_w, i, FLAT_BAND);
    }
    g_w.spawn_n = 0u;
    {

        vis_clear(g_w.vis);
    }
    for (i = 0; i < n; ++i) { g_w.kind[at[i]] = (uint8_t)K_PAWN; }
    /* A LEVELLED WORLD NEEDS FRESH WATER LIKE ANY OTHER. `worldgen`
     * laid seeps on the terrain this helper has just flattened away, so the
     * list points at ground that is no longer what it was; one seep in the
     * middle of the cleared map is the smallest thing that makes the world
     * playable, which is what every case below assumes. */
    g_w.seep_n     = 1u;
    g_w.seep[0]    = (int32_t)world_idx(WORLD_W / 2, WORLD_H / 2);
    g_w.seep_spoil[0] = 0u;
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, CHRON), "flat: sim_init");
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    for (i = 0; i < g_s.pawn_n; ++i) {
        g_s.pawn[i].need[NEED_HUNGER] = (uint16_t)SIM_NEED_MAX;
        g_s.pawn[i].need[NEED_WARMTH] = (uint16_t)SIM_NEED_MAX;
        g_s.pawn[i].need[NEED_REST]   = (uint16_t)SIM_NEED_MAX;
        g_s.pawn[i].need[NEED_THIRST]   = (uint16_t)SIM_NEED_MAX;
    }
    (void)memset(g_seen, 0, sizeof g_seen);
}

/* A finished camp centred on `centre`, its hearth holding `wood` wood. */
static void camp_done(int centre, uint32_t wood)
{
    check(sim_place_camp(&g_s, &g_w, centre), "camp: placed");
    g_s.camp.state    = (uint8_t)CAMP_DONE;
    g_s.camp.progress = (uint16_t)SIM_CAMP_BUILD_WORK;
    g_s.camp.hearth   = (uint16_t)(wood * SIM_HEARTH_WOOD_TICKS);
}

static void need_cancel_all(void)
{
    int i;

    for (i = 0; i < g_s.pawn_n; ++i) { sim_need_cancel(&g_s, i); }
}

static int cheb_needs(int32_t a, int32_t b)
{
    int dc = abs(((int)a % WORLD_W) - ((int)b % WORLD_W));
    int dr = abs(((int)a / WORLD_W) - ((int)b / WORLD_W));

    return (dc > dr) ? dc : dr;
}

static int dist(int a, int b)
{
    return abs((a % WORLD_W) - (b % WORLD_W)) + abs((a / WORLD_W) - (b / WORLD_W));
}

/* ---- 1. needs drain by the day, strangers' too ---------------------- */

static void t_drain(void)
{
    int at[2];
    int half = (int)(SIM_DAY_TICKS / 2u);
    uint32_t cold16;

    at[0] = tile(20, 20);
    at[1] = tile(40, 40);
    flat_world(at, 2);
    g_s.pawn[1].joined = 0u;   /* a stranger again */
    g_s.pawn[1].need[NEED_HUNGER] = 700u;
    /* Warmth drains at the site's rate for today's season: 16/16 is the
     * default island's year average, not every day's. */
    cold16 = sim_cold_16(&g_s, &g_w);
    run(half);
    check(abs((int)g_s.pawn[0].need[NEED_HUNGER]
              - (int)(SIM_NEED_MAX - (SIM_HUNGER_PER_DAY / 2u))) <= 1,
          "drain: hunger falls by half a day's worth in half a day");
    check(abs((int)g_s.pawn[0].need[NEED_WARMTH]
              - (int)(SIM_NEED_MAX - ((SIM_WARMTH_PER_DAY * cold16) / 16u / 2u))) <= 1,
          "drain: warmth falls slowly on dry ground");
    check(g_s.pawn[0].need[NEED_REST] < (uint16_t)SIM_NEED_MAX,
          "drain: rest falls through the waking day");
    /* NOT ANY MORE: a stranger is surviving, or failing to. */
    check(abs((int)g_s.pawn[1].need[NEED_HUNGER]
              - (int)(700u - (SIM_HUNGER_PER_DAY / 2u))) <= 1,
          "drain: a stranger's hunger falls like anyone's");
    (void)printf("    drain: after half a day hunger %u warmth %u rest %u\n",
                 (unsigned)g_s.pawn[0].need[NEED_HUNGER],
                 (unsigned)g_s.pawn[0].need[NEED_WARMTH],
                 (unsigned)g_s.pawn[0].need[NEED_REST]);
}

/* ---- 2. a low need slows the walk, and is said ------------------------------ */

static int leader_walk_steps(int ticks)
{
    int from = (int)g_s.pawn[0].tile;
    int t;

    for (t = 0; t < ticks; ++t) {
        sim_leader_hold(&g_s, 1, 0);
        run(1);
    }
    sim_leader_hold(&g_s, 0, 0);
    return dist(from, (int)g_s.pawn[0].tile);
}

static void t_slow(void)
{
    int at[1];
    int fresh;
    int weak;

    at[0] = tile(10, 30);
    flat_world(at, 1);
    fresh = leader_walk_steps(70);
    g_s.pawn[0].need[NEED_HUNGER] = (uint16_t)(SIM_NEED_LOW - 1u);
    check(sim_pawn_weary(&g_s, 0), "slow: a low need is weary");
    run(20);
    weak = leader_walk_steps(70);
    (void)printf("    slow: 70 ticks walks %d tiles fed, %d hungry\n", fresh, weak);
    check(weak < fresh, "slow: the hungry walk slower");
    check(g_seen[SEV_NEED_LOW] == 1u, "slow: the low need was said, once");
    check(g_last[SEV_NEED_LOW].other == (int16_t)NEED_HUNGER, "slow: and it names hunger");
    run(200);
    check(g_seen[SEV_NEED_LOW] == 1u, "slow: not said again at once");
    g_s.pawn[0].need[NEED_HUNGER] = (uint16_t)SIM_NEED_MAX;
    run(2);
    check(!sim_pawn_weary(&g_s, 0), "slow: fed again, not weary");
}

/* ---- 3. empty kills, with warnings; the chronicle names the cause ---------- */

static int chron_has(uint8_t type)
{
    chron_event_t ev[64];
    int           n = chron_tail(CHRON, ev, 64);
    int           i;

    for (i = 0; i < n; ++i) {
        if (ev[i].type == type) { return 1; }
    }
    return 0;
}

/* The LAST matching event's flags -- CHRON_F_HEARD lives here. */
static int chron_last_flags(uint8_t type, uint8_t *flags_out)
{
    chron_event_t ev[64];
    int           n = chron_tail(CHRON, ev, 64);
    int           i;
    int           found = 0;

    for (i = 0; i < n; ++i) {
        if (ev[i].type != type) { continue; }
        *flags_out = ev[i].flags;
        found = 1;
    }
    return found;
}

/* HOLD THE OTHER NEEDS UP while one is being watched. Thirst drains
 * three times as fast as anything else and kills in a quarter of the time, so
 * a case about COLD that runs for a whole day is otherwise a case about
 * thirst: the pawn sets off for the seep and dies of the wrong thing. This is
 * the fixture saying "one need at a time", which is what these cases mean. */
static void hold_but(int p, int k)
{
    int i;
    int j;

    for (i = 0; i < g_s.pawn_n; ++i) {
        for (j = 0; j < NEED_COUNT; ++j) {
            if ((i == p) && (j == k)) { continue; }
            g_s.pawn[i].need[j] = (uint16_t)SIM_NEED_MAX;
        }
    }
}

static void t_death(void)
{
    int at[2];
    int i;

    at[0] = tile(10, 10);
    at[1] = tile(40, 40);
    flat_world(at, 2);
    g_s.pawn[1].need[NEED_WARMTH] = 0u;
    run(10);
    check(g_seen[SEV_NEED_FAILING] == 1u, "death: warned as the need empties");
    check(g_s.pawn[1].alive != 0u, "death: not at once");
    for (i = 0; i < (int)(SIM_WARMTH_DEATH_TICKS / 2u); ++i) {
        hold_but(1, NEED_WARMTH);
        run(1);
    }
    check(g_seen[SEV_NEED_FAILING] == 2u, "death: warned again halfway");
    for (i = 0; i < (int)((SIM_WARMTH_DEATH_TICKS / 2u) - 1u); ++i) {
        hold_but(1, NEED_WARMTH);
        run(1);
    }
    run(2);
    check(g_s.pawn[1].alive == 0u, "death: dead after SIM_WARMTH_DEATH_TICKS empty");
    check((g_seen[SEV_DIED_OF_NEED] == 1u) &&
              (g_last[SEV_DIED_OF_NEED].other == (int16_t)NEED_WARMTH),
          "death: SEV_DIED_OF_NEED names the cold");
    check(chron_has((uint8_t)EV_DIED_COLD), "death: the chronicle says DIED OF COLD");
    check(g_s.run_over == (uint8_t)SIM_RUN_ON, "death: a colonist's death does not end the run");

    /* The leader too. He is the last of the colony, so his death ends
     * the run: nobody is left to lead. */
    g_s.pawn[0].need[NEED_HUNGER] = (uint16_t)SIM_NEED_MAX;
    g_s.pawn[0].need[NEED_WARMTH] = (uint16_t)SIM_NEED_MAX;
    g_s.pawn[0].need[NEED_REST]   = (uint16_t)SIM_NEED_MAX;
    g_s.pawn[0].need[NEED_THIRST]   = (uint16_t)SIM_NEED_MAX;
    run(2);
    g_s.pawn[0].need[NEED_REST]   = 0u;   /* only the rest empties first */
    for (i = 0; i < (int)SIM_NEED_DEATH_TICKS + 2; ++i) {
        hold_but(0, NEED_REST);
        run(1);
    }
    check(g_s.pawn[0].alive == 0u, "death: the leader dies of exhaustion too");
    check(chron_has((uint8_t)EV_DIED_EXHAUSTION), "death: DIED OF EXHAUSTION");
    check(g_s.run_over == (uint8_t)SIM_RUN_COLONY_FELL, "death: the last one, and the run ends");
}

/* HEARD, OR ALONE, RECORDED WITH THE DEATH ITSELF: until now
 * this only ever reached the shout bus, which the game layer relays and does
 * not save. Two colonists, one
 * dying of cold; only the leader's distance from him changes between halves. */
static void t_death_heard(void)
{
    int     at[2];
    int     i;
    uint8_t flags = 0u;

    /* ALONE: far enough that nobody hears it. */
    at[0] = tile(10, 10);
    at[1] = tile(80, 80);
    flat_world(at, 2);
    g_s.pawn[1].need[NEED_WARMTH] = 0u;
    for (i = 0; i < (int)SIM_WARMTH_DEATH_TICKS + 2; ++i) {
        hold_but(1, NEED_WARMTH);
        g_s.pawn[0].tile = (int32_t)at[0];   /* pinned: distance is the point */
        run(1);
    }
    check(g_s.pawn[1].alive == 0u, "heard: dead of cold");
    check(chron_last_flags((uint8_t)EV_DIED_COLD, &flags), "heard: the chronicle recorded it");
    check((flags & (uint8_t)CHRON_F_HEARD) == 0u, "ALONE: nobody was close enough to hear it");
    check(!chron_has((uint8_t)EV_HEARD_DEATH), "ALONE: and nobody keeps it as a deed");

    /* HEARD: the leader stands two tiles off, which this coast hears on any
     * day: two is its shortest, upwind on a rough day. */
    at[0] = tile(50, 50);
    at[1] = tile(52, 50);
    flat_world(at, 2);
    g_s.pawn[1].need[NEED_WARMTH] = 0u;
    for (i = 0; i < (int)SIM_WARMTH_DEATH_TICKS + 2; ++i) {
        hold_but(1, NEED_WARMTH);
        g_s.pawn[0].tile = (int32_t)at[0];
        run(1);
    }
    check(g_s.pawn[1].alive == 0u, "heard: dead of cold, with company near");
    check(chron_last_flags((uint8_t)EV_DIED_COLD, &flags), "heard: recorded again");
    check((flags & (uint8_t)CHRON_F_HEARD) != 0u, "HEARD: the leader was close enough");
    {
        chron_event_t ev[64];
        int           n = chron_tail(CHRON, ev, 64);
        int           got = 0;

        for (i = 0; i < n; ++i) {
            if (ev[i].type != (uint8_t)EV_HEARD_DEATH) { continue; }
            check(ent_key_eq(chron_key_for(ev[i].actor),
                             ent_key_make(chron_run_ordinal(), g_s.pawn[0].id)),
                  "HEARD: the leader keeps it as a deed");
            check(ent_key_eq(chron_key_for(ev[i].target),
                             ent_key_make(chron_run_ordinal(), g_s.pawn[1].id)),
                  "HEARD: with the dead as its target");
            got++;
        }
        check(got == 1, "HEARD: one hearer, one deed");
    }
}

/* ---- 4. eating: raw anywhere, cooked at a lit hearth ------------------------ */

static void t_eat_raw(void)
{
    int      at[2];
    int      pile = tile(30, 20);
    uint32_t before;

    at[0] = tile(10, 10);
    at[1] = tile(22, 20);
    flat_world(at, 2);
    g_w.cockle[pile] = 5u;
    g_s.pawn[1].need[NEED_HUNGER] = 300u;
    run(400);
    before = 300u;
    check(g_w.cockle[pile] < 5u, "raw: the colonist ate from the pile");
    check((uint32_t)g_s.pawn[1].need[NEED_HUNGER] >= before + SIM_EAT_RAW,
          "raw: and is fed");
    check((uint32_t)(5u - g_w.cockle[pile]) * SIM_EAT_RAW + before >=
              (uint32_t)g_s.pawn[1].need[NEED_HUNGER],
          "raw: a raw mouthful is worth SIM_EAT_RAW");
    check(g_s.pawn[1].need_act == (uint8_t)NEED_ACT_NONE, "raw: and went back to its day");
}

static void t_eat_cooked(void)
{
    int      at[2];
    int      stock = tile(40, 34);
    uint32_t ate;
    uint32_t gain;

    at[0] = tile(10, 10);
    at[1] = tile(30, 30);
    flat_world(at, 2);
    camp_done(tile(40, 40), 5u);
    (void)sim_designate(&g_s, &g_w, stock, DESIG_STOCK);
    g_w.samphire[stock] = 10u;
    g_s.pawn[1].need[NEED_HUNGER] = 50u;
    run(600);
    ate  = 10u - (uint32_t)g_w.samphire[stock];
    gain = (uint32_t)g_s.pawn[1].need[NEED_HUNGER] + 60u - 50u;   /* + the drain */
    (void)printf("    cooked: ate %u, hunger now %u\n", (unsigned)ate,
                 (unsigned)g_s.pawn[1].need[NEED_HUNGER]);
    check(ate >= 1u, "cooked: food came from the stockpile");
    check(sim_is_camp_tile(&g_s, g_s.pawn[1].tile), "cooked: eaten at the hearth");
    check((gain >= (ate - 1u) * SIM_EAT_COOKED) && (gain <= ate * SIM_EAT_COOKED),
          "cooked: a cooked mouthful is worth SIM_EAT_COOKED");
    check(SIM_EAT_COOKED > SIM_EAT_RAW, "cooked: cooked feeds more than raw");
    check(g_s.pawn[1].need[NEED_HUNGER] >= (uint16_t)SIM_NEED_SATED, "cooked: eats until sated");
}

/* ---- 5. warming and sleeping ------------------------------------------------ */

/* Pawn `p` held on `at`, idle, for `ticks`: the warmth it gained (or lost). */
static int warmth_over(int p, int at, int ticks)
{
    int t;

    g_s.pawn[p].need[NEED_WARMTH] = 500u;
    for (t = 0; t < ticks; ++t) {
        g_s.pawn[p].tile      = (int32_t)at;
        g_s.pawn[p].prev_tile = (int32_t)at;
        g_s.pawn[p].path.len  = 0;
        g_s.pawn[p].idle_wait = 1000u;
        run(1);
        check(g_s.pawn[p].need_act != (uint8_t)NEED_ACT_WARM, "warm: no errand while it is only cool");
    }
    return (int)g_s.pawn[p].need[NEED_WARMTH] - 500;
}

/* WARMTH IS PASSIVE: nobody presses a verb for it, and nobody leaves their
 * work for being cool; only the badly chilled walk to a lit fire. Being near a lit fire warms, most beside it and less each ring out,
 * and the site's own cold is set against it. */
static void t_warm(void)
{
    int      at[2];
    int      c = 40;
    int      g1;
    int      g2;
    int      g3;
    int      g4;
    int      cold3;
    uint16_t temp;

    at[0] = tile(10, 10);
    at[1] = tile(30, 30);
    flat_world(at, 2);
    camp_done(tile(c, c), 5u);
    /* A cool colonist far from the fire stays where its day has it. */
    g_s.pawn[1].need[NEED_WARMTH] = (uint16_t)(SIM_NEED_LOW + 100u);
    run(600);
    check(cheb_needs(g_s.pawn[1].tile, (int32_t)tile(c, c)) > SIM_WARM_R,
          "warm: a cool colonist does not walk to the fire to warm");
    check(g_s.pawn[1].need[NEED_WARMTH] <= (SIM_NEED_LOW + 100u),
          "warm: and away from it, it does not warm");
    /* Chilled through, it goes, and is let go again once it is warm. */
    g_s.pawn[1].need[NEED_WARMTH] = 200u;
    run(200);
    check(cheb_needs(g_s.pawn[1].tile, (int32_t)tile(c, c)) <= SIM_WARM_R,
          "warm: a chilled colonist walks to the fire");
    run(1200);
    check((g_s.pawn[1].need[NEED_WARMTH] > 800u) &&
          (g_s.pawn[1].need_act != (uint8_t)NEED_ACT_WARM), "warm: gets warm, and is done");
    g1 = warmth_over(1, tile(c + 1, c), 300);
    g2 = warmth_over(1, tile(c + 2, c), 300);
    g3 = warmth_over(1, tile(c + 3, c), 300);
    g4 = warmth_over(1, tile(c + 4, c), 300);
    (void)printf("    warm: 300 ticks at rings 1..4 of the hearth: %+d %+d %+d %+d\n",
                 g1, g2, g3, g4);
    check((g1 > g2) && (g2 > g3) && (g3 > 0), "warm: strongest beside the fire, falling off");
    check(g4 < 0, "warm: beyond SIM_WARM_R the fire does nothing");
    /* A cold site eats into the fire's reach rather than the fire being a
     * flat cure. */
    temp = g_w.site.temperature;
    g_w.site.temperature = 300u;
    cold3 = warmth_over(1, tile(c + 3, c), 300);
    g_w.site.temperature = temp;
    check(cold3 < g3, "warm: the same ring warms less on a colder site");
    /* A cold hearth warms nobody. */
    g_s.camp.hearth = 0u;
    check(!sim_hearth_lit(&g_s), "warm: no wood, no fire");
    check(warmth_over(1, tile(c + 1, c), 300) < 0, "warm: a cold hearth does not warm");
}

static uint32_t sleep_gain(int camp)
{
    int      at[2];
    uint16_t r0;
    int      t;

    at[0] = tile(10, 10);
    at[1] = tile(40, 36);
    flat_world(at, 2);
    if (camp != 0) { camp_done(tile(40, 40), 5u); }
    /* Under rest's own line, so an idle colonist goes to bed for it. */
    g_s.pawn[1].need[NEED_REST] = (uint16_t)(SIM_REST_SEEK - 50u);
    for (t = 0; (t < 400) && (sim_pawn_need_act(&g_s, 1) != NEED_ACT_SLEEP); ++t) { run(1); }
    check(sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP, "sleep: it lay down");
    r0 = g_s.pawn[1].need[NEED_REST];
    run(600);
    return (uint32_t)g_s.pawn[1].need[NEED_REST] - (uint32_t)r0;
}

static void t_sleep(void)
{
    uint32_t hut  = sleep_gain(1);
    uint32_t open = sleep_gain(0);

    (void)printf("    sleep: 600 ticks restore %u in the hut, %u in the open\n",
                 (unsigned)hut, (unsigned)open);
    check(hut > open, "sleep: the hut restores more than the open air");
    check(open > 0u, "sleep: the open air still restores");
}

/* ---- 6. the hearth burns wood, and is kept ----------------------------------- */

static void t_hearth(void)
{
    int      at[2];
    int      stock = tile(36, 40);
    uint16_t h0;

    at[0] = tile(10, 10);
    at[1] = tile(40, 42);   /* beside the camp */
    flat_world(at, 2);
    camp_done(tile(40, 40), 1u);
    h0 = g_s.camp.hearth;
    run(100);
    check(g_s.camp.hearth == (uint16_t)(h0 - (100u / SIM_HEARTH_BANKED_EVERY)),
          "hearth: nobody at it, it is banked and burns slow");
    /* Someone sleeping at it: it burns a tick at a time. */
    g_s.pawn[1].need_act   = (uint8_t)NEED_ACT_SLEEP;
    g_s.pawn[1].need_tile  = tile(40, 42);
    g_s.pawn[1].need[NEED_REST] = 100u;
    h0 = g_s.camp.hearth;
    run(40);
    check(g_s.camp.hearth == (uint16_t)(h0 - 40u), "hearth: tended, it burns a tick at a time");
    need_cancel_all();
    g_s.pawn[1].need[NEED_REST] = (uint16_t)SIM_NEED_MAX;
    /* Under the haulers' line with nothing to burn and nothing
     * marked: the fire asks for itself, not with the camp's NEED MORE WOOD. */
    g_s.camp.hearth = (uint16_t)(((SIM_HEARTH_LOW_WOOD - 1u) * SIM_HEARTH_WOOD_TICKS) +
                                 (SIM_HEARTH_WOOD_TICKS / 2u));
    (void)memset(g_seen, 0, sizeof g_seen);
    run((int)SIM_NEED_TELL_EVERY + 1);
    check((g_seen[SEV_HEARTH_LOW] >= 1u) &&
              (g_last[SEV_HEARTH_LOW].other == (int16_t)ITEM_WOOD),
          "hearth: under SIM_HEARTH_LOW_WOOD with no wood, THE FIRE'S GETTING LOW");
    check(g_seen[SEV_NEED_MATERIAL] == 0u,
          "hearth: and not the camp's WE NEED MORE WOOD");
    /* Wood in the stockpile: a hauler brings it. */
    (void)sim_designate(&g_s, &g_w, stock, DESIG_STOCK);
    g_w.wood[stock] = 10u;
    h0 = g_s.camp.hearth;
    run(600);
    check(g_s.camp.hearth > h0, "hearth: a hauler fed the fire");
    check(g_w.wood[stock] < 10u, "hearth: from the stockpile");
}

/* ---- 7. needs never outrank the tide's news ---------------------------------- */

static void t_order(void)
{
    int at[2];
    int pile = tile(24, 20);
    int t;
    int ate_while_home = 0;

    at[0] = tile(10, 10);
    at[1] = tile(20, 20);
    flat_world(at, 2);
    g_w.cockle[pile] = 5u;
    g_s.pawn[1].need[NEED_HUNGER] = 100u;
    for (t = 0; t < 200; ++t) {
        g_s.pawn[1].homeward = (uint8_t)SIM_HOMEWARD_HOME;
        run(1);
        if (g_s.pawn[1].need_act != (uint8_t)NEED_ACT_NONE) { ate_while_home = 1; }
    }
    check(ate_while_home == 0, "order: a colonist heading home does not stop to eat");
    g_s.pawn[1].homeward = 0u;
    run(300);
    check(g_w.cockle[pile] < 5u, "order: once the news is over, it eats");
}

/* A colonist at work keeps at it while a need is only wanting; below CRIT it
 * puts the work down. */
static void t_crit(void)
{
    int at[2];
    int pile = tile(26, 20);
    int tree = tile(20, 24);
    int t;
    int left = 0;

    at[0] = tile(10, 10);
    at[1] = tile(20, 22);
    flat_world(at, 2);
    g_w.cockle[pile] = 5u;
    g_w.prop[tree] = (uint8_t)PROP_TREE;
    check(sim_designate(&g_s, &g_w, tree, DESIG_CHOP) == 1, "crit: a tree marked");
    run(20);
    check(g_s.pawn[1].job >= 0, "crit: the colonist took the tree");
    g_s.pawn[1].need[NEED_HUNGER] = (uint16_t)(SIM_NEED_CRIT + 100u);
    for (t = 0; t < 100; ++t) {
        run(1);
        if (g_s.pawn[1].job < 0) { left = 1; }
    }
    check(left == 0, "crit: hungry but not starving, it works on");
    g_s.pawn[1].need[NEED_HUNGER] = (uint16_t)(SIM_NEED_CRIT - 50u);
    run(250);
    check(g_s.pawn[1].need[NEED_HUNGER] > (uint16_t)SIM_NEED_CRIT, "crit: starving, it put the axe down and ate");
    check(g_w.cockle[pile] < 5u, "crit: from the pile");
}

/* A colonist in the middle of a haul (here: waiting with wood at a full
 * stockpile) is not held there past starving: with food to hand it eats. */
static void t_crit_haul(void)
{
    int at[2];
    int pile  = tile(26, 20);
    int stock = tile(22, 22);
    int t;
    int ate = 0;

    at[0] = tile(10, 10);
    at[1] = tile(22, 21);
    flat_world(at, 2);
    g_w.cockle[pile] = 5u;
    (void)sim_designate(&g_s, &g_w, stock, DESIG_STOCK);
    g_w.ore[stock] = (uint8_t)SIM_STOCK_PER_TILE;   /* full */
    g_s.pawn[1].carry      = 2u;
    g_s.pawn[1].carry_kind = (uint8_t)ITEM_WOOD;
    g_s.pawn[1].haul_state = (uint8_t)HAUL_TO_STOCK;
    run(5);
    check(g_s.pawn[1].haul_state == (uint8_t)HAUL_WAITING, "crit haul: waiting at a full stockpile");
    g_s.pawn[1].need[NEED_HUNGER] = (uint16_t)(SIM_NEED_CRIT - 50u);
    for (t = 0; t < 400; ++t) {
        run(1);
        if (g_s.pawn[1].need[NEED_HUNGER] > (uint16_t)SIM_NEED_CRIT) { ate = 1; }
    }
    (void)printf("    crit haul: hunger %u, haul %u, carry %u\n",
                 (unsigned)g_s.pawn[1].need[NEED_HUNGER], (unsigned)g_s.pawn[1].haul_state,
                 (unsigned)g_s.pawn[1].carry);
    check(ate, "crit haul: starving with a load, it ate before the wait was out");
}

/* ---- 8. the leader's verbs ---------------------------------------------------- */

static void t_leader(void)
{
    int at[1];
    int pile = tile(21, 20);

    at[0] = tile(20, 20);
    flat_world(at, 1);
    g_w.cockle[pile] = 3u;
    check(!sim_leader_can_need(&g_s, &g_w, NEED_ACT_EAT), "leader: EAT waits until he is hungry");
    g_s.pawn[0].need[NEED_HUNGER] = 400u;
    check(sim_leader_can_need(&g_s, &g_w, NEED_ACT_EAT), "leader: food at arm's reach offers EAT");
    check(!sim_leader_can_need(&g_s, &g_w, NEED_ACT_WARM), "leader: WARM is not a verb");
    check(sim_leader_need(&g_s, &g_w, NEED_ACT_EAT), "leader: EAT");
    run(200);
    check(g_s.pawn[0].need[NEED_HUNGER] > 400u, "leader: he ate");
    check(g_w.cockle[pile] < 3u, "leader: from the pile beside him");
    /* AND FOOD IN HIS OWN HANDS, ANYWHERE. `eat_one` always took
     * the carried load first and `leader_need_offer` never offered it, so a
     * leader holding the cockles he had just raked could not eat them and the
     * menu said nothing. It killed a leader in a long run. */
    {
        int far_ = tile(60, 60);

        sim_need_cancel(&g_s, 0);
        g_w.cockle[pile] = 0u;
        g_s.pawn[0].tile = (int32_t)far_;
        g_s.pawn[0].need[NEED_HUNGER] = 400u;
        check(!sim_leader_can_need(&g_s, &g_w, NEED_ACT_EAT),
              "leader: PRECONDITION -- nothing to eat out here");
        g_w.cockle[far_] = 2u;
        check(sim_leader_pick_up(&g_s, &g_w, (int32_t)far_), "leader: he lifts the food");
        check(g_s.pawn[0].carry > 0u, "leader: and is carrying it");
        check(sim_leader_can_need(&g_s, &g_w, NEED_ACT_EAT),
              "LEADER: FOOD IN HIS OWN HANDS IS FOOD HE CAN EAT");
        check(sim_leader_need(&g_s, &g_w, NEED_ACT_EAT), "leader: EAT from his hands");
        run(200);
        check(g_s.pawn[0].need[NEED_HUNGER] > 400u, "leader: and he ate it");
    }
    g_s.pawn[0].tile = (int32_t)at[0];
    sim_need_cancel(&g_s, 0);
    /* SLEEP in the open before a camp; a step ends it. */
    g_s.pawn[0].need[NEED_REST] = 300u;
    check(sim_leader_can_need(&g_s, &g_w, NEED_ACT_SLEEP), "leader: SLEEP on dry high ground");
    check(sim_leader_need(&g_s, &g_w, NEED_ACT_SLEEP), "leader: SLEEP");
    run(10);
    check(sim_pawn_need_act(&g_s, 0) == NEED_ACT_SLEEP, "leader: asleep");
    sim_leader_hold(&g_s, 1, 0);
    run(10);
    sim_leader_hold(&g_s, 0, 0);
    check(sim_pawn_need_act(&g_s, 0) == NEED_ACT_NONE, "leader: a step wakes him");
    check(g_s.pawn[0].need_act == (uint8_t)NEED_ACT_NONE, "leader: and ends the sleep");
}

/* ---- 9. raking and gathering ------------------------------------------------- */

static void t_rake(void)
{
    int at[2];
    int bed   = tile(30, 20);
    int herb  = tile(34, 20);
    int stock = tile(22, 24);

    at[0] = tile(10, 10);
    at[1] = tile(24, 20);
    flat_world(at, 2);
    g_w.prop[bed]  = (uint8_t)PROP_COCKLES;
    g_w.prop[herb] = (uint8_t)PROP_SAMPHIRE;
    check(sim_player_job_kind(&g_s, &g_w, bed) == JOB_KIND_RAKE, "rake: a cockle bed offers RAKE");
    check(sim_player_job_kind(&g_s, &g_w, herb) == JOB_KIND_GATHER, "rake: samphire offers GATHER");
    check(sim_designate(&g_s, &g_w, bed, DESIG_CUT) == 0, "rake: a bed is not CUT work");
    /* Under water it waits for the ebb. */
    g_w.prop[tile(11, 10)] = (uint8_t)PROP_COCKLES;
    g_w.wet[tile(11, 10)]  = 1u;
    check(sim_player_job(&g_s, &g_w, tile(11, 10)) == PLAYER_JOB_UNDER_WATER,
          "rake: not under water");
    g_w.prop[tile(11, 10)] = (uint8_t)PROP_NONE;
    g_w.wet[tile(11, 10)]  = 0u;
    check(sim_designate(&g_s, &g_w, bed, DESIG_RAKE) == 1, "rake: bed marked");
    check(sim_designate(&g_s, &g_w, herb, DESIG_GATHER) == 1, "rake: samphire marked");
    (void)sim_designate(&g_s, &g_w, stock, DESIG_STOCK);
    run(1500);
    check(g_w.prop[bed] == (uint8_t)PROP_COCKLES_RAKED, "rake: the bed is raked out");
    check(g_w.prop[herb] == (uint8_t)PROP_SAMPHIRE_CUT, "rake: the samphire is gathered");
    check(sim_colony_stock(&g_s, &g_w, ITEM_COCKLES) == SIM_RAKE_YIELD, "rake: the cockles are stocked");
    check(sim_colony_stock(&g_s, &g_w, ITEM_SAMPHIRE) == SIM_GATHER_YIELD, "rake: the samphire is stocked");
    check(g_w.desig[bed] == DESIG_RAKE, "rake: the mark stands");
    check(g_w.desig[herb] == DESIG_GATHER, "rake: the samphire mark stands");
    /* Grows back by the day, and the standing mark sends someone out again
     * without being told: the daily round. The samphire is eaten first, or
     * the store would stand at the round's ceiling for two and the
     * round would rightly stay at home. */
    g_s.pawn[1].need[NEED_HUNGER] = (uint16_t)SIM_NEED_MAX;
    {
        int c;

        for (c = 0; c < WORLD_CELLS; ++c) { g_w.samphire[c] = 0u; }
    }
    check(sim_colony_stock(&g_s, &g_w, ITEM_SAMPHIRE) == 0u, "rake: the samphire is eaten");
    {
        int t;
        int regrew = 0;

        for (t = 0; t < (int)((SIM_COCKLE_REGROW + 1u) * SIM_GROW_STEP_TICKS) + 1500; ++t) {
            run(1);
            if (g_w.prop[bed] == (uint8_t)PROP_COCKLES) { regrew = 1; }
            /* Nobody eats the proof, and nobody dies of thirst on the way:
             * this is a case about a bed growing back. */
            hold_but(-1, -1);
        }
        check(regrew, "rake: the bed grows back");
    }
    check(g_w.prop[bed] == (uint8_t)PROP_COCKLES_RAKED, "rake: raked again, unasked");
    check(sim_colony_stock(&g_s, &g_w, ITEM_COCKLES) == 2u * SIM_RAKE_YIELD,
          "rake: the second raking is stocked");
    /* A cleared mark ends the round. */
    check(sim_designate(&g_s, &g_w, bed, DESIG_NONE) == 1, "rake: the mark cleared");
    g_w.prop[bed] = (uint8_t)PROP_COCKLES;
    run((int)SIM_GROW_STEP_TICKS + 10);
    check(g_w.prop[bed] == (uint8_t)PROP_COCKLES, "rake: unmarked, it is left alone");
    /* A bed growing back can be marked now. */
    g_w.prop[herb] = (uint8_t)PROP_SAMPHIRE_CUT;
    (void)sim_designate(&g_s, &g_w, herb, DESIG_NONE);
    check(sim_designate(&g_s, &g_w, herb, DESIG_GATHER) == 1, "rake: a picked patch takes a mark");
    /* The leader raking a bed himself leaves no standing mark. */
    g_w.prop[tile(11, 10)] = (uint8_t)PROP_COCKLES;
    check(sim_player_job(&g_s, &g_w, tile(11, 10)) == PLAYER_JOB_OK, "rake: the leader rakes");
    /* TIMES THREE, because this case has run past sunset by now and
     * a blow after dark takes up to 16/6 as long (SIM_NIGHT_MOON_RATE_16).
     * The claim is that he rakes it, not how many ticks it costs him. */
    run((int)(SIM_RAKE_WORK * SIM_RAKE_BLOW_EVERY) * 3 + 200);
    check(g_w.prop[tile(11, 10)] == (uint8_t)PROP_COCKLES_RAKED, "rake: he raked it");
    check(g_w.desig[tile(11, 10)] == DESIG_NONE, "rake: his own raking is not a standing mark");

}

/* ---- 9b. the round has a ceiling --------------------------------------
 *
 * The daily round never stopped, so a colony that had marked its beds kept
 * going back out for food it could not eat -- and being out at low water is
 * exactly what the tide is for. The mark has to STAND through this: the test
 * is that nobody works the bed, not that the round is cancelled. */

static void t_food_ceiling(void)
{
    int at[2];
    int bed   = tile(30, 20);
    int stock = tile(22, 24);
    int full  = (int)(2u * SIM_FOOD_PER_DAY * SIM_FOOD_DAYS_FULL);
    int t;

    at[0] = tile(10, 10);
    at[1] = tile(24, 20);
    flat_world(at, 2);
    g_w.prop[bed] = (uint8_t)PROP_COCKLES;
    (void)sim_designate(&g_s, &g_w, stock, DESIG_STOCK);
    check(sim_designate(&g_s, &g_w, bed, DESIG_RAKE) == 1, "full: the bed is marked");

    /* Days' food in the store for the two of them, topped up each tick so
     * eating does not quietly empty it under the test. */
    for (t = 0; t < 1500; ++t) {
        g_w.cockle[stock] = (uint8_t)full;
        run(1);
    }
    check(g_w.prop[bed] == (uint8_t)PROP_COCKLES,
          "FULL: nobody goes out on the round while the store holds days' food");
    check(g_w.desig[bed] == DESIG_RAKE, "full: and the mark still stands");
    check(sim_player_job_kind(&g_s, &g_w, bed) == JOB_KIND_RAKE,
          "full: the leader's own hands are never gated -- RAKE is still his");

    /* The store falls: the round starts again by itself, unasked. */
    g_w.cockle[stock] = 0u;
    for (t = 0; t < (int)SIM_GROW_STEP_TICKS + 1500; ++t) { run(1); }
    check(g_w.prop[bed] == (uint8_t)PROP_COCKLES_RAKED,
          "EMPTY AGAIN: the round resumes when the store falls");
}

/* ---- 10. save and load ------------------------------------------------------- */

static void t_save(void)
{
    int at[2];

    at[0] = tile(10, 10);
    at[1] = tile(30, 30);
    flat_world(at, 2);
    camp_done(tile(40, 40), 3u);
    g_s.pawn[1].need[NEED_HUNGER] = 123u;
    g_s.pawn[1].need[NEED_WARMTH] = 456u;
    g_s.pawn[1].need[NEED_REST]   = 789u;
    g_s.pawn[1].need_empty  = 7u;
    g_s.pawn[1].need_act    = (uint8_t)NEED_ACT_SLEEP;
    g_s.pawn[1].need_tile   = tile(40, 40);
    g_s.pawn[1].need_told   = 3u;
    g_s.pawn[1].need_cooked = 1u;
    g_s.sea_lost[ITEM_SAMPHIRE] = 9u;
    g_w.cockle[tile(5 + WORLD_MARGIN, 5 + WORLD_MARGIN)] = 4u;
    g_w.samphire[tile(6 + WORLD_MARGIN, 5 + WORLD_MARGIN)] = 2u;
    {
        uint32_t h0 = sim_hash(&g_s, &g_w);

        check(save_write(&g_w, &g_s, "build/test_needs.sav", 1u) == SAVE_OK, "save: written");
        g_s.pawn[1].need[NEED_HUNGER] = 1u;
        g_s.camp.hearth = 0u;
        g_w.cockle[tile(5 + WORLD_MARGIN, 5 + WORLD_MARGIN)] = 0u;
        check(save_read(&g_w, &g_s, "build/test_needs.sav", NULL) == SAVE_OK, "save: read");
        conn_rebuild(&g_w);
        check((g_s.pawn[1].need[NEED_HUNGER] == 123u) && (g_s.pawn[1].need[NEED_WARMTH] == 456u) &&
                  (g_s.pawn[1].need[NEED_REST] == 789u), "save: the needs");
        check((g_s.pawn[1].need_act == (uint8_t)NEED_ACT_SLEEP) &&
                  (g_s.pawn[1].need_tile == tile(40, 40)) && (g_s.pawn[1].need_empty == 7u) &&
                  (g_s.pawn[1].need_told == 3u) && (g_s.pawn[1].need_cooked == 1u),
              "save: the errand");
        check(g_s.camp.hearth == (uint16_t)(3u * SIM_HEARTH_WOOD_TICKS), "save: the hearth");
        check(g_s.sea_lost[ITEM_SAMPHIRE] == 9u, "save: the sea's tally of food");
        check((g_w.cockle[tile(5 + WORLD_MARGIN, 5 + WORLD_MARGIN)] == 4u) &&
                  (g_w.samphire[tile(6 + WORLD_MARGIN, 5 + WORLD_MARGIN)] == 2u),
              "save: the food layers");
        check(sim_hash(&g_s, &g_w) == h0, "save: the hash is restored");
    }
}

/* A schema-15 file: no needs block. Everyone loads fed and rested, and the
 * flats are given their food. */
static void t_v15(void)
{
    static uint8_t payload[SAVE_PAYLOAD_V38_MAX];
    save_header_t  head;
    FILE          *fh;
    size_t         len;
    uint32_t       h = 2166136261u;
    size_t         i;
    int            food = 0;

    arena_reset();
    check(world_init(&g_w, 1234u), "v15: world allocates");
    check(conn_init() && path_init() && chron_init(), "v15: subsystems");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_w);
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, NULL), "v15: sim_init");
    for (i = 0u; i < (size_t)WORLD_CELLS; ++i) {
        if ((g_w.prop[i] == (uint8_t)PROP_COCKLES) || (g_w.prop[i] == (uint8_t)PROP_SAMPHIRE)) {
            g_w.prop[i] = (uint8_t)PROP_NONE;   /* a world from before food */
        }
    }
    g_s.pawn[0].need[NEED_HUNGER] = 10u;
    check(save_write(&g_w, &g_s, "build/test_needs_15.sav", 1u) == SAVE_OK, "v15: saved");
    fh = fopen("build/test_needs_15.sav", "rb");
    check(fh != NULL, "v15: reopened");
    if (fh == NULL) { return; }
    check(fread(&head, sizeof head, 1u, fh) == 1u, "v15: header");
    len = (size_t)head.payload_bytes;
    check((len <= sizeof payload) && (fread(payload, len, 1u, fh) == 1u), "v15: payload");
    (void)fclose(fh);
    /* Back to schema 15: the site and the archipelago come off with the
     * rest. The site used to ride the cap's slack; the archipelago cannot. */
    len -= SAVE_CHAN_BYTES + SAVE_NEEDS_BYTES + SAVE_SITE_BYTES
           + SAVE_OVERWORLD_BYTES + SAVE_KNOW_BYTES
           + SAVE_SEEPS_BYTES + SAVE_PEOPLE_BYTES + SAVE_PRACTICE_BYTES
           + SAVE_TENURE_BYTES + SAVE_SEASON_BYTES + SAVE_ARRIVAL_BYTES + SAVE_WRECK_BYTES + SAVE_STORM_BYTES + SAVE_TALE_BYTES;
    for (i = 0u; i < len; ++i) { h ^= (uint32_t)payload[i]; h *= 16777619u; }
    head.save_schema   = 15u;
    head.payload_bytes = (uint32_t)len;
    head.checksum      = h;
    fh = fopen("build/test_needs_15.sav", "wb");
    check(fh != NULL, "v15: rewritten");
    if (fh == NULL) { return; }
    check((fwrite(&head, sizeof head, 1u, fh) == 1u) && (fwrite(payload, len, 1u, fh) == 1u),
          "v15: bytes");
    (void)fclose(fh);
    check(save_read(&g_w, &g_s, "build/test_needs_15.sav", NULL) == SAVE_OK, "v15: loads");
    check(g_s.pawn[0].need[NEED_HUNGER] == (uint16_t)SIM_NEED_MAX, "v15: fed");
    check(g_s.pawn[0].need_act == (uint8_t)NEED_ACT_NONE, "v15: on no errand");
    for (i = 0u; i < (size_t)WORLD_CELLS; ++i) {
        if ((g_w.prop[i] == (uint8_t)PROP_COCKLES) || (g_w.prop[i] == (uint8_t)PROP_SAMPHIRE)) {
            food++;
        }
    }
    check(food > 0, "v15: the flats are given food");
}

/* ---- 11. worldgen puts food where it belongs, within reach ------------------- */

static void t_worldgen(void)
{
    uint32_t seed;

    for (seed = 1u; seed <= 6u; ++seed) {
        worldgen_bands_t bands;
        int i;
        int beds = 0;
        int herbs = 0;
        int off = 0;

        arena_reset();
        check(world_init(&g_w, seed), "worldgen: world");
        check(conn_init() && path_init() && chron_init(), "worldgen: subsystems");
        worldgen_build(&g_w);
        conn_rebuild(&g_w);
        /* THE BANDS ARE ASKED OF THE SITE, not written down here. They were
         * literals in `worldgen.h` and this test named them; now they derive
         * from the tide's marks and a test that carried its own copy would be
         * the parallel copy one layer out. */
        worldgen_bands(&g_w, &bands);
        for (i = 0; i < WORLD_CELLS; ++i) {
            uint16_t b = world_band(&g_w, i);

            if (g_w.prop[i] == (uint8_t)PROP_COCKLES) {
                beds++;
                if ((b < bands.cockle_lo) || (b > bands.cockle_hi) ||
                    (g_w.kind[i] != (uint8_t)K_FLOOR)) { off++; }
            }
            if (g_w.prop[i] == (uint8_t)PROP_SAMPHIRE) {
                herbs++;
                if ((b < bands.samphire_lo) || (b > bands.samphire_hi)) { off++; }
            }
        }
        (void)printf("    worldgen %u: %d cockle beds, %d samphire\n", (unsigned)seed, beds, herbs);
        check((beds > 20) && (herbs > 10), "worldgen: food on every seed");
        check(off == 0, "worldgen: all of it in its bands, on floor");
    }
}

/* ---- 12. the sea takes food left low, like anything else --------------------- */

static void t_drift(void)
{
    int at[1];
    int low = tile(30, 60);
    int r;

    at[0] = tile(10, 10);
    flat_world(at, 1);
    for (r = 40; r < WORLD_H - WORLD_MARGIN; ++r) { world_set_band(&g_w, tile(30, r), 1u); }
    conn_rebuild(&g_w);
    g_w.cockle[low] = 8u;
    run(3200);
    check(g_s.sea_lost[ITEM_COCKLES] > 0u, "drift: the sea took the cockles");
    check(g_w.cockle[low] == 0u, "drift: none left where they lay");
}


/* ---- 19. THE FIRE IS THE BASELINE, AND THE CAMP IS NOT A GATE -----
 *
 * Every clause below was FALSE before this chunk: warmth, a cooked meal and a
 * night's rest above the bare ground all needed a FINISHED CAMP, so a colony
 * that rallied slowly had needs it could do nothing about. */
static void t_fire(void)
{
    int at[2];
    int spot;
    int i;

    at[0] = tile(20, 20);
    at[1] = tile(22, 20);
    flat_world(at, 2);
    spot = tile(21, 21);

    /* NO WOOD, NO FIRE, and the refusal is its own reason. */
    check(sim_fire_check(&g_s, &g_w, (int32_t)spot) == FIRE_ERR_NO_WOOD,
          "fire: no wood in reach, and the refusal says so");
    g_w.wood[spot] = (uint8_t)SIM_FIRE_LIGHT_WOOD;
    check(sim_fire_check(&g_s, &g_w, (int32_t)spot) == FIRE_OK,
          "fire: a few wood on dry ground is all it takes");

    /* WOOD A STEP AWAY IS IN REACH, AND A STUMP IN FRONT OF HIM IS NOT THE END
     * OF IT: he has just cut the tree he is facing. */
    g_s.pawn[0].tile = (int32_t)tile(20, 20);
    g_w.wood[spot] = 0u;
    g_w.wood[tile(20, 20)] = (uint8_t)SIM_FIRE_LIGHT_WOOD;
    check(sim_fire_check(&g_s, &g_w, (int32_t)spot) == FIRE_OK, "fire: wood at his feet will do");
    g_w.prop[spot] = (uint8_t)PROP_STUMP;
    check(sim_fire_check(&g_s, &g_w, (int32_t)spot) == FIRE_ERR_BLOCKED, "fire: not on a stump");
    i = (int)sim_fire_spot(&g_s, &g_w, (int32_t)spot);
    check((i != spot) && (sim_fire_check(&g_s, &g_w, (int32_t)i) == FIRE_OK),
          "fire: but beside it");
    g_w.prop[spot] = (uint8_t)PROP_NONE;
    check(sim_fire_spot(&g_s, &g_w, (int32_t)spot) == (int32_t)spot, "fire: clear, it goes there");

    /* LIT ON THE FIRST EVENING, WITH NO CAMP ANYWHERE. */
    check(g_s.camp.state == (uint8_t)CAMP_NONE, "fire: PRECONDITION -- no camp");
    check(sim_light_fire(&g_s, &g_w, (int32_t)spot), "FIRE: it is lit");
    drain();
    check(sim_fire_tile(&g_s) == (int32_t)spot, "fire: it burns where he lit it");
    check(g_w.wood[tile(20, 20)] == 0u, "fire: and it took the wood");
    check(sim_any_fire_lit(&g_s), "fire: the colony has a fire");
    check(sim_at_fire(&g_s, (int32_t)tile(21, 20)), "fire: a tile beside it is AT it");
    check(!sim_at_fire(&g_s, (int32_t)tile(40, 40)), "fire: a tile far off is not");
    check(g_seen[SEV_FIRE_LIT] == 1u, "fire: and the colony is told");

    /* ONE AT A TIME (sim.h says why: it is where they gather). */
    g_w.wood[tile(30, 30)] = (uint8_t)SIM_FIRE_LIGHT_WOOD;
    check(sim_fire_check(&g_s, &g_w, (int32_t)tile(30, 30)) == FIRE_ERR_ALREADY,
          "fire: one loose fire at a time");

    /* IT WARMS WHOEVER IS NEAR IT, WITH NO CAMP, AND NO VERB DOES IT. */
    check(warmth_over(1, tile(22, 20), 300) > 0,
          "FIRE: a colonist beside the fire is warmed, with no camp");
    g_s.pawn[0].need[NEED_WARMTH] = 300u;
    check(!sim_leader_can_need(&g_s, &g_w, NEED_ACT_WARM),
          "FIRE: and the leader is offered no WARM, even at it");
    g_s.pawn[0].need[NEED_WARMTH] = (uint16_t)SIM_NEED_MAX;

    /* IT COOKS. */
    need_cancel_all();
    g_w.desig[tile(21, 22)] = DESIG_STOCK;
    g_w.cockle[tile(21, 22)] = 9u;
    g_s.pawn[1].need[NEED_HUNGER] = (uint16_t)(SIM_NEED_SEEK - 50u);
    run(900);
    check(g_s.pawn[1].need[NEED_HUNGER] >= (uint16_t)SIM_NEED_SATED,
          "fire: he ate");
    /* A COOKED MEAL AND NOT A RAW ONE: SIM_EAT_COOKED a mouthful against
     * SIM_EAT_RAW, so the store falls by fewer cockles than raw eating would
     * have taken. That is the observable; `need_cooked` is transient. */
    check(g_w.cockle[tile(21, 22)] >=
          (uint8_t)(9u - (((SIM_NEED_SATED - (SIM_NEED_SEEK - 50u)) +
                           SIM_EAT_COOKED - 1u) / SIM_EAT_COOKED) - 1u),
          "FIRE: and the meal was COOKED, with no camp built");

    /* SLEEPING ROUGH STAYS POSSIBLE AND RESTORES LESS THAN A FIRE. The same
     * colonist both nights: the leader sleeps on rungs of his own. */
    {
        uint16_t from = (uint16_t)(SIM_NEED_SEEK - 50u);
        uint16_t by_fire;
        uint16_t rough;

        need_cancel_all();
        for (i = 0; i < g_s.pawn_n; ++i) { g_s.pawn[i].need[NEED_REST] = from; }
        g_s.pawn[1].tile      = (int32_t)tile(21, 20);   /* beside the fire */
        g_s.pawn[1].need_act  = (uint8_t)NEED_ACT_SLEEP;
        g_s.pawn[1].need_tile = (int32_t)tile(21, 20);
        run(1200);
        by_fire = (uint16_t)(g_s.pawn[1].need[NEED_REST] - from);
        need_cancel_all();
        g_s.pawn[1].need[NEED_REST] = from;
        g_s.pawn[1].tile      = (int32_t)tile(60, 60);   /* rough, far off */
        g_s.pawn[1].need_act  = (uint8_t)NEED_ACT_SLEEP;
        g_s.pawn[1].need_tile = (int32_t)tile(60, 60);
        run(1200);
        rough = (uint16_t)(g_s.pawn[1].need[NEED_REST] - from);
        check(by_fire > rough,
              "FIRE: a night by the fire restores more than a night on the ground");
        check(g_s.pawn[1].need[NEED_REST] > from,
              "fire: and sleeping rough still restores something");
    }

    /* IT BURNS ITS WOOD AND IT GOES OUT. Banked at a quarter the rate with
     * nobody at it, so the wait is the fuel times SIM_HEARTH_BANKED_EVERY. */
    need_cancel_all();
    for (i = 0; i < g_s.pawn_n; ++i) {
        g_s.pawn[i].tile = (int32_t)tile(60, 60);
        g_s.pawn[i].need[NEED_HUNGER] = (uint16_t)SIM_NEED_MAX;
        g_s.pawn[i].need[NEED_WARMTH] = (uint16_t)SIM_NEED_MAX;
        g_s.pawn[i].need[NEED_REST]   = (uint16_t)SIM_NEED_MAX;
        g_s.pawn[i].need[NEED_THIRST]   = (uint16_t)SIM_NEED_MAX;
    }
    g_s.fire.fuel = 40u;
    run((40 * (int)SIM_HEARTH_BANKED_EVERY) + 8);
    check(sim_fire_tile(&g_s) < 0, "FIRE: it burns its wood and goes out");
    check(g_seen[SEV_FIRE_OUT] == 1u, "fire: and the colony is told that too");
    check(!sim_any_fire_lit(&g_s), "fire: no camp, no fire, nothing lit");
}
/* ---- 19b. PEOPLE GATHER AROUND THE FIRE, NOT ON IT ---------------------- */
static void t_gather(void)
{
    int at[4];
    int spot = tile(30, 30);
    int i;
    int j;

    at[0] = tile(10, 10);
    at[1] = tile(34, 30);
    at[2] = tile(30, 35);
    at[3] = tile(26, 27);
    flat_world(at, 4);
    g_w.wood[spot] = (uint8_t)SIM_FIRE_LIGHT_WOOD;
    g_s.pawn[0].tile = (int32_t)tile(29, 30);
    check(sim_light_fire(&g_s, &g_w, (int32_t)spot), "gather: lit");
    g_s.pawn[0].tile = (int32_t)tile(10, 10);
    /* The evening: the drift brings them to the fire. */
    g_s.tick = SIM_SUNSET_TICK + SIM_TWILIGHT_TICKS;
    for (i = 1; i < 4; ++i) { g_s.pawn[i].idle_wait = 0u; }
    run(300);
    for (i = 1; i < 4; ++i) {
        check(cheb_needs(g_s.pawn[i].tile, (int32_t)spot) <= SIM_FIRE_R,
              "gather: the evening brings them to the fire");
        check(g_s.pawn[i].tile != (int32_t)spot, "gather: and nobody stands on it");
        for (j = 1; j < i; ++j) {
            check(g_s.pawn[i].tile != g_s.pawn[j].tile, "gather: each to a place of its own");
        }
    }
    /* The night: they lie down around it too. */
    g_s.tick = SIM_SLEEP_TICK;
    run(300);
    for (i = 1; i < 4; ++i) {
        check(sim_pawn_need_act(&g_s, i) == NEED_ACT_SLEEP, "gather: asleep at the fire");
        check(g_s.pawn[i].tile != (int32_t)spot, "gather: and not on it");
        for (j = 1; j < i; ++j) {
            check(g_s.pawn[i].tile != g_s.pawn[j].tile, "gather: side by side, not heaped");
        }
    }
}

/* Wood in the colony's hands, on the ground and on the fire, all told. */
static uint32_t wood_all(void)
{
    uint32_t n = 0u;
    int      i;

    for (i = 0; i < WORLD_CELLS; ++i) { n += g_w.wood[i]; }
    for (i = 0; i < g_s.pawn_n; ++i) {
        if ((g_s.pawn[i].carry > 0u) && (g_s.pawn[i].carry_kind == (uint8_t)ITEM_WOOD)) {
            n += g_s.pawn[i].carry;
        }
    }
    return n + g_s.wood_to_hearth + g_s.wood_to_camp;
}

/* ---- 19c. THE COLONY FEEDS ITS LOOSE FIRE -------------------------------- */
static void t_feed(void)
{
    int      at[3];
    int      spot  = tile(30, 30);
    int      stock = tile(40, 30);
    uint32_t w0;
    int      t;
    int      most = 0;

    at[0] = tile(10, 10);
    at[1] = tile(32, 30);
    at[2] = tile(30, 33);
    flat_world(at, 3);
    g_w.wood[spot] = (uint8_t)SIM_FIRE_LIGHT_WOOD;
    g_s.pawn[0].tile = (int32_t)tile(29, 30);
    check(sim_light_fire(&g_s, &g_w, (int32_t)spot), "feed: lit");
    g_s.pawn[0].tile = (int32_t)tile(10, 10);
    check(g_s.fire.fuel < (uint16_t)(SIM_FIRE_FEED_WOOD * SIM_HEARTH_WOOD_TICKS),
          "feed: PRECONDITION -- lit below the line");
    (void)sim_designate(&g_s, &g_w, stock, DESIG_STOCK);
    g_w.wood[stock] = 10u;
    /* And a camp blueprint that wants wood too: the third sink must not
     * lose or double-count a stick of it. */
    check(sim_place_camp(&g_s, &g_w, tile(50, 50)), "feed: a blueprint too");
    w0 = wood_all();
    for (t = 0; t < 900; ++t) {
        int i;
        int n = 0;

        run(1);
        for (i = 0; i < g_s.pawn_n; ++i) {
            if ((g_s.pawn[i].haul_state == (uint8_t)HAUL_FETCH_FIRE) ||
                (g_s.pawn[i].haul_state == (uint8_t)HAUL_TO_FIRE)) { n++; }
            /* A path may cross it; nobody stops on it. */
            check((g_s.pawn[i].tile != (int32_t)spot) || (i == 0) ||
                  (g_s.pawn[i].step < g_s.pawn[i].path.len), "feed: nobody stops on the fire");
        }
        if (n > most) { most = n; }
        check(g_s.fire.fuel <= (uint16_t)(SIM_FIRE_MAX_WOOD * SIM_HEARTH_WOOD_TICKS),
              "feed: never past what a fire holds");
    }
    (void)printf("    feed: fuel %u after 900 ticks, stock %u, camp wood %u\n",
                 (unsigned)g_s.fire.fuel, (unsigned)g_w.wood[stock],
                 (unsigned)g_s.camp.have[ITEM_WOOD]);
    check(most == 1, "feed: one colonist keeps the fire, not the whole colony");
    check(g_s.fire.fuel >= (uint16_t)(SIM_FIRE_FEED_WOOD * SIM_HEARTH_WOOD_TICKS),
          "FEED: a colonist brought wood and put it on");
    check(g_w.wood[stock] < 10u, "feed: from the stockpile");
    check(g_s.camp.have[ITEM_WOOD] > 0u, "feed: and the camp still got its wood");
    check(wood_all() == w0, "feed: every wood accounted for");

    /* BEFORE THE SLEEP BLOCK, and so through the night. */
    g_s.fire.fuel = (uint16_t)(3u * SIM_HEARTH_WOOD_TICKS - 1u);
    g_w.wood[stock] = 10u;
    g_s.tick = SIM_SLEEP_TICK - 900u;
    run(900);
    check(g_s.fire.fuel >= (uint16_t)((SIM_FIRE_FEED_WOOD - 1u) * SIM_HEARTH_WOOD_TICKS),
          "FEED: fed in the evening, before the colony lies down");
    run((int)(SIM_WAKE_TICK - SIM_SLEEP_TICK) + 1);
    check(sim_fire_tile(&g_s) == (int32_t)spot, "FEED: and it is still lit at dawn");
}


/* ---- 20. THE WATER PUTS IT OUT -----------------------------------
 *
 * A fire is NOT refused on ground the tide reaches (the refusal says why
 * and the player may still do it). This is the consequence that teaches it. */
static void t_fire_drowned(void)
{
    int at[1];
    int spot;

    at[0] = tile(20, 20);
    flat_world(at, 1);
    spot = tile(21, 21);
    g_w.wood[spot] = (uint8_t)SIM_FIRE_LIGHT_WOOD;
    check(sim_light_fire(&g_s, &g_w, (int32_t)spot), "drowned: lit");
    /* The flood arrives: a tile is under water when it is WET and its band is
     * below the waterline, which is `world_water_depth`'s own rule. */
    world_set_band(&g_w, spot, 0u);
    g_w.wet[spot] = 2u;
    g_w.tide.waterline = 4u;
    run(4);
    drain();
    check(sim_fire_tile(&g_s) < 0, "FIRE: the water put it out");
    check(g_seen[SEV_FIRE_DROWNED] == 1u,
          "fire: and the record keeps drowned apart from burnt out");
}


/* ---- 21. THIRST, AND THAT IT KILLS FASTEST -------------------
 *
 * Dehydration kills much faster than starvation. Both halves are asserted,
 * and the second is what makes the first mean anything. */
static void t_thirst(void)
{
    int at[3];
    int i;
    uint32_t thirst_at = 0u;
    uint32_t hunger_at = 0u;

    at[0] = tile(10, 10);
    at[1] = tile(40, 40);
    at[2] = tile(60, 60);
    flat_world(at, 3);
    g_w.seep_n = 0u;             /* no water anywhere: this is the clock */

    /* THE TWO CLOCKS, RUN SIDE BY SIDE ON ONE WORLD. Pawn 1 is given nothing
     * to drink and everything else; pawn 2 nothing to eat and everything
     * else; pawn 0 (the leader) everything, so the run does not end under
     * them. Long enough for hunger's whole clock: empty, then its window. */
    for (i = 0; i < (int)(SIM_DAY_TICKS * 6u); ++i) {
        int k;

        for (k = 0; k < NEED_COUNT; ++k) {
            g_s.pawn[0].need[k] = (uint16_t)SIM_NEED_MAX;
            if (k != NEED_THIRST) { g_s.pawn[1].need[k] = (uint16_t)SIM_NEED_MAX; }
            if (k != NEED_HUNGER) { g_s.pawn[2].need[k] = (uint16_t)SIM_NEED_MAX; }
        }
        run(1);
        if ((thirst_at == 0u) && (g_s.pawn[1].alive == 0u)) { thirst_at = g_s.tick; }
        if ((hunger_at == 0u) && (g_s.pawn[2].alive == 0u)) { hunger_at = g_s.tick; }
        if ((thirst_at != 0u) && (hunger_at != 0u)) { break; }
    }
    (void)printf("    thirst: dead at %u ticks; hunger at %u\n",
                 (unsigned)thirst_at, (unsigned)hunger_at);
    check(thirst_at > 0u, "THIRST: neglected, it kills");
    check(hunger_at > 0u, "thirst: PRECONDITION -- hunger still kills too");
    check(thirst_at < hunger_at,
          "THIRST: and it kills WELL BEFORE hunger would");
    check((hunger_at / 2u) > thirst_at,
          "THIRST: well before means at least twice as soon, not a hair");
    check(chron_has((uint8_t)EV_DIED_THIRST), "thirst: the chronicle says DIED OF THIRST");
}

/* ---- 22. DRINKING IS A WALK TO A SOURCE --------------------------
 *
 * There are no vessels: every drink is a journey. That is the seam, and this
 * is the case that says so. */
static void t_drink(void)
{
    int at[2];
    int seep;
    int i;

    at[0] = tile(10, 10);
    at[1] = tile(12, 10);
    flat_world(at, 2);
    seep = tile(30, 10);
    g_w.seep_n     = 1u;
    g_w.seep[0]    = (int32_t)seep;
    g_w.seep_spoil[0] = 0u;

    check(sim_nearest_seep(&g_w, at[1]) == seep, "drink: the seep is the nearest water");
    check(sim_seep_here(&g_w, (int32_t)seep), "drink: and it is drinkable");

    /* A THIRSTY COLONIST WALKS TO IT AND DRINKS. */
    for (i = 0; i < g_s.pawn_n; ++i) { hold_but(-1, -1); }
    g_s.pawn[1].need[NEED_THIRST] = (uint16_t)(SIM_NEED_SEEK - 50u);
    for (i = 0; i < 3000; ++i) {
        hold_but(1, NEED_THIRST);
        run(1);
        if (g_s.pawn[1].need[NEED_THIRST] >= (uint16_t)SIM_NEED_SATED) { break; }
    }
    check(g_s.pawn[1].need[NEED_THIRST] >= (uint16_t)SIM_NEED_SATED,
          "DRINK: he walked to the water and drank");
    check(cheb_needs(g_s.pawn[1].tile, (int32_t)seep) <= 1,
          "DRINK: and he had to BE there -- nobody carries water");

    /* SALT WATER IS NOT WATER. The sea gets into the seep at a high water and
     * it stays spoiled for SIM_SEEP_CLEAR_TIDES tides after. */
    g_w.seep_spoil[0] = (uint8_t)SIM_SEEP_CLEAR_TIDES;
    check(!sim_seep_here(&g_w, (int32_t)seep), "SPOILED: a seep the sea got into is not drinkable");
    check(sim_nearest_seep(&g_w, at[1]) < 0, "spoiled: and it is not offered as water");
    g_w.seep_spoil[0] = 0u;
    world_set_band(&g_w, seep, 0u);
    g_w.wet[seep] = 2u;
    g_w.tide.waterline = 4u;
    check(!sim_seep_here(&g_w, (int32_t)seep),
          "SPOILED: nor is one with the sea standing on it now");
}

/* ---- 22b. A THIRSTY COLONIST DRINKS BEFORE IT TURNS IN -----------
 *
 * The block holds a sleeper down until waking, and from below SEEK it drains
 * thirst past CRIT (seed 42 night 3, first_tide night 2: 13-78 at waking). */
static void bed_world(int seep)
{
    int at[3];
    int spot = tile(14, 12);

    at[0] = tile(10, 10);
    at[1] = tile(12, 10);
    at[2] = tile(16, 10);
    flat_world(at, 3);
    g_w.seep[0] = (int32_t)seep;
    g_w.seep_n  = (seep >= 0) ? 1u : 0u;
    g_w.wood[spot] = (uint8_t)SIM_FIRE_LIGHT_WOOD;
    g_s.pawn[0].tile = (int32_t)tile(13, 12);
    check(sim_light_fire(&g_s, &g_w, (int32_t)spot), "bed: lit");
    g_s.pawn[0].tile = (int32_t)tile(10, 10);
    g_s.fire.fuel = (uint16_t)(SIM_FIRE_MAX_WOOD * SIM_HEARTH_WOOD_TICKS);
}

static void t_drink_bed(void)
{
    int      seep = tile(34, 10);
    int32_t  l0;
    uint16_t lo = (uint16_t)SIM_NEED_MAX;
    uint16_t hi = 0u;
    int      drank2 = 0;
    int      slept1 = 0;
    int      drink_first = 0;
    int      i;

    /* AT THE BLOCK'S ONSET: under SEEK it walks to the water, then to bed. */
    bed_world(seep);
    g_s.tick = SIM_SLEEP_TICK;
    g_s.pawn[1].need[NEED_THIRST] = 340u;                    /* the sweep's bedtime */
    g_s.pawn[2].need[NEED_THIRST] = (uint16_t)SIM_NEED_SEEK; /* on the line: not under it */
    g_s.pawn[0].need[NEED_THIRST] = 340u;
    l0 = g_s.pawn[0].tile;
    for (i = 0; i < (int)(SIM_WAKE_TICK - SIM_SLEEP_TICK) - 1; ++i) {
        g_s.pawn[0].need[NEED_THIRST] = 340u;   /* thirsty, short of the line he goes by himself at */
        run(1);
        if (g_s.pawn[1].need[NEED_THIRST] < lo) { lo = g_s.pawn[1].need[NEED_THIRST]; }
        if (g_s.pawn[1].need[NEED_THIRST] > hi) { hi = g_s.pawn[1].need[NEED_THIRST]; }
        if (sim_pawn_need_act(&g_s, 2) == NEED_ACT_DRINK) { drank2 = 1; }
        if ((sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP) &&
            (g_s.pawn[1].need_tile == g_s.pawn[1].tile)) { slept1 = 1; }
    }
    (void)printf("    drink_bed: thirst 340 at onset, drank to %u, %u at the block's end\n",
                 (unsigned)hi, (unsigned)g_s.pawn[1].need[NEED_THIRST]);
    check(hi >= (uint16_t)SIM_NEED_SATED, "DRINK BED: under SEEK at the block, it drank first");
    check(slept1, "drink bed: and then it slept");
    check(sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP, "drink bed: still asleep at the block's end");
    check(g_s.pawn[1].need[NEED_THIRST] > (uint16_t)SIM_NEED_CRIT,
          "DRINK BED: and woke above CRIT, not near empty");
    check(lo >= 300u, "drink bed: thirst never ran down in the block");
    check(drank2 == 0, "drink bed: on the SEEK line it went straight to bed");
    check(sim_pawn_need_act(&g_s, 2) == NEED_ACT_SLEEP, "drink bed: asleep, the other one");
    check((g_s.pawn[0].tile == l0) &&
              (sim_pawn_need_act(&g_s, 0) == NEED_ACT_NONE),
          "drink bed: the leader is the player's, and is not walked to water");

    /* AN EARLY NIGHT TOO: rest sends it to bed before the block, and a sleep
     * then runs on into it, so the same drink comes first. */
    bed_world(seep);
    g_s.tick = SIM_SUNSET_TICK - 2000u;
    g_s.pawn[1].need[NEED_REST]   = (uint16_t)(SIM_REST_SEEK - 1u);
    g_s.pawn[1].need[NEED_THIRST] = (uint16_t)(SIM_NEED_SEEK - 50u);
    slept1 = 0;
    for (i = 0; i < 2000; ++i) {
        run(1);
        if ((slept1 == 0) && (sim_pawn_need_act(&g_s, 1) == NEED_ACT_DRINK)) { drink_first = 1; }
        if (sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP) { slept1 = 1; }
    }
    check(drink_first, "DRINK BED: an early night under SEEK drinks before it lies down");
    check(slept1, "drink bed: and lies down after");
    check(g_s.pawn[1].need[NEED_THIRST] >= (uint16_t)(SIM_NEED_SATED - 200u),
          "drink bed: having drunk");

    /* NO WATER IT CAN REACH: it turns in thirsty, as it did before. */
    bed_world(-1);
    g_s.tick = SIM_SLEEP_TICK;
    g_s.pawn[1].need[NEED_THIRST] = 340u;
    run(600);
    check(sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP,
          "DRINK BED: with no water to walk to, it turns in anyway");
}

/* ONE ALREADY ASLEEP AS THE BLOCK OPENS is checked as if turning in: seed 42
 * night 3's nap at thirst 645 ran into the block and woke at 64. */
static void asleep_at(int p, uint16_t thirst)
{
    g_s.pawn[p].need[NEED_REST]   = 500u;   /* napping, not yet rested */
    g_s.pawn[p].need[NEED_THIRST] = thirst;
    g_s.pawn[p].need_act  = (uint8_t)NEED_ACT_SLEEP;
    g_s.pawn[p].need_tile = g_s.pawn[p].tile;
}

static void t_drink_block_asleep(void)
{
    int      seep = tile(34, 10);
    int32_t  bed2;
    uint16_t hi = 0u;
    int      relay = 0;
    int      drank2 = 0;
    int      i;

    bed_world(seep);
    g_s.tick = SIM_SLEEP_TICK - 20u;
    asleep_at(1, 400u);
    asleep_at(2, (uint16_t)(SIM_NEED_SEEK + 10u));   /* over the line at onset: left asleep */
    bed2 = g_s.pawn[2].tile;
    run(30);
    check(sim_pawn_need_act(&g_s, 1) != NEED_ACT_SLEEP,
          "DRINK BLOCK: asleep under SEEK as the block opens, it gets up");
    for (i = 0; i < (int)(SIM_WAKE_TICK - SIM_SLEEP_TICK) - 20; ++i) {
        run(1);
        if (g_s.pawn[1].need[NEED_THIRST] > hi) { hi = g_s.pawn[1].need[NEED_THIRST]; }
        if ((hi >= (uint16_t)SIM_NEED_SATED) &&
            (sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP)) { relay = 1; }
        if (sim_pawn_need_act(&g_s, 2) == NEED_ACT_DRINK) { drank2 = 1; }
    }
    (void)printf("    drink_block: asleep at 400 as the block opens, drank to %u, %u at its end\n",
                 (unsigned)hi, (unsigned)g_s.pawn[1].need[NEED_THIRST]);
    check(hi >= (uint16_t)SIM_NEED_SATED, "DRINK BLOCK: it drank to sated");
    check(relay, "DRINK BLOCK: and lay back down");
    check(g_s.pawn[1].need[NEED_THIRST] > (uint16_t)SIM_NEED_CRIT,
          "DRINK BLOCK: and woke above CRIT");
    check((drank2 == 0) && (g_s.pawn[2].tile == bed2) &&
              (sim_pawn_need_act(&g_s, 2) == NEED_ACT_SLEEP),
          "drink block: over the SEEK line it sleeps on where it lay");

    /* NO WATER IT CAN REACH: it sleeps on, thirsty, where it lay. */
    bed_world(-1);
    g_s.tick = SIM_SLEEP_TICK - 20u;
    asleep_at(1, 400u);
    bed2 = g_s.pawn[1].tile;
    run(600);
    check((sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP) && (g_s.pawn[1].tile == bed2),
          "DRINK BLOCK: with no water to walk to, it sleeps on");
}

/* AFTER DARK THE WALK TO WATER KEEPS THE NIGHT'S REACH: seed 42 night 3's
 * onset walk went 40 tiles out from the fire onto the flats. A seep past
 * SIM_NIGHT_REACH of the fire is no water at bedtime; by day it still is. */
static void t_drink_night_reach(void)
{
    int      far_seep = tile(14 + SIM_NIGHT_REACH + 6, 10);   /* the fire is at 14,12 */
    int32_t  bed1;
    int      drank = 0;
    int      drink_first = 0;
    int      i;

    bed_world(far_seep);
    g_s.tick = SIM_SLEEP_TICK;
    g_s.pawn[1].need[NEED_THIRST] = 340u;
    for (i = 0; i < 600; ++i) {
        run(1);
        if (g_s.pawn[1].need_act == (uint8_t)NEED_ACT_DRINK) { drank = 1; }
    }
    check((drank == 0) && (sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP),
          "NIGHT REACH: water past the night's reach at the block, it turns in thirsty");

    bed_world(far_seep);
    g_s.tick = SIM_SLEEP_TICK - 20u;
    asleep_at(1, 400u);
    bed1 = g_s.pawn[1].tile;
    drank = 0;
    for (i = 0; i < 600; ++i) {
        run(1);
        if (g_s.pawn[1].need_act == (uint8_t)NEED_ACT_DRINK) { drank = 1; }
    }
    check((drank == 0) && (g_s.pawn[1].tile == bed1) &&
              (sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP),
          "NIGHT REACH: asleep as the block opens, it is not got up for water past the reach");

    /* BY DAY THE SAME WATER IS STILL DRUNK BEFORE AN EARLY NIGHT. */
    bed_world(far_seep);
    g_s.tick = SIM_SUNSET_TICK - 2000u;
    g_s.pawn[1].need[NEED_REST]   = (uint16_t)(SIM_REST_SEEK - 1u);
    g_s.pawn[1].need[NEED_THIRST] = (uint16_t)(SIM_NEED_SEEK - 50u);
    for (i = 0; i < 400; ++i) {
        run(1);
        if (g_s.pawn[1].need_act == (uint8_t)NEED_ACT_DRINK) { drink_first = 1; }
    }
    check(drink_first, "night reach: before sunset the far water is still drunk before bed");
}

/* ---- 22c. NIGHT HAULING IS TIER B LIKE THE REST -----------
 *
 * Seed 7 night 4: a colonist set out to haul at 6,010 under a new moon and was
 * cut off on the flats. Carrying is moon-gated away from the fire, so
 * after dark a load is fetched only where a rake would be sent: a moon to go
 * by, company, and within SIM_NIGHT_REACH of the fire. By day it is fetched. */
static int haul_world(int pile, uint32_t tick, uint32_t moon, int lone, int fire)
{
    int at[3];
    int i;

    at[0] = tile(10, 10);
    at[1] = tile(12, 10);
    at[2] = tile(16, 10);
    flat_world(at, lone ? 2 : 3);
    for (i = 0; i < WORLD_CELLS; ++i) { vis_learn(g_w.vis, i, 1, 0); }
    if (fire != 0) {
        int spot = tile(14, 12);

        g_w.wood[spot] = (uint8_t)SIM_FIRE_LIGHT_WOOD;
        g_s.pawn[0].tile = (int32_t)tile(13, 12);
        check(sim_light_fire(&g_s, &g_w, (int32_t)spot), "night haul: lit");
        g_s.pawn[0].tile = (int32_t)tile(10, 10);
        g_s.fire.fuel = (uint16_t)(SIM_FIRE_MAX_WOOD * SIM_HEARTH_WOOD_TICKS);
    }
    (void)sim_designate(&g_s, &g_w, tile(14, 16), DESIG_STOCK);
    g_w.wood[pile] = 2u;
    g_w.moon = moon;
    g_s.tick = tick;
    for (i = 0; i < 120; ++i) {
        int p;

        run(1);
        for (p = 1; p < g_s.pawn_n; ++p) {
            int j = (int)g_s.pawn[p].job;

            if ((j >= 0) && (g_s.job[j].kind == (uint8_t)JOB_KIND_HAUL)) { return 1; }
        }
    }
    return 0;
}

static void t_night_haul(void)
{
    uint32_t night = (uint32_t)SIM_SUNSET_TICK + 900u;
    uint32_t moon  = (uint32_t)WORLD_MOON_HALF;
    int      near  = tile(20, 14);
    int      far   = tile(14 + SIM_NIGHT_REACH + 6, 14);

    check(haul_world(near, 2000u, 0u, 0, 0) != 0,
          "night haul: by day the load is fetched, moon or none");
    check(sim_is_night(&g_s) == 0, "night haul: tick 2000 is day");
    check(haul_world(near, night, 0u, 0, 0) == 0,
          "NIGHT HAUL: with no moon, no load is fetched away from the fire");
    check(sim_is_night(&g_s) != 0, "night haul: and that was after dark");
    check(haul_world(near, night, moon, 0, 0) != 0,
          "night haul: under the moon, with company, it is fetched");
    check(haul_world(near, night, moon, 1, 0) == 0,
          "NIGHT HAUL: one colonist alone does not go out for it");
    check(haul_world(far, night, moon, 0, 1) == 0,
          "NIGHT HAUL: past the night's reach of the fire it is left");
    check(haul_world(near, night, moon, 0, 1) != 0,
          "night haul: within the reach of the fire it is fetched");
    check(haul_world(far, 2000u, moon, 0, 1) != 0,
          "night haul: and the far load by day");
}

/* The camp's fetch, the same: wood in a stockpile past the night's reach of
 * the fire is not fetched for the blueprint after dark; by day it is. */
static int supply_world(uint32_t tick)
{
    int at[3];
    int stock = tile(14 + SIM_NIGHT_REACH + 6, 14);
    int spot  = tile(14, 12);
    int i;

    at[0] = tile(10, 10);
    at[1] = tile(12, 10);
    at[2] = tile(16, 10);
    flat_world(at, 3);
    for (i = 0; i < WORLD_CELLS; ++i) { vis_learn(g_w.vis, i, 1, 0); }
    g_w.wood[spot] = (uint8_t)SIM_FIRE_LIGHT_WOOD;
    g_s.pawn[0].tile = (int32_t)tile(13, 12);
    check(sim_light_fire(&g_s, &g_w, (int32_t)spot), "night supply: lit");
    g_s.pawn[0].tile = (int32_t)tile(10, 10);
    g_s.fire.fuel = (uint16_t)(SIM_FIRE_MAX_WOOD * SIM_HEARTH_WOOD_TICKS);
    check(sim_place_camp(&g_s, &g_w, tile(20, 20)), "night supply: camp placed");
    (void)sim_designate(&g_s, &g_w, stock, DESIG_STOCK);
    g_w.wood[stock] = 10u;
    g_w.moon = (uint32_t)WORLD_MOON_HALF;
    g_s.tick = tick;
    for (i = 0; i < 120; ++i) {
        int p;

        run(1);
        for (p = 1; p < g_s.pawn_n; ++p) {
            int j = (int)g_s.pawn[p].job;

            if ((j >= 0) && (g_s.job[j].kind == (uint8_t)JOB_KIND_SUPPLY)) { return 1; }
        }
    }
    return 0;
}

static void t_night_supply(void)
{
    check(supply_world(2000u) != 0, "night supply: by day the camp's wood is fetched");
    check(supply_world((uint32_t)SIM_SUNSET_TICK + 900u) == 0,
          "NIGHT SUPPLY: after dark, not from a stockpile past the fire's reach");
}

/* ---- 22d. CUT OFF IN THE SLEEP BLOCK, IT SLEEPS ON SAFE GROUND --
 *
 * Seed 27 night 4: cut off by the evening flood, a colonist stood awake on its
 * safe ground through most of the block (rest 417 -> 202), because the wait
 * for the turn took every tick and, the camp built, the open ground was
 * refused it above rest 200. Now in the block it lies down there at the
 * ground rung, camp or no camp. A walled pocket stands in for the water: the
 * hut cannot be walked to from inside it. Its middle row is low ground the
 * colony believes the sea reaches; the rest of it is ground believed safe. */
static void pocket_world(void)
{
    int at[3];
    int c;
    int r;

    at[0] = tile(10, 10);
    at[1] = tile(42, 40);   /* pawns are numbered in tile order */
    at[2] = tile(16, 50);
    flat_world(at, 3);
    for (r = 36; r <= 44; ++r) {
        for (c = 38; c <= 46; ++c) {
            if ((r == 36) || (r == 44) || (c == 38) || (c == 46)) {
                g_w.kind[tile(c, r)] = (uint8_t)K_WALL;
            }
        }
    }
    for (c = 39; c <= 45; ++c) { world_set_band(&g_w, tile(c, 40), 5u); }
    conn_rebuild(&g_w);
    g_s.hw_mark = (uint8_t)(FLAT_BAND - SIM_SAFE_MARGIN);   /* band 10 is safe, 5 is not */
    camp_done(tile(20, 20), 10u);
}

/* Runs `ticks` from `start`, keeping pawn 1 on the way home when `homeward`
 * (the turn would clear it), and returns whether it ended asleep where it lay. */
static int pocket_sleeps(uint32_t start, int ticks, int homeward)
{
    int i;

    g_s.tick = start;
    for (i = 0; i < ticks; ++i) {
        if (homeward != 0) {
            g_s.pawn[1].homeward   = (uint8_t)SIM_HOMEWARD_HOME;
            g_s.pawn[1].home_floor = 0u;
        }
        run(1);
    }
    return (sim_pawn_need_act(&g_s, 1) == NEED_ACT_SLEEP) &&
           (g_s.pawn[1].tile == g_s.pawn[1].need_tile);
}

static void t_cut_off_sleep(void)
{
    uint16_t r0;

    /* ON THE WAY HOME, IN THE BLOCK, AFTER THE CAMP: off the low row onto
     * the safe ground, and asleep there rather than standing. */
    pocket_world();
    r0 = g_s.pawn[1].need[NEED_REST] = 600u;
    check(pocket_sleeps((uint32_t)SIM_SLEEP_TICK, 300, 1) != 0,
          "CUT OFF: in the block, on the way home and the camp built, it sleeps where it stands");
    check(world_band(&g_w, (int)g_s.pawn[1].tile) >= (uint16_t)FLAT_BAND,
          "cut off: on the ground believed safe, not the low row");
    check(!sim_is_camp_tile(&g_s, g_s.pawn[1].tile), "cut off: in the open, not the hut");
    check(g_s.pawn[1].need[NEED_REST] > r0, "cut off: and the ground restores");
    check((sim_pawn_need_act(&g_s, 2) == NEED_ACT_SLEEP) &&
              sim_is_camp_tile(&g_s, g_s.pawn[2].tile),
          "cut off: the one who can reach the hut sleeps in it");
    (void)pocket_sleeps(g_s.tick, (int)(SIM_WAKE_TICK - g_s.tick) + 5, 1);
    check(sim_pawn_need_act(&g_s, 1) != NEED_ACT_SLEEP, "cut off: and it gets up at waking");

    /* CUT OFF ON AN ERRAND (seed 27's drink walks): the walk it was on ends
     * on the low row, off its safe ground. The errand is dropped and it
     * sleeps on the safe ground instead. */
    pocket_world();
    g_s.pawn[1].need[NEED_REST] = 600u;
    g_s.pawn[1].tile      = (int32_t)tile(42, 38);
    g_s.pawn[1].need_act  = (uint8_t)NEED_ACT_DRINK;
    g_s.pawn[1].need_tile = (int32_t)tile(44, 40);
    check(pocket_sleeps((uint32_t)SIM_SLEEP_TICK, 300, 1) != 0,
          "CUT OFF ON AN ERRAND: the walk off its safe ground is dropped and it sleeps");
    check(world_band(&g_w, (int)g_s.pawn[1].tile) >= (uint16_t)FLAT_BAND,
          "cut off on an errand: on the safe ground");

    /* THE TURN HAS COME AND THE WAY IS STILL SHUT: the same, with no news. */
    pocket_world();
    g_s.pawn[1].need[NEED_REST] = 600u;
    check(pocket_sleeps((uint32_t)SIM_SLEEP_TICK, 300, 0) != 0,
          "CUT OFF: no way to its bed after the turn, it still sleeps on the ground");

    /* BY DAY THE AFTER-CAMP RULE STANDS: tired but over CRIT, it is not put
     * down on the open ground. */
    pocket_world();
    g_s.pawn[1].need[NEED_REST] = (uint16_t)(SIM_REST_SEEK - 50u);
    check(pocket_sleeps(2000u, 300, 0) == 0,
          "cut off: by day, over CRIT and the camp built, no sleeping rough");
}

/* AND SO DOES ANY DRINK AFTER SUNSET, not only the one before bed:
 * seed 42's ordinary dusk and pre-dawn drinks still crossed the flats. The
 * nearest seep past SIM_NIGHT_REACH of the fire is passed over for one inside
 * it; with none inside it the colonist goes without; by day the nearest is
 * drunk at as before. The colonist stands at 30,10, the fire at 14,12. */
static int ordinary_drink(uint32_t day_tick, int with_near, int32_t *where)
{
    int far_seep  = tile(44, 10);   /* 14 from it, 30 from the fire */
    int near_seep = tile(14, 20);   /* 26 from it, 8 from the fire */
    int drank = 0;
    int i;

    bed_world(far_seep);
    if (with_near != 0) {
        g_w.seep[1]         = (int32_t)near_seep;
        g_w.seep_n          = 2u;
        g_w.seep_spoil[1]   = 0u;
        g_w.seep_touched[1] = 0u;
    }
    g_w.kind[g_s.pawn[1].tile] = (uint8_t)K_FLOOR;
    g_s.pawn[1].tile = (int32_t)tile(30, 10);
    g_w.kind[tile(30, 10)] = (uint8_t)K_PAWN;
    conn_rebuild(&g_w);
    g_s.tick = day_tick;
    g_s.pawn[1].need[NEED_THIRST] = (uint16_t)(SIM_NEED_SEEK - 50u);
    *where = -1;
    for (i = 0; i < 300; ++i) {
        run(1);
        if ((drank == 0) && (g_s.pawn[1].need_act == (uint8_t)NEED_ACT_DRINK)) {
            drank  = 1;
            *where = g_s.pawn[1].need_tile;
        }
    }
    return drank;
}

static void t_drink_night_ordinary(void)
{
    int32_t where;
    int     drank;

    drank = ordinary_drink(SIM_SUNSET_TICK + 100u, 0, &where);
    check(drank == 0, "NIGHT DRINK: at dusk, water past the night's reach is not walked to");
    drank = ordinary_drink(SIM_WAKE_TICK + 100u, 0, &where);
    check(drank == 0, "NIGHT DRINK: before dawn, nor then");
    drank = ordinary_drink(SIM_SUNSET_TICK + 100u, 1, &where);
    check((drank != 0) && (where == (int32_t)tile(14, 20)),
          "NIGHT DRINK: at dusk it walks to the further water inside the reach");
    drank = ordinary_drink(SIM_SUNSET_TICK - 2000u, 1, &where);
    check((drank != 0) && (where == (int32_t)tile(44, 10)),
          "night drink: by day the nearest water is drunk at, reach or no reach");
    drank = ordinary_drink(SIM_SUNSET_TICK - 2000u, 0, &where);
    check(drank != 0, "night drink: by day the far water alone is drunk at");
}

/* DRINK BEFORE DARK. With the seep past the night's reach, a
 * colonist at work that won't last the night is refused water all night (seeds
 * 42 and 27: thirst 0 by morning). Under SIM_THIRST_DUSK, once sunset is nearer
 * than the walk to the water and back, it puts the work down and drinks; over
 * that line, or earlier in the day, it works on. Bed_world's fire is at 14,12; the seep is 30 past it. */
static int32_t  g_dusk_from;
static uint16_t g_dusk_hi;

static uint32_t dusk_drink(uint32_t day_tick, uint16_t thirst, int seep, int ticks)
{
    static const int trees[6][2] = { {10, 14}, {11, 15}, {12, 14}, {13, 15}, {9, 15}, {12, 16} };
    uint32_t t0 = 0u;
    int      i;

    bed_world(seep);
    for (i = 0; i < 6; ++i) {
        int t = tile(trees[i][0], trees[i][1]);

        g_w.prop[t] = (uint8_t)PROP_TREE;
        (void)sim_designate(&g_s, &g_w, t, DESIG_CHOP);
    }
    g_s.tick = day_tick - 40u;
    run(40);
    check(g_s.pawn[1].job >= 0, "dusk drink: at work");
    g_s.pawn[1].need[NEED_THIRST] = thirst;
    g_s.pawn[0].need[NEED_THIRST] = thirst;
    g_dusk_from = -1;
    g_dusk_hi   = 0u;
    for (i = 0; i < ticks; ++i) {
        if (g_s.pawn[1].need[NEED_THIRST] > g_dusk_hi) { g_dusk_hi = g_s.pawn[1].need[NEED_THIRST]; }
        if ((t0 == 0u) && (g_s.pawn[1].need_act == (uint8_t)NEED_ACT_DRINK)) {
            t0 = sim_day_tick(&g_s);
            g_dusk_from = g_s.pawn[1].tile;
        }
        run(1);
    }
    return t0;
}

static void t_drink_dusk(void)
{
    int      seep = tile(44, 10);
    uint32_t t0;
    uint32_t walk;

    /* AS THE LIGHT GOES: under the line, over SEEK (the earlier line would
     * leave it crossing SEEK after sunset), with the far water a walk away. */
    t0 = dusk_drink(SIM_SUNSET_TICK - 420u, (uint16_t)(SIM_THIRST_DUSK - 50u), seep, 600);
    walk = (g_dusk_from >= 0)
               ? 2u * (uint32_t)dist((int)g_dusk_from, seep) * (uint32_t)SIM_MOVE_TICKS : 0u;
    (void)printf("    drink_dusk: at work under the dusk line, put down for water at %u (sunset %u, walk and back %u)\n",
                 (unsigned)t0, (unsigned)SIM_SUNSET_TICK, (unsigned)walk);
    check((t0 != 0u) && (t0 < SIM_SUNSET_TICK),
          "DUSK DRINK: under the line at work as sunset nears, it drinks before dark");
    check((t0 != 0u) && ((SIM_SUNSET_TICK - t0) <= walk) && ((SIM_SUNSET_TICK - t0) + 40u > walk),
          "DUSK DRINK: once sunset is nearer than the walk to the water and back");
    check(g_dusk_hi >= (uint16_t)SIM_NEED_SATED, "dusk drink: and drank to sated");
    check(sim_pawn_need_act(&g_s, 0) == NEED_ACT_NONE,
          "dusk drink: the leader is the player's, and is not walked to water");

    /* UNDER SEEK TOO, the same. */
    t0 = dusk_drink(SIM_SUNSET_TICK - 300u, (uint16_t)(SIM_NEED_SEEK - 50u), seep, 290);
    check(t0 != 0u, "dusk drink: under SEEK as sunset nears, it drinks before dark too");

    /* OVER THE LINE IT WORKS ON, and is not let go there after dark. */
    t0 = dusk_drink(SIM_SUNSET_TICK - 300u, (uint16_t)(SIM_THIRST_DUSK + 30u), seep, 600);
    check(t0 == 0u, "DUSK DRINK: over the line as sunset nears, it works on");

    /* BY MIDDAY NOTHING CHANGES: under the line, not under CRIT, it works on. */
    t0 = dusk_drink(SIM_SUNSET_TICK - 3000u, (uint16_t)(SIM_NEED_SEEK - 50u), seep, 400);
    check(t0 == 0u, "dusk drink: at midday, under SEEK at work, it works on");

    /* NO WATER IT CAN REACH: it works on, as before. */
    t0 = dusk_drink(SIM_SUNSET_TICK - 300u, (uint16_t)(SIM_THIRST_DUSK - 50u), -1, 290);
    check((t0 == 0u) && (g_s.pawn[1].job >= 0), "dusk drink: with no water to walk to, it works on");
}

/* ---- 23. EVERY ISLAND THE GENERATOR OFFERS HAS WATER ---------
 *
 * The playability floor's water clause. A small sample by design: 30 islands,
 * not 3,000 -- the claim is the FLOOR, which fails loudly or not at all, and
 * the precipitation axis showing up in the count is the second reading. */
static void t_seeps(void)
{
    static overworld_t o;
    int k;
    int min_safe = 99;
    int dry_seeps = 0;
    int wet_seeps = 0;

    for (k = 0; k < 30; ++k) {
        uint32_t seed = (uint32_t)(k + 1) * 7919u;
        int      safe = 0;
        int      i;

        arena_reset();
        overworld_generate(&o, seed);
        check(world_init(&g_w, seed), "seeps: world allocates");
        g_w.over   = o;
        g_w.over.home = overworld_drop(&o, seed);
        g_w.site   = o.site[g_w.over.home];
        g_w.region = o.region[o.place[g_w.over.home].region];
        worldgen_build(&g_w);
        for (i = 0; i < (int)g_w.seep_n; ++i) {
            if (world_band(&g_w, (int)g_w.seep[i]) > (uint16_t)g_w.site.tide_bands) { safe++; }
        }
        if (safe < min_safe) { min_safe = safe; }
        if (g_w.site.precipitation < (uint16_t)(SITE_AXIS_MAX / 3)) {
            dry_seeps += (int)g_w.seep_n;
        } else if (g_w.site.precipitation > (uint16_t)((SITE_AXIS_MAX * 2) / 3)) {
            wet_seeps += (int)g_w.seep_n;
        }
    }
    (void)printf("    seeps: 30 islands, fewest safe %d; dry islands %d seeps, wet %d\n",
                 min_safe, dry_seeps, wet_seeps);
    check(min_safe >= 1,
          "FLOOR: every island the generator offers has fresh water above the "
          "spring high (small sample: 30)");
    check(wet_seeps > dry_seeps,
          "seeps: and a wet island has more of it than a dry one");
}

/* ---- 24. THE LEADER, LEFT ALONE, SEES TO HIMSELF. ---- */
static void t_leader_fends(void)
{
    int at[1];
    int k;
    int seep = world_idx(WORLD_W / 2, WORLD_H / 2);
    int act;

    at[0] = seep - 12;
    flat_world(at, 1);
    g_s.pawn[0].need[NEED_THIRST] = (uint16_t)(SIM_NEED_LOW + 60u);
    run(2);
    check(sim_leader_errand(&g_s, &g_w, &act) < 0, "fends: over the line he waits for the player");
    g_s.pawn[0].need[NEED_THIRST] = (uint16_t)(SIM_NEED_LOW - 1u);
    vis_clear(g_w.vis);
    check(sim_leader_errand(&g_s, &g_w, &act) < 0, "fends: no water the colony has not seen");
    run(1);   /* and he counts as one of the colony again */
    vis_learn(g_w.vis, seep, 0, TW_ROUTE_DIRECT);
    check((sim_leader_errand(&g_s, &g_w, &act) == (int32_t)seep) && (act == NEED_ACT_DRINK),
          "fends: else he knows where");
    /* Steered, he is the player's. */
    sim_leader_buttons(&g_s, (uint8_t)SIM_DIR_UP);
    for (k = 0; k < 30; ++k) { sim_leader_buttons(&g_s, (uint8_t)SIM_DIR_UP); run(1); }
    check((int)g_s.pawn[0].need_act == NEED_ACT_NONE, "fends: not while he is steered");
    sim_leader_buttons(&g_s, 0u);
    run((int)SIM_LEADER_FENDS / 2);
    check((int)g_s.pawn[0].need_act == NEED_ACT_NONE, "fends: nor the moment he is let go");
    for (k = 0; (k < (int)SIM_LEADER_FENDS) &&
                ((int)g_s.pawn[0].need_act == NEED_ACT_NONE); ++k) { run(1); }
    check((int)g_s.pawn[0].need_act == NEED_ACT_DRINK, "fends: then he sets out");
    sim_leader_buttons(&g_s, (uint8_t)SIM_DIR_LEFT);
    run(1);
    check((int)g_s.pawn[0].need_act == NEED_ACT_NONE, "fends: a push calls him back");
    sim_leader_buttons(&g_s, 0u);
    run(1500);
    check(g_s.pawn[0].need[NEED_THIRST] > (uint16_t)SIM_NEED_SEEK, "fends: and he drinks");
    check(g_s.pawn[0].alive == 1u, "fends: and lives");
}

int main(void)
{
    (void)printf("  test_needs (hunger, warmth, rest, the fire, the flats' food)\n");
    t_drain();
    t_leader_fends();
    t_slow();
    t_death();
    t_death_heard();
    t_eat_raw();
    t_eat_cooked();
    t_warm();
    t_sleep();
    t_hearth();
    t_order();
    t_crit();
    t_crit_haul();
    t_leader();
    t_rake();
    t_food_ceiling();
    t_save();
    t_v15();
    t_worldgen();
    t_drift();
    t_fire();
    t_gather();
    t_feed();
    t_fire_drowned();
    t_thirst();
    t_drink();
    t_drink_bed();
    t_drink_block_asleep();
    t_drink_night_reach();
    t_drink_night_ordinary();
    t_drink_dusk();
    t_night_haul();
    t_night_supply();
    t_cut_off_sleep();
    t_seeps();
    if (fails != 0) {
        (void)printf("  test_needs: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_needs: OK\n");
    return 0;
}
