/* Someone Will Notice -- the frame loop, the seed, and the command line.
 *
 * Usage:  notice [--seed N]         play; without --seed the seed comes
 *                                       from the clock at the first press
 *         notice --smoke            exit 0 without touching any device
 *         notice --simhash [TICKS]  determinism report, as tools/simhash
 *         notice --chart-check [N]  the chart draws the generated world and
 *                                       not a world of its own, over N worlds
 *         notice --audiotest        play every sound
 *         notice ... --inject F:KIND:PAWN   push a sim event (alerts.h)
 *         notice ... --mixcheck     headless: run the mixer without a sink
 *         notice ... --dev-where    print the island around the leader at
 *                                       start (for authoring playtest scripts)
 *         notice ... --dev-fullmap  print the whole island as worldgen
 *                                       made it, once, at start
 *         notice ... --events       print every sim event as it is drained
 *                                       (tools/autoplay.py plays off this)
 *         notice ... --debug-map [START|KNOWN]  open the chart (the overworld
 *                                       map) over the run's own world, for
 *                                       screenshots; KNOWN reveals all of it
 *         notice ... --dev-uncapped no first-day speed cap (replays, shots)
 *         notice ... --dev-reveal   the colony knows the whole island
 *                                       from the start (headless art shots)
 *         notice ... --dev-look C,R pin the camera on tile (C, R) instead
 *                                       of the leader (headless art shots)
 *         notice ... --dev-drown T  let the sea take the colonist whose
 *                                       death would cost the colony's map the
 *                                       most, at the first high water after
 *                                       tick T (see `dev_drown_step`)
 *         notice ... --dev-hud      draw the staff, the dial and all four
 *                                       needs from made-up readings (art only)
 *         notice ... --dev-wreck T  at tick T lay one piece of each kind
 *                                       of wreckage on the strandline near the
 *                                       leader (headless art shots)
 *         notice --bench [N]        time N full redraws at each zoom
 *
 * Backends take their own options (plat_headless.c: --script, --shot-at ...;
 * plat_sdl.c: --scale). */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "alerts.h"
#include "arena.h"
#include "audiotest.h"
#include "chron.h"
#include "conn.h"
#include "deed.h"
#include "firstday.h"
#include "font.h"
#include "game.h"
#include "names.h"
#include "overworld.h"
#include "path.h"
#include "save.h"
#include "scenario.h"
#include "text_table.h"
#include "tide.h"
#include "tiles.h"
#include "worldgen.h"
#include "worldmap.h"
#include "art.h"

typedef struct {
    uint32_t last_us;
    uint32_t min_us;
    uint32_t max_us;
    uint64_t sum_us;
    long     n;
} work_t;

#define TICK_SLACK_US 1000u   /* frame-clock jitter below this is not carried */

static int g_dev_where;   /* --dev-where: also print where everyone is at exit */
static int g_dev_near;    /* --dev-near: start at the near zoom, for looking at art */
static void dev_where_end(void);
static void dev_drinks(void);
static void dev_gate(void);
static int  has_flag(int argc, char **argv, const char *flag);
static int  bench(int argc, char **argv);
static int  dump_deeds(void);

/* The leader's step log, for the device's launch.log: each step's cost in
 * ticks and the water depth it began on. */
static int32_t  g_step_tile = -1;
static uint32_t g_step_tick;
static uint8_t  g_step_depth;
static uint8_t  g_step_alive;
/* Who the trace is following. The lead passes on the tick a leader dies
 *, so his death has to be read off the pawn he was, not off
 * `leader`, or a succession drowning never says so. */
static int      g_step_pawn = -1;

/* EVERY COLONIST'S DEATH, not only the leader's: a follower drowning beside
 * him dies on his tick, after the lead has passed to it, so the
 * leader trace never names it. Where and of what, for the playtests. */
static uint8_t g_colonist_alive[SIM_MAX_PAWNS];

static void colonist_deaths(void)
{
    static const char *const CAUSE[NEED_COUNT] = { "HUNGER", "COLD", "EXHAUSTION",
                                                   "THIRST" };
    int p;

    for (p = 0; (p < g_sim.pawn_n) && (p < SIM_MAX_PAWNS); ++p) {
        const pawn_t *pw   = &g_sim.pawn[p];
        uint8_t       live = ((pw->joined != 0u) && (pw->alive != 0u)) ? 1u : 0u;

        if ((g_colonist_alive[p] != 0u) && (pw->alive == 0u)) {
            int need = sim_pawn_death_need(&g_sim, p);

            if ((need >= 0) && (need < NEED_COUNT)) {
                (void)printf("colonist: pawn %d DIED OF %s at %d,%d tick %u\n", p,
                             CAUSE[need], (int)pw->tile % WORLD_W,
                             (int)pw->tile / WORLD_W, (unsigned)g_sim.tick);
            } else {
                (void)printf("colonist: pawn %d DROWNED at %d,%d tick %u\n", p,
                             (int)pw->tile % WORLD_W, (int)pw->tile / WORLD_W,
                             (unsigned)g_sim.tick);
            }
        }
        g_colonist_alive[p] = live;
    }
}

static void leader_cadence(void)
{
    const pawn_t *p;
    int32_t       now_tile;

    if (g_sim.leader < 0) { g_step_tile = -1; return; }
    if ((g_step_tile >= 0) && (g_step_pawn >= 0) && (g_step_pawn < g_sim.pawn_n) &&
        (g_step_alive != 0u) && (g_sim.pawn[g_step_pawn].alive == 0u)) {
        static const char *const CAUSE[NEED_COUNT] = { "HUNGER", "COLD", "EXHAUSTION",
                                                       "THIRST" };
        int need = sim_pawn_death_need(&g_sim, g_step_pawn);

        if ((need >= 0) && (need < NEED_COUNT)) {
            (void)printf("leader: DIED OF %s at tick %u\n", CAUSE[need], (unsigned)g_sim.tick);
        } else {
            (void)printf("leader: DROWNED at tick %u\n", (unsigned)g_sim.tick);
        }
        g_step_alive = 0u;
    }
    /* A new leader starts a new trace: his first step is not the dead
     * man's tile to his. */
    if (g_step_pawn != g_sim.leader) { g_step_tile = -1; }
    p = &g_sim.pawn[g_sim.leader];
    now_tile = p->tile;
    if (g_step_tile < 0) {
        g_step_pawn  = g_sim.leader;
        g_step_tile  = now_tile;
        g_step_tick  = g_sim.tick;
        g_step_depth = world_water_depth(&g_world, (int)now_tile);
        g_step_alive = p->alive;
        return;
    }
    g_step_alive = p->alive;
    if (now_tile != g_step_tile) {
        (void)printf("leader step: %u ticks, begun on depth %u, now %d,%d\n",
                     (unsigned)(g_sim.tick - g_step_tick), (unsigned)g_step_depth,
                     (int)now_tile % WORLD_W, (int)now_tile / WORLD_W);
        g_step_tile  = now_tile;
        g_step_tick  = g_sim.tick;
        g_step_depth = world_water_depth(&g_world, (int)now_tile);
    }
}

/* --dev-where: a status line every DEV_EVERY ticks, so one headless run
 * gives a playtest's whole timeline. */
#define DEV_EVERY 200u

/* THE KNOWLEDGE LINE, AND WHY IT IS ITS OWN LINE. `dev: status` is
 * already thirty fields wide and four regular expressions in `autoplay.py`
 * read it positionally; appending would make every one of them a place a
 * playtest breaks. This is a separate line with its own name.
 *
 * `ever` IS A SET, NOT A HIGH-WATER MARK, and `gone` is what has left it. A
 * count that only ever rose could not see the fading of a colony's map -- that is the whole
 * question this playtest asks -- and "ever minus now" is not the same number,
 * because re-walking lost ground puts it back. So the set is kept and the
 * difference is counted, which distinguishes ground the colony has lost from
 * ground it lost and then found again. */
static uint8_t g_ever_known[WORLD_CELLS];

static void dev_know(const sim_profile_t *prof)
{
    int      i;
    unsigned now  = 0u;
    unsigned ever = 0u;
    unsigned gone = 0u;
    unsigned rec  = 0u;
    unsigned risk = 0u;

    if ((g_sim.tick % DEV_EVERY) != 0u) { return; }
    for (i = 0; i < WORLD_CELLS; ++i) {
        int k = vis_seen(g_world.vis, i, TW_VIEWER_COLONY) ? 1 : 0;
        int r = vis_recorded(g_world.vis, i) ? 1 : 0;

        if (k != 0)                { g_ever_known[i] = 1u; now++; }
        if (g_ever_known[i] != 0u) { ever++; if (k == 0) { gone++; } }
        if (r != 0)                { rec++; }
        /* `risk` IS THE MAP'S FADING MEASURED WITHOUT ANYBODY HAVING TO DIE, and it is
         * the number this playtest most needs: how much of the colony's map
         * rests on ONE pair of eyes and is not written down. A run where
         * nobody dies reports nothing about fading otherwise, and in six
         * autoplay seeds the only death was the leader's, which ends the run.
         *
         * IT COUNTS WITNESSES, not members: a tile two living colonists know
         * is not at risk from either of them alone. */
        if ((k != 0) && (r == 0)) {
            int p;
            int seen_by = 0;

            for (p = 0; (p < SIM_MAX_PAWNS) && (seen_by < 2); ++p) {
                if (g_sim.pawn[p].alive == 0u)  { continue; }
                if (g_sim.pawn[p].joined == 0u) { continue; }
                if (vis_seen(g_world.vis, i, TW_VIEWER_PAWN(p))) { seen_by++; }
            }
            if (seen_by == 1) { risk++; }
        }
    }
    (void)printf("dev: know tick %u now %u ever %u gone %u rec %u risk %u"
                 " disc %u told %u us_know %u us_total %u\n",
                 (unsigned)g_sim.tick, now, ever, gone, rec, risk,
                 (unsigned)g_sim.discoveries, (unsigned)g_sim.discoveries_told,
                 (unsigned)prof->us_know, (unsigned)prof->us_total);
}

/* THE TIDE LINE: what the colony has watched, and what it has
 * built to read the water with. Its own line for `dev: know`'s reason --
 * `dev: status` is already at the terminal's width, and a harness grepping for
 * one number should not have to parse thirty.
 *
 * IT EXISTS BECAUSE THE FIRST TWO WITNESSING RULES LOOKED FINE AND MEASURED
 * NOTHING. A stage that never arrives and a stage that has not arrived yet
 * print identically in an event log; this is the line that tells them apart. */
static void dev_tide(void)
{
    sim_pole_read_t r;

    (void)sim_pole_read(&g_sim, &g_world, &r);
    (void)printf("dev: tide tick %u regime %d stage %d tides %u springs %u days %u"
                 " mark %u seen %u watch %u safe %u wrong %u beaten %u"
                 "  pole %u at %d band %u have %u/%u"
                 " read %d/%u\n",
                 (unsigned)g_sim.tick, sim_tide_rhythm(&g_world), sim_tide_stage(&g_sim),
                 (unsigned)g_sim.tides_watched, (unsigned)g_sim.springs_watched,
                 (unsigned)g_sim.days_watched, (unsigned)sim_high_water_mark(&g_sim),
                 (unsigned)g_sim.watch_seen, (unsigned)g_sim.watch_high,
                 (unsigned)sim_safe_band(&g_sim), (unsigned)g_sim.safe_wrong,
                 (unsigned)g_sim.mark_beaten,
                 (unsigned)g_sim.pole.state, (int)g_sim.pole.tile,
                 (unsigned)g_sim.pole.band,
                 (unsigned)g_sim.pole.have[ITEM_WOOD],
                 (unsigned)g_sim.pole.have[ITEM_STONE],
                 r.reading, (unsigned)r.bands);
}

static void dev_status(void)
{
    int      p;
    int      wet = 0;
    int      found = 0;
    int      lc = -1;
    int      lr = -1;
    unsigned ld = 0u;
    /* DEV ONLY. Is the leader standing where no spring tide reaches? The
     * printed map cannot say: dev_map draws '@' and the props over the band,
     * so his own tile never reads '.' and a harness asking "is he home yet?"
     * off that map always heard no. */
    unsigned lsafe = 0u;

    if ((g_sim.tick % DEV_EVERY) != 0u) { return; }
    for (p = 0; p < g_sim.pawn_n; ++p) {
        if (g_sim.pawn[p].joined != 0u) { found++; }
        if ((g_sim.pawn[p].alive != 0u) &&
            (world_water_depth(&g_world, (int)g_sim.pawn[p].tile) != 0u)) { wet++; }
    }
    if (g_sim.leader >= 0) {
        int32_t t = g_sim.pawn[g_sim.leader].tile;

        lc = (int)t % WORLD_W;
        lr = (int)t / WORLD_W;
        ld = world_water_depth(&g_world, (int)t);
        lsafe = sim_spring_reaches(&g_world, t) ? 0u : 1u;
    }
    /* Materials read wood/clay/reed/stone throughout. */
    (void)printf("dev: status tick %u camp %u have %u/%u/%u/%u progress %u stock %u/%u/%u/%u"
                 "  joined %d  wet %d  leader %d,%d depth %u safe %u  goal %u  ms %llu"
                 "  told feet %u cutoff %u drowned %u home %u seatook %u"
                 "  lost %u/%u/%u/%u"
                 "  wood cut %u drift %u camp %u hearth %u burnt %u"
                 "  ptime %u/%u/%u/%u/%u/%u\n",
                 (unsigned)g_sim.tick, (unsigned)g_sim.camp.state,
                 (unsigned)g_sim.camp.have[ITEM_WOOD], (unsigned)g_sim.camp.have[ITEM_CLAY],
                 (unsigned)g_sim.camp.have[ITEM_REED], (unsigned)g_sim.camp.have[ITEM_STONE],
                 (unsigned)g_sim.camp.progress,
                 (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_WOOD),
                 (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_CLAY),
                 (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_REED),
                 (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_STONE),
                 found, wet, lc, lr, ld, lsafe, (unsigned)g_sim.goal,
                 (unsigned long long)g_now_ms,
                 (unsigned)alerts_told(SEV_WATER_AT_FEET), (unsigned)alerts_told(SEV_CUT_OFF),
                 (unsigned)alerts_told(SEV_DROWNED), (unsigned)alerts_told(SEV_WAY_HOME_CLOSING),
                 (unsigned)alerts_told(SEV_SEA_TOOK),
                 (unsigned)g_sim.sea_lost[ITEM_WOOD], (unsigned)g_sim.sea_lost[ITEM_CLAY],
                 (unsigned)g_sim.sea_lost[ITEM_REED], (unsigned)g_sim.sea_lost[ITEM_STONE],
                 /* The wood ledger: where the trees go. */
                 (unsigned)g_sim.wood_cut, (unsigned)g_sim.wood_drift,
                 (unsigned)g_sim.wood_to_camp, (unsigned)g_sim.wood_to_hearth,
                 (unsigned)g_sim.hearth_burnt,
                 /* Where the colonists' hours went: danger/need/haul/walk/work/idle. */
                 (unsigned)g_sim.ptime[PTIME_DANGER], (unsigned)g_sim.ptime[PTIME_NEED],
                 (unsigned)g_sim.ptime[PTIME_HAUL], (unsigned)g_sim.ptime[PTIME_WALK],
                 (unsigned)g_sim.ptime[PTIME_WORK], (unsigned)g_sim.ptime[PTIME_IDLE]);
    /* Chunk A: the leader's needs, the colony's food, the fire, and who has
     * died of what (drowned / hunger, cold, exhaustion, THIRST), and how many
     * joined colonists stand weary. */
    {
        unsigned hwr[NEED_COUNT] = { 0u, 0u, 0u, 0u };
        unsigned died[NEED_COUNT + 1] = { 0u, 0u, 0u, 0u, 0u };
        unsigned weary = 0u;
        unsigned flats = 0u;
        int      seep  = (g_sim.leader >= 0)
                             ? sim_nearest_seep(&g_world,
                                                (int)g_sim.pawn[g_sim.leader].tile)
                             : -1;
        int      seep_c = (seep >= 0) ? (seep % WORLD_W) : -1;
        int      seep_r = (seep >= 0) ? (seep / WORLD_W) : -1;
        int      chow   = (g_sim.leader >= 0)
                              ? sim_nearest_food(&g_sim, &g_world,
                                                 (int)g_sim.pawn[g_sim.leader].tile)
                              : -1;
        int      chow_c = (chow >= 0) ? (chow % WORLD_W) : -1;
        int      chow_r = (chow >= 0) ? (chow / WORLD_W) : -1;
        int      wood   = (g_sim.leader >= 0)
                              ? sim_nearest_wood(&g_sim, &g_world,
                                                 (int)g_sim.pawn[g_sim.leader].tile)
                              : -1;
        int      wood_c = (wood >= 0) ? (wood % WORLD_W) : -1;
        int      wood_r = (wood >= 0) ? (wood / WORLD_W) : -1;

        if (g_sim.leader >= 0) {
            int k;

            for (k = 0; k < NEED_COUNT; ++k) {
                hwr[k] = (unsigned)sim_need_pct(&g_sim, g_sim.leader, k);
            }
        }
        for (p = 0; p < g_sim.pawn_n; ++p) {
            int need;

            if (g_sim.pawn[p].joined == 0u) { continue; }
            if (g_sim.pawn[p].alive != 0u) {
                if (sim_pawn_weary(&g_sim, p)) { weary++; }
                if ((p != g_sim.leader) && sim_spring_reaches(&g_world, g_sim.pawn[p].tile)) {
                    flats++;
                }
                continue;
            }
            need = sim_pawn_death_need(&g_sim, p);
            died[(need >= 0) ? (need + 1) : 0]++;
        }
        /* THIRST RIDES WITH THE OTHER THREE, and the fire and
         * the nearest drinkable water are new columns: a harness that cannot
         * see where the water is cannot play a colony that has to walk to it.
         * `seep` is -1 when none is reachable, which is the state the
         * playability floor says should not exist. */
        (void)printf("dev: needs tick %u leader %u/%u/%u/%u  hud %u  food %u/%u  hearth %u"
                     "  died %u/%u/%u/%u/%u  weary %u  flats %u  told low %u failing %u"
                     "  fire %d/%u  seep %d,%d/%u  chow %d,%d  wood %d,%d"
                     "  day %u dark %u moon %u\n",
                     (unsigned)g_sim.tick, hwr[0], hwr[1], hwr[2], hwr[3], ui_needs_mask(),
                     (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_COCKLES),
                     (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_SAMPHIRE),
                     (unsigned)g_sim.camp.hearth, died[0], died[1], died[2], died[3],
                     died[4], weary,
                     flats, (unsigned)alerts_told(SEV_NEED_LOW),
                     (unsigned)alerts_told(SEV_NEED_FAILING),
                     (int)sim_fire_tile(&g_sim), (unsigned)g_sim.fire.fuel,
                     seep_c, seep_r, (unsigned)g_world.seep_n, chow_c, chow_r,
                     wood_c, wood_r,
                     /* WHAT HOUR IT IS AND HOW DARK, on the line a
                      * harness already reads. A screenshot is taken at a FRAME
                      * and a frame is not a tick -- `drown_009000.png` is sim
                      * tick 16,800, day tick 4,800, an AFTERNOON -- so "is this
                      * picture a night?" had no answer anywhere in the record
                      * and a daylight frame read as a night that had failed to
                      * darken. `dark` is the level `draw_cell` draws the ground
                      * with away from any fire, so the clock and the PICTURE
                      * can be checked against each other. */
                     (unsigned)sim_day_tick(&g_sim),
                     sim_dark_at(&g_sim, &g_world, -1),
                     world_moon_light(&g_world));
    }
}

static void work_add(work_t *acc, uint32_t us)
{
    acc->last_us = us;
    if ((acc->n == 0L) || (us < acc->min_us)) { acc->min_us = us; }
    if (us > acc->max_us)                     { acc->max_us = us; }
    acc->sum_us += (uint64_t)us;
    acc->n++;
}

/* The dev HUD: frame period and pre-flip work, last and max. L2 toggles it
 * and resets the maxima. */
static void hud_text(char *buf, size_t cap, const work_t *acc, const work_t *per)
{
    (void)snprintf(buf, cap,
                   "FRM %u.%02u MAX %u.%02u  WORK %u.%02u MAX %u.%02u MS  REP %u  AUD %uUS",
                   per->last_us / 1000u, (per->last_us % 1000u) / 10u,
                   per->max_us / 1000u, (per->max_us % 1000u) / 10u,
                   acc->last_us / 1000u, (acc->last_us % 1000u) / 10u,
                   acc->max_us / 1000u, (acc->max_us % 1000u) / 10u,
                   plat_input_repeats(), alerts_mix_us_last());
}

/* The leader a save carried keeps the post; otherwise the first living pawn
 * becomes the leader. The camera starts centred on him. */
static int leader_take(void)
{
    int p;

    if ((g_sim.leader >= 0) && (g_sim.leader < g_sim.pawn_n)) {
        camera_centre_leader();
        return 1;
    }
    for (p = 0; p < g_sim.pawn_n; ++p) {
        if (g_sim.pawn[p].alive != 0u) { break; }
    }
    if (p >= g_sim.pawn_n) { return 0; }
    sim_set_leader(&g_sim, p);
    camera_centre_leader();
    return 1;
}

/* Pawn-side numbers for the explore order, printed at exit. */
static void report_explore(void)
{
    int q;
    int holding = 0;

    for (q = 0; q < g_sim.pawn_n; ++q) {
        if (g_sim.pawn[q].idle_dst >= 0) { holding++; }
    }
    (void)printf("explore: explore=%u captures=%u frontier_max=%u "
                 "holding_dst=%d idle_folds=%u path_calls=%u\n",
                 (unsigned)g_sim.explore, g_sim.explore_pick_captures,
                 g_sim.explore_pick_frontier_max, holding,
                 g_sim.idle_folds, path_calls());
}

static void report_run(long frames, long ticks, const cursor_t *cur,
                       const sim_profile_t *prof, const work_t *work,
                       const work_t *period)
{
    (void)printf("frames %ld  ticks %ld  moves %ld  repeats discarded %u\n",
                 frames, ticks, cur->moves, plat_input_repeats());
    report_explore();
    (void)printf("sim: pawns %d  mined %u  contention %u  blocked %u  overflow %u\n",
                 g_sim.pawn_n, g_sim.mined, g_sim.contention, g_sim.blocked,
                 g_sim.path_overflow);
    /* THE NIGHT PALETTE'S ONE REAL COST, MEASURED. Night multiplies
     * the expanded-sprite cache's key space by five, and a direct-mapped cache
     * that has started thrashing draws the RIGHT picture at the WRONG frame
     * rate -- invisible in a screenshot, which is why this is a number and not
     * a look. Falsifies the slot count if the hit rate at the far zoom falls
     * materially below the daylight one. */
    {
        unsigned long hits = 0uL;
        unsigned long miss = 0uL;

        tiles_cache_stats(&hits, &miss);
        if ((hits + miss) > 0uL) {
            (void)printf("sprite cache: %lu hits  %lu misses  (%lu%% hit)  "
                         "%u slips in the dark\n",
                         hits, miss, (hits * 100uL) / (hits + miss),
                         g_sim.night_slips);
        }
    }
    if (ticks > 0L) {
        (void)printf("tick us: move %u  assign %u  path %u  conn %u  mean %u\n",
                     prof->us_move, prof->us_assign, prof->us_path,
                     prof->us_conn, prof->us_total / (uint32_t)ticks);
    }
    if (work->n > 0L) {
        (void)printf("pre-flip work us: min %u  max %u  mean %u\n",
                     work->min_us, work->max_us,
                     (uint32_t)(work->sum_us / (uint64_t)work->n));
    }
    if (period->n > 0L) {
        (void)printf("frame period us: min %u  max %u  mean %u\n",
                     period->min_us, period->max_us,
                     (uint32_t)(period->sum_us / (uint64_t)period->n));
    }
}

/* Save now, and the chronicle with it (it otherwise reaches disk only on
 * overflow). */
#define AUTOSAVE_EVERY_MS 60000u  /* TUNE: a minute of play is the most a hard power-off loses */

static int      g_dev_keys;     /* --dev-keys: L2 shows the frame times */
static uint64_t g_saved_ms;     /* when the last autosave was written */
static uint32_t g_saved_tick;   /* and the sim tick it held */

static void autosave(void)
{
    uint64_t      t0 = plat_ticks_us();
    save_result_t r;

    g_sim.speed_kept = (uint8_t)g_speed;
    r = save_write(&g_world, &g_sim, SAVE_PATH, g_generation);

    (void)chron_flush(CHRON_PATH);
    g_generation++;
    g_saved_ms = g_now_ms;
    g_saved_tick = g_sim.tick;
    (void)printf("autosave: tick %u %s (%u ms)\n", (unsigned)g_sim.tick, save_strerror(r),
                 (unsigned)((plat_ticks_us() - t0) / 1000u));
}

/* Which fall card: the run ends only when the whole colony is dead, so it is
 * the colony's, told by how the last of them died. FALL_LEADER is reached
 * only by a save from when the leader's death ended the run with others alive. */
static int fall_card(void)
{
    if ((g_sim.run_over == (uint8_t)SIM_RUN_LEADER_DIED) && (sim_colony_living(&g_sim) > 0)) {
        return CARD_FALL_LEADER;
    }
    return (alerts_last_death() >= 0) ? CARD_FALL_NEED : CARD_FALL_ALL;
}

/* The ending does not open over a walk or a menu: it waits until he has stood
 * still a moment, though not for ever. 1 = wait. */
#define ENDING_STILL_MS    1500u   /* TUNE */
#define ENDING_LONGEST_MS 20000u   /* TUNE */

static int ending_waits(void)
{
    static uint64_t since_ms;
    static uint64_t asked_ms;   /* the last frame that asked */
    static uint64_t moved_ms;
    int             busy = (g_mode != MODE_MAP) || (g_sim.leader_dcol != 0) ||
                           (g_sim.leader_drow != 0);

    if ((asked_ms == 0u) || ((g_now_ms - asked_ms) > 1000u)) {
        since_ms = g_now_ms;
        moved_ms = g_now_ms;
    }
    asked_ms = g_now_ms;
    if (busy) { moved_ms = g_now_ms; }
    return ((g_now_ms - moved_ms) < (uint64_t)ENDING_STILL_MS) &&
           ((g_now_ms - since_ms) < (uint64_t)ENDING_LONGEST_MS);
}

/* The run's turning points, once each: the fall card when the leader or the
 * whole colony is gone, the endure card when the goal is met, and an
 * autosave at every high water while the run lasts. Returns 1 if a card
 * opened. */
static int run_flow(int *fall_shown)
{
    int high = alerts_take_high_tide();

    if (g_sim.run_over != (uint8_t)SIM_RUN_ON) {
        if ((*fall_shown == 0) && (alerts_hold() == 0)) {
            int card = fall_card();

            *fall_shown = 1;
            ui_show_card(card);
            (void)printf("flow: %s card at tick %u\n",
                         (card == CARD_FALL_LEADER) ? "FALL_LEADER"
                         : (card == CARD_FALL_NEED) ? "FALL_NEED" : "FALL_ALL",
                         (unsigned)g_sim.tick);
            return 1;
        }
        return 0;   /* no autosave after the fall */
    }
    if ((alerts_hold() == 0) && (g_mode != MODE_CARD)) {
        int dead;
        int heir;

        if (alerts_take_succession(&dead, &heir) != 0) {
            ui_show_loss(dead, heir);
            (void)printf("flow: LEADER_LOST card at tick %u\n", (unsigned)g_sim.tick);
            return 1;
        }
        if (alerts_take_lost(&dead, &heir) != 0) {
            ui_show_companion(dead, heir);
            (void)printf("flow: COMPANION card for pawn %d (%s) at tick %u\n", dead,
                         (heir != 0) ? "heard" : "missed", (unsigned)g_sim.tick);
            return 1;
        }
    }
    /* Also on the clock, but only when the sim has moved: a paused game
     * has nothing new to keep. */
    if ((high != 0) ||
        (((g_now_ms - g_saved_ms) >= AUTOSAVE_EVERY_MS) && (g_sim.tick != g_saved_tick))) {
        autosave();
    }
    if (((g_sim.card_owed & CARD_OWED_SPRING) != 0u) && (g_mode != MODE_CARD) &&
        (alerts_hold() == 0)) {
        ui_show_card(CARD_ENDURE);
        (void)printf("flow: ENDURE card at tick %u\n", (unsigned)g_sim.tick);
        return 1;
    }
    /* THE ENDING: the morning after the first storm. Play goes on after it. */
    if (((g_sim.card_owed & CARD_OWED_STORM) != 0u) && (g_mode != MODE_CARD) &&
        (alerts_hold() == 0) && (ending_waits() == 0)) {
        int held = (g_sim.storm_fire_out == (uint8_t)STORM_FIRE_KEPT) &&
                   (sim_hearth_lit(&g_sim) || (g_sim.fire.fuel > 0u));

        ui_show_card(held ? CARD_STORM_HELD
                          : (g_sim.storm_fire_out == (uint8_t)STORM_FIRE_NONE) ? CARD_STORM_NONE
                                                                              : CARD_STORM_OUT);
        (void)printf("flow: STORM card (%s) at tick %u\n", held ? "fire held" : "fire out",
                     (unsigned)g_sim.tick);
        return 1;
    }
    return 0;
}

/* A NIGHT'S SLEEP IS NOT TO BE SAT THROUGH. While the leader lies asleep the
 * world runs on quickly by itself, and drops back the moment he wakes, a step
 * is pressed or somebody shouts for their life. */
#define SLEEP_SPEED 8   /* TUNE */

static int batch_speed(void)
{
    const pawn_t *pw;

    if ((g_speed_max != 4) || (g_speed_uncapped != 0) || (g_speed >= SLEEP_SPEED) ||
        (g_sim.leader < 0)) {
        return g_speed;
    }
    pw = &g_sim.pawn[g_sim.leader];
    if ((pw->alive == 0u) || (pw->need_act != (uint8_t)NEED_ACT_SLEEP) ||
        (pw->tile != pw->need_tile) || (g_mode != MODE_MAP) ||
        (world_water_depth(&g_world, (int)pw->tile) != 0u)) {
        return g_speed;
    }
    return SLEEP_SPEED;
}

#define DAWN_FRAMES 240   /* TUNE: four seconds */

/* The day is said as it breaks. */
static void dawn_line(void)
{
    static uint32_t said;
    static char     line[16];
    uint32_t        day = g_sim.tick / SIM_DAY_TICKS;

    if (day == said) { return; }
    /* A loaded game or a new one: nothing broke, it was already that day. */
    if ((day == (said + 1u)) && ((g_sim.tick % SIM_DAY_TICKS) < 200u) &&
        (g_sim.run_over == (uint8_t)SIM_RUN_ON)) {
        (void)snprintf(line, sizeof line, "DAY %u.", (unsigned)day + 1u);
        ui_message(line, DAWN_FRAMES, MSG_PRI_SHOUT);
    }
    said = day;
}

/* The frame loop. Runs until the pause menu's QUIT, a fall card's return to
 * the title (RUN_TO_TITLE), or the backend asks. `held` is what is held on
 * entry, so the press that left the title is not seen again as a fresh edge.
 * `card` (CARD_*, or -1) opens over the first frame. */
/* The chart's placeholder world for --debug-map. Static: no malloc, and it
 * has to outlive wmap_open, which holds the pointer. */
static wmap_world_t g_debug_world;
static int          g_debug_map_open;

/* `--dev-drown TICK`: LET THE SEA TAKE ONE COLONIST, ONCE, AT THAT TICK.
 *
 * AN INSTRUMENT FOR A KNOWN GAP: in six measured runs the only death was the
 * leader's, and the leader's death then ended the run -- so the fading
 * rules, a colonist drowning and taking a stretch of coast off the colony's
 * map, HAS NEVER BEEN LIVED THROUGH IN PLAY and cannot be looked at. The
 * chart is the first screen where that loss is visible, so it needed looking
 * at.
 *
 * IT KILLS NOBODY ITSELF. It drops the ground under a joined non-leader to
 * the sea floor and lets the tide do what the tide does -- which is exactly
 * `tests/test_know.c`'s `t_fade_on_death` device, so the death is the sim's
 * own and the fade is the real one. Dev only, and it says so on stdout.
 *
 * IT WAITS FOR HIGH WATER, and both halves of that are the depth rule working rather
 * than defects. Sunk at low water over five tiles the pawn read the depth at
 * its feet and walked out; sunk at low water over sixteen it still walked out,
 * because a whole ebb is a long time. Sunk when the waterline is already above
 * the patch, the sea is THERE -- the ground is over the pawn's head on the
 * same tick and the depth rule does the rest. */
#define TW_DEV_DROWN_R 16
static long g_dev_drown = -1L;

/* HOW MUCH OF THE COLONY'S MAP RESTS ON THIS ONE PAIR OF EYES: tiles `p`
 * knows that no other living member knows and that nobody wrote down. It is
 * `dev_know`'s `risk`, attributed to one person, and it is what decides WHOSE
 * death is worth looking at -- an arbitrary colonist's costs three tiles,
 * which says nothing about fading either way. */
static unsigned dev_exclusive(int p)
{
    unsigned n = 0u;
    int      i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        int q;
        int shared = 0;

        if (!vis_seen(g_world.vis, i, TW_VIEWER_PAWN(p))) { continue; }
        if (vis_recorded(g_world.vis, i))                 { continue; }
        for (q = 0; (q < SIM_MAX_PAWNS) && (shared == 0); ++q) {
            if (q == p)                     { continue; }
            if (g_sim.pawn[q].alive == 0u)  { continue; }
            if (g_sim.pawn[q].joined == 0u) { continue; }
            if (vis_seen(g_world.vis, i, TW_VIEWER_PAWN(q))) { shared = 1; }
        }
        if (shared == 0) { n++; }
    }
    return n;
}

/* --dev-wreck T: the art needs a wreck to look at and the first comes a
 * year in. One piece of each kind, on the wrack nearest the leader (or on
 * open dry ground beside him when there is none), 2 apart. Dev only: it
 * writes the sim's wreckage table as the landing would. */
#define TW_DEV_WRECK_R 60
static long g_dev_wreck = -1L;

static void dev_wreck_step(void)
{
    int lt;
    int lc;
    int lr;
    int r;
    int k = 0;
    int pass;

    if ((g_dev_wreck < 0L) || ((long)g_sim.tick < g_dev_wreck)) { return; }
    g_dev_wreck = -1L;
    if (g_sim.leader < 0) { return; }
    lt = (int)g_sim.pawn[g_sim.leader].tile;
    lc = lt % WORLD_W;
    lr = lt / WORLD_W;
    for (pass = 0; pass < 2; ++pass) {
        for (r = 1; (r <= TW_DEV_WRECK_R) && (k < (int)SIM_WRECK_KIND_COUNT - 1); ++r) {
            int dr;

            for (dr = -r; (dr <= r) && (k < (int)SIM_WRECK_KIND_COUNT - 1); ++dr) {
                int dc;

                for (dc = -r; (dc <= r) && (k < (int)SIM_WRECK_KIND_COUNT - 1); ++dc) {
                    int c = lc + dc;
                    int w = lr + dr;
                    int t;
                    int j;
                    int near = 0;

                    if ((dc > -r) && (dc < r) && (dr > -r) && (dr < r)) { continue; }
                    if ((c < 0) || (w < 0) || (c >= WORLD_W) || (w >= WORLD_H)) { continue; }
                    t = world_idx(c, w);
                    if ((pass == 0) && (g_world.strand[t] == 0u)) { continue; }
                    if ((g_world.kind[t] != (uint8_t)K_FLOOR) ||
                        (world_water_state(&g_world, t) != WATER_DRY)) { continue; }
                    for (j = 0; j < k; ++j) {
                        int oc = (int)g_sim.wreck[j].tile % WORLD_W;
                        int orr = (int)g_sim.wreck[j].tile / WORLD_W;

                        if ((abs(oc - c) < 2) && (abs(orr - w) < 2)) { near = 1; }
                    }
                    if (near != 0) { continue; }
                    g_sim.wreck[k].tile      = (int32_t)t;
                    g_sim.wreck[k].land_tick = g_sim.tick;
                    g_sim.wreck[k].kind      = (uint8_t)(k + 1);
                    g_sim.wreck[k].source    = (uint8_t)SIM_WRECK_SRC_SHIP;
                    g_sim.wreck[k].state     = (uint8_t)SIM_WRECK_LYING;
                    (void)printf("dev: wreck kind %d at %d,%d\n", k + 1, c, w);
                    k++;
                }
            }
        }
    }
}

static void dev_drown_step(void)
{
    int      p;
    int      at = -1;
    int      who = -1;
    int      i;
    unsigned best = 0u;

    if ((g_dev_drown < 0L) || ((long)g_sim.tick < g_dev_drown)) { return; }
    if (g_world.tide.waterline < g_world.site.neap_high_band) { return; }
    g_dev_drown = -1L;
    for (p = 0; p < SIM_MAX_PAWNS; ++p) {
        int lt;
        int dc;
        int dr;

        if (p == g_sim.leader)          { continue; }
        if (g_sim.pawn[p].alive == 0u)  { continue; }
        if (g_sim.pawn[p].joined == 0u) { continue; }
        /* AND NOT ONE STANDING BY THE LEADER. A patch this wide took him with
         * it on the first attempt; one colonist's loss is what this shows,
         * not the leader's. */
        lt = (g_sim.leader >= 0) ? (int)g_sim.pawn[g_sim.leader].tile : -1;
        if (lt >= 0) {
            dc = (lt % WORLD_W) - ((int)g_sim.pawn[p].tile % WORLD_W);
            dr = (lt / WORLD_W) - ((int)g_sim.pawn[p].tile / WORLD_W);
            if (dc < 0) { dc = -dc; }
            if (dr < 0) { dr = -dr; }
            if (((dc > dr) ? dc : dr) <= (TW_DEV_DROWN_R + 1)) { continue; }
        }
        {
            unsigned mine = dev_exclusive(p);

            if ((at < 0) || (mine > best)) {
                best = mine;
                at = (int)g_sim.pawn[p].tile;
                who = p;
            }
        }
    }
    if (at < 0) { (void)printf("dev-drown: nobody to drown\n"); return; }
    (void)printf("dev-drown: %u tiles rest on that one pair of eyes\n", best);
    for (i = 0; i < WORLD_CELLS; ++i) {
        int dc = (i % WORLD_W) - (at % WORLD_W);
        int dr = (i / WORLD_W) - (at / WORLD_W);

        if (dc < 0) { dc = -dc; }
        if (dr < 0) { dr = -dr; }
        if (((dc > dr) ? dc : dr) > TW_DEV_DROWN_R) { continue; }
        if (g_world.kind[i] == (uint8_t)K_WALL) { continue; }
        world_set_band(&g_world, i, 0u);
    }
    conn_rebuild(&g_world);
    (void)printf("dev-drown: the ground under pawn %d (tile %d) is now sea\n",
                 who, at);
}

static int run(uint32_t held_at_start, int card)
{
    fb_t     *fb  = plat_framebuffer();
    cursor_t  cur = { WORLD_W / 2, WORLD_H / 2, { { 0, 0, 0, 0 }, { 0, 0, 0, 0 } },
                      0, 0, 0, 0u, 0L, 0u };
    rect_t    hud = { 0, 0, 0, HUD_H };
    rect_t    dirty[4];
    work_t    work   = { 0u, 0u, 0u, 0u, 0L };
    work_t    period = { 0u, 0u, 0u, 0u, 0L };
    char      buf[96];
    uint64_t  t_prev = plat_ticks_us();
    uint64_t  t_tick = t_prev;
    sim_profile_t sim_prof;
    long      ticks = 0;
    uint32_t  prev_held = held_at_start;
    long      frames = 0;
    int       hud_on = 0;   /* dev HUD: L2 */
    int       fall_shown = 0;
    int       quit = 0;
    uint32_t  anim_key = 0u;

    (void)memset(&sim_prof, 0, sizeof sim_prof);
    hud.y = fb->h - BAR_H - HUD_H;
    hud.w = fb->w;
    g_mode = MODE_MAP;
    /* A colony come back to runs at the speed it was left at. */
    g_speed = ((g_sim.speed_kept == 2u) || (g_sim.speed_kept == 4u)) ? (int)g_sim.speed_kept : 1;
    g_scale = (g_dev_near != 0) ? ZOOM_NEAR : ZOOM_FAR;
    opening_view((card >= 0) && (g_sim.tick < 100u) && (g_dev_near == 0));
    if (leader_take() == 0) { view_follow(cur.col, cur.row); }
    g_now_ms = t_prev / 1000u;
    g_saved_ms = g_now_ms;   /* the minute starts when play does */
    g_saved_tick = g_sim.tick;
    if (card >= 0) { ui_show_card(card); }
    if (card == UI_DEBUG_SHOUT) { ui_debug_shout(); }
    if (g_debug_map_open != 0) { wmap_open(&g_debug_world); }
    draw_current_screen(fb, &cur);
    tw_present(NULL, 0);

    while ((quit == 0) && !plat_quit_requested()) {
        uint64_t now  = plat_ticks_us();
        uint32_t held = plat_buttons();
        uint32_t edge = held & ~prev_held;
        int      n    = 0;
        int      full = 0;
        uint32_t draw_us;

        tw_audio_topup();
        /* The sim ticks before drawing, at most one batch per frame: at 20
         * ticks/s against 60 Hz a tick that lands on a heavy frame just waits
         * for the next. */
        /* A card or a critical shout holds the sim; no catch-up burst after. */
        if ((ui_sim_frozen() != 0) || (alerts_hold() != 0)) {
            t_tick = now;
        } else if ((now - t_tick) >= (uint64_t)TICK_US) {
            int      k;
            uint64_t late = (now - t_tick) - (uint64_t)TICK_US;

            /* HIS LEGS ARE ON SIM TIME NOW, so the batch holds no
             * pace: at 16x he covers sixteen times the ground per second and
             * the same ground per TICK, which is what makes the tide's threat
             * the same at every speed. */
            for (k = batch_speed(); k > 0; --k) {
                sim_tick(&g_sim, &g_world, &sim_prof);
                dev_drown_step();
                dev_wreck_step();
                ticks++;
                leader_cadence();
                colonist_deaths();
                if (g_dev_where != 0) {
                    dev_status(); dev_know(&sim_prof); dev_tide(); dev_drinks();
                    dev_gate();
                }
            }
            /* Keep the lateness of a slow frame (up to one tick), or every
             * frame over budget would stretch the tick and slow his walk
             * and the tide with it. Sub-millisecond jitter is dropped, so
             * the headless clock (16750 us frames) keeps its old cadence. */
            if (late > (uint64_t)TICK_US) { late = (uint64_t)TICK_US; }
            t_tick = (late > TICK_SLACK_US) ? (now - late) : now;
            full = 1;
        }

        g_now_ms = now / 1000u;
        alerts_frame(g_now_ms);
        if (plat_left_window() && (g_mode == MODE_MAP)) { open_pause_menu(); full = 1; }
        full |= firstday_frame();
        full |= birds_frame();
        full |= night_frame();
        dawn_line();
        full |= ui_needs_step();   /* the needs HUD comes and goes on its own */
        full |= run_flow(&fall_shown);
        if (alerts_hold() != 0) {   /* input waits too */
            if (edge != 0u) { alerts_look_done(); }
            edge = 0u;
            full = 1;
        }
        if ((g_dev_keys != 0) && ((edge & TW_BTN_L2) != 0u)) {
            hud_on = (hud_on != 0) ? 0 : 1;
            work.n = 0L;   work.max_us = 0u;   work.sum_us = 0u;
            period.n = 0L; period.max_us = 0u; period.sum_us = 0u;
            full = 1;
        }
        full |= global_keys(edge);
        if (alerts_hold() == 0) {
            int mode_was = g_mode;

            full |= dispatch_mode(&cur, edge, held, now / 1000u, &quit);
            alerts_ui_keys(mode_was, g_mode, edge);
        }
        full |= alerts_visible();
        {
            /* Nothing ticked, nothing pressed: the map is the same picture
             * unless a wall-clock animation moved on. */
            uint32_t key = scene_anim_key();

            if (key != anim_key) { anim_key = key; full = 1; }
        }
        cur.last_held = held;
        prev_held = held;
        if (quit != 0) { break; }

        if (full != 0) {
            draw_current_screen(fb, &cur);
            alerts_draw(fb);
        } else if (cur.n_dirty > 0) {
            dirty[n++] = cur.dirty[0];
            dirty[n++] = cur.dirty[1];
        }
        if (hud_on != 0) {
            hud_text(buf, sizeof buf, &work, &period);
            (void)font_draw(fb, 0, hud.y, buf, UI_HEAD, UI_SCREEN, 1);
            dirty[n++] = hud;
        }

        draw_us = (uint32_t)(plat_ticks_us() - now);
        if (full != 0) { tw_present(NULL, 0); } else { tw_present(dirty, n); }
        work_add(&work, draw_us + plat_present_work_us());
        if (frames > 0L) { work_add(&period, (uint32_t)(now - t_prev)); }
        t_prev = now;
        frames++;
    }
    report_run(frames, ticks, &cur, &sim_prof, &work, &period);
    /* Leaving, by QUIT or stopped from outside (power off): keep where the
     * player was. The save goes to a temporary file first, so being killed
     * mid-write leaves the last good save in place. */
    if ((g_sim.run_over == (uint8_t)SIM_RUN_ON) && (g_sim.tick != g_saved_tick)) {
        autosave();
    }
    if (g_dev_where != 0) { dev_where_end(); }
    return (quit != 0) ? quit : RUN_QUIT;
}

/* Spread the clock's low bits over all 32 so nearby press times give
 * unrelated seeds. */
static uint32_t seed_from_clock(uint64_t us)
{
    uint32_t h = (uint32_t)(us ^ (us >> 32));

    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return (h == 0u) ? 1u : h;
}

/* The title, until NEW, CONTINUE or QUIT is chosen. Returns the buttons held
 * at that moment and sets *choice; *seed is set from the clock at NEW unless
 * one was given. Returns 0xFFFFFFFF if the backend quit first. */
static uint32_t title_screen(uint32_t *seed, int have_seed, int *choice)
{
    fb_t    *fb   = plat_framebuffer();
    uint32_t prev = plat_buttons();   /* the press that left a run is not a pick */

    (void)printf("title\n");
    title_open(have_seed);
    for (;;) {
        uint32_t held;
        int      pick;

        if (plat_quit_requested()) { return 0xFFFFFFFFu; }
        held = plat_buttons();
        alerts_ui_keys(-1, -1, held & ~prev & ~(uint32_t)TW_BTN_B);   /* no B on the title */
        pick = title_input(held & ~prev);
        if (pick == TITLE_SEED) {
            /* Entering a seed goes to the island choice, as CHOOSE does. A --seed on the
             * command line wins, as it does for NEW. */
            uint32_t entered = seed_from_clock(plat_ticks_us());
            int      res     = SEED_NONE;

            if (have_seed != 0) { entered = *seed; }
            seed_entry_open(entered);
            prev = held;
            while (res == SEED_NONE) {
                if (plat_quit_requested()) { return 0xFFFFFFFFu; }
                held = plat_buttons();
                alerts_ui_keys(-1, -1, held & ~prev);
                res  = seed_entry_input(held & ~prev, &entered);
                prev = held;
                draw_seed_entry(fb);
                tw_present(NULL, 0);
            }
            if (res != SEED_OK) { continue; }   /* back to the title */
            *seed = entered;
            *choice = TITLE_CHOOSE;
            return held;
        }
        if (pick != TITLE_NONE) {
            if ((pick != TITLE_QUIT) && (have_seed == 0)) {
                *seed = seed_from_clock(plat_ticks_us());
            }
            *choice = pick;
            return held;
        }
        prev = held;
        draw_title(fb, *seed, have_seed);
        tw_present(NULL, 0);
    }
}

/* THE WORLD THE TITLE ROLLED, held here because the chart has to be looked at
 * BEFORE `world_start` runs: choosing where to put ashore is a decision about
 * which island's site to build, so the archipelago must exist first. Static,
 * because it is 12 KiB and there is no malloc. */
static overworld_t g_rolled;
static int         g_rolled_seed_valid;
static uint32_t    g_rolled_seed;

/* Roll the world for `seed`, once. A second call with the same seed is a
 * no-op, so the chart the player chose from and the world the run is built in
 * are the same world rather than two generated from one number. */
static const overworld_t *roll_world(uint32_t seed)
{
    if ((g_rolled_seed_valid == 0) || (g_rolled_seed != seed)) {
        overworld_generate(&g_rolled, seed);
        g_rolled_seed       = seed;
        g_rolled_seed_valid = 1;
    }
    return &g_rolled;
}

/* THE LANDING CHOICE. The chart, over the whole world revealed, before
 * the colony exists: A on an island lands there, B takes the sea's choice.
 * Returns the island index, or -1.
 *
 * REVEALED, AND THAT IS NOT A BREACH OF THE KNOWLEDGE RULE, which governs what a COLONY knows,
 * and there is no colony yet -- this is the player deciding where a story will
 * start, the way an embark screen is outside the fiction it opens. The moment
 * `world_start` runs, `overworld_know_from` collapses the chart to the one
 * island and the shapes in sight of it. */
static wmap_world_t g_choose_world;

static int choose_landing(const overworld_t *o)
{
    fb_t    *fb   = plat_framebuffer();
    uint32_t prev = plat_buttons();

    wmap_fill(&g_choose_world, o, 1);
    wmap_mark_unfit(&g_choose_world, o, &g_world);
    wmap_open(&g_choose_world);
    (void)printf("chart: choosing a landing\n");
    while (g_mode == MODE_WORLDMAP) {
        uint32_t held = plat_buttons();

        if (plat_quit_requested()) { return -1; }
        alerts_ui_keys(-1, -1, held & ~prev);
        (void)wmap_input(held & ~prev);
        prev = held;
        if (wmap_chosen() >= 0) { break; }
        wmap_draw(fb);
        tw_present(NULL, 0);
    }
    return wmap_chosen();
}

/* World, connectivity, pathing, chronicle and colony for `seed`, on island
 * `home` -- or on the world's default drop when `home` is negative. */
static int world_start(uint32_t seed, int home)
{
    uint16_t prev = 0u;

    arena_reset();
    draw_world_forget();
    if (!world_init(&g_world, seed)) {
        (void)printf("world_init: arena too small\n");
        return 0;
    }
    /* THE RUN'S SITE COMES FROM THE WORLD, AND THIS IS THE LINE THE WHOLE
     * CHUNK IS FOR. `world_init` leaves the hand-fixed default; here the
     * generated archipelago goes in, an island is chosen, and ITS record is
     * installed -- so the tide, the relief, the creeks and the substrate the
     * colony plays are the world's and not a constant's. `worldgen_build`
     * below reads the installed site, so the order is load-bearing. */
    g_world.over = *roll_world(seed);
    if ((home < 0) || (home >= (int)g_world.over.site_n)) {
        home = (int)overworld_drop(&g_world.over, seed);
    }
    overworld_know_from(&g_world.over, (uint16_t)home, 0u);
    {
        const site_t   *s = &g_world.over.site[home];
        const region_t *r = &g_world.over.region[g_world.over.place[home].region];
        site_check_t    rc = world_set_site(&g_world, s, r);
        char            iname[NAME_PLACE_MAX];
        char            sname[NAME_PLACE_MAX];

        /* A REFUSAL IS A GENERATOR DEFECT AND IS NOT PLAYED AROUND. The world
         * was checked when it was made; if an island fails here, something
         * between the two is wrong and the run must not start on a place that
         * cannot exist. */
        if (rc != SITE_OK) {
            (void)printf("world: island %d refused -- %s\n", home,
                         site_check_name(rc));
            return 0;
        }
        name_island(s->seed, iname, sizeof iname);
        name_sea(r->seed, sname, sizeof sname);
        (void)printf("world: %u islands in %u seas; ashore on %s (%d) in the %s"
                     " -- %s %s, %um relief, %um tide, %s\n",
                     (unsigned)g_world.over.site_n,
                     (unsigned)g_world.over.region_n, iname, home, sname,
                     site_basin_name(site_basin_region(s)),
                     site_relief_name(site_relief_level(s)),
                     (unsigned)s->relief_m, (unsigned)s->tide_range_m,
                     region_tide_class_name(region_tide_class(r)));
    }
    if (!conn_init() || !path_init() || !chron_init()) {
        (void)printf("sim: arena too small\n");
        return 0;
    }
    /* Entity ids restart with each island: a second NEW in one session must
     * build the same world as a fresh launch with that seed. */
    chron_set_next_id(1u);
    /* Each new colony gets the next run ordinal, read from the last
     * chronicle, so entity keys never collide with a previous colony's. Do
     * not delete chronicle.bin to "clean up": that resets the count. */
    if (chron_peek_run(CHRON_PATH, &prev)) {
        chron_set_run_ordinal((uint16_t)(prev + 1u));
        (void)printf("colony %u (previous chronicle was colony %u)\n",
                     (unsigned)(prev + 1u), (unsigned)prev);
    }
    worldgen_build(&g_world);
    conn_rebuild(&g_world);
    (void)sim_init(&g_sim, &g_world, CHRON_PATH);
    alerts_reset();
    birds_reset();
    night_reset();
    /* What a seed made, so a test can compare two ways of giving the same one. */
    (void)printf("world hash: seed %u hash %08x\n", (unsigned)seed,
                 (unsigned)world_hash(&g_world));
    return 1;
}

/* --dev-where: the leader, the strangers, the nearest trees and rock, and an
 * ASCII map around him, on stdout. A dev aid for writing --script files. */
#define DEV_MAP_R   24   /* half-width of the printed map, tiles */
#define DEV_NEAREST 6

static void dev_nearest(const char *what, int lc, int lr, int want_tree)
{
    int shown[DEV_NEAREST];
    int n = 0;
    int k;

    (void)printf("dev: nearest %s:", what);
    for (k = 0; k < DEV_NEAREST; ++k) {
        int best = -1;
        int bd   = 0x7FFFFFFF;
        int t;

        for (t = 0; t < WORLD_CELLS; ++t) {
            int dc = (t % WORLD_W) - lc;
            int dr = (t / WORLD_W) - lr;
            int d  = (dc * dc) + (dr * dr);
            int j;
            int dup = 0;
            int hit = (want_tree != 0)
                      ? (g_world.prop[t] == (uint8_t)PROP_TREE)
                      : ((g_world.kind[t] == (uint8_t)K_WALL) ||
                         (g_world.kind[t] == (uint8_t)K_VEIN));

            if (hit == 0) { continue; }
            for (j = 0; j < n; ++j) { if (shown[j] == t) { dup = 1; } }
            if ((dup == 0) && (d < bd)) { bd = d; best = t; }
        }
        if (best < 0) { break; }
        shown[n++] = best;
        (void)printf(" %d,%d", best % WORLD_W, best / WORLD_W);
    }
    (void)printf("\n");
}

/* The island around col,row as characters; water on the ground shows as
 * 'w' (wet) or 'W' (over a head). */
static void dev_map(int lc, int lr)
{
    int p;
    int r;

    (void)printf("dev: map %d,%d..%d,%d  @ leader  1-6 others  # rock  v clay bed"
                 "  ~ sea  T tree  t tussock  r reeds  c cockles  s samphire"
                 "  . dry  , below the spring high"
                 "  w wet  W deep\n",
                 lc - DEV_MAP_R, lr - DEV_MAP_R, lc + DEV_MAP_R, lr + DEV_MAP_R);
    for (r = lr - DEV_MAP_R; r <= lr + DEV_MAP_R; ++r) {
        char line[(2 * DEV_MAP_R) + 2];
        int  c;
        int  o = 0;

        if ((r < 0) || (r >= WORLD_H)) { continue; }
        for (c = lc - DEV_MAP_R; c <= lc + DEV_MAP_R; ++c) {
            int  t;
            char ch;

            if ((c < 0) || (c >= WORLD_W)) { line[o++] = ' '; continue; }
            t = world_idx(c, r);
            switch ((int)g_world.kind[t]) {
            case K_WALL: ch = '#'; break;
            case K_VEIN: ch = 'v'; break;
            case K_SEA:  ch = '~'; break;
            default:
                ch = (world_band(&g_world, t) < (uint16_t)g_world.site.tide_bands) ? ',' : '.';
                if (g_world.prop[t] == (uint8_t)PROP_TREE)    { ch = 'T'; }
                if (g_world.prop[t] == (uint8_t)PROP_TUSSOCK) { ch = 't'; }
                if (g_world.prop[t] == (uint8_t)PROP_REEDS)   { ch = 'r'; }
                if (g_world.prop[t] == (uint8_t)PROP_COCKLES)  { ch = 'c'; }
                if (g_world.prop[t] == (uint8_t)PROP_SAMPHIRE) { ch = 's'; }
                if (g_world.wet[t] != 0u) {
                    ch = (world_water_depth(&g_world, t) >= (uint8_t)WORLD_WATER_BLOCKS_AT)
                         ? 'W' : 'w';
                }
                break;
            }
            for (p = 0; p < g_sim.pawn_n; ++p) {
                if (((int)g_sim.pawn[p].tile == t) && (g_sim.pawn[p].alive != 0u)) {
                    ch = (p == 0) ? '@' : (char)('0' + p);
                }
            }
            line[o++] = ch;
        }
        line[o] = '\0';
        (void)printf("dev: %3d %s\n", r, line);
    }
}

static void dev_where_end(void)
{
    int p;

    (void)printf("dev: end tick %u  camp %u (wood %u clay %u reed %u stone %u progress %u)"
                 "  stock wood %u clay %u reed %u stone %u  goal %u  run_over %u\n",
                 (unsigned)g_sim.tick, (unsigned)g_sim.camp.state,
                 (unsigned)g_sim.camp.have[ITEM_WOOD], (unsigned)g_sim.camp.have[ITEM_CLAY],
                 (unsigned)g_sim.camp.have[ITEM_REED], (unsigned)g_sim.camp.have[ITEM_STONE],
                 (unsigned)g_sim.camp.progress,
                 (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_WOOD),
                 (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_CLAY),
                 (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_REED),
                 (unsigned)sim_colony_stock(&g_sim, &g_world, ITEM_STONE),
                 (unsigned)g_sim.goal, (unsigned)g_sim.run_over);
    for (p = 0; p < g_sim.pawn_n; ++p) {
        (void)printf("dev: end pawn %d at %d,%d  joined %u alive %u  job %d carry %u\n",
                     p, (int)g_sim.pawn[p].tile % WORLD_W,
                     (int)g_sim.pawn[p].tile / WORLD_W,
                     (unsigned)g_sim.pawn[p].joined, (unsigned)g_sim.pawn[p].alive,
                     (int)g_sim.pawn[p].job, (unsigned)g_sim.pawn[p].carry);
    }
    if (g_sim.leader >= 0) {
        dev_map((int)g_sim.pawn[g_sim.leader].tile % WORLD_W,
                (int)g_sim.pawn[g_sim.leader].tile / WORLD_W);
    }
}

/* THE FIRST SIP OF EACH DRAUGHT, whoever takes it. `leader: DRINK` is the
 * player's own press; a soak asking "did anyone drink" needs the colonists
 * too, and nothing else says when they do. */
static uint8_t g_dev_drinking[SIM_MAX_PAWNS];

static void dev_drinks(void)
{
    int p;

    for (p = 0; p < g_sim.pawn_n; ++p) {
        const pawn_t *pw  = &g_sim.pawn[p];
        uint8_t       now = ((pw->alive != 0u) &&
                             (pw->need_act == (uint8_t)NEED_ACT_DRINK) &&
                             (pw->tile == pw->need_tile)) ? 1u : 0u;

        if ((now != 0u) && (g_dev_drinking[p] == 0u)) {
            (void)printf("dev: drink pawn %d tick %u\n", p, (unsigned)g_sim.tick);
        }
        g_dev_drinking[p] = now;
    }
}

/* The site's climate, once: whether cold can kill here at all is the site's
 * business, and a soak asserting "nobody dies of cold on a warm island" has
 * to know which island it is on. */
static void dev_site(void)
{
    (void)printf("dev: site temp %u ceil %d climate %s\n",
                 (unsigned)g_world.site.temperature, SIM_COLD_SITE_T,
                 site_climate_name(site_climate_region(&g_world.site)));
}

/* The headless pipe (plat_headless.c --pipe) asks for the end block at any
 * frame: it is what a harness driving one live run reads between inputs. */
void tw_dev_report(void);
void tw_dev_report(void)
{
    dev_where_end();
}

/* CAMP SITES, OFF THE WHOLE ISLAND. A harness that picked its site off the
 * printed map picked from whatever window the camera happened to show, so
 * where the colony settled turned on where the leader had wandered. These
 * are the nearest sites to the landing that the game accepts now, whose
 * nine tiles no spring tide reaches, with open ground two rows below for the
 * stockpile -- one line each, nearest first. */
#define DEV_CAMP_SITES 20

static void dev_campsites(int lc, int lr, const char *tag)
{
    int site[DEV_CAMP_SITES];
    int dist[DEV_CAMP_SITES];
    int n = 0;
    int t;
    int k;

    for (t = 0; t < WORLD_CELLS; ++t) {
        int c  = t % WORLD_W;
        int r  = t / WORLD_W;
        int d  = abs(c - lc) + abs(r - lr);
        int ok = 1;
        int dc;
        int dr;
        int below;

        if ((n == DEV_CAMP_SITES) && (d >= dist[n - 1])) { continue; }
        if ((r + 2) >= WORLD_H) { continue; }
        if (sim_camp_check(&g_sim, &g_world, (int32_t)t) != CAMP_OK) { continue; }
        for (dr = -1; (dr <= 1) && (ok != 0); ++dr) {
            for (dc = -1; dc <= 1; ++dc) {
                if (sim_spring_reaches(&g_world, (int32_t)world_idx(c + dc, r + dr))) { ok = 0; }
            }
        }
        below = world_idx(c, r + 2);
        if ((g_world.kind[below] == (uint8_t)K_WALL) ||
            (g_world.kind[below] == (uint8_t)K_VEIN) ||
            (g_world.kind[below] == (uint8_t)K_SEA)) { ok = 0; }
        if (ok == 0) { continue; }
        k = (n < DEV_CAMP_SITES) ? n++ : (n - 1);
        while ((k > 0) && (dist[k - 1] > d)) {
            site[k] = site[k - 1];
            dist[k] = dist[k - 1];
            k--;
        }
        site[k] = t;
        dist[k] = d;
    }
    for (k = 0; k < n; ++k) {
        (void)printf("dev: %s %d,%d dist %d\n", tag, site[k] % WORLD_W,
                     site[k] / WORLD_W, dist[k]);
    }
}

/* AND AGAIN WHEN BUILD CAMP IS FIRST OFFERED, and whenever the
 * colony's safe band moves before a camp is begun: the sites at the landing
 * were judged before the colony had watched any water, and the menu now asks
 * its mark. Nearest the fire (else the leader), headed by its tick. */
static void dev_gate(void)
{
    static int     s_open;
    static uint8_t s_band;
    uint8_t        band;
    int32_t        at;

    if ((g_sim.camp.state != (uint8_t)CAMP_NONE) || !sim_camp_gate_open(&g_sim)) { return; }
    band = sim_safe_band(&g_sim);
    if ((s_open != 0) && (band == s_band)) { return; }
    s_open = 1;
    s_band = band;
    (void)printf("dev: gate open tick %u safe %u\n", (unsigned)g_sim.tick, (unsigned)band);
    at = sim_fire_tile(&g_sim);
    if ((at < 0) && (g_sim.leader >= 0)) { at = g_sim.pawn[g_sim.leader].tile; }
    if (at >= 0) { dev_campsites((int)at % WORLD_W, (int)at / WORLD_W, "gatesite"); }
}

/* --dev-reveal: WRITE THE WHOLE ISLAND INTO THE RECORD, so a headless shot
 * can look at ground nobody has walked yet -- a low shore under the fog. A
 * dev aid only: it changes what the colony knows, so never in a played run. */
static void dev_reveal(void)
{
    int t;

    for (t = 0; t < WORLD_CELLS; ++t) {
        vis_record(g_world.vis, t, 0);
        vis_remember(g_world.vis, t, world_cell_now(&g_world, t));
    }
}

/* --dev-fullmap: the whole island as worldgen made it, on stdout, once. The
 * printed map around the leader (dev_map) shows what the water is doing and
 * stops at DEV_MAP_R; a harness planning a trip to the flats needs the ground
 * itself, including beds the tide is standing on. One line per row:
 *   fullmap: RRR <WORLD_W characters>
 * Bands print as their digit (8+ as '.'), so height reads off it too. */
static void dev_fullmap(void)
{
    int r;

    (void)printf("fullmap: %d x %d  # rock  v clay bed  ~ sea  T tree  t tussock"
                 "  r reeds  c cockles  s samphire  0-7 band  . band 8+\n",
                 WORLD_W, WORLD_H);
    for (r = 0; r < WORLD_H; ++r) {
        char line[WORLD_W + 1];
        int  c;

        for (c = 0; c < WORLD_W; ++c) {
            int  t = world_idx(c, r);
            int  b = (int)world_band(&g_world, t);
            char ch;

            switch ((int)g_world.kind[t]) {
            case K_WALL: ch = '#'; break;
            case K_VEIN: ch = 'v'; break;
            case K_SEA:  ch = '~'; break;
            default:
                ch = (b < 8) ? (char)('0' + b) : '.';
                if (g_world.prop[t] == (uint8_t)PROP_TREE)     { ch = 'T'; }
                if (g_world.prop[t] == (uint8_t)PROP_TUSSOCK)  { ch = 't'; }
                if (g_world.prop[t] == (uint8_t)PROP_REEDS)    { ch = 'r'; }
                if (g_world.prop[t] == (uint8_t)PROP_COCKLES)  { ch = 'c'; }
                if (g_world.prop[t] == (uint8_t)PROP_SAMPHIRE) { ch = 's'; }
                break;
            }
            line[c] = ch;
        }
        line[WORLD_W] = '\0';
        (void)printf("fullmap: %3d %s\n", r, line);
    }
}

static void dev_where(void)
{
    int lc;
    int lr;
    int p;

    if (g_sim.pawn_n <= 0) { return; }
    lc = (int)g_sim.pawn[0].tile % WORLD_W;
    lr = (int)g_sim.pawn[0].tile / WORLD_W;
    (void)printf("dev: leader 0 at %d,%d\n", lc, lr);
    for (p = 1; p < g_sim.pawn_n; ++p) {
        (void)printf("dev: stranger %d at %d,%d\n", p,
                     (int)g_sim.pawn[p].tile % WORLD_W,
                     (int)g_sim.pawn[p].tile / WORLD_W);
    }
    dev_nearest("trees", lc, lr, 1);
    dev_nearest("rock", lc, lr, 0);
    dev_campsites(lc, lr, "campsite");
    dev_site();
    dev_map(lc, lr);
}

/* Non-interactive modes. Returns -1 when the game should run. */
/* `--chart-check [N]`: THE CHART SAYS WHAT THE WORLD SAYS, over N worlds.
 *
 * WHY IT IS A CLI MODE AND NOT A UNIT TEST. `wmap_world_t` is a screen's
 * record and lives behind `platform.h`, which the isolated build TRAPS -- the
 * tests link only `src/core`, `src/sim` and `src/chronicle`, so a test cannot
 * see the chart at all. Building the projection inside the sim to make it
 * testable would put a drawing's data model in the simulation, which is the
 * coupling the trap exists to prevent. So the check runs in the GAME binary,
 * the way `--simhash` does, and `make check` runs it.
 *
 * IT COMPARES EVERY FIELD THE CHART CAN DRAW, not a hash: a hash would say
 * "the chart differs" without saying which reading is wrong, and the whole
 * risk here is a projection that quietly invents one number. */
static int chart_check(int argc, char **argv);

static overworld_t  g_cc_world;
static wmap_world_t g_cc_chart;

/* `wmap_learn` is the colony's OWN naming pass, and until now `chart-check`
 * never called it: every assertion above is about `wmap_fill`'s landing
 * chart, a different function that happens to share the naming rule. A
 * regression in `wmap_learn` specifically would pass every check above and
 * still ship.
 *
 * So this builds a real colony, the way `world_start` does (`world_init`,
 * `world_set_site`, `worldgen_build`, `conn_rebuild`), landed on the same
 * `home` the generator already chose, and reads `wmap_learn`'s own output
 * back. No sim ticks run and nothing touches `chron_path` or disk: the
 * assertion is about tick 0, where `overworld_quality_from`'s proximity check
 * already puts nearby islands at SKETCHED with nobody having walked anywhere
 * -- exactly the state a naming rule keyed off SKETCHED instead of CHARTED
 * would wrongly name. */
static int chart_check_learn(const overworld_t *o, uint32_t seed)
{
    site_check_t rc;
    int          bad = 0;
    int          i;

    arena_reset();
    if (!world_init(&g_world, seed)) {
        (void)printf("chart-check: seed %lu -- world_init failed, "
                     "wmap_learn not exercised\n", (unsigned long)seed);
        return 1;
    }
    g_world.over = *o;
    rc = world_set_site(&g_world, &o->site[o->home],
                        &o->region[o->place[o->home].region]);
    if (rc != SITE_OK) {
        (void)printf("chart-check: seed %lu -- home site refused (%s), "
                     "wmap_learn not exercised\n", (unsigned long)seed,
                     site_check_name(rc));
        return 1;
    }
    if (!conn_init()) {
        (void)printf("chart-check: seed %lu -- conn_init failed, "
                     "wmap_learn not exercised\n", (unsigned long)seed);
        return 1;
    }
    worldgen_build(&g_world);
    conn_rebuild(&g_world);
    /* No colonist has watched anything at tick 0, so a blank `g_sim` (never
     * `sim_init`'d for this seed) reads the tide as unlearned -- the honest
     * answer, and the one the naming assertion below does not depend on. */
    (void)memset(&g_sim, 0, sizeof g_sim);
    wmap_learn(&g_cc_chart, &g_world);

    /* The chart names nothing it has not earned, this time off `wmap_learn`'s
     * own output rather than `wmap_fill`'s: home is never named at tick 0
     * (nobody has raised `over.know[home]` to SKETCHED yet), and no other
     * island is named below CHARTED -- SKETCHED included. */
    if (g_cc_chart.islands[o->home].name[0] != '\0') {
        (void)printf("chart-check: seed %lu -- wmap_learn names the home "
                     "island at tick 0\n", (unsigned long)seed);
        bad = 1;
    }
    for (i = 0; i < g_cc_chart.n_islands; ++i) {
        if (i == (int)o->home) { continue; }
        if ((g_cc_chart.islands[i].know < (uint8_t)WMAP_CHARTED) &&
            (g_cc_chart.islands[i].name[0] != '\0')) {
            (void)printf("chart-check: seed %lu island %d -- wmap_learn "
                         "names it at know=%u, below CHARTED\n",
                         (unsigned long)seed, i,
                         (unsigned)g_cc_chart.islands[i].know);
            bad = 1;
        }
    }
    return bad;
}

static int chart_check_one(uint32_t seed, int reveal)
{
    const overworld_t *o = &g_cc_world;
    int bad = 0;
    int i;

    overworld_generate(&g_cc_world, seed);
    wmap_fill(&g_cc_chart, o, reveal);
    if ((g_cc_chart.n_islands != (int)o->site_n) ||
        (g_cc_chart.n_seas != (int)o->region_n) ||
        (g_cc_chart.seed != o->seed)) {
        (void)printf("chart-check: seed %lu -- the chart holds a different "
                     "world (%d/%d islands, %d/%d seas)\n",
                     (unsigned long)seed, g_cc_chart.n_islands, (int)o->site_n,
                     g_cc_chart.n_seas, (int)o->region_n);
        return 1;
    }
    for (i = 0; i < g_cc_chart.n_seas; ++i) {
        const wmap_sea_t *c = &g_cc_chart.seas[i];
        char              want[NAME_PLACE_MAX];

        name_sea(o->region[i].seed, want, sizeof want);
        if ((c->range_cm != (uint16_t)(o->region[i].tide_range_m * 100u)) ||
            (c->regime != o->region[i].tide_type) ||
            (c->x != (int16_t)o->region_x[i]) || (c->y != (int16_t)o->region_y[i]) ||
            (strcmp(c->name, want) != 0)) {
            (void)printf("chart-check: seed %lu sea %d disagrees with the "
                         "record\n", (unsigned long)seed, i);
            bad = 1;
        }
    }
    for (i = 0; i < g_cc_chart.n_islands; ++i) {
        const wmap_island_t *c = &g_cc_chart.islands[i];
        const site_t        *s = &o->site[i];
        uint8_t              know = (reveal != 0) ? (uint8_t)WMAP_CHARTED : o->know[i];

        if ((c->x != (int16_t)o->place[i].x) || (c->y != (int16_t)o->place[i].y) ||
            (c->radius != o->place[i].radius) || (c->sea != o->place[i].region) ||
            (c->shape_seed != s->seed) || (c->know != know) ||
            (c->resources != worldgen_resources(s)) ||
            (c->home != ((i == (int)o->home) ? 1u : 0u))) {
            (void)printf("chart-check: seed %lu island %d disagrees with the "
                         "record\n", (unsigned long)seed, i);
            bad = 1;
        }
        /* AND THE CHART SAYS NOTHING IT HAS NOT EARNED.
         * A name and charted water are BOTH earned at `CHARTED` -- "we have
         * been there". Below that the chart may draw a shape and must not put
         * a word on it: the name comes from the seed, and nobody has told the
         * colony anything. */
        if (know < (uint8_t)WMAP_CHARTED) {
            if ((c->name[0] != '\0') || (c->charted_r != 0u)) {
                (void)printf("chart-check: seed %lu island %d has not been "
                             "reached and the chart names it\n",
                             (unsigned long)seed, i);
                bad = 1;
            }
        } else {
            char want[NAME_PLACE_MAX];

            name_island(s->seed, want, sizeof want);
            if (strcmp(c->name, want) != 0) {
                (void)printf("chart-check: seed %lu island %d is walked and "
                             "unnamed\n", (unsigned long)seed, i);
                bad = 1;
            }
            if (c->charted_r == 0u) {
                (void)printf("chart-check: seed %lu island %d has water it has "
                             "not sounded\n", (unsigned long)seed, i);
                bad = 1;
            }
        }
        /* THE ASSERTION THE OLD CHART FAILED: the
         * island the colony woke on is NOT charted on a run's chart. */
        if ((reveal == 0) && (c->home != 0u) && (know == (uint8_t)WMAP_CHARTED)) {
            (void)printf("chart-check: seed %lu charts the home island at "
                         "tick 0\n", (unsigned long)seed);
            bad = 1;
        }
    }
    /* Only when there is a colony to have one: `reveal` non-zero is the
     * landing chart, before anybody has woken, and `wmap_learn`'s own
     * contract (worldmap.h) says not to call it there. */
    if (reveal == 0) {
        if (chart_check_learn(o, seed) != 0) { bad = 1; }
        /* `chart_check_learn` rebuilds `g_cc_world` into a real `world_t` and
         * `overworld_generate` writes through the same pointer `o` aliases,
         * so the next seed's `wmap_fill`/`chart_check_one` call regenerates
         * it fresh regardless -- nothing here needs to be undone. */
    }
    return bad;
}

static int chart_check(int argc, char **argv)
{
    long n = (argc > 2) ? strtol(argv[2], NULL, 10) : 10L;
    long k;
    int  bad = 0;
    int  sighted = 0;
    int  named = 0;

    if ((n <= 0L) || (n > 200L)) { n = 10L; }
    for (k = 0; k < n; ++k) {
        uint32_t seed = (uint32_t)(k + 1L) * 7919u;
        int      i;

        if (chart_check_one(seed, 0) != 0) { bad = 1; }
        for (i = 0; i < g_cc_chart.n_islands; ++i) {
            if (g_cc_chart.islands[i].know == (uint8_t)WMAP_GLIMPSED) { sighted++; }
            /* THE RUN CHART MUST NAME NOTHING. This used to be the
             * positive count; it is the assertion now, and the names are
             * counted on the landing pass below. */
            if (g_cc_chart.islands[i].name[0] != '\0') {
                (void)printf("chart-check: seed %lu island %d is named on a "
                             "run's own chart\n", (unsigned long)seed, i);
                bad = 1;
            }
        }
        if (chart_check_one(seed, 1) != 0) { bad = 1; }
        for (i = 0; i < g_cc_chart.n_islands; ++i) {
            if (g_cc_chart.islands[i].name[0] != '\0') { named++; }
        }
    }
    /* THE NEGATIVE CONTROL. Every assertion above passes trivially on a chart
     * that is entirely UNKNOWN, because an unknown island has nothing to
     * disagree about -- so the run must have drawn both states: shapes the
     * colony has only sighted, and the landing chart's fully charted world. */
    if ((bad == 0) && ((sighted == 0) || (named == 0))) {
        (void)printf("chart-check: %ld worlds and nothing was %s -- the "
                     "assertions were never reached\n", n,
                     (sighted == 0) ? "sighted" : "named");
        bad = 1;
    }
    (void)printf("chart-check: %ld worlds, %d sighted and %d named on the "
                 "landing chart -- %s\n", n, sighted, named,
                 (bad == 0) ? "the chart matches the world" : "FAILED");
    return bad;
}

static int cli_mode(int argc, char **argv)
{
    if (argc <= 1) { return -1; }
    if (strcmp(argv[1], "--smoke") == 0) {
        (void)printf("notice %s: smoke OK\n", TW_PRODUCT_VERSION);
        return 0;
    }
    if (strcmp(argv[1], "--simhash") == 0) {
        long ticks = (argc > 2) ? strtol(argv[2], NULL, 10) : 4000L;

        if ((ticks <= 0L) || (ticks >= 1000000L)) { ticks = 4000L; }
        scenario_print_hashes((int)ticks);
        return 0;
    }
    if (strcmp(argv[1], "--chart-check") == 0) { return chart_check(argc, argv); }
    if (strcmp(argv[1], "--audiotest") == 0) { return audio_selftest(); }
    if (strcmp(argv[1], "--bench") == 0) { return bench(argc, argv); }
    if (strcmp(argv[1], "--dump-deeds") == 0) { return dump_deeds(); }
    return -1;
}

/* `--dump-deeds`: the deed registry, read off `DEEDS[]` itself, so
 * a tool that enumerates deed kinds (tools/rarity.py) never carries its own
 * copy of the list. One line per deed; adding a table entry in deed.c is the
 * only change a new deed needs. */
static int dump_deeds(void)
{
    int i;

    for (i = 0; i < DEED_N; ++i) {
        (void)printf("deedlist: %s has_target %u\n", DEEDS[i].name,
                     (unsigned)DEEDS[i].has_target);
    }
    return 0;
}

/* --bench [N]: the draw cost, on the wall clock, whatever the backend's
 * clock does. Seed 1234 with the whole island revealed and everyone joined
 * (the most there is to draw), the leader walking a square at 16x so the
 * tide and the colony move: N frames far, then N near, every one a full
 * redraw and a present. Prints mean and max per zoom. */
#define BENCH_WALK_FRAMES 90   /* frames per side of the walked square */

static uint64_t bench_us(void)
{
    struct timespec ts;

    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return ((uint64_t)ts.tv_sec * 1000000u) + ((uint64_t)ts.tv_nsec / 1000u);
}

static int world_start(uint32_t seed, int home);

static void bench_zoom(fb_t *fb, const cursor_t *cur, int scale, long frames)
{
    static const uint8_t WALK[4] = { SIM_DIR_RIGHT, SIM_DIR_DOWN, SIM_DIR_LEFT, SIM_DIR_UP };
    work_t draw    = { 0u, 0u, 0u, 0u, 0L };
    work_t present = { 0u, 0u, 0u, 0u, 0L };
    work_t batch   = { 0u, 0u, 0u, 0u, 0L };
    sim_profile_t prof;
    long   f;
    uint64_t t0;

    (void)memset(&prof, 0, sizeof prof);
    g_scale = scale;
    camera_centre_leader();
    tiles_cache_stats_reset();
    for (f = 0; f < frames; ++f) {
        if ((f % 3L) == 0L) {   /* 20 ticks/s against 60 Hz */
            int k;

            t0 = bench_us();
            for (k = 0; k < g_speed; ++k) {
                sim_leader_buttons(&g_sim, WALK[(f / BENCH_WALK_FRAMES) % 4L]);
                sim_tick(&g_sim, &g_world, &prof);
            }
            work_add(&batch, (uint32_t)(bench_us() - t0));
        }
        g_now_ms += 16u;
        camera_to_leader();
        t0 = bench_us();
        draw_current_screen(fb, cur);
        alerts_draw(fb);
        work_add(&draw, (uint32_t)(bench_us() - t0));
        tw_present(NULL, 0);
        work_add(&present, plat_present_work_us());
    }
    (void)printf("bench: %s (%2d px cells)  draw us mean %u max %u  "
                 "present work us mean %u max %u  16x sim batch us mean %u max %u"
                 "  (%ld frames)\n",
                 (scale == ZOOM_FAR) ? "far " : "near", TILE_W * scale,
                 (uint32_t)(draw.sum_us / (uint64_t)draw.n), draw.max_us,
                 (uint32_t)(present.sum_us / (uint64_t)present.n), present.max_us,
                 (uint32_t)(batch.sum_us / (uint64_t)batch.n), batch.max_us,
                 frames);
    /* AND THE CACHE, AT THIS ZOOM, because the night ramp's only real
     * cost is here and it is invisible in a picture. */
    {
        unsigned long hits = 0uL;
        unsigned long miss = 0uL;

        tiles_cache_stats(&hits, &miss);
        (void)printf("bench: %s sprite cache %lu hits %lu misses (%lu%% hit), "
                     "night level %u\n",
                     (scale == ZOOM_FAR) ? "far " : "near", hits, miss,
                     ((hits + miss) > 0uL) ? ((hits * 100uL) / (hits + miss)) : 0uL,
                     sim_dark_at(&g_sim, &g_world, -1));
    }
}

static int parse_seed(int argc, char **argv, uint32_t *seed);
static int parse_dev_island(int argc, char **argv);

static int bench(int argc, char **argv)
{
    uint32_t seed   = 1234u;
    long     frames = 600L;
    cursor_t cur    = { WORLD_W / 2, WORLD_H / 2, { { 0, 0, 0, 0 }, { 0, 0, 0, 0 } },
                        0, 0, 0, 0u, 0L, 0u };
    int      i;

    long     at     = 0L;

    for (i = 1; i + 1 < argc; ++i) {
        if (strcmp(argv[i], "--bench") == 0) {
            long v = strtol(argv[i + 1], NULL, 10);

            if ((v > 0L) && (v <= 100000L)) { frames = v; }
        }
        /* `--bench-at TICK` RUNS THE CLOCK FORWARD FIRST, so the two
         * zoom passes can be measured at the same hour of the same day. Night
         * is what the cache question is about and the bench started at dawn. */
        if (strcmp(argv[i], "--bench-at") == 0) {
            long v = strtol(argv[i + 1], NULL, 10);

            if ((v >= 0L) && (v <= 1000000L)) { at = v; }
        }
    }
    if (draw_weather_args(argc, argv) == 0) { return 1; }
    plat_dir_assets();
    if (world_art_load() == 0) { return 1; }
    plat_dir_saves();
    plat_args(argc, argv);
    if (!plat_init()) { return 1; }
    /* THE BENCH TAKES `--seed` AND `--island` NOW, and that is not a
     * convenience. "Does night darken THIS island" is a question about a SITE,
     * and a bench pinned to seed 1234 could not be asked it. With `--bench-at`
     * it draws any island at any hour, which is the only way to compare two
     * seeds at the SAME hour -- a playtest screenshot is taken at a FRAME, and
     * two runs at one frame are at different ticks. */
    if (parse_seed(argc, argv, &seed) < 0) { plat_shutdown(); return 1; }
    if (world_start(seed, parse_dev_island(argc, argv)) == 0) {
        plat_shutdown();
        return 1;
    }
    sim_join_all(&g_sim);
    sim_set_leader(&g_sim, 0);
    /* THE BENCH WANTS THE WHOLE MAP DRAWN, and under per-colonist
     * knowledge the only ownerless knowledge there is is the RECORD. So the
     * bench writes the map down rather than pretending thirty-two people have
     * walked it. */
    vis_record(g_world.vis, world_idx(WORLD_W / 2, WORLD_H / 2), WORLD_W);
    world_refresh_memory(&g_world);
    /* `--bench-signs`: a storm two days off, so the swell and the sky's
     * window are in the measure. */
    if (has_flag(argc, argv, "--bench-signs") != 0) {
        g_world.tide.surge_cycle = g_world.tide.cycle + 3u;
        g_world.tide.surge_high  = (uint8_t)(g_world.site.tide_bands + SIM_SURGE_BANDS);
    }
    g_mode  = MODE_MAP;
    g_speed = 16;
    g_now_ms = 1000u;
    if (at > 0L) {
        sim_profile_t warm;
        long          k;

        (void)memset(&warm, 0, sizeof warm);
        for (k = 0L; (k < at) && (g_sim.tick < (uint32_t)at); ++k) {
            sim_tick(&g_sim, &g_world, &warm);
        }
        (void)printf("bench: wound on to tick %u (day tick %u)\n",
                     (unsigned)g_sim.tick, (unsigned)sim_day_tick(&g_sim));
    }
    bench_zoom(plat_framebuffer(), &cur, ZOOM_FAR, frames);
    bench_zoom(plat_framebuffer(), &cur, ZOOM_NEAR, frames);
    plat_shutdown();
    return 0;
}

/* --debug-card ENDURE|FALL_ALL|FALL_NEED|FALL_LEADER opens that card over the first
 * frame of play instead of the waking card, for screenshots; SHOUT puts a
 * critical shout on the message line instead. -1 if absent. */
static int parse_debug_card(int argc, char **argv)
{
    int i;

    for (i = 1; i + 1 < argc; ++i) {
        if (strcmp(argv[i], "--debug-card") == 0) {
            if (strcmp(argv[i + 1], "ENDURE") == 0)      { return CARD_ENDURE; }
            if (strcmp(argv[i + 1], "STORM_HELD") == 0)  { return CARD_STORM_HELD; }
            if (strcmp(argv[i + 1], "STORM_OUT") == 0)   { return CARD_STORM_OUT; }
            if (strcmp(argv[i + 1], "THE_END") == 0)     { return CARD_THE_END; }
            if (strcmp(argv[i + 1], "COMPANION") == 0)   { return CARD_COMPANION_SOME; }
            if (strcmp(argv[i + 1], "STORM_NONE") == 0)  { return CARD_STORM_NONE; }
            if (strcmp(argv[i + 1], "FALL_ALL") == 0)    { return CARD_FALL_ALL; }
            if (strcmp(argv[i + 1], "FALL_LEADER") == 0) { return CARD_FALL_LEADER; }
            if (strcmp(argv[i + 1], "FALL_NEED") == 0)   { return CARD_FALL_NEED; }
            if (strcmp(argv[i + 1], "SHOUT") == 0)       { return UI_DEBUG_SHOUT; }
        }
    }
    return -1;
}

/* --debug-map [START|KNOWN]: open the chart on the placeholder archipelago
 * instead of playing. Returns the knowledge preset, or -1 if absent. */
static int parse_debug_map(int argc, char **argv)
{
    int i;

    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--debug-map") != 0) { continue; }
        if (((i + 1) < argc) && (strcmp(argv[i + 1], "KNOWN") == 0)) { return 1; }
        return 0;
    }
    return -1;
}

/* --seed N. Returns 1 and sets *seed when given. */
static int parse_seed(int argc, char **argv, uint32_t *seed)
{
    int i;

    for (i = 1; i + 1 < argc; ++i) {
        if (strcmp(argv[i], "--seed") == 0) {
            char         *end = NULL;
            unsigned long v   = strtoul(argv[i + 1], &end, 10);

            if ((end != argv[i + 1]) && (*end == '\0') && (v > 0UL) &&
                (v <= 0xFFFFFFFFUL)) {
                *seed = (uint32_t)v;
                return 1;
            }
            (void)printf("--seed: expected a number from 1 to 4294967295\n");
            return -1;
        }
    }
    return 0;
}

/* `--island N`: the index of the island to land on, or -1 for the drop. */
static int parse_dev_island(int argc, char **argv)
{
    int i;

    for (i = 1; i + 1 < argc; ++i) {
        if (strcmp(argv[i], "--island") == 0) {
            long v = strtol(argv[i + 1], NULL, 10);

            if ((v >= 0L) && (v < (long)OVERWORLD_SITES_MAX)) { return (int)v; }
        }
    }
    return -1;
}

static int has_flag(int argc, char **argv, const char *flag)
{
    int i;

    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], flag) == 0) { return 1; }
    }
    return 0;
}

/* The argument after `flag`, or NULL. */
static const char *flag_value(int argc, char **argv, const char *flag)
{
    int i;

    for (i = 1; i < (argc - 1); ++i) {
        if (strcmp(argv[i], flag) == 0) { return argv[i + 1]; }
    }
    return NULL;
}

int main(int argc, char **argv)
{
    uint32_t seed = 0u;
    uint32_t held;
    int      have_seed;
    int      debug_card = parse_debug_card(argc, argv);
    int      debug_map  = parse_debug_map(argc, argv);
    int      dev_island = parse_dev_island(argc, argv);
    const char *drown_at = flag_value(argc, argv, "--dev-drown");

    (void)setvbuf(stdout, NULL, _IONBF, 0);
    {
        int handled = cli_mode(argc, argv);

        if (handled >= 0) { return handled; }
    }
    have_seed = parse_seed(argc, argv, &seed);
    if (have_seed < 0) { return 1; }
    if (alerts_inject_args(argc, argv) == 0) { return 1; }
    if (draw_weather_args(argc, argv) == 0) { return 1; }
    plat_dir_assets();
    if (world_art_load() == 0) { return 1; }
    plat_dir_saves();

    plat_args(argc, argv);
    if (!plat_init()) { return 1; }
    alerts_audio_start(has_flag(argc, argv, "--mixcheck"));
    settings_load();
    alerts_roar_log(has_flag(argc, argv, "--roar-log"));
    alerts_events_log(has_flag(argc, argv, "--events"));
    /* NO KEY REACHES 16x: this is the only way in, for the harness's
     * fast waits. */
    if (has_flag(argc, argv, "--dev-fast-forward") != 0) { g_speed_max = 16; }
    /* The replays and the shots are instruments, not first-time players. */
    if (has_flag(argc, argv, "--dev-uncapped") != 0)     { g_speed_uncapped = 1; }
    for (;;) {
        int choice = TITLE_NONE;
        int card;

        /* `--island N` LANDS ON A NAMED ISLAND, AND IT IS A DEV AID WITH A
         * MEASUREMENT BEHIND IT. The default drop prefers an ordinary coast,
         * so every headless run lands on the same KIND of place and
         * the playtests could only ever exercise that kind. The playability
         * floor is a claim about EVERY island the chart offers, and a claim
         * about every island needs a way to play the awkward ones. */
        int home = dev_island;

        held = title_screen(&seed, have_seed, &choice);
        if ((held == 0xFFFFFFFFu) || (choice == TITLE_QUIT)) { break; }
        (void)printf("seed %u\n", (unsigned)seed);
        /* THE TOGGLE. The world is rolled from the seed either way; the
         * only difference is whether the player sees it before landing. */
        if (choice == TITLE_CHOOSE) {
            home = choose_landing(roll_world(seed));
            if (plat_quit_requested()) { break; }
            /* B is back to the title: nothing has been touched yet. */
            if (home < 0) { continue; }
        }
        if (world_start(seed, home) == 0) {
            alerts_audio_stop();
            plat_shutdown();
            return 1;
        }
        /* The waking card is picked by the seed, so a seed always wakes the
         * same way. */
        card = TXT_WAKING[seed % (uint32_t)TXT_WAKING_N];
        if (choice == TITLE_CONTINUE) {
            save_result_t r = save_read(&g_world, &g_sim, SAVE_PATH, &g_generation);

            (void)printf("continue: %s\n", save_strerror(r));
            if (r != SAVE_OK) { title_say("THAT GAME WON'T LOAD HERE."); continue; }
            if (!chron_adopt(CHRON_PATH)) { (void)printf("continue: no chronicle to go on with\n"); }
            conn_rebuild(&g_world);
            firstday_resume();
            seed = g_world.over.seed;   /* the title rolled another for NEW */
            card = -1;
        }
        if (debug_card != -1) { card = debug_card; }
        g_dev_drown = (drown_at != NULL) ? strtol(drown_at, NULL, 10) : -1L;
        {
            const char *wr = flag_value(argc, argv, "--dev-wreck");

            g_dev_wreck = (wr != NULL) ? strtol(wr, NULL, 10) : -1L;
        }
        g_dev_where = has_flag(argc, argv, "--dev-where");
        g_dev_near  = has_flag(argc, argv, "--dev-near");
        g_dev_hud   = has_flag(argc, argv, "--dev-hud");
        g_dev_keys  = has_flag(argc, argv, "--dev-keys");
        {
            const char *fw = flag_value(argc, argv, "--dev-follow");

            g_dev_follow = (fw != NULL) ? atoi(fw) : -1;
        }
        if (g_dev_where != 0) { dev_where(); }
        if (has_flag(argc, argv, "--dev-fullmap") != 0) { dev_fullmap(); }
        if (has_flag(argc, argv, "--dev-reveal") != 0)  { dev_reveal(); }
        {
            const char *look = flag_value(argc, argv, "--dev-look");
            int         lc   = -1;
            int         lr   = -1;

            if ((look != NULL) && (sscanf(look, "%d,%d", &lc, &lr) == 2) &&
                (lc >= 0) && (lr >= 0) && (lc < WORLD_W) && (lr < WORLD_H)) {
                g_dev_look = world_idx(lc, lr);
            }
        }
        ui_set_seed(seed);
        if (debug_map >= 0) {
            /* START is the first morning, as the run has it; KNOWN reveals the
             * whole world, which is the chart the landing choice shows. */
            wmap_fill(&g_debug_world, &g_world.over, debug_map);
            if (debug_map == 0) { wmap_learn(&g_debug_world, &g_world); }
            g_debug_map_open = 1;
            card = -1;
        }
        if (run(held, card) != RUN_TO_TITLE) { break; }
        (void)printf("run: back to the title\n");
        have_seed = 0;   /* a second NEW rolls a new island */
    }
    alerts_audio_stop();
    plat_shutdown();
    (void)printf("exit: quit\n");
    return 0;
}
