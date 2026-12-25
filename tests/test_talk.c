/* TALK AT THE FIRE: what is said, by whom, and how often.
 *
 * Three people sit at a lit fire on a flat, dry world. The talk is driven by
 * calling `sim_talk_tick` at every tick of many nights with the clock set by
 * hand, so a case covers hundreds of evenings in a moment; one case runs the
 * real tick to show it is wired in. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "world.h"
#include "vis.h"
#include "worldgen.h"

#define CHRON "build/test_talk.chron"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

static world_t g_w;
static sim_t   g_s;

static int tile(int col, int row) { return world_idx(col, row); }

#define FIRE_AT tile(30, 30)
#define NIGHTS  400u
#define SEASONED 79   /* I KNOW THIS GROUND NOW. */
#define CAMP_LN  80   /* WE HAVE WHAT A CAMP NEEDS. */

static void top_up(void)
{
    int i;
    int k;

    for (i = 0; i < g_s.pawn_n; ++i) {
        for (k = 0; k < NEED_COUNT; ++k) { g_s.pawn[i].need[k] = (uint16_t)SIM_NEED_MAX; }
    }
}

/* The leader and two colonists beside a lit loose fire, all joined. */
static void fire_world(uint32_t seed)
{
    int at[3];
    int i;

    arena_reset();
    check(world_init(&g_w, seed), "world allocates");
    check(conn_init() && path_init() && chron_init(), "subsystems allocate");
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
        g_w.prop[i]     = (uint8_t)PROP_NONE;
        g_w.wet[i]      = 0u;
        world_set_band(&g_w, i, 10u);
    }
    g_w.spawn_n = 0u;
    /* One clear seep: a save with none regrows them, which moves the hash. */
    g_w.seep_n        = 1u;
    g_w.seep[0]       = (int32_t)tile(40, 40);
    g_w.seep_spoil[0] = 0u;
    vis_clear(g_w.vis);
    at[0] = tile(29, 30);
    at[1] = tile(31, 30);
    at[2] = tile(30, 31);
    for (i = 0; i < 3; ++i) { g_w.kind[at[i]] = (uint8_t)K_PAWN; }
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, CHRON), "sim_init");
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    top_up();
    g_w.wood[FIRE_AT] = (uint8_t)SIM_FIRE_LIGHT_WOOD;
    check(sim_light_fire(&g_s, &g_w, (int32_t)FIRE_AT), "the fire is lit");
    g_s.fire.fuel = 60000u;
}

typedef struct {
    int      remarks;
    int      replies;
    int      nights_heard;
    int      most_in_a_night;
    int      bad_register;    /* a line from the wrong register */
    int      bad_origin;      /* a line of an origin the speaker was not dealt */
    int      bad_reply;       /* answered by the speaker, or a line with no answer */
    int      repeated_stable; /* a stable line said twice */
    int      early;           /* a line said before the one it follows */
    int      held;            /* a line the sim cannot yet read was said */
    int      weather;         /* a wind or calm-sea line was said */
    int      said[SIM_TALK_LINES];
} tally_t;

/* The lines whose condition the sim cannot read yet (talk.c's TC_HELD). */
static int is_held(int line)
{
    static const int HELD[] = { 1, 3, 9, 10, 13, 14, 17, 19, 20, 21, 25,
                                30, 31, 35, 36, 47, 53, 60 };
    size_t i;

    for (i = 0; i < sizeof HELD / sizeof HELD[0]; ++i) {
        if (HELD[i] == line) { return 1; }
    }
    return 0;
}

static const int AFTER[][2] = { { 27, 26 }, { 33, 32 }, { 39, 38 }, { 44, 43 },
                                { 48, 45 }, { 56, 55 }, { 63, 62 } };

/* Every tick of `nights` evenings and early mornings, from day `from`. */
static void talk_nights(uint32_t from, uint32_t nights, int stable, tally_t *t)
{
    uint32_t d;

    (void)memset(t, 0, sizeof *t);
    for (d = from; d < from + nights; ++d) {
        uint32_t tt;
        int      tonight = 0;

        for (tt = SIM_SUNSET_TICK; tt < SIM_DAY_TICKS + SIM_SUNSET_TICK; ++tt) {
            sim_event_t e;
            int         last = -1;
            int         speaker = -1;

            g_s.tick = (d * SIM_DAY_TICKS) + tt;
            if (stable == 0) { g_s.stable_run = 0u; }
            sim_talk_tick(&g_s, &g_w);
            while (sim_events_pop(&g_s.bus, &e)) {
                int line = (int)e.other;

                if (e.kind == (uint8_t)SEV_FIRE_REMARK) {
                    size_t a;

                    t->remarks++;
                    tonight++;
                    last = line;
                    speaker = (int)e.pawn;
                    if (sim_talk_line_stable(line) != stable) { t->bad_register++; }
                    if ((sim_talk_line_origin(line) != 0) &&
                        (sim_talk_line_origin(line) != sim_pawn_origin(&g_w, speaker))) {
                        t->bad_origin++;
                    }
                    if ((stable != 0) && (t->said[line] != 0)) { t->repeated_stable++; }
                    if (is_held(line)) { t->held++; }
                    /* The wind lines only on a windy day, the calm sea's
                     * only on a calm one. */
                    if (((line == 11) || (line == 29)) &&
                        (sim_weather(&g_s, &g_w) != SITE_DAY_WINDY)) { t->held++; }
                    if ((line == 61) && (sim_weather(&g_s, &g_w) != SITE_DAY_CALM)) { t->held++; }
                    if ((line == 11) || (line == 29) || (line == 61)) { t->weather++; }
                    for (a = 0; a < sizeof AFTER / sizeof AFTER[0]; ++a) {
                        if ((AFTER[a][0] == line) && (t->said[AFTER[a][1]] == 0)) { t->early++; }
                    }
                    t->said[line]++;
                } else if (e.kind == (uint8_t)SEV_FIRE_REPLY) {
                    t->replies++;
                    if ((line != last) || ((int)e.pawn == speaker) ||
                        (sim_talk_line_replies(line) != 1)) {
                        t->bad_reply++;
                    }
                }
            }
        }
        if (tonight > 0) { t->nights_heard++; }
        if (tonight > t->most_in_a_night) { t->most_in_a_night = tonight; }
    }
}

static int chron_remarks(void)
{
    chron_cursor_t cur;
    chron_filter_t f;
    chron_event_t  ev;
    int            n = 0;

    (void)memset(&f, 0, sizeof f);
    f.type = (uint8_t)EV_FIRE_REMARK;
    (void)chron_flush(CHRON);
    if (!chron_cursor_open(&cur, CHRON, &f)) { return -1; }
    while (chron_cursor_next(&cur, &ev)) { n++; }
    chron_cursor_close(&cur);
    return n;
}

/* ---- 1. struggling: only the bare, practical lines --------------------- */

static void t_struggling(void)
{
    tally_t t;

    fire_world(4242u);
    /* No food in store, a fire that will not last the night, one of them
     * hungry: the practical lines have something to be about. */
    g_s.fire.fuel = 900u;
    g_s.pawn[2].need[NEED_HUNGER] = (uint16_t)(SIM_NEED_LOW - 10u);
    talk_nights(1u, NIGHTS, 0, &t);
    (void)printf("    struggling: %d remarks, %d answered, heard on %d of %u nights\n",
                 t.remarks, t.replies, t.nights_heard, NIGHTS);
    check(t.remarks > 0, "struggling: something is said");
    check(t.bad_register == 0, "STRUGGLING: NO PERSONAL LINE while the colony is not stable");
    check(t.bad_origin == 0, "struggling: nobody says another origin's line");
    check(t.held == 0, "struggling: no held line is said");
    check(t.replies == 0, "struggling: the practical lines are never answered");
    check(t.said[SEASONED] == 0, "struggling: the seasoned line is never drawn");
}

/* ---- 1a. the food lines read whole days of store ------------------------ */

#define SHORT_LN 6   /* WE EAT IN THE MORNING. (the leader's, food short) */
#define GONE_LN  2   /* THAT'S THE LAST OF IT. */

/* Who says what over the nights with `halves` half-days of food in store. */
static void food_nights(uint32_t halves, tally_t *t)
{
    uint32_t daily;

    fire_world(4242u);
    g_s.pawn[2].alive = 0u;   /* two mouths, so half days are whole items */
    daily = sim_colony_mouths(&g_s) * SIM_FOOD_PER_DAY;
    check(daily == (2u * SIM_FOOD_PER_DAY), "food: two living mouths eat");
    g_w.desig[tile(34, 34)]  = DESIG_STOCK;
    g_w.cockle[tile(34, 34)] = (uint8_t)((daily * halves) / 2u);
    talk_nights(1u, NIGHTS, 0, t);
}

static void t_food(void)
{
    tally_t t;

    food_nights(5u, &t);
    check(t.said[SHORT_LN] == 0, "FOOD SHORT: two and a half days is not short");
    check(t.said[GONE_LN] == 0, "food: two and a half days is not the last of it");
    food_nights(3u, &t);
    check(t.said[SHORT_LN] > 0, "FOOD SHORT: a day and a half is short");
    check(t.said[GONE_LN] == 0, "FOOD GONE: a day and a half is short, not the last of it");
    food_nights(1u, &t);
    check(t.said[GONE_LN] > 0, "FOOD GONE: half a day is the last of it");
}

/* ---- 1a'. a short spell's food line: certain once, then chance --------- */

static int food_said(const tally_t *t)
{
    return t->said[6] + t->said[7] + t->said[23] + t->said[24];
}

/* A look by day with `halves` half-days in store. */
static void day_look(uint32_t d, uint32_t halves)
{
    uint32_t daily = sim_colony_mouths(&g_s) * SIM_FOOD_PER_DAY;

    g_w.cockle[tile(34, 34)] = (uint8_t)((daily * halves) / 2u);
    g_s.tick = d * SIM_DAY_TICKS + (SIM_DAY_TICKS / 2u);
    g_s.tick -= g_s.tick % SIM_TALK_EVERY;
    sim_talk_tick(&g_s, &g_w);
}

static void t_short_spell(void)
{
    tally_t  t;
    uint32_t s;
    int      certain = 0;
    int      later = 0;
    int      later_nights = 0;

    food_nights(5u, &t);   /* two mouths, a stockpile, two and a half days */
    check(g_s.talk_short_told == 0u, "short spell: none while the store holds");
    for (s = 0u; s < 12u; ++s) {
        uint32_t d = 10u + (s * 8u);

        day_look(d, 5u);   /* recovered: the spell is over */
        check(g_s.talk_short_told == 0u, "SHORT SPELL: a recovery ends it");
        day_look(d, 3u);   /* and the store drops under two days again */
        talk_nights(d, 1u, 0, &t);
        if (food_said(&t) == 1) { certain++; }
        check(g_s.talk_short_told == 1u, "short spell: its line is marked said");
        talk_nights(d + 1u, 6u, 0, &t);
        later += food_said(&t);
        later_nights += 6;
    }
    (void)printf("    short spell: said on %d of 12 first evenings, %d times in %d later nights\n",
                 certain, later, later_nights);
    check(certain == 12, "SHORT SPELL: certain on the first evening of every spell");
    check(later < later_nights / 2, "SHORT SPELL: chance, not certain, later in the spell");
    talk_nights(200u, NIGHTS, 0, &t);
    check(food_said(&t) > 0, "short spell: still said by chance later on");
    check(food_said(&t) < (int)NIGHTS / 2, "SHORT SPELL: not every night of a long spell");
}

/* ---- 1b. the top step of practice, said once ------------------------------ */

static void t_seasoned(void)
{
    tally_t t;
    int     reg;

    for (reg = 0; reg < 2; ++reg) {
        fire_world(4242u);
        g_s.pawn[2].prac_told = (uint8_t)PRAC_TOLD_OWED;
        talk_nights(1u, 1u, reg, &t);
        check(t.said[SEASONED] == 1, "SEASONED: the first evening at the fire, it is said");
        check(t.remarks == 1, "seasoned: and it is the night's one remark");
        check(g_s.pawn[2].prac_told == (uint8_t)PRAC_TOLD_SAID, "seasoned: and it is said");
        talk_nights(2u, 40u, reg, &t);
        check(t.said[SEASONED] == 0, "SEASONED: said once, never again");
    }
}

/* ---- 1c. the camp's line: once the gate opens, before a camp, once ------- */

static void camp_ready(void)
{
    g_s.first_wood    = 1u;
    g_s.first_stone   = 1u;
    g_s.first_clay    = 1u;
    g_s.first_reed    = 1u;
    g_s.tides_watched = 1u;
}

static void t_camp_line(void)
{
    tally_t t;

    fire_world(4242u);
    check(!sim_camp_gate_open(&g_s), "GATE: shut before anything is gathered or watched");
    camp_ready();
    check(g_s.fire_ever == 1u, "gate: lighting the fire is remembered");
    check(sim_camp_gate_open(&g_s), "GATE: open with each kind, a fire, all rallied, a tide");
    g_s.first_reed = 0u;
    check(!sim_camp_gate_open(&g_s), "gate: shut without the first reed");
    g_s.first_reed = 1u;
    g_s.tides_watched = 0u;
    check(!sim_camp_gate_open(&g_s), "gate: shut until a high water is watched");
    g_s.tides_watched = 1u;
    g_s.fire_ever = 0u;
    check(!sim_camp_gate_open(&g_s), "gate: shut until a fire has been lit");
    g_s.fire_ever = 1u;
    g_s.pawn[2].joined = 0u;
    check(!sim_camp_gate_open(&g_s), "gate: shut while anyone is not rallied");
    /* Found, alive or dead: a body found counts. */
    g_s.pawn[2].alive = 0u;
    g_s.pawn[2].found = 1u;
    check(sim_camp_gate_open(&g_s), "GATE: a stranger found dead counts as found");
    g_s.pawn[2].found = 0u;
    check(!sim_camp_gate_open(&g_s), "gate: shut while a dead stranger lies unfound");
    g_s.pawn[2].alive  = 1u;
    g_s.pawn[2].joined = 1u;

    /* Certain: the first lit evening the gate is open, not a draw. */
    talk_nights(1u, 1u, 0, &t);
    check(t.said[CAMP_LN] == 1, "CAMP LINE: said on the first evening the gate is open");

    fire_world(4242u);
    camp_ready();
    talk_nights(1u, NIGHTS, 0, &t);
    check(t.said[CAMP_LN] == 1, "CAMP LINE: said once a run while the gate is open");
    check(t.bad_register == 0, "camp line: in the bare register");

    fire_world(4242u);
    camp_ready();
    g_s.stable_run = (uint8_t)SIM_TALK_LONG_HOLD;
    talk_nights(1u, NIGHTS, 1, &t);
    check(t.said[CAMP_LN] == 0, "camp line: not in the personal register");

    fire_world(4242u);
    talk_nights(1u, NIGHTS, 0, &t);
    check(t.said[CAMP_LN] == 0, "CAMP LINE: held while the gate is shut");

    fire_world(4242u);
    camp_ready();
    g_s.camp.state = (uint8_t)CAMP_BLUEPRINT;
    talk_nights(1u, NIGHTS, 0, &t);
    check(t.said[CAMP_LN] == 0, "CAMP LINE: held once a camp is begun");
}

/* ---- 2. stable: personal, own origin, once each, in order -------------- */

static void t_stable(void)
{
    tally_t  t;
    uint32_t seed;
    int      remarks = 0;
    int      replies = 0;
    int      weather = 0;
    int      seen[SIM_ORIGINS + 1];

    (void)memset(seen, 0, sizeof seen);
    /* Twelve islands, so most of the nine are dealt somewhere. */
    for (seed = 1u; seed <= 12u; ++seed) {
        int o[3];
        int i;

        fire_world(seed * 1013u);
        g_s.stable_run = (uint8_t)SIM_TALK_LONG_HOLD;
        for (i = 0; i < 3; ++i) { o[i] = sim_pawn_origin(&g_w, i); seen[o[i]] = 1; }
        check((o[0] != o[1]) && (o[1] != o[2]) && (o[0] != o[2]),
              "origins: three people, three origins");
        talk_nights(1u, 200u, 1, &t);
        remarks += t.remarks;
        replies += t.replies;
        weather += t.weather;
        check(t.remarks > 0, "stable: something is said");
        check(t.bad_register == 0, "stable: only the personal register");
        check(t.bad_origin == 0, "OWN ORIGIN: every line is the speaker's own origin's");
        check(t.repeated_stable == 0, "stable: a confidence is said once a run");
        check(t.early == 0, "stable: a line that follows another never comes first");
        check(t.held == 0, "stable: no held line is said");
        check(t.bad_reply == 0, "stable: a reply is somebody else's, to a line that has one");
        check(chron_remarks() == t.remarks, "CHRONICLE: every remark is in the record, once");
    }
    for (seed = 1u; seed <= SIM_ORIGINS; ++seed) {
        if (seen[seed] == 0) { (void)printf("    origin %u never dealt\n", (unsigned)seed); }
    }
    (void)printf("    stable: %d remarks, %d answered, %d of the wind or a calm sea, over"
                 " twelve colonies\n", remarks, replies, weather);
    check(weather > 0, "WEATHER: a wind or calm-sea line is said, on its own kind of day");
    check(replies > 0, "stable: an answer is sometimes given");
    check(replies * 2 < remarks, "stable: and usually not");
}

/* ---- 3. the rate: never more than one a night, and most nights none ---- */

static void t_rate(void)
{
    tally_t t;

    fire_world(99u);
    g_s.fire.fuel = 900u;   /* the leader always has a line (the fire is low) */
    talk_nights(1u, NIGHTS, 0, &t);
    (void)printf("    rate: heard on %d of %u nights, at most %d in one\n",
                 t.nights_heard, NIGHTS, t.most_in_a_night);
    check(t.most_in_a_night <= 1, "RATE: never more than one remark a night");
    check((uint32_t)t.nights_heard * 2u < NIGHTS, "RATE: most nights, nothing is said");
    check((uint32_t)t.nights_heard * 20u > NIGHTS, "rate: but the fire is not silent");

    /* Nobody else at the fire: a remark needs somebody to hear it. */
    fire_world(99u);
    g_s.fire.fuel = 900u;
    g_s.pawn[1].tile = (int32_t)tile(50, 50);
    g_s.pawn[2].tile = (int32_t)tile(52, 50);
    talk_nights(1u, 100u, 0, &t);
    check(t.remarks == 0, "rate: alone at the fire, nothing is said");

    /* No fire, no talk. */
    fire_world(99u);
    g_s.fire.fuel = 0u;
    g_s.fire.tile = -1;
    talk_nights(1u, 100u, 0, &t);
    check(t.remarks == 0, "rate: no fire, no talk");
}

/* ---- 4. by day, and asleep, nothing; wired into the real tick ---------- */

static void t_wired(void)
{
    sim_profile_t prof;
    sim_event_t   e;
    uint32_t      d;
    int           heard = 0;
    int           by_day = 0;

    fire_world(4242u);
    g_s.fire.fuel = 900u;
    (void)memset(&prof, 0, sizeof prof);
    for (d = 1u; d < 40u; ++d) {
        uint32_t tt;

        g_s.tick = (d * SIM_DAY_TICKS) + 1000u - 1u;
        for (tt = 0u; tt < 400u; ++tt) {
            sim_tick(&g_s, &g_w, &prof);
            while (sim_events_pop(&g_s.bus, &e)) {
                if (e.kind == (uint8_t)SEV_FIRE_REMARK) { by_day++; }
            }
        }
        g_s.tick = (d * SIM_DAY_TICKS) + SIM_SUNSET_TICK - 1u;
        for (tt = 0u; tt < (SIM_SLEEP_TICK - SIM_SUNSET_TICK); ++tt) {
            top_up();
            g_s.fire.fuel = 900u;
            sim_tick(&g_s, &g_w, &prof);
            while (sim_events_pop(&g_s.bus, &e)) {
                if (e.kind == (uint8_t)SEV_FIRE_REMARK) { heard++; }
            }
        }
    }
    (void)printf("    wired: %d remarks in 39 evenings of the real tick\n", heard);
    check(heard > 0, "wired: the real tick talks at the fire");
    check(by_day == 0, "wired: nothing is said by day");
}

/* ---- 5. it survives a save --------------------------------------------- */

static void t_save(void)
{
    uint32_t h0;

    fire_world(4242u);
    g_s.talk_said[0] = 0x05u;
    g_s.talk_said[4] = 0x20u;
    g_s.talk_night   = 17u;
    g_s.talk_last    = 27u;
    h0 = sim_hash(&g_s, &g_w);
    check(save_write(&g_w, &g_s, "build/test_talk.sav", 1u) == SAVE_OK, "save: written");
    (void)memset(g_s.talk_said, 0, sizeof g_s.talk_said);
    g_s.talk_night = 0u;
    g_s.talk_last  = 0u;
    check(save_read(&g_w, &g_s, "build/test_talk.sav", NULL) == SAVE_OK, "save: read");
    conn_rebuild(&g_w);
    check((g_s.talk_said[0] == 0x05u) && (g_s.talk_said[4] == 0x20u) &&
              (g_s.talk_night == 17u) && (g_s.talk_last == 27u),
          "save: what has been said, and when");
    check(sim_hash(&g_s, &g_w) == h0, "SAVE: the hash is restored");
    g_s.fire_ever = 0u;
    check(save_read(&g_w, &g_s, "build/test_talk.sav", NULL) == SAVE_OK, "save: read again");
    conn_rebuild(&g_w);
    check(g_s.fire_ever == 1u, "SAVE: that a fire was lit");
    g_s.talk_short_told = 1u;
    h0 = sim_hash(&g_s, &g_w);
    check(save_write(&g_w, &g_s, "build/test_talk.sav", 1u) == SAVE_OK, "save: written again");
    g_s.talk_short_told = 0u;
    check(sim_hash(&g_s, &g_w) != h0, "short spell: its flag is hashed");
    check(save_read(&g_w, &g_s, "build/test_talk.sav", NULL) == SAVE_OK, "save: read a third time");
    conn_rebuild(&g_w);
    check(g_s.talk_short_told == 1u, "SAVE: that the short spell's line was said");
    check(sim_hash(&g_s, &g_w) == h0, "save: the hash with it");
}

int main(void)
{
    (void)printf("  test_talk (talk at the fire)\n");
    t_struggling();
    t_food();
    t_short_spell();
    t_seasoned();
    t_camp_line();
    t_stable();
    t_rate();
    t_wired();
    t_save();
    if (fails != 0) {
        (void)printf("  test_talk: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_talk: OK\n");
    return 0;
}
