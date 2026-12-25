/* THE BIG STORM, AND THE ONES AFTER IT.
 *
 * THE FIRST IS NOT ROLLED. Once the colony has come through its first spring
 * tide with a camp standing, one storm is set down on a tide of its own: a
 * spring at least SIM_STORM_SIGN_DAYS away so its signs can be seen. It comes
 * in any season, so the story is as long on a warm coast as on a cold one.
 * Later storms come from weather.c's daily roll and keep to their season.
 *
 * A STORM IS A NAMED TIDE. `tide.surge_cycle` is the cycle and
 * `tide.surge_high` the height that cycle's water rises to, so everything that
 * asks the tide a question (the drift, the way home, the pole) gets the
 * storm's answer without knowing there is a storm.
 *
 * WORLD: that the sea can stand higher than the moon alone puts it. SITE:
 * which quarters storm (weather.c). RUN: which tide. */

#include "geom.h"
#include "sim.h"
#include "sim_slice.h"
#include "site.h"
#include "tide.h"
#include "world.h"

/* Ticks from now to the high water of a cycle still ahead. */
static uint32_t ticks_to_high(const world_t *world, uint32_t cycle)
{
    return ((cycle - world->tide.cycle) * (uint32_t)world->site.cycle_ticks)
           + site_half_ticks(&world->site) - world->tide.phase;
}

static int at_night(uint32_t tick)
{
    return ((tick % SIM_DAY_TICKS) >= SIM_SUNSET_TICK) ? 1 : 0;
}

static void set_down(world_t *world, uint32_t cycle)
{
    world->tide.surge_cycle = cycle;
    world->tide.surge_high  = (uint8_t)(world->site.tide_bands + SIM_SURGE_BANDS);
}

/* THE FIRST STORM'S TIDE. It wants a spring, because that is the tide the
 * colony already fears, and it wants the dark. Where the spring's own high
 * falls by day, the high beside it is taken instead: the surge is the
 * weather's and does not need the moon. A coast with one tide a day can go
 * weeks without a high at night; there it looks a few days further and then
 * the first spring stands. */
static void arm_first(sim_t *sim, world_t *world)
{
    uint32_t c0    = world->tide.cycle;
    uint32_t found = 0u;
    uint32_t first = 0u;   /* ticks to the first spring that would do */
    uint32_t c;

    for (c = c0 + 1u; c < c0 + SIM_STORM_SCAN; ++c) {
        uint32_t left = ticks_to_high(world, c);
        uint32_t k;

        if (left < (SIM_STORM_SIGN_DAYS * SIM_DAY_TICKS)) { continue; }
        if ((found != 0u) && (left > (first + (SIM_STORM_DARK_DAYS * SIM_DAY_TICKS)))) { break; }
        if (site_cycle_is_spring(&world->site, c, world_moon_at_cycle(world, c)) == 0) { continue; }
        if (found == 0u) { found = c; first = left; }
        for (k = 0u; k < 2u; ++k) {
            if (at_night(sim->tick + ticks_to_high(world, c + k)) != 0) {
                set_down(world, c + k);
                return;
            }
        }
    }
    if (found != 0u) { set_down(world, found); }
}

/* A LATER STORM: tomorrow's roll, on tomorrow's last high water. */
static void arm_rolled(sim_t *sim, world_t *world)
{
    uint32_t want = (sim->tick / SIM_DAY_TICKS) + 1u;
    uint32_t c0   = world->tide.cycle;
    uint32_t pick = 0u;
    uint32_t c;

    if (sim_storm_tomorrow(sim, world) == SIM_STORM_NONE) { return; }
    for (c = c0 + 1u; c < c0 + 8u; ++c) {
        uint32_t day = (sim->tick + ticks_to_high(world, c)) / SIM_DAY_TICKS;

        if (day == want) { pick = c; }
        if (day > want)  { break; }
    }
    if (pick != 0u) { set_down(world, pick); }
}

uint32_t sim_storm_ticks(const world_t *world)
{
    const tide_t *t = &world->tide;

    if ((t->surge_high == 0u) || (t->cycle > t->surge_cycle)) { return SIM_STORM_NO_TICKS; }
    if ((t->cycle == t->surge_cycle) && (t->phase >= site_half_ticks(&world->site))) {
        return SIM_STORM_NO_TICKS;
    }
    return ticks_to_high(world, t->surge_cycle);
}

unsigned sim_storm_signs(const world_t *world)
{
    uint32_t left = sim_storm_ticks(world);

    if (left > (SIM_STORM_SIGN_DAYS * SIM_DAY_TICKS)) { return 0u; }
    return (unsigned)(SIM_STORM_SIGN_DAYS - ((left - 1u) / SIM_DAY_TICKS));
}

/* The first storm waits for the first spring tide's chapter to close. A leader
 * with nobody left alive can never close it, and a colony that never finds
 * everyone or never builds may not: the sea comes for them all the same. */
static int first_is_due(const sim_t *sim)
{
    if (sim->goal != 0u) { return 1; }
    if ((sim->spring_highs >= (uint16_t)SIM_GOAL_FIRST_SPRING) &&
        (sim_colony_found(sim) >= sim->pawn_n) && (sim_colony_living(sim) <= 1)) { return 1; }
    return (sim->tick >= (SIM_STORM_ANYWAY_DAYS * SIM_DAY_TICKS)) ? 1 : 0;
}

void sim_storm_at_high(sim_t *sim, world_t *world)
{
    if (sim->run_over != (uint8_t)SIM_RUN_ON) { return; }
    if (world->tide.surge_high != 0u) {
        if (world->tide.cycle == world->tide.surge_cycle) {
            if (sim->storms_lived < 255u) { sim->storms_lived++; }
            if (world->tide.surge_high > sim->storm_mark) {
                sim->storm_mark = world->tide.surge_high;
            }
        }
        return;
    }
    if (sim->storms_lived == 0u) {
        if (first_is_due(sim) != 0) { arm_first(sim, world); }
    } else {
        arm_rolled(sim, world);
    }
}

/* ---- the night of it ---------------------------------------------------- */

bool sim_storm_blowing(const world_t *world)
{
    const tide_t *t    = &world->tide;
    uint32_t      half = site_half_ticks(&world->site);
    uint32_t      p    = (uint32_t)t->phase;

    return (t->surge_high != 0u) && (t->cycle == t->surge_cycle) &&
           ((p + SIM_BLOW_BEFORE) >= half) && (p < (half + SIM_BLOW_AFTER));
}

static void storm_begins(sim_t *sim)
{
    int k;

    sim->storm_on       = 1u;
    sim->storm_fire_out = (uint8_t)((sim_hearth_lit(sim) || (sim->fire.fuel > 0u))
                                        ? STORM_FIRE_KEPT : STORM_FIRE_NONE);
    for (k = 0; k < ITEM_KINDS; ++k) { sim->storm_took[k] = 0u; }
    sim_tell(sim, (uint8_t)SEV_STORM_BLOWS, sim_speaker(sim), sim->camp.centre, 0);
    sim_chron(sim, (uint8_t)EV_STORM_BLOWS, sim->leader, -1, sim->camp.centre, 0);
}

/* What is said as the light goes: a sign of tomorrow's storm, by people who
 * have been through one; or, until the windbreak is begun, what the wind is
 * doing to the hearth, which says what it is for before anyone needs it. */
static void at_sunset(sim_t *sim, const world_t *world)
{
    uint32_t day = sim->tick / SIM_DAY_TICKS;
    int      who = sim_speaker(sim);

    if (who < 0) { return; }
    if ((sim->storms_lived != 0u) && (sim_storm_ticks(world) <= (SIM_DAY_TICKS + (SIM_DAY_TICKS / 2u)))) {
        sim_tell(sim, (uint8_t)SEV_STORM_SIGN, who, sim->pawn[who].tile, (int16_t)(day % 3u));
        return;
    }
    if ((sim->goal != 0u) && sim_can_screen(sim) && (sim->storm_on == 0u)) {
        sim_tell(sim, (uint8_t)SEV_SCREEN_WANTED, who, sim->camp.centre, 0);
    }
}

void sim_storm_tick(sim_t *sim, const world_t *world)
{
    uint32_t clock = sim->tick % SIM_DAY_TICKS;

    sim->blowing = sim_storm_blowing(world) ? 1u : 0u;
    sim->camp.wet = ((sim->camp.centre >= 0) &&
                     (world_water_depth(world, (int)sim->camp.centre) != 0u)) ? 1u : 0u;
    if (sim->run_over != (uint8_t)SIM_RUN_ON) { return; }
    if ((sim->blowing != 0u) && (sim->storm_on == 0u)) { storm_begins(sim); }
    if (clock == SIM_SUNSET_TICK) { at_sunset(sim, world); }
    /* THE MORNING AFTER: the first daylight with the wind down. */
    if ((sim->storm_on != 0u) && (sim->blowing == 0u) && (clock < SIM_SUNSET_TICK)) {
        int living = sim_colony_living(sim);

        sim->storm_on = 0u;
        if (sim->storm_mornings == 0u)  { sim->card_owed |= (uint8_t)CARD_OWED_STORM; }
        if (sim->storm_mornings < 255u) { sim->storm_mornings++; }
        sim_tell(sim, (uint8_t)SEV_STORM_PASSED, sim->leader, sim->camp.centre, (int16_t)living);
        sim_chron(sim, (uint8_t)EV_STORM_PASSED, sim->leader, -1, sim->camp.centre, (int16_t)living);
    }
}
