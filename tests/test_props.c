/* STANDING OBJECTS ARE PLACED, AND PLACED WHERE NOTHING CAN MOVE THEM.
 *
 * THE OBSERVABLE THAT WOULD BE ABSENT IF THE RULE NEVER RAN IS THE COUNT.
 * `worldgen_prop_at` returning PROP_NONE for every tile is a valid pure
 * function, compiles clean, renders a map with no props on it, and passes
 * every other check in this suite -- `make check` never runs the render path,
 * so a silently empty world is invisible to everything except a
 * person looking at the device. This test is the thing that would notice.
 *
 * AND THE SECOND HALF IS THE ONE THAT PROTECTS THE DERIVATION. Props are
 * derived rather than stored, which is only safe while their
 * inputs are stable. `band` is stable; `kind` is NOT -- mining rewrites it.
 * The band window is chosen so mining cannot reach it, and this asserts that
 * separation with the map's actual numbers rather than trusting the reasoning
 * that produced it. */

#include <stdio.h>

#include "arena.h"
#include "sim.h"
#include "tide.h"
#include "world.h"
#include "worldgen.h"

static int fail(const char *what)
{
    (void)printf("    FAIL: %s\n", what);
    return 1;
}

/* THREE SEEDS MEANS THREE NUMBERS -- after a draft quoted a range that
 * excluded two of the three values it was drawn from. Each seed reports its
 * own counts below; none is averaged and no range is offered.
 *
 * WHAT MULTIPLE SEEDS DO AND DO NOT BUY HERE. The MINING SEPARATION is not
 * tested by sampling at all -- it is a compile-time assertion in worldgen.c,
 * because `grow_blob` bounds veins by construction and no number of seeds
 * could prove what the constants already decide.
 *
 * AN EARLIER VERSION OF THIS PARAGRAPH DECLINED TO TEST ON THE STRENGTH OF AN
 * ASSERTION THAT HAD GONE INERT. It said veins are bounded at
 * `TW_VEIN_BAND`. They are now bounded at `worldgen_vein_band`, and
 * the assertion in worldgen.c still named the constant -- so the test cited a
 * guard, and the guard checked a quantity nothing used. NEITHER WAS COVERING
 * THE SEPARATION AND TOGETHER THEY READ AS TWO THINGS COVERING IT. The
 * assertion is now written on the live expression. What the
 * seeds test is EXTENT: whether the window holds enough ground to carry the
 * question at a world other than the one it was designed against. */
static const uint32_t SEEDS[] = { 1234u, 99u, 7u };

static int check_seed(world_t *world, uint32_t seed)
{
    int  i;
    int  trees = 0;
    int  shrubs = 0;
    int  eligible = 0;
    int  highest_vein = -1;
    int  lowest_prop = WORLD_BANDS_MAX;
    int  rc = 0;

    arena_reset();
    if (!world_init(world, seed)) { return fail("world_init refused"); }
    worldgen_build(world);

    for (i = 0; i < WORLD_CELLS; ++i) {
        uint16_t band = world_band(world, i);
        uint8_t prop = worldgen_prop_at(world, i);

        if ((world->kind[i] == (uint8_t)K_FLOOR) &&
            (band > (uint16_t)world->site.tide_bands) &&
            (band < (uint8_t)11u)) {
            eligible++;
        }
        if (world->kind[i] == (uint8_t)K_VEIN) {
            if ((int)band > highest_vein) { highest_vein = (int)band; }
        }
        if (prop == (uint8_t)PROP_TREE)  { trees++; }
        if (prop == (uint8_t)PROP_SHRUB) { shrubs++; }
        if ((prop != (uint8_t)PROP_NONE) && ((int)band < lowest_prop)) {
            lowest_prop = (int)band;
        }
    }

    (void)printf("      seed %6u: %4d eligible, %3d trees, %3d shrubs, "
                 "%3d total; lowest prop band %d, highest vein band %d\n",
                 (unsigned)seed, eligible, trees, shrubs, trees + shrubs,
                 lowest_prop, highest_vein);

    if ((trees + shrubs) == 0) {
        rc |= fail("no props placed -- the rule ran and produced nothing, "
                   "which renders as a map with no standing objects and is "
                   "invisible to every other check");
    }
    /* BOTH kinds, because one kind is a rule that picked a constant and the
     * variety is what this is looking at. */
    if ((trees == 0) || (shrubs == 0)) {
        rc |= fail("only one prop kind appears -- the selecting bit is not "
                   "doing anything");
    }
    /* THE TIDE SEPARATION: nothing may sit where water reaches, or props
     * would appear to flicker as the tide covers and uncovers them. */
    if (lowest_prop <= (int)world->site.tide_bands) {
        rc |= fail("a prop sits at or below the tide's ceiling -- it will be "
                   "submerged, and the derivation deliberately excludes wet");
    }
    /* THE MINING SEPARATION, and it is the one that keeps the derivation
     * honest: mining turns rock into floor, so a prop in reach of a vein
     * would pop into existence as the colony dug. */
    if (highest_vein >= lowest_prop) {
        rc |= fail("a vein sits at or above the lowest prop -- mining can "
                   "create floor inside the prop window, and props will "
                   "appear where walls were dug out");
    }

    return rc;
}

int main(void)
{
    static world_t world;
    unsigned       k;
    int            rc = 0;

    {
        site_t s;

        site_default(&s);
        (void)printf("test_props: tide ceiling %u, %u seeds\n",
                     (unsigned)s.tide_bands,
                     (unsigned)(sizeof SEEDS / sizeof SEEDS[0]));
    }
    for (k = 0; k < (sizeof SEEDS / sizeof SEEDS[0]); ++k) {
        rc |= check_seed(&world, SEEDS[k]);
    }
    if (rc == 0) {
        (void)printf("test_props: OK -- placed at every seed, both kinds, "
                     "above the water and out of reach of the pick\n");
    }
    return rc;
}
