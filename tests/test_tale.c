/* THE NIGHT'S STORY: who will talk, when, how much, and that it is saved.
 *
 * Three people sit at a lit fire on a flat, dry world, with the clock set by
 * hand (tests/test_talk.c's stage). */

#include <stdio.h>
#include <string.h>

#include "arena.h"
#include "chron.h"
#include "conn.h"
#include "path.h"
#include "save.h"
#include "sim.h"
#include "vis.h"
#include "world.h"
#include "worldgen.h"

#define CHRON "build/test_tale.chron"
#define SAV   "build/test_tale.sav"

static int fails;

static void check(int cond, const char *what)
{
    if (!cond) { (void)printf("    FAIL: %s\n", what); fails++; }
}

static world_t g_w;
static sim_t   g_s;

#define FIRE_AT world_idx(30, 30)

static void evening(uint32_t day)
{
    g_s.tick = (day * SIM_DAY_TICKS) + SIM_SUNSET_TICK + 100u;
}

static void fire_world(void)
{
    static const int AT[3][2] = { { 29, 30 }, { 31, 30 }, { 30, 31 } };
    int i;
    int k;

    arena_reset();
    check(world_init(&g_w, 7u), "world allocates");
    check(conn_init() && path_init() && chron_init(), "subsystems allocate");
    chron_set_next_id(1u);
    chron_set_run_ordinal(1u);
    (void)remove(CHRON);
    worldgen_build(&g_w);
    for (i = 0; i < WORLD_CELLS; ++i) {
        int col = i % WORLD_W;
        int row = i / WORLD_W;
        int sea = (col < WORLD_MARGIN) || (row < WORLD_MARGIN) ||
                  (col >= WORLD_W - WORLD_MARGIN) || (row >= WORLD_H - WORLD_MARGIN);

        g_w.kind[i]  = (uint8_t)(sea ? K_SEA : K_FLOOR);
        g_w.desig[i] = DESIG_NONE;
        g_w.prop[i]  = (uint8_t)PROP_NONE;
        g_w.wood[i]  = 0u;
        g_w.wet[i]   = 0u;
        world_set_band(&g_w, i, 10u);
    }
    g_w.spawn_n = 0u;
    g_w.seep_n  = 1u;
    g_w.seep[0] = (int32_t)world_idx(40, 40);
    g_w.seep_spoil[0] = 0u;
    vis_clear(g_w.vis);
    for (i = 0; i < 3; ++i) { g_w.kind[world_idx(AT[i][0], AT[i][1])] = (uint8_t)K_PAWN; }
    conn_rebuild(&g_w);
    check(sim_init(&g_s, &g_w, CHRON), "sim_init");
    sim_set_leader(&g_s, 0);
    sim_join_all(&g_s);
    for (i = 0; i < g_s.pawn_n; ++i) {
        for (k = 0; k < NEED_COUNT; ++k) { g_s.pawn[i].need[k] = (uint16_t)SIM_NEED_MAX; }
    }
    g_w.wood[FIRE_AT] = (uint8_t)SIM_FIRE_LIGHT_WOOD;
    check(sim_light_fire(&g_s, &g_w, (int32_t)FIRE_AT), "the fire is lit");
    g_s.fire.fuel = 60000u;
}

static int state(int p) { return sim_tale_state(&g_s, &g_w, p); }

static int told(int *whole)
{
    chron_cursor_t cur;
    chron_filter_t f;
    chron_event_t  ev;
    int            n = 0;

    *whole = 0;
    (void)memset(&f, 0, sizeof f);
    f.type = (uint8_t)EV_TALE;
    if (!chron_cursor_open(&cur, CHRON, &f)) { return -1; }
    while (chron_cursor_next(&cur, &ev)) {
        if (ev.type != (uint8_t)EV_TALE) { continue; }
        n++;
        if ((int)ev.magnitude == (SIM_TALE_NIGHTS - 1)) { (*whole)++; }
    }
    chron_cursor_close(&cur);
    return n;
}

static void t_nights(void)
{
    int      whole = 0;
    uint32_t d;

    (void)printf("  one person, one part, one night\n");
    fire_world();
    g_s.tick = SIM_SUNSET_TICK - 100u;
    check(state(1) == TALE_NONE, "not by day");
    evening(0u);
    check((state(1) == TALE_OPEN) && (state(2) == TALE_OPEN), "after dark either will talk");
    check(state(0) == TALE_NONE, "the leader has company, so not his own");
    check(sim_tale_tell(&g_s, &g_w, 1) == 0, "the first part");
    check((state(1) == TALE_TOLD_TONIGHT) && (state(2) == TALE_TOLD_TONIGHT),
          "and that is the night's one, for both");
    check(sim_tale_tell(&g_s, &g_w, 2) == -1, "the other is not to be had");
    g_s.tick = SIM_DAY_TICKS - 10u;
    check(state(2) != TALE_OPEN, "nor before the same dawn");
    for (d = 1u; d < (uint32_t)SIM_TALE_NIGHTS; ++d) {
        evening(d);
        check(sim_tale_tell(&g_s, &g_w, 1) == (int)d, "the next part, the next night");
    }
    evening(9u);
    check(state(1) == TALE_ALL_TOLD, "then it is all told");
    check(state(2) == TALE_OPEN, "and the other has all of theirs");
    check(chron_flush(CHRON), "record written");
    check((told(&whole) == SIM_TALE_NIGHTS) && (whole == 1), "each is in the record");
}

static void t_who(void)
{
    (void)printf("  survival first\n");
    fire_world();
    evening(1u);
    g_s.pawn[1].need[NEED_THIRST] = (uint16_t)(SIM_NEED_LOW - 1u);
    check(state(1) == TALE_THIRSTY, "parched: water first");
    g_s.pawn[1].need[NEED_THIRST] = (uint16_t)SIM_NEED_MAX;
    g_s.pawn[1].need[NEED_HUNGER] = 0u;
    check(state(1) == TALE_HUNGRY, "starving: food first");
    g_s.pawn[1].need[NEED_HUNGER] = (uint16_t)SIM_NEED_MAX;
    g_s.pawn[1].need[NEED_REST] = 0u;
    check(state(1) == TALE_TIRED, "done in: sleep first");
    g_s.pawn[1].need[NEED_REST] = (uint16_t)SIM_NEED_MAX;
    check(state(1) == TALE_OPEN, "well: he talks");
    g_s.pawn[1].joined = 0u;
    check(state(1) == TALE_NONE, "a stranger does not");
    check(state(2) == TALE_MISSING, "nor does anyone while one of us is lost");
    g_s.pawn[1].alive = 0u;
    check(state(2) == TALE_OPEN, "the dead hold nobody up");
    g_s.pawn[1].alive = 1u;
    g_s.pawn[1].joined = 1u;
    g_s.pawn[1].alive = 0u;
    check(state(1) == TALE_NONE, "nor the dead");
    g_s.pawn[1].alive = 1u;
    g_s.pawn[1].need_act = (uint8_t)NEED_ACT_SLEEP;
    check(state(1) == TALE_NONE, "nor a sleeper");
    g_s.pawn[1].need_act = (uint8_t)NEED_ACT_NONE;
    g_s.pawn[0].tile = (int32_t)world_idx(50, 50);
    check(state(1) == TALE_NONE, "nor to a leader who is not at the fire");
}

static void t_alone(void)
{
    int whole = 0;

    (void)printf("  alone at the fire\n");
    fire_world();
    evening(0u);
    g_s.pawn[1].joined = 0u;
    g_s.pawn[1].tile   = (int32_t)world_idx(50, 50);
    g_s.pawn[2].joined = 0u;
    g_s.pawn[2].tile   = (int32_t)world_idx(52, 50);
    check(state(0) == TALE_OPEN, "nobody found yet: he may sit by himself");
    g_s.pawn[0].need[NEED_THIRST] = 0u;
    check(state(0) == TALE_THIRSTY, "but not dry");
    g_s.pawn[0].need[NEED_THIRST] = (uint16_t)SIM_NEED_MAX;
    check(sim_tale_tell(&g_s, &g_w, 0) == 0, "the first part of his own");
    check(state(0) == TALE_TOLD_TONIGHT, "one a night");
    check(chron_flush(CHRON), "record written");
    check(told(&whole) <= 0, "nobody heard, so it is not in the record");
    evening(1u);
    g_s.pawn[1].joined = 1u;
    g_s.pawn[1].tile   = (int32_t)world_idx(31, 30);
    check(state(0) == TALE_NONE, "with somebody up it is theirs");
    g_s.pawn[1].need_act = (uint8_t)NEED_ACT_SLEEP;
    check(state(0) == TALE_OPEN, "and his again once they sleep");
}

static void t_saved(void)
{
    static uint8_t payload[SAVE_PAYLOAD_V38_MAX];
    save_header_t  head;
    FILE          *fh;
    uint32_t       h = 2166136261u;
    uint32_t       before;
    uint32_t       hash;
    size_t         len;
    size_t         i;

    (void)printf("  saved, and a save from before them loads\n");
    fire_world();
    evening(2u);
    before = sim_hash(&g_s, &g_w);
    check(sim_tale_tell(&g_s, &g_w, 2) == 0, "told");
    hash = sim_hash(&g_s, &g_w);
    check(hash != before, "the hash sees it");
    check(save_write(&g_w, &g_s, SAV, 1u) == SAVE_OK, "written");
    g_s.tale[2] = 0u;
    g_s.tale_night = 0u;
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "read");
    check((g_s.tale[2] == 1u) && (g_s.tale[1] == 0u) && (g_s.tale_night != 0u), "it comes back");
    check(sim_hash(&g_s, &g_w) == hash, "the same hash");

    /* As schema 37 wrote it: no story block. */
    fh = fopen(SAV, "rb");
    check(fh != NULL, "v37: reopened");
    if (fh == NULL) { return; }
    check(fread(&head, sizeof head, 1u, fh) == 1u, "v37: header");
    len = (size_t)head.payload_bytes;
    check((len <= sizeof payload) && (fread(payload, len, 1u, fh) == 1u), "v37: payload");
    (void)fclose(fh);
    len -= SAVE_TALE_BYTES;
    for (i = 0u; i < len; ++i) { h ^= (uint32_t)payload[i]; h *= 16777619u; }
    head.save_schema   = 37u;
    head.payload_bytes = (uint32_t)len;
    head.checksum      = h;
    fh = fopen(SAV, "wb");
    check(fh != NULL, "v37: rewritten");
    if (fh == NULL) { return; }
    check((fwrite(&head, sizeof head, 1u, fh) == 1u) && (fwrite(payload, len, 1u, fh) == 1u),
          "v37: bytes");
    (void)fclose(fh);
    check(save_read(&g_w, &g_s, SAV, NULL) == SAVE_OK, "v37: migrates and loads");
    check((g_s.tale[2] == 0u) && (g_s.tale_night == 0u), "v37: nothing told yet");
    (void)remove(SAV);
}

int main(void)
{
    (void)printf("  test_tale (the night's story)\n");
    t_nights();
    t_who();
    t_alone();
    t_saved();
    if (fails != 0) {
        (void)printf("  test_tale: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_tale: OK\n");
    return 0;
}
