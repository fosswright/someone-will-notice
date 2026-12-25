/* WHO KNOWS WHAT, HOW IT SPREADS, HOW IT FADES, AND HOW IT GOES WRONG.
 *
 * All knowledge is per pawn and diffusible, the map is the union over LIVING
 * pawns, it spreads when they are together, and ground leaves the map when its
 * only witness dies unless it was recorded. What is drawn for remembered
 * ground is what was LAST SEEN and not what is there now.
 *
 * FIVE PROPERTIES, FIVE CASES, AND THE TWO MOST IMPORTANT ARE `t_fade`:
 * a tile known only to one colonist disappears when that colonist dies, and
 * does not disappear if it was recorded.
 *
 * MOST CASES RUN ON A FLAT WORLD -- generated, then levelled to one dry band
 * above the spring high and cleared -- so a case's geometry is the case's own
 * and not a seed's. Same fixture shape as `test_slice.c`. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "tide.h"
#include "vis.h"
#include "world.h"
#include "worldgen.h"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

static world_t g_w;
static sim_t   g_s;
static world_t g_w2;
static sim_t   g_s2;
static uint32_t g_named;   /* SEV_SHORE_NAMED seen, for t_world_known */

static void run(int ticks)
{
    sim_profile_t prof;
    sim_event_t   e;
    int           t;

    (void)memset(&prof, 0, sizeof prof);
    for (t = 0; t < ticks; ++t) {
        sim_tick(&g_s, &g_w, &prof);
        while (sim_events_pop(&g_s.bus, &e)) {
            if (e.kind == (uint8_t)SEV_SHORE_NAMED) { g_named++; }
        }
    }
}

#define FLAT_BAND 10u   /* above the site's spring high (8): never wet */

static int tile(int col, int row) { return world_idx(col, row); }

static int cheb(int a, int b)
{
    int dc = abs((a % WORLD_W) - (b % WORLD_W));
    int dr = abs((a / WORLD_W) - (b / WORLD_W));

    return (dc > dr) ? dc : dr;
}

/* A levelled world with pawns on `at`, and NOTHING known: `vis_clear` wipes
 * what `worldgen_build` produced, and `sim_init` then gives each colonist its
 * own view of where it woke. That second half is the opening view and every
 * case below starts from it. */
static void flat_world(const int *at, int n, const char *chron)
{
    int i;

    arena_reset();
    check(world_init(&g_w, 4242u), "flat: world allocates");
    check(conn_init() && path_init() && chron_init(), "flat: subsystems");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_w);
    for (i = 0; i < WORLD_CELLS; ++i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;
        int margin = (col < WORLD_MARGIN) || (row < WORLD_MARGIN) ||
                     (col >= WORLD_W - WORLD_MARGIN) || (row >= WORLD_H - WORLD_MARGIN);

        g_w.kind[i]  = (uint8_t)(margin ? K_SEA : K_FLOOR);
        g_w.desig[i] = DESIG_NONE;
        g_w.ore[i]   = 0u;
        g_w.wood[i]  = 0u;
        g_w.prop[i]  = (uint8_t)PROP_NONE;
        g_w.wet[i]   = 0u;
        g_w.chan[i]  = 0u;
        world_set_band(&g_w, i, FLAT_BAND);
    }
    g_w.spawn_n = 0u;
    vis_clear(g_w.vis);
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
    check(sim_init(&g_s, &g_w, chron), "flat: sim_init");
    sim_set_leader(&g_s, 0);
}

/* ---- 1. knowledge is per colonist --------------------------------------- */

/* THE UNION IS OVER LIVING JOINED COLONISTS, AND EACH ONE'S SHARE IS ITS OWN.
 *
 * THE STRANGER IS THE HALF THAT PROVES IT IS NOT STILL ONE BITMAP. Its ground
 * accumulates while it is a stranger and is NOT the colony's; the rally makes
 * it the colony's in one step, with no tick in between. A shared bitmap can
 * produce neither state. */
static void t_per_colonist(void)
{
    int at[3];
    int far_patch;
    int near_patch;

    /* IN INDEX ORDER, because `sim_init` takes `K_PAWN` tiles in index order
     * when there is no spawn list -- so `at[i]` is pawn `i`. `test_slice.c`
     * states the same rule at its own fixture. */
    at[0] = tile(20, 20);   /* the leader */
    at[1] = tile(80, 20);   /* a stranger, rallied at the end of this case */
    at[2] = tile(60, 60);   /* a colonist, joined below */
    flat_world(at, 3, NULL);
    g_s.pawn[2].joined = 1u;
    run(2);

    near_patch = at[0];
    far_patch  = at[2];
    check(vis_seen(g_w.vis, near_patch, TW_VIEWER_PAWN(0)),
          "per-colonist: the leader knows where he woke");
    check(!vis_seen(g_w.vis, far_patch, TW_VIEWER_PAWN(0)),
          "per-colonist: and does NOT know where somebody else woke");
    check(vis_seen(g_w.vis, far_patch, TW_VIEWER_PAWN(2)),
          "per-colonist: the other colonist knows his own ground");
    check(vis_seen(g_w.vis, near_patch, TW_VIEWER_COLONY) &&
              vis_seen(g_w.vis, far_patch, TW_VIEWER_COLONY),
          "per-colonist: the colony's map is the union of the two");

    check(vis_seen(g_w.vis, at[1], TW_VIEWER_PAWN(1)),
          "stranger: knows its own patch");
    check(!vis_seen(g_w.vis, at[1], TW_VIEWER_COLONY),
          "stranger: and the colony does not, until it joins");
    /* Rallied where it stands -- the reach check is `test_slice`'s business. */
    g_s.pawn[1].tile = g_s.pawn[0].tile + 1;
    check(sim_rally(&g_s, &g_w, 1), "stranger: rallied");
    check(vis_seen(g_w.vis, at[1], TW_VIEWER_COLONY),
          "stranger: brings the patch it has been living on with it");
}

/* ---- 2. it spreads ------------------------------------------------------- */

/* TOGETHER IS THE CONDITION, AND APART IS THE CONTROL.
 *
 * A test that only shows the together case passes on a broadcast. So the same
 * pair is measured at opposite ends of the map first: if anything crosses
 * then, the rule under test is not the rule that is running. */
static void t_spread(void)
{
    int at[2];
    int gained_apart = 0;
    int gained_near  = 0;
    int i;

    at[0] = tile(20, 20);
    at[1] = tile(80, 80);
    flat_world(at, 2, NULL);
    g_s.pawn[1].joined = 1u;
    run(4);
    /* Nail them down: the idle fold would otherwise walk them about and the
     * case would be measuring exploration instead of conversation. */
    for (i = 0; i < 400; ++i) {
        g_s.pawn[0].tile = (int32_t)at[0];
        g_s.pawn[1].tile = (int32_t)at[1];
        g_s.pawn[0].path.len = 0;
        g_s.pawn[1].path.len = 0;
        run(1);
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (vis_seen(g_w.vis, i, TW_VIEWER_PAWN(0)) &&
            vis_seen(g_w.vis, i, TW_VIEWER_PAWN(1))) {
            gained_apart++;
        }
    }
    check(gained_apart == 0,
          "spread: at opposite ends of the island they share nothing");

    /* Now stand them together. Nothing else changes.
     *
     * LONG ENOUGH FOR THE ROVING PASS TO GET ALL THE WAY ROUND. A conversation
     * examines SIM_TELL_SCAN tiles from the listener's cursor, so reaching a
     * patch on the far side of a 10,000-tile map takes WORLD_CELLS /
     * SIM_TELL_SCAN conversations at worst -- which IS the mechanism, and a
     * shorter run would be testing the window rather than the rule. */
    for (i = 0; i < 1600; ++i) {
        g_s.pawn[0].tile = (int32_t)at[0];
        g_s.pawn[1].tile = (int32_t)(at[0] + 1);
        g_s.pawn[0].path.len = 0;
        g_s.pawn[1].path.len = 0;
        run(1);
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (vis_seen(g_w.vis, i, TW_VIEWER_PAWN(1)) &&
            vis_told(g_w.vis, i, 1)) {
            gained_near++;
        }
    }
    {
        char buf[120];

        (void)snprintf(buf, sizeof buf,
                       "spread: standing together, %d tiles were told", gained_near);
        (void)printf("    %s\n", buf);
    }
    check(gained_near > 0,
          "spread: standing together, what one knows reaches the other");
    check(vis_seen(g_w.vis, at[1], TW_VIEWER_PAWN(0)),
          "spread: and the ground the other woke on is among it");
    check(vis_told(g_w.vis, at[1], 0),
          "spread: marked as HEARSAY -- he was never there");
    check(!vis_told(g_w.vis, at[0], 0),
          "spread: while the ground he stands on is his own, not hearsay");
}

/* RELEVANCE, NOT VOLUME. In the field the camp's surroundings go
 * first; plain ground far from anything waits for the fire.
 *
 * THE CAMP IS PLACED BY HAND rather than built, because what is under test is
 * the ORDER a conversation takes and not the camp economy. */
static void t_spread_relevance(void)
{
    int at[2];
    int camp_at = tile(70, 70);
    int i;
    int camp_known = 0;
    int plain_known = 0;

    at[0] = tile(20, 20);
    at[1] = tile(21, 20);
    flat_world(at, 2, NULL);
    g_s.pawn[1].joined = 1u;
    /* Colonist 0 is given two pieces of distant ground: the camp's
     * surroundings, and an equally distant patch of nothing. */
    g_s.camp.centre = (int32_t)camp_at;
    g_s.camp.state  = (uint8_t)CAMP_DONE;
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (cheb(i, camp_at) <= 4)          { vis_learn(g_w.vis, i, 0, TW_ROUTE_DIRECT); }
        if (cheb(i, tile(70, 20)) <= 4)     { vis_learn(g_w.vis, i, 0, TW_ROUTE_DIRECT); }
    }
    for (i = 0; i < 200; ++i) {
        g_s.pawn[0].tile = (int32_t)at[0];
        g_s.pawn[1].tile = (int32_t)at[1];
        g_s.pawn[0].path.len = 0;
        g_s.pawn[1].path.len = 0;
        run(1);
    }
    for (i = 0; i < WORLD_CELLS; ++i) {
        if (!vis_seen(g_w.vis, i, TW_VIEWER_PAWN(1))) { continue; }
        if (cheb(i, camp_at) <= 4)      { camp_known++; }
        if (cheb(i, tile(70, 20)) <= 4) { plain_known++; }
    }
    (void)printf("    relevance: of 81 camp tiles %d told, of 81 plain tiles %d\n",
                 camp_known, plain_known);
    check(camp_known > plain_known,
          "relevance: the ground around the camp is told first");
}

/* ---- 3. it fades -- and the record is the exception ---------------------- */

/* THE TWO THINGS THAT MATTER, SIDE BY SIDE ON ONE FIXTURE.
 *
 * ONE FIXTURE ON PURPOSE. Run as two, a difference in setup could account for
 * the difference in outcome; here the ONLY difference between the two tiles is
 * that one of them was written into the record. */
static void t_fade(void)
{
    int at[2];
    int secret;
    int recorded;

    at[0] = tile(20, 20);
    at[1] = tile(60, 60);
    flat_world(at, 2, NULL);
    g_s.pawn[1].joined = 1u;
    run(2);

    secret   = tile(80, 40);
    recorded = tile(84, 40);
    vis_learn(g_w.vis, secret, 1, TW_ROUTE_DIRECT);
    vis_learn(g_w.vis, recorded, 1, TW_ROUTE_DIRECT);
    vis_record(g_w.vis, recorded, 0);

    check(vis_seen(g_w.vis, secret, TW_VIEWER_COLONY),
          "fade: before the death the colony has both tiles");
    check(vis_seen(g_w.vis, recorded, TW_VIEWER_COLONY),
          "fade: including the recorded one");
    check(!vis_seen(g_w.vis, secret, TW_VIEWER_PAWN(0)),
          "fade: and only ONE person knows the first (the case's premise)");

    vis_forget_pawn(g_w.vis, 1);

    check(!vis_seen(g_w.vis, secret, TW_VIEWER_COLONY),
          "FADE: a tile known only to one colonist LEAVES THE MAP when that "
          "colonist dies");
    check(vis_seen(g_w.vis, recorded, TW_VIEWER_COLONY),
          "FADE: and does NOT leave it if it was RECORDED");
    check(vis_seen(g_w.vis, at[0], TW_VIEWER_COLONY),
          "fade: the survivor's own ground is untouched");

    /* NO UNRECOVERABLE STATE: walking it again brings it back. */
    g_s.pawn[0].tile = (int32_t)secret;
    g_s.pawn[0].path.len = 0;
    run(1);
    check(vis_seen(g_w.vis, secret, TW_VIEWER_COLONY),
          "fade: recoverable by walking it again -- the cost is time, not loss");
}

/* AND THROUGH A REAL DEATH, not through the primitive. `pawn_die` is the only
 * caller that matters and a test that never runs it would pass on a
 * `vis_forget_pawn` nobody had wired up. */
static void t_fade_on_death(void)
{
    int at[2];
    int secret;

    at[0] = tile(20, 20);
    at[1] = tile(60, 60);
    flat_world(at, 2, NULL);
    g_s.pawn[1].joined = 1u;
    run(2);
    secret = tile(80, 40);
    vis_learn(g_w.vis, secret, 1, TW_ROUTE_DIRECT);
    check(vis_seen(g_w.vis, secret, TW_VIEWER_COLONY), "death: known before");

    /* Drown him where he stands: the flats under him, and the sea over. */
    {
        int i;

        for (i = 0; i < WORLD_CELLS; ++i) {
            if (cheb(i, at[1]) <= 6) { world_set_band(&g_w, i, 0u); }
        }
        conn_rebuild(&g_w);
        /* And no fresh water anywhere, or he would walk off and find some. */
        g_w.seep_n = 0u;
        for (i = 0; (i < 40000) && (g_s.pawn[1].alive != 0u); ++i) {
            run(1);
        }
    }
    check(g_s.pawn[1].alive == 0u, "death: he died (the case's premise)");
    check(!vis_seen(g_w.vis, secret, TW_VIEWER_COLONY),
          "DEATH: the ground only he knew went with him");
}

/* ---- 4. the record ------------------------------------------------------- */

/* THE DISCOVERY EVENT EXISTS, IT CARRIES ITS ROUTE, AND IT MAKES GROUND
 * PERMANENT. There was no discovery event and the chronicle's vocabulary was
 * entirely work-done. */
static void t_record(void)
{
    int at[1];
    int bed;
    int i;
    int found = 0;
    int direct = 0;

    at[0] = tile(20, 20);
    flat_world(at, 1, "build/test_know.chron");
    bed = tile(22, 20);
    g_w.kind[bed] = (uint8_t)K_VEIN;
    conn_rebuild(&g_w);
    run(64);

    check(g_s.discoveries > 0u, "record: a find was written into the record");
    check(vis_recorded(g_w.vis, bed),
          "record: and the ground it stands on is permanent");
    check(chron_flush("build/test_know.chron"), "record: the chronicle flushes");
    {
        chron_event_t   ev;
        chron_cursor_t  cur;
        chron_filter_t  f;

        (void)memset(&f, 0, sizeof f);
        f.type = (uint8_t)EV_DISCOVERED;
        check(chron_cursor_open(&cur, "build/test_know.chron", &f),
              "record: the chronicle opens");
        while (chron_cursor_next(&cur, &ev)) {
            found++;
            if ((ev.flags & CHRON_F_TOLD) == 0u) { direct++; }
        }
        chron_cursor_close(&cur);
    }
    (void)printf("    record: %d DISCOVERED events, %d of them direct\n",
                 found, direct);
    check(found > 0, "record: EV_DISCOVERED reached the chronicle");
    check(direct > 0,
          "record: a find somebody stood in front of carries NO hearsay flag "
          "(presence and hearsay are distinguishable)");

    /* AND THE RECORD OUTLIVES EVERY WITNESS. */
    for (i = 0; i < SIM_MAX_PAWNS; ++i) { vis_forget_pawn(g_w.vis, i); }
    check(vis_seen(g_w.vis, bed, TW_VIEWER_COLONY),
          "record: with nobody left alive, the recorded ground is still "
          "the colony's -- knowledge and history are the same thing");
}

/* ---- 5. memory can be stale ---------------------------------------------- */

/* THREE EXAMPLES, TWO OF WHICH ARE TESTABLE WITHOUT A TIDE HERE: a
 * dug-out clay bed still reads as clay, and the water's edge stays where it
 * was last watched.
 *
 * THE CONTROL IS THE SAME TILE WATCHED. Without it this passes on a memory
 * that never updates at all, which is not stale memory -- it is a bug that
 * looks like it from one side. */
static void t_stale(void)
{
    int at[1];
    int bed;
    int watched;

    at[0] = tile(20, 20);
    flat_world(at, 1, NULL);
    bed     = tile(60, 60);
    watched = tile(21, 20);
    g_w.kind[bed] = (uint8_t)K_VEIN;
    g_w.kind[watched] = (uint8_t)K_VEIN;
    conn_rebuild(&g_w);
    /* Somebody saw the far bed once, and has gone. */
    vis_learn(g_w.vis, bed, 0, TW_ROUTE_DIRECT);
    vis_remember(g_w.vis, bed, world_cell_now(&g_w, bed));
    run(2);

    check(world_memory(&g_w, bed).kind == (uint8_t)K_VEIN,
          "stale: the far bed is remembered as clay");
    check(world_memory(&g_w, watched).kind == (uint8_t)K_VEIN,
          "stale: so is the one under his feet");

    /* The world changes underneath both. */
    g_w.kind[bed]      = (uint8_t)K_FLOOR;
    g_w.prop[bed]      = (uint8_t)PROP_PIT;
    g_w.kind[watched]  = (uint8_t)K_FLOOR;
    g_w.prop[watched]  = (uint8_t)PROP_PIT;
    run(2);

    check(world_memory(&g_w, bed).kind == (uint8_t)K_VEIN,
          "STALE: a dug-out clay bed nobody has seen since STILL READS AS CLAY");
    check(world_memory(&g_w, watched).kind == (uint8_t)K_FLOOR,
          "stale: and the one being watched is correct -- the memory does "
          "update, so the case above is staleness and not a dead array");
    check(world_memory(&g_w, watched).prop == (uint8_t)PROP_PIT,
          "stale: including what now stands on it");

    /* THE WATER'S EDGE. Flood the far ground with nobody near it. */
    g_w.wet[bed] = 1u;
    run(2);
    check(world_memory(&g_w, bed).water == (uint8_t)WATER_DRY,
          "STALE: the water's edge stays where it was last watched");
    /* And walking back there settles it. */
    g_s.pawn[0].tile = (int32_t)bed;
    g_s.pawn[0].path.len = 0;
    run(1);
    check(world_memory(&g_w, bed).kind == (uint8_t)K_FLOOR,
          "stale: looking again corrects the memory");
    check(world_memory(&g_w, bed).water != (uint8_t)WATER_DRY,
          "stale: and the water with it");
}

/* THE PILES ARE REMEMBERED. Food delivered to a stockpile
 * vanished from the picture when the player took one step away and came back
 * when they stepped toward it -- the piles were drawn only where somebody was
 * watching. The memory carries them now, stale like the rest of it. */
static void t_piles(void)
{
    int     at[1];
    int     pile;
    int     far;
    uint8_t food = (uint8_t)(1u << (unsigned)(ITEM_COCKLES - 1));
    uint8_t wood = (uint8_t)(1u << (unsigned)(ITEM_WOOD - 1));

    at[0] = tile(20, 20);
    flat_world(at, 1, NULL);
    pile = tile(21, 20);
    far  = tile(60, 60);
    g_w.desig[pile]  = (uint8_t)DESIG_STOCK;
    g_w.cockle[pile] = 3u;
    g_w.wood[pile]   = 2u;
    run(1);
    check(world_memory(&g_w, pile).piles == (uint8_t)(food | wood),
          "piles: the watched stockpile is remembered with its food and wood");

    /* He walks off; the stockpile is out of sight. */
    g_s.pawn[0].tile = (int32_t)far;
    g_s.pawn[0].path.len = 0;
    run(1);
    check(!vis_watched(g_w.vis, pile), "piles: nobody is watching it now");
    check(world_memory(&g_w, pile).piles == (uint8_t)(food | wood),
          "PILES: THE FOOD STAYS IN THE PICTURE WHEN HE STEPS AWAY");

    /* The water alone does not wipe them. */
    vis_remember_water(g_w.vis, pile, (uint8_t)WATER_STANDING);
    check(world_memory(&g_w, pile).water == (uint8_t)WATER_STANDING,
          "piles: the water byte still carries the water");
    check(world_memory(&g_w, pile).piles == (uint8_t)(food | wood),
          "piles: and the piles beside it");

    /* Taken while he was away: stale until he looks again. */
    g_w.cockle[pile] = 0u;
    run(1);
    check(world_memory(&g_w, pile).piles == (uint8_t)(food | wood),
          "piles: what was taken unseen still shows, like the dug clay bed");
    g_s.pawn[0].tile = (int32_t)at[0];
    g_s.pawn[0].path.len = 0;
    run(1);
    check(world_memory(&g_w, pile).piles == wood,
          "piles: looking again shows only the wood");
}

/* ---- determinism, the save, and what it costs ---------------------------- */

/* THE BLOCK ROUND-TRIPS, AND THE HASH COVERS IT.
 *
 * A ROUND TRIP ALONE WOULD NOT BE ENOUGH -- it passes on a writer and reader
 * that agree on the wrong bytes, or on a block that never left memory. So the
 * knowledge is CORRUPTED in the loading world before the read, and the
 * per-colonist shares are compared one at a time rather than through the
 * union, which a single `kept` fill would reproduce. */
static void t_save(void)
{
    int at[2];
    int i;
    int mismatched = 0;
    uint32_t gen = 5u;
    uint32_t h0;

    at[0] = tile(20, 20);
    at[1] = tile(60, 60);
    flat_world(at, 2, NULL);
    g_s.pawn[1].joined = 1u;
    run(60);
    vis_record(g_w.vis, tile(40, 40), 2);
    h0 = sim_hash(&g_s, &g_w);

    check(save_write(&g_w, &g_s, "build/test_know.sav", 5u) == SAVE_OK,
          "save: written");
    arena_reset();
    check(world_init(&g_w2, g_w.seed) != 0, "save: a second world");
    check(conn_init() && path_init(), "save: its subsystems");
    /* Corrupted between write and read, on both sides of the block. */
    vis_learn(g_w2.vis, tile(5, 5), 3, TW_ROUTE_TOLD);
    vis_record(g_w2.vis, tile(90, 90), 1);
    check(save_read(&g_w2, &g_s2, "build/test_know.sav", &gen) == SAVE_OK,
          "save: read back");

    for (i = 0; i < WORLD_CELLS; ++i) {
        int p;

        for (p = 0; p < 3; ++p) {
            if (vis_seen(g_w.vis, i, TW_VIEWER_PAWN(p)) !=
                vis_seen(g_w2.vis, i, TW_VIEWER_PAWN(p))) { mismatched++; }
            if (vis_told(g_w.vis, i, p) != vis_told(g_w2.vis, i, p)) { mismatched++; }
        }
        if (vis_recorded(g_w.vis, i) != vis_recorded(g_w2.vis, i)) { mismatched++; }
        if (world_memory(&g_w, i).kind != world_memory(&g_w2, i).kind) {
            mismatched++;
        }
    }
    check(mismatched == 0,
          "save: every colonist's own share, the hearsay bits, the record and "
          "the memory all round-trip");
    check(vis_seen(g_w2.vis, tile(40, 40), TW_VIEWER_COLONY),
          "save: the record came back");
    check(!vis_seen(g_w2.vis, tile(90, 90), TW_VIEWER_COLONY),
          "save: and the corruption did NOT survive the read");
    check(sim_hash(&g_s2, &g_w2) == h0,
          "save: the hash is restored -- knowledge is inside the determinism "
          "surface, because the idle fold reads it");
}

/* WHAT IT COSTS, AND THE ONE BOUND THAT MATTERS.
 *
 * THREE WORLDS, ALLOCATED RATHER THAN ARITHMETIC. `test_save.c` holds three at
 * once and `ARENA_BYTES` moved to 1 MiB for them; an inequality over
 * `arena_used()` would be a second calculation of the same thing and would
 * quietly stop meaning it the day another subsystem allocated. This asks the
 * allocator. */
static void t_cost(void)
{
    static world_t a;
    static world_t b;
    static world_t c;

    (void)printf("    cost: knowledge %lu B a world (%lu KiB); save block %lu B\n",
                 (unsigned long)(VIS_STORE_BYTES + TW_KNOW_BYTES),
                 (unsigned long)((VIS_STORE_BYTES + TW_KNOW_BYTES) / 1024u),
                 (unsigned long)SAVE_KNOW_BYTES);
    arena_reset();
    check(conn_init() && path_init() && chron_init(), "cost: subsystems");
    check(world_init(&a, 1u) && world_init(&b, 2u) && world_init(&c, 3u),
          "cost: the arena holds three worlds (test_save.c holds three)");
    (void)printf("    cost: arena %lu of %lu with three worlds and the "
                 "chronicle in it\n",
                 (unsigned long)arena_used(), (unsigned long)arena_capacity());
}

/* ---- 10. WHAT THE COLONY KNOWS OF ITS WORLD, AND THAT IT KEEPS
 * IT ---------------------------------------------------------------------
 *
 * The name and the neighbouring islands' quality used to be worked out by the
 * CHART, each time it was opened, off the fog as it stood. So a death that
 * shrank the map un-named the place, and nothing the colony learned about the
 * rest of the world was in the file. Both are raised by the SIM into
 * `overworld_t.know` now, and only ever raised. */
static void t_world_known(void)
{
    int at[2];
    int i;
    int named_at = -1;
    int far_i    = -1;
    uint8_t far_was;

    at[0] = tile(20, 20);
    at[1] = tile(60, 60);
    flat_world(at, 2, NULL);
    g_named = 0u;
    g_s.pawn[1].joined = 1u;
    run(2);
    check(g_w.over.know[g_w.over.home] == (uint8_t)OVERWORLD_GLIMPSED,
          "known: the first morning is a glimpse of where they stand");
    check(sim_home_known_pct(&g_w) < SIM_HOME_NAME_PCT,
          "known: and nothing like enough of the island to name it");

    /* A THIRD OF THE ISLAND, given to one person: enough to name it. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((i % 3) == 0) { vis_learn(g_w.vis, i, 1, TW_ROUTE_DIRECT); }
    }
    check(sim_home_known_pct(&g_w) >= SIM_HOME_NAME_PCT, "known: now they hold a third");
    /* AND IT STILL DOES NOT NAME ITSELF. Knowing the ground is not
     * the same act as naming the place: people in survival mode are not
     * interested in naming islands. The name waits for the colony's
     * assent, which is not built yet, so a colony that has walked
     * the whole island still calls it THIS SHORE. */
    for (i = 0; (i < (int)SIM_CHART_EVERY * 4) && (named_at < 0); ++i) {
        run(1);
        if (g_w.over.know[g_w.over.home] >= (uint8_t)OVERWORLD_SKETCHED) {
            named_at = (int)g_s.tick;
        }
    }
    check(named_at < 0, "NOT NAMED: knowing the ground does not name the place");
    check(g_named == 0u, "not named: and nothing is said about a name");

    /* BUT THE MACHINERY UNDER IT STILL HOLDS, which is what assent
     * will raise when it lands. Set the byte by hand, the way the leader's
     * proposal will, then take the ground back off the map: the fog contracts
     * and the name does not go with it. */
    g_w.over.know[g_w.over.home] = (uint8_t)OVERWORLD_SKETCHED;
    vis_forget_pawn(g_w.vis, 1);
    run((int)SIM_CHART_EVERY * 2);
    check(sim_home_known_pct(&g_w) < SIM_HOME_NAME_PCT,
          "named: the death takes the ground back off the map");
    check(g_w.over.know[g_w.over.home] == (uint8_t)OVERWORLD_SKETCHED,
          "NAMED: and a name once given stays -- naming is a thing the colony DID");
    check(g_named == 0u, "named: and the sim never announced one");

    /* ---- the rest of the world: raised by the eye, and kept ---- */
    overworld_generate(&g_w.over, 7u);
    g_w.over.home = overworld_drop(&g_w.over, 7u);
    for (i = 0; i < (int)g_w.over.site_n; ++i) { g_w.over.know[i] = (uint8_t)OVERWORLD_UNKNOWN; }
    vis_clear(g_w.vis);
    run(2);
    /* The colony holds only what its two people can see; give it the whole
     * island, which is the ridge as well as the beach. */
    for (i = 0; i < WORLD_CELLS; ++i) { vis_learn(g_w.vis, i, 0, TW_ROUTE_DIRECT); }
    run((int)SIM_CHART_EVERY * 2);
    for (i = 0; i < (int)g_w.over.site_n; ++i) {
        uint8_t want = (i == (int)g_w.over.home)
                           ? g_w.over.know[i]
                           : overworld_quality_from(&g_w.over, g_w.over.home,
                                                    (uint16_t)i,
                                                    sim_colony_eye_dm(&g_w));
        if (g_w.over.know[i] != want) {
            check(0, "known: every island is what the colony's eye makes of it");
            break;
        }
        if ((i != (int)g_w.over.home) && (want > (uint8_t)OVERWORLD_UNKNOWN)) { far_i = i; }
    }
    check(far_i >= 0, "known: and at least one neighbour is in sight (the premise)");
    if (far_i < 0) { return; }
    far_was = g_w.over.know[far_i];
    /* THE CLIMBER DIES: the map loses the ridge, the eye drops, and what the
     * colony has already made of that island does not un-make itself. */
    vis_clear(g_w.vis);
    run((int)SIM_CHART_EVERY * 2);
    check(g_w.over.know[far_i] == far_was,
          "KNOWN: a shape seen from the ridge stays seen once the ridge is lost");

    /* AND IT IS IN THE FILE, which is the half the chart engineer found
     * missing: what the colony had made of the other islands lived in the
     * screen, so a reload was a colony that had never climbed anything. */
    {
        uint32_t gen = 5u;
        uint8_t  home_was = g_w.over.know[g_w.over.home];

        check(save_write(&g_w, &g_s, "build/test_know_world.sav", 5u) == SAVE_OK,
              "known: saved");
        arena_reset();
        check(world_init(&g_w2, g_w.seed) != 0, "known: a second world");
        check(conn_init() && path_init(), "known: its subsystems");
        check(save_read(&g_w2, &g_s2, "build/test_know_world.sav", &gen) == SAVE_OK,
              "known: read back");
        check(g_w2.over.know[g_w2.over.home] == home_was,
              "KNOWN: the name comes back with the save");
        check(g_w2.over.know[far_i] == far_was,
              "KNOWN: and so does what they made of the island over the water");
    }
}

int main(void)
{
    (void)printf("  test_know (per-colonist knowledge)\n");
    t_per_colonist();
    t_spread();
    t_spread_relevance();
    t_fade();
    t_fade_on_death();
    t_record();
    t_stale();
    t_piles();
    t_save();
    t_cost();
    t_world_known();
    if (fails != 0) {
        (void)printf("  test_know: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_know: OK -- knowledge is per colonist, it spreads "
                 "where they meet, it fades with its last witness unless it "
                 "was recorded, and what is remembered can be wrong\n");
    return 0;
}
