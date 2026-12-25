/* NEW PEOPLE ARRIVE. The odds: none in the landing season, then rising while
 * nobody comes, about one a season on average, and the long wait always
 * ends. The roll reads nothing of the colony. A newcomer wakes an unfound
 * stranger on dry ground, and the chronicle hears of them only when the
 * colony does. The clock is saved, and an older save migrates. */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "sim_slice.h"
#include "world.h"
#include "worldgen.h"

#define CHRON "build/test_arrivals.chron"
#define SAV   "build/test_arrivals.sav"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

static world_t g_w;
static sim_t   g_s;

static void t_table(void)
{
    const sim_arrival_row_t *d = &SIM_ARRIVALS[SIM_ARRIVE_FRESH_DROP];
    const sim_arrival_row_t *w = &SIM_ARRIVALS[SIM_ARRIVE_WRECK_SURVIVOR];

    check((d->built != 0u) && (d->batch_min == 1u) && (d->batch_max == 3u),
          "table: a fresh drop is built, 1-3 people");
    check(d->where == (uint8_t)SIM_ARRIVE_AT_DRY_GROUND, "table: a fresh drop lands on dry ground");
    check((w->built == 0u) && (w->where == (uint8_t)SIM_ARRIVE_AT_STRANDLINE),
          "table: the wreck survivor is never rolled by the clock; it comes with wreckage");
    check(w->alive_pm < 500u, "table: wreck survivors rarely come alive");
}

static void t_odds(void)
{
    uint32_t d;
    uint32_t w;

    for (d = 0u; d < SIM_SEASON_DAYS; ++d) {
        for (w = 0u; w < 100u; ++w) {
            check(sim_arrival_odds(d, w) == 0u, "odds: nothing in the landing season");
        }
    }
    for (w = 1u; w < 60u; ++w) {
        check(sim_arrival_odds(SIM_SEASON_DAYS, w) >= sim_arrival_odds(SIM_SEASON_DAYS, w - 1u),
              "odds: they grow while nobody comes");
    }
    check(sim_arrival_odds(SIM_SEASON_DAYS, 1u) == SIM_ARRIVAL_ODDS_STEP, "odds: one step a day");
    check(sim_arrival_odds(SIM_SEASON_DAYS, 35u) == 1000u, "odds: certain by 35 days");
    check(sim_arrival_odds(SIM_SEASON_DAYS, 34u) < 1000u, "odds: not before");
    check(sim_arrival_odds(400u, 0xFFFFu) == 1000u, "odds: a saturated clock is certain");
}

/* THE SCENARIO: the island's clock over five years, for many worlds, run as
 * sim_arrival_tick runs it. */
#define YEARS 5u
static void t_schedule(void)
{
    uint32_t seed;
    uint32_t arrivals = 0u;
    uint32_t gaps = 0u;
    uint32_t gap_sum = 0u;
    uint32_t max_gap = 0u;
    uint32_t first_min = 0xFFFFFFFFu;
    uint32_t sizes[4] = { 0u, 0u, 0u, 0u };
    uint32_t same = 0u;

    for (seed = 1u; seed <= 400u; ++seed) {
        uint32_t wait = 0u;
        uint32_t last = 0u;
        uint32_t day;
        int      any = 0;

        for (day = 1u; day < YEARS * SIM_YEAR_DAYS; ++day) {
            int people = 0;
            int kind;
            int other;
            int op = 0;

            if (day < SIM_SEASON_DAYS) {
                check(sim_arrival_roll(seed, 3u, day, 40u, &people) == SIM_ARRIVE_NONE,
                      "schedule: none soon after landing, whatever the clock");
                continue;
            }
            wait++;
            kind  = sim_arrival_roll(seed, 3u, day, wait, &people);
            other = sim_arrival_roll(seed, 4u, day, wait, &op);
            check(kind == sim_arrival_roll(seed, 3u, day, wait, &op), "schedule: the roll repeats");
            if ((kind != SIM_ARRIVE_NONE) && (other != SIM_ARRIVE_NONE)) { same++; }
            if (kind == SIM_ARRIVE_NONE) { continue; }
            check(kind == SIM_ARRIVE_FRESH_DROP, "schedule: only built rows come");
            check((people >= 1) && (people <= 3), "schedule: 1-3 people");
            if ((people >= 1) && (people <= 3)) { sizes[people]++; }
            arrivals++;
            if (!any) {
                if (day < first_min) { first_min = day; }
            } else {
                gaps++;
                gap_sum += day - last;
                if ((day - last) > max_gap) { max_gap = day - last; }
            }
            any  = 1;
            last = day;
            wait = 0u;
        }
        check(any, "schedule: every island gets someone within five years");
    }
    (void)printf("arrivals: %u in %u island-years, mean gap %u.%02u days, longest %u, "
                 "earliest first on day %u, sizes 1:%u 2:%u 3:%u\n",
                 arrivals, 400u * YEARS, gap_sum / (gaps ? gaps : 1u),
                 ((gap_sum * 100u) / (gaps ? gaps : 1u)) % 100u, max_gap, first_min,
                 sizes[1], sizes[2], sizes[3]);
    check(first_min >= SIM_SEASON_DAYS, "schedule: never in the landing season");
    check(max_gap <= 35u, "schedule: the long wait ends");
    check((gap_sum * 10u >= gaps * 60u) && (gap_sum * 10u <= gaps * 80u),
          "schedule: about one a season (6-8 days between)");
    check((sizes[1] > 0u) && (sizes[2] > 0u) && (sizes[3] > 0u), "schedule: every batch size comes");
    check(same * 3u < arrivals, "schedule: another island's days are its own");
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

/* Up to the dawn of `day` with the clock at `wait`, and through it. */
static void dawn(uint32_t day, uint16_t wait)
{
    g_s.tick     = (day * SIM_DAY_TICKS) - 1u;
    g_s.arr_wait = wait;
    tick();
}

static void t_landing(void)
{
    int n0;

    build();
    tick();   /* tick 1: the founders wake in the record */
    n0 = g_s.pawn_n;
    dawn(SIM_SEASON_DAYS - 1u, 60u);
    check(g_s.pawn_n == n0, "landing: a certain clock still brings nobody in the landing season");
    check(g_s.arr_wait == 60u, "landing: the clock does not run in it");
    dawn(SIM_SEASON_DAYS, 0u);
    check(g_s.arr_wait == 1u || g_s.arr_count == 1u, "landing: after it, the clock runs");
}

static void t_arrive(void)
{
    rng_t    grade;
    int      n0;
    int      p;
    int      q;
    int      fresh = -1;
    int      acts;

    build();
    tick();
    n0    = g_s.pawn_n;
    grade = g_s.grade_rng;
    dawn(20u, 34u);   /* wait 35 at this dawn: certain */
    check(g_s.pawn_n > n0 && g_s.pawn_n <= n0 + 3, "arrive: 1-3 people land");
    check((g_s.arr_wait == 0u) && (g_s.arr_count == 1u), "arrive: the clock resets and counts");
    check((grade.state == g_s.grade_rng.state) && (grade.inc == g_s.grade_rng.inc),
          "arrive: its own stream; the colony's draws do not move");
    for (p = n0; p < g_s.pawn_n; ++p) {
        const pawn_t *pw = &g_s.pawn[p];

        check((pw->alive != 0u) && (pw->joined == 0u) && (pw->found == 0u),
              "arrive: an unfound, living stranger");
        check(sim_pawn_arrival(&g_s, p) == SIM_ARRIVE_FRESH_DROP, "arrive: marked a fresh drop");
        check(sim_arrival_unlearned(&g_s, p), "arrive: the colony does not know yet");
        check((unsigned)world_band(&g_w, (int)pw->tile) >= (unsigned)g_w.site.tide_bands + 1u,
              "arrive: on ground the spring tide never reaches");
        check(pw->wake_tile == pw->tile, "arrive: wakes where it lands");
        for (q = 0; q < g_s.pawn_n; ++q) {
            if (q != p) { check(g_s.pawn[q].tile != pw->tile, "arrive: nobody else on the tile"); }
        }
        if (fresh < 0) { fresh = p; }
    }
    check(chron_count((uint8_t)EV_ARRIVED) == 0, "chronicle: nothing yet");
    if (fresh < 0) { return; }

    /* Anything the stranger does is held back until the colony knows. */
    acts = chron_count((uint8_t)EV_FIRE_LIT);
    sim_chron(&g_s, (uint8_t)EV_FIRE_LIT, fresh, -1, g_s.pawn[fresh].tile, 0);
    check(chron_count((uint8_t)EV_FIRE_LIT) == acts, "chronicle: an unlearned stranger's deed waits");

    /* A stranger behaves as strangers do: it keeps to its own patch. */
    for (q = 0; q < 600; ++q) { tick(); }
    check(g_s.pawn[fresh].joined == 0u, "stranger: nobody rallied it");

    /* The leader walks up: the colony learns, and the record says so once. */
    g_s.pawn[0].tile      = g_s.pawn[fresh].tile + 1;
    g_s.pawn[0].prev_tile = g_s.pawn[0].tile;
    g_s.pawn[0].path.len  = 0;
    tick();
    tick();
    check(g_s.pawn[fresh].found != 0u, "found: the stranger is found");
    check(!sim_arrival_unlearned(&g_s, fresh), "found: the colony knows now");
    check(chron_count((uint8_t)EV_ARRIVED) >= 1, "chronicle: the arrival is written on learning");
    sim_arrival_learn(&g_s, fresh, 0);
    sim_chron(&g_s, (uint8_t)EV_FIRE_LIT, fresh, -1, g_s.pawn[fresh].tile, 0);
    check(chron_count((uint8_t)EV_FIRE_LIT) == acts + 1, "chronicle: its deeds are written now");
}

/* NO PUSH FOR A LONE SURVIVOR: the same dawn brings the same people to the
 * same ground whether the colony is three or one. */
static void t_lonely(void)
{
    int32_t tiles[4] = { -1, -1, -1, -1 };
    int     n_full;
    int     n_lone;
    int     p;

    build();
    tick();
    dawn(20u, 34u);
    n_full = g_s.pawn_n;
    for (p = 3; (p < n_full) && (p < 7); ++p) { tiles[p - 3] = g_s.pawn[p].tile; }

    build();
    tick();
    for (p = 1; p < g_s.pawn_n; ++p) { g_s.pawn[p].alive = 0u; }
    dawn(20u, 34u);
    n_lone = g_s.pawn_n;
    check(n_full == n_lone, "lonely: as many come to a colony of one");
    for (p = 3; (p < n_lone) && (p < 7); ++p) {
        check(g_s.pawn[p].tile == tiles[p - 3], "lonely: to the same ground");
    }
}

static void t_save(void)
{
    static uint8_t payload[SAVE_PAYLOAD_V38_MAX];
    save_header_t  head;
    FILE          *fh;
    size_t         len;
    size_t         i;
    uint32_t       h = 2166136261u;
    int            n;

    build();
    tick();
    dawn(20u, 34u);
    n = g_s.pawn_n;
    g_s.arr_wait = 9u;
    check(save_write(&g_w, &g_s, SAV, 1u) == SAVE_OK, "save: written");
    g_s.arr_wait  = 0u;
    g_s.arr_count = 0u;
    g_s.pawn[n - 1].arrived = 0u;
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "save: read");
    check((g_s.arr_wait == 9u) && (g_s.arr_count == 1u), "save: the clock comes back");
    check(sim_pawn_arrival(&g_s, n - 1) == SIM_ARRIVE_FRESH_DROP, "save: how they came comes back");
    check(sim_arrival_unlearned(&g_s, n - 1), "save: and that nobody knows yet");
    check(sim_pawn_arrival(&g_s, 0) == SIM_ARRIVE_NONE, "save: a founder stays a founder");

    /* As schema 30 wrote it: no arrival block. The clock has run since the
     * landing season ended, and nobody has come. */
    fh = fopen(SAV, "rb");
    check(fh != NULL, "v30: reopened");
    if (fh == NULL) { return; }
    check(fread(&head, sizeof head, 1u, fh) == 1u, "v30: header");
    len = (size_t)head.payload_bytes;
    check((len <= sizeof payload) && (fread(payload, len, 1u, fh) == 1u), "v30: payload");
    (void)fclose(fh);
    len -= SAVE_ARRIVAL_BYTES + SAVE_WRECK_BYTES + SAVE_STORM_BYTES + SAVE_TALE_BYTES;
    for (i = 0u; i < len; ++i) { h ^= (uint32_t)payload[i]; h *= 16777619u; }
    head.save_schema   = 30u;
    head.payload_bytes = (uint32_t)len;
    head.checksum      = h;
    fh = fopen(SAV, "wb");
    check(fh != NULL, "v30: rewritten");
    if (fh == NULL) { return; }
    check((fwrite(&head, sizeof head, 1u, fh) == 1u) && (fwrite(payload, len, 1u, fh) == 1u),
          "v30: bytes");
    (void)fclose(fh);
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "v30: migrates and loads");
    check(g_s.arr_wait == (uint16_t)(20u - SIM_SEASON_DAYS + 1u), "v30: the clock since the landing season");
    check(g_s.arr_count == 0u, "v30: nobody has come");
    check(sim_pawn_arrival(&g_s, n - 1) == SIM_ARRIVE_NONE, "v30: everyone a founder");
    (void)remove(SAV);
}

int main(void)
{
    (void)printf("arrivals\n");
    t_table();
    t_odds();
    t_schedule();
    t_landing();
    t_arrive();
    t_lonely();
    t_save();
    (void)remove(CHRON);
    if (fails != 0) { (void)printf("arrivals: %d FAILED\n", fails); return 1; }
    (void)printf("arrivals: ok\n");
    return 0;
}
