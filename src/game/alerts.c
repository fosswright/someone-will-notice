/* Hearing the colony: the sim shouts onto g_sim.bus, and this decides what
 * the leader hears, shows and plays. See alerts.h. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "alerts.h"
#include "chron.h"
#include "deed.h"
#include "events.h"
#include "firstday.h"
#include "flood.h"
#include "game.h"
#include "mixer.h"
#include "music.h"
#include "names.h"
#include "text_table.h"
#include "tiles.h"
#include "worksnd.h"
#include "art.h"
#include "site.h"

int alert_earshot(void)
{
    return sim_earshot_today(&g_sim, &g_world);
}

int alert_earshot_from(int32_t from, int32_t to)
{
    if ((from < 0) || (to < 0)) { return alert_earshot(); }
    return sim_earshot_between(&g_sim, &g_world, from, to);
}

#define MSG_FRAMES        150   /* TUNE: ~2.5 s on the message line */
/* Message-line priorities (game.h): every shout is in a voice, so even a
 * routine one draws in the shout colour; only critical ones alarm. */
/* INFO and NEWS share a message-line priority and differ only in how loud
 * the shout is; line_up() maps them down. */
enum { PRIO_INFO, PRIO_NEWS, PRIO_CRITICAL };
static const int k_shout_vol[] = {45, 65, 100};   /* TUNE: by PRIO_* */
#define SHOUT_VOL_LEADER  70    /* TUNE: his own voice, for what matters */
#define SHOUT_VOL_FAR     62   /* TUNE: a critical shout from far off */
#define STEPS_PER_FRAME   2     /* TUNE: footstep cap, so 16x is not a drumroll */
/* Footsteps are the most repeated sound in the game, so they are kept soft
 * and sparse: the leader's own at most one a tile, with a floor on the gap
 * that widens at 4x and 16x; colonists' quieter, only near him, only on some
 * of their steps, and none at 16x. Gaps are in frames, indexed 1x/4x/16x. */
#define STEP_VOL_LEADER   65    /* TUNE */
#define STEP_VOL_NEAR     24    /* TUNE: a colonist right beside him */
#define STEP_VOL_FAR      8     /* TUNE: a colonist at STEP_RANGE */
#define STEP_RANGE        8     /* TUNE: tiles; colonists further off are silent */
static const int k_step_gap_leader[3] = {8, 14, 20};   /* TUNE */
static const int k_step_gap_crowd[3]  = {9, 18, 0};    /* TUNE: 0 = silent */
static const int k_step_every[3]      = {2, 4, 0};     /* TUNE: 1 step in N */
#define HITS_PER_FRAME    2     /* TUNE: work-stroke / splash cap */
#define NOISE_RANGE       12    /* TUNE: tiles; off-screen splashes and strokes */
#define FLOOD_EVERY       4     /* TUNE: frames between flood scans */
/* The flood roar leads the water. For ground the tide will take in the
 * next few band steps, how loud is set by when times how near (full inside
 * ROAR_FULL tiles, nothing beyond ROAR_RANGE, on a square curve), and the
 * loudest of those wins. A slow rise (neap) plays it quieter than a fast one
 * (spring).
 *
 * `when` is three straight segments, not one ramp, because a single ramp
 * from the horizon either starts too late to warn or is loud for the whole
 * rise:
 *   EDGE -> KNEE   nothing up to a murmur, quickly: the sea has started for
 *                  this ground and you can just hear it;
 *   KNEE -> BUILD  the murmur creeps from ROAR_EARLY_MIN to ROAR_EARLY_MAX
 *                  over a minute and a half, so it is there without being a
 *                  bed;
 *   BUILD -> FULL  the murmur to full in the last twenty seconds. That step
 *                  is about 10 dB and is the warning: it must not be
 *                  mistakable for the murmur.
 * Ground still to go under is what drives this, so the roar is silent on the
 * ebb and quiet wherever nothing near him is about to flood.
 *
 * AND IT BELONGS TO THE CHANNELS. Water spreading over open flats makes no
 * sound a person can hear -- the Morecambe Bay crossing guidance tells
 * walkers to listen for birds, not for water, and the accounts of a roar
 * minutes ahead are all of a bore in a narrowing channel. So the level is
 * weighted by flood.c's channel flag for the step it comes from: full where
 * a creek or gully is filling, ROAR_FLAT_PCT of it out on the mud. What is
 * left there is presence, not warning -- 20 dB down, well under the level
 * the music answers to, so the flats flood in something close to silence and
 * the sound says WHERE the danger is instead of only that there is some. */
#define ROAR_RANGE        24    /* TUNE: tiles (FLOOD_RADIUS: the whole earshot) */
#define ROAR_FLAT_PCT     10    /* TUNE: % of the roar open ground still makes */
#define ROAR_FULL         3     /* TUNE: tiles */
#define ROAR_ETA_FULL     80    /* TUNE: ticks (4 s at 1x) */
#define ROAR_ETA_BUILD    400   /* TUNE: ticks (20 s): the build begins */
#define ROAR_ETA_KNEE     2000  /* TUNE: ticks (100 s): the murmur is up */
#define ROAR_ETA_EDGE     2500  /* TUNE: ticks (125 s): nothing is heard past this */
/* The murmur is louder than it was: with the flats gated out, a creek can
 * speak up early without the roar being on all rise, every rise. */
#define ROAR_EARLY_MIN    30    /* TUNE: % at the knee */
#define ROAR_EARLY_MAX    52    /* TUNE: % where the build takes over */
#define ROAR_FAST_TICKS   375   /* TUNE: band step interval heard at full speed */
#define ROAR_SLOW_MIN     55    /* TUNE: % for the slowest rise */
#define ROAR_SPEED_GUESS  70    /* TUNE: % before a step has been timed */
#define ROAR_SURGE_PER    4     /* TUNE: % added per tile gone under in range */
#define ROAR_SURGE_MAX    25    /* TUNE: %; small, so the roar peaks before the water, not with it */
#define ROAR_PAN_MAX      75    /* TUNE: never fully one side */
/* The surf follows how near the water's edge is, not how much of the view
 * is water: it swells as he walks down to the sea or the sea comes up. */
#define SURF_RANGE        20    /* TUNE: tiles; beyond, the surf is at its floor */
#define SURF_FLOOR        15    /* TUNE */
#define GURGLE_RANGE      10    /* TUNE: tiles */
#define GURGLE_GAP_MS     6000u /* TUNE: at most one creek-filling sound this often */
#define GURGLE_VOL        75    /* TUNE */
/* THE BIRDS LIFT AHEAD OF THE WATER. Waders feed on open flats and go up
 * before the tide reaches them -- the one thing the Morecambe Bay crossing
 * guidance actually tells a walker to listen for. So this is the roar's
 * opposite number and its cover on a site with no creek in earshot: it fires
 * where the front is about to take OPEN ground (channel flag under
 * BIRD_CHAN_MAX), not up a gully, and a little before the water, not with it.
 *
 * Once per stretch of ground per tide, so a front creeping across the same
 * flat does not flush the same flock over and over: the map is cut into
 * BIRD_CELL-tile squares and each is spent until the tide turns. */
#define BIRD_RANGE        20    /* TUNE: tiles; further off it is not heard */
#define BIRD_CHAN_MAX     35    /* TUNE: above this the ground is channel, not flat */
#define BIRD_ETA_MIN      200   /* TUNE: ticks; nearer than this they are already up */
#define BIRD_ETA_MAX      1100  /* TUNE: ticks (55 s at 1x): the lead they give */
#define BIRD_GAP_MS       9000u /* TUNE: never two flushes on top of each other */
#define BIRD_VOL_NEAR     78    /* TUNE */
#define BIRD_VOL_FAR      60    /* TUNE: at BIRD_RANGE */
#define BIRD_CELL         8     /* TUNE: tiles a side: one stretch of ground */
#define BIRD_COLS         ((WORLD_W + BIRD_CELL - 1) / BIRD_CELL)
#define BIRD_ROWS         ((WORLD_H + BIRD_CELL - 1) / BIRD_CELL)
/* The storm's wind: it rises to the high water the sea comes on and falls
 * away after it, with gusts that do not repeat with the loop. */
#define WIND_MIN          45    /* TUNE: % as the blow begins and ends */
#define WIND_GUST_A       420u  /* TUNE: frames; two periods that rarely line up */
#define WIND_GUST_B       173u
#define FIRE_FULL         1     /* TUNE: tiles */
#define FIRE_RANGE        9     /* TUNE: tiles; further off it is not heard */
#define FIRE_OUT_VOL      70    /* TUNE */
#define DRINK_VOL         40    /* TUNE */
#define HANDS_VOL         55    /* TUNE: eating, taking up, setting down */
#define MAX_BUBBLES       4
#define MAX_CRIT          4
#define CRIT_STALE_MS     8000u /* a critical queued this long is old news */
#define MAX_INJECT        32
#define NEED_REPEAT_MS    60000u /* TUNE: WE NEED MORE WOOD/STONE, at most this often */

/* The message line is ui_message() in game.h (draw_ui.c). */

static const char *const KIND_NAMES[] = {
    "NONE", "WATER_AT_FEET", "CUT_OFF", "DROWNED", "STOCKPILE_FULL",
    "CAMP_BEGUN", "CAMP_DONE", "TIDE_TURNING", "HIGH_GROUND", "RALLIED",
    "FIRST_WOOD", "FIRST_STONE", "LEADER_DIED", "COLONY_FELL",
    "SPRING_SURVIVED", "SPLASH", "WORK_HIT", "HIGH_TIDE", "SEA_LEARNED",
    "NEED_MATERIAL", "FLATS_OUT", "FOUND_STRANGER", "WAY_HOME_CLOSING",
    "SEA_TOOK", "FIRST_CLAY", "FIRST_REED", "NEED_LOW", "NEED_FAILING",
    "DIED_OF_NEED", "DISCOVERED", "TIDE_LEARNED", "MARK_BEATEN",
    "POLE_BEGUN", "POLE_UP", "POLE_LOST", "SHORE_NAMED",
    "FIRE_LIT", "FIRE_OUT", "FIRE_DROWNED", "FIRE_REMARK", "FIRE_REPLY",
    "SUCCEEDED", "HEARTH_LOW", "TIDE_LATER",
    "SCREEN_WANTED", "SCREEN_BEGUN", "SCREEN_UP",
    "STORM_SIGN", "STORM_BLOWS", "STORM_FIRE_OUT", "STORM_PASSED",
    "NOT_BACK" };
/* The sim chooses fireside lines by index into the text table's fireside section,
 * so the table it chooses from and the one the words come from are one
 * length. The game-layer test checks each line's origin and register. */
typedef char tw_fire_lines_check[(TXT_FIRE_N == SIM_TALK_LINES) ? 1 : -1];
/* A new event with no name here fails the build, not the --inject parser. */
typedef char tw_kind_names_check[((sizeof KIND_NAMES / sizeof KIND_NAMES[0]) ==
                                  (size_t)SEV_KIND_COUNT) ? 1 : -1];

static void line_up(const char *text, int frames, int prio)
{
    ui_message(text, frames, (prio == PRIO_CRITICAL) ? MSG_PRI_CRITICAL : MSG_PRI_SHOUT);
}

/* ---- state -------------------------------------------------------------- */
/* A reply to something said at the fire waits for the remark to be read. */
static char     s_reply[64];
static uint64_t s_reply_ms;        /* when to show it; 0 = none waiting */
static uint32_t s_remark_tick;     /* the tick of the last remark shown */
static int      s_remark_shown;
typedef struct {
    int      pawn;
    int      calm;       /* a hello or news, not danger */
    uint64_t until_ms;
} bubble_t;

typedef struct {
    int      pawn;
    uint64_t queued_ms;
} crit_t;

typedef struct {
    uint32_t frame;
    int      kind;
    int      pawn;     /* index, or PICK_* */
    int      other;
} inject_t;

enum { PICK_NONE = -1, PICK_FAR = -2, PICK_NEAR = -3, PICK_LEADER = -4,
       PICK_STRANGER = -5 };
enum { CRIT_IDLE = 0, CRIT_PAN, CRIT_HOLD };

static uint64_t s_last_ms[SIM_MAX_PAWNS + 1][SEV_KIND_COUNT];  /* +1: no pawn */
static uint64_t s_need_ms[ITEM_KINDS];   /* last NEED_MATERIAL heard, by item */
static uint64_t s_hearth_ms;             /* last HEARTH_LOW heard */
static int      s_season = -1;           /* the season last seen, -1 before the first look */
static uint64_t s_low_ms[SIM_MAX_PAWNS + 1];   /* last NEED_LOW heard, by speaker */
static uint8_t  s_lead_low[NEED_COUNT];  /* the leader's need went low: its alarm is spent */
static uint32_t s_told[SEV_KIND_COUNT];  /* every event the sim pushed, heard or not (dev) */
static int32_t  s_fire_loose = -1, s_fire_hearth = -1; /* lit last frame, or -1 */
static int      s_hand_pawn = -1, s_hand_act, s_hand_carry; /* the leader, last frame */
static int32_t  s_step_tile[SIM_MAX_PAWNS];
static uint8_t  s_step_n[SIM_MAX_PAWNS];   /* tiles walked, for 1-in-N */
static int      s_quiet_leader;            /* frames since his last step sound */
static int      s_quiet_crowd;             /* ...and since any colonist's */
static uint8_t  s_prev_recall;
static bubble_t s_bubble[MAX_BUBBLES];
static crit_t   s_crit_q[MAX_CRIT];
static int      s_crit_n;
static int      s_crit_state;
static int      s_crit_pawn;
static uint64_t s_crit_t0;
static int      s_from_x, s_from_y, s_to_x, s_to_y;
static int      s_surf_level;
static int      s_surf_target;
static flood_view_t s_flood;
static int      s_roar;
static int      s_roar_pan;
static int      s_surge;
static uint64_t s_gurgle_ms;
static int      s_roar_log;
static uint8_t  s_bird_spent[BIRD_ROWS][BIRD_COLS]; /* flushed this tide */
static uint64_t s_bird_ms;
static int      s_bird_rising;     /* the rise the spent marks belong to */
static int      s_bird_tile;       /* where the last flush was, for the log; -1 none */
static uint64_t s_flood_us;        /* wall clock spent scanning, and scans */
static uint32_t s_flood_max;
static uint32_t s_flood_n;
static uint32_t s_frames;
static int      s_steps_left;
static int      s_hits_left;
static uint32_t s_work_told;       /* strokes in earshot, and strokes heard (dev) */
static uint32_t s_work_heard;
static char     s_text[4][64];   /* ui_message may keep the pointer */
static int      s_text_i;

static uint32_t s_spread_due;  /* next --events spread census */
static int      s_high_tide;   /* a high water was drained, not yet taken */
static int      s_last_death = ALERTS_DEATH_NONE;
/* Who leads now, waiting for the death that caused it to be read first. */
enum { LOST_HEARD = 1, LOST_UNHEARD };
static uint8_t  s_lost[SIM_MAX_PAWNS];       /* a companion whose card is owed */
static uint32_t s_lost_day[SIM_MAX_PAWNS];   /* ... and the day they died */
static int      s_succ_dead = -1;   /* a leader whose card is still to be shown */
static int      s_succ_heir = -1;
/* A newcomer who will follow the leader, told once the greeting is read. */
static int      s_side_pawn = -1;
static char     s_side_line[64];
/* KEEPS AT YOUR SIDE is owed once per spell without an order: armed while a
 * colonist has a role or explore (or is not yet one of us), spent when said.
 * A fire going out and coming back never re-arms it, so it cannot flicker. */
static uint8_t  s_side_armed[SIM_MAX_PAWNS];
static int      s_side_init;

static inject_t s_inject[MAX_INJECT];
static int      s_inject_n;

static uint32_t s_presents;
static uint32_t s_mix_last;        /* platform clock */
static uint32_t s_mix_max;         /* wall clock, from here down */
static uint64_t s_mix_sum;
static uint32_t s_mix_n;
static int      s_offline;
static int      s_peak;
static int      s_voices_max;
#define OFFLINE_FRAMES 804         /* 48 kHz x 16.75 ms */
static int16_t  s_scratch[2 * OFFLINE_FRAMES];

static uint64_t wall_us(void);

/* ---- helpers ------------------------------------------------------------ */
static int tcol(int32_t t) { return (int)t % WORLD_W; }
static int trow(int32_t t) { return (int)t / WORLD_W; }

/* Octile distance, as the mixer measures earshot. */
static int tile_dist(int32_t a, int32_t b)
{
    int dx = abs(tcol(a) - tcol(b));
    int dy = abs(trow(a) - trow(b));

    return ((dx > dy) ? dx : dy) + (((dx < dy) ? dx : dy) / 2);
}

static int leader_tile(void)
{
    if ((g_sim.leader < 0) || (g_sim.leader >= g_sim.pawn_n)) { return -1; }
    return (int)g_sim.pawn[g_sim.leader].tile;
}

/* Strangers do not shout: only a living colonist speaks for the colony. */
static int pawn_can_shout(int i)
{
    if ((i < 0) || (i >= g_sim.pawn_n)) { return 0; }
    return (g_sim.pawn[i].alive != 0u) && (g_sim.pawn[i].joined != 0u);
}

/* A colonist with no order and no fire to go to: it follows the leader (the
 * sim's `unordered` and `follow_where`), so the rally can say so. */
static int keeps_at_side(int i)
{
    if (!pawn_can_shout(i) || (i == g_sim.leader)) { return 0; }
    return (g_sim.pawn[i].roles == 0u) && (g_sim.explore == 0u) &&
           !sim_any_fire_lit(&g_sim);
}

/* A colonist who starts keeping at his side outside the rally (the fire
 * went out, a role was taken off) is told once, the first time in each spell
 * without an order. What a loaded game already shows owes nothing. */
static void side_switch(void)
{
    int i;

    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        const pawn_t *pw = &g_sim.pawn[i];
        int           k  = (i < g_sim.pawn_n) && keeps_at_side(i);

        if (s_side_init == 0) {
            s_side_armed[i] = (uint8_t)(k ? 0u : 1u);
            continue;
        }
        if ((i >= g_sim.pawn_n) || (pw->joined == 0u) || (pw->roles != 0u) ||
            (g_sim.explore != 0u)) {
            s_side_armed[i] = 1u;
            continue;
        }
        if (k && (s_side_armed[i] != 0u) && (s_side_pawn < 0)) {
            s_side_pawn     = i;
            s_side_armed[i] = 0u;
        }
    }
    s_side_init = 1;
}

static int asleep(int i)
{
    return sim_pawn_need_act(&g_sim, i) == (int)NEED_ACT_SLEEP;
}

/* The living, shouting colonist (not the leader) nearest to `tile`, one awake
 * before any asleep, or the leader if there is nobody else. `skip` is
 * excluded. */
static int nearest_colonist(int32_t tile, int skip)
{
    int best = -1;
    int best_d = 0x7FFFFFFF;
    int i;

    for (i = 0; i < g_sim.pawn_n; ++i) {
        int d;

        if ((i == skip) || (i == g_sim.leader) || !pawn_can_shout(i)) { continue; }
        d = (tile >= 0) ? tile_dist(tile, g_sim.pawn[i].tile) : 0;
        if (asleep(i) != 0) { d += WORLD_W + WORLD_H; }
        if (d < best_d) { best_d = d; best = i; }
    }
    if ((best < 0) && (g_sim.leader >= 0) && (g_sim.leader != skip) &&
        (g_sim.pawn[g_sim.leader].alive != 0u)) {
        best = g_sim.leader;
    }
    return best;
}

/* THE RELAY. A cut-off colonist's shout reaches the player only if
 * another colonist heard it and passed it on. `tile` is where the shout came
 * from; `shouter` is excluded, because he cannot pass his own news along.
 * Returns whoever heard it, or -1: then he was alone and nobody knows.
 *
 * ONE HOP, AND THAT IS A CHOICE. The colony knows a
 * thing the moment one living colonist knows it; the news is not walked back
 * to the leader hop by hop. A chain to the leader would break the rule that two
 * people are enough to buy the warning, because two people working the far
 * flats together would hear each other and the player would still be told
 * nothing.
 *
 * The leader wins when he is in range, because then he heard it HIMSELF and
 * the shout should arrive in the shouter's own words rather than second hand.
 * Otherwise the nearest hearer, so the news is attributed to whoever was
 * actually there. */
static int relay_hearer(int32_t tile, int shouter)
{
    int best   = -1;
    int best_d = 0x7FFFFFFF;
    int i;

    if (tile < 0) { return -1; }
    for (i = 0; i < g_sim.pawn_n; ++i) {
        int d;

        if ((i == shouter) || !pawn_can_shout(i)) { continue; }
        d = tile_dist(tile, g_sim.pawn[i].tile);
        if (d >= alert_earshot_from(tile, g_sim.pawn[i].tile)) { continue; }
        if (i == g_sim.leader) { return i; }
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}

/* The instrument for the relay's one number, printed for every relayed shout
 * whether it was heard or not. It carries the RAW distance to the nearest
 * companion, so the reach can be read off an old log at any value of
 * alert_earshot() rather than only the one that was compiled in.
 *
 * ITS OWN PREFIX, ON PURPOSE. `event:` means the sim raised something,
 * `alert:` means a line reached the player, and the whole history of the bug it measures
 * is those two being read as each other. `relay:` is the third
 * thing and says so. */
static void relay_report(const sim_event_t *ev, int shouter, int32_t tile,
                         int hearer)
{
    int lt     = leader_tile();
    int near_i = nearest_colonist(tile, shouter);
    int near_d = ((near_i >= 0) && (tile >= 0))
                     ? tile_dist(tile, g_sim.pawn[near_i].tile) : -1;
    int lead_d = ((lt >= 0) && (tile >= 0)) ? tile_dist(tile, lt) : -1;

    (void)printf("relay: %s tick %u pawn %d at %d,%d nearest %d d %d "
                 "leader d %d %s %d\n",
                 KIND_NAMES[ev->kind], (unsigned)ev->tick, shouter,
                 (tile >= 0) ? tcol(tile) : -1, (tile >= 0) ? trow(tile) : -1,
                 near_i, near_d, lead_d,
                 (hearer >= 0) ? "heard by" : "UNHEARD alone", hearer);
}

/* The shouts that are about somebody's life, and so go through the
 * colony rather than through the leader's ears. The two deaths are here for
 * the same reason as the two warnings: a second channel beside the relay is
 * exactly what the relay rules out, and without them the colony would learn of a
 * starvation sixty tiles out but not of a drowning at the same spot. */
static int is_relayed(int kind)
{
    return (kind == SEV_WAY_HOME_CLOSING) || (kind == SEV_CUT_OFF) ||
           (kind == SEV_DROWNED) || (kind == SEV_DIED_OF_NEED);
}

static void pawn_name(int i, char *buf, size_t cap)
{
    name_for((chron_run_ordinal() * 65537u) ^ g_sim.pawn[i].id.v, buf, cap);
}

/* Fill {NAME} placeholders: the first with `speaker`, the second with
 * `subject`. Returns a buffer that stays valid for a few messages. */
static const char *fill_line(const char *tmpl, int speaker, int subject)
{
    char       *out = s_text[s_text_i];
    size_t      o   = 0u;
    int         nth = 0;
    const char *p   = tmpl;

    s_text_i = (s_text_i + 1) % 4;
    while ((*p != '\0') && (o + 1u < sizeof s_text[0])) {
        if (strncmp(p, "{NAME}", 6) == 0) {
            char   name[16];
            int    who = (nth == 0) ? speaker : subject;
            size_t k;

            name[0] = '\0';
            if (who >= 0) { pawn_name(who, name, sizeof name); }
            for (k = 0u; (name[k] != '\0') && (o + 1u < sizeof s_text[0]); ++k) {
                out[o++] = name[k];
            }
            nth++;
            p += 6;
            continue;
        }
        out[o++] = *p++;
    }
    out[o] = '\0';
    return out;
}

/* Is the pawn inside the drawn view? */
static int on_screen(int i)
{
    int32_t t = g_sim.pawn[i].tile;
    int     c = tcol(t);
    int     r = trow(t);

    return (c >= g_vx) && (c < (g_vx + vis_w())) &&
           (r >= g_vy) && (r < (g_vy + vis_h()));
}

/* A sound from `tile`, heard at the leader. Beyond earshot it is pulled in
 * to the edge of it: news that was passed along still arrives. */
static void play_from(sfx_id id, int vol, int32_t tile, int pull_in)
{
    int lt = leader_tile();
    int dx;
    int dy;
    int d;

    if ((lt < 0) || (tile < 0)) { audio_play(id, vol, 0); return; }
    dx = tcol(tile) - tcol(lt);
    dy = trow(tile) - trow(lt);
    d  = tile_dist(tile, lt);
    if ((pull_in != 0) && (d >= alert_earshot_from(tile, lt))) {
        /* Never past the listener: on a surf-loud site earshot is a tile or
         * two, and a negative edge would flip the sound to the other side. */
        int ear  = alert_earshot_from(tile, lt);
        int edge = (ear > 2) ? (ear - 2) : 0;

        dx = (dx * edge) / d;
        dy = (dy * edge) / d;
    }
    audio_play_at(id, vol, dx, dy);
}

static void bubble_put(int pawn, int calm, uint64_t now_ms)
{
    int i;
    int slot = 0;

    for (i = 0; i < MAX_BUBBLES; ++i) {
        if (s_bubble[i].pawn == pawn) { slot = i; break; }
        if (s_bubble[i].until_ms < s_bubble[slot].until_ms) { slot = i; }
    }
    s_bubble[slot].pawn = pawn;
    s_bubble[slot].calm = calm;
    s_bubble[slot].until_ms = now_ms + ALERT_ARROW_MS;
}

static void bubble_add(int pawn, uint64_t now_ms) { bubble_put(pawn, 1, now_ms); }

/* A first sight of someone is pointed at for longer than it takes to read. */
#define SEEN_ARROW_MS 10000u   /* TUNE */

static void bubble_hold(int pawn, uint64_t until)
{
    int i;

    for (i = 0; i < MAX_BUBBLES; ++i) {
        if (s_bubble[i].pawn == pawn) { s_bubble[i].until_ms = until; }
    }
}

static int wind_level(void);

/* ---- the camera during a critical shout ---------------------------------- */
static void set_origin(int px, int py)
{
    g_vpx = px;
    g_vpy = py;
    g_vx = (px >= 0) ? (px / TILE_W) : (-((-px + TILE_W - 1) / TILE_W));
    g_vy = (py >= 0) ? (py / TILE_H) : (-((-py + TILE_H - 1) / TILE_H));
}

static int clampi(int v, int lo, int hi)
{
    if (v < lo) { return lo; }
    if (v > hi) { return hi; }
    return v;
}

static void crit_begin(int pawn, uint64_t now_ms)
{
    int32_t t = g_sim.pawn[pawn].tile;

    s_crit_state = CRIT_PAN;
    s_crit_pawn  = pawn;
    s_crit_t0    = now_ms;
    s_from_x = g_vpx;
    s_from_y = g_vpy;
    s_to_x = clampi((tcol(t) * TILE_W) + (TILE_W / 2) - (view_src_w() / 2),
                    0, (WORLD_W * TILE_W) - view_src_w());
    s_to_y = clampi((trow(t) * TILE_H) + (TILE_H / 2) - ((vis_h() * TILE_H) / 2),
                    0, (WORLD_H - vis_h()) * TILE_H);
    (void)printf("alert: critical pan to pawn %d\n", pawn);
}

static void crit_step(uint64_t now_ms)
{
    uint64_t el = now_ms - s_crit_t0;

    if (s_crit_state == CRIT_PAN) {
        /* Ease out: quick start, gentle arrival. k in 0..1024. */
        int k = (el >= ALERT_PAN_MS) ? 1024 : (int)((el * 1024u) / ALERT_PAN_MS);
        int e = 1024 - (((1024 - k) * (1024 - k)) / 1024);

        set_origin(s_from_x + (((s_to_x - s_from_x) * e) / 1024),
                   s_from_y + (((s_to_y - s_from_y) * e) / 1024));
        if (el >= ALERT_PAN_MS) { s_crit_state = CRIT_HOLD; }
        return;
    }
    if (el >= (ALERT_PAN_MS + ALERT_HOLD_MS)) {
        set_origin(s_from_x, s_from_y);
        s_crit_state = CRIT_IDLE;
        camera_to_leader();
    }
}

/* Queues the pause and pan. The leader's own alarm about his body still
 * pauses (the camera is on him already, so the pan is nothing). */
static void crit_queue_any(int pawn, uint64_t now_ms)
{
    if (pawn < 0) { return; }
    if (s_crit_n >= MAX_CRIT) { return; }
    s_crit_q[s_crit_n].pawn = pawn;
    s_crit_q[s_crit_n].queued_ms = now_ms;
    s_crit_n++;
}

static void crit_queue(int pawn, uint64_t now_ms)
{
    if (pawn == g_sim.leader) { return; }   /* he is already there */
    crit_queue_any(pawn, now_ms);
}

static void crit_service(uint64_t now_ms)
{
    if (s_crit_state != CRIT_IDLE) { crit_step(now_ms); return; }
    /* Only over the map: a pan behind the chronicle would show nothing. */
    while ((s_crit_n > 0) && (g_mode == MODE_MAP)) {
        crit_t c = s_crit_q[0];
        int    i;

        for (i = 1; i < s_crit_n; ++i) { s_crit_q[i - 1] = s_crit_q[i]; }
        s_crit_n--;
        if ((now_ms - c.queued_ms) > CRIT_STALE_MS) { continue; }
        if (!pawn_can_shout(c.pawn)) { continue; }
        crit_begin(c.pawn, now_ms);
        crit_step(now_ms);
        break;
    }
}

/* ---- events --------------------------------------------------------------- */

/* Rate limit: the same kind from the same pawn inside ALERT_REPEAT_MS. */
static int repeated(int kind, int pawn, uint64_t now_ms)
{
    int       slot = ((pawn >= 0) && (pawn < SIM_MAX_PAWNS)) ? pawn : SIM_MAX_PAWNS;
    uint64_t *last = &s_last_ms[slot][kind];

    if ((*last != 0u) && ((now_ms - *last) < ALERT_REPEAT_MS)) { return 1; }
    *last = (now_ms == 0u) ? 1u : now_ms;
    return 0;
}

/* A stroke of work, by what is at the tile. */
static sfx_id work_sound(const sim_event_t *ev)
{
    if (ev->other == (int16_t)JOB_KIND_CHOP) { return SFX_CHOP; }
    if (ev->other == (int16_t)JOB_KIND_CUT)  { return SFX_CUT; }
    if (ev->other == (int16_t)JOB_KIND_MINE) { return SFX_MINE; }
    if (ev->other == (int16_t)JOB_KIND_DIG)  { return SFX_DIG; }
    if (ev->other == (int16_t)JOB_KIND_RAKE)   { return SFX_RAKE; }
    if (ev->other == (int16_t)JOB_KIND_GATHER) { return SFX_GATHER; }
    return SFX_BUILD;
}

/* Hammering goes on for the whole build, so it is heard as a short burst
 * and then only now and then: per worker, and for all of them together. */
#define HAMMER_BURST      3     /* TUNE: strokes heard back to back */
#define HAMMER_REST       240   /* TUNE: frames of quiet that end a burst */
#define HAMMER_EVERY      180   /* TUNE: then one stroke per 3-5 s... */
#define HAMMER_JITTER     120   /* ...with this much spread, in frames */
#define HAMMER_VOL        85    /* TUNE */
#define WORK_VOL          90    /* TUNE: any other stroke */

typedef struct {
    uint32_t hit;    /* frame of the last stroke */
    uint32_t play;   /* frame of the last stroke heard */
    uint32_t gap;    /* frames to wait after it */
    int      n;      /* strokes in this burst */
} hammer_t;

static hammer_t s_hammer[SIM_MAX_PAWNS + 1];   /* +1: everyone together */

static int hammer_take(hammer_t *h)
{
    int play;

    if ((s_frames - h->hit) >= HAMMER_REST) { h->n = 0; }
    h->hit = s_frames;
    play = (h->n < HAMMER_BURST) || ((s_frames - h->play) >= h->gap);
    h->n += (h->n < HAMMER_BURST) ? 1 : 0;
    if (play) {
        h->play = s_frames;
        h->gap  = HAMMER_EVERY + (((s_frames * 2654435761u) >> 16) % (HAMMER_JITTER + 1u));
    }
    return play;
}

static int hammer_heard(int who)
{
    int k = ((who >= 0) && (who < SIM_MAX_PAWNS)) ? who : SIM_MAX_PAWNS;

    return hammer_take(&s_hammer[k]) && ((k == SIM_MAX_PAWNS) ||
                                         hammer_take(&s_hammer[SIM_MAX_PAWNS]));
}

/* Close enough to hear a noise (not a shout). */
static int noise_near(const sim_event_t *ev)
{
    int lt = leader_tile();

    if ((ev->pawn >= 0) && (ev->pawn < g_sim.pawn_n) && on_screen(ev->pawn)) { return 1; }
    return (lt >= 0) && (ev->tile >= 0) && (tile_dist(ev->tile, lt) < NOISE_RANGE);
}

/* A stroke of work. worksnd decides whether it is heard on its own or only
 * as part of the busy site further off; hammering keeps its bursts. */
static void work_hit(const sim_event_t *ev, int who, uint64_t now_ms)
{
    sfx_id id = work_sound(ev);
    int    lt = leader_tile();
    int    may;

    if ((who < 0) || (lt < 0) || (ev->tile < 0) || !noise_near(ev)) { return; }
    s_work_told++;
    may = (s_hits_left > 0) && ((id != SFX_BUILD) || hammer_heard(who));
    if (worksnd_hit(who, id, (id == SFX_BUILD) ? HAMMER_VOL : WORK_VOL,
                    tcol(ev->tile) - tcol(lt), trow(ev->tile) - trow(lt),
                    who == g_sim.leader, may, (uint32_t)now_ms) != 0) {
        s_hits_left--;
        s_work_heard++;
    }
}

/* The line comes from the string table (text_table.h). The "!" (or the edge
 * arrow) marks `mark`, usually the speaker. */
static void shout_at(const sim_event_t *ev, int speaker, int subject,
                     const txt_list_t *lines, int prio, uint64_t now_ms, int mark)
{
    const char       *text;
    int32_t           at;

    if ((speaker < 0) || (lines->n <= 0)) { return; }
    text = fill_line(lines->line[(ev->tick + (uint32_t)(speaker * 7)) % (uint32_t)lines->n],
                     speaker, subject);
    ui_message(text, MSG_FRAMES, prio);
    (void)printf("alert: %s -> \"%s\"\n", KIND_NAMES[ev->kind], text);
    /* A critical shout drops the game to 1x. 2x and 4x are for passing quiet
     * time, and this is the end of it; the day itself is not stretched. X
     * takes the player back up. Here and not on the pan, which skips the
     * leader's own shouts. Printed so a harness that tracks the speed from
     * its own presses hears the change. */
    if ((prio == PRIO_CRITICAL) && (g_speed > 1)) {
        g_speed = 1;
        g_speed_fell_ms = now_ms;
        (void)printf("speed: 1x at tick %u (critical shout from pawn %d)\n",
                     (unsigned)g_sim.tick, speaker);
    }
    at = g_sim.pawn[speaker].tile;
    if (speaker != g_sim.leader) {
        int lt = leader_tile();

        if ((prio == PRIO_CRITICAL) && (lt >= 0) &&
            (tile_dist(at, lt) > (alert_earshot_from(at, lt) / 2))) {
            /* Relayed or half lost in the wind, it must still be heard. */
            audio_play(SFX_SHOUT, SHOUT_VOL_FAR, clampi((tcol(at) - tcol(lt)) * 4, -60, 60));
        } else {
            play_from(SFX_SHOUT, k_shout_vol[prio], at, 1);
        }
    } else if ((prio == PRIO_CRITICAL) || (ev->kind == (uint8_t)SEV_WATER_AT_FEET) ||
               (ev->kind == (uint8_t)SEV_FOUND_STRANGER)) {
        audio_play(SFX_SHOUT, SHOUT_VOL_LEADER, 0);
    }
    bubble_put(mark, ((prio == PRIO_CRITICAL) || (ev->kind == (uint8_t)SEV_WATER_AT_FEET)) ? 0 : 1, now_ms);
}

static void shout_from(const sim_event_t *ev, int speaker, int subject,
                       const txt_list_t *lines, int prio, uint64_t now_ms)
{
    shout_at(ev, speaker, subject, lines, prio, now_ms, speaker);
}

static void shout(const sim_event_t *ev, int speaker, int subject, int kind,
                  int prio, uint64_t now_ms)
{
    shout_from(ev, speaker, subject, &TXT_SHOUT[kind], prio, now_ms);
}

/* A material's line list: WE NEED MORE ..., or THE SEA TOOK THE .... */
static const txt_list_t *item_lines(int item, int sea)
{
    if (sea != 0) {
        if (item == ITEM_CLAY)  { return &TXT_SHOUT_LIST_SEA_TOOK_CLAY; }
        if (item == ITEM_REED)  { return &TXT_SHOUT_LIST_SEA_TOOK_REED; }
        if (item == ITEM_STONE) { return &TXT_SHOUT_LIST_SEA_TOOK_STONE; }
        return &TXT_SHOUT_LIST_SEA_TOOK_WOOD;
    }
    if (item == ITEM_CLAY)  { return &TXT_SHOUT_LIST_NEED_CLAY; }
    if (item == ITEM_REED)  { return &TXT_SHOUT_LIST_NEED_REED; }
    if (item == ITEM_STONE) { return &TXT_SHOUT_LIST_NEED_STONE; }
    return &TXT_SHOUT_LIST_NEED_WOOD;
}

/* WE NEED MORE <MATERIAL>: the sim repeats it while the camp is starved,
 * and the leader hears it once a minute of real time at any speed. */
static void need_material(const sim_event_t *ev, int who, uint64_t now_ms)
{
    int       item = ((ev->other > ITEM_NONE) && (ev->other < ITEM_KINDS))
                         ? (int)ev->other : ITEM_WOOD;
    uint64_t *last = &s_need_ms[item];

    if ((*last != 0u) && ((now_ms - *last) < NEED_REPEAT_MS)) { return; }
    *last = (now_ms == 0u) ? 1u : now_ms;
    shout_from(ev, who, -1, item_lines(item, 0), PRIO_INFO, now_ms);
}

/* THE FIRE'S GETTING LOW: repeated like WE NEED MORE WOOD -- the sim says it
 * while the hearth stays low and unsupplied, and the leader hears it once a
 * minute of real time. Its own clock, so a camp's wood shout does not hide it. */
static void hearth_low(const sim_event_t *ev, int who, uint64_t now_ms)
{
    if ((s_hearth_ms != 0u) && ((now_ms - s_hearth_ms) < NEED_REPEAT_MS)) { return; }
    s_hearth_ms = (now_ms == 0u) ? 1u : now_ms;
    shout(ev, who, -1, SEV_HEARTH_LOW, PRIO_INFO, now_ms);
}

/* I'M STARVING / FROZEN / CAN'T KEEP MY EYES OPEN / PARCHED: the sim repeats it while
 * the need stays low, and the leader hears each speaker at most once a minute
 * of real time. The leader's own, the first time a need goes low, stops the
 * game and pans to him: nobody else will feed him, and this is his warning. */
static void need_low(const sim_event_t *ev, int who, uint64_t now_ms)
{
    const txt_list_t *lines = &TXT_SHOUT_LIST_NEED_HUNGRY;
    uint64_t         *last  = &s_low_ms[((who >= 0) && (who < SIM_MAX_PAWNS)) ? who : SIM_MAX_PAWNS];
    int               k     = ((ev->other >= 0) && (ev->other < NEED_COUNT)) ? (int)ev->other : NEED_HUNGER;

    if (ev->other == (int16_t)NEED_WARMTH) { lines = &TXT_SHOUT_LIST_NEED_COLD; }
    if (ev->other == (int16_t)NEED_REST)   { lines = &TXT_SHOUT_LIST_NEED_TIRED; }
    if (ev->other == (int16_t)NEED_THIRST) { lines = &TXT_SHOUT_LIST_NEED_THIRSTY; }
    if ((who >= 0) && (who == g_sim.leader) && (s_lead_low[k] == 0u)) {
        s_lead_low[k] = 1u;
        /* His own thirst is the one that has an answer in the sky (birds.c). */
        if (k == NEED_THIRST) { lines = &TXT_SHOUT_LIST_THIRST_LEADER; }
        *last = (now_ms == 0u) ? 1u : now_ms;
        shout_from(ev, who, -1, lines, PRIO_CRITICAL, now_ms);
        crit_queue_any(who, now_ms);
        return;
    }
    if ((*last != 0u) && ((now_ms - *last) < NEED_REPEAT_MS)) { return; }
    *last = (now_ms == 0u) ? 1u : now_ms;
    shout_from(ev, who, -1, lines, PRIO_INFO, now_ms);
}

/* The leader's low-need alarm re-arms once the need is met again (above the
 * sim's own re-arm point for the shout). */
static void need_rearm(void)
{
    int k;

    if ((g_sim.leader < 0) || (g_sim.pawn[g_sim.leader].alive == 0u)) { return; }
    for (k = 0; k < NEED_COUNT; ++k) {
        if (g_sim.pawn[g_sim.leader].need[k] >= (uint16_t)(SIM_NEED_LOW + (SIM_NEED_LOW / 6u))) {
            s_lead_low[k] = 0u;
        }
    }
}

/* Heard wherever it happens: news about the colony or the sea rather than
 * about one person's body. SEV_DROWNED and SEV_DIED_OF_NEED USED TO
 * BE HERE and are not any more -- a death is the shout that most needs a
 * living ear near it, and "the colony always knows" was the second channel
 * the relay rules out. They go through is_relayed() above. */
static int is_global(int kind)
{
    return (kind == SEV_TIDE_TURNING) || (kind == SEV_LEADER_DIED) ||
           (kind == SEV_SUCCEEDED) ||
           (kind == SEV_COLONY_FELL) || (kind == SEV_SPRING_SURVIVED) ||
           (kind == SEV_CAMP_DONE) ||
           (kind == SEV_SEA_LEARNED) || (kind == SEV_FLATS_OUT) ||
           (kind == SEV_TIDE_LEARNED) || (kind == SEV_TIDE_LATER) ||
           (kind == SEV_MARK_BEATEN) ||
           (kind == SEV_POLE_UP) || (kind == SEV_POLE_LOST) ||
           (kind == SEV_SCREEN_WANTED) || (kind == SEV_SCREEN_UP) ||
           (kind == SEV_STORM_SIGN) || (kind == SEV_STORM_BLOWS) ||
           (kind == SEV_STORM_FIRE_OUT) || (kind == SEV_STORM_PASSED) ||
           (kind == SEV_FIRE_OUT) || (kind == SEV_FIRE_DROWNED) ||
           (kind == SEV_FOUND_STRANGER) || (kind == SEV_NOT_BACK);
}

/* Said at the fire: quiet, on the message line, never over a warning. No
 * shout sound and no mark: nobody is calling out. The one reply follows once
 * the remark has been up long enough to read, and only if it was heard. */
static void fire_talk(const sim_event_t *ev, int who, uint64_t now_ms)
{
    int         line = (int)ev->other;
    const char *text;

    if ((who < 0) || (line < 0) || (line >= TXT_FIRE_N)) { return; }
    if (ev->kind == (uint8_t)SEV_FIRE_REMARK) {
        text = fill_line(TXT_FIRE[line].text, who, -1);
        line_up(text, MSG_FRAMES * 2, PRIO_INFO);
        (void)printf("alert: FIRE_REMARK -> \"%s\"\n", text);
        s_remark_tick  = ev->tick;
        s_remark_shown = 1;
        s_reply_ms     = 0u;
        return;
    }
    if ((TXT_FIRE[line].reply == NULL) || (s_remark_shown == 0) ||
        (s_remark_tick != ev->tick)) {
        return;
    }
    text = fill_line(TXT_FIRE[line].reply, who, -1);
    (void)snprintf(s_reply, sizeof s_reply, "%s", text);
    s_reply_ms = now_ms + ((uint64_t)MSG_FRAMES * 17u);
}

static void fire_reply_due(uint64_t now_ms)
{
    if ((s_reply_ms == 0u) || (now_ms < s_reply_ms)) { return; }
    s_reply_ms = 0u;
    line_up(s_reply, MSG_FRAMES * 2, PRIO_INFO);
    (void)printf("alert: FIRE_REPLY -> \"%s\"\n", s_reply);
}

static void handle(const sim_event_t *ev, uint64_t now_ms)
{
    int kind = (int)ev->kind;
    int who  = ((ev->pawn >= 0) && (ev->pawn < g_sim.pawn_n)) ? (int)ev->pawn : -1;
    int lt   = leader_tile();
    int ear  = -1;   /* who heard a relayed shout; -1 nobody */

    if ((kind <= SEV_NONE) || (kind >= SEV_KIND_COUNT)) { return; }
    s_told[kind]++;
    if (kind == SEV_HIGH_TIDE) { s_high_tide = 1; return; }   /* the autosave's */
    /* Which fall card is told by how the last of the colony died; a
     * stranger's death after it is not the colony's. */
    if ((ev->pawn >= 0) && (ev->pawn < g_sim.pawn_n) &&
        (g_sim.pawn[ev->pawn].joined != 0u)) {
        if (kind == SEV_DROWNED) { s_last_death = ALERTS_DEATH_WATER; }
        if ((kind == SEV_DIED_OF_NEED) && (ev->other >= 0) && (ev->other < NEED_COUNT)) {
            s_last_death = (int)ev->other;
        }
    }

    /* Noises: no shout, no rate limit, a per-frame cap. */
    if (kind == SEV_SPLASH) {
        /* The picture is not capped with the sound: the cap keeps a wading
         * colony from a drumroll, and a ring the player can see should not
         * go missing because someone else splashed first this frame. */
        world_splash_at(ev->tile);
        if ((s_hits_left > 0) && noise_near(ev)) {
            s_hits_left--;
            play_from(SFX_SPLASH, 80, ev->tile, 0);
        }
        return;
    }
    if (kind == SEV_WORK_HIT) { work_hit(ev, who, now_ms); return; }
    if (is_relayed(kind)) {
        /* Somebody's life. It travels through the colony, not through
         * the leader's ears. The shouter may already be dead here (the sim
         * pushes the death and then kills the pawn), so this asks only that
         * he was one of ours. */
        int32_t at;

        if ((who < 0) || (g_sim.pawn[who].joined == 0u)) { return; }
        at = (ev->tile >= 0) ? ev->tile : g_sim.pawn[who].tile;
        if (who == g_sim.leader) {
            /* His own voice. He is the player's ears, so there is nothing to
             * pass along -- and his death is the fall card's business. */
            if ((kind == SEV_DROWNED) || (kind == SEV_DIED_OF_NEED)) { return; }
            ear = who;
        } else {
            ear = relay_hearer(at, who);
            relay_report(ev, who, at, ear);
            if ((kind == SEV_DROWNED) || (kind == SEV_DIED_OF_NEED)) {
                s_lost[who]     = (uint8_t)((ear >= 0) ? LOST_HEARD : LOST_UNHEARD);
                s_lost_day[who] = g_sim.tick / SIM_DAY_TICKS;
            }
            if (ear < 0) { return; }   /* he was alone: nobody knows */
        }
    } else if (!is_global(kind)) {
        int32_t from;

        if ((who < 0) || !pawn_can_shout(who)) { return; }
        from = (ev->tile >= 0) ? ev->tile : g_sim.pawn[who].tile;
        if ((lt >= 0) && (tile_dist(from, lt) >= alert_earshot_from(from, lt))) {
            return;   /* out of earshot: the leader never knew */
        }
    }
    if ((kind == SEV_FIRE_REMARK) || (kind == SEV_FIRE_REPLY)) {
        fire_talk(ev, who, now_ms);
        return;
    }
    if (kind == SEV_NEED_MATERIAL) { need_material(ev, who, now_ms); return; }
    if (kind == SEV_HEARTH_LOW)    { hearth_low(ev, who, now_ms); return; }
    if (kind == SEV_NEED_LOW)      { need_low(ev, who, now_ms); return; }
    if (repeated(kind, who, now_ms)) { return; }

    switch (kind) {
    case SEV_WATER_AT_FEET:
        shout(ev, who, -1, SEV_WATER_AT_FEET, PRIO_INFO, now_ms);
        break;
    case SEV_CUT_OFF:
        /* In the colonist's own words if the leader heard him, and in the
         * hearer's if it was passed along. Either way the pan and the arrow
         * go to the man who is trapped, not to the one speaking: what the
         * colony has just learned is WHERE HE IS. */
        if (ear == g_sim.leader) {
            shout(ev, who, -1, SEV_CUT_OFF, PRIO_CRITICAL, now_ms);
        } else {
            shout_at(ev, ear, who, &TXT_SHOUT_LIST_CUT_OFF_RELAY,
                     PRIO_CRITICAL, now_ms, who);
        }
        crit_queue(who, now_ms);
        break;
    case SEV_DROWNED:
        /* Passed along, and now that means something: the hearer was
         * near enough to hear it happen. A colonist who drowns with nobody in
         * earshot says nothing here at all -- the accepted cost.
         * The sim still writes EV_DROWNED to the chronicle either
         * way, so the record can say what happened even though nobody knew at
         * the time. */
        shout(ev, ear, who, SEV_DROWNED, PRIO_CRITICAL, now_ms);
        crit_queue(ear, now_ms);
        break;
    case SEV_STOCKPILE_FULL:
        shout(ev, who, -1, SEV_STOCKPILE_FULL, PRIO_INFO, now_ms);
        break;
    case SEV_NEED_FAILING:
        /* A need empty: the warning has become an alarm, for anyone. */
        shout(ev, who, -1, SEV_NEED_FAILING, PRIO_CRITICAL, now_ms);
        crit_queue_any(who, now_ms);
        break;
    case SEV_DIED_OF_NEED:
        /* Passed along like a drowning, and unheard on the same terms. */
        shout(ev, ear, who, SEV_DIED_OF_NEED, PRIO_CRITICAL, now_ms);
        crit_queue(ear, now_ms);
        break;
    case SEV_CAMP_DONE: {
        int sp = (who >= 0) ? who : nearest_colonist(ev->tile, -1);

        shout(ev, sp, -1, SEV_CAMP_DONE, PRIO_NEWS, now_ms);
        play_from(SFX_BELL, 80, ev->tile, 1);
        break;
    }
    case SEV_TIDE_TURNING: {
        /* Nobody calls the tide in his sleep, nor every day once the colony
         * has come through a spring tide; the turn is still heard. */
        int sp = nearest_colonist(lt, -1);

        if ((g_sim.spring_highs == 0u) && (sp >= 0) && (asleep(sp) == 0)) {
            shout(ev, sp, -1, SEV_TIDE_TURNING, PRIO_NEWS, now_ms);
        }
        audio_play(SFX_TIDE_TURN, 100, 0);
        break;
    }
    case SEV_HIGH_GROUND:
        shout(ev, who, -1, SEV_HIGH_GROUND, PRIO_INFO, now_ms);
        break;
    case SEV_RALLIED:
        /* The rally line itself is the leader menu's (menus.c): one line. */
        bubble_add(who, now_ms);
        audio_play(SFX_RALLY, 100, 0);
        /* Nothing else tells a new player a roleless newcomer won't go off
         * to work, so say where it will be while he can still order it off. */
        if (keeps_at_side(who)) {
            s_side_pawn = who;
            s_side_armed[who] = 0u;
        }
        break;
    case SEV_CAMP_BEGUN:
        play_from(SFX_BUILD, 90, ev->tile, 0);
        break;
    case SEV_SPRING_SURVIVED:
        audio_play(SFX_BELL, 100, 0);
        break;
    case SEV_FLATS_OUT: {
        /* Said by the colonist nearest him if he can hear them, otherwise
         * it is his own sense of the sea. */
        int sp = (pawn_can_shout(who) && (lt >= 0) &&
                  (tile_dist(g_sim.pawn[who].tile, lt) <
                   alert_earshot_from(g_sim.pawn[who].tile, lt)))
                     ? who : g_sim.leader;

        if ((sp >= 0) && (asleep(sp) == 0)) {
            shout(ev, sp, -1, SEV_FLATS_OUT, PRIO_NEWS, now_ms);
        }
        break;
    }
    case SEV_FOUND_STRANGER: {
        /* A colonist found someone: the leader always hears it, and the
         * arrow points at the stranger, not the finder. */
        int sp = pawn_can_shout(who) ? who : g_sim.leader;
        int st = ((ev->other >= 0) && (ev->other < g_sim.pawn_n)) ? (int)ev->other : -1;

        if ((st < 0) || (g_sim.pawn[st].joined != 0u)) { break; }
        if (sp == g_sim.leader) {
            /* His own eyes: nobody is calling, and a name here would read as
             * the name of whoever the mark is over. */
            line_up(TXT_NIGHT_SEEN, MSG_FRAMES * 2, PRIO_NEWS);
            (void)printf("alert: %s -> \"%s\"\n", KIND_NAMES[ev->kind], TXT_NIGHT_SEEN);
            audio_play(SFX_SHOUT, SHOUT_VOL_LEADER, 0);
            bubble_add(st, now_ms);
            bubble_hold(st, now_ms + SEEN_ARROW_MS);
            break;
        }
        shout_at(ev, sp, -1, &TXT_SHOUT[SEV_FOUND_STRANGER], PRIO_NEWS, now_ms, st);
        break;
    }
    case SEV_WAY_HOME_CLOSING:
        /* Before anyone is wet: loud, with the arrow, but no pan -- there is
         * still time to act on it. And it is the relay's whole point:
         * this is the shout that used to fire into silence, and it now
         * arrives whenever ANY colonist was near enough to hear it. */
        if (ear == g_sim.leader) {
            shout(ev, who, -1, SEV_WAY_HOME_CLOSING, PRIO_CRITICAL, now_ms);
        } else {
            shout_at(ev, ear, who, &TXT_SHOUT_LIST_WAY_HOME_RELAY,
                     PRIO_CRITICAL, now_ms, who);
        }
        break;
    case SEV_SEA_TOOK: {
        int item = ((ev->other > ITEM_NONE) && (ev->other < ITEM_KINDS))
                       ? (int)ev->other : ITEM_WOOD;

        shout_from(ev, who, -1, item_lines(item, 1), PRIO_NEWS, now_ms);
        break;
    }
    case SEV_SEA_LEARNED:
        /* Not a shout: the colony's own knowing, as the gauge's prediction
         * half appears. This is kept for the LAST stage only; the earlier
         * ones come through SEV_TIDE_LEARNED below. */
        line_up(TXT_CHRON_SEA_LEARNED, MSG_FRAMES * 2, PRIO_NEWS);
        (void)printf("alert: SEA_LEARNED at tick %u\n", (unsigned)ev->tick);
        audio_play(SFX_TIDE_TURN, 100, 0);
        break;
    case SEV_TIDE_LEARNED:
        /* One rung of the tide-learning ladder. The last rung is SEA_LEARNED's line,
         * said just above, so this says the two before it and stays quiet for
         * the third rather than saying the same thing twice. */
        if (ev->other == (int16_t)SIM_TIDE_RHYTHM) {
            int r = sim_tide_rhythm(&g_world);

            line_up((r == SIM_RHYTHM_ONE_A_DAY)   ? TXT_CHRON_TIDE_ONE_A_DAY
                  : (r == SIM_RHYTHM_TWO_UNEQUAL) ? TXT_CHRON_TIDE_TWO_UNEQUAL
                                                  : TXT_CHRON_TIDE_TWO_EVEN,
                    MSG_FRAMES * 2, PRIO_NEWS);
        } else if (ev->other == (int16_t)SIM_TIDE_MARK) {
            line_up(TXT_CHRON_HIGH_WATER_MARK, MSG_FRAMES * 2, PRIO_NEWS);
        }
        (void)printf("alert: TIDE_LEARNED stage %d at tick %u\n",
                     (int)ev->other, (unsigned)ev->tick);
        break;
    case SEV_TIDE_LATER:
        line_up(TXT_CHRON_TIDE_LATER, MSG_FRAMES * 2, PRIO_NEWS);
        (void)printf("alert: TIDE_LATER at tick %u\n", (unsigned)ev->tick);
        break;
    case SEV_POLE_UP:
        line_up(TXT_CHRON_POLE_UP, MSG_FRAMES * 2, PRIO_NEWS);
        (void)printf("alert: POLE_UP at tick %u\n", (unsigned)ev->tick);
        play_from(SFX_BUILD, 90, ev->tile, 0);
        break;
    case SEV_POLE_LOST:
        /* Not a shout and not a disaster: the reading is simply gone until
         * somebody puts another one up. */
        line_up(TXT_CHRON_POLE_LOST, MSG_FRAMES * 2, PRIO_NEWS);
        (void)printf("alert: POLE_LOST at tick %u\n", (unsigned)ev->tick);
        break;
    case SEV_SCREEN_WANTED:
        shout(ev, who, -1, SEV_SCREEN_WANTED, PRIO_NEWS, now_ms);
        break;
    case SEV_SCREEN_UP:
        line_up(TXT_CHRON_SCREEN_UP, MSG_FRAMES * 2, PRIO_NEWS);
        (void)printf("alert: SCREEN_UP at tick %u\n", (unsigned)ev->tick);
        play_from(SFX_BUILD, 90, ev->tile, 0);
        break;
    case SEV_STORM_SIGN: {
        int k = ((ev->other >= 0) && (ev->other < TXT_SHOUT[SEV_STORM_SIGN].n)) ? (int)ev->other : 0;

        line_up(TXT_SHOUT[SEV_STORM_SIGN].line[k], MSG_FRAMES * 3, PRIO_NEWS);
        bubble_add(who, now_ms);
        (void)printf("alert: STORM_SIGN %d at tick %u\n", k, (unsigned)ev->tick);
        break;
    }
    case SEV_STORM_BLOWS:
        line_up(TXT_CHRON_STORM_BLOWS, MSG_FRAMES * 3, PRIO_NEWS);
        (void)printf("alert: STORM_BLOWS at tick %u\n", (unsigned)ev->tick);
        audio_play(SFX_TIDE_TURN, 100, 0);
        break;
    case SEV_STORM_FIRE_OUT:
        line_up(TXT_CHRON_STORM_FIRE_OUT, MSG_FRAMES * 3, PRIO_CRITICAL);
        /* The night's worst news is heard wherever he is. */
        audio_play(SFX_FIRE_OUT, 100, 0);
        (void)printf("alert: STORM_FIRE_OUT at tick %u\n", (unsigned)ev->tick);
        break;
    case SEV_STORM_PASSED:
        line_up(((g_sim.storm_fire_out == (uint8_t)STORM_FIRE_KEPT) &&
                 sim_any_fire_lit(&g_sim))                          ? TXT_NIGHT_STORM_HELD
                : (g_sim.storm_fire_out == (uint8_t)STORM_FIRE_OUT) ? TXT_NIGHT_STORM_LOST
                                                                    : TXT_CHRON_STORM_PASSED,
                MSG_FRAMES * 2, PRIO_NEWS);
        (void)printf("alert: STORM_PASSED at tick %u\n", (unsigned)ev->tick);
        break;
    case SEV_SCREEN_BEGUN:
    case SEV_POLE_BEGUN:
        play_from(SFX_BUILD, 90, ev->tile, 0);
        break;
    case SEV_NOT_BACK: {
        /* Nobody heard them, but the camp can count: who, and which way. */
        static char line[64];
        char        name[16];

        if ((who < 0) || (lt < 0)) { break; }
        bubble_put(who, 0, now_ms);
        if (ev->other < 0) { break; }   /* counted in the first one's line */
        text_pawn_name(who, name, sizeof name);
        if (ev->other > 0) {
            (void)text_fill(line, sizeof line, TXT_NIGHT_NOT_BACK_N, name, NULL, NULL,
                            (int)ev->other);
        } else {
            (void)text_fill(line, sizeof line, TXT_NIGHT_NOT_BACK, name,
                            way_to((int32_t)lt, ev->tile), NULL, 0);
        }
        line_up(line, MSG_FRAMES * 3, PRIO_CRITICAL);
        audio_play(SFX_SHOUT, SHOUT_VOL_LEADER, 0);
        (void)printf("alert: NOT_BACK -> \"%s\"\n", line);
        break;
    }
    case SEV_SHORE_NAMED:
        /* Not a shout -- the colony saying it has a place. */
        line_up(TXT_CHRON_SHORE_NAMED, MSG_FRAMES * 2, PRIO_NEWS);
        (void)printf("alert: SHORE_NAMED at tick %u\n", (unsigned)ev->tick);
        break;
    case SEV_SUCCEEDED:
        /* The player is steering someone else now. The card says who; the
         * view goes to them here rather than being dragged by the dead zone. */
        s_succ_dead = (int)ev->other;
        s_succ_heir = who;
        camera_centre_leader();
        (void)printf("alert: SUCCEEDED %d after %d at tick %u\n",
                     who, (int)ev->other, (unsigned)ev->tick);
        break;
    case SEV_FIRE_LIT: {
        /* Not a shout: the colony has warmth and a hot meal.
         * The template carries {NAME}, so it is FILLED here -- handing a
         * chronicle template straight to ui_message printed "?NAME? LIT A
         * FIRE." in every run that lit one. */
        char lit[64];
        char lighter[16];
        text_pawn_name(who, lighter, sizeof lighter);
        (void)text_fill(lit, sizeof lit, TXT_CHRON_FIRE_LIT, lighter, NULL, NULL, 0);
        play_from(SFX_BUILD, 90, ev->tile, 0);
        line_up(lit, MSG_FRAMES * 2, PRIO_NEWS);
        (void)printf("alert: FIRE_LIT at tick %u\n", (unsigned)ev->tick);
        break;
    }
    case SEV_FIRE_OUT:
    case SEV_FIRE_DROWNED:
        /* News, and the player has to be told: warmth and cooking go with it,
         * and a need with no source is the thing the fire exists to end. */
        line_up((ev->kind == (uint8_t)SEV_FIRE_DROWNED) ? TXT_CHRON_FIRE_DROWNED
                                                        : TXT_CHRON_FIRE_OUT,
                MSG_FRAMES * 2, PRIO_NEWS);
        (void)printf("alert: %s at tick %u\n",
                     (ev->kind == (uint8_t)SEV_FIRE_DROWNED) ? "FIRE_DROWNED" : "FIRE_OUT",
                     (unsigned)ev->tick);
        break;
    case SEV_MARK_BEATEN:
        /* The mark was provisional and the sea has just said so. */
        line_up(TXT_CHRON_MARK_BEATEN, MSG_FRAMES * 2, PRIO_NEWS);
        (void)printf("alert: MARK_BEATEN at %d, tick %u\n",
                     (int)ev->other, (unsigned)ev->tick);
        break;

    default:
        /* FIRST_WOOD/STONE: the chronicle's. LEADER_DIED, COLONY_FELL: the
         * cards'. */
        break;
    }
}

/* ---- footsteps, surf, bell ---------------------------------------------- */
static void footsteps(void)
{
    fb_t *fb   = plat_framebuffer();
    int   lt   = leader_tile();
    int   tier = (g_speed >= 16) ? 2 : ((g_speed >= 4) ? 1 : 0);
    int   pass;

    s_quiet_leader += (s_quiet_leader < 1000) ? 1 : 0;
    s_quiet_crowd  += (s_quiet_crowd < 1000) ? 1 : 0;
    /* Leader first, so the cap never silences his own feet. */
    for (pass = 0; pass < 2; ++pass) {
        int i;

        for (i = 0; i < g_sim.pawn_n; ++i) {
            int32_t t = g_sim.pawn[i].tile;
            int     moved;

            if ((pass == 0) != (i == g_sim.leader)) { continue; }
            moved = (s_step_tile[i] >= 0) && (s_step_tile[i] != t);
            s_step_tile[i] = t;
            if (!moved || (g_sim.pawn[i].alive == 0u) || (s_steps_left <= 0)) { continue; }
            s_step_n[i]++;
            {
                sfx_id id = (g_world.wet[t] != 0u) ? SFX_FOOTSTEP_WATER
                                                   : SFX_FOOTSTEP_GROUND;

                if (i == g_sim.leader) {
                    if (s_quiet_leader < k_step_gap_leader[tier]) { continue; }
                    audio_play(id, STEP_VOL_LEADER, 0);
                    s_quiet_leader = 0;
                    s_steps_left--;
                } else if (on_screen(i) && (lt >= 0) && (fb != NULL)) {
                    int d = tile_dist(t, lt);
                    int vol;
                    int half;
                    int pan;

                    if ((k_step_every[tier] == 0) || (d > STEP_RANGE) ||
                        (((int)s_step_n[i] % k_step_every[tier]) != 0) ||
                        (s_quiet_crowd < k_step_gap_crowd[tier])) { continue; }
                    vol  = STEP_VOL_NEAR - ((d * (STEP_VOL_NEAR - STEP_VOL_FAR)) / STEP_RANGE);
                    half = fb->w / 2;
                    pan  = ((cell_px(tcol(t)) + ((TILE_W * g_scale) / 2) - half) * 100) / half;
                    audio_play(id, vol, clampi(pan, -100, 100));
                    s_quiet_crowd = 0;
                    s_steps_left--;
                }
            }
        }
    }
}

/* 0..100 on a square curve: full at or inside `full`, nothing at `range`. */
static int near_curve(int d, int full, int range)
{
    int t;

    if (d < 0) { return 0; }
    t = clampi(((range - d) * 100) / (range - full), 0, 100);
    return (t * t) / 100;
}

/* 0..100 from how long until the water takes this ground: the three
 * segments described where the ROAR_ETA_* constants are set. */
static int roar_soon(int eta)
{
    if (eta >= ROAR_ETA_EDGE) { return 0; }
    if (eta >= ROAR_ETA_KNEE) {
        return (ROAR_EARLY_MIN * (ROAR_ETA_EDGE - eta)) / (ROAR_ETA_EDGE - ROAR_ETA_KNEE);
    }
    if (eta >= ROAR_ETA_BUILD) {
        return ROAR_EARLY_MIN + (((ROAR_EARLY_MAX - ROAR_EARLY_MIN) *
                                  (ROAR_ETA_KNEE - eta)) / (ROAR_ETA_KNEE - ROAR_ETA_BUILD));
    }
    if (eta >= ROAR_ETA_FULL) {
        return ROAR_EARLY_MAX + (((100 - ROAR_EARLY_MAX) * (ROAR_ETA_BUILD - eta)) /
                                 (ROAR_ETA_BUILD - ROAR_ETA_FULL));
    }
    return 100;
}

/* How much of the roar this ground makes: all of it up a creek, a tenth of
 * it out on the mud, and in between where the front is partly in a channel. */
static int roar_gate(int chan)
{
    return ROAR_FLAT_PCT + (((100 - ROAR_FLAT_PCT) * clampi(chan, 0, 100)) / 100);
}

/* The roar for the ground still to go under: for each band step ahead,
 * soon times near times how much of it is channel, and the loudest wins.
 * `*which` is that step (for the pan), or -1 if none is heard. 0 while the
 * tide falls. */
static int roar_ahead(const flood_view_t *f, int *which)
{
    int best = 0;
    int k;

    *which = -1;
    if (f->rising == 0) { return 0; }
    for (k = 0; k <= FLOOD_AHEAD; ++k) {
        int v;

        if ((f->ahead_d[k] < 0) || (f->ahead_eta[k] < 0)) { continue; }
        v = (roar_soon(f->ahead_eta[k]) *
             near_curve(f->ahead_d[k], ROAR_FULL, ROAR_RANGE)) / 100;
        v = (v * roar_gate(f->ahead_chan[k])) / 100;
        if (v > best) { best = v; *which = k; }
    }
    return best;
}

/* Waders going up off flats the front is about to take. The first step
 * ahead that is open ground, near enough to hear and close enough in time,
 * on a stretch this tide has not already flushed. */
static void bird_flush(const flood_view_t *f, uint64_t now_ms)
{
    int k;

    if (f->rising != s_bird_rising) {   /* the tide turned: every flat is fresh */
        (void)memset(s_bird_spent, 0, sizeof s_bird_spent);
        s_bird_rising = f->rising;
    }
    if ((f->rising == 0) || ((now_ms - s_bird_ms) < BIRD_GAP_MS)) { return; }
    for (k = 0; k <= FLOOD_AHEAD; ++k) {
        int tile = f->ahead_tile[k];
        int d    = f->ahead_d[k];
        int eta  = f->ahead_eta[k];
        int cell_c;
        int cell_r;
        int vol;

        if ((tile < 0) || (d < 0) || (d > BIRD_RANGE)) { continue; }
        if ((eta < BIRD_ETA_MIN) || (eta > BIRD_ETA_MAX)) { continue; }
        if (f->ahead_chan[k] > BIRD_CHAN_MAX) { continue; }
        cell_c = tcol(tile) / BIRD_CELL;
        cell_r = trow(tile) / BIRD_CELL;
        if (s_bird_spent[cell_r][cell_c] != 0u) { continue; }
        s_bird_spent[cell_r][cell_c] = 1u;
        vol = BIRD_VOL_NEAR - ((d * (BIRD_VOL_NEAR - BIRD_VOL_FAR)) / BIRD_RANGE);
        play_from(SFX_BIRDS_UP, vol, tile, 0);
        s_bird_ms = now_ms;
        s_bird_tile = tile;
        return;
    }
}

/* The flood front: the roar, its direction, and the surf's level. */
static void flood_sound(uint64_t now_ms)
{
    const flood_view_t *f = &s_flood;

    if ((s_frames % FLOOD_EVERY) == 0u) {
        int speed = ROAR_SPEED_GUESS;
        int level;
        int surge;
        int k;

        {
            uint64_t t0 = wall_us();
            uint32_t us;

            flood_scan(&s_flood);
            us = (uint32_t)(wall_us() - t0);
            s_flood_us += us;
            s_flood_n++;
            if (us > s_flood_max) { s_flood_max = us; }
        }
        s_surge = clampi(s_surge - 1 + (f->flooded * ROAR_SURGE_PER), 0, ROAR_SURGE_MAX);
        if (f->step_ticks > 0) {
            speed = clampi((ROAR_FAST_TICKS * 100) / f->step_ticks, ROAR_SLOW_MIN, 100);
        }
        level = roar_ahead(f, &k);
        /* The surge answers to the channel too: a lot of mud going under at
         * once is still a lot of mud, and swelling the roar for it would put
         * back most of what gating it took away. */
        surge = (s_surge * ((k >= 0) ? roar_gate(f->ahead_chan[k]) : 0)) / 100;
        s_roar = clampi((((level * speed) / 100) * (100 + surge)) / 100, 0, 100);
        if (k >= 0) {
            int ax = abs(f->ahead_dx[k]);
            int ay = abs(f->ahead_dy[k]);
            int len = ((ax > ay) ? ax : ay) + 1;

            s_roar_pan = clampi((f->ahead_dx[k] * 100) / len, -ROAR_PAN_MAX, ROAR_PAN_MAX);
        }
        s_surf_target = SURF_FLOOR +
                        (((100 - SURF_FLOOR) * near_curve(f->shore_d, 0, SURF_RANGE)) / 100);
        if ((f->creek_tile >= 0) && (f->creek_d <= GURGLE_RANGE) &&
            ((now_ms - s_gurgle_ms) >= GURGLE_GAP_MS)) {
            play_from(SFX_GURGLE, GURGLE_VOL, f->creek_tile, 0);
            s_gurgle_ms = now_ms;
        }
        s_bird_tile = -1;
        bird_flush(f, now_ms);
        audio_set_roar(s_roar, s_roar_pan);
        /* The music withdraws from the TIDE, not from the roar: on open
         * flats the water is almost silent and the score must still go. */
        /* ... and a storm's wind is no more to be played over than the sea. */
        music_set_flood((wind_level() > s_roar) ? wind_level() : s_roar, f->rising, f->arrive_eta);
        if (s_roar_log != 0) {
            int a;

            (void)printf("roar: tick %u phase %u wl %u %s front %d shore %d flooded %d "
                         "step %d surge %d roar %d chan %d pan %d surf %d at %d,%d "
                         "dir %d,%d eta %d press %d music %d/%d ahead",
                         (unsigned)g_sim.tick, (unsigned)g_world.tide.phase,
                         (unsigned)g_world.tide.waterline, (f->rising != 0) ? "up" : "dn",
                         f->front_d, f->shore_d, f->flooded, f->step_ticks, s_surge,
                         s_roar, (k >= 0) ? f->ahead_chan[k] : 0, s_roar_pan, s_surf_target,
                         tcol(leader_tile()), trow(leader_tile()), f->front_dx, f->front_dy,
                         f->arrive_eta, music_flood_press(), music_state(),
                         music_gain_permille());
            for (a = 1; a <= FLOOD_AHEAD; ++a) {
                (void)printf(" %d/%d/%d", f->ahead_d[a], f->ahead_eta[a], f->ahead_chan[a]);
            }
            if (s_gurgle_ms == now_ms) { (void)printf(" GURGLE"); }
            if (s_bird_tile >= 0) {
                (void)printf(" BIRDS %d,%d", tcol(s_bird_tile), trow(s_bird_tile));
            }
            (void)printf("\n");
        }
    }
    s_surf_level += (s_surf_target - s_surf_level) / 8;
    if (s_surf_level != s_surf_target) {
        s_surf_level += (s_surf_target > s_surf_level) ? 1 : -1;
    }
    audio_set_ambient(s_surf_level);
}

void alerts_roar_log(int on) { s_roar_log = on; }

/* ---- storm, fire, and what his hands do ---------------------------------- */

/* A triangle wave, 0..100, `period` frames long. */
static int tri(uint32_t f, uint32_t period)
{
    int p = (int)(((f % period) * 200u) / period);

    return (p <= 100) ? p : (200 - p);
}

static int wind_level(void)
{
    int half;
    int p;
    int rise;
    int fall;
    int gust;

    if (!sim_storm_blowing(&g_world)) { return 0; }
    half = (int)site_half_ticks(&g_world.site);
    p    = (int)g_world.tide.phase;
    rise = clampi(((p + (int)SIM_BLOW_BEFORE - half) * 100) / (int)SIM_BLOW_BEFORE, 0, 100);
    fall = clampi(((half + (int)SIM_BLOW_AFTER - p) * 100) / (int)SIM_BLOW_AFTER, 0, 100);
    if (fall < rise) { rise = fall; }
    gust = 70 + ((tri(s_frames, WIND_GUST_A) * 20) / 100) +
           ((tri(s_frames, WIND_GUST_B) * 10) / 100);
    return ((WIND_MIN + (((100 - WIND_MIN) * rise) / 100)) * gust) / 100;
}

/* The crackle of the nearest lit fire, to the leader or to the middle of the
 * view, whichever is nearer. */
static void fire_near(int32_t tile, int32_t centre, int *best, int *pan)
{
    int lt = leader_tile();
    int d;
    int v;

    if ((tile < 0) || (lt < 0)) { return; }
    d = tile_dist(tile, lt);
    if (tile_dist(tile, centre) < d) { d = tile_dist(tile, centre); }
    v = near_curve(d, FIRE_FULL, FIRE_RANGE);
    if (v > *best) {
        *best = v;
        *pan  = clampi((tcol(tile) - tcol(lt)) * 100 / FIRE_RANGE, -75, 75);
    }
}

/* One of the colony's fires has stopped burning: heard if in earshot, as
 * water if the sea took it. Read off the fires themselves, since the sim's
 * word of it does not always have anyone to say it. */
static void fire_watch(int32_t was, int32_t is)
{
    if ((was < 0) || (is >= 0)) { return; }
    /* The wind taking the last one has its own word and its own sound. */
    if ((g_sim.blowing != 0u) && !sim_any_fire_lit(&g_sim) &&
        (world_water_depth(&g_world, (int)was) == 0u)) { return; }
    play_from((world_water_depth(&g_world, (int)was) != 0u) ? SFX_SPLASH : SFX_FIRE_OUT,
              FIRE_OUT_VOL, was, 0);
}

static void weather_sound(void)
{
    int32_t loose  = sim_fire_tile(&g_sim);
    int32_t hearth = sim_hearth_lit(&g_sim) ? sim_hearth_tile(&g_sim) : -1;
    int     cc     = clampi(g_vx + (vis_w() / 2), 0, WORLD_W - 1);
    int     cr     = clampi(g_vy + (vis_h() / 2), 0, WORLD_H - 1);
    int32_t centre = (int32_t)((cr * WORLD_W) + cc);
    int     level  = 0;
    int     pan    = 0;
    int     i;

    fire_watch(s_fire_loose, loose);
    fire_watch(s_fire_hearth, hearth);
    s_fire_loose  = loose;
    s_fire_hearth = hearth;
    fire_near(loose, centre, &level, &pan);
    fire_near(hearth, centre, &level, &pan);
    for (i = 0; i < g_sim.pawn_n; ++i) {
        fire_near(sim_stranger_fire(&g_sim, i), centre, &level, &pan);
    }
    audio_set_fire(level, pan);
    audio_set_wind(wind_level());
}

/* The leader drinking, eating, taking up and setting down. Read from his
 * state, so it costs the sim nothing. */
static void hand_sounds(void)
{
    int l = g_sim.leader;
    int act;
    int carry;

    if ((l < 0) || (l >= g_sim.pawn_n) || (g_sim.pawn[l].alive == 0u)) {
        s_hand_pawn = -1;
        return;
    }
    act   = sim_pawn_need_act(&g_sim, l);
    carry = (int)g_sim.pawn[l].carry;
    if (l == s_hand_pawn) {
        if ((act == NEED_ACT_DRINK) && (s_hand_act != act)) {
            audio_play(SFX_GURGLE, DRINK_VOL, 0);
        } else if ((act == NEED_ACT_EAT) && (s_hand_act != act)) {
            audio_play(SFX_EAT, HANDS_VOL, 0);
        } else if (carry > s_hand_carry) {
            audio_play(SFX_GATHER, HANDS_VOL, 0);
        } else if ((carry < s_hand_carry) && (act != NEED_ACT_EAT)) {
            /* A mouthful from the hand is not a load set down. */
            audio_play(SFX_PUT_DOWN, HANDS_VOL, 0);
        }
    }
    s_hand_pawn  = l;
    s_hand_act   = act;
    s_hand_carry = carry;
}

/* ---- injection (tests and screenshots) ---------------------------------- */
static int pick_pawn(int how)
{
    int lt   = leader_tile();
    int best = -1;
    int bd   = 0;
    int i;

    if (how >= 0) { return (how < g_sim.pawn_n) ? how : -1; }
    if (how == PICK_LEADER) { return g_sim.leader; }
    if ((how == PICK_NONE) || (lt < 0)) { return -1; }
    /* far / near: colonists the leader could hear. stranger: the nearest
     * living stranger, who must never be heard. */
    for (i = 0; i < g_sim.pawn_n; ++i) {
        int d;

        if (i == g_sim.leader) { continue; }
        if (how == PICK_STRANGER) {
            if ((g_sim.pawn[i].alive == 0u) || (g_sim.pawn[i].joined != 0u)) { continue; }
        } else if (!pawn_can_shout(i)) {
            continue;
        }
        d = tile_dist(g_sim.pawn[i].tile, lt);
        if ((how != PICK_STRANGER) &&
            (d >= alert_earshot_from(g_sim.pawn[i].tile, lt))) { continue; }
        if ((best < 0) || ((how == PICK_FAR) ? (d > bd) : (d < bd))) { best = i; bd = d; }
    }
    return best;
}

static void inject_due(void)
{
    int k;

    for (k = 0; k < s_inject_n; ++k) {
        inject_t *in = &s_inject[k];
        int       p;

        if ((in->frame == 0xFFFFFFFFu) || (s_presents < in->frame)) { continue; }
        p = pick_pawn(in->pawn);
        sim_events_push(&g_sim.bus, g_sim.tick, (uint8_t)in->kind, (int16_t)p,
                        (p >= 0) ? g_sim.pawn[p].tile : -1, (int16_t)in->other);
        (void)printf("inject: frame %u %s pawn %d\n", (unsigned)s_presents,
                     KIND_NAMES[in->kind], p);
        in->frame = 0xFFFFFFFFu;
    }
}

static int parse_one(const char *s)
{
    char     buf[48];
    char    *f[4];
    int      nf = 0;
    char    *p;
    inject_t in;
    int      k;

    if ((strlen(s) >= sizeof buf) || (s_inject_n >= MAX_INJECT)) { return 0; }
    (void)strcpy(buf, s);
    p = buf;
    f[nf++] = p;
    while ((*p != '\0') && (nf < 4)) {
        if (*p == ':') { *p = '\0'; f[nf++] = p + 1; }
        p++;
    }
    if (nf < 3) { return 0; }
    in.frame = (uint32_t)strtoul(f[0], NULL, 10);
    in.kind  = -1;
    for (k = 1; k < SEV_KIND_COUNT; ++k) {
        if (strcmp(f[1], KIND_NAMES[k]) == 0) { in.kind = k; }
    }
    if ((in.kind < 0) && (f[1][0] >= '0') && (f[1][0] <= '9')) { in.kind = atoi(f[1]); }
    if ((in.kind <= 0) || (in.kind >= SEV_KIND_COUNT)) { return 0; }
    if (strcmp(f[2], "far") == 0)         { in.pawn = PICK_FAR; }
    else if (strcmp(f[2], "near") == 0)   { in.pawn = PICK_NEAR; }
    else if (strcmp(f[2], "leader") == 0) { in.pawn = PICK_LEADER; }
    else if (strcmp(f[2], "stranger") == 0) { in.pawn = PICK_STRANGER; }
    else                                  { in.pawn = atoi(f[2]); }
    if (in.pawn < PICK_STRANGER) { return 0; }
    in.other = (nf > 3) ? atoi(f[3]) : 0;
    s_inject[s_inject_n++] = in;
    return 1;
}

int alerts_inject_args(int argc, char **argv)
{
    int i;

    for (i = 1; i + 1 < argc; ++i) {
        char  spec[256];
        char *tok;
        char *save = NULL;

        if (strcmp(argv[i], "--inject") != 0) { continue; }
        if (strlen(argv[i + 1]) >= sizeof spec) { return 0; }
        (void)strcpy(spec, argv[i + 1]);
        for (tok = strtok_r(spec, ",", &save); tok != NULL;
             tok = strtok_r(NULL, ",", &save)) {
            if (parse_one(tok) == 0) {
                (void)printf("--inject: bad \"%s\" (want FRAME:KIND:PAWN[:OTHER])\n", tok);
                return 0;
            }
        }
    }
    return 1;
}

/* ---- public ------------------------------------------------------------- */
void alerts_reset(void)
{
    int i;

    (void)memset(s_last_ms, 0, sizeof s_last_ms);
    (void)memset(s_hammer, 0, sizeof s_hammer);
    (void)memset(s_need_ms, 0, sizeof s_need_ms);
    s_hearth_ms = 0u;
    s_season    = -1;
    (void)memset(s_low_ms, 0, sizeof s_low_ms);
    (void)memset(s_lead_low, 0, sizeof s_lead_low);
    (void)memset(s_told, 0, sizeof s_told);
    s_reply_ms     = 0u;
    s_remark_shown = 0;
    s_succ_dead = -1;
    (void)memset(s_lost, 0, sizeof s_lost);
    s_side_pawn    = -1;
    s_side_init    = 0;
    for (i = 0; i < SIM_MAX_PAWNS; ++i) {
        s_step_tile[i] = -1;
        s_step_n[i] = (uint8_t)i;   /* staggered, so walkers do not step in unison */
    }
    s_quiet_leader = 1000;
    s_quiet_crowd  = 1000;
    for (i = 0; i < MAX_BUBBLES; ++i) { s_bubble[i].pawn = -1; s_bubble[i].until_ms = 0u; }
    s_prev_recall = g_world.recall;
    s_crit_n = 0;
    s_crit_state = CRIT_IDLE;
    s_surf_level = SURF_FLOOR;
    s_surf_target = SURF_FLOOR;
    s_roar = 0;
    s_roar_pan = 0;
    music_set_flood(0, 0, -1);
    s_surge = 0;
    s_gurgle_ms = 0u;
    (void)memset(s_bird_spent, 0, sizeof s_bird_spent);
    s_bird_ms = 0u;
    s_bird_rising = 0;
    s_bird_tile = -1;
    flood_reset();
    worksnd_reset();
    s_fire_loose  = -1;
    s_fire_hearth = -1;
    s_hand_pawn   = -1;
    s_high_tide = 0;
    s_last_death = ALERTS_DEATH_NONE;
    s_spread_due = 0u;
    firstday_reset();
}

/* What the leader is doing, for the message line. */
static const char *work_word(int kind)
{
    if (kind == JOB_KIND_QUARRY) { return "QUARRYING"; }
    if (kind == JOB_KIND_DIG)    { return "DIGGING"; }
    if (kind == JOB_KIND_CHOP)   { return "CHOPPING"; }
    if (kind == JOB_KIND_CUT)    { return "CUTTING"; }
    if (kind == JOB_KIND_RAKE)   { return "RAKING"; }
    if (kind == JOB_KIND_GATHER) { return "GATHERING"; }
    if (kind == JOB_KIND_RAISE)  { return "RAISING"; }
    return "BUILDING";
}

/* The leader's own work shows its progress, so a long job never looks
 * stuck: "MINING 40%" while he stands at it. Any shout outranks it. */
static void leader_work_line(void)
{
    char line[24];
    int  pct;
    int  kind = sim_leader_work(&g_sim, &g_world, &pct);

    if (g_mode != MODE_MAP) { return; }
    if (kind < 0) {
        /* ... or what he is doing for himself, and how full it is. */
        int act = sim_pawn_need_act(&g_sim, g_sim.leader);

        if (act == NEED_ACT_EAT) {
            (void)snprintf(line, sizeof line, TXT_STATUS_EATING " %d%%", sim_need_pct(&g_sim, g_sim.leader, NEED_HUNGER));
        } else if (act == NEED_ACT_WARM) {
            (void)snprintf(line, sizeof line, TXT_STATUS_WARMING " %d%%", sim_need_pct(&g_sim, g_sim.leader, NEED_WARMTH));
        } else if (act == NEED_ACT_SLEEP) {
            (void)snprintf(line, sizeof line, TXT_STATUS_SLEEPING " %d%%", sim_need_pct(&g_sim, g_sim.leader, NEED_REST));
        } else if (act == NEED_ACT_DRINK) {
            (void)snprintf(line, sizeof line, TXT_STATUS_DRINKING " %d%%", sim_need_pct(&g_sim, g_sim.leader, NEED_THIRST));
        } else {
            return;
        }
        ui_message(line, 20, MSG_PRI_INFO);
        return;
    }
    (void)snprintf(line, sizeof line, "%s %d%%", work_word(kind), pct);
    ui_message(line, 20, MSG_PRI_INFO);
}

/* --events: every event the sim raises, on stdout, before the game decides
 * whether the leader hears it. A harness plays off this stream (tools/
 * autoplay.py); the game's own reaction is unchanged. */
static int s_events_log;

void alerts_events_log(int on) { s_events_log = on; }

static void event_line(const sim_event_t *ev)
{
    int kind = (int)ev->kind;

    if (s_events_log == 0) { return; }
    (void)printf("event: tick %u %s pawn %d tile %d,%d other %d\n",
                 (unsigned)ev->tick,
                 ((kind > 0) && (kind < SEV_KIND_COUNT)) ? KIND_NAMES[kind] : "?",
                 (int)ev->pawn,
                 (ev->tile >= 0) ? ((int)ev->tile % WORLD_W) : -1,
                 (ev->tile >= 0) ? ((int)ev->tile / WORLD_W) : -1,
                 (int)ev->other);
}

/* --events: how far each living colonist is from his nearest living
 * companion, every SPREAD_EVERY ticks. This is the DENOMINATOR the relay's
 * reach has to be chosen against -- how often a colony of three has anybody
 * in range at all -- measured over a whole run rather than over the handful
 * of ticks somebody happens to shout. Off unless --events is on: it is an
 * instrument, not part of the game. */
#define SPREAD_EVERY 250   /* TUNE: ticks between censuses */

static void spread_census(void)
{
    char line[160];
    int  o = 0;
    int  i;

    if ((s_events_log == 0) || (g_sim.tick < s_spread_due)) { return; }
    s_spread_due = g_sim.tick + (uint32_t)SPREAD_EVERY;
    line[0] = '\0';
    for (i = 0; (i < g_sim.pawn_n) && (o < (int)(sizeof line) - 16); ++i) {
        int d = -1;
        int j;

        if (!pawn_can_shout(i)) { continue; }
        for (j = 0; j < g_sim.pawn_n; ++j) {
            int dd;

            if ((j == i) || !pawn_can_shout(j)) { continue; }
            dd = tile_dist(g_sim.pawn[i].tile, g_sim.pawn[j].tile);
            if ((d < 0) || (dd < d)) { d = dd; }
        }
        o += snprintf(&line[o], sizeof line - (size_t)o, " %d:%d", i, d);
    }
    (void)printf("relay: spread tick %u%s\n", (unsigned)g_sim.tick, line);
}

/* --events: the first time each colonist holds a job of each kind,
 * with the roles it held then. A colonist with no role is a general hand and
 * takes any designated job; this is how a whole run shows one doing it
 * (tools/soak.py `rallied_works`). An instrument, off unless --events. */
static uint16_t s_work_seen[SIM_MAX_PAWNS];

static void work_census(void)
{
    static const char *const KIND[JOB_KIND_COUNT] = {
        "QUARRY", "HAUL", "CHOP", "BUILD", "SUPPLY", "DIG", "CUT", "RAKE",
        "GATHER", "RAISE"
    };
    int i;

    if (s_events_log == 0) { return; }
    for (i = 0; (i < g_sim.pawn_n) && (i < SIM_MAX_PAWNS); ++i) {
        const pawn_t *pw = &g_sim.pawn[i];
        int           j  = (int)pw->job;
        int           k;

        if ((pw->alive == 0u) || (j < 0) || (j >= SIM_MAX_JOBS)) { continue; }
        k = (int)g_sim.job[j].kind;
        if ((k < 0) || (k >= JOB_KIND_COUNT))                   { continue; }
        if ((s_work_seen[i] & (uint16_t)(1u << k)) != 0u)        { continue; }
        s_work_seen[i] |= (uint16_t)(1u << k);
        (void)printf("work: pawn %d roles %u joined %u first %s at tick %u\n",
                     i, (unsigned)pw->roles, (unsigned)pw->joined, KIND[k],
                     (unsigned)g_sim.tick);
    }
}

/* --events: each believer's belief whenever it moves, and each deed as it is
 * chronicled, named from the deed table so a new deed needs no line here.
 * Instruments for measuring how rare deeds are; off unless --events. */
static uint8_t  s_belief_seen[SIM_MAX_PAWNS];
static uint32_t s_deeds_seen;

static int pawn_of_ref(ent_ref_t ref)
{
    int i;

    for (i = 0; i < g_sim.pawn_n; ++i) {
        ent_ref_t r;

        if (chron_ref_find(ent_key_make(chron_run_ordinal(), g_sim.pawn[i].id), &r) &&
            (r.v == ref.v)) {
            return i;
        }
    }
    return -1;
}

static void belief_census(void)
{
    int i;

    if (s_events_log == 0) { return; }
    for (i = 0; (i < g_sim.pawn_n) && (i < SIM_MAX_PAWNS); ++i) {
        int o = sim_pawn_origin(&g_world, i);

        if (!sim_origin_believes(o))                              { continue; }
        if (s_belief_seen[i] == (uint8_t)(g_sim.pawn[i].belief + 1u)) { continue; }
        s_belief_seen[i] = (uint8_t)(g_sim.pawn[i].belief + 1u);
        (void)printf("belief: pawn %d origin %d belief %u at tick %u\n",
                     i, o, (unsigned)g_sim.pawn[i].belief, (unsigned)g_sim.tick);
    }
}

static void deed_census(void)
{
    static chron_event_t tail[64];
    uint32_t             now;
    int                  want;
    int                  n;
    int                  i;

    if (s_events_log == 0) { return; }
    now = chron_appended();
    if (now == s_deeds_seen) { return; }
    want = ((now - s_deeds_seen) > 64u) ? 64 : (int)(now - s_deeds_seen);
    s_deeds_seen = now;
    n = chron_tail(g_sim.chron_path, tail, want);
    for (i = 0; i < n; ++i) {
        int d = deed_of(tail[i].type);

        if (d < 0) { continue; }
        (void)printf("deed: %s pawn %d target %d at tick %u\n", DEEDS[d].name,
                     pawn_of_ref(tail[i].actor),
                     (DEEDS[d].has_target != 0u) ? pawn_of_ref(tail[i].target) : -1,
                     (unsigned)tail[i].tick);
    }
}

/* THE SEASON TURNING IS SAID, once, the morning the ground changes colour. */

static void season_line(void)
{
    static const char *const LINE[5] = { NULL, TXT_NIGHT_GRASS_GREEN, TXT_NIGHT_GRASS_BROWN,
                                         TXT_NIGHT_GRASS_DRY, TXT_NIGHT_GRASS_DULL };
    int now = (int)sim_season(&g_sim);

    if (s_season < 0) { s_season = now; }
    if (now == s_season) { return; }
    s_season = now;
    if (LINE[season_turn()] != NULL) { line_up(LINE[season_turn()], MSG_FRAMES * 2, PRIO_INFO); }
}

void alerts_frame(uint64_t now_ms)
{
    sim_event_t ev;
    int         guard = 0;

    s_steps_left = STEPS_PER_FRAME;
    s_hits_left  = HITS_PER_FRAME;
    spread_census();
    work_census();
    belief_census();
    deed_census();
    inject_due();
    season_line();
    while ((guard < SIM_EVENT_CAP) && sim_events_pop(&g_sim.bus, &ev)) {
        event_line(&ev);
        /* The leader hearing a call is not finding them: he still has the walk. */
        if ((ev.kind != (uint8_t)SEV_FOUND_STRANGER) || ((int)ev.pawn != g_sim.leader)) {
            firstday_event((int)ev.kind);
        }
        handle(&ev, now_ms);
        guard++;
    }
    side_switch();
    /* KEEPS AT YOUR SIDE waits for the newcomer's own words, and is dropped
     * if it was given an order or a fire was lit while they were read. */
    if ((s_side_pawn >= 0) && (s_crit_state == CRIT_IDLE) &&
        ((g_msg == NULL) || (g_now_ms >= g_msg_until_ms))) {
        if (keeps_at_side(s_side_pawn)) {
            char name[16];

            text_pawn_name(s_side_pawn, name, sizeof name);
            (void)text_fill(s_side_line, sizeof s_side_line,
                            TXT_RALLY_SIDE[(g_sim.tick + (uint32_t)s_side_pawn) %
                                           (uint32_t)TXT_RALLY_SIDE_N],
                            name, NULL, NULL, 0);
            line_up(s_side_line, MSG_FRAMES * 2, PRIO_NEWS);
            (void)printf("alert: SIDE LINE \"%s\" pawn %d at tick %u\n", s_side_line,
                         s_side_pawn, (unsigned)g_sim.tick);
        }
        s_side_pawn = -1;
    }
    /* The bell: RECALL raises it. */
    if ((g_world.recall != 0u) && (s_prev_recall == 0u)) {
        audio_play(SFX_BELL, 100, 0);
    }
    s_prev_recall = g_world.recall;
    fire_reply_due(now_ms);
    need_rearm();
    leader_work_line();
    footsteps();
    worksnd_frame((uint32_t)now_ms);
    flood_sound(now_ms);
    weather_sound();
    hand_sounds();
    crit_service(now_ms);
    s_frames++;
}

int alerts_hold(void) { return s_crit_state != CRIT_IDLE; }

/* A press once the camera has arrived ends the look: he has seen it, and a
 * press that did nothing read as a dropped button. */
void alerts_look_done(void)
{
    if (s_crit_state == CRIT_HOLD) { s_crit_t0 = 0u; }
}

int alerts_take_succession(int *dead, int *heir)
{
    if (s_succ_dead < 0) { return 0; }
    *dead = s_succ_dead;
    *heir = s_succ_heir;
    s_lost[s_succ_dead] = 0u;   /* one death, one card */
    s_succ_dead = -1;
    return 1;
}

/* The next of the colony to be told of as dead, not the leader: one who was
 * heard as soon as the shout has been read, one nobody heard at the next
 * dawn, when they are not there. Returns 1 and who. */
int alerts_take_lost(int *who, int *heard)
{
    int p;

    for (p = 0; p < SIM_MAX_PAWNS; ++p) {
        if ((s_lost[p] == 0u) ||
            ((s_lost[p] == LOST_UNHEARD) &&
             ((g_sim.tick / SIM_DAY_TICKS) <= s_lost_day[p]))) {
            continue;
        }
        *who   = p;
        *heard = (s_lost[p] == LOST_HEARD) ? 1 : 0;
        s_lost[p] = 0u;
        return 1;
    }
    return 0;
}

int alerts_last_death(void) { return s_last_death; }

int alerts_take_high_tide(void)
{
    int was = s_high_tide;

    s_high_tide = 0;
    return was;
}

int alerts_visible(void)
{
    int i;

    if (s_crit_state != CRIT_IDLE) { return 1; }
    for (i = 0; i < MAX_BUBBLES; ++i) {
        if ((s_bubble[i].pawn >= 0) && (g_now_ms < s_bubble[i].until_ms)) { return 1; }
    }
    return 0;
}

#define EDGE_CORNER 48   /* TUNE: px an edge arrow keeps from a corner */
#define EDGE_PANELS 196  /* px down the sides that the needs and the tide panel may fill */
#define EDGE_LEFT   165  /* and along the top: the tide panel's side, */
#define EDGE_RIGHT  110  /* and the needs' */
#define EDGE_TOP    30   /* and the first-day line above */

/* "!" above an on-screen speaker in danger, "..." above one with news; an arrow on the screen edge toward an
 * off-screen one. */
static void draw_bubble(fb_t *fb, int pawn, int calm)
{
    int32_t t      = g_sim.pawn[pawn].tile;
    int     ss     = (g_scale / 2 > 0) ? (g_scale / 2) : 1;
    int     side   = TILE_W * g_scale;
    int     bottom = fb->h - BAR_H - HUD_H;

    if (on_screen(pawn)) {
        int ox = 0;
        int oy = 0;
        int y;

        pawn_slide(pawn, &ox, &oy);
        /* Two cells tall, then the bubble on top. */
        y = cell_py(trow(t)) + oy - (2 * side) - (4 * ss);
        tiles_draw_sprite(fb, cell_px(tcol(t)) + ox, (y < 0) ? 0 : y,
                          (calm != 0) ? SPR_SAY : SPR_SHOUT, ss);
        return;
    }
    {
        const int as  = 2;            /* arrows are 32 px at every zoom */
        const int sz  = 16 * as;
        int       sx  = cell_px(tcol(t)) + (side / 2);
        int       sy  = cell_py(trow(t)) + (side / 2);
        int       cx  = fb->w / 2;
        int       cy  = bottom / 2;
        int       dx  = sx - cx;
        int       dy  = sy - cy;
        int       spr;
        int       x;
        int       y;

        /* Inside the bezel's margin, and never in a corner, where the bezel
         * hides most: along an edge it stops EDGE_CORNER short of the end. */
        const int in  = UI_SAFE;
        const int cnr = EDGE_CORNER;

        if (abs(dx) * bottom >= abs(dy) * fb->w) {   /* leaves by a side */
            spr = (dx > 0) ? SPR_EDGE_ARROW_R : SPR_EDGE_ARROW_L;
            x   = (dx > 0) ? (fb->w - sz - in) : in;
            y   = clampi(sy - (sz / 2), EDGE_PANELS, bottom - sz - cnr);
        } else {
            spr = (dy > 0) ? SPR_EDGE_ARROW_D : SPR_EDGE_ARROW_U;
            y   = (dy > 0) ? (bottom - sz - 4) : (in + EDGE_TOP);
            x   = (dy > 0) ? clampi(sx - (sz / 2), cnr, fb->w - sz - cnr)
                           : clampi(sx - (sz / 2), EDGE_LEFT, fb->w - sz - EDGE_RIGHT);
        }
        tiles_draw_sprite(fb, x, y, spr, as);
    }
}

void alerts_draw(fb_t *fb)
{
    int i;

    if ((g_mode == MODE_ROLES) || (g_mode == MODE_CHRON) || (g_mode == MODE_DOSSIER)) {
        return;
    }
    for (i = 0; i < MAX_BUBBLES; ++i) {
        int p = s_bubble[i].pawn;

        if ((p < 0) || (p >= g_sim.pawn_n) || (g_now_ms >= s_bubble[i].until_ms)) { continue; }
        if (g_sim.pawn[p].alive == 0u) { continue; }
        draw_bubble(fb, p, s_bubble[i].calm);
    }
}

static int is_menu_mode(int m)
{
    return (m == MODE_VERB) || (m == MODE_COLONY) || (m == MODE_PAUSE) ||
           (m == MODE_ROLES) || (m == MODE_CHRON) || (m == MODE_DOSSIER) ||
           (m == MODE_DRAG);
}

void alerts_ui_keys(int mode_before, int mode_after, uint32_t edge)
{
    sfx_id id = SFX_COUNT;

    /* -1: the title, seed entry and landing choice, before there is a game. */
    if (mode_before < 0) {
        /* Nothing of the place left behind carries on under them. */
        audio_set_wind(0);
        audio_set_fire(0, 0);
        audio_set_roar(0, 0);
        audio_set_ambient(0);
        audio_set_workbed(0, 0);
        music_set_flood(0, 0, -1);
        if ((edge & (TW_BTN_UP | TW_BTN_DOWN | TW_BTN_LEFT | TW_BTN_RIGHT | TW_BTN_L1 |
                     TW_BTN_R1)) != 0u) {
            id = SFX_UI_MOVE;
        }
        if ((edge & (TW_BTN_A | TW_BTN_START)) != 0u) { id = SFX_UI_OK; }
        if ((edge & TW_BTN_B) != 0u) { id = SFX_UI_BACK; }
    } else if (is_menu_mode(mode_before)) {
        if ((edge & (TW_BTN_UP | TW_BTN_DOWN | TW_BTN_L1 | TW_BTN_R1)) != 0u) {
            id = SFX_UI_MOVE;
        }
        if ((edge & TW_BTN_A) != 0u) { id = SFX_UI_OK; }
        if ((edge & TW_BTN_B) != 0u) { id = SFX_UI_BACK; }
        if (mode_before == MODE_DRAG) {   /* the D-pad moves a cursor, not a menu */
            id = ((edge & TW_BTN_A) != 0u) ? SFX_UI_OK
               : ((edge & TW_BTN_B) != 0u) ? SFX_UI_BACK : SFX_COUNT;
        }
    } else if (mode_after != mode_before) {
        id = SFX_UI_OK;   /* a menu or screen opened from the map */
    }
    if (id != SFX_COUNT) { audio_play(id, 100, 0); }
}

static uint64_t wall_us(void)
{
    struct timespec ts;

    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return ((uint64_t)ts.tv_sec * 1000000u) + ((uint64_t)ts.tv_nsec / 1000u);
}

void alerts_audio_start(int offline)
{
    int live = audio_init() ? 1 : 0;   /* false = silent, never fatal */

    s_offline = (offline != 0) && (live == 0);
    if (s_offline != 0) { mixer_init(); }
    /* Pieces differ from run to run; the offline check stays repeatable. */
    music_seed((live != 0) ? (uint32_t)time(NULL) : 1u);
    (void)printf("audio: %s%s\n", audio_backend(),
                 (s_offline != 0) ? " (offline mix check)" : "");
}

void alerts_audio_stop(void)
{
    if (s_mix_n > 0u) {
        (void)printf("mixer us/frame: mean %u  max %u  (%u frames%s, peak %d, voices max %d)\n",
                     (unsigned)(s_mix_sum / s_mix_n), (unsigned)s_mix_max,
                     (unsigned)s_mix_n, (s_offline != 0) ? " offline" : "",
                     s_peak, s_voices_max);
    }
    if (s_work_told > 0u) {
        (void)printf("work strokes: %u in earshot, %u heard one by one\n",
                     (unsigned)s_work_told, (unsigned)s_work_heard);
    }
    if (s_flood_n > 0u) {
        (void)printf("flood scan us: mean %u  max %u  per frame %u.%02u  (%u scans, every %d frames)\n",
                     (unsigned)(s_flood_us / s_flood_n), (unsigned)s_flood_max,
                     (unsigned)(s_flood_us / (s_flood_n * FLOOD_EVERY)),
                     (unsigned)(((s_flood_us * 100u) / (s_flood_n * FLOOD_EVERY)) % 100u),
                     (unsigned)s_flood_n, FLOOD_EVERY);
    }
    audio_shutdown();
}

void tw_audio_topup(void)
{
    audio_set_earshot(alert_earshot());
    if (s_offline == 0) { audio_update(); }
}

void tw_present(const rect_t *dirty, int n)
{
    uint64_t t0 = plat_ticks_us();
    uint64_t w0 = wall_us();
    uint32_t us;
    int      v  = mixer_active_voices();

    if (v > s_voices_max) { s_voices_max = v; }
    if (s_offline != 0) {
        int k;

        mixer_render(s_scratch, OFFLINE_FRAMES);
        for (k = 0; k < (2 * OFFLINE_FRAMES); ++k) {
            int a = (s_scratch[k] < 0) ? -(int)s_scratch[k] : (int)s_scratch[k];

            if (a > s_peak) { s_peak = a; }
        }
    } else {
        audio_update();   /* top up the sink, then block for the flip */
    }
    us = (uint32_t)(wall_us() - w0);
    s_mix_last = (uint32_t)(plat_ticks_us() - t0);
    if (us > s_mix_max) { s_mix_max = us; }
    s_mix_sum += us;
    s_mix_n++;
    plat_present(dirty, n);
    s_presents++;
}

uint32_t alerts_mix_us_last(void) { return s_mix_last; }

uint32_t alerts_told(int kind)
{
    if ((kind <= SEV_NONE) || (kind >= SEV_KIND_COUNT)) { return 0u; }
    return s_told[kind];
}
