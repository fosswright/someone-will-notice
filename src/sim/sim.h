#ifndef TW_SIM_SIM_H
#define TW_SIM_SIM_H

#include <stdbool.h>
#include <stdint.h>

#include "chron.h"
#include "events.h"
#include "path.h"
#include "rng.h"
#include "world.h"

/* AN ALIAS, NOT A COPY. The value moved to `world.h` when per-pawn
 * state in the save payload -- `world_t` needs the bound and `sim.h` includes
 * `world.h`, not the other way round. Kept under this name so ~20 call sites
 * did not have to change, and defined rather than redefined so THERE IS NO
 * SECOND VALUE TO DRIFT. */
#define SIM_MAX_PAWNS WORLD_MAX_PAWNS
#define SIM_MAX_JOBS  256
#define SIM_PATH_CAP  4    /* hard cap on pathfinding per tick */
/* TICKS OF WORK TO MINE ONE TILE. PLACEHOLDER.
 *
 * Falsifier, both directions and both observable:
 *   TOO LOW -- the colony mines out its site before the tide has done
 *   anything, so the two systems never interact. MEASURED at the old value of
 *   8: mining ran 211 to 3035 against a tide cycle of roughly 8400, so the
 *   colony finished before the tide completed a third of one pass. That is
 *   not a prediction; it is why this moved.
 *   TOO HIGH -- the site is never mined out within a run anyone would play,
 *   and `mine_dropped` or an unfinished window says so.
 *
 * `[TRAP]` NOT DERIVED FROM THE TIDE, AND THE TIDE IS NOT DERIVED FROM IT.
 * Choosing this so that mining spans a tide cycle would be picking a constant
 * to make a check interact -- a threshold drawn from the output. The
 * measured failure above CONSTRAINS this value; it does not
 * author one, and the arithmetic that would turn 8400 into a number is
 * deliberately not written here.
 *
 * WHY WORK AND NOT SOMETHING ELSE. Mining and other activities are a
 * function of time, so labour is scarce -- and scarcity
 * is what makes a tide a constraint rather than scenery. The seam already
 * existed; only the number was wrong. */
#define SIM_MINE_WORK 32   /* PLACEHOLDER */

/* MOVEMENT DISTANCE, which the update schedule specified nowhere.
 *
 * The schedule says how OFTEN movement runs and never how FAR a pawn moves, so
 * the implementation moved one tile per tick -- 20 tiles a second, far too
 * fast to follow. The cadence was affordable at 0.87 us per tick and the
 * SPEED was wrong, which are different claims; only the first was ever tested.
 *
 * One tile per 5 ticks is 4 tiles/second. Movement still runs every tick; what
 * changed is how much of a tile a tick buys. */
/* WHICH OF THE FOUR DIRECTIONS ARE DOWN. Not a button mask: the simulation
 * knows nothing about `TW_BTN_*`, and the platform layer translates.
 *
 * THE ORDER IS N, E, S, W AND IT IS NOT ARBITRARY -- it is the fixed
 * neighbour-expansion order, reused rather than reinvented. It decides the
 * same-frame tie below, and a second canonical direction order in one
 * codebase is a drift waiting to happen. */
#define SIM_DIR_UP    0x1u
#define SIM_DIR_RIGHT 0x2u
#define SIM_DIR_DOWN  0x4u
#define SIM_DIR_LEFT  0x8u

#define SIM_MOVE_TICKS 5
#define SIM_LONG_HAUL  30   /* path steps that count as a journey */

/* WATER AND THE PAWN: depth and entrapment, not contact.
 * One mechanism among several -- water will eventually kill in more than one
 * way depending on where the map is. Bore country will kill by speed and cold
 * water by exposure; nothing here is the definition of how water kills. */

/* The depth at which water stops being ground. DERIVED from the tile and band units,
 * not a placeholder: one band is one metre on this site, so two bands is
 * two metres of water -- over a standing pawn's head. Depth 1 is STANDING
 * water (chest-high): walkable, slowed. This is the same quantity
 * world.h's WORLD_WATER_BLOCKS_AT bakes into walkability; the typedef
 * below welds the two so they cannot drift apart. */
#define SIM_WATER_BLOCK_DEPTH 2u
typedef char tw_block_depth_weld[(SIM_WATER_BLOCK_DEPTH ==
                                  WORLD_WATER_BLOCKS_AT) ? 1 : -1];

/* PLACEHOLDER. Movement cost multiplier for STANDING water: a step into a
 * depth-1 tile costs SIM_MOVE_TICKS times this. Falsifies if: pawn-time
 * measurements show wading indistinguishable from dry ground (too low --
 * decorative); or pawns can no longer outrun a NEAP front on open flat
 * (too high -- the derived neap step is ~750 ticks per band, and a
 * pawn wading at 15 ticks per tile crosses ~50 tiles per step, so today's
 * value leaves wide margin; the SPRING front at ~429 is the one meant to
 * be dangerous). A* does NOT yet weight water tiles -- routes treat
 * shallow as dry and only the walk is slower; a known
 * refinement with its trigger, not forgotten.
 *
 * FIRST OBSERVATION, at a device sitting. The
 * falsifiers above are both PAWN-TIME measurements and neither had ever been
 * run against a person. Walking the leader into water and out without
 * being asked about speed, the tester said the wade in, the slowed movement
 * and the wade out all felt good.
 *
 * THEY READ THE TINT CROSSING AND THE WADING TAX AS ONE EVENT, which is the
 * clearest evidence this value has that it reads as SLOWED rather than as
 * BROKEN -- the "too low, decorative" falsifier's opposite, from the only
 * instrument that can answer it.
 *
 * IT DOES NOT SETTLE THE NUMBER AND THE PLACEHOLDER STANDS. One observer, one
 * sitting, one seed, and the question asked was about COLOUR. What it
 * retires is the state of never having been looked at. */
#define SIM_WATER_MOVE_MULT 3u   /* PLACEHOLDER */

/* A STEP ONTO SLICK ROCK: a rocky shore's weed bands, gullies and pools
 *. The bare high shore and the boulders walk as open ground. The
 * number is chosen, below wading so the sea is still the worse ground. */
#define SIM_SLICK_MOVE_MULT 2u   /* TUNE */
typedef char tw_slick_below_wading[(SIM_SLICK_MOVE_MULT < SIM_WATER_MOVE_MULT) ? 1 : -1];

/* WHAT A DEPTH DOES -- THE EFFECTS TABLE, KEYED BY RUNG.
 *
 * THE WORLD PRODUCES A DEPTH; THE BODY DECIDES WHAT THAT DEPTH DOES.
 * `world.h` produces the rung and knows nothing about pawns;
 * this says what happens at one and knows nothing about terrain.
 *
 * IT SHIPS WITH ONE FILLED COLUMN AND THAT IS THE POINT, NOT A SHORTFALL.
 * The effects need not all be known to build this.
 * **AN UNKNOWN EFFECT IS A ROW NOBODY HAS FILLED, NOT A REASON TO HAVE NO
 * TABLE.**
 *
 * FILLED: `move_mult`, the wading tax. It is `SIM_WATER_MOVE_MULT` above,
 * already a `PLACEHOLDER`, and already the one effect that has been judged at
 * the device by eye.
 *
 * NOT FILLED, AND NOT INVENTED: a splash is only an example, and is art that
 * does not exist. **This struct is where such a
 * row would go. It does not pretend to hold one.**
 *
 * THE TEST IS THE OPENNESS, NOT THE CONTENTS: it is met
 * if adding an effect later is A ROW HERE, and failed if it is an edit at every
 * consumer. That is exactly what the seam bought and what this
 * must not squander.
 *
 * AND EVERY WALKABLE RUNG CURRENTLY RETURNS THE SAME MULTIPLIER. Said
 * plainly so nobody reads a gradient into the EFFECTS that only exists in the
 * RUNGS. There are THREE walkable rungs at the shipped site and one wading tax
 * across all of them: the depth is finer, what it DOES is not, and making it
 * vary is an open design choice. The
 * effects must not move while the rungs get finer, or the change is not
 * inert. */
typedef struct {
    uint8_t move_mult;   /* multiplier on SIM_MOVE_TICKS for a step INTO it */
} sim_water_effect_t;

static inline sim_water_effect_t sim_water_effect(const world_t *world,
                                                  int tile)
{
    sim_water_effect_t e;

    /* DRY IS A ROW, NOT A SPECIAL CASE. Giving dry ground multiplier 1 is what
     * lets every call site drop its ternary and just multiply -- which is how
     * a table stops being a lookup bolted beside the old branch. */
    e.move_mult = (world_water_rung(world, tile) == 0)
                      ? 1u
                      : (uint8_t)SIM_WATER_MOVE_MULT;
    /* Slick rock is its own tax; under water the wading one is larger. */
    if ((e.move_mult < (uint8_t)SIM_SLICK_MOVE_MULT) &&
        world_slick_rock(world, tile)) {
        e.move_mult = (uint8_t)SIM_SLICK_MOVE_MULT;
    }
    return e;
}

/* PLACEHOLDER. Ticks of continuous submersion (depth >= BLOCK) that kill.
 * 100 ticks is five watched seconds. Falsifies if: the standing scenario's
 * closures stop producing any deaths at any seed (too long -- the tide
 * stops being lethal and the death check loses its subject); or a submerged pawn
 * with an open escape still dies before its first escape step can land
 * (too short -- contact-kills wearing a timer; the slowest escape step is
 * SIM_MOVE_TICKS * SIM_WATER_MOVE_MULT = 15 ticks, so the margin today is
 * ~6 steps). */
#define SIM_DROWN_TICKS 100u   /* PLACEHOLDER */

/* EV_MILESTONE's sampling interval: it fires every SIM_MILESTONE_EVERY
 * completed jobs, per pawn, carrying the quality accumulated over exactly that
 * many attempts.
 *
 * TEN IS THIN AND WAS CHOSEN KNOWING IT. At ~27 completions per pawn (190
 * completions across seven pawns, 20000 ticks, seed 1234) it yields
 * two or three samples each. That is a reason to distrust a READING taken from
 * few samples, not a reason to withhold the instrument.
 *
 * It is also where the old authored threshold already sat, so the interval is
 * inherited rather than invented -- which is as close to derived as anything
 * gets here, and that matters: an authored THRESHOLD is not an
 * authored RATE, and this constant is still a threshold. */
/* Mining completions recorded for measurement. 190 completions at seed 1234 /
 * 20000 ticks, so 512 leaves headroom; overflow is counted, not
 * silently dropped. */
#define SIM_MINE_LOG 512

#define SIM_MILESTONE_EVERY 10u

/* HOW OFTEN A JOBLESS PAWN PICKS SOMEWHERE NEW TO BE.
 *
 * PERIODIC, RATHER THAN one decision per idle transition.
 * The cause is measured, not preferred: 76% of ticks in a 20000-tick run have
 * all seven pawns idle, and there are only 197 idle ENTRIES in that run. A
 * per-transition rule therefore fires 197 times and then leaves the colony
 * motionless for three quarters of the run -- the stretch a player is most
 * likely to be watching.
 *
 * THE FLOOR IS ~300 AND THIS IS DELIBERATELY WELL ABOVE IT. A random reachable
 * cell averages 62 tiles from a spawn (n=7723, seed 1234) and walks measure
 * 21-27% longer than SIM_MOVE_TICKS alone predicts, so a typical idle walk is
 * ~375-395 ticks. Below ~300 most walks never finish and the pawns jitter,
 * which is exactly the noise problem: behaviour-as-delivery needs a
 * baseline, and a pawn that never arrives anywhere has no baseline to deviate
 * from.
 *
 * At 1500 a pawn walks, ARRIVES, and then STANDS STILL for about as long
 * again. That stillness is the point twice over -- the stub is scaffolding for
 * needs, and needs produce occasional trips rather than perpetual motion; and
 * a stationary idle pawn keeps the grey legible as a state. */
#define SIM_IDLE_REPICK 1500u

/* HOW OFTEN A COLONIST UNDER AN EXPLORE ORDER CHOOSES AGAIN. **A CHOSEN
 * NUMBER, NOT A DERIVED ONE AND NOT A PLACEHOLDER.**
 *
 * It does not need to be as responsive as the immediate order: about 15
 * seconds. Chosen at the device, after the order itself became instant and
 * the LEGS were still slow.
 *
 * **300 TICKS IS 15 SECONDS AT THE GAME'S OWN TICK INTERVAL.** `main.c`'s
 * `TICK_US` is 50,000 -- twenty ticks a second at 1x speed -- so the seconds
 * follow and the conversion is arithmetic on a declared interval, not a
 * guess. **AT 4x AND 16x IT IS PROPORTIONALLY FASTER IN WALL TIME**, because
 * the constant is in ticks and the speed control multiplies ticks per frame.
 * That is stated rather than discovered later; the fifteen seconds is fifteen
 * seconds at normal speed.
 *
 * WHY A SECOND CONSTANT RATHER THAN A SMALLER SIM_IDLE_REPICK. **THE CHANGE IS
 * ORDERED-ONLY: idle behaviour does not change.** And shortening
 * `SIM_IDLE_REPICK` would charge every jobless colonist on every run -- once an
 * order is running with no frontier left, that path reaches `idle_destination`,
 * which is a capture over `WORLD_CELLS` plus a chronicle read per
 * consultation. `SIM_IDLE_REPICK` is also the cadence the recorded fold
 * counts were banked against.
 *
 * FALSIFIED BY: too high and a colonist finishes a leg and stands about, which
 * is the defect this fixes, reported as the colony being slow to react.
 * Too low and every explorer re-runs the capture and the ranking five times a
 * second for a destination it already has -- `us_idle_fold` is the bracket that
 * would show it. */
#define SIM_EXPLORE_REPICK 300u
/* HOW FAR FROM GROUND THE HIGH TIDE LEAVES JOINED TO CAMP AN EXPLORER WILL GO.
 * World-scoped: it is a person's caution. What the ground is, is the site's. */
#define SIM_EXPLORE_OUT 12   /* TUNE: steps */
/* SOMEBODY ISN'T BACK: further than this from the camp, the fire or the
 * leader, asked a while after sunset and again at waking. */
#define SIM_NOT_BACK_R     25     /* TUNE: tiles */
#define SIM_NOT_BACK_AFTER 700u   /* TUNE: ticks of dusk to walk home in */

/* A JOINED COLONIST WITH NO ORDER keeps near the leader, and asks
 * where he is this often. TUNE: about a tile and a half of his walking, so it
 * trails him rather than chasing the spot he left. FALSIFIES IF: a follower
 * visibly stands while the leader walks off (too slow), or `us_idle_fold`
 * climbs with followers in the colony (too fast). */
#define SIM_FOLLOW_REPICK   40u   /* TUNE */
/* It stops within this many tiles of him (Chebyshev): beside, not on top. The
 * tiles next to him are left clear, and every other one beyond, so a crowd
 * neither buries him nor stands as a block. */
#define SIM_FOLLOW_NEAR      3   /* TUNE */

enum { JOB_FREE = 0, JOB_OPEN, JOB_TAKEN, JOB_BLOCKED };

/* ---- FIRST TIDE tunables (the slice). All placeholders for the playtest. */
/* TUNE: work is slow, and shown: every job is SIM_*_WORK blows, one every
 * SIM_*_BLOW_EVERY ticks, so digging the flats takes a real slice of a tide
 * cycle (6000 ticks) and a progress bar shows it moving. At 1x (20 ticks a
 * second): a tree 480 ticks (24 s); QUARRY rock 720 (36 s) for 1 stone; DIG
 * a clay bed 704 (35 s) for 3 clay; CUT reeds 320 (16 s) for 3 reed.
 * Leader and colonists work at the same rate. */
#define SIM_CHOP_WORK          24u  /* blows to fell a tree */
#define SIM_CHOP_BLOW_EVERY    20u
#define SIM_ROCK_WORK         240u  /* fits pawn.work; a clay bed takes SIM_MINE_WORK */
#define SIM_ROCK_BLOW_EVERY     3u
#define SIM_VEIN_BLOW_EVERY    22u  /* a clay bed's blows */
#define SIM_CUT_WORK           16u  /* TUNE: blows to cut a stand of reeds */
#define SIM_CUT_BLOW_EVERY     20u
#define SIM_DIG_CLAY            3u  /* TUNE: clay from one clay bed */
#define SIM_ROCK_STONE          1u  /* TUNE: stone from rock */
#define SIM_CHOP_YIELD          3u  /* TUNE: wood from one tree */
#define SIM_CUT_YIELD           3u  /* TUNE: reed from one stand */
/* THE COLONY IS THREE, THE LEADER INCLUDED.
 *
 * ONE NUMBER, READ IN FOUR PLACES: `worldgen.c` wakes this many people
 * (`TW_SPAWN_PAWNS`), the camp's recipe is sized for them, the slice goal is
 * all of them found, and `worldgen.h`'s clay and reed floors are
 * computed against the biggest recipe this colony can ask for. It was seven,
 * written once in the generator and assumed everywhere else.
 *
 * IT IS NOT `SIM_MAX_PAWNS`, which is 32 and is the array bound. A colony that
 * grows -- births, a rescue, a second landing -- moves this and nothing else
 * has to know. */
#define SIM_COLONY_PAWNS        3
/* TUNE: the camp's recipe -- wattle, daub, thatch and a hearth ring -- SIZED
 * FOR THE COLONY IT SHELTERS. A hut for three is not a hut for seven, and
 * a playtest found three-person colonies that never left the blueprint while
 * four-person ones finished with time to spare.
 *
 * The first SIM_CAMP_HEADS_FREE are free, and each one found after them adds
 * a span: rallying is the goal AND a cost, and nobody is tempted to place the
 * blueprint alone for a cheaper camp. The free count is the whole colony
 * (SIM_COLONY_PAWNS), which is also the goal's bar, so the recipe never
 * falls below the camp the slice assumes. It reads off FOUND -- joined at some
 * point, the dead included, `sim_colony_found` -- which only ever rises, so a
 * supplied camp cannot become unsupplied for want of a death.
 *
 * THE NUMBERS MOVED WITH THE EARLIER ARITHMETIC: it sized this at
 * 12/9/9/3 for four heads and +2/+1/+1 for each one after. Three heads is
 * that rule read one step backwards -- 10/8/8/3 -- rather than a fresh guess,
 * so the hut still costs a span a head and the only thing that changed is how
 * many people are in it. WITH THE COLONY AT THREE THE PER-HEAD TERM NEVER
 * FIRES (growth stops at 3); it is kept because it is the same switch
 * the day the colony grows, and `SIM_CAMP_HEADS_PAID` is what the generator's
 * floors size against so they follow it without a second copy. */
#define SIM_CAMP_HEADS_FREE     SIM_COLONY_PAWNS
#define SIM_CAMP_HEADS_PAID     ((SIM_COLONY_PAWNS > SIM_CAMP_HEADS_FREE) \
                                 ? (SIM_COLONY_PAWNS - SIM_CAMP_HEADS_FREE) : 0)
#define SIM_CAMP_WOOD          10u
#define SIM_CAMP_WOOD_PER_HEAD  2u
#define SIM_CAMP_CLAY           8u
#define SIM_CAMP_CLAY_PER_HEAD  1u
#define SIM_CAMP_REED           8u
#define SIM_CAMP_REED_PER_HEAD  1u
#define SIM_CAMP_STONE          3u  /* one hearth ring, whatever the size */
/* TUNE: high tides a dug pit must be covered before it is a clay bed again;
 * it reads as silting from SIM_PIT_SILTING_AT. Silting is the tide's work, so
 * it counts tides. */
#define SIM_PIT_SILT_TIDES      4u
#define SIM_PIT_SILTING_AT      2u
/* A DAY IS THE WORLD'S, THE TIDE IS THE SITE'S. Needs, rest and growth run on
 * the day; the tide's regime (semidiurnal here) belongs to the site and may
 * differ elsewhere. On this site a day happens to be two tide cycles, but
 * it is written as its own number so a diurnal or micro-tidal site changes
 * the tide and not the day. TUNE. */
#define SIM_DAY_TICKS       12000u
/* Growth counts in steps of an eighth of a day (world->regrow on growing
 * tiles), so a regrowth time can be a day and a half. */
#define SIM_GROW_STEPS_PER_DAY  8u
#define SIM_GROW_STEP_TICKS     (SIM_DAY_TICKS / SIM_GROW_STEPS_PER_DAY)
/* TUNE: growth steps stubble takes to stand as reeds again (two days). */
#define SIM_REED_REGROW         (2u * SIM_GROW_STEPS_PER_DAY)

/* ======================================================================
 * NIGHT.
 *
 * Real hunter-gatherer communities were mostly unproductive at night because
 * firelight is too unreliable for skilled work and other activities were too
 * dangerous. The player may continue work if they want, but it comes with
 * real danger, and certain kinds of work continue by the fire, such as
 * mending and rope braiding.
 *
 * SO NIGHT IS NOT A CLOCK THAT STOPS THE COLONY. It is a LIGHT LEVEL and a
 * PLACE: what a colonist can do depends on how much light there is and on
 * whether they are at the fire, and the tide does not care about either.
 *
 * THE SHAPE OF A NIGHT IS MEASURED, AND IT IS NOT "SUNSET, THEN
 * SLEEP". Actigraphy on four forager populations (Yetish 2015 -- Hadza, San,
 * Tsimane; Kilius 2021 -- BaYaka) puts sleep onset about 3.3 HOURS AFTER
 * SUNSET, the sleep in ONE UNBROKEN BLOCK of 5.7-7.1 hours, and waking BEFORE
 * SUNRISE at the coldest part of the night. A night built as "everyone sleeps
 * when it gets dark" models something nobody in the record does, and it would
 * delete the LIT EVENING -- which is the only part of night this chunk wants.
 *
 * THE DAY IS NOT RE-TUNED HERE. `SIM_DAY_TICKS` stays at 12,000; day
 * length is revisited once night EXISTS. What is
 * authored here is the SPLIT, and it is the equinoctial one -- twelve hours
 * light, twelve dark -- because the populations the sleep figures come from
 * live between 20 S and 3 N, where a day is near enough 12/12 all year. A
 * seasonal split would be inventing seasons, which are not this build's to
 * open.
 *
 *   tick      0 .. 6000   DAY
 *   tick   6000 .. 6600   DUSK, the light going
 *   tick   6600 .. 7650   THE LIT EVENING at the fire
 *   tick   7650 ..10950   THE SLEEP, one block, 6.6 hours
 *   tick  10950 ..11400   before dawn, awake, and the coldest it gets
 *   tick  11400 ..12000   DAWN
 *
 * That is 2,700 ticks -- 22.5% of the day -- awake in the dark, which is what
 * the tiering below is about, and 3,300 asleep. */

/* TUNE: sunset at the middle of the day, 12 hours of light. */
#define SIM_SUNSET_TICK     (SIM_DAY_TICKS / 2u)   /* TUNE */
/* TUNE: how long the light takes to go, and to come back. 600 ticks is 1.2
 * hours, which is about what a low-latitude civil-to-nautical twilight runs. */
#define SIM_TWILIGHT_TICKS  600u   /* TUNE */
/* TUNE: sleep onset after sunset. 1,650 ticks is Yetish's 3.3 hours exactly. */
#define SIM_SLEEP_AFTER_SUNSET  1650u   /* TUNE */
/* TUNE: they are up before the sun. 1,050 ticks is 2.1 hours, which puts the
 * waking at the temperature nadir -- the third hazard, and the reason
 * anybody is awake to feel it. The sleep is then 3,300 ticks (6.6 hours),
 * inside the measured 5.7-7.1. */
#define SIM_WAKE_BEFORE_DAWN    1050u   /* TUNE */
#define SIM_SLEEP_TICK      (SIM_SUNSET_TICK + SIM_SLEEP_AFTER_SUNSET)
#define SIM_WAKE_TICK       (SIM_DAY_TICKS - SIM_WAKE_BEFORE_DAWN)

/* HOW DARK IT GETS, IN RANKABLE STEPS. Four sits inside the panel's MEASURED
 * 6-8 separable brightness steps (`tiles.h`, `SPR_WET_LEVELS`) rather than at
 * its ceiling, for the reason recorded there: ambient light lifts blacks on a
 * handheld and the top of a measured range is where a step disappears first.
 * The renderer's `SPR_NIGHT_LEVELS` is welded to this in `draw_world.c`. */
#define SIM_NIGHT_STEPS     4u   /* TUNE */

/* TUNE: how many of those steps a FULL moon gives back. Two of four, so the
 * darkest a full-moon night gets is halfway and a new-moon night is the floor.
 * FALSIFIES IF: a full-moon night is indistinguishable from dusk (too many),
 * or if the moon makes no visible difference to the picture (too few). */
#define SIM_MOON_LIFT_STEPS 2u   /* TUNE */

/* TUNE: the moonlight a colonist will work AWAY FROM THE FIRE by, out of
 * WORLD_MOON_FULL. Timor-Leste gleaners hold that *"low tide is best, even
 * when it occurs at night"* and work it by moonlight; BaYaka men hunt and fish
 * at night GIVEN ENOUGH LIGHT. Fifty is the half moon, and on this
 * month it opens the two nights around the full and closes the two around the
 * new -- so the dark spring night is closed to the colony and open only to a
 * player who chooses it. */
#define SIM_MOON_WORK_MIN   50u   /* TUNE */

/* TUNE: fire work runs at this many parts in sixteen of the daylight rate.
 * is the number under it: firelight is 19 lux at 40 cm and 3 lux at
 * two metres, against 500-1500 at a workbench. It carries a familiar thing in
 * your hands and nothing across a worksite, so what continues at the fire
 * continues SLOWLY. Moonlit work away from the fire is slower again. */
#define SIM_NIGHT_FIRE_RATE_16  10u   /* TUNE */
#define SIM_NIGHT_MOON_RATE_16   6u   /* TUNE */

/* THE MITIGATION IS RANGE AND COMPANY, NOT ABSTENTION, and both
 * numbers are copied from the record rather than chosen: Grantham's gleaners
 * in the rough season stay CLOSER TO CAMP and are *"reluctant to glean
 * alone."*
 *
 * TUNE: how far from the fire the colony will work in the dark. */
#define SIM_NIGHT_REACH     24   /* TUNE */
/* TUNE: how near a companion has to be to count as company. */
#define SIM_NIGHT_COMPANY_R 8   /* TUNE */
/* How many colonists it takes to send anyone out. At three pawns this is half
 * the colony, which is what makes it a decision rather than a tax. */
#define SIM_NIGHT_COMPANY_N 2   /* TUNE */

/* THE DANGER ATTACHES TO FOUR THINGS.
 *
 * TUNE: one in this many ticks, a colonist working or walking away from the
 * fire in the dark loses their footing. Three of the four hazards are sourced
 * -- Grantham's gleaners are injured slipping on rock and cut on coral; a sea
 * cannot be read at distance without light; the cold nadir is measured -- and
 * the fourth is ours and is marked as ours at `sim_night_blind`. */
#define SIM_NIGHT_SLIP_EVERY  400u   /* TUNE */
/* TUNE: what a slip costs. Warmth, because a fall on the flats in the dark is
 * a soaking, and warmth is the need a soaking already drives
 * (SIM_WARMTH_WET_PER_DAY). It costs time too: the pawn stops for this long. */
#define SIM_NIGHT_SLIP_WARMTH 150u   /* TUNE */
#define SIM_NIGHT_SLIP_TICKS   60u   /* TUNE */
/* TUNE: how much faster warmth goes at the cold nadir, in sixteenths. The
 * coldest part of the night is the hour before dawn, which is where the night schedule puts
 * the waking. */
#define SIM_NIGHT_COLD_16     28u   /* TUNE */

/* ---- THE EVENING'S WORK AT THE FIRE ------------------------
 *
 * WORK THAT MAKES TOMORROW FASTER, AND NOTHING ELSE. The record's firelight
 * work is hand work on material already brought in (the lowest tier); this game
 * has no cordage, cloth or tools to mend, so each task below is one the
 * colony's own materials call for.
 *
 *   FOOD  shucking the stored cockles, picking over the samphire: a readied
 *         unit is eaten in SIM_EAT_READY_TICKS instead of SIM_EAT_TICKS.
 *   REED  combing and bundling the reed delivered to a waiting camp.
 *   CLAY  wedging the clay delivered to it into daub. Both shorten the build.
 *
 * Only in the awake dark (dusk to sleep, waking to sunrise), only at a fire,
 * only on material within SIM_FIRESIDE_REACH of it, and only up to what
 * tomorrow can use. THE WORK MOVES, IT DOES NOT VANISH: readying a unit costs
 * the daylight ticks it later saves, stretched by the fire rate. */
enum { FIRESIDE_NONE = 0, FIRESIDE_FOOD, FIRESIDE_REED, FIRESIDE_CLAY,
       FIRESIDE_KINDS };
/* TUNE, CHOSEN: how far from the fire the store may lie and still be "to
 * hand" -- an armful fetched from beside the camp, not a walk across the
 * island in the dark. FALSIFIER: a colony whose store sits beside its fire and
 * is refused, or one whose store is out of sight of it and is not. */
#define SIM_FIRESIDE_REACH      6    /* TUNE */
/* TUNE, CHOSEN: a readied mouthful takes half as long. Raw cockles are mostly
 * opening; samphire is mostly stripping the woody stem. FALSIFIER: readied
 * food that changes no colonist's day (the saving is decoration). */
#define SIM_EAT_READY_TICKS     30u  /* TUNE */
/* DERIVED: readying a unit costs what it saves. */
#define SIM_READY_FOOD_SAVE     (SIM_EAT_TICKS - SIM_EAT_READY_TICKS)
/* TUNE, CHOSEN: the share of the camp's build that is preparing its thatch and
 * daub, as a denominator. A hut is roughly frame, daub and thatch in thirds,
 * and about half of each of the last two is preparing the material, so a
 * third. FALSIFIER: a colony that readied everything finishing its build no
 * sooner (too small), or the evenings finishing it instead of the day (too
 * big: that is building by firelight, which is closed). */
#define SIM_PREP_BUILD_SHARE_DEN 3u  /* TUNE */
/* DERIVED: build ticks one readied unit of reed or clay takes off the build. */
#define SIM_PREP_BUILD_SAVE \
    ((SIM_CAMP_BUILD_WORK / SIM_PREP_BUILD_SHARE_DEN) / (SIM_CAMP_REED + SIM_CAMP_CLAY))

/* ---- STABLE -----------------------------------------------
 *
 * The three conditions, checked once an evening as the colony lies down
 * (SIM_SLEEP_TICK): a fire burning, a day's food in store for everyone
 * (SIM_FOOD_PER_DAY a mouth, `food_full`'s arithmetic for one day), and
 * everyone slept at a fire or better last night (every sleep between the last
 * sunset and sunrise, at least one). STABLE IS HELD WHEN THEY HOLD ON
 * SIM_STABLE_HOLD evenings running, and it falls the first evening they do
 * not. NOT SHOWN TO THE PLAYER; read through `sim_colony_stable`.
 *
 * TUNE, CHOSEN: two evenings. FALSIFIER: a colony that plainly has its
 * survival in hand rarely reaching it, or a failing one flickering into it. */
#define SIM_STABLE_HOLD          2u  /* TUNE */

/* TALK AT THE FIRE. In the awake dark, with two or more
 * awake at a lit colony fire, one of them may say one line of their own
 * (src/sim/talk.c). A chance comes every SIM_TALK_EVERY ticks and lands at
 * SIM_TALK_PER_MILLE; the first that lands is the night's only remark, so
 * the rate can never pass one remark a night.
 *
 * TUNE, CHOSEN, START SPARSE: at three people, fewer lines beat better
 * ones. About eighteen chances fit in a night, so a colony sitting at its fire
 * all evening is heard on roughly one night in four. FALSIFIES IF: the leader,
 * at the fire most evenings of a playtest, hears a remark on more than one
 * evening in two (too talkative), or a colony that reaches stable goes the
 * whole of it without one heard (the fire reads silent). */
#define SIM_TALK_EVERY         150u  /* TUNE */
#define SIM_TALK_PER_MILLE      15u  /* TUNE */
/* TUNE: how often a remark that has an answer gets it. Rare (the draft's
 * rule): the unanswered remark is the default. FALSIFIES IF: a player who has
 * heard a replyable line more than twice has never heard its answer. */
#define SIM_TALK_REPLY_PER_MILLE 300u  /* TUNE */
/* TUNE: "stable for a long while" -- the lines the draft holds back until the
 * colony has been all right for some time. Five evenings, a working week of
 * nights, against stable's two. FALSIFIES IF: a colony stable for a long
 * stretch of a playtest never unlocks them, or they come the same week as
 * the first personal line. */
#define SIM_TALK_LONG_HOLD       5u  /* TUNE */
/* TUNE: the food lines, in whole days of store (`sim_colony_food_days`).
 * "Food is short" under two days, so with one meal a day it is a warning a
 * day ahead of "that's the last of it", which keeps under one. */
#define SIM_TALK_SHORT_DAYS      2u  /* TUNE */
#define SIM_TALK_GONE_DAYS       1u  /* TUNE */
/* The lines, in the text table's order, and the fourteen origins
 * of the pool. */
#define SIM_TALK_LINES          81
#define SIM_TALK_SAID_BYTES      7    /* a bit per line from 26 (stable ones, and the camp's) */
#define SIM_ORIGINS              14
/* A BELIEVED SENTENCE, WORN DOWN BY THE DEAD. The four believers
 * (Three: someone will notice; Four: the term; Five: the recall; Nine: the
 * payment) start full, and each stranger they find dead takes one step off.
 * There is no clock: only a body moves it, since most who are left here die.
 * TUNE, CHOSEN, not derived: four bodies wear a belief through. Nothing reads
 * it yet but the --events dump, so FALSIFIES IF the soak shows believers
 * finding four bodies in most runs (it breaks too easily to be a promise
 * broken slowly) or never more than one (it never moves). */
#define SIM_BELIEF_FULL        100u
#define SIM_BELIEF_STEP         25u  /* TUNE */
/* `slept_now` / `slept_last`, per pawn: how it slept through a night. */
#define SLEPT_WARM   0x1u   /* at a fire, or in the hut */
#define SLEPT_ROUGH  0x2u   /* on the bare ground */


/* ---- CHUNK A: the flats feed you. ------------------------------------------
 * FOOD. Cockle beds lie on the bars and mudflat (bands 2-4) and are RAKED at
 * low water; samphire grows in the low marsh (bands 5-6) and is GATHERED.
 * Both are worked only when the water is off them, and both grow back.
 * TUNE, all of it. At 1x: a rake 320 ticks (16 s), a gather 240 (12 s). */
#define SIM_RAKE_WORK          16u
#define SIM_RAKE_BLOW_EVERY    20u
#define SIM_GATHER_WORK        12u
#define SIM_GATHER_BLOW_EVERY  20u
#define SIM_RAKE_YIELD          4u  /* cockles from one bed */
#define SIM_GATHER_YIELD        3u  /* samphire from one patch */
#define SIM_COCKLE_REGROW      SIM_GROW_STEPS_PER_DAY              /* a day: a bed marked is raked daily */
#define SIM_SAMPHIRE_REGROW    (2u * SIM_GROW_STEPS_PER_DAY)       /* two days */
/* TUNE: THE DAILY ROUND HAS A CEILING. While the store holds this many days'
 * food for everyone living, nobody is sent out to rake or gather: the marks
 * stand, the beds go on growing, and the round starts again as soon as the
 * store falls below it. Without a ceiling the round never stops and the flats
 * keep people out over the tide for food the colony cannot eat. The leader's
 * own hands are never gated: he can always work a bed himself. */
#define SIM_FOOD_DAYS_FULL     3u
/* What one person eats in a day, rounded up: hunger drains
 * SIM_HUNGER_PER_DAY and a cooked meal is worth SIM_EAT_COOKED. */
#define SIM_FOOD_PER_DAY       ((SIM_HUNGER_PER_DAY + SIM_EAT_COOKED - 1u) / SIM_EAT_COOKED)

/* THE NEEDS: HUNGER, WARMTH, REST (the leader too). Each runs 0 (empty)
 * to SIM_NEED_MAX (full); a higher number is a need better met. Rates are
 * per DAY (SIM_DAY_TICKS), never per tide, and are spread over the day's
 * ticks without remainder (sim.c: per_tick). Strangers' needs drain too,
 * and they meet them on their own. */
/* THIRST IS LAST IN THE ORDER AND FIRST IN THE KILLING, and its
 * INDEX matters twice over: `leader_need_offer` maps a NEED_ACT_* to a need by
 * `act - 1`, so DRINK being last among the acts puts THIRST last among the
 * needs; and the save's per-pawn record lays the first three out at k*2 and
 * takes thirst out of its reserved tail (schema 23), so moving this one would
 * be a format change wearing an enum's clothes. */
enum { NEED_HUNGER = 0, NEED_WARMTH, NEED_REST, NEED_THIRST, NEED_COUNT };
#define SIM_NEED_MAX         1000u
/* TUNE: what each need holds when a pawn wakes on the island. */
#define SIM_WAKE_HUNGER      1000u
#define SIM_WAKE_WARMTH       900u
#define SIM_WAKE_REST        1000u
#define SIM_WAKE_THIRST      1000u
/* TUNE: below LOW a pawn walks and works slower and says so. */
#define SIM_NEED_LOW          300u
/* TUNE: a colonist with nothing to do goes to meet a need below SEEK; one
 * below CRIT drops its work for it. Neither outranks the tide's instinct, the
 * way home closing, the danger order or the bell. */
#define SIM_NEED_SEEK         550u
/* TUNE: rest has its own, lower line. A normal day's work then reaches the
 * sleep block still above it and takes the block to repay, instead of napping
 * at dusk and waking full early. Above LOW, so a normal day is not slowed. */
#define SIM_REST_SEEK         350u
#define SIM_NEED_CRIT         200u
/* TUNE: a need is met up to SATED, then the pawn goes back to its day. */
#define SIM_NEED_SATED        950u
/* TUNE: the leader is offered EAT or SLEEP once the need is below this. */
#define SIM_NEED_OFFER        800u
/* TUNE: drains, points per day. Hunger empties in two days and two thirds,
 * one meal a day, and nobody is slowed by it before the second night; warmth
 * slowly when dry and fast when wading; rest through the waking day, faster
 * at work. */
#define SIM_HUNGER_PER_DAY         375u
/* THIRST: IT KILLS FAST. Dehydration kills much quicker than starvation, so
 * it has to be FASTER at both ends, and it is faster at both:
 *
 *   thirst 1000 a day, empty at 1.00 day,  dead an EIGHTH of a day after: 1.13
 *   warmth  300 dry,   empty at 2.92 days, dead a day after:              3.92
 *           3000 wet,  empty at 0.30 day,  dead a day after:              1.30
 *   hunger  375 a day, empty at 2.67 days, dead TWO DAYS after that:      4.67
 *
 * -- water, then exposure (wet or dry), then food, on the default site, with
 * the low warning at 0.7 days: most of a day of being told before it kills.
 * THE DEATH WINDOW IS THE HALF THAT CARRIES THE POINT. Draining faster alone
 * only moves when you run out; what makes dehydration quick
 * is how little grace there is AFTERWARDS, and an eighth of a day
 * against hunger's two is that difference stated where it belongs.
 *
 * AND THE DRAIN IS WHAT THE WALK CAN AFFORD. It was 1500 a day, which is
 * right on the killing and wrong on the living: nobody carries water, so
 * every drink is a round trip, and at 1500 the leader wanted one every 0.27 of
 * a day -- FOUR TRIPS A DAY, measured, which turned seed 7's opening from
 * 1,600 ticks into 14,300 and starved him on the way. At 1000 it is two, which
 * is a daily errand rather than the day itself. The tuning question thirst
 * actually poses is not how fast it empties but how OFTEN it sends you out. */
#define SIM_THIRST_PER_DAY        1000u
/* Under this before sunset it won't last the night: the night is half
 * the day's drain, and the line keeps it at CRIT by dawn. Derived, not tuned. */
#define SIM_THIRST_DUSK           (SIM_NEED_CRIT + (SIM_THIRST_PER_DAY / 2u))
/* Warmth's drains are what they are ON THE DEFAULT SITE (SITE_DEF_TEMP), where
 * every warmth number was measured; the site's climate scales them below. */
#define SIM_WARMTH_PER_DAY         300u
#define SIM_WARMTH_WET_PER_DAY    3000u

/* EXPOSURE IS SITE-SCOPED. The site's temperature axis, read as a FELT
 * temperature (the site's value, swung by the season, by day and night on an
 * arid site, and by weather when it exists), sets two things: how fast warmth
 * drains (cold) and how fast thirst drains (heat). Heat has no death of its
 * own; it shortens thirst's clock.
 *
 * THE SITE'S VALUE IS ITS YEARLY AVERAGE; the season swings it by the
 * climate's annual range (weather.c). OUR READING OF THE AXIS, used only to
 * turn sourced degrees into axis units: 18 C from the boreal cut to the
 * tropical cut, linear -- the span Koppen puts between 0 C and 18 C. No source
 * says the axis means this; it is labelled ours.
 *
 * COLD FOLLOWS NEWTON'S LAW: heat loss is proportional to how far the air is
 * below the point where the body stops losing it, so the drain is a straight
 * line in felt temperature, 16/16 at SITE_DEF_TEMP and 0 at the ceiling.
 *
 * DERIVED: the ceiling is the default site's warmest day, SITE_DEF_TEMP plus
 * the temperate half-swing (500 + 111). On that line the default island's
 * felt temperature never clamps at 0, so its year averages exactly the 16/16
 * every warmth number was measured at: warmer in the high, colder in the
 * dark, the same on average. test_season holds the arithmetic. */
#define SIM_COLD_CEIL_T          611
/* ON A SUBTROPICAL SITE NOBODY DIES OF COLD, IN ANY SEASON. A temperate
 * or tropical site whose yearly average is at or past this never drains
 * warmth, whatever the season does to it; an arid one still has its nights.
 * TUNE, CHOSEN: the line halfway from the default site to the tropical
 * cut, unchanged in value.
 * FALSIFIER: a site above it that reads as cool-temperate at a viewing, or
 * one below it that reads as subtropical. */
#define SIM_COLD_SITE_T          583   /* TUNE */
#define SIM_COLD_MAX_16          ((16u * SIM_THIRST_PER_DAY) / SIM_WARMTH_PER_DAY)
/* DERIVED: the arid half-swing. Desert days commonly 43-46 C, nights to
 * freezing (Wikipedia: Desert climate): about 44 C day to night, so 22 C
 * either side of the site's value, converted by our reading above. */
#define SIM_ARID_HALF_SWING_C     22
#define SIM_KOPPEN_SPAN_C         18   /* degrees C, boreal cut to tropical cut (our reading) */
/* TUNE, CHOSEN: thirst in the heat, in sixteenths ON TOP of the 16 it always
 * is. Heat is on by day where the felt temperature reaches the tropical cut.
 * In sun thirst runs half again as fast: 1500 a day, the rate that sent seed
 * 7's leader on four trips a day, which is what heat is meant to do. Shade
 * takes back half of it (the sun's share of the heat index; up to 8 C,
 * Wikipedia: Heat index).
 * FALSIFIER: a tropical or arid run where shade never changes whether a
 * colonist reaches water in time (shade is decoration), or where thirst deaths
 * come no sooner than on a temperate site (heat is decoration). */
#define SIM_HEAT_SUN_16            8u  /* TUNE */
#define SIM_HEAT_SHADE_16          4u  /* TUNE */
/* TUNE: how far an idle colonist looks for shade in the heat, in tiles. */
#define SIM_SHADE_SEEK_R          12   /* TUNE */
#define SIM_REST_PER_DAY           500u
#define SIM_REST_WORK_PER_DAY      600u
/* TUNE: restores. Food is a unit at a time: raw anywhere, or cooked at a lit
 * hearth (the camp), each unit taking SIM_EAT_TICKS. Warmth and sleep are per
 * day: the hut restores more than the open air. */
#define SIM_EAT_RAW               200u
#define SIM_EAT_COOKED            400u
#define SIM_EAT_TICKS              60u
/* TUNE: a draught at a seep. Two or three take a person from low back to
 * SATED, so water is a short errand made OFTEN -- twice a day at this drain --
 * rather than a long one made rarely. That is the shape of the real cost: the
 * WALK, not the drinking. */
#define SIM_DRINK                 500u
#define SIM_DRINK_TICKS            40u
/* WARMTH IS PASSIVE: there is no WARM act. Anyone within SIM_WARM_R
 * (Chebyshev) of a lit fire gains warmth, SIM_WARM_PER_DAY on the ring beside
 * it and falling by a SIM_WARM_R-th each ring out, less the site's own cold
 * drain at that spot -- so a cold site shrinks the fire's useful reach rather
 * than the fire being a flat cure. A hut is its hearth's ring one. */
#define SIM_WARM_PER_DAY        12000u
/* TUNE: a campfire's radiant heat is felt at arm's length and is gone a few
 * paces off (it falls with the square of the distance); a tile is about a
 * pace. Three rings keeps the colonists' sitting circle (SIM_FIRE_R) inside
 * it with one ring of shoulder. FALSIFIES IF: a colonist sitting within
 * SIM_FIRE_R through the evening ends it colder than it began on the default
 * site (too small), or a colonist working five or more tiles from the fire
 * never loses warmth on a cold site (too large). */
#define SIM_WARM_R                 3   /* TUNE */
/* TUNE: a colonist's sleep, per day of it. A normal day's work takes the
 * hut's whole block to repay. */
#define SIM_SLEEP_HUT_PER_DAY    2250u
/* AND THE MIDDLE RUNG: beside a lit fire, out of doors. Halfway
 * between the hut and the bare ground, by construction -- the point of the
 * number is the ORDER (sleeping rough stays possible
 * and restores less), and halfway is the value that carries no other claim.
 * TUNE. */
#define SIM_SLEEP_FIRE_PER_DAY   1700u
#define SIM_SLEEP_OPEN_PER_DAY   1150u
/* TUNE: the leader's sleep keeps the faster rungs, in the same order, so the
 * player's own night stays as short as it was; his sleep is the player's
 * call, not the block's. */
#define SIM_LEADER_SLEEP_HUT_PER_DAY    6000u
#define SIM_LEADER_SLEEP_FIRE_PER_DAY   4250u
#define SIM_LEADER_SLEEP_OPEN_PER_DAY   2500u
/* TUNE: a need empty this long kills; each need has its own window, so the
 * order the needs kill in is set here as much as by the drains (see
 * SIM_THIRST_PER_DAY). Warned when it empties and again halfway. Hunger and
 * rest: two days, so starving is a decline and a leader who never sleeps
 * outlasts the old pace of starving. */
#define SIM_NEED_DEATH_TICKS     (2u * SIM_DAY_TICKS)
/* TUNE: warmth's window, a day: exposure kills before food on dry ground. */
#define SIM_WARMTH_DEATH_TICKS   SIM_DAY_TICKS
/* TUNE: and thirst's, an eighth of a day. See SIM_THIRST_PER_DAY. */
#define SIM_THIRST_DEATH_TICKS   (SIM_DAY_TICKS / 8u)
/* TUNE: a low need slows a walking step by NUM/DEN and lets one blow in
 * SIM_NEED_SLOW_BLOW fall idle. */
#define SIM_NEED_SLOW_NUM           3u
#define SIM_NEED_SLOW_DEN           2u
#define SIM_NEED_SLOW_BLOW          3u
/* TUNE: a low need is said when it first goes low, then every this often
 * while it stays low; the game hears it at most once a minute per speaker. */
#define SIM_NEED_LOW_TELL_EVERY  (SIM_DAY_TICKS / 5u)
/* TUNE: a colonist that found nowhere to meet a need looks again after this. */
/* TUNE: ticks nobody has steered the leader before he sees to himself. */
#define SIM_LEADER_FENDS          200u
#define SIM_NEED_RETRY            100u
/* THE HEARTH burns WOOD: one wood keeps it lit SIM_HEARTH_WOOD_TICKS. It holds
 * up to SIM_HEARTH_MAX_WOOD; haulers bring wood once it is below
 * SIM_HEARTH_LOW_WOOD, and below the same line, when none is coming, the
 * hearth's own warning is said. The finished camp's hearth starts with
 * SIM_HEARTH_START_WOOD. TUNE. */
#define SIM_HEARTH_WOOD_TICKS    (SIM_DAY_TICKS / 8u)
#define SIM_HEARTH_MAX_WOOD        10u
#define SIM_HEARTH_LOW_WOOD         5u
#define SIM_HEARTH_START_WOOD       2u
/* TUNE: banked, with nobody eating, warming or sleeping at it, the hearth
 * burns one tick of fire in this many. */
#define SIM_HEARTH_BANKED_EVERY     4u
/* Within this many tiles (Chebyshev) of the camp's centre is at the hearth. */
#define SIM_HEARTH_R                2
/* What a pawn is doing about its needs (pawn_t.need_act). WARM is no
 * longer an act for a colonist or the leader -- warmth comes from being near a
 * fire -- and keeps its slot (the acts index the needs, and saves hold it) for
 * the one errand left under it: a STRANGER, with nobody to keep a fire for it,
 * fells the wood, lights its own and sits beside it. */
enum { NEED_ACT_NONE = 0, NEED_ACT_EAT, NEED_ACT_WARM, NEED_ACT_SLEEP,
       NEED_ACT_DRINK, NEED_ACT_COUNT };
/* The acts and the needs are the same list offset by one, and `leader_need_offer`
 * relies on it. Stated as a check so a reordering stops the build. */
typedef char tw_need_act_matches_need[((NEED_ACT_COUNT - 1) == NEED_COUNT) ? 1 : -1];
/* TUNE: THE SEA TAKES WHAT'S LEFT LOW. Items on a tile the water stands this
 * deep on drift: SIM_DRIFT_LOST_NUM/DEN of each stack (rounded up) is lost,
 * the rest washes up at this tide's high-water line within SIM_DRIFT_REACH
 * tiles, where the tile is marked strand for SIM_STRAND_TIDES high tides.
 * Checked every SIM_DRIFT_EVERY ticks. */
#define SIM_DRIFT_DEPTH         1u
#define SIM_DRIFT_LOST_NUM      1u
#define SIM_DRIFT_LOST_DEN      2u
#define SIM_DRIFT_REACH        32
#define SIM_DRIFT_EVERY        10u
#define SIM_STRAND_TIDES        2u
/* TUNE: AND THE SEA BRINGS SOMETHING BACK. Every high water leaves driftwood
 * at the line it reached -- an ordinary loose pile of wood on the strand,
 * which the haulers fetch like any other. The spring high, which reaches
 * furthest and carries most, leaves more. SITE-SCOPED in truth: no tide, no
 * wrack, and a big range strews a wider line; it sits here with the other
 * placeholders until the overworld hands sites their own numbers.
 * The hearth and the camp competed for the same trees, and this
 * is the fuel the tide itself delivers: the spring high drops these at its
 * mark. */
#define SIM_DRIFT_WOOD_SPOTS    1   /* piles an ordinary high leaves */
#define SIM_DRIFT_WOOD_SPRING   2   /* ... and a spring high, which reaches further */
#define SIM_DRIFT_WOOD_EACH     1u  /* wood in one pile */
#define SIM_DRIFT_WOOD_MAX      4   /* the list the placer sorts into */
/* TUNE: THE CREEK CLOSES BEHIND YOU. While the tide rises, a pawn below the
 * spring-high band whose walkable way to high ground (or the refuge) will go
 * under at the next band step is told so this many ticks before the step,
 * checked every SIM_HOME_CHECK_EVERY ticks. What a colonist then does is the
 * colony's standing order for danger (sim->danger, SIM_DANGER_*). */
/* A FRACTION OF THE SITE'S FASTEST BAND STEP, NOT 240 TICKS. It was 240,
 * and that cannot travel: it was sized against THIS
 * site's ~375-tick spring step, so a faster site's water outruns the warning
 * and a slower one warns pointlessly early. `site_band_step_ticks` is the
 * live quantity -- `half_ticks / amplitude` at the spring rise, the quickest
 * water the site ever makes -- and the warning is 16/25 of it.
 *
 * THE FRACTION IS CALIBRATED SO THE SHIPPED SITE GETS EXACTLY 240, which is
 * `site.c`'s own precedent, stated there: the channel derivations are "shapes
 * with the right direction and the right value at one point; the slopes are
 * chosen". 375 x 16 / 25 = 240, exactly, in integers. What it buys is that a
 * site whose water steps twice as fast warns twice as early.
 *
 * FALSIFIER: a site at which colonists are warned after the step they were
 * warned about, or one at which they leave with most of a step still to go. */
#define SIM_HOME_WARN_NUM      16u
#define SIM_HOME_WARN_DEN      25u
/* TUNE: AND THE WARNING NOW ALLOWS FOR THE WALK AS WELL AS THE WATER.
 *
 * `SIM_HOME_WARN_NUM/DEN` is a fraction of ONE BAND STEP, and it was enough
 * while the intertidal was a ribbon: measured over 2,000 islands before the
 * shore profile went in, no tile the tide covered was more than SEVEN tiles
 * from ground the spring tide never reaches, so 240 ticks was forty tiles of
 * margin for a seven-tile walk. On flats of real width it is not: MEASURED,
 * a leader told at 21,78 with 235 ticks to the step had eight tiles to walk,
 * got five of them, was caught by the step, and the retreat instinct -- which
 * reads the depth AT ITS FEET and goes to the nearest DRY tile, not home --
 * then walked him back the way he came and he drowned. **A warning that
 * arrives with less time than the walk it is warning about is decoration.**
 *
 * So a pawn is told when the walk to ground that stays open no longer fits
 * before the step WITH the fixed margin to spare -- `walk_home_ticks` at the
 * pace the water sets now, which is the same helper the finish-first
 * budget already uses. The old rule survives as the floor: inside the fixed
 * margin everybody is told whatever the walk says.
 *
 * THIS IS THE SHOUT, NOT THE INSTINCT. The retreat instinct is untouched and
 * deliberately so -- it is LOCAL, and a local instinct not
 * being enough on a wide flat is the pressure rather than a defect.
 *
 * `SIM_HOME_WARN_TILES` bounds how early: the furthest walk the warning will
 * allow for, in tiles of WADING, which is also what bounds the search.
 * FALSIFIER: colonists leaving the flats with most of a rise still to run
 * (too high), or told after the step they were told about (too low). */
#define SIM_HOME_WARN_TILES    40u
#define SIM_HOME_CHECK_EVERY   10u
/* The shore's periodic work (drift, the way home) runs on this tick of every
 * ten, so its cost doesn't land on the same tick as job assignment (tick % 10
 * == 0). Must stay below SIM_DRIFT_EVERY and SIM_HOME_CHECK_EVERY. */
#define SIM_SHORE_PHASE         5u
/* TUNE: under FOLLOW ME, a warned colonist this near the leader (Chebyshev)
 * follows him, and stops within SIM_FOLLOW_CLOSE of him. */
#define SIM_FOLLOW_R            5
#define SIM_FOLLOW_CLOSE        1

/* THE COLONY'S STANDING ORDER FOR DANGER: the player's choice.
 * What a warned colonist does is decided in one switch (danger_response in
 * sim.c); a new order is a new value here and a case there. The numbers are
 * saved: append only. */
enum {
    SIM_DANGER_HOME = 0,   /* EVERYONE HOME: each to safe ground, finishing first if it fits */
    SIM_DANGER_FOLLOW,     /* FOLLOW ME: those near the leader follow him; the rest go home */
    SIM_DANGER_CAMP,       /* TO THE CAMP: to the refuge if one is marked, else safe ground */
    SIM_DANGER_COUNT
};

/* pawn_t.homeward: where a warned colonist is going. Saved. */
enum {
    SIM_HOMEWARD_NONE = 0,  /* not going (untold, the leader, or finishing first) */
    SIM_HOMEWARD_HOME,      /* the nearest ground the colony believes safe */
    SIM_HOMEWARD_FOLLOW,    /* at the leader's side, wherever he goes */
    SIM_HOMEWARD_REFUGE     /* the refuge (the finished camp), else as HOME */
};
/* TUNE: a colonist this far through the work in hand finishes it before it
 * heads home, but only if the rest of the work and the walk (wading where wet)
 * to ground that stays open fit before the tide's next step with
 * SIM_HOME_FINISH_MARGIN ticks to spare. Otherwise it leaves at once. */
#define SIM_HOME_FINISH_PCT    60
#define SIM_HOME_FINISH_MARGIN 60u
/* TUNE: a digger whose stand the water covers sooner than this carries its
 * load home rather than dropping it: about one more dig and a warning.
 *
 * ALSO A FRACTION OF THE LIVE BAND STEP, for the reason above and by the same
 * calibration: 375 x 38 / 15 = 950, exactly. Two and a half steps. */
#define SIM_LAST_DIG_NUM       38u
#define SIM_LAST_DIG_DEN       15u
/* HOW KNOWLEDGE SPREADS. Relevance-weighted, not a broadcast.
 *
 * WHAT MATTERS GETS TOLD FIRST: people close to the matter learn at once,
 * and people far from it may never. This is the cheapest rule
 * that is actually that shape rather than a delay on a broadcast.
 *
 * THE RULE, IN FULL. Every `SIM_TELL_EVERY` ticks each living joined colonist
 * listens to ONE other -- the lowest-indexed living joined colonist standing
 * with it -- and takes from them ground they know and it does not:
 *
 *   TOGETHER means the same tile or an adjacent one, OR both inside the camp.
 *   WHAT MATTERS GOES FIRST: the ground around the camp, then resources and
 *     creeks, then everything else -- and a conversation is BUDGETED, so
 *     ordinary ground is what runs out of time.
 *   AT THE HEARTH THE BUDGET IS THREE TIMES LARGER, because there is time to
 *     get to things.
 *
 * "RELEVANCE-WEIGHTED RATHER THAN INSTANTLY AND WHOLLY" IS THE BUDGET AND THE
 * ORDER TOGETHER, and neither on its own. The order alone, with an unbounded
 * conversation, hands the whole map over in one meeting; the budget alone
 * hands over an arbitrary eighth of it. With both, what matters arrives in one
 * conversation and the far corner of a flat nobody cares about takes hundreds
 * -- which is the intended reach limit, and
 * it is what makes a death cost something: ground one person walked and never
 * got round to mentioning is exactly the ground that leaves with them.
 *
 * ONE SPEAKER PER LISTENER PER TELLING, AND THAT IS THE COST CONTROL. Without
 * it a hearth holding twelve people is 132 ordered pairs on one tick. With it
 * the work is 32 listeners x (169 + 192) bit tests every 20 ticks -- about 580
 * tile examinations per tick amortised, measured at under 30 us
 * a tick at 16x. It is also the more honest model: you talk to the person next
 * to you, not to the room. */
#define SIM_TELL_EVERY      20u  /* TUNE: ticks between conversations */
#define SIM_TELL_CAMP_R      6   /* TUNE: "the ground around the camp" */
#define SIM_TELL_SCAN      192   /* TUNE: tiles the roving pass examines */
#define SIM_TELL_BUDGET      8   /* TUNE: tiles passed on in the field */
#define SIM_TELL_HEARTH     24   /* TUNE: tiles passed on at the fire */
/* "AT THE FIRE" IS `at_hearth` AND `SIM_HEARTH_R`, WHICH ALREADY EXIST for the
 * needs code -- in or beside the finished camp. Reused rather than given a
 * second radius of its own: two constants meaning "at the hearth" would drift
 * the day one of them moved. */

/* WHAT GETS WRITTEN DOWN, AND HOW WIDE THE ENTRY IS.
 *
 * A DISCOVERY IS A FIND WORTH A LINE IN THE RECORD: the first sight of a clay
 * bed, a stand of reeds, a cockle bed, samphire, a tree or rock, on ground the
 * record does not already cover. Recording it makes that patch PERMANENT --
 * the archiving route, and the reason a tile can survive its only witness.
 *
 * `SIM_RECORD_R` IS THE PATCH, NOT THE TILE. A surveyor who writes down where
 * the clay is writes down the bed, not one square of it; and it is what stops
 * a 40-tile seam producing 40 chronicle entries, because the second tile is
 * already covered.
 *
 * MEASURED DOWN FROM 4 TO 1, seed 7, 30,400 ticks. The share
 * of everything the colony ever knew that came out PERMANENT:
 *
 *     radius 4   1,487 of 1,503   99%    30 entries
 *     radius 2     684 of 1,352   51%    33 entries
 *     radius 1     359 of 1,319   27%    44 entries
 *
 * NINETY-NINE PER CENT SWITCHES FADING OFF BY A TUNING CONSTANT rather than
 * by a decision -- nothing can fade when nearly everything is written down.
 * The falsifier is two-sided and that is the side that tripped; the other side
 * is a seam producing an entry every few tiles, which would make the record
 * the per-tile event the chronicle filter exists to keep out. At radius 1 the record
 * is a real but minority protection, ground lost to death rose from 44 tiles
 * to 160, and 44 entries in 30,000 ticks is a line every twelve minutes of
 * play. ONE IS THE BED AND THE GROUND IT STANDS ON.
 *
 * THE COOLDOWN IS THE CHRONICLE FILTER APPLIED IN ADVANCE. One entry per 30 ticks at
 * worst; a colony that walks into a rich shore does not evict its own history
 * on the way in. */
#define SIM_RECORD_R         1   /* TUNE: how much ground one entry covers */
#define SIM_DISCOVER_EVERY  30u  /* TUNE: minimum ticks between entries */

#define SIM_CAMP_BUILD_WORK  1200u  /* TUNE: pawn-ticks of building once supplied */
#define SIM_CAMP_BUILDERS       3   /* TUNE: colonists who can build at once */
#define SIM_STRANGER_MILL_R     3   /* TUNE: how far a stranger wanders from waking */
#define SIM_STRANGER_MILL_TICKS 400u /* TUNE: how often a stranger moves */
/* A stranger stops for the leader only this close (Chebyshev), close enough
 * to speak to: wider and one that merely passed him froze by him, which is
 * the idle look. Within SIM_RALLY_REACH. TUNE. */
#define SIM_STRANGER_HEED_R     1
/* A STRANGER LOOKS FOR WHAT IT CANNOT SEE. With a need it
 * has no known place to meet -- or knowing of no fresh water at all -- it
 * walks to unseen ground within this many tiles (Chebyshev) of where it
 * woke. Bounded so one decision is one bounded scan. TUNE. As first shipped
 * (48, looking from thirst 700) 4 of 40 died on seeds 1-20, unrallied
 * five days: 90% survived, against a design where most who are left here die.
 *
 * The shipped value turns the same mechanism down rather than adding a way to kill: a
 * narrower box leaves most of the map unseen, so most seeps and beds a
 * stranger would have stumbled across by chance stay unknown, and thirst
 * (day 0-1) or hunger (day 2, for the few who drink once but never find
 * food) takes them before the leader does. Swept on seeds 1-20, unrallied
 * five days, one tile at a time near the target: 23/40 died at 16, 25/40 at
 * 15, 29/40 at 14 -- a double-digit swing per tile, so this is measured
 * exactly at 15 and not rounded to a nearby round number. test_strangers
 * asserts 30-40% of seeds 1-20 survive; 15 measures 37.5% (15/40 survive).
 * Falsifier: that rate leaving the asserted band on a sim change unrelated to
 * this constant means the change moved it and it needs re-measuring here --
 * the band does not move to follow it.
 *
 * RE-MEASURED when clay became walkable: 15 gave 17/40 (42%), out of band;
 * 14 gives 13/40 (32%). */
#define SIM_STRANGER_SEARCH_R  14
/* A stranger who knows of no fresh water starts looking for it once thirst
 * falls below this, before it is a need (SEEK). TUNE. Not from waking: that
 * walked every stranger off the spot where the hand-authored and frozen rally
 * scripts find it (rally_facing at tick ~600, relay's second at 2,921); 700
 * is reached at ~3,600 ticks. Measured on seeds 1-20 (below, SEARCH_R).
 * Falsifier: a stranger dying of thirst with a reachable seep it never saw,
 * where starting at waking would have found it. */
#define SIM_STRANGER_WATER_LOOK 700u
/* How much nearer home outweighs nearer where it stands, when it picks the
 * next unseen ground: 2 walks rings out from home. TUNE. Measured on
 * test_strangers' `strangers:` table (first-drink tick of the three strangers
 * who had to search, seeds 7, 27, 7:0): 1 -> 28,844 ticks summed, 2 -> 29,103,
 * 3 -> 28,166 -- a wash -- and 1 fails the flat case (a seep 20 tiles off, not
 * found in 3,000 ticks). Measured BEFORE strangers went looking for water
 * unthirsty; since then every first drink in that table lands at the SEEK
 * crossing (5,472-5,822), so the table no longer separates weights. Falsifier:
 * the flat case failing, or a thirst death with a reachable seep never seen. */
#define SIM_SEARCH_HOME_W       2
/* A STRANGER CALLS OUT, AND A VOICE CARRIES FURTHER THAN A LOOK. Sight is
 * 3 to 6 tiles at this site's relief, and over three whole playtest runs
 * not one colonist ever sighted a stranger: SEV_FOUND_STRANGER, the arrow and
 * the revealed ground never fired once, and the fourth person had to be
 * stumbled on. Someone alone on an island hails people he can see coming, so
 * finding is heard at this radius (Chebyshev) and not merely seen. Sight
 * still wins where it is longer, and nothing else uses this: the fog, the
 * rally reach and what a stranger does are all unchanged. TUNE. */
#define SIM_STRANGER_CALL_R    30
/* Someone dropped later is not expected and calls no further than a look's
 * worth: the colony should come on them, not hear of them on landing. TUNE. */
#define SIM_ARRIVAL_CALL_R     12
#define SIM_WATER_TELL_GAP    200u  /* TUNE: min ticks between WATER_AT_FEET per pawn */
#define SIM_WORK_HIT_TICKS     16u  /* TUNE: one WORK_HIT per this many ticks at work */
#define SIM_NEED_TELL_EVERY   200u  /* TUNE: ticks between checks for a camp starved of material */
#define SIM_CUTOFF_EVERY       10u  /* TUNE: ticks between entrapment checks */
#define SIM_SITE_RETRY_TICKS   30u  /* TUNE: a carrier's wait after a failed path to the camp */
/* TUNE: job slots designation may not use, so the camp's build and fetch
 * jobs, hauls and the leader's own work always find one. */
#define SIM_JOB_RESERVE        16
/* THE TIDE IS LEARNED IN STAGES, BY WATCHING -- NOT BY A TICK COUNT.
 *
 * WHAT THIS REPLACES. The gauge once unlocked at `tick >= 30000`, derived from
 * the site's spring period. A mark that
 * rises with the clock regardless of who was there is ground truth wearing
 * colony knowledge's name, and the WITNESSED test is what makes it knowledge
 * rather than a timer wearing its badge. The tide is learned in stages, each
 * one a moment in the chronicle.
 *
 * FOUR STAGES, CUMULATIVE, each arriving as a chronicle line:
 *   NOTHING  they only see the water.
 *   RHYTHM   the pattern, in words -- one tide a day, two even, two unequal.
 *   MARK     the highest water anybody has watched, drawn and provisional: a
 *            bigger spring beats it and says so.
 *   LEARNED  prediction. This is the half the gauge's dial has always been.
 *
 * COUNTING IS HONEST: `tide_watched` in sim.c is the whole rule, and a high
 * water nobody could see does not count. */
enum {
    SIM_TIDE_NOTHING = 0,   /* the water comes and goes and that is all */
    SIM_TIDE_RHYTHM,        /* the pattern has been stated */
    SIM_TIDE_MARK,          /* the high-water mark is kept */
    SIM_TIDE_LEARNED,       /* the sea is predicted */
    SIM_TIDE_STAGE_COUNT
};

/* TUNE: ticks between looks at whether anybody can see the water. THE TIDE IS
 * WATCHED OVER A CYCLE, NOT AT THE INSTANT IT TURNS, and that is a finding
 * rather than a convenience: sampling only at high water measured NOTHING on
 * the shipped island over 65,000 ticks, because the way-home rule takes
 * everybody off the flats BEFORE the high. The colony's own safety was
 * defeating its own learning. So the water is looked for through the cycle and
 * the tide counts if it was seen at any point in it. */
#define SIM_WATCH_EVERY   50u

/* TUNE: HOW FAR THE SEA CAN BE SEEN, Chebyshev, and it is NOT the fog's
 * radius. `world_sight_radius` is 3 to 6 tiles here and answers a different
 * question -- how far a person REVEALS GROUND, tile by tile (sight is
 * metres of elevation). A person standing on an open mudflat does not learn
 * the ground half a mile off and does see the water on it.
 *
 * THE PRECEDENT IS `SIM_STRANGER_CALL_R` AND SO IS THE ARGUMENT. That constant
 * exists because sight of 3-6 was MEASURED to be useless for its purpose --
 * over three whole playtests not one stranger was ever sighted -- so a
 * purpose-specific radius was added with its reason written down. The same
 * measurement happened here twice: at the fog's radius, sampled at the turn,
 * the shipped island taught the colony NOTHING in 65,000 ticks; sampled
 * through the cycle it reached one stage at tick 57,000. The colonists work
 * the flats at LOW water, when the sea is furthest away, so the water's edge
 * is rarely within six tiles of anybody.
 *
 * 16 is half of `TW_SHORE_MAX`, the widest intertidal this generator makes, so
 * a person working the flats can see the sea across them and a colony up at
 * its camp cannot. That is the property; the number is a placeholder for it. */
#define SIM_WATCH_R       16

/* TUNE: watched high waters an EVEN coast needs before the pattern is stated.
 * Three, because three tides in a row is when "it comes twice a day" stops
 * being a coincidence; at the shipped site that is the high at tick 15000. */
#define SIM_RHYTHM_TIDES   3u
/* TUNE: whole watched DAYS a coast with unequal tides needs. THE DAY IS THE
 * UNIT THERE, AND THAT IS THE WHOLE POINT: a mixed tide takes
 * longer to read, so a mixed-tide island is harder in a way the player
 * feels. You cannot see an inequality in one tide -- you have to catch BOTH
 * of a day's tides and compare them, and a day in which one high went unseen
 * teaches nothing, so it is not counted. A day is whole when every high water
 * in it was watched. */
#define SIM_RHYTHM_DAYS    3u
/* TUNE: watched SPRING high waters before the sea can be predicted. The
 * envelope is what prediction needs -- how far the biggest tides run past the
 * ordinary ones -- and you cannot have an envelope from one spring. */
#define SIM_LEARN_SPRINGS  3u

/* HOW FAR ABOVE THE MARK THE COLONY CALLS SAFE. TUNE, and ONE BAND.
 *
 * WHY A MARGIN AT ALL: the mark is the waterline somebody watched, and a tile
 * AT that band is the first one the water did not cover -- the strandline
 * itself. Nobody sensible sleeps on the wrack. A margin of 0 would make "safe"
 * mean "wet last time by a hair", so the smallest honest value is the smallest
 * non-zero one.
 *
 * WHY ONE AND NOT MORE: a band is one step of the water and the finest thing
 * about the tide this world can show, so one band is the least a colony can
 * allow and still be allowing something. What it buys, exactly: a colony whose
 * mark is ONE band short of the true spring high is saved by its own caution,
 * and one that is two or more short is not. That is the grace the rule gives,
 * and it is legible on the ground -- the wrack lies at the mark, and safe
 * ground starts one band above the wrack. Raising it to two would hide the
 * consequence this rule exists to build; lowering it to zero would make the first
 * night on the strandline a certainty rather than a mistake. */
#define SIM_SAFE_MARGIN    1u

/* A PLACE IS NAMED WHEN IT IS KNOWN, and this is the share of the home
 * island's land that counts as knowing it. TUNE. Below it the chart calls the
 * island THIS SHORE and the sea goes unlabelled: a colony that has seen a
 * beach and a wood has not got a place yet. The number was the chart's
 * (`WMAP_HOME_NAME_PCT`) and is the sim's now, because the sim is what raises
 * the name into the saved world and the two must be one number. */
#define SIM_HOME_NAME_PCT  25
/* TUNE: ticks between looks at what the colony has come to know of its world.
 * A scan of the map and a pass over the islands; it decides a name and a
 * chart quality, neither of which can turn over inside a few hundred ticks. */
#define SIM_CHART_EVERY    500u

/* The goal counts spring highs from this one on: the first spring high (tick
 * 3000, 2.5 minutes in at 1x) is the early scare and never counts, so the goal
 * spring is the second (tick 15000) or any later one with the camp standing. */
#define SIM_GOAL_FIRST_SPRING   2u
/* THE GOAL ALSO NEEDS EVERYONE FOUND -- joined at some point, the
 * leader included, the dead still counted. It was "at least 4 of the seven",
 * and with a colony of three that bar is simply unreachable, so the rule would
 * have stopped being a rule rather than becoming a harder one. Everyone is the
 * honest reading of the same intent: rallying is part of winning.
 *
 * `check_goal` asks it against `sim->pawn_n`, the roster that actually woke,
 * rather than against this constant, so a site that placed one fewer person
 * cannot make the goal impossible. This is the colony the generator is asked
 * for. */
#define SIM_GOAL_FOUND          SIM_COLONY_PAWNS

/* THE CAMP. One per run. */
enum { CAMP_NONE = 0, CAMP_BLUEPRINT, CAMP_DONE };

typedef struct {
    int32_t  centre;                 /* centre tile, -1 = no camp */
    uint8_t  state;                  /* CAMP_* */
    uint8_t  have[ITEM_KINDS];       /* delivered, by ITEM_* */
    uint16_t progress;               /* build work done, of SIM_CAMP_BUILD_WORK */
    uint16_t hearth;                 /* ticks of fire left once built; lit while > 0 */
    uint8_t  wet;                    /* derived each tick: the sea is over the floor */
    uint8_t  screen;                 /* SCREEN_*; while it goes up, `have` and `progress` are its */
} sim_camp_t;

enum { STORM_FIRE_KEPT = 0, STORM_FIRE_OUT, STORM_FIRE_NONE };   /* NONE: there was none lit */
#define CARD_OWED_SPRING 1u
#define CARD_OWED_STORM  2u

/* THE WINDBREAK: woven reed daubed with clay, round the finished camp's
 * hearth. A second bill on the same ground, so the camp's own hauling, building
 * and fireside work serve it. Wood is not in it: that is the hearth's. */
enum { SCREEN_NONE = 0, SCREEN_BEGUN, SCREEN_UP };
#define SIM_SCREEN_REED  12u   /* TUNE */
#define SIM_SCREEN_CLAY   8u   /* TUNE */

/* sim_camp_check's answers. */
enum {
    CAMP_OK = 0,
    CAMP_ERR_OFFMAP,        /* part of the 3x3 is off the playable map */
    CAMP_ERR_ALREADY,       /* the colony already has a camp */
    CAMP_ERR_TOO_WET,       /* part of the 3x3 is below the spring-high mark */
    CAMP_ERR_BLOCKED        /* rock, a prop, a pile, a designation or a pawn */
};

/* THE FIRE IS THE BASELINE, AND THE CAMP IS NOT A GATE.
 *
 * Dehydration and exposure kill quickly and starvation less so, so fire is a
 * baseline, and the camp must stop gating survival.
 *
 * WHAT WAS WRONG. Warmth had exactly one source, the finished camp's hearth,
 * and so did a cooked meal and a night's real rest. A colony that rallied
 * slowly therefore spent its first days with a need it could do NOTHING about,
 * for a reason the player could not see -- there was no fire to walk to and no
 * verb that would make one. The harness was recorded sitting under the warmth
 * line for 17,000 ticks at seed 42 and starving its leader there.
 *
 * WHAT A FIRE IS. A few wood on dry ground, lit the first evening. It gives
 * WARMTH, it COOKS, and it is somewhere to gather -- sleeping beside one
 * restores more than sleeping rough and less than the hut. It BURNS its wood
 * and it GOES OUT, and the water puts it out.
 *
 * WHAT THE CAMP IS NOW. Shelter, storage, the refuge and the bell: durability
 * rather than survival. Its hearth is a fire that a colony has built a house
 * around -- the same fuel, the same warmth, but haulers keep it supplied and
 * the hut over it is the best sleep there is. That is one or two notches up
 * the colony's stability, and not the thing that
 * stops them dying.
 *
 * ONE LOOSE FIRE AT A TIME, and the number is a choice. The colony is three
 * people; a fire is WHERE THEY GATHER, and two gathering places is not a thing
 * three people have. The talk and assent that come next want
 * exactly one place for the colony to be in the evening.
 *
 * THE FUEL IS PUT ON BY HAND. Haulers keep the CAMP's hearth supplied through
 * `camp_outstanding`. The loose fire is fed by ONE colonist at a time, fetching
 * wood once it holds under SIM_FIRE_FEED_WOOD -- a third sink kept out of the
 * build's arithmetic entirely: its load has its own haul states, is counted in
 * neither the camp's nor the pole's in-transit, and takes only what the fire
 * lacks. The leader can still FEED FIRE from his own hands. */
enum { FIRE_NONE = 0, FIRE_LIT };

/* TUNE: A FEW WOOD AND DRY GROUND. Three is the smallest number that reads as
 * "gathered wood" rather than "a stick", and at SIM_HEARTH_WOOD_TICKS each it
 * is 4,500 ticks of fire -- a night and most of the next day banked, which is
 * what "lit the first evening" has to mean if it is to matter before the camp.
 * SIM_FIRE_MAX_WOOD is what one can hold: less than the camp's hearth, because
 * a hearth is built to be kept and a fire is not. */
#define SIM_FIRE_LIGHT_WOOD   3u
#define SIM_FIRE_MAX_WOOD     6u
/* Within this many tiles (Chebyshev) of the fire is AT it -- the same reach as
 * SIM_HEARTH_R, because it is the same question asked of a different fire. */
#define SIM_FIRE_R            2
/* TUNE: a colonist fetches wood for the loose fire once it holds fewer than
 * this many wood, and brings it up to SIM_FIRE_MAX_WOOD. Four is a night at
 * the fire: sunset to dawn is 6,000 ticks, which is four wood even burning
 * hot the whole way -- so a fire kept above the line at dusk is lit at dawn. FALSIFIES IF: the loose fire goes out during
 * the sleep block with wood in the stockpile and a colonist awake before it
 * (too low), or the fire's feeding takes colonists off the day's work more
 * than once a day on a site with wood to hand (too high). */
#define SIM_FIRE_FEED_WOOD    4u   /* TUNE */

typedef struct {
    int32_t  tile;   /* where it burns, -1 = none */
    uint16_t fuel;   /* ticks of fire left; lit while > 0 */
} sim_fire_t;

/* sim_fire_check's answers. One line each: a refusal says why. */
enum {
    FIRE_OK = 0,
    FIRE_ERR_OFFMAP,
    FIRE_ERR_ALREADY,     /* one loose fire at a time */
    FIRE_ERR_NO_WOOD,     /* not SIM_FIRE_LIGHT_WOOD within his reach */
    FIRE_ERR_WET,         /* the ground is under water now */
    FIRE_ERR_TOO_WET,     /* the tide comes here: a fire here will not last */
    FIRE_ERR_BLOCKED,     /* rock, a prop, a camp tile, a pawn, a mark */
    FIRE_ERR_WIND         /* a storm is blowing: nothing will take */
};

/* THE GAUGE IS A BUILT POLE.
 *
 * The gauge is not shown until the colony has built one. The
 * interface may only show what the colony has actually made, so
 * the tide gauge is a THING standing in the water, built like the camp out of
 * timber and a little stone, and the sea can take it away again.
 *
 * WHAT IT GIVES, AND WHAT IT DOES NOT. The pole alone reads the water NOW --
 * how high it stands against the marks cut in the staff. PREDICTING the turn
 * is the other half and is not a thing you can build: that is the last
 * stage, watched rather than made. The three states are therefore:
 *
 *   no pole                  no gauge at all
 *   pole, sea not learned    the current reading
 *   pole and sea learned     the gauge as it has always been
 *
 * SITING IS THE DECISION. A pole reads the water only between its FOOT and its
 * TOP: below the foot the water is off it and says nothing, above the top it
 * has gone over and says only "more than this". So a pole set far out, low on
 * the flats, catches the low water and most of the range -- and stands where a
 * spring can carry it off. One set high near the shore is safe and tells you
 * nothing until the water is nearly at its highest. Ground the tide never
 * reaches is refused outright, and so is ground it never leaves. */
enum { POLE_NONE = 0, POLE_BLUEPRINT, POLE_UP };

/* TUNE: the bill, and it is deliberately small -- a staff and a footing, not a
 * building. WHAT PUTS IT AFTER THE CAMP IS THE STONE AND THE RULE, not the
 * total: rock yields one stone per SIM_ROCK_WORK blows and the camp's hearth
 * takes the first SIM_CAMP_STONE of it. See `sim_pole_check`'s POLE_ERR_NO_CAMP
 * for the rule, which is what makes "after the camp" hold rather than merely
 * being likely. */
#define SIM_POLE_WOOD         6u
#define SIM_POLE_STONE        2u
#define SIM_POLE_WORK        20u  /* TUNE: blows to raise it */
#define SIM_POLE_BLOW_EVERY  24u  /* TUNE: ticks between them (480, 24 s at 1x) */
/* TUNE: HOW TALL THE STAFF IS, IN BANDS -- one band is one metre, so
 * this is a four-metre pole. It is the whole of the siting trade-off: at the
 * shipped site's marks (neap floor 3, neap high 6, spring high 8) a pole footed
 * at band 3 reads from the low-water mark up to 7 and is carried away by the
 * first spring; one footed at 4 survives every tide and reads 4 to 8; one at 7
 * is never in any danger and is dry except at the top of the tide. */
#define SIM_POLE_HEIGHT       4u

typedef struct {
    int32_t  tile;              /* where it stands, -1 = none */
    uint8_t  state;             /* POLE_* */
    uint8_t  band;              /* the band it is footed on, at the time it was sited */
    uint8_t  have[ITEM_KINDS];  /* materials delivered */
} sim_pole_t;

/* sim_pole_check's answers. Each one has a line of its own: a refusal says
 * why, and "the water never reaches this ground" is the one the player
 * most needs, because the map does not state height. */
enum {
    POLE_OK = 0,
    POLE_ERR_OFFMAP,
    POLE_ERR_ALREADY,      /* one pole at a time */
    POLE_ERR_NO_CAMP,      /* the camp comes first */
    POLE_ERR_NEVER_WET,    /* the tide does not reach here */
    POLE_ERR_NEVER_DRY,    /* ... and here it never leaves */
    POLE_ERR_BLOCKED       /* rock, a prop, a pile, a mark, a camp tile, a pawn */
};

/* What the pole says about the water right now. */
enum {
    POLE_READ_NONE = 0,    /* there is no pole */
    POLE_READ_DRY,         /* the water is below its foot */
    POLE_READ_ON,          /* `bands` of water up the staff */
    POLE_READ_OVER         /* over the top: more than the pole can say */
};

typedef struct {
    int     reading;   /* POLE_READ_* */
    uint8_t bands;     /* water up the staff, when POLE_READ_ON */
    uint8_t foot;      /* the band it is footed on */
    uint8_t top;       /* foot + SIM_POLE_HEIGHT */
} sim_pole_read_t;

/* Why the run ended (sim_t.run_over). Only COLONY_FELL is set now: the
 * leader's death passes the lead on. LEADER_DIED keeps its value so a
 * save from before that still reads as over. */
enum { SIM_RUN_ON = 0, SIM_RUN_LEADER_DIED, SIM_RUN_COLONY_FELL };

typedef struct {
    int32_t tile;
    uint8_t state;
    uint8_t was_blocked;      /* has been unreachable at some point -> PERSEVERED */
    /* JOB_KIND_MINE or JOB_KIND_HAUL. Mining jobs are created by the player's
     * designation and persist until worked; haul jobs are created ON DEMAND,
     * one per hauler needing work, so the array cannot fill with them -- there
     * are 158 piles in a measured run against SIM_MAX_JOBS of 256. */
    uint8_t kind;
    int16_t owner;
    /* JOB_KIND_SUPPLY only: which ITEM_* this trip fetches for the camp. */
    uint8_t item;
} job_t;


/* PLACEHOLDERS. ARBITRARY. NOT DERIVED FROM ANYTHING. Both were left open and
 * these are numbers to make the mechanic run, not answers.
 *
 * WHY THEY ARE DELIBERATELY ARBITRARY RATHER THAN MEASURED: GRADE_WEIGHT and
 * GRADE_YIELD were authored while ore was a counter nothing consumed, so the
 * scale never had to mean anything. Deriving a capacity from production
 * measured against that table would produce a PRECISE NUMBER RESTING ON AN
 * UNCALIBRATED INPUT -- a measured wrong answer, which is worse than an
 * admitted guess because it looks like it was earned. It is already planned that the
 * scale gets re-derived when ore has a consumer, and that consumer is
 * construction, which is unwritten.
 *
 * The day's recurring defect has been numbers that LOOKED derived and were
 * not: SEAM's "a quarter of the world's seams", the 5 ms budget that is
 * arithmetic rather than measurement, worldgen's 26 blobs that are really 35.
 * An openly arbitrary number cannot become one of those. */
#define SIM_HAUL_CAP        10u  /* PLACEHOLDER: ore a hauler carries at once */
#define SIM_STOCK_PER_TILE  20u  /* PLACEHOLDER: ore one stockpile tile holds */
#define SIM_FULL_WAIT_TICKS 600u /* TUNE: a carrier waits this long at full stockpiles, then puts its load down */

/* Job kinds. Arbitration reads this; the two are assigned by different roles
 * and never compete for the same pawn in the same pass. */
enum {
    JOB_KIND_MINE = 0,  /* QUARRY a rock tile; yields STONE */
    JOB_KIND_HAUL,      /* carry a loose pile to a stockpile */
    JOB_KIND_CHOP,      /* fell a tree; yields WOOD, leaves a stump */
    JOB_KIND_BUILD,     /* work on the supplied camp blueprint */
    JOB_KIND_SUPPLY,    /* fetch job.item from a stockpile for the camp */
    JOB_KIND_DIG,       /* dig a clay bed; yields CLAY, leaves a pit */
    JOB_KIND_CUT,       /* cut reeds; yields REED, leaves stubble */
    JOB_KIND_RAKE,      /* rake a cockle bed; yields COCKLES */
    JOB_KIND_GATHER,    /* gather samphire; yields SAMPHIRE */
    /* Raise the supplied tide pole. Appended, so every job kind already
     * written to a save keeps its number. It is struck work like a tree
     * rather than shared progress like the camp -- one staff, one pair of
     * hands at a time, and `work_blows` already knows how to count that. */
    JOB_KIND_RAISE,
    JOB_KIND_COUNT
};
/* MINE is QUARRY now: rock on high ground, the slow stone. */
#define JOB_KIND_QUARRY JOB_KIND_MINE

/* ROLES ARE WHAT THE HANDS DO: DIG, CUT, GATHER, BUILD, HAUL, each taking
 * every job kind of that activity. SIM_ROLES (sim.c) is the only place a role
 * meets the job kinds it takes; a new resource's job kind joins its activity
 * in that one line. The ROLES screen draws the same table.
 * `pawn_t.roles` is a bit per SIM_ROLES entry and sixteen wide, so a new
 * role up to the sixteenth is a line in SIM_ROLES and nothing else. */
typedef struct {
    const char *name;        /* as the ROLES screen shows it */
    uint16_t    kinds;       /* a bit per JOB_KIND_ this role takes */
    uint16_t    prac_ticks;  /* ticks of this work to the first practice step */
} sim_role_t;

#define SIM_ROLE_MAX 16

/* PRACTICE: DOING A ROLE'S WORK MAKES THAT WORK FASTER.
 * Counted per pawn per role in ticks of the work, so a general hand learns
 * whatever it does and keeps it when handed the role. It does not fade.
 * A step is reached at the role's `prac_ticks` times SIM_PRAC_AT_n: each step
 * asks for more doing than the last and gives less back, down to a floor.
 *
 * TUNE, CHOSEN: eight jobs' worth of doing to the first step, then three more
 * units to the second and six to the top, i.e. about 48 jobs. FALSIFIES IF: a
 * colonist kept on one kind of work for a whole playtest never reaches the top,
 * or one reaches it within the first two days. */
#define SIM_PRAC_STEPS   4    /* GREEN and three steps up */
#define SIM_PRAC_TOP     (SIM_PRAC_STEPS - 1)
#define SIM_PRAC_JOBS    8u   /* TUNE */
#define SIM_PRAC_AT_1    1u   /* TUNE */
#define SIM_PRAC_AT_2    3u   /* TUNE */
#define SIM_PRAC_AT_3    6u   /* TUNE */
/* Building and carrying have no fixed job length: a camp is SIM_CAMP_BUILD_WORK
 * and a load is as long as its walk. TUNE, CHOSEN: a quarter of the camp, and
 * about eight laden walks of thirty tiles. */
#define SIM_PRAC_BUILD_TICKS  300u   /* TUNE */
#define SIM_PRAC_HAUL_TICKS  1200u   /* TUNE */
/* TUNE, CHOSEN: the time a job takes at each step, in percent. The gains
 * shrink (15, 9, 6) and 70 is the floor. FALSIFIES IF: a seasoned hand's
 * work reads no different from a green one's on screen, or the floor makes a
 * lone seasoned colonist outwork two green ones. */
#define SIM_PRAC_PCT_1   85u  /* TUNE */
#define SIM_PRAC_PCT_2   76u  /* TUNE */
#define SIM_PRAC_PCT_3   70u  /* TUNE */
/* THE FLATS ARE SAFER FOR SOMEONE WHO KNOWS THEM: on RAKE or GATHER
 * work, the dark's footing and tide dangers ease with that role's practice.
 * Footing: the dark slip comes this many sixteenths as seldom (rate 1, 0.8,
 * 0.67, 0.57). The tide behind you: from SIM_PRAC_READS_TIDE up, the pawn is
 * no longer blind to the water in the dark. The step is the GATHER role's.
 * TUNE, CHOSEN. FALSIFIES IF: a seasoned raker slips on a dark night as often as a green one, or the flats
 * at night stop killing anyone once a colony has one. */
#define SIM_PRAC_SLIP16_1   20u  /* TUNE */
#define SIM_PRAC_SLIP16_2   24u  /* TUNE */
#define SIM_PRAC_SLIP16_3   28u  /* TUNE */
#define SIM_PRAC_READS_TIDE SIM_PRAC_TOP   /* TUNE */
/* `pawn_t.prac_told`: nothing yet; the top step reached and the fire owed its
 * one remark; the remark said. */
enum { PRAC_TOLD_NONE = 0, PRAC_TOLD_OWED, PRAC_TOLD_SAID };
extern const sim_role_t SIM_ROLES[];
extern const int        SIM_ROLE_N;
typedef char tw_job_kind_bits_check[(JOB_KIND_COUNT <= 16) ? 1 : -1];

/* WHAT A HAULER IS DOING WHEN IT HAS NO JOB.
 *
 * The holding state is the first time a pawn is blocked on something other
 * than pathing, so it needed somewhere to live. It is NOT a job -- there is no
 * work to do -- and it is NOT idle, because an idle pawn has no business and
 * this one does. A pawn in HAUL_TO_STOCK or HAUL_WAITING is skipped by
 * idle_step for exactly that reason. */
enum {
    HAUL_NONE = 0,   /* not carrying; free to take work or to idle */
    HAUL_TO_STOCK,   /* carrying, walking to a stockpile tile with room */
    HAUL_WAITING,    /* carrying, every stockpile tile full, loitering */
    HAUL_TO_SITE,    /* carrying camp material, walking to the blueprint */
    HAUL_FETCH_FIRE, /* empty-handed, walking to wood for the loose fire */
    HAUL_TO_FIRE     /* carrying wood, walking to the loose fire to feed it */
};

/* WHERE A COLONIST'S HOURS GO, for measurement only (sim_t.ptime). Read in
 * the order step_pawn dispatches: the water and the bell first, then the
 * needs, then the work in hand, then nothing to do. */
enum {
    PTIME_DANGER = 0,  /* fleeing, recalled by the bell, or heading home */
    PTIME_NEED,        /* on a need errand: eating, warming, sleeping, walking to it */
    PTIME_HAUL,        /* carrying: a haul or supply job, or a load with no job */
    PTIME_WALK,        /* walking to the work in hand */
    PTIME_WORK,        /* standing at the work in hand */
    PTIME_IDLE,        /* no job, no errand, nothing to carry */
    PTIME_COUNT
};

/* WHERE A COLONIST IS IN AN EXPLORE ORDER.
 *
 * AN ENUM RATHER THAN MORE FLAGS, following `haul_state` directly: these are
 * states a pawn is IN, exactly one at a time, and two booleans would permit
 * "out and returning" to be true together.
 *
 * THE SEQUENCE IS THE SPECIFICATION: explore; ride the rising water; flee by
 * instinct; reach safe ground; wait; then decide, from what the tide is doing,
 * whether to continue fleeing or resume exploring.
 *
 * `EXPLORE_WAITING` IS THE "wait" AND IT IS THE PIECE THAT STOPS THE YO-YO. A
 * pawn whose flight has ended stands on ground that is dry NOW -- `flee_step`
 * clears `fleeing` at depth 0, which is not the never-covered ground --
 * so resuming immediately walks it back toward the water that just moved it.
 * It waits, and asks the tide. */
enum {
    EXPLORE_NONE = 0,  /* no order, or the order is finished */
    EXPLORE_OUT,       /* under orders, walking toward unseen ground */
    EXPLORE_WAITING,   /* flight over, standing dry, asking the tide */
    EXPLORE_HOME,      /* nothing left to walk toward; returning to the leader */
    /* FINISHED THIS ORDER. A TERMINAL STATE, AND IT EXISTS BECAUSE WITHOUT IT
     * THE ORDER CANNOT END: a pawn returning to `EXPLORE_NONE` on arrival is
     * indistinguishable from one that never had the order, so the next idle
     * repick sends it straight back out and it walks home forever. Cleared
     * only when the order is issued again. */
    EXPLORE_DONE
};

typedef struct {
    int32_t  tile;
    uint8_t  alive;
    uint8_t  work;
    uint16_t roles;      /* bitmask. Gates which jobs this pawn will take; 0 takes any */
    uint8_t  had_job;    /* for EV_FIRST_JOB -- cheap biography, recorded once */
    uint8_t  move_wait;  /* ticks until the next step; see SIM_MOVE_TICKS */
    uint16_t jobs_done;  /* for EV_MILESTONE */
    /* Ore yielded since this pawn's last EV_MILESTONE, and reset by it. This is
     * the NUMERATOR the record has never carried: MILESTONE counts attempts
     * supplied by the player's designation, and on its own that is a readout of
     * how much was designated. Pairing a fixed attempt count with the
     * quality drawn over it is what turns the axis from "how much work existed"
     * into "how well this pawn did it".
     *
     * Bounded by SIM_MILESTONE_EVERY x SIM_VEIN_STONE = 10 x 3 = 30, so it
     * cannot approach int16_t's range in `magnitude`. */
    uint16_t grade_sum;
    /* Ticks until this pawn picks somewhere new to be. Counts down on every
     * tick the pawn is jobless, INCLUDING ticks spent walking, so the period is
     * SIM_IDLE_REPICK end to end rather than that plus the walk. */
    uint16_t idle_wait;
    uint8_t  carry;       /* ore in hand, 0..SIM_HAUL_CAP */
    uint8_t  haul_state;  /* HAUL_NONE / HAUL_TO_STOCK / HAUL_WAITING */
    /* EXPLORE_NONE / EXPLORE_OUT / EXPLORE_WAITING / EXPLORE_HOME.
     * NOT PERSISTED, and that is a filed gap rather than an oversight -- see
     * `save.h`'s waiting colony block and the provisional queue. */
    uint8_t  explore_state;
    /* Consecutive ticks submerged (depth >= SIM_WATER_BLOCK_DEPTH), reset
     * on any shallower tick; death at SIM_DROWN_TICKS. HASHED --
     * it decides when `alive` flips, and an unhashed divergence here would
     * surface only at the death, as a mystery in downstream state
     * (same as carry). */
    uint16_t drown;
    /* RETREAT BY INSTINCT. `seen_depth` is the water depth
     * at this pawn's feet as of its last step's end -- the whole of what
     * the pawn may observe, by design: it reads the water
     * at its own feet, never the tide's phase. A tick where the CURRENT
     * depth exceeds it without the pawn having moved is water RISING on
     * this pawn, and standing-depth rising water is what it retreats from;
     * water it walked into itself was recorded at the step and triggers
     * nothing, which is the ebb half of depth-plus-direction. `fleeing`
     * holds the retreat until dry ground clears it. Both HASHED: they
     * decide movement and job release, and an unhashed divergence would
     * surface downstream as a mystery in position. */
    uint8_t  seen_depth;
    /* WHERE THIS PAWN STOOD WHEN THIS TICK BEGAN, written
     * BEFORE `step_pawn` so a reader later in the same tick can answer
     * "did it MOVE here or did the water COME here" at any later site.
     *
     * IT IS NOT `prev_tile` AND THE NAME COLLISION WAS NEARLY MADE.
     * `pawn_t` ALREADY HAS `prev_tile`, written by `pawn_move_to` and meaning
     * *the tile a MOVE came from* -- it is the renderer's interpolation
     * anchor and it is STALE between moves, so it cannot answer "did this
     * pawn move THIS TICK". A second field with the same name and a different
     * meaning is the parallel-copy defect this project keeps filing; this one
     * is named for what it holds. NOT HASHED. */
    int32_t  stood_tile;
    /* THE LAST TILE THE IDLE FOLD CHOSE FOR THIS PAWN, and whether it
     * was a frontier pick. Instrumentation: neither is in `sim_hash`'s field
     * list and neither is written to a save. */
    int32_t  idle_dst;
    uint8_t  idle_dst_frontier;
    /* WHAT THIS PAWN WAS DOING AT THE TOP OF ITS OWN `step_pawn`,
     * BEFORE the drowning pre-empt could clear it. 0 idle, 1 working,
     * 2 moving.
     *
     * IT EXISTS BECAUSE THE OBVIOUS SITE IS FORCED. The submersion sweep runs
     * after every pawn has moved, so `escape_step` has already done
     * `release_job(); path.len = 0; work = 0` -- a split read there says
     * "idle" for every drowning pawn always, whatever it was doing. */
    uint8_t  pre_state;
    /* AND WHICH JOB, stashed at the same moment for the same reason.
     * `JOB_KIND_MINE` is the player's designation; `JOB_KIND_HAUL` is created
     * on demand. 255 when the pawn held no job. */
    uint8_t  pre_job_kind;
    /* AND WHETHER IT HAD A PATH, stashed at the same instant. Read at
     * the drowning, where `escape_step` has already cleared the real one. */
    uint8_t  pre_walking;
    uint8_t  fleeing;
    /* PRESENTATION ONLY (movement smoothing). WHERE THE PAWN STEPPED
     * FROM, and how long the step it is currently serving was given.
     *
     * THE SIMULATION NEVER READS EITHER. They exist so the RENDERER can draw a
     * pawn sliding into the tile it has already logically entered --
     * `advance_along_path` writes `tile` and `move_wait` in the same breath, so
     * the tile it came FROM is not otherwise recoverable, and neither is the
     * span, which is 5 ticks on dry ground and 5 x SIM_WATER_MOVE_MULT in
     * standing water.
     *
     * NOT IN `sim_hash` AND NOT IN THE SAVE, both deliberately and both worth
     * saying because a successor will reasonably assume otherwise:
     *   - NOT HASHED, because nothing in the simulation consumes them, so they
     *     cannot cause a divergence and hashing them would move a baseline
     *     several checks are recorded against for no coverage.
     *   - NOT SAVED. `SAVE_PAWN_BYTES` stays 27 and the schema does not move.
     *     A loaded pawn starts its next slide from wherever it stands, which
     *     costs one step of smoothing once, and the alternative is a schema
     *     bump to persist a drawing hint. */
    int32_t  prev_tile;
    uint8_t  move_span;
    /* WHICH FOOT. Flips on every step taken, so the walk cycle is
     * LOCKED TO THE STEP RATE by construction rather than by arithmetic: a
     * wading pawn's legs alternate slowly because its STEPS are slow.
     *
     * That is why this is a flip rather than a frame chosen from
     * `move_wait`/`move_span`. A ratio would cycle within a single step, and a
     * fixed divisor would be worse still -- legs running at dry-land speed
     * while the body wades, which is the same trap one layer down.
     * Presentation only, like the two above: unhashed, unsaved. */
    uint8_t  walk_phase;
    /* TICKS OF SLIDE LEFT: set to the step's cost when a step is taken and
     * drained every tick whatever the pawn does next. The renderer slides by
     * this, not `move_wait`, which freezes when a path ends (an arrived pawn
     * keeps its last wait until it walks again) and so drew every idle pawn
     * one tile back along its last step -- a stranger in front of the leader
     * who was really a tile further on. Unhashed, unsaved. */
    uint8_t  slide_left;
    /* FIRST TIDE. `joined` is 0 for a STRANGER: never given work, not held by
     * the bell, not in explore, not revealing fog; it keeps the instinct to
     * flee water and otherwise mills about `wake_tile`. The leader is joined.
     * Saved. */
    uint8_t  joined;
    uint8_t  carry_kind;  /* ITEM_* in hand; meaningful while carry > 0 */
    uint8_t  cut_off;     /* SEV_CUT_OFF told; cleared on dry ground */
    uint8_t  high_ground; /* SEV_HIGH_GROUND told for this ring of the bell */
    uint8_t  full_told;   /* SEV_STOCKPILE_FULL told for this wait */
    uint8_t  found;       /* a stranger someone joined has seen; SEV_FOUND_STRANGER told */
    int32_t  wake_tile;   /* where this pawn woke */
    uint32_t water_told;  /* tick of the last SEV_WATER_AT_FEET, 0 = never */
    uint8_t  home_told;   /* SEV_WAY_HOME_CLOSING told on this rising tide */
    uint8_t  homeward;    /* SIM_HOMEWARD_*: what it does on that news; cleared at the turn */
    /* The lowest band its walk home may end on: the band it was warned on
     * plus SIM_SAFE_MARGIN, so the ground it shouted from is never home.
     * 0 = no floor. Set with home_told, cleared with it. Saved and hashed. */
    uint8_t  home_floor;
    /* THE NEEDS. All saved (schema 16) and hashed. */
    uint16_t need[NEED_COUNT];   /* 0 empty .. SIM_NEED_MAX full */
    uint16_t need_empty;  /* ticks some need has stood at 0; its need_death_ticks kills */
    uint8_t  need_act;    /* NEED_ACT_*: eating, warming or sleeping, or on the way */
    uint8_t  need_told;   /* bit per need: said it is low; bits 4-5: which emptied first, +1 */
    uint16_t need_timer;  /* into the act: ticks of this mouthful; idle: ticks before looking again */
    int32_t  need_tile;   /* where the act happens (-1 none) */
    uint8_t  need_cooked; /* the meal is at a lit hearth */
    /* A STRANGER'S OWN FIRE: where it burns (-1 none) and its
     * ticks of fire. Only strangers light one; the rally hands it to the
     * colony or puts it out. Saved (reserved bytes, no schema move) and hashed. */
    int32_t  sfire_tile;
    uint16_t sfire_fuel;
    /* FIRESIDE_*: the unit of evening work in hand, its ticks in
     * `work`. And how it slept tonight and last night (SLEPT_*).
     * Saved (one reserved byte, no schema move) and hashed. */
    uint8_t  fside;
    uint8_t  slept_now;
    uint8_t  slept_last;
    /* HOW MUCH OF A BELIEVED SENTENCE IS LEFT, SIM_BELIEF_FULL..0.
     * Meaningful only for the four believers (`sim_origin_believes`);
     * finding the dead wears it down a step at a time, and nothing else
     * moves it. Saved (schema 26). Not hashed yet: nothing reads it. */
    uint8_t  belief;
    /* PRAC_TOLD_*: the fire's one word for the top step of practice. The
     * counts are `sim_t.prac`, kept out of here so a pawn stays too small to
     * hold a memory list. Saved (schema 27) and hashed. */
    uint8_t  prac_told;
    /* THE TICK THIS PERSON JOINED THE COLONY; 0 for a founder. Meaningful only
     * while `joined`. Succession reads it (longest in the colony leads), and it
     * is the clock later tenure, age and the colony's assent can read. Saved
     * (schema 29). Not hashed: in a no-input run nobody rallies, so it is
     * constant, and it only decides who is steered, which is not hashed. */
    uint32_t joined_tick;
    /* HOW THIS PERSON CAME: 0 the founding drop, else a SIM_ARRIVE_* kind in
     * the low bits and SIM_ARRIVE_LEARNED once the colony knows of them. The
     * chronicle holds an arrival's records back until that bit is set. Saved
     * (schema 31). Not hashed: only the chronicle reads it. */
    uint8_t  arrived;
    ent_id_t id;         /* GLOBAL, never reused */
    int16_t  job;
    int      step;
    path_t   path;
} pawn_t;

/* WHETHER A PAWN TAKES A JOB OF THIS KIND. A colonist with NO role is
 * a general hand and takes any designated job in the queue. Giving it roles
 * narrows it to their work. There are no skills: this is the whole of the gate. */
int sim_pawn_takes(const pawn_t *pw, int kind);
/* The job kinds a set of roles takes, a bit per JOB_KIND_; zero roles is all. */
uint16_t sim_role_kinds(uint16_t roles);
/* Every role at once, which takes the same work as none. */
uint16_t sim_roles_all(void);
/* The role that takes `kind`, as its bit in `pawn_t.roles`; 0 if none does. */
uint16_t sim_role_of(int kind);

/* THE GRADE OF A COMPLETED DIG. Ordered worst to best; the order is load
 * bearing, because the weight and yield tables in sim.c are indexed by it. */
enum {
    GRADE_BARREN = 0,
    GRADE_POOR,
    GRADE_ORDINARY,
    GRADE_RICH,
    GRADE_EXCEPTIONAL,
    GRADE_COUNT
};

/* ONE PIECE OF WRECKAGE THE SEA LEFT (wreck.c). State: 0 an empty slot, else
 * SIM_WRECK_LYING or SIM_WRECK_FOUND. `mark` is the piece's own number, from
 * which a later build can derive the name on a tag or the stencilled word. */
#define SIM_WRECK_MAX   16
typedef struct {
    int32_t  tile;
    uint32_t land_tick;
    uint32_t found_tick;
    uint16_t mark;
    uint8_t  kind;     /* SIM_WRECK_* */
    uint8_t  source;   /* SIM_WRECK_SRC_* */
    uint8_t  state;
} sim_wreck_piece_t;

/* Counters are the determinism observables. A determinism run where `contention` is
 * zero has not tested arbitration at all -- no two pawns ever wanted the same
 * job, so the tie-break that is most likely to diverge never executed. Same
 * for `blocked` and the unreachable path, and `path_overflow` and the cap. */
typedef struct {
    pawn_t   pawn[SIM_MAX_PAWNS];
    job_t    job[SIM_MAX_JOBS];
    uint32_t tick;
    uint32_t contention;
    uint32_t blocked;
    uint32_t path_overflow;
    uint32_t mined;
    uint32_t reopened;
    /* Pawns drowned. DIAGNOSTIC, DELIBERATELY UNHASHED -- the mine
     * log's precedent: it is derivable (pawn_n minus the living count), and
     * the hashed truth is `alive` itself plus every effect of a death (job
     * fields, world->ore). the cross-platform observable reads this through
     * the harness print; hashing a derived counter beside its sources would
     * add nothing the split does not already show. */
    uint32_t deaths;
    /* Retreat triggers. DIAGNOSTIC, UNHASHED, deaths' precedent:
     * the hashed truth is fleeing/seen_depth and every effect of a
     * retreat. The observable for the mechanism -- a run where this
     * is zero never exercised retreat, and every other number would look
     * the same. */
    uint32_t retreats;
    /* FALLS IN THE DARK. DIAGNOSTIC, UNHASHED, `retreats`' precedent
     * exactly: the hashed truth is the warmth and the wait the slip costs.
     * It exists because the fourth night hazard is a DESIGN CHOICE and the way
     * to hold a design choice honest is to be able to count it -- a run where
     * this is zero never exercised night's footing at all, and the tuning
     * question "is the mitigation worth taking" cannot be asked without it. */
    uint32_t night_slips;
    /* THE TRIGGER CONDITION, COUNTED WHERE IT IS EVALUATED,
     * SEPARATELY FROM THE RETREAT IT CAUSES.
     *
     * `retreats` reading zero has TWO causes and they need different fixes:
     * the water never rose under a standing pawn, or it did and no retreat
     * followed. **A counter that reads zero is indistinguishable from a
     * counter that is not wired**, and three probes built OUTSIDE the
     * simulation to answer this gave false readings in one day -- one against
     * a stale binary, one missing `tide_init`, one adding init the real
     * harness does not do. `sim_recall_holds` is the precedent: an instrument
     * ASKS the simulation rather than reimplementing its rule.
     *
     * IT COUNTS `depth != 0 && depth > seen_depth` WITHOUT THE `fleeing`
     * GUARD, so a pawn already fleeing still registers the condition. The gap
     * between this and `retreats` is exactly the pawns the guard suppressed.
     * NOT HASHED -- `sim_hash` enumerates its fields and this is not among
     * them, so it is instrumentation and cannot move a determinism baseline. */
    uint32_t rose_at_feet;
    /* HOW PAWNS ENTER LETHAL WATER, COUNTED AT THE TICK THE
     * DROWN COUNTER STARTS.
     *
     * DROWNING AND BEING-CAUGHT ARE DIFFERENT EVENTS AND WERE READ AS ONE.
     * Measured: at seeds 99 and 7 a pawn DROWNS while `rose_at_feet` is zero
     * for the whole run -- nobody is ever caught by rising water and somebody
     * still dies. The retreat instinct fires only when the TIDE deepens a tile
     * under a STANDING pawn; a pawn that walks into deep water trips nothing,
     * by design and correctly, because it chose to go there.
     *
     * So these two say whether the safety system addresses the actual hazard.
     * NEITHER IS HASHED. */
    uint32_t drown_start_walked;   /* moved onto the tile that began drowning */
    uint32_t drown_start_still;    /* stood while that tile became lethal */
    /* THE DEPTH AT WHICH WATER FIRST TOUCHED THE TILE A
     * PAWN WAS STANDING ON. Nothing recorded it before these two.
     *
     * THE OPEN QUESTION IS WHETHER WATER CAN ARRIVE AT LETHAL DEPTH WITH NO SHALLOW
     * PHASE, AND SAID THE EXISTING BRACKET COULD ANSWER IT. IT CANNOT.
     * `rose_at_feet` sits BELOW the drowning pre-empt, which returns at depth
     * >= `SIM_WATER_BLOCK_DEPTH` -- so it can only ever increment at depth
     * EXACTLY 1. `rose_at_feet == 0` is therefore produced identically by "no
     * water ever arrived under a standing pawn" and by "it arrived over their
     * heads every time".
     *
     * THE MECHANISM THE BRACKET IS FOR, DERIVED FROM THE CODE AND NOT YET
     * OBSERVED IN TERRAIN: the waterline is a strict staircase -- `++` only,
     * and only when no front is in flight (`tide.c`) -- so any
     * tile CONNECTED to open water necessarily passes through depth 1. But
     * `tide_water_can_enter` refuses `band >= waterline` (`tide.c:39`) and the
     * fill spreads only through enterable neighbours, so a low pocket behind
     * higher ground stays DRY however high the water outside rises. When the
     * waterline finally clears its rim, that tile's depth becomes rim minus
     * floor in one step.
     *
     * SO A 1 MEANS A SHALLOW PHASE EXISTED AND AN INSTINCT COULD FIRE. A 2 OR
     * MORE MEANS IT COULD NOT, AND NO ORDERING OF THE DEPTH AND RETREAT RULES REPAIRS
     * IT -- the hazard has no gradual half to react to.
     *
     * WHETHER THAT IS A DEFECT IS NOT ASKED HERE. A tide
     * that arrives suddenly may be the world this game wants.
     *
     * NEITHER IS HASHED, on the same terms as the three counters above. */
    uint32_t first_wet_shallow;    /* arrived at depth 1 -- a shallow phase */
    uint32_t first_wet_sealed;     /* arrived at depth >= 2 -- none */
    /* WHAT THE PAWN WAS DOING WHEN THE WATER TOOK IT, split at the
     * same site and tick as `drown_start_still`.
     *
     * IT DECIDES WHETHER A RULE ABOUT WORK WOULD BE ENOUGH. If they are
     * labouring, "do not work in standing water" reaches them. If they are
     * idle or drifting, only a rule about LINGERING does -- and the idle fold
     * sends pawns toward the frontier, which is where the water is.
     *
     * THREE STATES AND NOT TWO, because "moving" and "standing still" are
     * different problems: a pawn crossing a wet tile is exposed for a step,
     * one loitering on it is exposed until something moves it.
     * NOT HASHED, on the same terms as the counters above. */
    uint32_t drown_still_working;  /* held a job that tick */
    uint32_t drown_still_moving;   /* no job, but a path underway */
    uint32_t drown_still_idle;     /* no job and no path */
    /* DID THE IDLE FOLD SEND THEM THERE, AND WAS THE PICK A FRONTIER
     * TILE? A TWO-POINT CORRELATION, RECORDED AT THE PICK AND READ AT THE
     * DROWNING, because a one-point version cannot work.
     *
     * THE ONE-POINT VERSION WAS BUILT AND REMOVED. Testing
     * `world_is_frontier` AT the drowning is vacuous: its first clause is
     * `world_is_walkable` (`world.h`), walkability is false at depth >=
     * `WORLD_WATER_BLOCKS_AT` = 2, and a drowning starts at depth >= 2. The
     * counter read zero at eight seeds and could not have read anything else.
     *
     * SO THE FRONTIER QUESTION IS ASKED WHERE THE FOLD ANSWERS IT -- at the
     * pick -- and carried on the pawn to the drowning. By drowning time the
     * tile has changed state, which is the whole point.
     *
     * AND THE MECHANISM IS IN `world.h`'s OWN WORDS: the frontier
     * excludes `K_SEA` because walkability does, AND DEPTH-1 STANDING WATER IS
     * WALKABLE. So a frontier destination can be a tile a pawn stands
     * chest-deep in. That is what this tests. NOT HASHED. */
    uint32_t drown_at_idle_dst;    /* drowned on the tile the fold last sent it to */
    uint32_t drown_at_frontier_dst;/* and that pick was a frontier tile */
    /* THE POSITIVE CONTROL FOR THE TWO ABOVE, AND IT IS NOT OPTIONAL.
     * A zero in `drown_at_idle_dst` is unreadable without it: "the fold never
     * sent them where they died" and "the field is empty at drowning time"
     * are the same number. This counts drownings where a pick was RECORDED at
     * all. If it reads zero, the instrument never fired and the zeros above
     * mean nothing -- which is the vacuity that killed the first version of
     * this measurement an hour earlier. */
    uint32_t drown_dst_known;      /* idle_dst was populated at the drowning */
    /* WHAT THEY WERE DOING WHEN THE WATER TOOK THEM, read from
     * `pre_state` so the pre-empt cannot have cleared it -- AND THE POPULATION
     * IT MUST BE COMPARED AGAINST.
     *
     * THE SUBSET ALONE IS UNREADABLE AND THAT IS THE LESSON THIS PAIR CARRIES.
     * "No drowning pawn was working" means nothing without "and N% of all
     * pawn-ticks are working". If the population is also zero, the classifier
     * is broken; if the population is high and the subset is zero, that is a
     * real signal. THE CONTROL IS THE DENOMINATOR, and the first version of
     * this measurement had none -- a control was attached to the column that
     * was already distrusted and not to the one that was believed. */
    uint32_t drown_pre_working;
    uint32_t drown_pre_moving;
    uint32_t drown_pre_idle;
    uint32_t tick_working;         /* population: pawn-ticks holding a job */
    uint32_t tick_moving;          /* population: pawn-ticks with a path, no job */
    uint32_t tick_idle;            /* population: neither */
    /* WHICH JOB THE DROWNED WORKERS HELD, AND THE POPULATION SPLIT IT
     * MUST BE READ AGAINST. The counts alone cannot separate "mining is
     * dangerous" from "most jobs are mining jobs". */
    uint32_t drown_pre_mine;
    uint32_t drown_pre_haul;
    uint32_t tick_mine;            /* population: pawn-ticks on a mine job */
    uint32_t tick_haul;            /* population: pawn-ticks on a haul job */
    /* COLUMN 1 -- DURATION. Does a job hold a pawn STILL, or is a
     * working pawn simply exposed while it walks? `pre_state == 1` conflates
     * them, because the classifier tests `job >= 0` before it looks at the
     * path, so a hauler crossing the map counts as working. */
    uint32_t drown_work_still;     /* held a job and had no path */
    uint32_t drown_work_walk;      /* held a job and was walking to it */
    uint32_t tick_work_still;      /* population of the same */
    uint32_t tick_work_walk;
    /* COLUMN 2 -- SITE. Are JOBS in ground the tide reaches, more than
     * pawns generally are?
     *
     * IT DOES NOT LOOK AT DROWNING TILES. Those are underwater by definition
     * and comparing them to anything proves nothing -- the vacuity shape that
     * has already cost this probe two columns. The comparison is every
     * job-tick's SITE against every pawn-tick's OWN POSITION, both counted as
     * "below the tide ceiling", so the two fractions are directly comparable.
     *
     * IF JOB SITES SIT LOWER, work is in tidal ground and that is worldgen and
     * job assignment. IF THE TWO MATCH, the site hypothesis is dead and
     * duration carries the whole 2.4x. */
    uint32_t tick_job_low;         /* job-ticks whose SITE is below the ceiling */
    uint32_t tick_pawn_low;        /* pawn-ticks whose OWN tile is below it */
    uint32_t tick_pawn_any;        /* every pawn-tick -- the denominator */
    /* HOW OFTEN A COLONIST DECLINED TO STOP IN STANDING WATER.
     *
     * THE RULE: a colonist may cross standing water but not stop in it, to
     * work or to idle. THIS COUNTS THE DECLINING, not the drownings -- the
     * measurement behind the rule says it reaches
     * FOUR of twenty-nine lethal episodes, because the other twenty-five were
     * pawns in transit and a crossing is allowed.
     *
     * IT IS NOT THE FIX FOR THE DROWNINGS AND THE RECORD MUST NOT IMPLY IT IS.
     * It exists because a colonist standing about in chest-deep water is
     * wrong on its face, and no measurement is needed to say so.
     *
     * `linger_evict_working` COUNTS EVICTIONS OF A PAWN THAT HELD A JOB, AND
     * IT IS NOT THE LOOP WATCH -- an earlier name said `reevict` and that was
     * a lie about what it measures. It does not track the SAME pawn being
     * evicted twice. A working pawn evicted from a wet
     * job site leaves the JOB behind; `assign_jobs` reassigns it, the pawn
     * walks back, and the rule evicts it again. That is the yo-yo
     * the explore rule must avoid. NOT HASHED. */
    uint32_t linger_evictions;
    uint32_t linger_evict_working;       /* the same pawn evicted again within a cycle */
    /* THE BELL'S INSTRUMENTS .
     *
     * `recall_interrupts` counts a recalled pawn being taken by instinct --
     * the fixed precedence. ITS HONEST CASE AGAINST NAMED OSCILLATION AS AN
     * ACCEPTED OUTCOME: a pawn between a rising front and a distant refuge can
     * flee, resume, flee again and never arrive, which LOOKS BROKEN while
     * actually being a pawn genuinely trapped. The record says that is the
     * design working -- so the count exists to make it VISIBLE rather than
     * leaving it hidden inside a death figure where the survival measurement could
     * not report it.
     *
     * `recall_arrivals` counts pawns reaching a recall target. The pair is the
     * discriminator: arrivals without interrupts is a clean recall, interrupts
     * climbing with no arrivals is the oscillation case. */
    uint32_t recall_interrupts;

    /* THE COLONY'S EXPLORE ORDER AND WHAT IT DID.
     *
     * `explore` IS THE ORDER ITSELF -- set by the colony menu's EXPLORE, clear
     * by nothing yet. IT IS NOT PERSISTED: the save's colony block is a seam
     * that exists and is unfilled (`save.h`), taking it is a schema-9
     * bump, and a widening is a decision of its own. THE BELL PERSISTS AND
     * THIS DOES NOT -- filed, not discovered.
     *
     * `explore_ends` IS THE ABSENT OBSERVABLE AND IT IS WHY IT EXISTS. A run
     * where the order ENDED and the pawn is not yet home is indistinguishable
     * from a run where it never ended, unless the ending is counted WHEN IT
     * HAPPENS. Arrivals alone cannot tell those apart. */
    uint8_t  explore;
    /* DID THE CLAIM TERM CHANGE ANY CHOICE, AND OVER HOW MANY.
     * `fold_decisions` is the DENOMINATOR and exists because a firing count
     * without one cannot separate "the term is inert" from "it fires constantly
     * and does not matter" -- one firing in 512 and 400 in 512 are opposite
     * findings and both clear a bare `> 0`.
     *
     * NOT HASHED. They are instrument counters, not world state, and folding
     * them would make an observation look like divergence. */
    uint32_t fold_decisions;
    uint32_t fold_claim_changed;
    uint32_t explore_ends;      /* orders that ran out of frontier to walk to */
    uint32_t explore_homes;     /* pawns that reached the leader afterwards */
    uint32_t explore_waits;     /* flights that ended under an explore order */
    uint32_t explore_resumes;   /* waits released by the tide turning */
    uint32_t recall_arrivals;
    /* THE THIRD STATE, and the discriminator was incomplete without it.
     * A recalled pawn can also stop moving because
     * the NEXT TILE on its route has gone deep -- `advance_along_path` clears
     * the path and the pawn stands dry with `fleeing` never set, so neither
     * counter above sees it.
     *
     * Uninstrumented it returns zero arrivals and zero interrupts, which reads
     * identically to "the bell did nothing" -- and on a flooding map it is the
     * state most naturally produced, needing only water on the route rather
     * than water underfoot.
     *
     * THE THREE SEPARATE CLEANLY: arrivals with little else is a clean recall;
     * interrupts climbing without arrivals is the ACCEPTED oscillation;
     * INVALIDATIONS climbing without arrivals is pawns re-planning into rising
     * water -- a different cause, and NOT an accepted outcome.
     *
     * It is the known A* gap arriving inside a feature rather than as a new
     * defect: routes treat shallow water as dry, with its
     * trigger stated as path time reappearing in the profile. THIS IS AN
     * EARLIER TRIGGER FOR THE SAME GAP -- it degrades the bell before it
     * degrades the frame. INSTRUMENTED, NOT REPAIRED: repairing it here would
     * be tuning the game against the survival output. */
    uint32_t recall_invalidations;
    /* HOW OFTEN A RECALLED, NON-FLEEING PAWN WITH A LIVE TARGET
     * FACED DEEP WATER ON ITS NEXT STEP.
     *
     * THE SECOND PRECONDITION, AND THE FIRST ONE WAS NECESSARY AND NOT
     * SUFFICIENT. `scenario_bell_t.corridor_depth_max` proves THE WATER was
     * deep enough to refuse a step; it proves nothing about whether any pawn
     * ever tried to walk into it in the state that counts. Retreat and refusal
     * are DIFFERENT STATES -- retreat is depth rising at a pawn's own feet and
     * goes through `escape_step`, which never reaches the counting site.
     *
     * ZERO ATTEMPTS AND ZERO INVALIDATIONS IS A SCENARIO THAT NEVER POSED THE
     * CASE. N ATTEMPTS AND ZERO INVALIDATIONS IS THE MECHANISM FAILING. The
     * absence assertion cannot tell them apart and this can. */
    uint32_t recall_deep_attempts;
    /* Per-grade completion counts. `mined` alone cannot distinguish a run of
     * many ordinary digs from a run of few rich ones, so the total is not an
     * observable for the roll -- this is, and it is in sim_hash for
     * the same reason: two runs can reach an identical `mined` through
     * different draws. */
    uint32_t grade_hist[GRADE_COUNT];
    /* Idle relocations actually chosen. An observable for the supplier,
     * for the same reason `contention` is one for arbitration: a run where
     * this is zero has not exercised idle movement at all, and every other
     * number here would look exactly the same. */
    /* Times a drop hit WORLD_ORE_MAX and was clamped. An observable: the
     * clamp is correct behaviour and a run where it fires is a run where a
     * pile stopped growing, which nothing else would show. Zero in every run
     * measured so far -- the largest pile is 7 against a ceiling of 255. */
    /* Ore resting in stockpiles. SEPARATE FROM `mined`, which keeps its meaning
     * -- ore extracted, counted at the dig site. Changing what a
     * displayed number means is the day's recurring defect: EV_MILESTONE read
     * "CUT THEIR 20TH STONE" about a pawn on its 40th dig because a magnitude
     * changed underneath a sentence. `mined` is also in sim_hash. */
    /* THE HAULING OBSERVABLE: pickups divided by deposits IS piles-per-trip. It was
     * 1.0 on the device and nobody could see that from any other number --
     * throughput alone is confounded by walking distance. */
    uint32_t haul_pickups;
    uint32_t haul_deposits;
    uint32_t carried_home;   /* loads a digger took off the flats itself */
    uint32_t stockpiled;
    uint32_t ore_saturated;
    uint32_t idle_picks;
    /* Times a job assignment landed on a pawn mid-walk and threw the walk
     * away. The observable for "disposition fills gaps and never overrides"
     *: reading assign_jobs() shows it clears `path.len`, but a count
     * from a real run shows the case is REACHED. Zero here would mean the
     * guarantee had never been tested, which is the same shape. */
    uint32_t idle_walks_dropped;
    /* THE WOOD LEDGER -- measurement only, NOT saved and NOT in sim_hash, like
     * the mining log below. A playtest found the hearth and the camp competing
     * for the same trees (NEED_MATERIAL fired 107-403 times a run, always
     * wood) and no number said where the wood actually went. These four say
     * it: what came out of the trees, what the fire ate, and what reached the
     * blueprint and the hearth. Every one is derived from state the hash
     * already covers, so counting it cannot move the hash. */
    uint32_t wood_cut;         /* wood felled, leader and colonists alike */
    uint32_t wood_drift;       /* wood the sea left at the strandline */
    uint32_t wood_to_camp;     /* wood delivered into the blueprint */
    uint32_t wood_to_hearth;   /* wood delivered onto the standing fire */
    uint32_t hearth_burnt;     /* ticks of fire burnt, hot or banked */
    /* WHAT STRANGERS DID ON THEIR OWN, for the instruments. Derived
     * from hashed state; unhashed and unsaved. */
    uint32_t stranger_fires;   /* fires a stranger lit */
    uint32_t stranger_fells;   /* trees a stranger felled */
    uint32_t stranger_forages; /* beds a stranger raked or gathered */
    uint32_t stranger_drinks;  /* draughts a stranger took */
    uint32_t stranger_meals;   /* mouthfuls a stranger ate */
    uint32_t bodies_found;     /* strangers found dead by a colonist */
    /* THE COLONISTS' DAY -- measurement only, unsaved and unhashed, for the
     * same reason as the ledger above. A playtest found three-person colonies
     * that never left the blueprint, and no number said whether their hours
     * went into the work, the walk or their own stomachs. One tick of every
     * living, joined, non-leader pawn lands in exactly one of these, in the
     * order step_pawn itself dispatches them. The leader is left out: his
     * time is the player's, not the colony's labour. */
    uint32_t ptime[PTIME_COUNT];
    /* WAS THE COLONY WRONG ABOUT SAFE GROUND? Measurement only,
     * unsaved and unhashed, on the ledger's terms: every field is derived
     * from state the hash already covers.
     *   `safe_wrong`  the water reached a joined pawn standing on ground the
     *                 colony BELIEVED the spring tides never reach. This is
     *                 the number the safe-ground rule is judged by -- "does a colony ever
     *                 shelter on ground that floods" -- and it is counted
     *                 where the water arrives rather than inferred later.
     *   `mark_beaten` watched highs that beat the mark: the other half of the
     *                 question, whether it LEARNS from it. */
    uint32_t safe_wrong;
    uint32_t mark_beaten;
    /* MINING LOG -- measurement only, and NOT in sim_hash. Every field here is
     * derived from state the hash already covers (pawn tile, world kind, the
     * grade draw), so hashing it would add no independent information and
     * would move the published hash for an observation. Saturation is
     * reported rather than silently truncated. */
    uint16_t mine_stand[SIM_MINE_LOG];  /* the tile the pawn stood on */
    uint16_t mine_tile[SIM_MINE_LOG];   /* the tile it dug */
    uint8_t  mine_pawn[SIM_MINE_LOG];
    uint8_t  mine_yield[SIM_MINE_LOG];  /* stone from stone_yield() */
    /* WHEN, added for the dig-timing check. The other four columns say what was
     * dug and by whom and none of them says when, so "digs completed while
     * the waterline was moving" could not be counted at all.
     *
     * DELIBERATELY NOT HASHED, like the four beside it. sim_hash enumerates
     * its fields rather than folding the struct, so adding this cannot move
     * the hash and no check-device re-run is owed. The cost of that choice,
     * stated because it is real: a field the determinism check does not cover
     * is a field it cannot protect. That check is a host-side question about
     * whether the game does a thing, not about whether two platforms agree
     * that it did -- that is the hash check's job. IF A LATER CHECK EVER
     * COMPARES DIG TIMING ACROSS PLATFORMS, hashing this owes a device run
     * and is a decision to take then, not one to inherit from here. */
    uint32_t mine_tick[SIM_MINE_LOG];   /* sim->tick when the dig completed */
    uint32_t mine_n;
    uint32_t mine_dropped;              /* completions past SIM_MINE_LOG */
    /* The simulation's own RNG stream, distinct from worldgen's. Advanced
     * once per completed mining job and nowhere else. */
    rng_t    grade_rng;
    /* THE IDLE DESTINATION RNG STREAM IS GONE. The fold
     * replaced the uniform draw, so nothing advances it. Removed in the SAME
     * change rather than left seeded and unread: state that has
     * stopped being updated looks exactly like state, and a seeded rng_t
     * reads as a live stream to whoever meets it next. It was in neither
     * sim_hash nor the save, so removing it moves neither. */
    /* SCRATCH for the idle fold's destination set S. Rebuilt from the
     * world at every fold and read by nothing else -- NOT state, NOT saved,
     * NOT hashed.
     *
     * SIZED AT WORLD_CELLS SO IT CANNOT OVERFLOW, rather than capped at a
     * number somebody chose. The measured set is 12-69 and a cap of a few
     * hundred would never be hit -- and would be an authored number with a
     * silent truncation behind it, which is the pair of failures this project
     * keeps paying for. 18 KB of BSS: `sim_t` is `static` at both call sites
     * in main.c, so this is not the 512 KB arena and not the stack.
     *
     * uint16_t because WORLD_CELLS is 9216 and tile indices fit. */
    uint16_t    place[WORLD_CELLS];
    /* THE CLASS COLUMN. Parallel to `place`, same length, same order.
     *
     * IT TRAVELS AS A COLUMN ON S RATHER THAN AS A WORLD LOOKUP INSIDE THE
     * FOLD, and that keeps the set a pure value. The fold receives
     * `(memory, S)` and nothing else; if it had to ask the world whether a
     * member was frontier it would be reading the world, S would stop being a
     * value, and "pawn A's fold against pawn B's set" would stop being a
     * call with different arguments. */
    uint8_t     place_class[WORLD_CELLS];
    /* WHICH MEMBERS OF `S` ANOTHER PAWN IS ALREADY WALKING TO.
     * Rebuilt per deciding pawn, because the answer is "another pawn than THIS
     * one" and that differs for each. NOT hashed: it is derived from
     * `pawn[].idle_dst`, which is, so hashing it would fold the same fact
     * twice. */
    uint8_t     place_claim[WORLD_CELLS];
    int         place_n;
    /* S's TWO CLASSES, OVER THE RUN, RECORDED WHERE THE FOLD SEES THEM.
     *
     * The earlier recorded 12-69 was PLACES ONLY. With the frontier in S it must
     * be reported as TWO COUNTS from here on. The per-tick `places_*` series in
     * `scenario.c` kept its honest label and its meaning -- it still counts
     * places only -- so the mislabel that rule guards against did not happen.
     * THE OMISSION DID: the frontier had no series at all, and |S| is what the
     * fold iterates.
     *
     * AT THE CAPTURE, NOT PER TICK, and that is the better instrument rather
     * than the cheaper one. `sim_places_capture` already classifies every
     * member, so this is free; and it measures S AS THE FOLD ACTUALLY SAW IT
     * on the ticks a pawn idled, instead of an observer reconstructing what S
     * would have been on ticks nobody asked. A per-tick version would also
     * have cost WORLD_CELLS x up to five vis_seen calls every tick.
     *
     * IT IS WHAT FOLD_FRONTIER_BIAS's FALSIFIER TURNS ON -- too high and pawns
     * never leave the stores, too low and the map never opens -- and neither
     * half is readable from a number that omits one of the two classes. */
    uint32_t    s_places_min;
    uint32_t    s_places_max;
    uint32_t    s_frontier_min;
    uint32_t    s_frontier_max;
    uint32_t    s_frontier_sum;
    uint32_t    s_captures;
    /* THE EXPLORE PICKER'S OWN VIEW OF S, AND IT IS A SEPARATE PAIR
     * ON PURPOSE.
     *
     * The explore mechanism gives the order its own destination logic, so an
     * ordered colonist is answered by `explore_destination` and NEVER REACHES
     * `idle_destination` -- which is the only place `record_s_classes` runs.
     * The frontier is still captured and still scored; a different function
     * scores it.
     *
     * WHY NOT JUST CALL record_s_classes FROM THE PICKER. `s_captures` is
     * the denominator of `s_frontier_sum` and the two carry the earlier
     * series. Feeding a second, differently-selected population into
     * them would leave every earlier figure wearing the old name and meaning
     * something else -- which is the drift to be guarded
     * against and `s_places_*` avoided by keeping its honest label.
     *
     * THE OBSERVABLE PAIR. `explore_pick_frontier_max == 0` reads identically
     * for "the picker ran and fog had left no frontier" and "the picker
     * never ran at all". `explore_pick_captures` is the denominator that
     * separates them and must be reported beside it. */
    uint32_t    explore_pick_captures;
    uint32_t    explore_pick_frontier_max;
    /* THE CLAIM QUESTION RE-ASKED AGAINST THE PICKER: how often the claim
     * penalty changed which frontier tile came back. `fold_decisions` and
     * `fold_claim_changed` answer it for the IDLE FOLD, which an ordered
     * colonist no longer reaches -- so those read zero from here on and this
     * pair is what carries the question. THEY ARE NOT THE IDLE FOLD'S NUMBERS and
     * must not be compared against them: different population, different
     * ranking. */
    uint32_t    explore_pick_decisions;
    uint32_t    explore_pick_changed;
    /* CRITERION 7's OBSERVABLE. Counts fold invocations so the structural
     * claim -- "disposition does work only on an idle transition, never per
     * tick" -- is COUNTED rather than asserted. A per-tick fold would show
     * ~140,000 against ~200 at seed 1234 / 20000 ticks. */
    uint32_t    idle_folds;
    /* THE OBSERVABLE FOR THE FOLD ITSELF. Counts folds that ran against
     * an EMPTY history -- no ref, or a ref with no events. Those return the
     * same default for every pawn, so a run where this equals idle_folds has
     * exercised the default path and NOT the fold, and every downstream number
     * would look identical either way. Without this counter "the fold is
     * working" and "the fold never had anything to read" are the same
     * output. */
    uint32_t    idle_folds_empty;
    /* THE TIE-BREAK, INSTRUMENTED AT THE GRANULARITY IT OPERATES AT.
     * The fold returns the FIRST member at the minimum distance, and
     * build_places fills in ascending tile order, so ties always go to the
     * lowest tile index -- which is row-major, hence top-left. Counting how
     * OFTEN a fold was decided by that rule is the only way to know whether
     * the bias is doing any work; a device photograph cannot see it.
     *
     * `idle_dest` holds the distinct destinations chosen, so the answer is a
     * SET rather than a range: "seven folds, one destination" and "seven
     * folds, seven destinations" have the same min and max. */
    uint32_t    idle_ties;
    uint32_t    idle_dest_n;
    uint16_t    idle_dest[32];
    int         idle_dest_distinct;
    /* THE DISPOSITION CHECK. "Disposition writes no job state",
     * checked by a hash over every job_t field and pawn_t.job taken
     * immediately before and immediately after the disposition call, within
     * the tick.
     *
     * IT REPLACED "identical job assignments over a run", which was recorded
     * as FALSIFIED rather than merely reworded: a pawn standing somewhere else
     * is a different input to best_job_for's distance function, so contention
     * moved 1198 -> 1609 with no change to job logic at all. That check
     * would have forbidden any disposition that moves a pawn, which is every
     * disposition.
     *
     * `c6_writes` MUST BE ZERO. Non-zero means disposition is overriding the
     * job system rather than filling its gaps, which is the property
     * that makes it an instrument rather than a second cause. */
    uint32_t    c6_checks;
    uint32_t    c6_writes;
    int         pawn_n;
    /* THE PLAYER'S BODY: the leader is ONE OF THE COLONY. Index into `pawn`, or
     * -1 for NOBODY.
     *
     * -1 IS THE DEFAULT AND IT IS WHAT KEEPS `check-device` GREEN. The standing
     * scenario is headless -- no input ever reaches it -- so with no leader set
     * every branch below is unreached and the simulation is bit-for-bit what it
     * was. The determinism check requires the hashes to STAY at 3BA0BBF5 / CE7DF953, and
     * that is a property of this field defaulting to -1, not of anyone
     * remembering not to set it in a test.
     *
     * NOT IN `sim_hash`, deliberately: which pawn the player drives is not a
     * fact about the world, and hashing it would make an input choice look like
     * simulation divergence. What the leader DOES is hashed, because it lands
     * in `tile` and `move_wait` like any pawn's movement.
     *
     * SAVED (slice head byte 15, as leader + 1) so a loaded run keeps its
     * leader rather than handing the body to whoever is pawn 0.
     *
     * `leader_dcol` / `leader_drow` are the HELD direction, -1/0/+1 each. They
     * are held rather than edge-triggered because the movement clock is
     * `move_wait` and a step costs several ticks: an edge-triggered request
     * would be consumed on the tick it arrived and the pawn would stand
     * still. */
    int         leader;
    int8_t      leader_dcol;
    int8_t      leader_drow;
    /* THE TAP LATCH, and it exists because the device found input being
     * silently DROPPED.
     *
     * `leader_walk` asks for a new step ONLY when the previous path is spent,
     * and reads the held direction at that instant and at no other. A step is
     * SIM_MOVE_TICKS ticks dry and SIM_MOVE_TICKS x SIM_WATER_MOVE_MULT
     * wading -- a quarter of a second and three quarters at 20 ticks/sec -- so
     * a press that begins AND ends between two boundaries was never seen at
 * all. The mechanism is that the previous directional input is stored and
 * is not overridden until the second press.
     *
     * So the most recent NON-ZERO direction is remembered and spent once at
     * the next boundary. Holding still walks continuously -- the held pair
     * wins when it is non-zero -- and a TAP now buys exactly one step instead
     * of nothing.
     *
     * NOT IN `sim_hash` AND NOT IN THE SAVE: which way the player is
     * pressing is not a property of the simulation. */
    int8_t      leader_tap_dcol;
    int8_t      leader_tap_drow;
    /* LAST TICK'S HELD PAIR, so the latch can arm on a CHANGE rather than on a
     * state. Arming from held state alone re-arms on every tick a direction is
     * down, which leaves the latch loaded at the moment of RELEASE -- and the
     * next boundary spends it as one extra step the player did not ask for,
     * every single time they let go. Measured, not reasoned: the first latch
     * did exactly that and the device said "the d pad does not behave now."
     *
     * A TAP IS A PRESS THAT WAS NEVER ACTED ON. A sustained hold has already
     * been acted on at its own boundary, so only a CHANGE of input can arm. */
    int8_t      leader_prev_dcol;
    int8_t      leader_prev_drow;
    /* LAST POLL'S RAW BUTTON SET, so a fresh PRESS can be told from a
     * continuing hold. `leader_prev_dcol/drow` cannot do this job: they hold
     * the RESOLVED winner, so by the time they are read the losing direction
     * has already been discarded and the edge with it.
     *
     * IT IS THE RAW SET AND NOT THE RESOLVED ONE ON PURPOSE. "Last pressed
     * wins" is a statement about the buttons, and answering it from the
     * resolved pair would be asking the output which input arrived. */
    uint8_t     leader_dirs_prev;
    /* WHOSE STEP IS PENDING: the latch's, or a held direction's.
     *
     * CANCEL-ON-RELEASE AND THE LATCH BOTH ACT WHEN NOTHING IS HELD,
     * so without this the cancel eats the latch's own step one tick after it
     * fires and the tap is lost -- the exact defect the latch exists to
     * prevent, reintroduced by the fix for a different one. A step the LATCH
     * committed is already a released press being honoured, and there is
     * nothing left to cancel it on behalf of. */
    uint8_t     leader_step_latched;
    /* WHICH WAY HE IS POINTED. The last non-zero direction, kept
     * after the button is released -- unlike `leader_dcol`, which is what is
     * HELD right now and goes to zero the moment he lets go.
     *
     * IT EXISTS BECAUSE THE TARGET IS NOT WHERE HE STANDS: it is the tile he is
     * facing, not the tile under his feet. A held direction cannot answer that,
     * because he is not holding one when he opens the menu.
     *
     * NOT IN `sim_hash` AND NOT IN THE SAVE, decided up front, before
     * it landed rather than after. It follows `leader`'s own precedent -- which
     * pawn the player drives is not a property of the simulation -- and the
     * deciding argument is COVERAGE: `sim_init` sets `leader = -1` and the
     * headless scenario never calls `sim_set_leader`, so facing is CONSTANT
     * ZERO in the only run the hash covers. Hashing a field that cannot vary
     * buys nothing and moves a baseline several checks rest on.
     *
     * AND ITS CONSEQUENCE IS COVERED EVEN THOUGH THE FIELD IS NOT: facing
     * selects which tile gets mined, and `kind`/`desig` are in `world_hash`.
     *
     * REVISIT TRIGGER: THE FIRST SCENARIO THAT SETS A LEADER. Both halves
     * above rest on the scenario never driving one. When that changes, facing
     * becomes a varying input to a hashed output and this stops being free --
     * a decision made under conditions that no longer hold, not a wrong one. */
    int8_t      leader_face_dcol;
    int8_t      leader_face_drow;
    /* THE LEADER'S WALKING CLOCK RAN ON REAL TIME AND NO LONGER DOES.
     *
     * `leader_pace`/`leader_pace_n` stood here: the game set the pace to
     * `g_speed`, so `leader_walk` ran once per TICK BATCH and a dry tile cost
     * `SIM_MOVE_TICKS x g_speed` sim ticks -- 5 at 1x, 20 at 4x, 80 at 16x
     * (measured, seed 7). The colony and the tide were never on that clock:
     * `advance_along_path` spends `move_wait` per SIM TICK, so a colonist's
     * tile is 5 ticks at every speed. The leader was the only body in the
     * world whose speed depended on the speed knob, and the consequence was
     * that the water could catch him at 16x and not at 4x.
     *
     * A PRESSURE THAT EXISTS ONLY AT ONE SETTING OF THE SPEED CONTROL IS AN
     * ARTIFACT, NOT A DESIGN, so it was removed. The fields
     * are gone rather than pinned to 1, so nothing can set them again. */
    const char *chron_path;
    uint32_t    events;
    /* DISCOVERIES WRITTEN INTO THE RECORD THIS RUN, and how many of
     * them were HEARSAY (the indirect route). Instrumentation on `events`'
     * terms: not in `sim_hash` and not in the save, because nothing in the
     * simulation reads either -- the permanence they buy lives in `vis`'s
     * `kept`, which IS hashed and IS saved. */
    uint32_t    discoveries;
    uint32_t    discoveries_told;
    uint16_t    yields[SIM_MAX_PAWNS][SIM_MAX_PAWNS];
    sim_events_t bus;  /* sim -> game event feed, drained by the game each frame (events.h) */
    /* FIRST TIDE -- all saved (schema 13) and hashed. */
    sim_camp_t  camp;
    uint8_t     run_over;      /* SIM_RUN_* ; non-zero ends the run */
    uint8_t     goal;          /* 1 once the slice goal is met (DESIGN 9) */
    uint8_t     first_wood;    /* the colony has produced wood */
    uint8_t     first_stone;   /* ... and stone */
    uint8_t     turn_pending;  /* high water passed, waiting for the fall */
    uint16_t    spring_highs;  /* spring high waters passed this run */
    uint8_t     flats_told;    /* this low's FLATS_OUT has been said */
    /* Schema 14. */
    uint8_t     first_clay;    /* the colony has dug clay */
    uint8_t     first_reed;    /* ... and cut reed */
    uint8_t     sea_told;      /* SEV_SEA_TOOK said this tide, bit per ITEM_* */
    uint32_t    sea_lost[ITEM_KINDS];  /* items the sea has taken, by ITEM_* */
    /* Schema 15. */
    uint8_t     danger;        /* SIM_DANGER_*: the colony's standing order for danger */
    /* Schema 21: THE TIDE AS THE COLONY HAS WATCHED IT. Every one of
     * these counts OBSERVATIONS, so a colony that slept through a tide is a
     * tide further from knowing the sea. Saved and hashed. */
    uint8_t     tide_stage;      /* SIM_TIDE_* */
    uint8_t     hw_mark;         /* highest waterline anybody watched; 0 = none yet */
    uint16_t    tides_watched;   /* high waters somebody was awake and in sight of */
    uint16_t    springs_watched; /* ... of those, spring highs */
    uint16_t    days_watched;    /* whole days: every high in them watched */
    uint32_t    watch_day;       /* the day (tick / SIM_DAY_TICKS) the two below are about */
    uint8_t     day_highs;       /* highs watched so far in that day */
    uint8_t     day_missed;      /* a high in that day went unwatched */
    uint8_t     tide_later_told; /* SEV_TIDE_LATER has been said; once a run */
    /* Schema 37: THE STORMS. The mark is the highest a storm has brought the
     * water. It is kept apart from `hw_mark`: a colony that took a storm for
     * an ordinary tide would never sleep in its own camp again. */
    uint8_t     storms_lived;
    uint8_t     storm_mark;
    uint8_t     storm_on;        /* a storm has begun and its morning has not been told */
    uint8_t     storm_mornings;  /* mornings after a storm; the first is the ending */
    uint8_t     storm_fire_out;  /* STORM_FIRE_*: how the fire has done in it */
    uint8_t     speed_kept;      /* the game's speed when it was saved; the sim never reads it */
    uint8_t     card_owed;       /* CARD_OWED_*: chapters closed and not yet read. The sim
                                  * sets a bit, the game clears it when the card is put
                                  * away; saved, so a power-off can't lose an ending */
    uint16_t    storm_took[ITEM_KINDS]; /* what the sea took in it */
    uint8_t     blowing;         /* derived each tick from the tide: the wind is on the fires */
    /* THIS CYCLE'S WATCH, closed and cleared at each high water: whether
     * anybody saw the water at all, and the HIGHEST WATERLINE ANYBODY
     * ACTUALLY SAW -- which is not the same as the high water, and the
     * difference is that a colony that retreats before the top keeps a mark
     * short of the sea. */
    uint8_t     watch_seen;
    uint8_t     watch_high;
    /* Schema 21: the tide pole, if the colony has one. */
    sim_pole_t  pole;
    /* Schema 22: the fire the colony lit, if it has one. */
    sim_fire_t  fire;
    /* Schema 33: 1 once the colony has lit a fire this run (SEV_FIRE_LIT).
     * The camp's gate reads it; saved and hashed. */
    uint8_t     fire_ever;
    /* WHAT THE EVENINGS HAVE READIED, by FIRESIDE_* (index 0 unused):
     * food units readied for eating, and reed and clay readied for the camp.
     * Evenings the three conditions have held running, and whether
     * stable has ever been reached (its chronicle line is written once).
     * Saved (reserved bytes, no schema move) and hashed. */
    uint8_t     ready[FIRESIDE_KINDS];
    uint8_t     stable_run;
    uint8_t     stable_reached;
    /* TALK AT THE FIRE: which stable lines have been said (a bit
     * each, from the first stable line; they are said once a run, and so is
     * the camp's, which has a bit too), the night
     * of the last remark + 1, and the last line said + 1. Saved (reserved
     * bytes, no schema move) and hashed. */
    uint8_t     talk_said[SIM_TALK_SAID_BYTES];
    uint16_t    talk_night;
    uint8_t     talk_last;
    /* Schema 34: 1 once a "food is short" line has been said this short
     * spell; cleared when the store holds two days again. Saved and hashed. */
    uint8_t     talk_short_told;
    /* Schema 38: THE NIGHT'S STORY (tale.c). How many parts of theirs each
     * person has told a leader, and the night of the last telling + 1. Saved;
     * hashed once anybody has told one. */
    uint8_t     tale[SIM_MAX_PAWNS];
    uint16_t    tale_night;
    /* INSTRUMENTATION, not saved and not hashed (nothing reads them): the
     * evening's work done, and each evening check and what failed it. */
    uint32_t    fireside_ticks;
    uint32_t    fireside_units[FIRESIDE_KINDS];
    uint32_t    evening_checks;
    uint32_t    evening_fail_fire;
    uint32_t    evening_fail_food;
    uint32_t    evening_fail_sleep;
    uint32_t    stable_evenings;
    uint32_t    stable_first_tick;
    uint32_t    talk_remarks;
    uint32_t    talk_replies;
    /* PRACTICE: ticks of each role's work each pawn has done, capped at
     * the role's top step. Saved (schema 27) and hashed. */
    uint16_t    prac[SIM_MAX_PAWNS][SIM_ROLE_MAX];
    /* THE WORLD'S DAY OF THE YEAR AT THIS RUN'S TICK 0. Set at landing
     * to the start of the island's mildest season; saved (schema 30) and
     * hashed, because a later run will carry the world's date in rather than
     * derive it. */
    uint8_t     year_day0;
    /* THE ISLAND'S ARRIVAL CLOCK: days since the landing season ended
     * or the last arrival came, and how many have come. Saved (schema 31) and
     * hashed: the wait sets tomorrow's odds. */
    uint16_t    arr_wait;
    uint16_t    arr_count;
    /* Arrivals the island had no pawn slot for. Diagnostic, unsaved, unhashed. */
    uint16_t    arr_unhoused;
    /* THE ISLAND'S WRECKAGE CLOCK: days since the quiet after landing ended
     * or the last wreck came, how many have come, and the source of one
     * rolled at dawn and not yet brought in by a high tide (0 for none).
     * Saved (schema 32) and hashed, with the pieces lying on the island. */
    uint16_t    wreck_wait;
    uint16_t    wreck_count;
    uint8_t     wreck_pending;
    sim_wreck_piece_t wreck[SIM_WRECK_MAX];
    /* Pieces with no strandline to land on. Diagnostic, unsaved, unhashed. */
    uint16_t    wreck_lost;
} sim_t;

/* The practice step, 0 (GREEN) .. SIM_PRAC_TOP, pawn `p` has in role `r`. */
int sim_prac_step(const sim_t *sim, int p, int r);
/* The plain word for a step, as the ROLES screen shows it. */
const char *sim_prac_word(int step);

/* Per-system, because each system has its own ms budget and a single tick figure hides
 * which one moved. Microseconds. */
typedef struct {
    uint32_t us_move;
    uint32_t us_assign;
    uint32_t us_path;
    uint32_t us_conn;
    /* MOVEMENT ONLY -- move_pawns time with the path and conn brackets taken
     * out. Measured rather than left to a subtraction in a document: a stored
     * derivation describes brackets that can move independently of it, which
     * is a parallel copy of state.
     *
     * The subtraction still happens, but it happens HERE, per call, over two
     * numbers captured in the same pass -- so it cannot drift from the
     * brackets it subtracts. */
    uint32_t us_move_only;
    /* THE IDLE FOLD, bracketed separately because it is THE FIRST FILE I/O IN
     * THE TICK LOOP. The fold reads the pawn's history through a chronicle
     * cursor, and an earlier defect was a chronicle read whose cost was in
     * HOW OFTEN it was called -- 0.12 ms to 8.98 ms mean, against a 16.75 ms
     * frame. That one was per frame and this is per repick, which is why it is
     * expected to be cheap; an expectation is not a measurement, so it gets a
     * bracket rather than an argument. Contained in us_move. */
    uint32_t us_idle_fold;
    /* WHAT KNOWLEDGE COSTS A TICK: the per-colonist presence marks and
     * the memory writes, plus the conversations and the record scan on the
     * ticks they run. Bracketed separately because per-colonist knowledge is the change whose
     * cost has to be argued against a 16.75 ms frame, and "it is inside
     * us_move" would answer nothing. */
    uint32_t us_know;
    /* THE TIDE, bracketed from the commit that adds it. The budget treats the
     * flood recompute AS AN EVENT rather than a per-tick system, and this is
     * the number that says whether that holds: most ticks do nothing but
     * advance a clock, sweep ticks move a bounded number of tiles, and the
     * rebuild lands on one tick in a sweep. A mean would hide all three, so
     * this is carried beside the others rather than folded into us_total
     * alone. NOT contained in us_move -- it runs before it. */
    uint32_t us_tide;
    uint32_t us_total;
} sim_profile_t;

bool sim_init(sim_t *sim, world_t *world, const char *chron_path);

/* ---- exposure: what the site's climate costs, now -------------------------- */

/* The felt temperature on the temperature axis's scale, clamped to it: the
 * site's yearly average, swung by the season, by day and night on an arid
 * site, and by weather. */
int sim_felt_temp(const sim_t *sim, const world_t *world);
/* How fast warmth drains against the default site, in sixteenths. 0 on a
 * site too warm for cold to matter, and on any day warm enough. */
uint32_t sim_cold_16(const sim_t *sim, const world_t *world);
/* The heat is on: a tropical or arid site, by day, and the felt temperature
 * at or past the tropical cut. */
int sim_heat_on(const sim_t *sim, const world_t *world);
/* Out of the sun: beside a standing tree, or under the camp's roof. */
int sim_is_shaded(const sim_t *sim, const world_t *world, int32_t tile);
/* How fast thirst drains at `tile`, in sixteenths (16 when no heat). */
uint32_t sim_thirst_16(const sim_t *sim, const world_t *world, int32_t tile);

/* ---- what the rest of the build asks night ------------------------------ */

/* Ticks into the current day, 0 .. SIM_DAY_TICKS-1. */
uint32_t sim_day_tick(const sim_t *sim);

/* ---- the day's weather (weather.c) --------------------------------------- */

/* WINDY, CALM OR ORDINARY, ROLLED ONCE A DAY, dawn to dawn. A hash of the
 * seed and the day, not a draw on the colony's rng, so weather moves nothing
 * else. The odds are CHOSEN: no source gives a day-by-day split for a coast
 * this game has not placed on a real map. What a day does is site.h's.
 * These are now THE YEAR'S MEAN: every climate's season table in weather.c
 * averages to them over its four seasons (test_site holds it). */
#define SIM_WX_WINDY_PER_MILLE  250u   /* TUNE: CHOSEN */
#define SIM_WX_CALM_PER_MILLE   250u   /* TUNE: CHOSEN */

/* ---- the year and its seasons (weather.c) --------------------------- */

/* THE YEAR IS WORLD-SCOPED, WHAT A SEASON DOES IS THE SITE'S. One clock for
 * the world: 28 days, eight months of 3.5, so every season holds the same
 * spring-neap pairs. Four named quarters of seven days each; each climate
 * reads them its own way (weather.c's table). The season picks the day's
 * odds; the day's roll is still the seed's and the day's.
 * Later mechanics hang here: age counts years, storms roll only in the
 * site's storm season and never in the landing one, cold moves the felt
 * temperature (sim.c's weather seam), wreckage rides storm season, a colony
 * learns the year by living it and marks its turning. */
#define SIM_YEAR_DAYS    28u
typedef enum {
    SIM_SEASON_THAW = 0,
    SIM_SEASON_HIGH,
    SIM_SEASON_TURN,
    SIM_SEASON_DARK,
    SIM_SEASON_COUNT
} sim_season_t;
#define SIM_SEASON_DAYS  (SIM_YEAR_DAYS / (uint32_t)SIM_SEASON_COUNT)
typedef char tw_season_split_check[((SIM_SEASON_DAYS * (uint32_t)SIM_SEASON_COUNT) == SIM_YEAR_DAYS) ? 1 : -1];

/* The world's day of the year, 0 .. SIM_YEAR_DAYS-1, and its season. */
uint32_t     sim_year_day(const sim_t *sim);
sim_season_t sim_season(const sim_t *sim);
/* The season a run lands in on this climate: its mildest. */
sim_season_t sim_season_mildest(site_climate_region_t c);
/* The world's day of the year a run on this site starts on. */
uint8_t      sim_season_landing_day(const site_t *s);
const char  *sim_season_name(sim_season_t s);
/* How far the year swings this climate's felt temperature either side of
 * the site's yearly average, in axis units; and the swing on a day of the
 * year (0 on average over the year, exactly). */
int          sim_season_half_swing(site_climate_region_t c);
int          sim_season_felt_on(uint32_t year_day, site_climate_region_t c);

/* ---- new people arriving (arrival.c) ------------------------------------- */

/* EVERY WAY A PERSON REACHES THE ISLAND AFTER THE FOUNDING DROP IS ONE ROW of
 * SIM_ARRIVALS. A new kind is a new row with the same columns: drifters from
 * another island and the colony's own children slot in here.
 * The ISLAND'S CLOCK is shared by every row: one roll a day at dawn picks
 * whether anyone comes, then the row by weight among built rows. */
typedef enum {
    SIM_ARRIVE_NONE = 0,        /* the founding drop */
    SIM_ARRIVE_FRESH_DROP,      /* a new sending: 1-3 people on dry ground */
    SIM_ARRIVE_WRECK_SURVIVOR,  /* a drop ship failed at sea; comes with its wreckage */
    SIM_ARRIVE_KIND_COUNT
} sim_arrive_kind_t;
#define SIM_ARRIVE_KIND_MASK  0x7Fu
#define SIM_ARRIVE_LEARNED    0x80u

typedef enum {
    SIM_ARRIVE_AT_DRY_GROUND = 0,  /* scattered above the spring high, like the founders */
    SIM_ARRIVE_AT_STRANDLINE       /* the high tide's line (wreck.c places it) */
} sim_arrive_where_t;

typedef struct {
    const char *name;
    uint8_t     where;      /* sim_arrive_where_t */
    uint8_t     batch_min;  /* people per arrival */
    uint8_t     batch_max;
    uint8_t     built;      /* 0: never rolled by the clock (held, or placed elsewhere) */
    uint16_t    weight;     /* share among built rows when an arrival comes */
    uint16_t    alive_pm;   /* per mille who come ashore alive */
} sim_arrival_row_t;

extern const sim_arrival_row_t SIM_ARRIVALS[SIM_ARRIVE_KIND_COUNT];

/* THE ODDS: nothing in the landing season, then rising by a step
 * per day of the wait, so the expected wait is about a season. 29 per mille
 * a day gives a mean of 7.0 days (DERIVED: about one a season, and a season
 * is 7 days); at 35 days the odds reach 1000 and the wait ends. No term
 * reads the colony: the senders do not look. */
#define SIM_ARRIVAL_ODDS_STEP   29u   /* TUNE: per mille per day waited */
/* How far apart one batch lands (Chebyshev): scattered, not a huddle. */
#define SIM_ARRIVAL_SCATTER      6    /* TUNE: CHOSEN */

/* Per mille odds of an arrival at dawn of run day `run_day`, `wait` days
 * into the clock. 0 through the landing season. */
uint32_t sim_arrival_odds(uint32_t run_day, uint32_t wait);
/* Dawn of `run_day` on island `island` of world `seed`, `wait` days in:
 * the kind that comes (SIM_ARRIVE_NONE for nobody) and how many. Its own
 * stream, keyed on the seed, the island and the day, so it moves nothing
 * else and a save needs nothing but the wait. */
int sim_arrival_roll(uint32_t seed, uint16_t island, uint32_t run_day,
                     uint32_t wait, int *people);
/* The day's step: at each dawn, advance the clock and land who comes. */
void sim_arrival_tick(sim_t *sim, world_t *world);
/* The arrival kind of pawn `p` (SIM_ARRIVE_NONE for a founder). */
int sim_pawn_arrival(const sim_t *sim, int p);
/* True while `p` has arrived and the colony does not yet know of them. */
int sim_arrival_unlearned(const sim_t *sim, int p);
/* The colony learns of arrival `p` through `who`: the chronicle records the
 * arrival now (EV_ARRIVED). Once only; nothing for a founder. */
void sim_arrival_learn(sim_t *sim, int p, int who);
/* Wake one new pawn on `tile` as a stranger; its index, or -1 if full. */
int sim_wake_pawn(sim_t *sim, world_t *world, int32_t tile);

/* ---- wreckage (wreck.c) --------------------------------------------------- */

/* WHAT THE SEA RARELY BRINGS BESIDES WOOD AND WEED: made things, from two
 * sources in the fiction. Each source is a row of SIM_WRECK_SOURCES; each
 * kind of piece a row of SIM_WRECK_KINDS, drawn by weight among the kinds
 * its source brings. A new kind (later, technology) is a new row with the
 * same columns. Pieces carry meaning more than use: they feed the chronicle
 * and the fire's talk, never the stockpile. */
typedef enum {
    SIM_WRECK_SRC_NONE = 0,
    SIM_WRECK_SRC_COLONY,   /* an earlier colony that failed: the world's past */
    SIM_WRECK_SRC_SHIP,     /* a drop ship that crashed or failed at sea */
    SIM_WRECK_SRC_COUNT
} sim_wreck_src_t;

typedef enum {
    SIM_WRECK_NONE = 0,
    SIM_WRECK_NAME_TAG,     /* a tag with a name on it */
    SIM_WRECK_SHOE,         /* one shoe */
    SIM_WRECK_CRATE,        /* part of a crate stencilled with a word nobody can read */
    SIM_WRECK_BODY,         /* someone who did not come ashore alive */
    SIM_WRECK_TALLY_POST,   /* a worked post with a count cut into it */
    SIM_WRECK_KIND_COUNT
} sim_wreck_kind_t;

#define SIM_WRECK_LYING 1u
#define SIM_WRECK_FOUND 2u

typedef struct {
    const char *name;
    uint16_t    weight;       /* share among sources when a wreck comes */
    uint8_t     pieces_min;   /* pieces per wreck */
    uint8_t     pieces_max;
    uint8_t     survivor;     /* SIM_ARRIVALS row that can come ashore alive, or NONE */
} sim_wreck_source_row_t;

typedef struct {
    const char *name;
    uint8_t     sources;      /* a bit (1 << SIM_WRECK_SRC_*) per source that brings it */
    uint8_t     tech;         /* a step of know-how it carries: 0, none yet */
    uint16_t    weight;       /* share among its source's kinds */
} sim_wreck_kind_row_t;

extern const sim_wreck_source_row_t SIM_WRECK_SOURCES[SIM_WRECK_SRC_COUNT];
extern const sim_wreck_kind_row_t   SIM_WRECK_KINDS[SIM_WRECK_KIND_COUNT];

/* THE ODDS: nothing for the first two seasons after landing, then rising
 * by a step per day of the wait: 8 per mille a day is a mean wait of about
 * two seasons, so the first wreck comes around the end of the first year.
 * Certain by 125 days. No term reads the colony. */
#define SIM_WRECK_QUIET_DAYS   (2u * SIM_SEASON_DAYS)   /* TUNE: CHOSEN */
#define SIM_WRECK_ODDS_STEP    8u                       /* TUNE: per mille per day waited */
/* How far one wreck's pieces spread along the strandline (Chebyshev), and
 * how close two may lie. */
#define SIM_WRECK_SPREAD       10   /* TUNE: CHOSEN */
#define SIM_WRECK_SEP          2    /* TUNE: CHOSEN */

/* Per mille odds of a wreck at dawn of run day `run_day`, `wait` days in. */
uint32_t sim_wreck_odds(uint32_t run_day, uint32_t wait);
/* Dawn of `run_day` on island `island` of world `seed`, `wait` days in: the
 * source that comes (SIM_WRECK_SRC_NONE for nothing). Its own stream. */
int sim_wreck_roll(uint32_t seed, uint16_t island, uint32_t run_day, uint32_t wait);
/* Every tick: the dawn roll, and whether a colonist has come upon a piece. */
void sim_wreck_tick(sim_t *sim, world_t *world);
/* At the turn of a high tide: a pending wreck comes in at the strandline. */
void sim_wreck_land(sim_t *sim, world_t *world);
/* The piece on `tile`, or -1. */
int sim_wreck_at(const sim_t *sim, int32_t tile);
/* THE FIRE'S TOPIC: the most recently found piece, or -1. The talk reads it
 * once lines for it are approved. */
int sim_wreck_last_found(const sim_t *sim);

/* The day's roll, given the seed, the run's day and what the season makes of
 * this climate; and today's, read off the sim. */
site_day_t sim_weather_on(uint32_t seed, uint32_t day,
                          site_climate_region_t c, sim_season_t season);
site_day_t sim_weather(const sim_t *sim, const world_t *world);
/* STORM DAYS, ROLLED ONCE A DAY. The kind is the SITE's climate's (gale on a
 * cold coast, cyclone on a tropical or arid one); the quarters a site can
 * storm in are its own, never the one a run lands in; the draw is a pure
 * function of seed and day, independent of the windy/calm roll. storm.c reads
 * it for every storm after the colony's first, which is not rolled. */
typedef enum {
    SIM_STORM_NONE = 0,
    SIM_STORM_GALE,
    SIM_STORM_CYCLONE,
    SIM_STORM_COUNT
} sim_storm_t;
sim_storm_t sim_storm_on(uint32_t seed, uint32_t day,
                         site_climate_region_t c, sim_season_t season);
sim_storm_t sim_storm(const sim_t *sim, const world_t *world);
/* Whether this climate can storm in that quarter at all. */
int sim_storm_season(site_climate_region_t c, sim_season_t season);
/* THE STORM'S TIDE (storm.c). How far a surge stands over the spring high;
 * how many days its signs run ahead of the first one; and how many cycles
 * ahead the first is looked for at most. */
#define SIM_STORM_ANYWAY_DAYS 14u   /* TUNE: by now it comes whatever the colony has done */
#define SIM_SURGE_BANDS      3u   /* TUNE */
#define SIM_SURGE_BANDS_MAX  8u   /* the most a save may state */
#define SIM_STORM_SIGN_DAYS  3u   /* TUNE */
#define SIM_STORM_DARK_DAYS  3u   /* TUNE: how much longer the first waits for a dark high */
#define SIM_STORM_SCAN       64u
#define SIM_STORM_NO_TICKS   0xFFFFFFFFu
/* THE NIGHT OF IT. The wind blows from BEFORE the storm's high water to AFTER
 * it. In it a fire burns this many ticks of wood a tick, fewer behind the
 * windbreak; one that goes out can't be lit until the wind drops; and anyone
 * away from a fire is as cold as if wet, on a warm coast too. */
#define SIM_BLOW_BEFORE      2400u   /* TUNE */
#define SIM_BLOW_AFTER       1800u   /* TUNE */
#define SIM_BLOW_BURN        6u      /* TUNE */
#define SIM_BLOW_BURN_SCREEN 2u      /* TUNE */
#define SIM_CLIMB_LOOK       16u     /* ticks between looks for higher ground in a storm */
#define SIM_BLOW_COLD_16     8u      /* TUNE: the least cold it feels, of 16 */
bool     sim_storm_blowing(const world_t *world);
/* Every tick: the wind's start, a sign the evening before, the morning after. */
void     sim_storm_tick(sim_t *sim, const world_t *world);
int      sim_speaker(const sim_t *sim);   /* who says a thing for the colony */
/* Ticks to the coming storm's high water, or SIM_STORM_NO_TICKS. */
uint32_t sim_storm_ticks(const world_t *world);
/* How near it is by its signs: 0 none, 1 the first day of them ..
 * SIM_STORM_SIGN_DAYS the last. */
unsigned sim_storm_signs(const world_t *world);
/* At every high water: counts a storm lived through, sets the next down. */
void     sim_storm_at_high(sim_t *sim, world_t *world);
/* Tomorrow's, for a night's warning. */
sim_storm_t sim_storm_tomorrow(const sim_t *sim, const world_t *world);
/* Today's earshot for a listener at `to` hearing a shout from `from`, and
 * today's radius with no wind term (the mixer's). */
int sim_earshot_between(const sim_t *sim, const world_t *world,
                        int32_t from, int32_t to);
int sim_earshot_today(const sim_t *sim, const world_t *world);
/* The sun is down. Dusk counts as night from the moment the light starts to
 * go, because that is when the work rules change. */
int sim_is_night(const sim_t *sim);
/* The colony is asleep: between sleep onset and waking. NOT A GATE on the
 * player -- the leader may be up, and the danger is his. */
int sim_is_sleeping_hours(const sim_t *sim);
/* The coldest of it: from waking to dawn. */
int sim_is_cold_nadir(const sim_t *sim);
/* HOW DARK IT IS HERE, 0 (daylight) .. SIM_NIGHT_STEPS (a moonless night away
 * from any fire). `tile` may be -1 for "nowhere in particular", which answers
 * without the fire. This is what the renderer draws and what the work rules
 * read, so the picture and the rule cannot disagree. */
unsigned sim_dark_at(const sim_t *sim, const world_t *world, int32_t tile);

/* THE THREE TIERS. Every closed job names the reason it is closed,
 * because a hidden option teaches nobody. */
typedef enum {
    NIGHT_WORK_OPEN = 0,     /* daylight, or the job is open at this hour */
    NIGHT_WORK_FIRE,         /* open AT THE FIRE, at a reduced rate */
    NIGHT_WORK_MOON,         /* open away from the fire, by moonlight, at risk */
    NIGHT_WORK_NO_COLOUR,    /* closed: firelight has almost no blue in it */
    NIGHT_WORK_NO_WORKSITE,  /* closed: 3 lux at two metres shows no worksite */
    NIGHT_WORK_NO_EDGE,      /* closed: a 2.7 Hz flicker will not hold an edge */
    NIGHT_WORK_NO_MOON,      /* closed: away from the fire with no light to go by */
    NIGHT_WORK_UNKNOWN_GROUND,/* closed: nobody here knows this ground in the dark */
    /* THE LAST TWO ARE NOT ABOUT THE LIGHT, they are about the
     * COLONY, and only `sim_night_colony_work` ever returns them. The player
     * is never refused for either: the player gets the option the colony
     * declines, and that asymmetry is the whole of the real danger. */
    NIGHT_WORK_ALONE,         /* they will not go out in the dark alone */
    NIGHT_WORK_TOO_FAR        /* ... nor this far from the fire */
} night_work_t;

/* What the hour and the place allow for one JOB_KIND_* on one tile. */
night_work_t sim_night_work(const sim_t *sim, const world_t *world,
                            uint8_t kind, int32_t tile);
/* THE SAME QUESTION ASKED OF THE LEADER: no kind is closed to him at
 * night, only ground he cannot see and the moonless dark away from a fire.
 * The kinds the light would close answer MOON even beside a fire. */
night_work_t sim_leader_night_work(const sim_t *sim, const world_t *world,
                                   uint8_t kind, int32_t tile);
/* THE SAME QUESTION ASKED OF THE COLONY, which has two rules the player does
 * not: they do not go out alone and they do not go far from the fire.
 * For the message line -- a mark the colony will not act on tonight should say
 * so when it is made, not by standing there unworked. */
night_work_t sim_night_colony_work(const sim_t *sim, const world_t *world,
                                   uint8_t kind, int32_t tile);

/* Is this answer a refusal rather than a permission? */
int sim_night_closed(night_work_t r);
/* Work rate in sixteenths for an allowed answer: 16 by day. */
unsigned sim_night_rate_16(night_work_t r);

/* The awake dark: dusk to sleep onset, and waking to sunrise. */
int sim_is_fireside_hours(const sim_t *sim);
/* The FIRESIDE_* unit pawn `p` is working at the fire, or
 * FIRESIDE_NONE. */
int sim_pawn_fireside(const sim_t *sim, int p);
/* THE COLONY IS STABLE: the three conditions have held
 * SIM_STABLE_HOLD evenings running. FOR THE SIM'S OWN READERS (talk's
 * register, assent) -- the player is never shown it. */
bool sim_colony_stable(const sim_t *sim);
/* Evenings in a row the three conditions have held (0 after one that failed). */
unsigned sim_stable_run(const sim_t *sim);

/* THE ORIGIN PAWN `p` WAS DEALT, 1..SIM_ORIGINS: the pool of nine
 * shuffled by the island's seed, one to each person in pawn order, so no two
 * of the first nine share one and two runs may deal the same person. Derived,
 * not stored: the seed is in the save. */
int sim_pawn_origin(const world_t *world, int p);
/* Whether origin `o` carries a believed sentence: 3, 4, 5 and 9. */
int sim_origin_believes(int o);
/* ONE TICK OF TALK AT THE FIRE (talk.c). Pushes SEV_FIRE_REMARK
 * (pawn = speaker, other = line) and, rarely, SEV_FIRE_REPLY (pawn = who
 * answered, other = the same line), and writes EV_FIRE_REMARK. */
void sim_talk_tick(sim_t *sim, const world_t *world);
/* The line table talk.c chooses from, for the game's check that
 * the text table is in the same order: origin (0 anyone), and 1 for the
 * stable register. */
int sim_talk_line_origin(int line);
int sim_talk_line_stable(int line);
int sim_talk_line_replies(int line);
/* THE NIGHT'S STORY (tale.c): each person has SIM_TALE_NIGHTS parts to tell,
 * one a night, one person a night, to a leader sitting at the same lit fire
 * in the awake dark. */
#define SIM_TALE_NIGHTS 3
enum {
    TALE_NONE = 0,       /* not here, not now, or not one of ours */
    TALE_OPEN,           /* will tell the next part */
    TALE_ALL_TOLD,       /* has told the whole of it */
    TALE_TOLD_TONIGHT,   /* somebody has told one tonight */
    TALE_STORM,          /* the storm is blowing */
    TALE_MISSING,        /* one of the first of us is alive and not found */
    TALE_THIRSTY,        /* a need comes first, and which */
    TALE_HUNGRY,
    TALE_TIRED
};
int sim_tale_state(const sim_t *sim, const world_t *world, int p);
/* Tell the next part: marks it, writes EV_TALE, and returns which (0..), or
 * -1 if the state is not TALE_OPEN. */
int sim_tale_tell(sim_t *sim, const world_t *world, int p);
/* Cockles and samphire in store, and the living joined who eat them. */
uint32_t sim_colony_food(const sim_t *sim, const world_t *world);
uint32_t sim_colony_mouths(const sim_t *sim);
/* Whole days the store feeds the living colony (SIM_FOOD_PER_DAY a mouth),
 * rounded down; UINT32_MAX with nobody to feed. The stockpile's readout and
 * the food talk at the fire both read it. */
uint32_t sim_colony_food_days(const sim_t *sim, const world_t *world);

void sim_add_job(sim_t *sim, int32_t tile);
void sim_tick(sim_t *sim, world_t *world, sim_profile_t *prof);

/* IS THE BELL STILL HOLDING THIS PAWN? The one implementation of the release rules
 * together, exposed so instruments ask the SIMULATION rather than reimplementing
 * its rule.
 *
 * IT IS EXPOSED BECAUSE A COPY OF IT WAS ALREADY WRONG. `scenario.c` had its own
 * inline version of the release test for the held-count; a later rule added the
 * rising-tide hold to the real predicate and the copy did not follow, so the
 * count read ZERO while every pawn was in fact held. A parallel
 * copy of state logic that stopped being updated and looked exactly like state.
 *
 * The copy is deleted rather than guarded. */
int sim_recall_holds(const world_t *world, int pawn);

/* IS THIS TILE INSIDE A REFUGE RATHER THAN ON ITS RIM? Colonists need only be
 * inside the refuge spot, and a tile
 * is inside when its four neighbours are refuge too.
 *
 * EXPOSED FOR THE SAME REASON `sim_recall_holds` IS, and the reason is a filed
 * failure rather than a preference: an instrument that reimplements a rule
 * reports confidently from its own copy when the real one changes. A private
 * copy of the recall predicate once reported ZERO HELD while every pawn was
 * held. Instruments ask the simulation. */
int sim_refuge_interior(const world_t *world, int tile);

/* SHOULD THIS WAITING EXPLORER GO BACK OUT? The decide step.
 *
 * NON-ZERO to resume exploring, ZERO to hold where it is. `sim_recall_holds`
 * is the precedent for exposing a static rule this way -- an instrument the
 * harness cannot otherwise reach -- and unlike rules that live in `main.c`
 * this one CAN be tested, because `sim.c` is in `ISO_SRC` and `main.c` is not.
 *
 * `knowledge` IS ACCEPTED AND UNUSED, AND DELETING IT WOULD BE THE MISTAKE.
 * The design attaches a direction to the answer: the ledger/chronicle will
 * be part of this mechanism, based on colony knowledge. FUTURE TENSE, and
 * nothing of it is built.
 *
 * IT IS A PARAMETER RATHER THAN A LOOKUP BECAUSE THE CHRONICLE IS FILE-BACKED.
 * `chron_cursor_open` and `chron_tail` take a PATH; a per-tick per-pawn
 * decision cannot open a file. So whatever the colony knows must be gathered
 * once by a caller and PASSED IN -- this function receives knowledge and never
 * fetches it. That constraint was read out of `chron.h` rather than assumed,
 * and it is what fixes the shape of this signature.
 *
 * TODAY IT READS THE TIDE'S DIRECTION AND NOTHING ELSE, and that is not a
 * placeholder: it is the bell's own rule (they stay until the tide turns) --
 * applied to a second order. `recall_holds` makes the same test at the bell. */
/* ISSUE THE EXPLORE ORDER TO THE COLONY. Sets the order AND clears
 * every pawn's explore state, which is what lets a second order move colonists
 * who already answered the first -- `EXPLORE_DONE` is terminal until re-issued
 * and a bare flag write would leave them standing. */
void sim_explore_order(sim_t *sim);

/* The colony's standing order for danger (SIM_DANGER_*). A change records a
 * chronicle line (EV_DANGER_ORDER, actor = the leader, magnitude = the order)
 * and takes effect at the next way-home check. Returns false for an unknown
 * order or no change. */
bool sim_set_danger(sim_t *sim, uint8_t order);

int sim_explore_decide(const world_t *world, int pawn, const void *knowledge);

/* THE PLAYER'S BODY. `sim_set_leader` takes a pawn index, or -1 to hand
 * the pawn back to the job system. `sim_leader_hold` sets the held direction;
 * (0,0) is "no key down" and stops him at the end of the step he is taking.
 *
 * NEITHER MOVES ANYTHING. They record intent, and `sim_tick` spends it through
 * the SAME `advance_along_path` every AI pawn uses, and
 * the reason it is stated is that the cheap implementation is to
 * write `pawn->tile` here and skip the movement clock entirely. */
void sim_set_leader(sim_t *sim, int p);
void sim_leader_hold(sim_t *sim, int dcol, int drow);

/* THE FOUR BUTTONS, RESOLVED TO ONE DIRECTION (last pressed wins).
 *
 * THE GAME IS FOUR-DIRECTIONAL. `sim_leader_hold` is a convenience over this
 * -- it converts a cardinal pair to a button set and resolves it here -- so
 * there is ONE resolution and no caller can produce a diagonal facing or a
 * diagonal step, whatever it passes. */
void sim_leader_buttons(sim_t *sim, uint8_t dirs);

/* `sim_leader_pace` IS GONE. His walking clock was in REAL time and
 * everything else in the world was in GAME time; it is sim time now, like
 * every other pawn's. The removal is the API half of the change in
 * `step_jobless`. */

/* THE TILE HE IS FACING, or -1 if there is no leader or the faced tile is off
 * the map.
 *
 * IT IS NOT GATED ON WALKABILITY, deliberately. The menu offers the
 * verbs the tile SUPPORTS -- so a wall he is facing is a legitimate target for
 * "mine" and an illegitimate one for "walk", and that is the menu's judgement
 * to make rather than this function's. Returning -1 for unwalkable ground
 * would hide the mineable case, which is most of the game's work. */
int32_t sim_leader_faced_tile(const sim_t *sim, const world_t *world);

/* PLAYER-INITIATED WORK.
 *
 * THE LEADER IS ALREADY A WORKER, so this is not about making him one: he is
 * one of the colony, built from a `K_PAWN` tile with every role, carrying a
 * `job` field, bound by the water rules because they are written against
 * pawns. WHAT REMAINS IS THE DISTINCTION BETWEEN WORK HE WAS GIVEN AND WORK
 * THE PLAYER CHOSE: a job that begins because someone pointed at a tile,
 * rather than because `assign_jobs` handed it out on its ten-tick cadence.
 *
 * ONCE HE HOLDS IT, NOTHING NEW HAPPENS AND THAT IS THE POINT. `step_pawn`
 * dispatches on `pawn->job`, so a leader with a job walks to it, stands beside
 * it and mines it through the SAME path a colonist uses -- same speed, same
 * yield, same grade table. Whether the leader's work SHOULD differ is
 * unasked, and not inferred here, and nothing here infers it.
 *
 * THE CONTROLS GO QUIET WHILE HE WORKS, AND IT IS NAMED RATHER THAN
 * DISCOVERED. `leader_walk` runs from `step_jobless`, which is reached only
 * when `job < 0`. So giving him work suspends the held direction until the
 * work ends or is cancelled. Whether that is the right feel is a screen
 * question and belongs to the menu, which is where CANCEL gets
 * its meaning.
 *
 * NO INPUT BINDING AND NO MENU LIVE HERE. This is the simulation seam only.
 * The area-versus-tile question is untouched. */
typedef enum {
    PLAYER_JOB_OK = 0,
    PLAYER_JOB_NO_LEADER,     /* nobody is being driven */
    PLAYER_JOB_NOT_MINEABLE,  /* not a vein, or off the map */
    PLAYER_JOB_UNREACHABLE,   /* nowhere to stand, or no route from where he is */
    PLAYER_JOB_HELD,          /* a colonist already holds this one */
    PLAYER_JOB_NO_SLOT,       /* the job pool is full */
    PLAYER_JOB_NEEDS_MATERIAL, /* a camp tile, but the camp is not yet supplied */
    PLAYER_JOB_UNDER_WATER,   /* a vein the tide covers: dug only between tides */
    /* NIGHT'S FIVE, AND EACH ONE NAMES ITS OWN REASON.
     *
     * A hidden option teaches nobody. A tier that exists only in the
     * code is a rule the player meets as "nothing happened", so every closed
     * job says WHICH of the night numbers stopped it -- the missing blue, the
     * three lux at two metres, the 2.7 Hz flicker -- and the two that are
     * about WHERE he is say that instead. */
    PLAYER_JOB_NIGHT_COLOUR,   /* firelight has no blue: he cannot tell it apart */
    PLAYER_JOB_NIGHT_WORKSITE, /* he cannot see the whole of it at once */
    PLAYER_JOB_NIGHT_EDGE,     /* the flicker will not hold a moving edge */
    PLAYER_JOB_NIGHT_DARK,     /* away from the fire with no moon to work by */
    PLAYER_JOB_NIGHT_UNKNOWN   /* nobody has seen this ground, let alone in the dark */
} player_job_t;
/* NOT_MINEABLE now means "nothing he can work there" (no rock, tree or
 * supplied camp). The new name, for new code. */
#define PLAYER_JOB_NOT_WORKABLE PLAYER_JOB_NOT_MINEABLE

/* EVERY REFUSAL HAS ITS OWN VALUE, and that is a design rule rather than tidiness: a
 * refusal says WHY, in the message line, and a single false return would leave
 * the screen with nothing to say. */
player_job_t sim_player_job(sim_t *sim, world_t *world, int32_t tile);

/* Hands the leader's work back and returns the controls. The job goes to
 * JOB_OPEN with its designation STANDING, which is `release_job`'s ordinary
 * disposition -- so a cancelled job becomes an ordinary designation a colonist
 * may take, rather than vanishing.
 *
 * FILED, NOT DECIDED: whether cancelling should also UNDESIGNATE is a
 * design question left open. The less destructive of the two is taken
 * here: removing a mark the player made is a side effect nobody asked for,
 * and leaving it is what the designation verb already does. */
void sim_player_job_cancel(sim_t *sim);

/* End of run: records EV_ABANDONED for every job still blocked. A block that
 * resolved is not history; one that never did is. */
void sim_finalise(sim_t *sim);

/* Hash over SIM state, folded with the world's. The determinism instrument:
 * world_hash() alone would miss a divergence that only shows in pawn positions
 * or job ownership, which is precisely where arbitration lives. */
uint32_t sim_hash(const sim_t *sim, const world_t *world);

/* THE DESTINATION SET, MATERIALISED. Writes the tiles of every place in
 * `world` into `out`, up to `max`, and returns how many. One implementation,
 * used by the live fold and by anything measuring it -- so a captured S and
 * the S a pawn actually folded against cannot be two different sets. */
int sim_places_capture(const world_t *world, uint16_t *out, uint8_t *class_out,
                       int max);

/* WHAT A MEMBER OF S IS. Two classes since fog. */
#define S_PLACE     0u
#define S_FRONTIER  1u

/* PLACEHOLDER. WHAT A FRONTIER TILE COSTS AGAINST A PLACE.
 *
 * A frontier tile scores its distance-to-history PLUS this. This is one of
 * three options considered.
 *
 * NOT A FLAT SCORE. DERIVED, not measured: a constant
 * independent of history is identical for every pawn, so the whole colony ties
 * on the same frontier tile and the tie-break sends all of them to the lowest
 * tile index -- top-left, row-major. That is the risk the fold's own
 * comment already names, amplified from "ties often" to "always ties, across
 * every pawn".
 *
 * IT IS A CLAIM ABOUT THE SCORING LOOP AND THE DOCUMENTED TIE-BREAK, so it can
 * be wrong only by misreading them. The flat-score option was never built or
 * run.
 *
 * ADJACENT EVIDENCE, WHICH IS NOT CONFIRMATION. Criterion 8's run showed seven
 * pawns converging on index 0 of S through a DIFFERENT route -- the
 * empty-history short-circuit at `sim.c:935`, which returns index 0 without
 * scoring at all. That demonstrates the tie-break's pull toward the lowest
 * index is real. It does NOT demonstrate that a flat SCORE produces it, since
 * no score was computed. The two are separate claims and only the first has
 * been observed.
 *
 * NOT BARE DISTANCE (option c). A nearby frontier tile would then always beat
 * a distant store and disposition-at-rest would disappear.
 *
 * Falsifier, two-sided and both observable: too high and pawns never leave the
 * stores, so the map never opens and the exploration check fails; too low and they never
 * rest, so disposition-at-rest disappears and that check passes while the
 * colony does nothing else. */
#define FOLD_FRONTIER_BIAS 12

/* THE FOLD ITSELF, exposed so the determinism check can RE-EVALUATE it.
 *
 * It is public for one reason: both of its checks must run against
 * a SINGLE CAPTURED SET, and "pawn A's fold evaluated against pawn B's set" is
 * only a call with different arguments if a caller outside the tick loop can
 * make that call. A measurement that re-implemented the ranking would be
 * measuring a copy.
 *
 * Returns an INDEX INTO `places`, or -1. `ties_out` may be NULL; when given it
 * receives how many members shared the winning distance, and it never affects
 * the return value. Reads `memory` and `places` and nothing else -- no
 * position, no RNG, no state. */
int sim_idle_fold(const chron_event_t *memory, int n_memory,
                  const uint16_t *places, const uint8_t *classes,
                  const uint8_t *claims, int n_places, int *ties_out);

/* THE CLAIM PENALTY -- don't go where someone's already going.
 *
 * A tile scores lower if another pawn is already heading there. This is
 * utility discounting, the cheapest of three documented families;
 * partition-then-assign and multi-axis scoring were offered and not taken.
 *
 * THE SIGN INVERTS BETWEEN THE DESCRIPTION AND THIS CODE: it is a penalty
 * added here. In `sim_idle_fold` the LOWEST score wins, so "less desirable"
 * is a LARGER number. Written down because reading the phrase straight into
 * the comparison would invert the rule and produce a colony that CONVERGES on
 * claimed tiles -- the exact opposite behaviour, and one that would still pass
 * a check asking only whether the term changed anything.
 *
 * TUNED -- CHOSEN BECAUSE IT WORKS, NOT DERIVED, AND FREE TO MOVE WITHOUT
 * ASKING. A magnitude that works is fine; the aim is to avoid picking a number
 * and then spending days making everything fit around it. So this is NOT
 * `PLACEHOLDER`-pending-a-decision. **It may be moved by anyone whose
 * measurement says to move it.** What it may NOT be is banked as derived.
 *
 * Chosen at twice `FOLD_FRONTIER_BIAS` so a claimed frontier loses to an
 * unclaimed one across a wider distance gap than the frontier/store trade
 * itself. NO ARITHMETIC IS OFFERED FOR THAT: it is a starting value, not a
 * derivation.
 *
 * FALSIFIED BY, two-sided and both observable: TOO LOW and pawns still
 * pile onto the same tile, so the claim rate is a small fraction of decisions
 * and coverage does not move; TOO HIGH and a claimed tile is never chosen
 * even when it is the only sensible one, so mean distance climbs while
 * coverage does not follow it. */
#define FOLD_CLAIM_PENALTY 24

/* HOW HARD AN EXPLORER IS HELD TO ITS OWN BEARING. PLACEHOLDER.
 *
 * **THE MECHANISM.** The goal is a different direction for each explorer;
 * **that names no method.** The method chosen is: each
 * explorer carries a HEADING taken from its roster index, and a frontier tile
 * is scored by distance from **that explorer's own tile**, less this penalty
 * for every 45-degree step the tile's bearing sits away from the heading.
 *
 * THE ANCHOR, STATED EXPLICITLY. **The anchor is
 * each explorer's OWN CURRENT TILE, and it MOVES with the pawn.** That is
 * chosen, not inherited: a heading is a direction to walk FROM WHERE YOU ARE,
 * so a moving origin is the coherent one here -- unlike the earlier mechanism, where one
 * shared origin drifting made "furthest" mean something different every
 * tick. **The colony has no stored start tile and this mechanism does not add
 * one**; that is a `sim_t` field and therefore the save format, which is a
 * separate decision.
 *
 * THE HEADING IS THE ROSTER INDEX AND THAT IS ALSO A CHOICE. It needs no
 * new state, survives a save because it is derived rather than stored, and is
 * deterministic. **It is arbitrary in one way that matters: it does not look at
 * the map**, so two explorers can be sent toward the same wall.
 *
 * IN THE SAME UNITS AS `FOLD_CLAIM_PENALTY` -- tiles of Manhattan distance --
 * deliberately, so the two terms can be compared rather than merely coexisting.
 * Mismatch runs 0 to 4, so the worst bearing costs four times this.
 *
 * NO ARITHMETIC IS OFFERED FOR THE VALUE. It is a starting value, not a
 * derivation.
 *
 * FALSIFIED BY, two-sided and both observable: TOO LOW and every
 * explorer still converges on the single furthest tile, so the
 * largest-sector share does not fall; TOO HIGH and an explorer holds a bearing
 * into stone or water and stops finding anything, so the gain falls while
 * the share improves -- which is why the check gates BOTH. */
#define EXPLORE_BEARING_PENALTY 40 /* PLACEHOLDER */

/* ======================================================================
 * FIRST TIDE -- the slice's public sim API: the game layer calls these and
 * reads the fields named there.
 * ====================================================================== */

/* STRANGERS AND THE RALLY. Pawn 0 is the leader-to-be and starts joined; the
 * rest wake as strangers (two of them now, six once). */
/* How near (tiles, any direction, diagonals count) the leader must be to rally.
 * Two, not one: people are drawn two tiles tall, so a stranger two tiles below
 * or above him already looks touching, and an idle one may still be finishing
 * a step. */
#define SIM_RALLY_REACH 2   /* TUNE */
int  sim_pawn_at(const sim_t *sim, int32_t tile);  /* living pawn on tile, or -1 */
bool sim_can_rally(const sim_t *sim, int pawn);    /* stranger within SIM_RALLY_REACH of the leader */
bool sim_rally(sim_t *sim, world_t *world, int pawn); /* joins; SEV_RALLIED + chronicle */
void sim_join_all(sim_t *sim);  /* harness: every pawn joined (the pre-slice colony) */
/* A STRANGER KEEPS ITSELF ALIVE. Its needs drain like anyone's.
 * It drinks at seeps, forages cockles and samphire, eats what it holds, fells
 * a tree for three wood and lights ITS OWN fire, and sleeps by it or on dry
 * ground -- all by the colonists' needs seam, from what IT has seen. It takes
 * no job, no stockpile, and nothing the colony has marked. It can die before
 * it is found. */
int32_t sim_stranger_fire(const sim_t *sim, int p);  /* its fire's tile, or -1 */
/* A dead stranger's body, found: 1 once a colonist has seen it. What killed
 * it is `sim_pawn_death_need` (a need) or -1 with `drown` run out (the sea). */
bool    sim_body_found(const sim_t *sim, int p);

/* WORK AND DESIGNATION. `sim_player_job` (above) DIGs a clay bed, CUTs reeds,
 * CHOPs a tree, QUARRYs rock (JOB_KIND_MINE) and BUILDs on a supplied camp
 * tile. This says which of those the faced tile would start, or -1 for none --
 * the menu offers the verb from it. */
int  sim_player_job_kind(const sim_t *sim, const world_t *world, int32_t tile);
/* WORK IN HAND, for the progress bars: the JOB_KIND_* pawn `p` is working
 * where it stands (the job's tile is sim->job[pawn.job].tile), or -1 when it
 * is walking or has no work; `pct` gets how far along it is, 0..100 (a
 * build reads the camp's progress). `sim_leader_work` asks it of the leader,
 * for the message line. */
int  sim_pawn_work(const sim_t *sim, const world_t *world, int p, int *pct);
int  sim_leader_work(const sim_t *sim, const world_t *world, int *pct);
/* One tile, one designation (DESIG_*). DIG needs a clay bed, CUT reeds,
 * QUARRY (DESIG_MINE) rock, CHOP a tree, STOCK/REFUGE open floor outside the
 * camp; NONE clears the mark and any unowned job there. Returns 1 if applied. */
int  sim_designate(sim_t *sim, world_t *world, int32_t tile, uint8_t desig);
void sim_add_job_kind(sim_t *sim, int32_t tile, uint8_t kind);

/* MATERIALS. Total of one ITEM_* lying on stockpile tiles. */
uint32_t sim_colony_stock(const sim_t *sim, const world_t *world, int kind);
/* What a pawn has in hand: ITEM_* (ITEM_NONE if empty), and how many. */
uint8_t  sim_pawn_carry_kind(const sim_t *sim, int pawn);

/* THE CAMP. `sim_camp_check` returns CAMP_OK or a CAMP_ERR_* reason for a camp
 * centred on `centre`; materials are not a condition. `sim_place_camp` places
 * the 3x3 blueprint if the check passes (SEV_CAMP_BEGUN). */
int  sim_camp_check(const sim_t *sim, const world_t *world, int32_t centre);
bool sim_place_camp(sim_t *sim, world_t *world, int32_t centre);
/* WHETHER THE COLONY IS READY FOR A CAMP: its first wood, stone, clay and
 * reed produced, a fire lit, everyone on the island rallied, and one high
 * water watched. The menu offers BUILD CAMP and the fire's talk points at it
 * on this one answer. Not a condition of `sim_place_camp`. */
bool sim_camp_gate_open(const sim_t *sim);
bool sim_is_camp_tile(const sim_t *sim, int32_t tile);
/* How many of the seven have been found: joined at some point, the leader
 * counted, the dead still counted. The goal reads it and so does the camp's
 * recipe, which is why it is one function and not two counts. */
int  sim_colony_found(const sim_t *sim);
/* THE COLONY IS THE FOUND PEOPLE, and the run is over only when
 * every one of them is dead; strangers nobody found do not keep it going.
 * This counts the living found, the leader included. */
int  sim_colony_living(const sim_t *sim);
/* WHO LEADS WHEN THE LEADER DIES: the living found person longest
 * in the colony (earliest `joined_tick`, then the lowest index), or -1 if
 * nobody is left. THE ONE PLACE THE RULE LIVES, so the colony's assent can
 * replace it without touching the death path that calls it. */
int  sim_successor(const sim_t *sim);
/* The recipe for THIS colony's camp: 0 for ITEM_NONE. See SIM_CAMP_WOOD. */
int  sim_camp_need(const sim_t *sim, int item);
bool sim_camp_supplied(const sim_t *sim);  /* every material delivered */
bool sim_camp_building(const sim_t *sim);  /* the camp, or its windbreak, is going up */
bool sim_can_screen(const sim_t *sim);     /* a finished camp with no windbreak yet */
bool sim_begin_screen(sim_t *sim);

/* THE TIDE, AS THE GAUGE READS IT. */
typedef struct {
    int      rising;          /* 1 while the water comes in */
    uint32_t ticks_to_high;   /* until the next high water (0 at the turn) */
    int      next_is_spring;  /* the next high water is a spring high */
    uint32_t ticks_to_spring; /* until the next SPRING high water */
} sim_tide_gauge_t;
void     sim_tide_gauge(const world_t *world, sim_tide_gauge_t *out);
/* ALL FOUR TAKE THE WORLD, because all four are arithmetic on the SITE's
 * period, spring period and half-cycle. They took none before and were
 * arithmetic on macros. */
uint32_t sim_first_spring_high_tick(const world_t *world);  /* a run's first spring high */
uint32_t sim_goal_spring_tick(const world_t *world);        /* the first spring high the goal counts */
/* The two danger timings, as fractions of the site's fastest band step. */
uint32_t sim_home_warn_ticks(const world_t *world);
uint32_t sim_last_dig_ticks(const world_t *world);

/* WHAT THE COLONY HAS LEARNED OF THE TIDE, and how much of it there is
 * to learn. `sim_sea_learned` is the last stage and keeps its name and its
 * signature: it is what the gauge's PREDICTION half has always asked. */
int      sim_tide_stage(const sim_t *sim);          /* SIM_TIDE_* */
bool     sim_sea_learned(const sim_t *sim, const world_t *world);
/* The highest waterline anybody watched (0 before any). Provisional by
 * construction: a bigger spring beats it, and raises it. */
uint8_t  sim_high_water_mark(const sim_t *sim);
/* Which of the three sentences the colony can say. Meaningless before
 * SIM_TIDE_RHYTHM; the game turns it into words. */
enum {
    SIM_RHYTHM_ONE_A_DAY = 0,  /* diurnal */
    SIM_RHYTHM_TWO_EVEN,       /* semidiurnal */
    SIM_RHYTHM_TWO_UNEQUAL,    /* mixed: the diurnal inequality */
    SIM_RHYTHM_COUNT
};
int      sim_tide_rhythm(const world_t *world);

/* THE TIDE POLE: sited, supplied, raised, and taken by the sea.
 *
 * It is the camp's shape at a quarter the size, and deliberately so: the
 * colony already knows how to supply a blueprint and the player already knows
 * how to place one. */
int  sim_pole_check(const sim_t *sim, const world_t *world, int32_t tile);
bool sim_place_pole(sim_t *sim, world_t *world, int32_t tile);
int  sim_pole_need(int item);          /* the bill, by ITEM_*; 0 for the rest */
bool sim_pole_supplied(const sim_t *sim);
bool sim_pole_stands(const sim_t *sim);   /* POLE_UP: the gauge has something to read */
/* What it says about the water now. Fills `out` and returns its `reading`;
 * POLE_READ_NONE with no pole standing. */
int  sim_pole_read(const sim_t *sim, const world_t *world, sim_pole_read_t *out);

/* FRESH WATER, AND THE SEAM FOR IT.
 *
 * NOBODY CARRIES WATER. There are no vessels, so a drink is always a WALK TO A
 * SOURCE and back -- a seep is a place on the map the colony has to keep
 * reaching, several times a day, whatever the tide is doing. That is the whole
 * cost of thirst in this chunk, and it is deliberately the obvious half of the
 * system: the missing half is a vessel, and when one exists it turns a walk
 * into a haul and nothing else here has to change.
 *
 * SALT WATER IS NOT WATER. `sim_seep_drinkable` is the one question, and it is
 * false while the sea is standing on a seep and for `SIM_SEEP_CLEAR_TIDES`
 * high tides after it has gone: the salt does not leave with the water. A seep
 * above the spring high is only ever reached by a storm, whose rain washes it
 * out as the wind drops; the generator's playability floor guarantees one. */
#define SIM_SEEP_CLEAR_TIDES   2u   /* TUNE: high tides before the salt is out */

/* Is this seep index drinkable now? */
bool sim_seep_drinkable(const world_t *world, int k);
/* The nearest drinkable seep `from` can walk to, or -1. */
int  sim_nearest_seep(const world_t *world, int from);
/* THE NEAREST FOOD A PAWN COULD EAT: a dry tile, reachable, with cockles or
 * samphire on it, stockpiled or loose. -1 if none.
 *
 * IT EXISTS FOR THE HARNESS, and that is worth saying plainly. `dev: needs`
 * already tells it where the nearest WATER is, because water is a place on the
 * map and a player can see it; food is the same kind of question and the
 * harness was left to guess at the stockpile's geometry instead. It guessed
 * wrong for a whole playtest: seed 7's leader starved at tick 28,001 with
 * fifteen food in the world. Nothing in the sim reads this. */
int  sim_nearest_food(const sim_t *sim, const world_t *world, int from);

/* THE NEAREST WOOD A PAWN COULD PICK UP: a dry tile,
 * reachable, with wood on it, stockpiled or loose. -1 if none. Same reason as
 * `sim_nearest_food` above, same guarantee: IT EXISTS FOR THE HARNESS, and no
 * sim rule reads it. */
int  sim_nearest_wood(const sim_t *sim, const world_t *world, int from);

/* Is this tile a drinkable seep -- the renderer's and the menu's question. */
bool sim_seep_here(const world_t *world, int32_t tile);

/* THE FIRE. `sim_fire_check` answers FIRE_OK or a FIRE_ERR_*, so a
 * refusal can say why; `sim_light_fire` takes the wood and lights it.
 * The wood comes from the leader's own hands first and then from the tile he
 * faces, which is the rule for everything else he does with his hands. */
int  sim_fire_check(const sim_t *sim, const world_t *world, int32_t tile);
/* How much wood he could light it with: in his hands, there, or in reach. */
int  sim_fire_wood(const sim_t *sim, const world_t *world, int32_t tile);
bool sim_light_fire(sim_t *sim, world_t *world, int32_t tile);
/* Where LIGHT FIRE on `tile` would put it: there, or when something stands in
 * the way (the stump of the tree he has just cut), the nearest clear tile he
 * can reach. `tile` again when there is none, so the check still says why. */
int32_t sim_fire_spot(const sim_t *sim, const world_t *world, int32_t tile);
/* More wood from the leader's hands onto the fire he is facing. */
bool sim_feed_fire(sim_t *sim, int32_t tile);
/* Is there a fire burning anywhere -- the loose one or the camp's hearth? */
bool sim_any_fire_lit(const sim_t *sim);
/* Is `tile` AT a lit fire: within SIM_HEARTH_R of a finished camp whose hearth
 * burns, or within SIM_FIRE_R of the loose fire while it burns. This is the
 * one question the needs ask, and it used to be `camp done && hearth lit`. */
bool sim_at_fire(const sim_t *sim, int32_t tile);
/* The loose fire's tile while it burns, else -1 (the renderer draws it). */
int32_t sim_fire_tile(const sim_t *sim);
/* The finished camp's hearth tile, east of its centre, lit or cold; else -1. */
int32_t sim_hearth_tile(const sim_t *sim);
/* Does a fire burn ON `tile`: the loose fire, a stranger's own, or the lit
 * hearth? The leader will not step onto one. */
bool sim_fire_burns_on(const sim_t *sim, int32_t tile);
/* True where the spring tides reach: below the spring-high band. This is the
 * SITE'S OWN TRUTH and stays that: the water, the drift, the way-home map and
 * the dev counters read it. What the colony BELIEVES is the pair below. */
bool     sim_spring_reaches(const world_t *world, int32_t tile);

/* SAFE GROUND IS WHAT THE COLONY KNOWS.
 *
 * Safe ground is what the colony KNOWS, not what is true.
 * The bell sends people to the highest water they have actually seen plus a
 * margin, and the camp refuses on the same basis. "Safe means above the
 * spring high" still holds; this is the colony's own idea of where the
 * spring high is, which is one scalar.
 *
 * `sim_safe_band` is the lowest band the colony calls safe: the high-water
 * mark plus `SIM_SAFE_MARGIN`. It is 0 -- everywhere looks safe -- until the
 * colony has watched one high water, which is the intended consequence:
 * a colony that has not looked at the sea has no idea where it
 * comes to, and the local retreat instinct is all that is left. */
uint8_t  sim_safe_band(const sim_t *sim);
bool     sim_believed_safe(const sim_t *sim, const world_t *world, int32_t tile);

/* WHAT THE COLONY KNOWS OF ITS WORLD, RAISED BY THE SIM.
 *
 * `overworld_t.know` is the saved record of how much of each island the colony
 * has. It used to be written once, by `overworld_know_from` on the first
 * morning, and everything the colony learned afterwards was worked out by the
 * CHART each time it was opened -- so a name was a reading of the fog rather
 * than something the colony had done, and none of it survived a save.
 *
 * `sim_world_known` (sim.c, every `SIM_CHART_EVERY` ticks) raises it, and only
 * ever raises it:
 *   - the HOME island reaches `OVERWORLD_SKETCHED` when the colony holds
 *     `SIM_HOME_NAME_PCT` of its land, which is the moment it names its shore
 *     (`EV_SHORE_NAMED`, `SEV_SHORE_NAMED`);
 *   - every OTHER island takes the best quality the colony's eye has ever
 *     reached (`overworld_quality_from`), so seeing one from the ridge is a
 *     thing that HAPPENED and not a thing that is true while somebody is
 *     standing there.
 *
 * MONOTONIC: a death can pull the shape of a place back into
 * fog -- the per-tile fog contracts -- but it cannot un-name it,
 * because naming is an act the colony performed and the chart is a
 * record from the first day.
 *
 * The two readings the chart also wants, exported so both read one number. */
int      sim_home_known_pct(const world_t *world);   /* 0..100 of the home island's land */
uint16_t sim_colony_eye_dm(const world_t *world);    /* highest ground it holds, tenths of a metre */

/* THE NEEDS. */
/* A need's level, 0..100. */
int  sim_need_pct(const sim_t *sim, int p, int need);
/* A need below SIM_NEED_LOW: the pawn walks and works slower. */
bool sim_pawn_weary(const sim_t *sim, int p);
/* The finished camp's hearth has fire. */
bool sim_hearth_lit(const sim_t *sim);
/* What a pawn is doing about its needs where it stands (NEED_ACT_*), or
 * NEED_ACT_NONE, including while it walks there. */
int  sim_pawn_need_act(const sim_t *sim, int p);
/* The leader's HERE verbs. `act` is NEED_ACT_EAT (food within arm's reach or
 * at the stockpile, raw; at a lit hearth with food in stock, cooked) or NEED_ACT_SLEEP (at the camp's hut; before it stands, on dry
 * ground the spring tides never reach). `sim_leader_can_need` says whether it
 * applies where he stands; `sim_leader_need` starts it. It goes on until the
 * need is met, and B (sim_player_job_cancel) or a step ends it. */
/* Where a thirsty or hungry leader would go if left alone, and for which
 * NEED_ACT_*; -1 when nothing is low or the colony has nowhere to send him. */
int32_t sim_leader_errand(const sim_t *sim, const world_t *world, int *act);

/* The best spring the colony has seen, and how it stands now, whether or not
 * the leader would go there by himself: the best state wins, then the nearest.
 * -1 and SPRING_NONE when none has been seen. */
enum { SPRING_NONE = 0, SPRING_SALT, SPRING_UNDER, SPRING_CUT_OFF, SPRING_FRESH };
int32_t sim_leader_spring(const sim_t *sim, const world_t *world, int *state);
bool sim_leader_can_need(const sim_t *sim, const world_t *world, int act);
/* A seep within his reach: 1 fresh, -1 salt, 0 none. */
int  sim_leader_water(const sim_t *sim, const world_t *world);
bool sim_leader_need(sim_t *sim, world_t *world, int act);

/* THE LEADER CARRIES AND HAULS. He lifts a pile with his own hands and
 * holds it exactly as a colonist does -- one kind at a time, up to
 * SIM_HAUL_CAP, saved and hashed with him -- but nothing moves him for it:
 * he is never handed a haul job, so his load rides wherever the player walks
 * and only he puts it down.
 *
 * `sim_leader_pick_kind` is the ITEM_* on `tile` he could lift (what he
 * already holds, else the first there in ITEM_* order), or ITEM_NONE.
 * `sim_leader_put_kind` says what putting it down at `tile` would do; pass
 * tile = -1 for "on the ground where he stands", which is also the answer
 * when the faced tile takes nothing. The ground is always the nearest DRY
 * open floor, so a load is never dropped into the water. His hands reach his
 * own tile and the ring around it -- the HERE menu's faced tile -- and no
 * further. */
enum {
    LEADER_PUT_NONE = 0,   /* his hands are empty */
    LEADER_PUT_GROUND,     /* a loose pile on dry ground by his feet */
    LEADER_PUT_STOCK,      /* into the stockpile tile */
    LEADER_PUT_CAMP,       /* the camp's delivered materials */
    LEADER_PUT_HEARTH      /* wood on the finished camp's fire */
};
int  sim_leader_pick_kind(const sim_t *sim, const world_t *world, int32_t tile);
bool sim_leader_pick_up(sim_t *sim, world_t *world, int32_t tile);
int  sim_leader_put_kind(const sim_t *sim, const world_t *world, int32_t tile);
bool sim_leader_put_down(sim_t *sim, world_t *world, int32_t tile);
/* The NEED_* that killed a dead pawn, or -1 (alive, or another death). */
int  sim_pawn_death_need(const sim_t *sim, int p);
/* Ends a pawn's errand for its needs. */
void sim_need_cancel(sim_t *sim, int p);

#endif /* TW_SIM_SIM_H */
