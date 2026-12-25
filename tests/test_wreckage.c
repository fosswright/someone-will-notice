/* WRECKAGE. The odds: none for two seasons after landing, then rising while
 * nothing comes, and rare. A wreck rolled at dawn waits at sea for the next
 * high tide, which leaves it at the strandline. A crashed ship rarely brings
 * someone alive. A piece is written in the chronicle when a colonist finds
 * it, and never goes into the stockpile. Saved, and an older save migrates. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "sim_slice.h"
#include "tide.h"
#include "world.h"
#include "worldgen.h"

#define CHRON "build/test_wreckage.chron"
#define SAV   "build/test_wreckage.sav"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

static world_t g_w;
static sim_t   g_s;

static void t_table(void)
{
    int k;

    check(SIM_WRECK_SOURCES[SIM_WRECK_SRC_SHIP].survivor == (uint8_t)SIM_ARRIVE_WRECK_SURVIVOR,
          "table: a crashed ship can bring the arrivals table's wreck survivor");
    check(SIM_WRECK_SOURCES[SIM_WRECK_SRC_COLONY].survivor == (uint8_t)SIM_ARRIVE_NONE,
          "table: an old colony brings nobody alive");
    check(SIM_ARRIVALS[SIM_ARRIVE_WRECK_SURVIVOR].where == (uint8_t)SIM_ARRIVE_AT_STRANDLINE,
          "table: the survivor comes at the strandline");
    for (k = 1; k < (int)SIM_WRECK_KIND_COUNT; ++k) {
        check(SIM_WRECK_KINDS[k].sources != 0u, "table: every kind has a source");
        check(SIM_WRECK_KINDS[k].weight != 0u, "table: every kind can come");
    }
    check((SIM_WRECK_KINDS[SIM_WRECK_BODY].sources & (1u << SIM_WRECK_SRC_SHIP)) != 0u,
          "table: a ship brings bodies");
}

static void t_odds(void)
{
    uint32_t d;
    uint32_t w;

    for (d = 0u; d < SIM_WRECK_QUIET_DAYS; ++d) {
        for (w = 0u; w < 200u; ++w) {
            check(sim_wreck_odds(d, w) == 0u, "odds: nothing soon after landing");
        }
    }
    for (w = 1u; w < 200u; ++w) {
        check(sim_wreck_odds(SIM_WRECK_QUIET_DAYS, w) >= sim_wreck_odds(SIM_WRECK_QUIET_DAYS, w - 1u),
              "odds: they grow while nothing comes");
    }
    check(sim_wreck_odds(SIM_WRECK_QUIET_DAYS, 1u) == SIM_WRECK_ODDS_STEP, "odds: one step a day");
    check(sim_wreck_odds(SIM_WRECK_QUIET_DAYS, 125u) == 1000u, "odds: certain by 125 days");
    check(sim_wreck_odds(SIM_WRECK_QUIET_DAYS, 124u) < 1000u, "odds: not before");
}

/* THE SCENARIO: the island's wreckage clock over ten years, for many
 * worlds, run as sim_wreck_tick runs it (one at sea lands the same day). */
#define YEARS 10u
static void t_schedule(void)
{
    uint32_t seed;
    uint32_t wrecks = 0u;
    uint32_t gaps = 0u;
    uint32_t gap_sum = 0u;
    uint32_t max_gap = 0u;
    uint32_t first_min = 0xFFFFFFFFu;
    uint32_t first_sum = 0u;
    uint32_t firsts = 0u;
    uint32_t by_src[SIM_WRECK_SRC_COUNT] = { 0u, 0u, 0u };
    uint32_t same = 0u;

    for (seed = 1u; seed <= 400u; ++seed) {
        uint32_t wait = 0u;
        uint32_t last = 0u;
        uint32_t day;
        int      any = 0;

        for (day = 1u; day < YEARS * SIM_YEAR_DAYS; ++day) {
            int src;
            int other;

            if (day < SIM_WRECK_QUIET_DAYS) {
                check(sim_wreck_roll(seed, 3u, day, 200u) == SIM_WRECK_SRC_NONE,
                      "schedule: none soon after landing, whatever the clock");
                continue;
            }
            wait++;
            src   = sim_wreck_roll(seed, 3u, day, wait);
            other = sim_wreck_roll(seed, 4u, day, wait);
            check(src == sim_wreck_roll(seed, 3u, day, wait), "schedule: the roll repeats");
            if ((src != SIM_WRECK_SRC_NONE) && (other != SIM_WRECK_SRC_NONE)) { same++; }
            if (src == SIM_WRECK_SRC_NONE) { continue; }
            by_src[src]++;
            wrecks++;
            if (!any) {
                if (day < first_min) { first_min = day; }
                first_sum += day;
                firsts++;
            } else {
                gaps++;
                gap_sum += day - last;
                if ((day - last) > max_gap) { max_gap = day - last; }
            }
            any  = 1;
            last = day;
            wait = 0u;
        }
    }
    (void)printf("wreckage: %u in %u island-years (%u.%02u a year), mean gap %u.%02u days, "
                 "longest %u, first on day %u at the earliest and %u on average, "
                 "colony %u ship %u\n",
                 wrecks, 400u * YEARS, wrecks / (400u * YEARS),
                 ((wrecks * 100u) / (400u * YEARS)) % 100u,
                 gap_sum / (gaps ? gaps : 1u), ((gap_sum * 100u) / (gaps ? gaps : 1u)) % 100u,
                 max_gap, first_min, first_sum / (firsts ? firsts : 1u),
                 by_src[SIM_WRECK_SRC_COLONY], by_src[SIM_WRECK_SRC_SHIP]);
    check(first_min >= SIM_WRECK_QUIET_DAYS, "schedule: never in the first two seasons");
    check(max_gap <= 125u, "schedule: the long wait ends");
    /* Rare: far rarer than new people (a season apart), about two a year. */
    check((gap_sum * 10u >= gaps * 100u) && (gap_sum * 10u <= gaps * 180u),
          "schedule: rare, 10-18 days between");
    check((by_src[SIM_WRECK_SRC_COLONY] > 0u) && (by_src[SIM_WRECK_SRC_SHIP] > 0u),
          "schedule: both sources come");
    check(same * 4u < wrecks, "schedule: another island's days are its own");
}

static void build(void)
{
    arena_reset();
    check(world_init(&g_w, 1234u), "build: world allocates");
    check(conn_init() && path_init() && chron_init(), "build: subsystems");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    (void)remove(CHRON);
    worldgen_build(&g_w);
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, CHRON), "build: sim_init");
    sim_set_leader(&g_s, 0);
}

static void tick(void)
{
    sim_profile_t prof;
    sim_event_t   e;

    (void)memset(&prof, 0, sizeof prof);
    sim_tick(&g_s, &g_w, &prof);
    while (sim_events_pop(&g_s.bus, &e)) { }
}

static int chron_count(uint8_t type)
{
    chron_cursor_t cur;
    chron_filter_t f;
    chron_event_t  ev;
    int            n = 0;

    (void)memset(&f, 0, sizeof f);
    f.type = type;
    if (!chron_cursor_open(&cur, CHRON, &f)) { return 0; }
    while (chron_cursor_next(&cur, &ev)) { n++; }
    chron_cursor_close(&cur);
    return n;
}

static int lying(void)
{
    int n = 0;
    int k;

    for (k = 0; k < SIM_WRECK_MAX; ++k) { if (g_s.wreck[k].state != 0u) { n++; } }
    return n;
}

/* The dawn roll sets a wreck at sea; nothing lands until a high tide turns. */
static void t_dawn(void)
{
    build();
    tick();
    g_s.tick       = (SIM_WRECK_QUIET_DAYS * SIM_DAY_TICKS) - 1u;
    g_s.wreck_wait = 124u;   /* 125 at this dawn: certain */
    tick();
    check(g_s.wreck_pending != 0u, "dawn: a certain clock sets a wreck at sea");
    check((g_s.wreck_wait == 0u) && (g_s.wreck_count == 1u), "dawn: the clock resets and counts");

    build();
    tick();
    g_s.tick       = (SIM_WRECK_QUIET_DAYS * SIM_DAY_TICKS) - SIM_DAY_TICKS - 1u;
    g_s.wreck_wait = 500u;
    tick();
    check(g_s.wreck_pending == 0u, "dawn: nothing in the quiet, however long the clock");
}

/* THE HIGH TIDE BRINGS IT IN: at the turn of the next high, at the line
 * the water reached, as the driftwood does. */
static void t_high_tide(void)
{
    rng_t    grade;
    int      n0;
    int      i;
    int      landed = 0;
    int      k;

    build();
    tick();
    n0     = g_s.pawn_n;
    grade  = g_s.grade_rng;
    g_s.wreck_pending = (uint8_t)SIM_WRECK_SRC_SHIP;
    for (i = 0; (i < (int)(2u * SIM_DAY_TICKS)) && !landed; ++i) {
        int8_t dir0 = g_w.tide.dir;

        tick();
        if (lying() == 0) {
            check(g_s.wreck_pending != 0u, "high tide: it waits at sea until it lands");
            continue;
        }
        landed = 1;
        check((dir0 > 0) && (g_w.tide.dir < 0), "high tide: it lands at the turn of a high");
        check(g_s.wreck_pending == 0u, "high tide: nothing left at sea");
        for (k = 0; k < SIM_WRECK_MAX; ++k) {
            const sim_wreck_piece_t *pc = &g_s.wreck[k];
            unsigned band;
            unsigned high = (unsigned)tide_high_waterline(&g_w);

            if (pc->state == 0u) { continue; }
            band = (unsigned)world_band(&g_w, (int)pc->tile);
            check((band >= high) && (band <= high + 2u), "high tide: at the strandline");
            check(band == high, "high tide: this island's line has open ground on it");
            check(pc->state == SIM_WRECK_LYING, "high tide: lying, not yet found");
            check(pc->source == (uint8_t)SIM_WRECK_SRC_SHIP, "high tide: from the ship");
            check(world_items_all(&g_w, (int)pc->tile) == 0u,
                  "high tide: a piece is not a pile of stock, nor on one");
            check(pc->land_tick == g_s.tick, "high tide: landed on this tick");
        }
    }
    check(landed, "high tide: a wreck at sea lands within two days");
    check(lying() >= 1 && lying() <= 3, "high tide: 1-3 pieces from a ship");
    check((grade.state == g_s.grade_rng.state) && (grade.inc == g_s.grade_rng.inc),
          "high tide: its own stream; the colony's draws do not move");
    check(g_s.pawn_n >= n0, "high tide: the roster only grows");
}

/* FOUND BY SIGHT, WRITTEN THEN, AND THE FIRE'S TOPIC. */
static void t_found(void)
{
    int k;
    int piece = -1;

    build();
    tick();
    g_s.wreck_pending = (uint8_t)SIM_WRECK_SRC_COLONY;
    g_s.tick = 5000u;
    sim_wreck_land(&g_s, &g_w);
    for (k = 0; k < SIM_WRECK_MAX; ++k) { if (g_s.wreck[k].state != 0u) { piece = k; break; } }
    check(piece >= 0, "found: an old colony's piece landed");
    if (piece < 0) { return; }
    check(sim_wreck_at(&g_s, g_s.wreck[piece].tile) == piece, "found: it is where it lies");
    check(sim_wreck_last_found(&g_s) < 0, "found: nothing yet for the fire");
    check(chron_count((uint8_t)EV_WRECKAGE) == 0, "chronicle: nothing before it is found");
    g_s.pawn[0].tile      = g_s.wreck[piece].tile + 1;
    g_s.pawn[0].prev_tile = g_s.pawn[0].tile;
    g_s.pawn[0].path.len  = 0;
    tick();
    check(g_s.wreck[piece].state == SIM_WRECK_FOUND, "found: the leader sees it");
    check(chron_count((uint8_t)EV_WRECKAGE) >= 1, "chronicle: written when found");
    check(sim_wreck_last_found(&g_s) >= 0, "found: the fire has a topic");
    k = chron_count((uint8_t)EV_WRECKAGE);
    check(k <= lying(), "chronicle: no more records than pieces");
    tick();
    tick();
    check(chron_count((uint8_t)EV_WRECKAGE) == k, "chronicle: once a piece");
}

/* RARELY ALIVE: a crashed ship, many times over, brings a survivor now and
 * then, at the line, as an unfound stranger; an old colony never does. */
static void t_survivor(void)
{
    int      t;
    int      ships = 0;
    int      alive = 0;
    int      p;

    build();
    tick();
    for (t = 1; t <= 150; ++t) {
        int n0 = g_s.pawn_n;

        g_s.tick = (uint32_t)(t * 97);
        g_s.wreck_pending = (uint8_t)SIM_WRECK_SRC_SHIP;
        sim_wreck_land(&g_s, &g_w);
        ships++;
        if (g_s.pawn_n > n0) {
            const pawn_t *pw = &g_s.pawn[n0];
            unsigned band = (unsigned)world_band(&g_w, (int)pw->tile);
            unsigned high = (unsigned)tide_high_waterline(&g_w);

            alive++;
            check(g_s.pawn_n == n0 + 1, "survivor: one at most");
            check(sim_pawn_arrival(&g_s, n0) == SIM_ARRIVE_WRECK_SURVIVOR, "survivor: marked so");
            check(sim_arrival_unlearned(&g_s, n0), "survivor: the colony does not know yet");
            check((pw->alive != 0u) && (pw->joined == 0u), "survivor: a living stranger");
            check((band >= high) && (band <= high + 2u), "survivor: wakes at the strandline");
        }
    }
    (void)printf("wreckage: %d of %d ship wrecks brought someone alive\n", alive, ships);
    check(alive > 0, "survivor: it happens");
    check(alive * 4 < ships, "survivor: rarely");

    build();
    tick();
    p = g_s.pawn_n;
    for (t = 1; t <= 60; ++t) {
        g_s.tick = (uint32_t)(t * 97);
        g_s.wreck_pending = (uint8_t)SIM_WRECK_SRC_COLONY;
        sim_wreck_land(&g_s, &g_w);
    }
    check(g_s.pawn_n == p, "survivor: an old colony brings nobody");
    check(lying() == SIM_WRECK_MAX, "slots: a long run keeps the newest pieces");
}

static void t_save(void)
{
    static uint8_t payload[SAVE_PAYLOAD_V38_MAX];
    sim_wreck_piece_t keep[SIM_WRECK_MAX];
    save_header_t  head;
    FILE          *fh;
    size_t         len;
    size_t         i;
    uint32_t       h = 2166136261u;

    build();
    tick();
    g_s.tick = 3u * SIM_WRECK_QUIET_DAYS * SIM_DAY_TICKS / 2u;
    g_s.wreck_pending = (uint8_t)SIM_WRECK_SRC_SHIP;
    sim_wreck_land(&g_s, &g_w);
    g_s.wreck[0].state      = (uint8_t)SIM_WRECK_FOUND;
    g_s.wreck[0].found_tick = g_s.tick;
    g_s.wreck_wait    = 11u;
    g_s.wreck_count   = 4u;
    g_s.wreck_pending = (uint8_t)SIM_WRECK_SRC_COLONY;
    (void)memcpy(keep, g_s.wreck, sizeof keep);
    check(save_write(&g_w, &g_s, SAV, 1u) == SAVE_OK, "save: written");
    (void)memset(g_s.wreck, 0, sizeof g_s.wreck);
    g_s.wreck_wait = 0u; g_s.wreck_count = 0u; g_s.wreck_pending = 0u;
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "save: read");
    check((g_s.wreck_wait == 11u) && (g_s.wreck_count == 4u) &&
          (g_s.wreck_pending == (uint8_t)SIM_WRECK_SRC_COLONY), "save: the clock comes back");
    check(memcmp(keep, g_s.wreck, sizeof keep) == 0, "save: the pieces come back as they lay");

    /* As schema 31 wrote it: no wreckage block. */
    fh = fopen(SAV, "rb");
    check(fh != NULL, "v31: reopened");
    if (fh == NULL) { return; }
    check(fread(&head, sizeof head, 1u, fh) == 1u, "v31: header");
    len = (size_t)head.payload_bytes;
    check((len <= sizeof payload) && (fread(payload, len, 1u, fh) == 1u), "v31: payload");
    (void)fclose(fh);
    len -= SAVE_WRECK_BYTES + SAVE_STORM_BYTES + SAVE_TALE_BYTES;
    for (i = 0u; i < len; ++i) { h ^= (uint32_t)payload[i]; h *= 16777619u; }
    head.save_schema   = 31u;
    head.payload_bytes = (uint32_t)len;
    head.checksum      = h;
    fh = fopen(SAV, "wb");
    check(fh != NULL, "v31: rewritten");
    if (fh == NULL) { return; }
    check((fwrite(&head, sizeof head, 1u, fh) == 1u) && (fwrite(payload, len, 1u, fh) == 1u),
          "v31: bytes");
    (void)fclose(fh);
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "v31: migrates and loads");
    check(g_s.wreck_wait == (uint16_t)((g_s.tick / SIM_DAY_TICKS) - SIM_WRECK_QUIET_DAYS + 1u),
          "v31: the clock since the quiet ended");
    check((g_s.wreck_count == 0u) && (g_s.wreck_pending == 0u), "v31: nothing has come");
    check(lying() == 0, "v31: nothing lies on the island");
    (void)remove(SAV);
}

int main(void)
{
    (void)printf("wreckage\n");
    t_table();
    t_odds();
    t_schedule();
    t_dawn();
    t_high_tide();
    t_found();
    t_survivor();
    t_save();
    (void)remove(CHRON);
    if (fails != 0) { (void)printf("wreckage: %d FAILED\n", fails); return 1; }
    (void)printf("wreckage: ok\n");
    return 0;
}
