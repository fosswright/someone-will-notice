/* THE VARIATION IS PRESENT, COUNTED, AND ITS COLOURS SEPARATE.
 *
 * WHY THIS TEST CAN EXIST WHERE THE RENDERER AND `main.c` CHECKS COULD NOT:
 * the colour rules are in `src/core/`, which IS in `ISO_SRC`. The renderer is
 * not, and neither is `main.c`. Putting the arithmetic where a test reaches
 * it is the middle option, taken a second time and for the same reason.
 *
 * WHAT THIS CANNOT DO, STATED SO NOBODY READS IT AS THE ANSWER: a number in a
 * harness is not a person seeing a difference at three screen pixels per source
 * pixel. A human look is the only instrument for visible difference. This can
 * prove the variation is ABSENT and never that it reads. */

#include <stdio.h>

#include "look.h"

/* MEASURED FROM `assets/sprites16.bin`.
 * Two sprites, 264 opaque source pixels. These are the denominator, and a
 * count without one is not a measurement. */
#define PX_SKIN    22   /* idx 12 -- face 20, hands 2 */
#define PX_CLOTH  164   /* idx 8 (116) + idx 9 (40) + idx 22 (8) */
#define PX_FIXED   78   /* idx 30 -- outline AND eyes, can never vary */
#define PX_TOTAL  264
#define CLOTH_BASE 0x82868Fu   /* idx 8, b|g<<8|r<<16 order -- a BLUE-grey */

static int fails;

static int fail(const char *what);

static int fail(const char *what)
{
    (void)printf("    FAIL: %s\n", what);
    fails++;
    return 1;
}

/* THE CEILING IS PART OF THE CRITERION. `idx 30` never varies, so the most any
 * two colonists can differ by is 186 of 264 -- and a criterion that implied 264
 * would be claiming a variety the sprite cannot hold. */
static int c3_the_ceiling_is_what_the_sprite_allows(void)
{
    if ((PX_SKIN + PX_CLOTH + PX_FIXED) != PX_TOTAL) {
        return fail("the pixel budget does not sum to 264 -- the "
                    "denominator and the parts disagree");
    }
    if ((PX_SKIN + PX_CLOTH) != 186) {
        return fail("the variable share is not 186");
    }
    (void)printf("      variable %d of %d, fixed %d (outline and eyes)\n",
                 PX_SKIN + PX_CLOTH, PX_TOTAL, PX_FIXED);
    return 0;
}

/* THE REPORT REQUIRED: N of 264 differing, AND the minimum separation.
 *
 * BOTH HALVES ARE ASSERTED BECAUSE EITHER ALONE PASSES ON A BROKEN BUILD. A
 * count with no separation passes on two variants that are nearly the same
 * colour; a separation with no count passes on a variation applied to nothing. */
static int c3_pairs_differ_and_by_how_much(void)
{
    unsigned worst_sep = 255u;
    unsigned worst_a = 0u;
    unsigned worst_b = 0u;
    int      worst_n = PX_TOTAL;
    unsigned a;

    for (a = 0u; a < LOOK_VARIANTS; ++a) {
        unsigned b;

        for (b = a + 1u; b < LOOK_VARIANTS; ++b) {
            uint32_t sa = look_skin(a, LOOK_VARIANTS);
            uint32_t sb = look_skin(b, LOOK_VARIANTS);
            uint32_t ca = look_cloth(CLOTH_BASE, a, LOOK_VARIANTS, 128u);
            uint32_t cb = look_cloth(CLOTH_BASE, b, LOOK_VARIANTS, 128u);
            unsigned ss = look_separation(sa, sb);
            unsigned cs = look_separation(ca, cb);
            unsigned sep = (ss < cs) ? ss : cs;
            int      n   = ((sa != sb) ? PX_SKIN : 0)
                           + ((ca != cb) ? PX_CLOTH : 0);

            if (n == 0) {
                return fail("a pair of variants differs in ZERO pixels -- "
                            "two colonists are the same person");
            }
            if (sep < worst_sep) {
                worst_sep = sep; worst_a = a; worst_b = b; worst_n = n;
            }
        }
    }
    (void)printf("      worst pair (%u,%u) -- %d of %d differing, "
                 "minimum separation %u\n",
                 worst_a, worst_b, worst_n, PX_TOTAL, worst_sep);
    /* THE BAR IS DELIBERATELY LOW AND IS NOT A JUDGEMENT ABOUT VISIBILITY.
     * It asserts the variation is not decorative -- two entries a handful of
     * levels apart would satisfy a count and nothing else. Whether the range
     * READS is a question for a human look. */
    if (worst_sep < 8u) {
        return fail("the closest pair of colonists separates by under 8 "
                    "per channel -- a count would report variety that is not "
                    "there");
    }
    return 0;
}

/* THE NEGATIVE CONTROL, AND IT IS THE HALF THAT MAKES THE REST MEAN ANYTHING.
 * With one variant, or with the blend amount at zero, the colony is uniform --
 * which is the state before the variation existed. If these did NOT come back
 * identical, the test above would be passing on something other than the
 * variation. */
static int c3_the_control_is_uniform(void)
{
    if (look_skin(0u, 1u) != look_skin(0u, 1u)) {
        return fail("control: a single-variant build is not stable");
    }
    if (look_cloth(CLOTH_BASE, 3u, LOOK_VARIANTS, 0u) != CLOTH_BASE) {
        return fail("control: a zero blend changed the garment -- the "
                    "count above cannot then be attributed to the variation");
    }
    if (look_cloth(CLOTH_BASE, 1u, LOOK_VARIANTS, 128u) == CLOTH_BASE) {
        return fail("control: a half blend did NOT change the garment");
    }
    (void)printf("      control: zero blend is the base, half blend is not\n");
    return 0;
}

/* THE PROPOSED RANGE REACHES BOTH ENDS. If it did not, the range a human is
 * asked to judge would be narrower than the one proposed -- and they would be
 * rejecting or accepting something nobody described. */
static int c3_the_range_reaches_its_ends(void)
{
    if (look_skin(0u, LOOK_VARIANTS) != (uint32_t)LOOK_SKIN_LIGHT) {
        return fail("variant 0 is not the light endpoint");
    }
    if (look_skin(LOOK_VARIANTS - 1u, LOOK_VARIANTS) != (uint32_t)LOOK_SKIN_DARK) {
        return fail("the last variant is not the dark endpoint -- the "
                    "proposed range is narrower than the record claims");
    }
    (void)printf("      the range spans #%06X to #%06X as proposed\n",
                 (unsigned)LOOK_SKIN_LIGHT, (unsigned)LOOK_SKIN_DARK);
    return 0;
}

int main(void)
{
    (void)printf("test_look: the variation is present and separates\n");
    (void)c3_the_ceiling_is_what_the_sprite_allows();
    (void)c3_the_control_is_uniform();
    (void)c3_the_range_reaches_its_ends();
    (void)c3_pairs_differ_and_by_how_much();
    if (fails != 0) {
        (void)printf("  test_look: %d FAILED\n", fails);
        return 1;
    }
    (void)printf("  test_look: OK\n");
    return 0;
}
