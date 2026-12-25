/* THE STORM'S TIDE. The first is set down once the first spring tide has been
 * come through, far enough ahead to be read, in any season; the
 * water then really stands that high, once, and goes back; the colony keeps
 * its trust in the camp; and all of it survives a save. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "site.h"
#include "tide.h"
#include "world.h"
#include "worldgen.h"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

#define SAV "build/test_storm.sav"

static world_t g_w;
static sim_t   g_s;

static void climate_site(site_t *s, site_climate_region_t c)
{
    site_default(s);
    switch (c) {
    case SITE_CLIMATE_BOREAL:   s->temperature = 200u; break;
    case SITE_CLIMATE_TROPICAL: s->temperature = 800u; break;
    case SITE_CLIMATE_ARID:     s->precipitation = 100u; break;
    case SITE_CLIMATE_TEMPERATE:
    default: break;
    }
}

/* Puts the clocks at the high water of `cycle` on a run that began at tick 0
 * with cycle 0's low, without running the days between. */
static void at_high_of(uint32_t cycle, uint32_t start)
{
    uint32_t cyc = (uint32_t)g_w.site.cycle_ticks;
    uint32_t at  = (cycle * cyc) + site_half_ticks(&g_w.site);

    g_w.tide.cycle = cycle;
    g_w.tide.phase = site_half_ticks(&g_w.site);
    g_w.moon       = at % (uint32_t)WORLD_MOON_TICKS;
    g_s.tick       = at - start;
}

static void t_first(void)
{
    int      c;
    uint32_t start;
    int      night = 0;
    int      all   = 0;
    int      waited = 0;

    for (c = 0; c < (int)SITE_CLIMATE_COUNT; ++c) {
        for (start = 0u; start < 6210u; start += 345u) {
            uint32_t cyc;
            uint32_t from;

            for (cyc = 6210u; cyc <= 12420u; cyc += 6210u) {
                for (from = 3u; from < 40u; from += 4u) {
                    uint32_t left;
                    uint32_t at;

                    (void)memset(&g_w, 0, sizeof g_w);
                    (void)memset(&g_s, 0, sizeof g_s);
                    climate_site(&g_w.site, (site_climate_region_t)c);
                    g_w.site.cycle_ticks = (uint16_t)cyc;
                    g_s.year_day0 = sim_season_landing_day(&g_w.site);
                    at_high_of(from, start);

                    sim_storm_at_high(&g_s, &g_w);
                    if (g_s.tick < (SIM_STORM_ANYWAY_DAYS * SIM_DAY_TICKS)) {
                        check(sim_storm_ticks(&g_w) == SIM_STORM_NO_TICKS,
                              "first: none before the first spring tide is come through");
                    } else {
                        /* Nobody may dawdle for ever: late, it comes anyway. */
                        waited += (sim_storm_ticks(&g_w) != SIM_STORM_NO_TICKS) ? 1 : 0;
                    }
                    g_w.tide.surge_high  = 0u;
                    g_w.tide.surge_cycle = 0u;
                    g_s.goal = 1u;
                    sim_storm_at_high(&g_s, &g_w);
                    left = sim_storm_ticks(&g_w);
                    check(left != SIM_STORM_NO_TICKS, "first: it always comes");
                    if (left == SIM_STORM_NO_TICKS) { continue; }
                    check(left >= (SIM_STORM_SIGN_DAYS * SIM_DAY_TICKS),
                          "first: its signs have their days");
                    check(sim_storm_signs(&g_w) <= 1u, "first: no late sign on the day it is set");
                    at = g_s.tick + left;
                    check(left <= ((SIM_STORM_SIGN_DAYS + SIM_STORM_DARK_DAYS + 3u) * SIM_DAY_TICKS),
                          "first: soon after its signs, on every coast");
                    all++;
                    if ((at % SIM_DAY_TICKS) >= SIM_SUNSET_TICK) { night++; }
                    else { check(cyc == 12420u, "first: at night wherever there are two tides a day"); }
                    {
                        uint32_t was = g_w.tide.surge_cycle;

                        sim_storm_at_high(&g_s, &g_w);
                        check(g_w.tide.surge_cycle == was, "first: set down once");
                    }
                }
            }
        }
    }
    check(waited > 0, "first: a colony that never closes the chapter gets it too");
    (void)printf("    first storm: %d of %d at night\n", night, all);
}

static void t_signs(void)
{
    uint32_t left;

    (void)memset(&g_w, 0, sizeof g_w);
    site_default(&g_w.site);
    g_w.tide.surge_high = (uint8_t)(g_w.site.tide_bands + 1u);
    for (left = 1u; left < 60000u; left += 7u) {
        uint32_t cyc = (uint32_t)g_w.site.cycle_ticks;
        uint32_t end = (10u * cyc) + site_half_ticks(&g_w.site);
        unsigned want = (left > 36000u) ? 0u : ((left > 24000u) ? 1u : ((left > 12000u) ? 2u : 3u));

        g_w.tide.surge_cycle = 10u;
        g_w.tide.cycle = (end - left) / cyc;
        g_w.tide.phase = (end - left) % cyc;
        if (sim_storm_ticks(&g_w) != left) { check(0, "signs: the clock counts down to it"); return; }
        if (sim_storm_signs(&g_w) != want) { check(0, "signs: one more each day"); return; }
    }
    g_w.tide.cycle = 10u;
    g_w.tide.phase = site_half_ticks(&g_w.site);
    check(sim_storm_ticks(&g_w) == SIM_STORM_NO_TICKS, "signs: over once the high has passed");
    check(sim_storm_signs(&g_w) == 0u, "signs: none after it");
}

static void build(void)
{
    arena_reset();
    check(world_init(&g_w, 1234u), "build: world_init");
    check(conn_init() && path_init() && chron_init(), "build: subsystems");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_w);
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, NULL), "build: sim_init");
}

/* The water itself, run through the storm's cycle and the one after. */
static void t_water(void)
{
    uint8_t  top   = 0u;
    uint8_t  after = 0u;
    uint32_t want;

    build();
    want = g_w.tide.cycle + 2u;
    g_w.tide.surge_cycle = want;
    g_w.tide.surge_high  = (uint8_t)(g_w.site.tide_bands + 2u);
    while (g_w.tide.cycle < (want + 2u)) {
        uint8_t wl;

        (void)tide_tick(&g_w);
        wl = g_w.tide.waterline;
        if (g_w.tide.cycle == want) {
            if (wl > top) { top = wl; }
            check(tide_high_waterline(&g_w) == (uint8_t)(g_w.site.tide_bands + 2u),
                  "water: the cycle's high is the storm's, flood and ebb");
        } else if (g_w.tide.cycle > want) {
            if (wl > after) { after = wl; }
        }
    }
    check(top == (uint8_t)(g_w.site.tide_bands + 2u), "water: it really stands that high");
    check(after <= (uint8_t)g_w.site.tide_bands, "water: the next tide is a tide again");
    check((g_w.tide.surge_high == 0u) && (g_w.tide.surge_cycle == 0u), "water: the storm is spent");
}

static void t_mark(void)
{
    static sim_profile_t prof;
    uint8_t before;

    build();
    g_s.goal    = 1u;
    g_s.hw_mark = (uint8_t)g_w.site.tide_bands;
    before = sim_safe_band(&g_s);
    g_w.tide.surge_cycle = g_w.tide.cycle + 1u;
    g_w.tide.surge_high  = (uint8_t)(g_w.site.tide_bands + 3u);
    while (g_s.storms_lived == 0u) {
        if (g_w.tide.cycle > 4u) { check(0, "mark: the storm was lived through"); return; }
        sim_tick(&g_s, &g_w, &prof);
        if (conn_stale()) { conn_rebuild(&g_w); }
    }
    check(g_s.storm_mark == (uint8_t)(g_w.site.tide_bands + 3u), "mark: the storm's height is kept");
    check(g_s.hw_mark == (uint8_t)g_w.site.tide_bands, "mark: the tide's own mark has not moved");
    check(sim_safe_band(&g_s) == before, "mark: the colony trusts the ground it did");
}

static uint32_t fnv(const uint8_t *b, size_t n)
{
    uint32_t h = 2166136261u;
    size_t   i;

    for (i = 0u; i < n; ++i) { h ^= (uint32_t)b[i]; h *= 16777619u; }
    return h;
}

/* SAV as schema 38 wrote it: the same bytes, with nothing where the food is. */
static void v38(void)
{
    static uint8_t payload[SAVE_PAYLOAD_V38_MAX];
    save_header_t  head;
    size_t         len;
    size_t         at;
    int            found = 0;
    FILE          *fh = fopen(SAV, "rb");

    check(fh != NULL, "v38: opened");
    if (fh == NULL) { return; }
    check(fread(&head, sizeof head, 1u, fh) == 1u, "v38: header");
    len = (size_t)head.payload_bytes;
    check((len <= sizeof payload) && (fread(payload, len, 1u, fh) == 1u), "v38: payload");
    (void)fclose(fh);
    for (at = len - SAVE_STORM_BYTES - SAVE_TALE_BYTES; (at + 4u) <= len; ++at) {
        if ((payload[at] == 44u) && (payload[at + 1u] == 1u) &&
            (payload[at + 2u] == 4u) && (payload[at + 3u] == 0u)) {
            (void)memset(&payload[at], 0, 4u);
            found++;
        }
    }
    check(found == 1, "v38: the food was in the storm's block, once");
    head.save_schema = 38u;
    head.checksum    = fnv(payload, len);
    fh = fopen(SAV, "wb");
    check(fh != NULL, "v38: rewritten");
    if (fh == NULL) { return; }
    check((fwrite(&head, sizeof head, 1u, fh) == 1u) && (fwrite(payload, len, 1u, fh) == 1u),
          "v38: bytes");
    (void)fclose(fh);
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "v38: migrates and loads");
    check((g_s.storms_lived == 2u) && (g_s.storm_mark == 9u) && (g_s.storm_on == 1u),
          "v38: the storm is there");
    check((g_s.storm_took[ITEM_COCKLES] == 0u) && (g_s.storm_took[ITEM_SAMPHIRE] == 0u),
          "v38: and no food in it");
}

static void t_save(void)
{
    static uint8_t payload[SAVE_PAYLOAD_V38_MAX];
    save_header_t  head;
    FILE          *fh;
    size_t         len;
    size_t         i;
    uint32_t       h = 2166136261u;
    uint32_t       hash;

    build();
    g_s.storms_lived = 2u;
    g_s.storm_mark   = 9u;
    g_s.storm_on     = 1u;
    g_s.storm_took[ITEM_COCKLES]  = 300u;
    g_s.storm_took[ITEM_SAMPHIRE] = 4u;
    g_w.tide.surge_cycle = 7u;
    g_w.tide.surge_high  = (uint8_t)(g_w.site.tide_bands + 1u);
    hash = sim_hash(&g_s, &g_w);
    check(save_write(&g_w, &g_s, SAV, 1u) == SAVE_OK, "save: written");
    g_s.storms_lived = 0u; g_s.storm_mark = 0u;
    g_s.storm_took[ITEM_COCKLES] = 0u; g_s.storm_took[ITEM_SAMPHIRE] = 0u;
    g_w.tide.surge_cycle = 0u; g_w.tide.surge_high = 0u;
    check(sim_hash(&g_s, &g_w) != hash, "save: the hash sees the storm");
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "save: read");
    check((g_s.storms_lived == 2u) && (g_s.storm_mark == 9u), "save: what was lived through comes back");
    check((g_w.tide.surge_cycle == 7u) &&
          (g_w.tide.surge_high == (uint8_t)(g_w.site.tide_bands + 1u)), "save: the coming storm comes back");
    check(sim_hash(&g_s, &g_w) == hash, "save: the same hash");
    check((g_s.storm_took[ITEM_COCKLES] == 300u) && (g_s.storm_took[ITEM_SAMPHIRE] == 4u),
          "save: the food it took comes back");
    v38();

    /* As schema 36 wrote it, which is what 0.3.0 wrote: no storm block. */
    fh = fopen(SAV, "rb");
    check(fh != NULL, "v36: reopened");
    if (fh == NULL) { return; }
    check(fread(&head, sizeof head, 1u, fh) == 1u, "v36: header");
    len = (size_t)head.payload_bytes;
    check((len <= sizeof payload) && (fread(payload, len, 1u, fh) == 1u), "v36: payload");
    (void)fclose(fh);
    len -= SAVE_STORM_BYTES + SAVE_TALE_BYTES;
    for (i = 0u; i < len; ++i) { h ^= (uint32_t)payload[i]; h *= 16777619u; }
    head.save_schema   = 36u;
    head.payload_bytes = (uint32_t)len;
    head.checksum      = h;
    fh = fopen(SAV, "wb");
    check(fh != NULL, "v36: rewritten");
    if (fh == NULL) { return; }
    check((fwrite(&head, sizeof head, 1u, fh) == 1u) && (fwrite(payload, len, 1u, fh) == 1u),
          "v36: bytes");
    (void)fclose(fh);
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "v36: migrates and loads");
    check((g_s.storms_lived == 0u) && (g_s.storm_mark == 0u) &&
          (g_w.tide.surge_high == 0u), "v36: no storm yet");
    (void)remove(SAV);
}

/* ---- the night of it ---------------------------------------------------- */

static uint32_t g_seen[SEV_KIND_COUNT];

static void run_to(uint32_t tick)
{
    static sim_profile_t prof;

    while (g_s.tick < tick) {
        sim_event_t ev;

        sim_tick(&g_s, &g_w, &prof);
        if (conn_stale()) { conn_rebuild(&g_w); }
        while (sim_events_pop(&g_s.bus, &ev)) { g_seen[ev.kind]++; }
    }
}

#define CAMP_AT world_idx(30, 30)

/* Level ground at `band` with a finished camp and three people beside it. The
 * storm's high falls at 9,315, in the first night. */
static void night_world(uint16_t band, uint32_t wood, int screen)
{
    int i;

    arena_reset();
    check(world_init(&g_w, 4242u), "night: world_init");
    check(conn_init() && path_init() && chron_init(), "night: subsystems");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_w);
    for (i = 0; i < WORLD_CELLS; ++i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;
        int sea = (col < WORLD_MARGIN) || (row < WORLD_MARGIN) ||
                  (col >= WORLD_W - WORLD_MARGIN) || (row >= WORLD_H - WORLD_MARGIN);
        int k;

        g_w.kind[i] = (uint8_t)(sea ? K_SEA : K_FLOOR);
        g_w.desig[i] = DESIG_NONE;
        g_w.regrow[i] = 0u;
        g_w.prop[i] = (uint8_t)PROP_NONE;
        g_w.wet[i] = 0u;
        for (k = ITEM_NONE + 1; k < ITEM_KINDS; ++k) { world_item_layer(&g_w, k)[i] = 0u; }
        world_set_band(&g_w, i, band);
    }
    g_w.spawn_n = 0u;
    vis_clear(g_w.vis);
    for (i = 0; i < 3; ++i) { g_w.kind[world_idx(28 + (2 * i), 33)] = (uint8_t)K_PAWN; }
    g_w.seep_n = 1u;
    g_w.seep[0] = (int32_t)world_idx(36, 30);
    g_w.seep_spoil[0] = 0u;
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, NULL), "night: sim_init");
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    for (i = 0; i < g_s.pawn_n; ++i) {
        int k;

        for (k = 0; k < NEED_COUNT; ++k) { g_s.pawn[i].need[k] = (uint16_t)SIM_NEED_MAX; }
    }
    /* Not by sim_place_camp: a low one is what the flood case is about. */
    g_s.camp.centre = CAMP_AT;
    g_s.camp.state  = (uint8_t)CAMP_DONE;
    g_s.camp.hearth = (uint16_t)(wood * SIM_HEARTH_WOOD_TICKS);
    g_s.camp.screen = (uint8_t)(screen ? SCREEN_UP : SCREEN_NONE);
    g_s.goal = 1u;
    g_w.tide.surge_cycle = 1u;
    g_w.tide.surge_high  = (uint8_t)(g_w.site.tide_bands + SIM_SURGE_BANDS);
    (void)memset(g_seen, 0, sizeof g_seen);
}

#define HIGH_AND_DRY 40u

static void t_fire(void)
{
    uint32_t bare;

    night_world(HIGH_AND_DRY, SIM_HEARTH_MAX_WOOD, 0);
    run_to(9315u - SIM_BLOW_BEFORE - 2u);
    check((g_s.blowing == 0u) && (g_seen[SEV_STORM_BLOWS] == 0u), "fire: still before the wind");
    run_to(9315u);
    check((g_s.blowing != 0u) && (g_seen[SEV_STORM_BLOWS] == 1u), "fire: the wind is up, said once");
    run_to(9315u + SIM_BLOW_AFTER - 10u);
    check(!sim_hearth_lit(&g_s) && (g_s.storm_fire_out == 1u) &&
          (g_seen[SEV_STORM_FIRE_OUT] == 1u), "fire: a full hearth unfed in the open goes out");
    /* Nothing takes until it drops, by any hand. */
    g_s.pawn[0].tile       = (int32_t)CAMP_AT;
    g_s.pawn[0].carry      = 2u;
    g_s.pawn[0].carry_kind = (uint8_t)ITEM_WOOD;
    g_w.wood[world_idx(40, 40)] = 5u;
    check(sim_fire_check(&g_s, &g_w, world_idx(40, 40)) == FIRE_ERR_WIND, "fire: none is lit in it");
    run_to(12100u);
    check((g_seen[SEV_STORM_PASSED] == 1u) && (g_s.storm_mornings == 1u) && (g_s.storm_on == 0u),
          "fire: the morning after is told once");
    check(sim_colony_living(&g_s) == g_s.pawn_n, "fire: nobody dies of the wind");
    bare = g_s.hearth_burnt;

    night_world(HIGH_AND_DRY, SIM_HEARTH_MAX_WOOD, 1);
    run_to(12100u);
    check(sim_hearth_lit(&g_s) && (g_s.storm_fire_out == 0u) &&
          (g_seen[SEV_STORM_FIRE_OUT] == 0u), "fire: behind the windbreak it lasts the night");
    check(g_s.hearth_burnt < bare, "fire: and burns less");
}

static void t_cold(void)
{
    uint16_t before;

    night_world(HIGH_AND_DRY, 0u, 0);
    g_w.site.temperature = 800u;      /* a coast with no cold of its own */
    run_to(9315u - SIM_BLOW_BEFORE - 2u);
    before = g_s.pawn[1].need[NEED_WARMTH];
    check(before == (uint16_t)SIM_NEED_MAX, "cold: a warm coast takes no warmth");
    run_to(9315u + SIM_BLOW_AFTER);
    check(g_s.pawn[1].need[NEED_WARMTH] < (uint16_t)(SIM_NEED_MAX - (SIM_NEED_MAX / 3u)),
          "cold: the storm does, without a fire");
}

/* The sea over the floor puts the fire out, windbreak or not; what floats
 * goes and what doesn't stays. */
static void t_sea(void)
{
    int at = world_idx(34, 34);

    night_world((uint16_t)(SITE_TIDE_BANDS_RULED + 1u), SIM_HEARTH_MAX_WOOD, 1);
    g_w.desig[at] = DESIG_STOCK;
    g_w.wood[at] = 9u; g_w.reed[at] = 6u; g_w.clay[at] = 5u; g_w.ore[at] = 4u;
    run_to(12100u);
    check(!sim_hearth_lit(&g_s) && (g_s.storm_fire_out == 1u), "sea: over the floor, the fire is out");
    check((g_s.storm_took[ITEM_WOOD] == 9u) && (g_s.storm_took[ITEM_REED] == 6u),
          "sea: wood and reed float off, and are counted");
    check((g_w.clay[at] == 5u) && (g_w.ore[at] == 4u), "sea: clay and stone lie where they were");
}

/* A camp the storm will drown, and the only ground above it a long walk off:
 * nobody waits for wet feet, and nobody goes back down for the fire. */
static void t_up(void)
{
    uint16_t low;
    int      row;
    int      p;

    night_world(HIGH_AND_DRY, SIM_HEARTH_MAX_WOOD, 0);
    low = (uint16_t)(g_w.site.tide_bands + 1u);
    for (row = 0; row < WORLD_CELLS; ++row) {
        if ((row % WORLD_W) < 62) { world_set_band(&g_w, row, low); }
    }
    conn_rebuild(&g_w);
    run_to(9315u + SIM_BLOW_AFTER + 200u);
    check(g_s.storm_fire_out == 1u, "up: the camp went under");
    check(g_seen[SEV_DROWNED] == 0u, "up: nobody drowned");
    check(sim_colony_living(&g_s) == 3, "up: all three are alive");
    night_world(HIGH_AND_DRY, SIM_HEARTH_MAX_WOOD, 0);
    for (row = 0; row < WORLD_CELLS; ++row) {
        if ((row % WORLD_W) < 62) { world_set_band(&g_w, row, low); }
    }
    conn_rebuild(&g_w);
    run_to(9315u);
    for (p = 0; p < 3; ++p) {
        check(world_band(&g_w, (int)g_s.pawn[p].tile) >= (g_w.tide.surge_high - 1),
              "up: on ground it can't drown them on by its high water");
    }
}

/* The storm's sea gets into a spring no other tide reaches, and its rain washes
 * it out again. One the springs reach stays salt for its two tides. */
static void t_spring(void)
{
    int i;

    night_world(HIGH_AND_DRY, SIM_HEARTH_MAX_WOOD, 1);
    for (i = 0; i < WORLD_CELLS; ++i) {
        if ((i % WORLD_W) >= 50) {
            world_set_band(&g_w, i, (uint16_t)((i % WORLD_W) >= 60 ? g_w.site.tide_bands - 1u
                                                                   : g_w.site.tide_bands + 1u));
        }
    }
    g_w.seep_n  = 2u;
    g_w.seep[0] = (int32_t)world_idx(55, 30);
    g_w.seep[1] = (int32_t)world_idx(65, 30);
    g_w.seep_spoil[1] = 0u;
    conn_rebuild(&g_w);
    run_to(9400u);
    check(!sim_seep_drinkable(&g_w, 0) && !sim_seep_drinkable(&g_w, 1),
          "spring: the storm's sea spoils both");
    run_to(12100u);
    check(g_s.blowing == 0u, "spring: the wind is down by morning");
    check(sim_seep_drinkable(&g_w, 0), "spring: the high one runs clean by morning");
    check(!sim_seep_drinkable(&g_w, 1), "spring: the low one is still salt");
}

/* Called in while it blows, they come to the fire, not to the nearest dry
 * ground, and nobody shares a tile. */
static void t_come_in(void)
{
    int p;
    int near = 0;

    night_world(HIGH_AND_DRY, SIM_HEARTH_MAX_WOOD, 1);
    run_to(9315u - 200u);
    check(g_s.blowing != 0u, "in: it blows");
    g_s.pawn[1].tile = (int32_t)world_idx(48, 30);
    g_s.pawn[2].tile = (int32_t)world_idx(30, 46);
    g_s.pawn[1].path.len = 0; g_s.pawn[2].path.len = 0;
    g_w.recall = 1u;
    run_to(9315u + 300u);
    for (p = 1; p < 3; ++p) {
        int dc = ((int)g_s.pawn[p].tile % WORLD_W) - 30;
        int dr = ((int)g_s.pawn[p].tile / WORLD_W) - 30;

        if ((dc >= -SIM_WARM_R) && (dc <= SIM_WARM_R) && (dr >= -SIM_WARM_R) && (dr <= SIM_WARM_R)) {
            near++;
        }
    }
    check(near == 2, "in: both came to the fire");
    check(g_s.pawn[1].tile != g_s.pawn[2].tile, "in: each to a tile of their own");
}

/* Chilled through, with a fire lit a walk away: they go to it, whatever work
 * there is, and get warm. */
static void t_warm(void)
{
    int at = world_idx(48, 30);

    night_world(HIGH_AND_DRY, SIM_HEARTH_MAX_WOOD, 1);
    g_w.tide.surge_high = 0u;
    g_w.tide.surge_cycle = 0u;
    g_s.pawn[1].tile = (int32_t)at;
    g_s.pawn[1].path.len = 0;
    g_s.pawn[1].need[NEED_WARMTH] = 100u;
    run_to(1500u);
    check(g_s.pawn[1].need[NEED_WARMTH] > 800u, "warm: the cold one went to the fire");
}

static void t_screen(void)
{
    int at = world_idx(33, 31);

    night_world(HIGH_AND_DRY, SIM_HEARTH_MAX_WOOD, 0);
    g_w.tide.surge_high = 0u;
    g_w.tide.surge_cycle = 0u;
    g_w.desig[at] = DESIG_STOCK;
    g_w.reed[at] = (uint8_t)SIM_SCREEN_REED;
    g_w.desig[at + 1] = DESIG_STOCK;
    g_w.clay[at + 1] = (uint8_t)SIM_SCREEN_CLAY;
    check(sim_can_screen(&g_s) && sim_begin_screen(&g_s), "windbreak: begun");
    check(!sim_begin_screen(&g_s) && sim_camp_building(&g_s), "windbreak: one, once");
    run_to(24000u);
    check(g_s.camp.screen == (uint8_t)SCREEN_UP, "windbreak: the colony carries and builds it");
    check(g_seen[SEV_SCREEN_UP] == 1u, "windbreak: and says so");
    check((g_w.reed[at] == 0u) && (g_w.clay[at + 1] == 0u), "windbreak: out of the stores");
    check(sim_hearth_lit(&g_s), "windbreak: the hearth burned through it");
}

/* A save in the thick of it plays on as the unbroken run does. */
/* No fire when it began: the morning must not say one burned, even with one
 * lit since. And the wind is not blamed for a fire that runs out after it. */
static void t_no_fire(void)
{
    night_world(HIGH_AND_DRY, 0u, 0);
    run_to(9000u);
    check(g_s.storm_fire_out == (uint8_t)STORM_FIRE_NONE, "none: there was no fire to lose");
    run_to(12000u);
    check(g_seen[SEV_STORM_FIRE_OUT] == 0u, "none: and nothing said about it");

    night_world(HIGH_AND_DRY, 9u, 1);
    while ((g_s.storm_on == 0u) || (g_s.blowing != 0u)) { run_to(g_s.tick + 1u); }
    check(sim_hearth_lit(&g_s), "late: it lived through the wind");
    g_s.camp.hearth = 3u;
    run_to(g_s.tick + 40u);
    check(!sim_hearth_lit(&g_s) && (g_seen[SEV_STORM_FIRE_OUT] == 0u),
          "late: the wind is not blamed once it is down");
}

static void t_save_mid(void)
{
    uint32_t want;

    night_world(HIGH_AND_DRY, 9u, 1);
    run_to(9000u);
    check(save_write(&g_w, &g_s, SAV, 1u) == SAVE_OK, "mid: written");
    want = sim_hash(&g_s, &g_w);
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "mid: read");
    conn_rebuild(&g_w);
    check(sim_hash(&g_s, &g_w) == want, "mid: the same hash");
    /* And into a colony just made, as CONTINUE does it: one left over from
     * the write would hide anything the load drops. */
    night_world(HIGH_AND_DRY, 0u, 0);
    g_s.camp.state  = (uint8_t)CAMP_NONE;
    g_s.camp.centre = -1;
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "mid: read over a new colony");
    conn_rebuild(&g_w);
    check((g_s.camp.screen == (uint8_t)SCREEN_UP) && (g_s.storm_on == 1u) && (g_s.blowing == 1u),
          "mid: the windbreak and the wind come back");
    (void)memset(g_seen, 0, sizeof g_seen);
    run_to(12100u);
    check((g_seen[SEV_STORM_BLOWS] == 0u) && (g_seen[SEV_STORM_PASSED] == 1u),
          "mid: it does not begin twice, and its morning comes");
    /* Power off before the ending is read: it is still owed on the way back. */
    check((g_s.card_owed & CARD_OWED_STORM) != 0u, "mid: the ending is owed");
    check(save_write(&g_w, &g_s, SAV, 1u) == SAVE_OK, "mid: written again");
    night_world(HIGH_AND_DRY, 0u, 0);
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "mid: read again");
    check((g_s.card_owed & CARD_OWED_STORM) != 0u, "mid: and owed after a reload");
    (void)remove(SAV);
}

int main(void)
{
    (void)printf("storm\n");
    t_first();
    t_signs();
    t_water();
    t_mark();
    t_save();
    t_fire();
    t_cold();
    t_sea();
    t_up();
    t_spring();
    t_come_in();
    t_warm();
    t_screen();
    t_no_fire();
    t_save_mid();
    if (fails != 0) { (void)printf("storm: %d FAILED\n", fails); return 1; }
    (void)printf("storm: ok\n");
    return 0;
}
