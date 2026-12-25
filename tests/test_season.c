/* THE YEAR AND ITS SEASONS. One 28-day clock for the world; each
 * climate reads it its own way; a run lands in its island's mildest season;
 * the season moves the day's weather odds; the clock's origin is saved. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "site.h"
#include "world.h"
#include "worldgen.h"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

#define SAV "build/test_season.sav"

static world_t g_w;
static sim_t   g_s;

/* A site in each climate region, off the default. */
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

static void t_clock(void)
{
    static const sim_season_t want[SITE_CLIMATE_COUNT] = {
        SIM_SEASON_HIGH, SIM_SEASON_HIGH, SIM_SEASON_DARK, SIM_SEASON_TURN
    };
    static sim_t s;
    site_t       site;
    int          c;

    check(SIM_YEAR_DAYS == 28u, "clock: a year is 28 days");
    check(SIM_SEASON_DAYS == 7u, "clock: a season is 7 days, two months of 3.5");
    for (c = 0; c < (int)SITE_CLIMATE_COUNT; ++c) {
        climate_site(&site, (site_climate_region_t)c);
        check(site_climate_region(&site) == (site_climate_region_t)c, "clock: the site is in its climate");
        check(sim_season_mildest((site_climate_region_t)c) == want[c], "clock: each climate's mildest season");
        (void)memset(&s, 0, sizeof s);
        s.year_day0 = sim_season_landing_day(&site);
        check(sim_season(&s) == want[c], "clock: a run lands in its mildest season");
        check(sim_year_day(&s) == (uint32_t)want[c] * SIM_SEASON_DAYS, "clock: at that season's first day");
        s.tick = (SIM_SEASON_DAYS * SIM_DAY_TICKS) - 1u;
        check(sim_season(&s) == want[c], "clock: all seven days of it");
        s.tick += 1u;
        check(sim_season(&s) == (sim_season_t)(((int)want[c] + 1) % (int)SIM_SEASON_COUNT),
              "clock: then the next");
        s.tick = SIM_YEAR_DAYS * SIM_DAY_TICKS;
        check(sim_season(&s) == want[c], "clock: and a year later, the same again");
    }
    /* One clock: two runs on the same world day read the same season,
     * whatever their climates make of it. */
    (void)memset(&s, 0, sizeof s);
    s.year_day0 = 21u;
    check(sim_season(&s) == SIM_SEASON_DARK, "clock: day 21 is the dark everywhere");
    check(strcmp(sim_season_name(SIM_SEASON_TURN), "turn") == 0, "clock: the names");
}

/* The season moves the odds; the day's hash does not move. */
static void t_weather(void)
{
    uint32_t n[SITE_CLIMATE_COUNT][SIM_SEASON_COUNT][3];
    uint32_t day;
    int      c;
    int      q;

    (void)memset(n, 0, sizeof n);
    for (c = 0; c < (int)SITE_CLIMATE_COUNT; ++c) {
        for (q = 0; q < (int)SIM_SEASON_COUNT; ++q) {
            for (day = 0u; day < 4000u; ++day) {
                site_day_t k = sim_weather_on(99u, day, (site_climate_region_t)c, (sim_season_t)q);

                check(k == sim_weather_on(99u, day, (site_climate_region_t)c, (sim_season_t)q),
                      "weather: the roll is the seed's, the day's and the season's");
                n[c][q][k]++;
            }
        }
    }
    for (c = 0; c < (int)SITE_CLIMATE_COUNT; ++c) {
        uint32_t w = 0u;
        uint32_t m = 0u;

        for (q = 0; q < (int)SIM_SEASON_COUNT; ++q) {
            w += n[c][q][SITE_DAY_WINDY];
            m += n[c][q][SITE_DAY_CALM];
        }
        /* The year's mean is the old table: 250 per mille each, +-30. */
        check((w >= 3520u) && (w <= 4480u), "weather: a year's windy days average the old odds");
        check((m >= 3520u) && (m <= 4480u), "weather: a year's calm days average the old odds");
    }
    check(n[SITE_CLIMATE_BOREAL][SIM_SEASON_DARK][SITE_DAY_WINDY] >
          (n[SITE_CLIMATE_BOREAL][SIM_SEASON_HIGH][SITE_DAY_WINDY] * 2u),
          "weather: a boreal dark is rougher than its high");
    check(n[SITE_CLIMATE_TEMPERATE][SIM_SEASON_HIGH][SITE_DAY_CALM] >
          n[SITE_CLIMATE_TEMPERATE][SIM_SEASON_TURN][SITE_DAY_CALM],
          "weather: a temperate high is calmer than its turn");
    check(n[SITE_CLIMATE_TROPICAL][SIM_SEASON_TURN][SITE_DAY_WINDY] >
          n[SITE_CLIMATE_TROPICAL][SIM_SEASON_DARK][SITE_DAY_WINDY],
          "weather: the tropical wet peak is windier than the dry");
    check(n[SITE_CLIMATE_ARID][SIM_SEASON_HIGH][SITE_DAY_WINDY] ==
          n[SITE_CLIMATE_ARID][SIM_SEASON_DARK][SITE_DAY_WINDY],
          "weather: an arid coast has no windy season");
}

/* THE DAY'S ROLL IS PINNED: 4 seeds x 4 climates x 4 seasons, 28 days each
 * (digits are site_day_t), recorded before storms existed. Anything that
 * moves these moves earshot and the sim hash with them. */
static const char *const ROLL_PINNED[64] = {
    "0220120012001000111102102022",
    "2011010000222002102210002102",
    "1101000100201010022210021210",
    "1210021012102012021100000001",
    "0220120012001000111102102022",
    "2011010000222002102210002102",
    "1101000100101010022210021210",
    "2210001022102010021200000001",
    "0220120012001000111202102022",
    "1011010000122001101210002102",
    "1101000100101010021110021210",
    "2210002022202010022200000001",
    "0220120012001000111102102022",
    "1011010000122001101210002102",
    "1101000100201010022210021210",
    "2210001022202010021200000001",
    "0002202201211021212001200110",
    "1100000100000011002020000201",
    "1112010100121021011002002020",
    "1000102021200202000000110010",
    "0002202201211021212001200110",
    "1100000100000011002020000201",
    "1112010100121021011022202020",
    "1000100001200202000000210010",
    "0002202201221021212001200110",
    "1100000100000011001010000201",
    "1111010100121021011022202020",
    "2000200001200202000000210010",
    "0002202201211021212001200110",
    "1100000100000011001010000201",
    "1112010100121021011022202020",
    "2000100001200202000000210010",
    "1121100100200220110020102000",
    "1212100020220010020000021200",
    "0100100010010212000112001101",
    "0221000210020001102121101211",
    "1121100100200220110020102000",
    "1212100020220010020000021200",
    "2120100012010212200112201101",
    "0021000210000001102121101211",
    "1121100200200220110020102000",
    "1212100010220010020000021200",
    "2120100012010212200112201101",
    "0021000210000002102121101221",
    "1121100100200220110020102000",
    "1212100010220010020000021200",
    "2120100012010212200112201101",
    "0021000210000001102121101211",
    "0000020002100110101211001110",
    "2001002200022000002022221020",
    "2201120020001001110001020010",
    "1101010001110122102202000021",
    "0000020002100110101211001110",
    "2001002200022000002022221020",
    "2201122020001001112001010010",
    "1101010002120122102200000021",
    "0000020002100110101211001110",
    "2001002200011000002011211020",
    "1201112010001001112001010010",
    "2202010002220122102200000021",
    "0000020002100110101211001110",
    "2001002200011000002011211020",
    "2201122020001001112001020010",
    "2201010002220122102200000021",
};
static const uint32_t ROLL_SEEDS[4] = { 1u, 99u, 12345u, 0xDEADBEEFu };

static void t_roll_pinned(void)
{
    int      i;
    int      c;
    int      q;
    uint32_t d;

    for (i = 0; i < 4; ++i) {
        for (c = 0; c < (int)SITE_CLIMATE_COUNT; ++c) {
            for (q = 0; q < (int)SIM_SEASON_COUNT; ++q) {
                const char *want = ROLL_PINNED[(i * 16) + (c * 4) + q];

                for (d = 0u; d < 28u; ++d) {
                    site_day_t k = sim_weather_on(ROLL_SEEDS[i], (d * 7u) + (uint32_t)q,
                                                  (site_climate_region_t)c, (sim_season_t)q);

                    check((int)k == (want[d] - '0'), "roll: the day's windy/calm outcome is unchanged");
                }
            }
        }
    }
}

/* Storm days: the landing quarter and the off quarters are clear, the kind
 * follows the climate, the rate lands near the odds, and tomorrow is the
 * next day's roll. */
static void t_storm(void)
{
    static const uint32_t want_pm[SITE_CLIMATE_COUNT][SIM_SEASON_COUNT] = {
        { 0u, 0u, 60u, 60u }, { 0u, 0u, 60u, 60u }, { 0u, 40u, 80u, 0u }, { 20u, 20u, 0u, 0u }
    };
    static const sim_storm_t kind[SITE_CLIMATE_COUNT] = {
        SIM_STORM_GALE, SIM_STORM_GALE, SIM_STORM_CYCLONE, SIM_STORM_CYCLONE
    };
    static const char *const cname[SITE_CLIMATE_COUNT] = { "boreal", "temperate", "tropical", "arid" };
    static sim_t s;
    static sim_t t;
    uint32_t     seed;
    uint32_t     day;
    int          c;
    int          q;

    for (c = 0; c < (int)SITE_CLIMATE_COUNT; ++c) {
        for (q = 0; q < (int)SIM_SEASON_COUNT; ++q) {
            uint32_t n = 0u;
            uint32_t total = 0u;

            for (seed = 1u; seed <= 200u; ++seed) {
                for (day = 0u; day < 280u; ++day) {
                    sim_storm_t k = sim_storm_on(seed, day, (site_climate_region_t)c, (sim_season_t)q);

                    check(k == sim_storm_on(seed, day, (site_climate_region_t)c, (sim_season_t)q),
                          "storm: the roll is the seed's, the day's and the season's");
                    check((k == SIM_STORM_NONE) || (k == kind[c]),
                          "storm: gale only on cold coasts, cyclone only on tropical and arid");
                    if ((sim_season_t)q == sim_season_mildest((site_climate_region_t)c)) {
                        check(k == SIM_STORM_NONE, "storm: never in the landing season");
                    }
                    if (want_pm[c][q] == 0u) {
                        check(k == SIM_STORM_NONE, "storm: none outside the storm season");
                    }
                    total++;
                    if (k != SIM_STORM_NONE) { n++; }
                }
            }
            /* Measured rate within a fifth of the odds (56,000 draws each). */
            check((n * 1000u) >= (want_pm[c][q] * total * 8u / 10u), "storm: the rate is not below the odds");
            check((n * 1000u) <= (want_pm[c][q] * total * 12u / 10u), "storm: the rate is not above the odds");
            (void)printf("    storm %-9s %-4s %u / %u days\n", cname[c],
                         sim_season_name((sim_season_t)q), n, total);
        }
    }

    /* Tomorrow is the next day's roll, across the season's edge too. */
    for (c = 0; c < (int)SITE_CLIMATE_COUNT; ++c) {
        climate_site(&g_w.site, (site_climate_region_t)c);
        g_w.seed = 7u;
        for (day = 0u; day < 120u; ++day) {
            (void)memset(&s, 0, sizeof s);
            s.year_day0 = (uint8_t)(day % 5u);
            s.tick = day * SIM_DAY_TICKS;
            (void)memset(&t, 0, sizeof t);
            t.year_day0 = s.year_day0;
            t.tick = (day + 1u) * SIM_DAY_TICKS;
            check(sim_storm_tomorrow(&s, &g_w) == sim_storm(&t, &g_w),
                  "storm: tomorrow's warning is tomorrow's day");
        }
    }
}

static void build(void)
{
    arena_reset();
    check(world_init(&g_w, 1234u), "save: world allocates");
    check(conn_init() && path_init() && chron_init(), "save: subsystems");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    worldgen_build(&g_w);
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, NULL), "save: sim_init");
}

static void t_save(void)
{
    static uint8_t payload[SAVE_PAYLOAD_V38_MAX];
    save_header_t  head;
    FILE          *fh;
    size_t         len;
    size_t         i;
    uint32_t       h = 2166136261u;
    uint8_t        land;

    build();
    land = sim_season_landing_day(&g_w.site);
    check(g_s.year_day0 == land, "save: sim_init lands the run");
    check(sim_weather(&g_s, &g_w) ==
          sim_weather_on(g_w.seed, 0u, site_climate_region(&g_w.site), sim_season(&g_s)),
          "save: today's weather reads the season");

    /* Round trip: a day of the year the landing rule would never give. */
    g_s.year_day0 = 23u;
    check(save_write(&g_w, &g_s, SAV, 1u) == SAVE_OK, "save: written");
    g_s.year_day0 = 0u;
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "save: read");
    check(g_s.year_day0 == 23u, "save: the year's origin comes back");

    /* As schema 29 wrote it: no year block. It loads as the landing day. */
    fh = fopen(SAV, "rb");
    check(fh != NULL, "v29: reopened");
    if (fh == NULL) { return; }
    check(fread(&head, sizeof head, 1u, fh) == 1u, "v29: header");
    len = (size_t)head.payload_bytes;
    check((len <= sizeof payload) && (fread(payload, len, 1u, fh) == 1u), "v29: payload");
    (void)fclose(fh);
    len -= SAVE_SEASON_BYTES + SAVE_ARRIVAL_BYTES + SAVE_WRECK_BYTES + SAVE_STORM_BYTES + SAVE_TALE_BYTES;
    for (i = 0u; i < len; ++i) { h ^= (uint32_t)payload[i]; h *= 16777619u; }
    head.save_schema   = 29u;
    head.payload_bytes = (uint32_t)len;
    head.checksum      = h;
    fh = fopen(SAV, "wb");
    check(fh != NULL, "v29: rewritten");
    if (fh == NULL) { return; }
    check((fwrite(&head, sizeof head, 1u, fh) == 1u) && (fwrite(payload, len, 1u, fh) == 1u),
          "v29: bytes");
    (void)fclose(fh);
    g_s.year_day0 = 23u;
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "v29: migrates and loads");
    check(g_s.year_day0 == land, "v29: an older run lands in its mildest season");
}

/* THE SITE'S VALUE IS THE YEAR'S AVERAGE; THE SEASON SWINGS IT. Read at
 * noon each day of the year, on the built world with its site swapped. */
static uint32_t cold_on(uint32_t day)
{
    g_s.year_day0 = (uint8_t)day;
    g_s.tick = SIM_DAY_TICKS / 4u;   /* morning, well before sunset */
    return sim_cold_16(&g_s, &g_w);
}

static void t_felt(void)
{
    site_t   keep = g_w.site;
    uint8_t  day0 = g_s.year_day0;
    uint32_t tick = g_s.tick;
    uint32_t d;
    uint32_t sum;
    int      c;
    int      heat;
    int      any;

    check(g_s.tick < SIM_SUNSET_TICK, "felt: the probe reads by day");
    for (c = 0; c < (int)SITE_CLIMATE_COUNT; ++c) {
        int total = 0;

        for (d = 0u; d < SIM_YEAR_DAYS; ++d) { total += sim_season_felt_on(d, (site_climate_region_t)c); }
        check(total == 0, "felt: the year averages to the site's value, exactly");
    }
    check((sim_season_half_swing(SITE_CLIMATE_BOREAL) > sim_season_half_swing(SITE_CLIMATE_TEMPERATE)) &&
          (sim_season_half_swing(SITE_CLIMATE_TEMPERATE) > sim_season_half_swing(SITE_CLIMATE_ARID)) &&
          (sim_season_half_swing(SITE_CLIMATE_ARID) > sim_season_half_swing(SITE_CLIMATE_TROPICAL)),
          "felt: big in the north, small in the tropics");
    check(SIM_COLD_CEIL_T == (int)SITE_DEF_TEMP + sim_season_half_swing(SITE_CLIMATE_TEMPERATE),
          "felt: the cold ceiling is the default site's warmest day");

    /* The default island: 16/16 over the year, as before; never heat. */
    site_default(&g_w.site);
    sum = 0u;
    heat = 0;
    for (d = 0u; d < SIM_YEAR_DAYS; ++d) {
        sum += cold_on(d);
        heat |= sim_heat_on(&g_s, &g_w);
    }
    check((sum >= 15u * SIM_YEAR_DAYS) && (sum <= 16u * SIM_YEAR_DAYS),
          "felt: the default island's year drains warmth at 16/16 on average");
    check(heat == 0, "felt: the default island's summer never brings the heat");
    check(cold_on(24u) > cold_on(10u), "felt: the default island's dark is colder than its high");

    /* A temperate summer that reaches the cut still brings no heat. */
    g_w.site.temperature = (uint16_t)(SIM_COLD_SITE_T + 80);
    heat = 0;
    for (d = 0u; d < SIM_YEAR_DAYS; ++d) { (void)cold_on(d); heat |= sim_heat_on(&g_s, &g_w); }
    check(site_climate_region(&g_w.site) == SITE_CLIMATE_TEMPERATE, "felt: still temperate");
    check(heat == 0, "felt: a warm temperate summer brings no heat");

    /* A subtropical site never drains warmth, in any season. */
    g_w.site.temperature = (uint16_t)SIM_COLD_SITE_T;
    any = 0;
    for (d = 0u; d < SIM_YEAR_DAYS; ++d) { any |= (cold_on(d) != 0u); }
    check(any == 0, "felt: nobody on a subtropical site is cold, whatever the season");
    g_w.site.temperature = (uint16_t)(SIM_COLD_SITE_T - 1);
    check(cold_on(24u) > 0u, "felt: just below it, the dark season is cold");

    /* A tropical island: no cold ever; the heat every day. */
    climate_site(&g_w.site, SITE_CLIMATE_TROPICAL);
    any = 0;
    heat = 1;
    for (d = 0u; d < SIM_YEAR_DAYS; ++d) {
        any |= (cold_on(d) != 0u);
        heat &= sim_heat_on(&g_s, &g_w);
    }
    check(any == 0, "felt: a tropical island is never cold");
    check(heat == 1, "felt: a tropical island's days are hot all year");

    /* A boreal island: cold all year, hardest in the dark. */
    climate_site(&g_w.site, SITE_CLIMATE_BOREAL);
    any = 1;
    for (d = 0u; d < SIM_YEAR_DAYS; ++d) { any &= (cold_on(d) != 0u); }
    check(any == 1, "felt: a boreal island is cold every day of the year");
    check(cold_on(24u) >= cold_on(10u), "felt: a boreal dark is no warmer than its high");

    g_w.site = keep;
    g_s.year_day0 = day0;
    g_s.tick = tick;
}

int main(void)
{
    (void)printf("  test_season (one year, read by climate; saved)\n");
    t_clock();
    t_weather();
    t_roll_pinned();
    t_storm();
    t_save();
    t_felt();
    if (fails != 0) {
        (void)printf("  test_season: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_season: ok\n");
    return 0;
}
