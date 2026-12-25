/* TALK AT THE FIRE.
 *
 * A remark, not a conversation: one line, in one voice, at a lit fire
 * in the awake dark, and most nights nothing. The words are the writer's
 * (the text table); this file holds only when each may be said.
 * The table below is in the text's order and the game-layer test holds the
 * two together.
 *
 * WHAT A LINE NEEDS, read from the colony rather than invented:
 *   - the register: stable (`sim_colony_stable`) says only the personal
 *     lines; otherwise only the bare, practical ones;
 *   - whose it is: anyone's, or one origin's, so a colonist says only
 *     lines of the origin they were dealt;
 *   - the draft's "what has to be true", where the sim can read it. Where it
 *     cannot (rain, a clear night, a fall, a debt, distrust, a flare-up),
 *     the line is HELD: in the text, never said, until the sim
 *     has the thing it is about. Saying "LISTEN TO IT." on a dry night would
 *     be worse than never saying it.
 * A stable line is said once a run: they are confidences, not habits. A
 * practical one may come round again, but not twice running, except the
 * camp's, which is news and is said once. "Food is short" is news too, once
 * a spell: certain the first time it can be said after the store drops under
 * two days, then chance again until the store recovers.
 *
 * Deterministic and integer-only. The chances are a hash of the seed and the
 * tick rather than draws on the colony's rng, so talk moves nothing else. */

#include <string.h>

#include "chron.h"
#include "sim.h"
#include "sim_slice.h"

enum {
    TC_ANY = 0,        /* nothing beyond the register */
    TC_HELD,           /* the sim cannot yet read what it is about */
    TC_LEADER,         /* the leader's to say */
    TC_LEADER_SHORT,   /* the leader's, and the food is short */
    TC_SEEP_SALT,      /* the seep nearest the fire is spoiled */
    TC_FOOD_GONE,      /* under a day's eating left for everyone */
    TC_FOOD_SHORT,     /* under two days' eating for everyone */
    TC_HUNGRY_LIE,     /* food short, and the speaker is hungry */
    TC_OTHER_HUNGRIER, /* food short, and someone at the fire is hungrier */
    TC_SOMEONE_OUT,    /* a colonist is away from the fire */
    TC_FIRE_LOW,       /* the loose fire will not last to sunrise */
    TC_NEED_UNMET,     /* somebody in the colony is low on a need */
    TC_MILD_COLD,      /* somebody is cold on a site no colder than most */
    TC_FIRST_LIGHT,    /* waking, before the sun */
    TC_WINDY,          /* today's weather is windy */
    TC_CALM,           /* today's sea is calm */
    TC_SEASONED,       /* owed by practice, said by `seasoned_remark`, never drawn */
    TC_CAMP_READY      /* the camp's gate is open and no camp is begun; once a run */
};

typedef struct {
    uint8_t origin;   /* 0 anyone, else 1..SIM_ORIGINS */
    uint8_t stable;   /* 1: the personal register */
    uint8_t cond;     /* TC_* */
    uint8_t lng;      /* stable for a long while (SIM_TALK_LONG_HOLD) */
    int8_t  after;    /* said only once this line has been, another night */
    uint8_t reply;    /* has an answer in the text */
} talk_line_t;

#define FIRST_STABLE 26   /* the first stable line; talk_said's bit 0 */

static const talk_line_t LINES[SIM_TALK_LINES] = {
    /* STRUGGLING, anyone */
    { 0, 0, TC_SEEP_SALT,      0, -1, 0 },  /*  0 THE SEEP'S SALT AGAIN. */
    { 0, 0, TC_HELD,           0, -1, 0 },  /*  1 WE NEED WOOD BEFORE DARK. (said in the dark) */
    { 0, 0, TC_FOOD_GONE,      0, -1, 0 },  /*  2 THAT'S THE LAST OF IT. */
    { 0, 0, TC_HELD,           0, -1, 0 },  /*  3 TIDE'S HIGHER THAN YESTERDAY. */
    { 0, 0, TC_LEADER,         0, -1, 0 },  /*  4 NOBODY GO OUT ALONE. */
    { 0, 0, TC_SOMEONE_OUT,    0, -1, 0 },  /*  5 I DIDN'T SEE HIM COME BACK. */
    { 0, 0, TC_LEADER_SHORT,   0, -1, 0 },  /*  6 WE EAT IN THE MORNING. */
    { 0, 0, TC_HUNGRY_LIE,     0, -1, 0 },  /*  7 I'M NOT HUNGRY. */
    { 0, 0, TC_FIRE_LOW,       0, -1, 0 },  /*  8 SLEEP. I'LL SIT UP. */
    { 0, 0, TC_HELD,           0, -1, 0 },  /*  9 IT'LL BE WET BY SECOND TIDE. */
    /* STRUGGLING, one origin's comparison */
    { 3, 0, TC_HELD,           0, -1, 0 },  /* 10 WE HAD SLUICES FOR THIS. */
    { 1, 0, TC_WINDY,          0, -1, 0 },  /* 11 THAT'S A BAD RACK WIND. */
    { 2, 0, TC_MILD_COLD,      0, -1, 0 },  /* 12 IT'S NOT EVEN COLD YET. */
    { 4, 0, TC_HELD,           0, -1, 0 },  /* 13 AT HOME THE SUN DRIES IT. */
    { 4, 0, TC_HELD,           0, -1, 0 },  /* 14 WE'D HAVE A BELL FOR THIS. */
    { 4, 0, TC_FIRE_LOW,       0, -1, 0 },  /* 15 HOW LONG DOES THIS DARK LAST? */
    { 5, 0, TC_NEED_UNMET,     0, -1, 0 },  /* 16 SOMEONE SHOULD SEE TO THAT. */
    { 5, 0, TC_HELD,           0, -1, 0 },  /* 17 WE HAD PEOPLE FOR THIS. */
    { 6, 0, TC_SEEP_SALT,      0, -1, 0 },  /* 18 THAT'S A MONTH AT HOME. */
    { 6, 0, TC_HELD,           0, -1, 0 },  /* 19 CHECK WHO'S BEEN AT IT. */
    { 7, 0, TC_HELD,           0, -1, 0 },  /* 20 AT HOME THAT FALL KILLS YOU. */
    { 7, 0, TC_HELD,           0, -1, 0 },  /* 21 NOBODY CARRIES ME HERE. */
    { 8, 0, TC_FIRE_LOW,       0, -1, 0 },  /* 22 WE DRAW FOR IT. */
    { 8, 0, TC_FOOD_SHORT,     0, -1, 0 },  /* 23 EQUAL SHARES. EVERYONE. */
    { 9, 0, TC_OTHER_HUNGRIER, 0, -1, 0 },  /* 24 I'LL TRADE YOU MY SHARE. */
    { 9, 0, TC_HELD,           0, -1, 0 },  /* 25 YOU OWE ME A MORNING. */
    /* STABLE, origin one */
    { 1, 1, TC_ANY,            0, -1, 0 },  /* 26 MY SISTER STILL HAS THE LOT. */
    { 1, 1, TC_ANY,            0, 26, 0 },  /* 27 SHE'LL HAVE HAD A GOOD YEAR. */
    { 1, 1, TC_ANY,            0, -1, 0 },  /* 28 WE COUNTED BEFORE WE SWAM. */
    { 1, 1, TC_WINDY,          0, -1, 0 },  /* 29 I MISS THE RACKS IN WIND. */
    { 1, 1, TC_HELD,           0, -1, 1 },  /* 30 THEY ASKED. I ANSWERED. (distrust) */
    { 1, 1, TC_HELD,           0, -1, 0 },  /* 31 EVERYONE KNEW WHERE I SAT. */
    /* origin two */
    { 2, 1, TC_ANY,            0, -1, 0 },  /* 32 NOBODY LOCKS ANYONE UP THERE. */
    { 2, 1, TC_ANY,            0, 32, 0 },  /* 33 THEY JUST TAKE YOU OUT. */
    { 2, 1, TC_ANY,            1, -1, 1 },  /* 34 MY BOY WOULD BE NINE NOW. */
    { 2, 1, TC_HELD,           0, -1, 0 },  /* 35 IT WAS ONCE. ONE TIME. (a flare) */
    { 2, 1, TC_HELD,           0, -1, 0 },  /* 36 ASK SOMEONE WHO WAS THERE. */
    { 2, 1, TC_ANY,            0, -1, 0 },  /* 37 SOFT VOICES. ALL OF THEM. */
    /* origin three */
    { 3, 1, TC_ANY,            0, -1, 0 },  /* 38 MY DAUGHTER HAD A JOB. */
    { 3, 1, TC_ANY,            0, 38, 0 },  /* 39 SHE DIDN'T HAVE TO COME. */
    { 3, 1, TC_ANY,            0, -1, 0 },  /* 40 WE DRAINED THAT WHOLE BAY. */
    { 3, 1, TC_ANY,            0, -1, 0 },  /* 41 IT WAS ALL DONE ON PAPER. */
    { 3, 1, TC_ANY,            1, -1, 1 },  /* 42 SOMEONE WILL NOTICE. */
    { 3, 1, TC_ANY,            1, -1, 0 },  /* 43 I PUT MY NAME AT THE TOP. */
    { 3, 1, TC_ANY,            1, 43, 0 },  /* 44 FOUR HUNDRED SIGNED IT. */
    /* origin four */
    { 4, 1, TC_ANY,            0, -1, 0 },  /* 45 SIX YEARS. THEN I GO HOME. */
    { 4, 1, TC_FIRST_LIGHT,    0, -1, 0 },  /* 46 THAT'S ANOTHER ONE MARKED. */
    { 4, 1, TC_HELD,           0, -1, 0 },  /* 47 I'D NEVER SEEN A WHOLE NIGHT. (clear) */
    { 4, 1, TC_ANY,            1, 45, 1 },  /* 48 THE BOOK'S NEVER BEEN WRONG. */
    /* origin five */
    { 5, 1, TC_ANY,            0, -1, 0 },  /* 49 I HAD A SEAT AT THE TABLE. */
    { 5, 1, TC_ANY,            0, -1, 0 },  /* 50 TWELVE YEARS, THE COURT SAID. */
    { 5, 1, TC_ANY,            1, -1, 1 },  /* 51 MY BROTHER WON'T LAST LONG. */
    /* origin six */
    { 6, 1, TC_ANY,            0, -1, 0 },  /* 52 IT RAINED ONCE. I WAS SIX. */
    { 6, 1, TC_HELD,           0, -1, 0 },  /* 53 LISTEN TO IT. (rain) */
    { 6, 1, TC_ANY,            1, -1, 0 },  /* 54 I'D DO IT AGAIN. */
    /* origin seven */
    { 7, 1, TC_ANY,            0, -1, 0 },  /* 55 I WAS MEASURED AT FOUR. */
    { 7, 1, TC_ANY,            0, 55, 0 },  /* 56 MOTHER KNEW FROM THE START. */
    { 7, 1, TC_ANY,            0, -1, 1 },  /* 57 IT WAS THE RIGHT THING. */
    /* origin eight */
    { 8, 1, TC_ANY,            0, -1, 0 },  /* 58 EVERYONE KNEW EVERYONE. */
    { 8, 1, TC_ANY,            0, -1, 0 },  /* 59 I WATCHED THEM GO EVERY YEAR. */
    { 8, 1, TC_HELD,           0, -1, 0 },  /* 60 I VOTED FOR THE DRAW. (a close shortage) */
    /* origin nine */
    { 9, 1, TC_CALM,           0, -1, 0 },  /* 61 THE FLOOR MOVED AT HOME. (calm sea) */
    { 9, 1, TC_ANY,            0, -1, 0 },  /* 62 MY KIDS' NAME IS CLEAN. */
    { 9, 1, TC_ANY,            1, 62, 0 },  /* 63 I HOPE THE MONEY WENT IN. */
    /* origin ten: SPENT */
    { 10, 1, TC_ANY,            0, -1, 0 },  /* 64 I HAD MY YEARS. THAT'S FAIR. */
    { 10, 1, TC_ANY,            0, -1, 0 },  /* 65 NOBODY KEEPS THE OLD ONES. */
    { 10, 1, TC_ANY,            1, -1, 1 },  /* 66 I'M NOT SORRY. MY TURN CAME. */
    /* origin eleven: FORFEIT */
    { 11, 1, TC_ANY,            0, -1, 0 },  /* 67 MY OWN SIDE SIGNED ME AWAY. */
    { 11, 1, TC_ANY,            0, -1, 1 },  /* 68 I FOUGHT FOR THEM ONCE. */
    { 11, 1, TC_ANY,            1, -1, 0 },  /* 69 PEACE COST THEM NOTHING. */
    /* origin twelve: CARRIER */
    { 12, 1, TC_ANY,            0, -1, 0 },  /* 70 SIT AS CLOSE AS YOU LIKE. */
    { 12, 1, TC_ANY,            0, -1, 0 },  /* 71 NOBODY EVER SAID WHAT I HAD. */
    { 12, 1, TC_ANY,            1, -1, 1 },  /* 72 MAYBE IT WAS NEVER TRUE. */
    /* origin thirteen: MISFILED */
    { 13, 1, TC_ANY,            0, -1, 0 },  /* 73 IT WAS THE WRONG NAME. */
    { 13, 1, TC_ANY,            0, -1, 0 },  /* 74 I TOLD THEM. NO ONE LISTENED. */
    { 13, 1, TC_ANY,            1, -1, 1 },  /* 75 NO ONE HERE CAN FIX THE LIST. */
    /* origin fourteen: FOLLOWER */
    { 14, 1, TC_ANY,            0, -1, 0 },  /* 76 I WASN'T SENT. I FOLLOWED. */
    { 14, 1, TC_ANY,            0, -1, 0 },  /* 77 NOBODY MADE ME COME. */
    { 14, 1, TC_ANY,            1, -1, 0 },  /* 78 I CHOSE IT. NOBODY ELSE DID. */
    /* STRUGGLING, anyone: the top step of practice reached */
    { 0, 0, TC_SEASONED,       0, -1, 0 },  /* 79 I KNOW THIS GROUND NOW. */
    /* STRUGGLING, anyone: the colony has what a camp needs */
    { 0, 0, TC_CAMP_READY,     0, -1, 0 },  /* 80 WE HAVE WHAT A CAMP NEEDS. */
};

#define SEASONED_LINE 79
#define CAMP_LINE     80

/* Every stable line has a bit, and the camp's line, which is said once. */
typedef char talk_said_fits[((SIM_TALK_LINES - FIRST_STABLE) <= (SIM_TALK_SAID_BYTES * 8))
                            ? 1 : -1];

/* A 32-bit mix (lowbias32): the chances are hashes, not rng draws. */
static uint32_t mix(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

int sim_pawn_origin(const world_t *world, int p)
{
    uint8_t deck[SIM_ORIGINS];
    int     i;

    if (p < 0) { return 0; }
    for (i = 0; i < SIM_ORIGINS; ++i) { deck[i] = (uint8_t)(i + 1); }
    /* Fisher-Yates, from the seed: the pool shuffled once per island. */
    for (i = SIM_ORIGINS - 1; i > 0; --i) {
        uint32_t j = mix(world->seed ^ (0x0F16u * (uint32_t)(i + 1))) % (uint32_t)(i + 1);
        uint8_t  t = deck[i];

        deck[i] = deck[j];
        deck[j] = t;
    }
    return (int)deck[p % SIM_ORIGINS];
}

int sim_origin_believes(int o)
{
    return (o == 3) || (o == 4) || (o == 5) || (o == 9);
}

int sim_talk_line_origin(int line)
{
    return ((line >= 0) && (line < SIM_TALK_LINES)) ? (int)LINES[line].origin : -1;
}

int sim_talk_line_stable(int line)
{
    return ((line >= 0) && (line < SIM_TALK_LINES)) ? (int)LINES[line].stable : -1;
}

int sim_talk_line_replies(int line)
{
    return ((line >= 0) && (line < SIM_TALK_LINES)) ? (int)LINES[line].reply : -1;
}

static int said(const sim_t *sim, int line)
{
    int b = line - FIRST_STABLE;

    if (b < 0) { return 0; }
    return (sim->talk_said[b / 8] >> (b % 8)) & 1;
}

static void mark_said(sim_t *sim, int line)
{
    int b = line - FIRST_STABLE;

    if (b < 0) { return; }
    sim->talk_said[b / 8] = (uint8_t)(sim->talk_said[b / 8] | (1u << (b % 8)));
}

/* Nights are counted from sunset, so the waking hours before dawn are the
 * same night as the evening before them. */
static uint16_t night_of(const sim_t *sim)
{
    return (uint16_t)(((sim->tick + SIM_DAY_TICKS - SIM_SUNSET_TICK) / SIM_DAY_TICKS) + 1u);
}

/* Awake, one of ours, and at a lit colony fire. */
static int at_the_fire(const sim_t *sim, int p)
{
    const pawn_t *pw = &sim->pawn[p];

    if ((pw->alive == 0u) || (pw->joined == 0u))            { return 0; }
    if (pw->need_act == (uint8_t)NEED_ACT_SLEEP)             { return 0; }
    return sim_at_fire(sim, pw->tile) ? 1 : 0;
}

static int32_t colony_fire(const sim_t *sim)
{
    int32_t at = sim_fire_tile(sim);

    if ((at < 0) && sim_hearth_lit(sim)) { at = sim->camp.centre; }
    return at;
}

static int seep_salt(const sim_t *sim, const world_t *world)
{
    int32_t fire = colony_fire(sim);
    int     best = -1;
    int     best_d = 0x7FFFFFFF;
    int     k;

    if (fire < 0) { return 0; }
    for (k = 0; k < (int)world->seep_n; ++k) {
        int dc = ((int)world->seep[k] % WORLD_W) - ((int)fire % WORLD_W);
        int dr = ((int)world->seep[k] / WORLD_W) - ((int)fire / WORLD_W);
        int d  = ((dc < 0) ? -dc : dc) + ((dr < 0) ? -dr : dr);

        if (d < best_d) { best = k; best_d = d; }
    }
    return (best >= 0) && (world->seep_spoil[best] != 0u);
}

static int fire_low(const sim_t *sim)
{
    uint32_t left = SIM_DAY_TICKS - sim_day_tick(sim);

    return (sim->fire.fuel > 0u) && ((uint32_t)sim->fire.fuel < left);
}

static int anyone(const sim_t *sim, int need, uint32_t below, int except, int at_fire)
{
    int p;

    for (p = 0; p < sim->pawn_n; ++p) {
        const pawn_t *pw = &sim->pawn[p];

        if ((p == except) || (pw->alive == 0u) || (pw->joined == 0u)) { continue; }
        if ((at_fire != 0) && (at_the_fire(sim, p) == 0))            { continue; }
        if ((uint32_t)pw->need[need] < below)                        { return 1; }
    }
    return 0;
}

static int need_unmet(const sim_t *sim)
{
    int k;

    for (k = 0; k < NEED_COUNT; ++k) {
        if (anyone(sim, k, SIM_NEED_LOW, -1, 0) != 0) { return 1; }
    }
    return 0;
}

static int cond_holds(const sim_t *sim, const world_t *world, int cond, int sp)
{
    uint32_t days   = sim_colony_food_days(sim, world);
    int      short_ = (days < SIM_TALK_SHORT_DAYS) ? 1 : 0;
    int      p;

    switch (cond) {
    case TC_ANY:            return 1;
    case TC_LEADER:         return sp == sim->leader;
    case TC_LEADER_SHORT:   return (sp == sim->leader) && (short_ != 0);
    case TC_SEEP_SALT:      return seep_salt(sim, world);
    case TC_FOOD_GONE:      return days < SIM_TALK_GONE_DAYS;
    case TC_FOOD_SHORT:     return short_;
    case TC_HUNGRY_LIE:
        return (short_ != 0) && ((uint32_t)sim->pawn[sp].need[NEED_HUNGER] < SIM_NEED_SEEK);
    case TC_OTHER_HUNGRIER:
        return (short_ != 0) &&
               (anyone(sim, NEED_HUNGER, (uint32_t)sim->pawn[sp].need[NEED_HUNGER], sp, 1) != 0);
    case TC_SOMEONE_OUT:
        for (p = 0; p < sim->pawn_n; ++p) {
            const pawn_t *pw = &sim->pawn[p];

            if ((p == sp) || (pw->alive == 0u) || (pw->joined == 0u)) { continue; }
            if (!sim_at_fire(sim, pw->tile)) { return 1; }
        }
        return 0;
    case TC_FIRE_LOW:       return fire_low(sim);
    case TC_NEED_UNMET:     return need_unmet(sim);
    case TC_MILD_COLD:
        return (sim_cold_16(sim, world) <= 16u) &&
               (anyone(sim, NEED_WARMTH, SIM_NEED_LOW, -1, 0) != 0);
    case TC_FIRST_LIGHT:    return sim_day_tick(sim) >= SIM_WAKE_TICK;
    case TC_WINDY:          return sim_weather(sim, world) == SITE_DAY_WINDY;
    case TC_CALM:           return sim_weather(sim, world) == SITE_DAY_CALM;
    case TC_CAMP_READY:
        return (sim->camp.state == (uint8_t)CAMP_NONE) && sim_camp_gate_open(sim);
    default:                return 0;   /* TC_HELD */
    }
}

/* `fresh`: said as news, so "not twice running" does not hold it back. */
static int line_open_ex(const sim_t *sim, const world_t *world, int line, int sp,
                        int origin, int stable, int fresh)
{
    const talk_line_t *l = &LINES[line];

    if ((int)l->stable != stable)                             { return 0; }
    if ((l->origin != 0u) && ((int)l->origin != origin))      { return 0; }
    if (stable != 0) {
        if (said(sim, line) != 0)                             { return 0; }
        if ((l->after >= 0) && (said(sim, (int)l->after) == 0)) { return 0; }
        if ((l->lng != 0u) && (sim_stable_run(sim) < SIM_TALK_LONG_HOLD)) { return 0; }
    } else if ((fresh == 0) && ((int)sim->talk_last == (line + 1))) {
        return 0;
    } else if ((line == CAMP_LINE) && (said(sim, line) != 0)) {
        return 0;
    }
    return cond_holds(sim, world, (int)l->cond, sp);
}

static int line_open(const sim_t *sim, const world_t *world, int line, int sp,
                     int origin, int stable)
{
    return line_open_ex(sim, world, line, sp, origin, stable, 0);
}

/* The four "food is short" lines: the news a short spell owes once. */
static int food_short_line(int line)
{
    int c = (int)LINES[line].cond;

    return (c == TC_LEADER_SHORT) || (c == TC_HUNGRY_LIE) ||
           (c == TC_FOOD_SHORT) || (c == TC_OTHER_HUNGRIER);
}

/* The spell's food-short line is owed and this speaker has one to say. A
 * new spell's line is news even if the last spell's was the last remark. */
static int short_owed(const sim_t *sim, const world_t *world, int sp, int origin,
                      int stable)
{
    int i;

    if (sim->talk_short_told != 0u) { return 0; }
    for (i = 0; i < SIM_TALK_LINES; ++i) {
        if (food_short_line(i) &&
            (line_open_ex(sim, world, i, sp, origin, stable, 1) != 0)) {
            return 1;
        }
    }
    return 0;
}

static void record(sim_t *sim, int sp, int rp, int line)
{
    chron_event_t ev;

    (void)memset(&ev, 0, sizeof ev);
    ev.tick      = sim->tick;
    ev.type      = (uint8_t)EV_FIRE_REMARK;
    ev.magnitude = (int16_t)line;
    ev.place     = (uint16_t)sim->pawn[sp].tile;
    ev.actor     = chron_ref_for(ent_key_make(chron_run_ordinal(), sim->pawn[sp].id));
    if (rp >= 0) {
        ev.target = chron_ref_for(ent_key_make(chron_run_ordinal(), sim->pawn[rp].id));
    }
    chron_record(&ev, sim->chron_path);
}

/* THE TOP STEP OF PRACTICE, SAID ONCE. The first evening someone who owes it
 * is at the fire with company, they say it: it is news, not chance, so it
 * takes the night's one remark ahead of the draw. */
static int seasoned_remark(sim_t *sim, uint16_t night)
{
    int n = 0;
    int sp = -1;
    int k;

    for (k = 0; k < sim->pawn_n; ++k) {
        if (at_the_fire(sim, k) == 0) { continue; }
        n++;
        if ((sp < 0) && (sim->pawn[k].prac_told == (uint8_t)PRAC_TOLD_OWED)) { sp = k; }
    }
    if ((sp < 0) || (n < 2)) { return 0; }
    sim->pawn[sp].prac_told = (uint8_t)PRAC_TOLD_SAID;
    sim->talk_night = night;
    sim->talk_last  = (uint8_t)(SEASONED_LINE + 1);
    sim->talk_remarks++;
    sim_tell(sim, (uint8_t)SEV_FIRE_REMARK, sp, sim->pawn[sp].tile, (int16_t)SEASONED_LINE);
    record(sim, sp, -1, SEASONED_LINE);
    return 1;
}

void sim_talk_tick(sim_t *sim, const world_t *world)
{
    int      at[SIM_MAX_PAWNS];
    int      n = 0;
    int      stable;
    uint32_t h;
    int      k;
    int      first;
    int      camp_due = 0;
    int      short_due = 0;
    int      owed;
    uint16_t night;

    if ((sim->tick % SIM_TALK_EVERY) != 0u)   { return; }
    /* The store is read at every look, day or night, so a recovery made by
     * day ends the spell and the next drop owes the line again. */
    if ((sim->talk_short_told != 0u) &&
        (sim_colony_food_days(sim, world) >= SIM_TALK_SHORT_DAYS)) {
        sim->talk_short_told = 0u;
    }
    if (sim_is_fireside_hours(sim) == 0)       { return; }
    if (sim->run_over != 0u)                   { return; }
    night = night_of(sim);
    if (sim->talk_night == night)              { return; }   /* one a night */
    if (seasoned_remark(sim, night) != 0)      { return; }
    h = mix(world->seed ^ mix(sim->tick));

    for (k = 0; k < sim->pawn_n; ++k) {
        if (at_the_fire(sim, k) != 0) { at[n++] = k; }
    }
    if (n < 2) { return; }   /* a remark is said to somebody */
    /* The camp's line is a pointer, not a chance remark: the first lit
     * evening the gate is open it is said, ahead of the draw. A short
     * spell's first food line is the same, after the camp's (one a night). */
    stable = sim_colony_stable(sim) ? 1 : 0;
    owed = (sim->talk_short_told == 0u) &&
           (sim_colony_food_days(sim, world) < SIM_TALK_SHORT_DAYS);
    for (k = 0; k < n; ++k) {
        int o = sim_pawn_origin(world, at[k]);

        if (line_open(sim, world, CAMP_LINE, at[k], o, stable) != 0) { camp_due = 1; }
        if (owed && (short_owed(sim, world, at[k], o, stable) != 0)) {
            short_due = 1;
        }
    }
    if (camp_due != 0) { short_due = 0; }
    if (((h % 1000u) >= SIM_TALK_PER_MILLE) && (camp_due == 0) && (short_due == 0)) {
        return;
    }

    first  = (int)(mix(h) % (uint32_t)n);
    for (k = 0; k < n; ++k) {
        int si     = (first + k) % n;
        int sp     = at[si];
        int origin = sim_pawn_origin(world, sp);
        int open[SIM_TALK_LINES];
        int m = 0;
        int line;
        int rp = -1;
        int i;

        for (i = 0; i < SIM_TALK_LINES; ++i) {
            if (short_due != 0) {
                /* Only a food line, and only from someone who has one. */
                if (food_short_line(i) &&
                    (line_open_ex(sim, world, i, sp, origin, stable, 1) != 0)) {
                    open[m++] = i;
                }
            } else if (line_open(sim, world, i, sp, origin, stable) != 0) {
                open[m++] = i;
            }
        }
        if (m == 0) { continue; }
        line = open[mix(h ^ 0x51u) % (uint32_t)m];
        for (i = 0; i < m; ++i) {
            if (open[i] == CAMP_LINE) { line = CAMP_LINE; }   /* certain, once */
        }
        if ((LINES[line].reply != 0u) &&
            ((mix(h ^ 0xA7u) % 1000u) < SIM_TALK_REPLY_PER_MILLE)) {
            /* One other person, once, and it ends. */
            rp = at[(si + 1 + (int)(mix(h ^ 0x3Cu) % (uint32_t)(n - 1))) % n];
        }
        sim->talk_night = night;
        sim->talk_last  = (uint8_t)(line + 1);
        if ((stable != 0) || (line == CAMP_LINE)) { mark_said(sim, line); }
        if (food_short_line(line)) { sim->talk_short_told = 1u; }
        sim->talk_remarks++;
        sim_tell(sim, (uint8_t)SEV_FIRE_REMARK, sp, sim->pawn[sp].tile, (int16_t)line);
        if (rp >= 0) {
            sim->talk_replies++;
            sim_tell(sim, (uint8_t)SEV_FIRE_REPLY, rp, sim->pawn[rp].tile, (int16_t)line);
        }
        record(sim, sp, rp, line);
        return;
    }
}
