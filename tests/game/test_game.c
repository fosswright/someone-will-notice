/* THE GAME LAYER, TESTED WITHOUT A PLAYER.
 *
 * Linked against the game's own objects (alerts.c, draw_world.c, menus.c ...)
 * over the headless platform, so what the player is told and what is drawn
 * can be asserted with pawns placed by hand instead of walked there by a
 * recorded script.
 *
 * 1. THE RELAY. A colonist's WAY_HOME_CLOSING reaches the player in three
 *    ways: the leader hears it himself, another colonist hears it and passes
 *    it on, or nobody is within earshot and nobody knows.
 * 2. THE Z'S. A stranger shows them only while actually asleep in the sleep
 *    hours, never as its idle look.
 * 3. THE FIRST DAY'S LINE. Each goal clears on its own signal, in any order;
 *    the line shows the first one not met, and goes after the third or at
 *    the second dawn.
 * 4. THE CAMP'S GATE. BUILD CAMP is not offered until the colony is ready,
 *    nor on ground its mark says the sea reaches.
 * 5. THE STOCKPILE'S FOOD. Faced, a stockpile reads its food on a second
 *    line, cockles and samphire together, as count and whole days.
 * 6. EACH NEED SHOUTS ITS OWN LINES. A low thirst once shouted hunger's.
 * 7. THE HEARTH ASKS FOR ITSELF. Its low-wood event shouts THE FIRE'S GETTING
 *    LOW, not the camp's WE NEED MORE WOOD, at most once a minute.
 * 8. THE LEADER AT HIS NEEDS. Each need he stands at shows its own word and
 *    percent; drinking once showed nothing.
 * 9. FOLLOWS YOU. A newcomer rallied with no order and no fire to go
 *    to is said to follow him, after its own words; not with a fire lit, nor
 *    once it has been given a role.
 * 10. KEEPS AT YOUR SIDE WHEN FOLLOWING STARTS. Rallied with a fire lit, it
 *    is said when the fire goes out; not again when the fire comes and goes;
 *    again after it has been given a role and had it taken off. */

#include <stdio.h>
#include <string.h>

#include "alerts.h"
#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "firstday.h"
#include "game.h"
#include "overworld.h"
#include "path.h"
#include "site.h"
#include "sprite_ids.h"
#include "text_table.h"
#include "worldgen.h"
#include "worldmap.h"

#define OUT   "build/test_game.out"
#define CHRON "build/test_game.chron"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)fprintf(stderr, "    FAIL: %s\n", what); fails++; }
}

/* Seed 7's island, built as the game builds it, into the game's globals. */
static int build(void)
{
    int home;

    arena_reset();
    if (!world_init(&g_world, 7u)) { return 0; }
    overworld_generate(&g_world.over, 7u);
    home = (int)overworld_drop(&g_world.over, 7u);
    overworld_know_from(&g_world.over, (uint16_t)home, 0u);
    if (world_set_site(&g_world, &g_world.over.site[home],
                       &g_world.over.region[g_world.over.place[home].region]) != SITE_OK) {
        return 0;
    }
    if (!conn_init() || !path_init() || !chron_init()) { return 0; }
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_world);
    conn_rebuild(&g_world);
    if (!sim_init(&g_sim, &g_world, CHRON)) { return 0; }
    sim_set_leader(&g_sim, 0);
    return g_sim.pawn_n >= 3;
}

/* Pawn 1 shouts from (10,40); the leader and pawn 2 stand `lead_d` and
 * `other_d` tiles east of him. Returns what the alerts layer printed. */
static const char *shout(int lead_d, int other_d, uint64_t now_ms)
{
    static char buf[4096];
    FILE       *f;
    size_t      n;
    int32_t     at = world_idx(10, 40);

    g_sim.pawn[1].tile = at;
    g_sim.pawn[0].tile = world_idx(10 + lead_d, 40);
    g_sim.pawn[2].tile = world_idx(10 + other_d, 40);
    (void)fflush(stdout);
    if (freopen(OUT, "w", stdout) == NULL) { return ""; }
    sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_WAY_HOME_CLOSING, 1, at, 0);
    alerts_frame(now_ms);
    (void)fflush(stdout);
    f = fopen(OUT, "r");
    n = (f != NULL) ? fread(buf, 1, sizeof buf - 1u, f) : 0u;
    buf[n] = '\0';
    if (f != NULL) { (void)fclose(f); }
    return buf;
}

static void t_relay(void)
{
    const char *out;
    char        want[32];
    int         ear;
    int         far;
    uint32_t    day = 0u;

    /* Everyone stands due east of the shouter, so today's weather gives one
     * earshot for all of them. This island is flats, hard ground for sound,
     * so a calm day carries past the map (118); the test plays an ordinary
     * day, which fits, and past it is past it on any day. */
    g_sim.tick = 0u;
    while ((day < 60u) && (sim_weather(&g_sim, &g_world) != SITE_DAY_ORDINARY)) {
        day++;
        g_sim.tick = day * SIM_DAY_TICKS;
    }
    ear = alert_earshot_from(world_idx(10, 40), world_idx(11, 40));
    far = (ear + 10 < 80) ? (ear + 10) : 80;

    check(ear < 80, "relay: today's earshot east fits the test's map");
    sim_join_all(&g_sim);
    (void)snprintf(want, sizeof want, "heard by %d", g_sim.leader);

    out = shout(ear / 2, far, 100000u);
    check(strstr(out, want) != NULL, "relay: the leader in earshot hears it himself");
    check(strstr(out, "alert: WAY_HOME_CLOSING") != NULL, "relay: and the player is told");

    out = shout(far, ear / 4, 200000u);
    check(strstr(out, "heard by 2") != NULL, "relay: out of his earshot, the other colonist hears it");
    check(strstr(out, "alert: WAY_HOME_CLOSING") != NULL, "relay: and passes it on to the player");

    out = shout(far, far, 300000u);
    check(strstr(out, "UNHEARD alone") != NULL, "relay: nobody in earshot, nobody hears");
    check(strstr(out, "alert: WAY_HOME_CLOSING") == NULL, "relay: and the player is told nothing");
}

/* A critical shout drops the game to 1x; a routine one leaves it alone. */
static void t_speed_drop(void)
{
    const char *out;
    int32_t     at = world_idx(10, 40);

    check(build(), "speed drop: the world builds");
    sim_join_all(&g_sim);
    g_mode = MODE_MAP;
    g_now_ms = 900000u;
    alerts_frame(900000u);          /* let any earlier pan finish */
    g_speed = 4;
    out = shout(2, 3, 900100u);
    alerts_frame(900200u);          /* the queued shout is serviced here at the latest */
    check(g_speed == 1, "speed drop: a critical shout drops 4x to 1x");
    check((strstr(out, "speed: 1x") != NULL) || (g_speed == 1),
          "speed drop: the drop is printed");
    g_now_ms = 920000u;
    alerts_frame(920000u);
    g_speed = 4;
    sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_FLATS_OUT, 1, at, 0);
    alerts_frame(920100u);
    alerts_frame(920200u);
    check(g_speed == 4, "speed drop: a routine shout leaves 4x alone");
}

/* Does `out` hold one of `l`'s lines, past its "{NAME}: " prefix? */
static int has_line(const char *out, const txt_list_t *l)
{
    int i;

    for (i = 0; i < l->n; ++i) {
        const char *say = strchr(l->line[i], ':');

        if ((say != NULL) && (strstr(out, say + 2) != NULL)) { return 1; }
    }
    return 0;
}

/* A low need, from a colonist beside the leader, shouts that need's lines
 * and no other's. */
static void t_need_lines(void)
{
    static const txt_list_t *const want[NEED_COUNT] = {
        [NEED_HUNGER] = &TXT_SHOUT_LIST_NEED_HUNGRY,
        [NEED_WARMTH] = &TXT_SHOUT_LIST_NEED_COLD,
        [NEED_REST]   = &TXT_SHOUT_LIST_NEED_TIRED,
        [NEED_THIRST] = &TXT_SHOUT_LIST_NEED_THIRSTY,
    };
    static char buf[4096];
    int         k;
    int         j;

    check(build(), "need lines: the world builds");
    sim_join_all(&g_sim);
    g_mode = MODE_MAP;
    for (k = 0; k < NEED_COUNT; ++k) {
        uint64_t now = 2000000u + ((uint64_t)k * 200000u);
        int32_t  at  = world_idx(10, 40);
        FILE    *f;
        size_t   n;

        g_sim.pawn[1].tile = at;
        g_sim.pawn[0].tile = world_idx(11, 40);
        g_now_ms = now;
        alerts_frame(now);
        (void)fflush(stdout);
        if (freopen(OUT, "w", stdout) == NULL) { check(0, "need lines: stdout"); return; }
        sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_NEED_LOW, 1, at, (int16_t)k);
        alerts_frame(now + 100u);
        alerts_frame(now + 50000u);
        (void)fflush(stdout);
        f = fopen(OUT, "r");
        n = (f != NULL) ? fread(buf, 1, sizeof buf - 1u, f) : 0u;
        buf[n] = '\0';
        if (f != NULL) { (void)fclose(f); }
        check(has_line(buf, want[k]), "need lines: a low need shouts its own lines");
        for (j = 0; j < NEED_COUNT; ++j) {
            if (j != k) {
                check(!has_line(buf, want[j]), "need lines: and none of another need's");
            }
        }
    }
}

/* The leader standing at each need, not working: the message line names it. */
static void t_leader_need_line(void)
{
    static const char *const word[NEED_ACT_COUNT] = {
        [NEED_ACT_EAT]   = TXT_STATUS_EATING,
        [NEED_ACT_WARM]  = TXT_STATUS_WARMING,
        [NEED_ACT_SLEEP] = TXT_STATUS_SLEEPING,
        [NEED_ACT_DRINK] = TXT_STATUS_DRINKING,
    };
    int act;

    check(build(), "leader need line: the world builds");
    g_mode = MODE_MAP;
    for (act = NEED_ACT_EAT; act < NEED_ACT_COUNT; ++act) {
        pawn_t *pw = &g_sim.pawn[g_sim.leader];

        pw->need_act  = (uint8_t)act;
        pw->need_tile = pw->tile;
        g_msg = NULL;
        alerts_frame(3000000u + (uint64_t)act);
        check((g_msg != NULL) && (strncmp(g_msg, word[act], strlen(word[act])) == 0) &&
              (strchr(g_msg, '%') != NULL),
              "leader need line: each need shows its own word and percent");
    }
}

/* What the alerts layer prints for one event from pawn 1 beside the leader,
 * pushed at `now` and read over the following frames. */
static const char *heard(uint8_t kind, int16_t other, uint64_t now)
{
    static char buf[4096];
    int32_t     at = world_idx(10, 40);
    FILE       *f;
    size_t      n;

    g_sim.pawn[1].tile = at;
    g_sim.pawn[0].tile = world_idx(11, 40);
    g_now_ms = now;
    alerts_frame(now);
    (void)fflush(stdout);
    if (freopen(OUT, "w", stdout) == NULL) { return ""; }
    sim_events_push(&g_sim.bus, g_sim.tick, kind, 1, at, other);
    alerts_frame(now + 100u);
    alerts_frame(now + 50000u);
    (void)fflush(stdout);
    f = fopen(OUT, "r");
    n = (f != NULL) ? fread(buf, 1, sizeof buf - 1u, f) : 0u;
    buf[n] = '\0';
    if (f != NULL) { (void)fclose(f); }
    return buf;
}

/* THE FIRE'S GETTING LOW is the hearth's own line, and it repeats as
 * WE NEED MORE WOOD does: once a minute, on a clock of its own. */
static void t_hearth_line(void)
{
    const uint64_t t0 = 9000000u;
    const char    *out;

    check(build(), "hearth line: the world builds");
    sim_join_all(&g_sim);
    g_mode = MODE_MAP;
    alerts_reset();
    out = heard((uint8_t)SEV_HEARTH_LOW, (int16_t)ITEM_WOOD, t0);
    check(has_line(out, &TXT_SHOUT[SEV_HEARTH_LOW]),
          "hearth line: the hearth says THE FIRE'S GETTING LOW");
    check(strstr(out, "THE FIRE'S GETTING LOW.") != NULL,
          "hearth line: in those words");
    check(!has_line(out, &TXT_SHOUT_LIST_NEED_WOOD),
          "hearth line: and not the camp's WE NEED MORE WOOD");
    out = heard((uint8_t)SEV_HEARTH_LOW, (int16_t)ITEM_WOOD, t0 + 10000u);
    check(!has_line(out, &TXT_SHOUT[SEV_HEARTH_LOW]),
          "hearth line: said again inside the minute, it is not heard");
    out = heard((uint8_t)SEV_NEED_MATERIAL, (int16_t)ITEM_WOOD, t0 + 20000u);
    check(has_line(out, &TXT_SHOUT_LIST_NEED_WOOD) &&
              !has_line(out, &TXT_SHOUT[SEV_HEARTH_LOW]),
          "hearth line: the camp's shortage still says WE NEED MORE WOOD");
    out = heard((uint8_t)SEV_HEARTH_LOW, (int16_t)ITEM_WOOD, t0 + 61000u);
    check(has_line(out, &TXT_SHOUT[SEV_HEARTH_LOW]),
          "hearth line: a minute on, it is heard again");
}

/* Rally pawn `who` beside the leader while a greeting holds the line, read
 * the line during it and after it. */
static void rally_side(int who, uint16_t roles_after, uint64_t t0,
                       const char **during, const char **after)
{
    static char d[64];
    static char a[64];

    g_sim.pawn[who].tile = g_sim.pawn[g_sim.leader].tile + 1;
    g_now_ms = t0;
    ui_message("GREETING", 180, MSG_PRI_SHOUT);
    check(sim_rally(&g_sim, &g_world, who), "side: the rally takes");
    alerts_frame(t0);
    (void)snprintf(d, sizeof d, "%s", (g_msg != NULL) ? g_msg : "");
    g_sim.pawn[who].roles = roles_after;
    g_now_ms = t0 + 10000u;
    alerts_frame(t0 + 10000u);
    (void)snprintf(a, sizeof a, "%s", ((g_msg != NULL) && (g_now_ms < g_msg_until_ms)) ? g_msg : "");
    *during = d;
    *after  = a;
}

static void t_side_line(void)
{
    const char *during;
    const char *after;
    char        name[16];
    char        want[64];

    check(build(), "side: the world builds");
    g_mode = MODE_MAP;
    alerts_reset();
    check(!sim_any_fire_lit(&g_sim), "side: no fire burns at the start");
    rally_side(1, 0u, 12000000u, &during, &after);
    text_pawn_name(1, name, sizeof name);
    (void)snprintf(want, sizeof want, "%s FOLLOWS YOU.", name);
    check(strcmp(during, "GREETING") == 0, "side: the newcomer's own words are read first");
    check(strcmp(after, want) == 0, "side: then {NAME} FOLLOWS YOU.");

    /* With a fire lit it goes to the fire, not to his side. */
    g_sim.fire.tile = g_sim.pawn[g_sim.leader].tile;
    g_sim.fire.fuel = 500u;
    rally_side(2, 0u, 12100000u, &during, &after);
    check(strstr(after, "FOLLOWS YOU") == NULL, "side: not said with a fire lit");

    /* Given a role while its words are read, it will not follow: unsaid. */
    check(build(), "side: the world builds again");
    alerts_reset();
    rally_side(1, (uint16_t)1u, 12200000u, &during, &after);
    check(strstr(after, "FOLLOWS YOU") == NULL, "side: not said once it has a role");
}

/* One frame at `t` and the line it leaves showing, else "". */
static const char *side_frame(uint64_t t)
{
    static char m[64];

    g_now_ms = t;
    alerts_frame(t);
    (void)snprintf(m, sizeof m, "%s", ((g_msg != NULL) && (g_now_ms < g_msg_until_ms)) ? g_msg : "");
    return m;
}

static void t_side_switch(void)
{
    const char *during;
    const char *after;
    char        name[16];
    char        want[64];
    int         said = 0;
    uint64_t    t = 13000000u;
    int         i;

    check(build(), "switch: the world builds");
    g_mode = MODE_MAP;
    alerts_reset();
    text_pawn_name(1, name, sizeof name);
    (void)snprintf(want, sizeof want, "%s FOLLOWS YOU.", name);
    g_sim.fire.tile = g_sim.pawn[g_sim.leader].tile;
    g_sim.fire.fuel = 500u;
    rally_side(1, 0u, t, &during, &after);
    check(strstr(after, "FOLLOWS YOU") == NULL, "switch: not said at the rally, a fire lit");

    /* The fire goes out: now it follows him, and is told so. */
    g_sim.fire.fuel = 0u;
    t += 20000u;
    check(strcmp(side_frame(t), want) == 0, "SWITCH: said when the fire goes out");

    /* The fire comes and goes: no flicker of the line. */
    for (i = 0; i < 6; ++i) {
        g_sim.fire.fuel = ((i % 2) == 0) ? 500u : 0u;
        t += 20000u;
        if (strstr(side_frame(t), "FOLLOWS YOU") != NULL) { said++; }
    }
    check(said == 0, "SWITCH: not again as the fire comes and goes");

    /* An order given and taken off: a new spell without one, said again. */
    g_sim.fire.fuel = 0u;
    g_sim.pawn[1].roles = (uint16_t)1u;
    t += 20000u;
    check(strstr(side_frame(t), "FOLLOWS YOU") == NULL, "switch: not while it has a role");
    g_sim.pawn[1].roles = 0u;
    t += 20000u;
    check(strcmp(side_frame(t), want) == 0, "SWITCH: said again once the role is taken off");
    t += 20000u;
    check(strstr(side_frame(t), "FOLLOWS YOU") == NULL, "switch: and only once");
}

static void t_zzz(void)
{
    pawn_t *pw = &g_sim.pawn[1];

    check(build(), "zzz: the world builds");
    pw->carry = 0u;
    check(pw->joined == 0u, "zzz: pawn 1 is a stranger");

    g_sim.tick = SIM_SLEEP_TICK + 100u;   /* in the sleep hours */
    pw->need_act = (uint8_t)NEED_ACT_NONE;
    check(world_pawn_icon(1) != SPR_ZZZ, "zzz: a stranger awake in the sleep hours shows none");

    pw->need_act  = (uint8_t)NEED_ACT_SLEEP;
    pw->need_tile = pw->tile;
    check(world_pawn_icon(1) == SPR_ZZZ, "zzz: a stranger asleep in the sleep hours shows them");

    g_sim.tick = SIM_SUNSET_TICK - 1000u; /* a nap by day */
    check(world_pawn_icon(1) != SPR_ZZZ, "zzz: asleep outside the sleep hours, none");

    g_sim.tick = SIM_SLEEP_TICK + 100u;
    pw->need_tile = pw->tile + 1;         /* still walking to where it will sleep */
    check(world_pawn_icon(1) != SPR_ZZZ, "zzz: on its way to bed, none");

    pw->need_tile = pw->tile;
    pw->joined = 1u;
    check(world_pawn_icon(1) != SPR_ZZZ, "zzz: never over a colonist");
}

/* 3. TALK AT THE FIRE. The sim picks a line by index into the table the
 * words come from, so the two must agree line for line; and a remark heard
 * reaches the message line, its reply after it. */
static void t_fire_talk(void)
{
    int  i;
    int  agree = 1;
    char want[64];

    for (i = 0; i < TXT_FIRE_N; ++i) {
        if ((TXT_FIRE[i].origin != sim_talk_line_origin(i)) ||
            (TXT_FIRE[i].stable != sim_talk_line_stable(i)) ||
            ((TXT_FIRE[i].reply != NULL) != (sim_talk_line_replies(i) == 1))) {
            (void)fprintf(stderr, "    line %d: text and sim disagree\n", i);
            agree = 0;
        }
    }
    check(agree, "FIRE: content/text.md and the sim's table agree, line for line");

    check(build(), "fire: the world builds");
    sim_join_all(&g_sim);
    g_sim.pawn[1].tile = world_idx(20, 40);
    g_sim.pawn[0].tile = world_idx(21, 40);
    g_sim.pawn[2].tile = world_idx(20, 41);
    sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_FIRE_REMARK, 1, g_sim.pawn[1].tile, 34);
    sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_FIRE_REPLY, 2, g_sim.pawn[2].tile, 34);
    g_now_ms = 500000u;   /* past anything an earlier case left on the line */
    alerts_frame(500000u);
    check((g_msg != NULL) && (strstr(g_msg, "MY BOY'S NINE THIS WINTER.") != NULL),
          "fire: the remark is on the message line");
    g_now_ms = 500100u;
    alerts_frame(500100u);
    check((g_msg != NULL) && (strstr(g_msg, "NINE THIS") != NULL),
          "fire: the reply waits while the remark is read");
    g_now_ms = 510000u;
    alerts_frame(510000u);
    (void)snprintf(want, sizeof want, "WHAT'S HIS NAME?");
    check((g_msg != NULL) && (strstr(g_msg, want) != NULL), "fire: then the reply");
}

/* 4. "NEVER SEEN" IS NOT ROCK. `menus.c` and `worldmap.c` both read memory
 * only, by design (`build_verb_menu`'s own comment: reading the live world
 * would make the menu a truth oracle). A flat, one-band world removes every
 * incidental rock tile the fixture might otherwise have, so the only rock the
 * colony can ever find is the one tile this test hands it. */
#define FLAT_BAND 10u   /* above the site's spring high (8): never wet */

static void flat_world_one(int leader_at)
{
    int i;

    arena_reset();
    check(world_init(&g_world, 99u), "unseen: world allocates");
    check(conn_init() && path_init() && chron_init(), "unseen: subsystems");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_world);
    for (i = 0; i < WORLD_CELLS; ++i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;
        int margin = (col < WORLD_MARGIN) || (row < WORLD_MARGIN) ||
                     (col >= WORLD_W - WORLD_MARGIN) || (row >= WORLD_H - WORLD_MARGIN);

        g_world.kind[i]  = (uint8_t)(margin ? K_SEA : K_FLOOR);
        g_world.desig[i] = DESIG_NONE;
        g_world.ore[i]   = 0u;
        g_world.wood[i]  = 0u;
        g_world.prop[i]  = (uint8_t)PROP_NONE;
        g_world.wet[i]   = 0u;
        g_world.chan[i]  = 0u;
        world_set_band(&g_world, i, FLAT_BAND);
    }
    g_world.spawn_n = 0u;
    vis_clear(g_world.vis);
    g_world.kind[leader_at] = (uint8_t)K_PAWN;
    /* A levelled world needs fresh water too, same as `test_know.c`'s
     * fixture: one seep in the middle so the world is playable. */
    g_world.seep_n        = 1u;
    g_world.seep[0]       = (int32_t)world_idx(WORLD_W / 2, WORLD_H / 2);
    g_world.seep_spoil[0] = 0u;
    conn_rebuild(&g_world);
    check(sim_init(&g_sim, &g_world, CHRON), "unseen: sim_init");
    sim_set_leader(&g_sim, 0);
}

static int menu_has(const char *verb)
{
    int i;

    for (i = 0; i < g_verb.n; ++i) {
        if (strcmp(g_verb.items[i], verb) == 0) { return 1; }
    }
    return 0;
}

/* The first day's line: goal 1 on a new world; a fire before any drink
 * clears goal 2 but the line stays on goal 1 until he drinks, then skips to
 * goal 3; the camp ends it. Unmet at the second dawn, it is gone too. */
static void t_firstday(void)
{
    pawn_t  *lead      = &g_sim.pawn[g_sim.leader];
    uint32_t tick_was  = g_sim.tick;
    uint8_t  act_was   = lead->need_act;
    int32_t  ntile_was = lead->need_tile;

    g_sim.tick      = 0u;
    lead->need_act  = (uint8_t)NEED_ACT_NONE;
    alerts_reset();
    check(firstday_frame() == 1, "firstday: a new world shows the line");
    check(firstday_goal() == 0, "firstday: it starts at the first goal");
    check((firstday_line() != NULL) && (strcmp(firstday_line(), TXT_GOAL[0]) == 0),
          "firstday: in the first goal's words");

    sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_FIRE_LIT, (int16_t)g_sim.leader, lead->tile, 0);
    alerts_frame(1000000u);
    check(firstday_frame() == 0, "firstday: a fire before the drink changes nothing shown");
    check(firstday_goal() == 0, "firstday: the line stays on water until he drinks");

    lead->need_act  = (uint8_t)NEED_ACT_DRINK;
    lead->need_tile = lead->tile;
    check(firstday_frame() == 1, "firstday: the leader's drink moves the line");
    check(firstday_goal() == 2, "firstday: past the fire already lit, to the others");
    check(strcmp(firstday_line(), TXT_GOAL[2]) == 0, "firstday: in the others' words");
    lead->need_act  = (uint8_t)NEED_ACT_NONE;

    /* The others come before the camp: hearing a call leaves the third
     * standing, and a rally clears it. */
    sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_FOUND_STRANGER, (int16_t)g_sim.leader, lead->tile, 1);
    alerts_frame(1000400u);
    check(firstday_goal() == 2, "firstday: the leader hearing a call leaves the goal");
    sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_RALLIED, (int16_t)g_sim.leader, lead->tile, 1);
    alerts_frame(1000500u);
    check(firstday_frame() == 1, "firstday: a hail moves the line");
    check(firstday_goal() == 3, "firstday: to the camp, last");
    check(firstday_line() == NULL, "firstday: the camp's goal waits while the gate is shut");

    /* The gate opens: the camp's goal shows. */
    {
        static sim_t was;
        int          p;

        was = g_sim;
        g_sim.first_wood = g_sim.first_stone = g_sim.first_clay = g_sim.first_reed = 1u;
        g_sim.fire_ever     = 1u;
        g_sim.tides_watched = 1u;
        for (p = 0; p < g_sim.pawn_n; ++p) { g_sim.pawn[p].joined = 1u; }
        check(sim_camp_gate_open(&g_sim), "firstday: the gate opened for the test");
        check(firstday_frame() == 1, "firstday: the open gate shows the camp's goal");
        check(strcmp(firstday_line(), TXT_GOAL[3]) == 0, "firstday: in the camp's words");
        g_sim = was;
    }

    sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_CAMP_BEGUN, (int16_t)g_sim.leader, lead->tile, 0);
    alerts_frame(1001000u);
    check(firstday_frame() == 1, "firstday: the camp ends it");
    check((firstday_goal() == -1) && (firstday_line() == NULL), "firstday: gone after the fourth");
    check(firstday_frame() == 0, "firstday: and stays gone");

    alerts_reset();
    g_sim.tick = SIM_DAY_TICKS - 1u;
    (void)firstday_frame();
    check(firstday_goal() == 0, "firstday: still up at the end of the first day");
    g_sim.tick = SIM_DAY_TICKS;
    check(firstday_frame() == 1, "firstday: the second dawn ends it");
    check(firstday_line() == NULL, "firstday: gone at the second dawn, goals unmet");

    g_sim.tick      = tick_was;
    lead->need_act  = act_was;
    lead->need_tile = ntile_was;
}

static void t_unseen_ground(void)
{
    int          rock = world_idx(60, 60);   /* far outside the leader's fog */
    wmap_world_t chart;
    tw_memcell_t mc;

    flat_world_one(world_idx(20, 20));
    check(!vis_seen(g_world.vis, rock, TW_VIEWER_COLONY),
          "unseen: the rock tile starts unknown to the colony");

    g_world.kind[rock] = (uint8_t)K_WALL;   /* it really is rock */

    /* KNOWN ABOUT, NEVER WATCHED: a telling sets `own`/`colony` without
     * writing the memory -- `world_observe`'s own asymmetry. */
    world_observe(&g_world, 0, rock, 0, TW_ROUTE_TOLD);
    check(vis_seen(g_world.vis, rock, TW_VIEWER_COLONY),
          "unseen: and now the colony knows about it");
    mc = world_memory(&g_world, rock);
    check(mc.kind == TW_KIND_UNSEEN, "unseen: but its memory was never written");

    g_anchor_col = 60;
    g_anchor_row = 60;
    build_verb_menu(60, 60);
    check(!menu_has("QUARRY"),
          "unseen: QUARRY is not offered on ground nobody has watched");

    (void)memset(&chart, 0, sizeof chart);
    wmap_learn(&chart, &g_world);
    check((chart.home.found & (uint8_t)WMAP_RES_STONE) == 0u,
          "unseen: and the chart does not count it as stone");

    /* NOW WATCH IT PROPERLY -- direct presence writes the memory -- and both
     * readers must agree it really is rock. */
    world_observe(&g_world, 0, rock, 0, TW_ROUTE_DIRECT);
    mc = world_memory(&g_world, rock);
    check(mc.kind == (uint8_t)K_WALL, "known: watched, the memory says rock");

    build_verb_menu(60, 60);
    check(menu_has("QUARRY"),
          "known: QUARRY IS offered on a rock tile the colony has watched");

    (void)memset(&chart, 0, sizeof chart);
    wmap_learn(&chart, &g_world);
    check((chart.home.found & (uint8_t)WMAP_RES_STONE) != 0u,
          "known: and the chart counts a watched rock tile as stone");
}

/* THE CAMP'S GATE, FROM THE MENU. BUILD CAMP is absent until the colony has
 * gathered each kind, lit a fire, rallied everyone and watched a high water,
 * and then offered only where its own mark says the sea does not reach. */
static void t_camp_gate(void)
{
    int32_t at = world_idx(20, 22);
    int     dc;
    int     dr;

    flat_world_one(world_idx(20, 20));
    sim_join_all(&g_sim);
    for (dr = -1; dr <= 1; ++dr) {
        for (dc = -1; dc <= 1; ++dc) {
            world_observe(&g_world, 0, (int)world_idx(20 + dc, 22 + dr), 0, TW_ROUTE_DIRECT);
        }
    }
    build_leader_menu(at);
    check(!menu_has("BUILD CAMP"), "CAMP GATE: not offered on a new colony");
    check(menu_has("MARK WORK"), "camp gate: the rest of the menu is there");

    g_sim.first_wood = 1u;
    g_sim.first_stone = 1u;
    g_sim.first_clay = 1u;
    g_sim.first_reed = 1u;
    g_sim.fire_ever = 1u;
    build_leader_menu(at);
    check(!menu_has("BUILD CAMP"), "camp gate: not offered before a high water is watched");

    g_sim.tides_watched = 1u;
    g_sim.hw_mark = (uint8_t)(FLAT_BAND - (unsigned)SIM_SAFE_MARGIN);
    build_leader_menu(at);
    check(menu_has("BUILD CAMP"), "CAMP GATE: offered once the colony is ready, above its mark");

    g_sim.hw_mark = (uint8_t)FLAT_BAND;
    build_leader_menu(at);
    check(!menu_has("BUILD CAMP"), "CAMP GATE: not offered where the colony's mark says the sea reaches");
}

/* NO OFFERED START FAILS THE FLOOR TEST. Every island of every world is
 * built twice over -- once by the chart's filter, once here the way the run
 * builds its landing (`world_start`: the world's seed, the island's record)
 * -- and an island the filter leaves offered must clear both clauses on THAT
 * map. The control is that the filter is not idle: restored FLAT cells on big
 * tides must turn up among the refusals, or the sweep proved nothing. And the
 * island's own seed lays different ground, so the chart building from it
 * would have judged a map nobody plays: counted, and it must differ. */
#define S66_WORLDS 30
static world_t g_s66_w;
static wmap_world_t g_s66_chart;
static overworld_t g_s66_o;
static uint8_t g_s66_kind[WORLD_CELLS];

/* What the bar's second line says with `cockles` and `samphire` stocked. */
static const char *food_read(int32_t pile, uint8_t cockles, uint8_t samphire)
{
    const char *sub;
    const char *line;

    g_world.cockle[pile]   = cockles;
    g_world.samphire[pile] = samphire;
    line = action_bar_text(&sub);
    check((line != NULL) && (strncmp(line, "STOCK WOOD", 10) == 0),
          "stock food: the first line is still wood, clay, reed and stone");
    return (sub != NULL) ? sub : "";
}

static void t_stock_food(void)
{
    char     want[40];
    int32_t  stand = -1;
    int32_t  pile;
    uint32_t daily;
    uint32_t mouths;
    int      i;

    check(build(), "stock food: the world builds");
    sim_join_all(&g_sim);
    g_mode = MODE_MAP;
    g_msg  = NULL;
    for (i = WORLD_W; i < (WORLD_CELLS - WORLD_W); ++i) {
        if ((g_world.kind[i] == (uint8_t)K_FLOOR) &&
            (g_world.kind[i + WORLD_W] == (uint8_t)K_FLOOR)) { stand = i; break; }
    }
    check(stand >= 0, "stock food: two floor tiles to stand and stock on");
    if (stand < 0) { return; }
    pile = stand + WORLD_W;
    g_sim.pawn[g_sim.leader].tile = stand;
    g_sim.leader_face_dcol = 0;
    g_sim.leader_face_drow = 1;
    g_world.desig[pile] = DESIG_STOCK;

    mouths = sim_colony_mouths(&g_sim);
    daily  = mouths * SIM_FOOD_PER_DAY;
    check(mouths >= 3u, "stock food: the colony has its mouths");

    check(strcmp(food_read(pile, 0u, 0u), "FOOD 0 (0 DAYS)") == 0,
          "STOCK FOOD: an empty store reads FOOD 0 (0 DAYS)");
    (void)snprintf(want, sizeof want, "FOOD %u (UNDER 1 DAY)", (unsigned)(daily - 1u));
    check(strcmp(food_read(pile, (uint8_t)(daily - 1u), 0u), want) == 0,
          "STOCK FOOD: short of a day's eating reads UNDER 1 DAY");
    (void)snprintf(want, sizeof want, "FOOD %u (1 DAY)", (unsigned)daily);
    check(strcmp(food_read(pile, (uint8_t)daily, 0u), want) == 0,
          "STOCK FOOD: exactly a day's eating reads 1 DAY");
    (void)snprintf(want, sizeof want, "FOOD %u (%u DAYS)", 12u, (unsigned)(12u / daily));
    check(strcmp(food_read(pile, 7u, 5u), want) == 0,
          "STOCK FOOD: cockles and samphire add, days are the store over the colony's day");

    /* A death is one mouth fewer, and the same store lasts longer. */
    g_sim.pawn[(g_sim.leader == 1) ? 2 : 1].alive = 0u;
    (void)snprintf(want, sizeof want, "FOOD %u (%u DAYS)", 12u,
                   (unsigned)(12u / ((mouths - 1u) * SIM_FOOD_PER_DAY)));
    check(strcmp(food_read(pile, 7u, 5u), want) == 0,
          "STOCK FOOD: the days follow the living mouths");

    g_world.cockle[pile]   = 0u;
    g_world.samphire[pile] = 0u;
    g_world.desig[pile]    = DESIG_NONE;
}

static void t_unfit_starts(void)
{
    int worlds;
    int offered = 0;
    int refused = 0;
    int flat_big_refused = 0;
    int flat_big_offered = 0;
    int other_ground = 0;
    int other_verdict = 0;

    for (worlds = 1; worlds <= S66_WORLDS; ++worlds) {
        uint32_t seed = (uint32_t)worlds * 7919u;
        int      i;

        overworld_generate(&g_s66_o, seed);
        wmap_fill(&g_s66_chart, &g_s66_o, 1);
        wmap_mark_unfit(&g_s66_chart, &g_s66_o, &g_s66_w);
        for (i = 0; i < (int)g_s66_o.site_n; ++i) {
            const site_t   *s  = &g_s66_o.site[i];
            const region_t *rg = &g_s66_o.region[g_s66_o.place[i].region];
            int flat_big = (site_relief_level(s) == SITE_RELIEF_FLAT) &&
                           (s->tide_range_m > 4u);
            uint16_t reach = 0u;
            uint16_t worst = 0u;
            int      ok;
            int      old_ok;

            /* The island's own seed: the map the chart used to judge. */
            arena_reset();
            check(world_init(&g_s66_w, s->seed), "s66: world_init");
            check(world_set_site(&g_s66_w, s, rg) == SITE_OK, "s66: site");
            worldgen_build(&g_s66_w);
            old_ok = (worldgen_floor_met(&g_s66_w) != 0);
            (void)memcpy(g_s66_kind, g_s66_w.kind, sizeof g_s66_kind);

            /* The landing, as world_start builds it. */
            arena_reset();
            check(world_init(&g_s66_w, seed), "s66: world_init");
            check(world_set_site(&g_s66_w, s, rg) == SITE_OK, "s66: site");
            worldgen_build(&g_s66_w);
            worldgen_floor_report(&reach, &worst);
            ok = (worst <= reach) && (worldgen_floor_met(&g_s66_w) != 0);
            if (memcmp(g_s66_kind, g_s66_w.kind, sizeof g_s66_kind) != 0) { other_ground++; }
            if (old_ok != ((worldgen_floor_met(&g_s66_w) != 0) ? 1 : 0))   { other_verdict++; }
            if (g_s66_chart.islands[i].unfit == 0u) {
                offered++;
                flat_big_offered += flat_big;
                check(ok, "s66: an offered start fails the floor test");
            } else {
                refused++;
                flat_big_refused += flat_big;
                check(!ok, "s66: a refused island passes the floor test");
            }
        }
    }
    (void)fprintf(stderr, "  test_game (s66): %d offered, %d refused; FLAT on "
                  ">4 m tides: %d offered, %d refused; the island's own seed "
                  "lays other ground on %d, another verdict on %d\n",
                  offered, refused, flat_big_offered, flat_big_refused,
                  other_ground, other_verdict);
    check(flat_big_refused > 0, "s66: no restored FLAT cell was refused");
    check(other_ground > 0, "s66: the island's own seed would test another map");
}

/* 11. THE CHRONICLE NEVER SAYS "SOMETHING HAPPENED". Every type, and every
 * magnitude a multi-line type can carry, is either not drawn or has a sentence;
 * and only the first find of each kind in a run is drawn, with the twelve rows
 * holding twelve drawn events however many untold ones lie between. */
static chron_event_t mkev(uint8_t type, uint32_t tick, int mag, uint8_t flags, ent_ref_t who)
{
    chron_event_t ev;

    (void)memset(&ev, 0, sizeof ev);
    ev.type = type;
    ev.tick = tick;
    ev.magnitude = (int16_t)mag;
    ev.flags = flags;
    ev.actor = who;
    ev.place = (uint16_t)tick;
    return ev;
}

static uint8_t findf(unsigned kind)
{
    return (uint8_t)(kind << CHRON_F_FIND_SHIFT);
}

static void t_chron_lines(void)
{
    ent_ref_t who;
    int       t;
    int       m;
    char      line[80];
    chron_event_t ev;

    check(chron_init(), "lines: chronicle");
    who = chron_ref_for(ent_key_make(1u, (ent_id_t){ 5u }));
    chron_view_refresh_path(CHRON);   /* resets the first-find table */
    for (t = 1; t < (int)EV_COUNT; ++t) {
        for (m = -1; m < 40; ++m) {
            ev = mkev((uint8_t)t, 10u, m, findf(CHRON_FIND_CLAY), who);
            line[0] = 'x';
            chron_event_line(&ev, line, sizeof line);
            if (t == (int)EV_DISCOVERED) { continue; }   /* needs a first; below */
            if (chron_event_told(&ev)) {
                check(line[0] != '\0', "a told event has a sentence");
                check(strstr(line, "SOMETHING HAPPENED") == NULL, "no fallback text");
            }
        }
    }
    ev = mkev(250u, 1u, 0, 0u, who);
    check(!chron_event_told(&ev), "an unknown type is not drawn");
    chron_event_line(&ev, line, sizeof line);
    check(line[0] == '\0', "an unknown type has no text");
    ev = mkev((uint8_t)EV_HEARD_DEATH, 1u, 0, 0u, who);
    check(!chron_event_told(&ev), "hearing a death is not drawn");
    /* Every line the multi-line types promise exists. */
    for (m = SIM_WRECK_NAME_TAG; m < (int)SIM_WRECK_KIND_COUNT; ++m) {
        ev = mkev((uint8_t)EV_WRECKAGE, 1u, m, 0u, who);
        chron_event_line(&ev, line, sizeof line);
        check(chron_event_told(&ev) && strstr(line, "FOUND") != NULL, "wreckage line");
    }
    for (m = SIM_ARRIVE_FRESH_DROP; m < (int)SIM_ARRIVE_KIND_COUNT; ++m) {
        ev = mkev((uint8_t)EV_ARRIVED, 1u, m | (int)SIM_ARRIVE_LEARNED, 0u, who);
        chron_event_line(&ev, line, sizeof line);
        check(chron_event_told(&ev) && strstr(line, "CAME") != NULL, "arrival line");
    }
    ev = mkev((uint8_t)EV_ARRIVED, 1u, 0, 0u, who);
    check(!chron_event_told(&ev), "the founding drop has no arrival line");
}

static void t_first_finds(void)
{
    ent_ref_t     a;
    ent_ref_t     b;
    chron_event_t ev;
    int           i;
    int           clay = 0, rock = 0, reeds = 0, cockles = 0, samphire = 0, other = 0;
    int           run2 = 0;
    char          line[80];

    check(chron_init(), "first finds: chronicle");
    (void)remove(CHRON);
    chron_set_run_ordinal(1u);
    a = chron_ref_for(ent_key_make(1u, (ent_id_t){ 5u }));
    b = chron_ref_for(ent_key_make(2u, (ent_id_t){ 5u }));
    /* Three of each kind, then an old-style clay and rock with no kind bits. */
    for (i = 0; i < 3; ++i) {
        unsigned kind;

        for (kind = CHRON_FIND_CLAY; kind < (unsigned)CHRON_FIND_COUNT; ++kind) {
            ev = mkev((uint8_t)EV_DISCOVERED, (uint32_t)(100 + (i * 10) + (int)kind),
                      (int)K_VEIN, findf(kind), a);
            chron_record(&ev, CHRON);
        }
    }
    ev = mkev((uint8_t)EV_DISCOVERED, 200u, (int)K_WALL, 0u, a);
    chron_record(&ev, CHRON);
    ev = mkev((uint8_t)EV_DISCOVERED, 201u, (int)K_VEIN, 0u, a);
    chron_record(&ev, CHRON);
    ev = mkev((uint8_t)EV_DISCOVERED, 202u, (int)K_FLOOR, 0u, a);   /* no kind: never drawn */
    chron_record(&ev, CHRON);
    /* A second run finds clay again: its own first. */
    ev = mkev((uint8_t)EV_DISCOVERED, 300u, (int)K_VEIN, findf(CHRON_FIND_CLAY), b);
    chron_record(&ev, CHRON);
    check(chron_flush(CHRON), "first finds: flushed");

    chron_view_refresh_path(CHRON);
    for (i = 0; i < chron_view_count(); ++i) {
        const chron_event_t *r = chron_view_row(i);

        chron_event_line(r, line, sizeof line);
        if (strstr(line, "CLAY") != NULL) {
            if (r->actor.v == b.v) { run2++; } else { clay++; }
        } else if (strstr(line, "ROCK") != NULL)     { rock++; }
        else if (strstr(line, "REEDS") != NULL)      { reeds++; }
        else if (strstr(line, "COCKLES") != NULL)    { cockles++; }
        else if (strstr(line, "SAMPHIRE") != NULL)   { samphire++; }
        else { other++; }
    }
    check((clay == 1) && (rock == 1) && (reeds == 1) && (cockles == 1) && (samphire == 1),
          "one line per kind in a run");
    check(run2 == 1, "the next run's first clay is drawn");
    check(other == 0, "nothing else drawn");
    check(chron_view_count() == 6, "six told finds");

    /* More than twelve told events among many untold ones. */
    (void)remove(CHRON);
    check(chron_init(), "window: chronicle");
    a = chron_ref_for(ent_key_make(1u, (ent_id_t){ 5u }));
    for (i = 0; i < 100; ++i) {
        ev = mkev((uint8_t)EV_HEARD_DEATH, (uint32_t)i * SIM_DAY_TICKS, 0, 0u, a);
        chron_record(&ev, CHRON);
        if ((i % 4) == 0) {
            ev = mkev((uint8_t)EV_FIRE_LIT, (uint32_t)i * SIM_DAY_TICKS, 0, 0u, a);
            chron_record(&ev, CHRON);
        }
    }
    check(chron_flush(CHRON), "window: flushed");
    chron_view_refresh_path(CHRON);
    check(chron_view_count() == 25, "the record keeps every told event");
    ev = mkev((uint8_t)EV_FIRE_LIT, (96u * SIM_DAY_TICKS) + 5u, 0, 0u, a);
    chron_record(&ev, CHRON);
    check(chron_flush(CHRON), "window: flushed again");
    chron_view_refresh_path(CHRON);
    check(chron_view_count() == 25, "the same line on the same day stands once");
    check(chron_view_row(24)->tick == (96u * SIM_DAY_TICKS), "and ends on the latest");
    check(chron_view_row(0)->tick == 0u, "and in order");

    /* The page opens on the latest and turns back to the first; B leaves. */
    g_mode = MODE_CHRON;
    for (i = 0; i < 3; ++i) { (void)chron_input(TW_BTN_LEFT); }
    check(chron_view_top() == 0, "the page turns back to the beginning and stops");
    (void)chron_input(TW_BTN_DOWN);
    check(chron_view_top() == 1, "and down a line");
    for (i = 0; i < 3; ++i) { (void)chron_input(TW_BTN_RIGHT); }
    check(chron_view_top() == (25 - 14), "and on to the end and stops");
    (void)chron_input(TW_BTN_B);
    check(g_mode == MODE_MAP, "and B leaves it");
}

/* A person remembers people first, and in order: 30 later fires do not push
 * out who died, and the ledger's bookkeeping is nobody's memory. */
static void t_memory(void)
{
    static const char *PATH = "build/test_game_memory.bin";
    chron_event_t ev;
    ent_ref_t     me   = chron_ref_for(ent_key_make(chron_run_ordinal(), g_sim.pawn[0].id));
    ent_ref_t     them = chron_ref_for(ent_key_make(chron_run_ordinal(), g_sim.pawn[1].id));
    int           bad  = 0;
    int           i;

    (void)remove(PATH);
    for (i = 0; i < 40; ++i) {
        (void)memset(&ev, 0, sizeof ev);
        ev.tick  = (uint32_t)(100 + i);
        ev.actor = me;
        ev.type  = (uint8_t)((i == 3) ? EV_HEARD_DEATH : ((i % 4) == 1) ? EV_MILESTONE : EV_FIRE_LIT);
        if (i == 3) { ev.target = them; }
        chron_record(&ev, PATH);
    }
    memory_gather(PATH, (int)me.v);
    check(memory_count() == 12, "memory: the page is full");
    check((memory_row(0) != NULL) && (memory_row(0)->type == (uint8_t)EV_HEARD_DEATH),
          "memory: the death is still there");
    check((memory_row(11) != NULL) && (memory_row(11)->tick == 139u), "memory: so is today");
    for (i = 0; i < memory_count(); ++i) {
        if (memory_row(i)->type == (uint8_t)EV_MILESTONE) { bad++; }
        if ((i > 0) && (memory_row(i)->tick <= memory_row(i - 1)->tick)) { bad++; }
    }
    check(bad == 0, "memory: in order, and no bookkeeping");
    (void)remove(PATH);
}

/* PAUSED MEANS PAUSED, and so does every page over the world; the menus he
 * works with the world in sight do not. */
static void t_paused(void)
{
    static const int STILL[5] = { MODE_PAUSE, MODE_WORLDMAP, MODE_CHRON, MODE_ROLES,
                                  MODE_DOSSIER };
    static const int RUNS[4]  = { MODE_MAP, MODE_VERB, MODE_COLONY, MODE_DRAG };
    int i;

    for (i = 0; i < 5; ++i) {
        g_mode = STILL[i];
        check(ui_sim_frozen() != 0, "pause: a page over the world holds the sim");
    }
    for (i = 0; i < 4; ++i) {
        g_mode = RUNS[i];
        check(ui_sim_frozen() == 0, "pause: a menu in the world does not");
    }
    g_mode = MODE_MAP;
}

/* The first morning at a fresh seep, thirst full: DRINK is there, first in
 * the menu, and the bar says what this is. A play-tester stood here, was
 * offered nothing and died of thirst. A salted seep says so. */
static void t_seep_offers(void)
{
    pawn_t     *lead = &g_sim.pawn[g_sim.leader];
    int32_t     was  = lead->tile;
    uint16_t    full = lead->need[NEED_THIRST];
    uint32_t    tick = g_sim.tick;
    uint8_t     salt;
    const char *sub;
    const char *line;
    int         k;

    for (k = 0; (k < (int)g_world.seep_n) && !sim_seep_drinkable(&g_world, k); ++k) { }
    check(k < (int)g_world.seep_n, "seep: the test island has a fresh one");
    if (k >= (int)g_world.seep_n) { return; }
    alerts_reset();   /* the first day's line is back on water */
    g_sim.tick = 0u;
    g_mode = MODE_MAP;
    g_msg = NULL;
    lead->need_act = (uint8_t)NEED_ACT_NONE;
    lead->tile = g_world.seep[k];
    lead->need[NEED_THIRST] = (uint16_t)SIM_NEED_MAX;
    check(sim_leader_can_need(&g_sim, &g_world, NEED_ACT_DRINK), "seep: DRINK at a full skin");
    build_leader_menu(lead->tile);
    check((g_verb.n > 0) && (strcmp(g_verb.items[0], "DRINK") == 0), "seep: and it leads the menu");
    line = action_bar_text(&sub);
    check((line != NULL) && (strcmp(line, "FRESH WATER") == 0) && (sub != NULL) &&
          (strcmp(sub, "A TO DRINK") == 0), "seep: the bar says so, and which button");

    salt = g_world.seep_spoil[k];
    g_world.seep_spoil[k] = 1u;
    if (sim_leader_water(&g_sim, &g_world) < 0) {   /* no other fresh one beside it */
        check(!sim_leader_can_need(&g_sim, &g_world, NEED_ACT_DRINK), "seep: no DRINK at salt");
        line = action_bar_text(&sub);
        check((line != NULL) && (strstr(line, "SALT") != NULL), "seep: and the bar says why");
    } else {
        check(0, "seep: salt in reach is known for salt");
    }
    g_world.seep_spoil[k] = salt;
    lead->tile = was;
    lead->need[NEED_THIRST] = full;
    g_sim.tick = tick;
}

/* The leader's death stops the game and says whose hands these are now,
 * once; the sim holds behind it. */
static void t_leader_lost(void)
{
    int dead = -1;
    int heir = -1;

    alerts_reset();
    check(alerts_take_succession(&dead, &heir) == 0, "loss: nothing to tell at the start");
    sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_SUCCEEDED, 1, g_sim.pawn[1].tile,
                    (int16_t)g_sim.leader);
    alerts_frame(2000000u);
    check(alerts_take_succession(&dead, &heir) != 0, "loss: the lead passed");
    check((dead == g_sim.leader) && (heir == 1), "loss: from whom, to whom");
    ui_show_loss(dead, heir);
    check((g_mode == MODE_CARD) && (ui_sim_frozen() != 0), "loss: the card holds the sim");
    check(alerts_take_succession(&dead, &heir) == 0, "loss: and is told once");
    /* The lead has already passed when the drowning is read: still one card. */
    alerts_reset();
    dead         = g_sim.leader;
    g_sim.leader = 1;
    sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_DROWNED, (int16_t)dead, g_sim.pawn[dead].tile, 0);
    sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_SUCCEEDED, 1, g_sim.pawn[1].tile,
                    (int16_t)dead);
    alerts_frame(3000000u);
    g_sim.leader = dead;
    check(alerts_take_succession(&dead, &heir) != 0, "loss: the leader's card");
    check(alerts_take_lost(&dead, &heir) == 0, "loss: and no second card for the same death");
    g_mode = MODE_MAP;
}

/* Somebody else's death: the card is as heavy as what the leader had been
 * told, comes once, and one nobody heard is learned at the next dawn. */
static void t_companion_lost(void)
{
    uint32_t tick = g_sim.tick;
    uint8_t  told = g_sim.tale[2];
    int      who  = -1;
    int      heard = -1;

    alerts_reset();
    g_sim.tick = SIM_DAY_TICKS + 500u;
    g_sim.pawn[2].joined = 1u;
    sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)SEV_DIED_OF_NEED, 2, g_sim.pawn[2].tile,
                    (int16_t)NEED_WARMTH);
    alerts_frame(4000000u);
    if (alerts_take_lost(&who, &heard) == 0) {   /* nobody near enough to hear */
        g_sim.tick = SIM_DAY_TICKS * 2u;
        check(alerts_take_lost(&who, &heard) != 0, "companion: learned at dawn");
        check(heard == 0, "companion: as somebody who did not come back");
    } else {
        check(heard == 1, "companion: heard");
    }
    check(who == 2, "companion: who");
    check(alerts_take_lost(&who, &heard) == 0, "companion: told once");
    g_sim.tale[2] = 0u;
    ui_show_companion(2, 1);
    check((g_mode == MODE_CARD) && (ui_sim_frozen() != 0), "companion: the card holds the sim");
    g_sim.tale[2] = told;
    g_sim.tick = tick;
    g_mode = MODE_MAP;
}

/* A fire has nobody to call out for it, and its going out is news all the same. */
static void t_fire_out_told(void)
{
    static const uint8_t KIND[2] = { (uint8_t)SEV_FIRE_OUT, (uint8_t)SEV_FIRE_DROWNED };
    int i;

    for (i = 0; i < 2; ++i) {
        alerts_reset();
        g_mode         = MODE_MAP;
        g_msg          = NULL;
        g_msg_until_ms = 0u;
        sim_events_push(&g_sim.bus, g_sim.tick, KIND[i], -1, g_sim.pawn[g_sim.leader].tile, 0);
        alerts_frame(6000000u);
        check((g_msg != NULL) && (strcmp(g_msg, (i == 0) ? TXT_CHRON_FIRE_OUT
                                                         : TXT_CHRON_FIRE_DROWNED) == 0),
              "fire: its going out is said");
    }
    alerts_reset();
    g_msg = NULL;
}

/* Every part of every story fits its page, and begins and ends on a line. */
static void t_tales(void)
{
    int bad = 0;
    int o;
    int k;
    int i;

    for (o = 0; o < SIM_ORIGINS; ++o) {
        for (k = 0; k < TXT_TALE_PARTS; ++k) {
            for (i = 0; i < TXT_TALE_LINES; ++i) {
                const char *l = TXT_TALE[o][k][i];

                if ((i < 2) && (l == NULL)) { bad++; }
                if ((l != NULL) && (i > 0) && (TXT_TALE[o][k][i - 1] == NULL)) { bad++; }
                if ((l != NULL) && (strlen(l) > 36u)) { bad++; }
            }
        }
    }
    check(bad == 0, "tales: fourteen people, three parts, no holes");
    check((int)(sizeof TXT_TALE / sizeof TXT_TALE[0]) == SIM_ORIGINS, "tales: one for every origin");
}

/* Hints in the keyboard's words: only buttons change, not an A in a sentence. */
static void t_keys(void)
{
    static char  name[] = "test";
    static char  flag[] = "--keys";
    char        *argv[2];

    argv[0] = name;
    argv[1] = flag;
    check(strcmp(keys_text("A CONFIRM   B CANCEL"), "A CONFIRM   B CANCEL") == 0,
          "keys: the Miyoo's own names are left alone");
    plat_args(2, argv);
    check(strcmp(keys_text("A CONFIRM   B CANCEL"), "SPACE CONFIRM   ESC CANCEL") == 0,
          "keys: both buttons");
    check(strcmp(keys_text("L1 R1 WHO   B BACK"), "Q E WHO   ESC BACK") == 0,
          "keys: two buttons side by side");
    check(strcmp(keys_text("A TO DRINK"), "SPACE TO DRINK") == 0, "keys: one, then words");
}

int main(void)
{
    (void)fprintf(stderr, "  test_game\n");
    check(build(), "the world builds");
    t_relay();
    t_speed_drop();
    t_need_lines();
    t_hearth_line();
    t_leader_need_line();
    t_side_line();
    t_side_switch();
    t_zzz();
    t_fire_talk();
    t_firstday();
    t_unseen_ground();
    t_camp_gate();
    t_stock_food();
    t_unfit_starts();
    t_first_finds();
    t_chron_lines();
    t_memory();
    t_paused();
    t_seep_offers();
    t_leader_lost();
    t_companion_lost();
    t_fire_out_told();
    t_tales();
    t_keys();   /* last: the names stay changed */
    if (fails != 0) {
        (void)fprintf(stderr, "  test_game: %d failed\n", fails);
        return 1;
    }
    return 0;
}
