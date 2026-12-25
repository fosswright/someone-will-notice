#ifndef TW_CORE_LOOK_H
#define TW_CORE_LOOK_H

#include <stdint.h>

/* WHAT COLOUR A COLONIST'S SKIN AND CLOTHES ARE, AS PURE FUNCTIONS.
 *
 * IT LIVES IN `core/` SO IT CAN BE TESTED, and that is not a preference: the
 * renderer is `src/render/`, which is in none of `ISO_SRC` — the same wall
 * `main.c` sits behind. A test of the COUNT of distinct looks and their
 * COLOUR SEPARATION cannot be had from a file no test links.
 *
 * NOTHING HERE KNOWS ABOUT SPRITES, PALETTES OR PIXELS. It maps a base colour
 * and a variant number to a colour. The renderer decides which palette entries
 * those become; the test decides what to assert about them. */

/* THE TWO AXES NEED DIFFERENT MECHANISMS AND THAT IS THE FINDING, NOT A
 * CONVENIENCE.
 *
 * CLOTHING IS DERIVED AND NOBODY PICKS ANYTHING. Any hue is plausible cloth, so
 * the variant number chooses one freely and it is blended from the base entry —
 * `tiles_sprites_wet_palette`'s mechanism with a per-colonist target instead of
 * a global one.
 *
 * SKIN IS NOT DERIVABLE. Human skin occupies a narrow locus in colour space and
 * a generated hue gives green and purple people. The variant number can only
 * pick a POSITION ALONG A RANGE, and the range's ends are named by a person. */

/* PLACEHOLDER — PROPOSED, NOT CHOSEN.
 *
 * These ends are a proposal, not a measured range.
 *
 * WHAT WOULD FALSIFY THEM: seven colonists seen on the device and the range
 * looks wrong — too narrow to read as different people, too wide to read as
 * one population, or simply not the tones wanted. THE JUDGE IS A PERSON LOOKING
 * AT THE DEVICE.
 *
 * The atlas's own face colour is `#e5c49d`, and it sits inside this range
 * rather than at either end — so the shipped colonist remains a member of the
 * population rather than its lightest or darkest member. */
#define LOOK_SKIN_LIGHT  0xF0D6B4u   /* PLACEHOLDER */
#define LOOK_SKIN_DARK   0x6B4630u   /* PLACEHOLDER */

/* PLACEHOLDER: HOW MANY DISTINCT LOOKS EXIST.
 *
 * Sized so the seven-colonist camp can differ without repeating, with a little
 * headroom; NOT derived from the roster, because the roster grows and a look
 * table indexed by population size would change every colonist's appearance
 * when one arrives — which is exactly what keying off `id.v` exists to prevent.
 *
 * WHAT WOULD FALSIFY IT: two colonists on screen at the same time sharing a
 * look often enough that they read as the same person. */
#define LOOK_VARIANTS    8u          /* PLACEHOLDER */

/* Skin for variant `v` of `n`: a position along the proposed range above.
 * `v >= n` clamps. With `n` 1 the light end is returned — a single-variant
 * build is a colony of one appearance, which is the old state and is a
 * useful negative control rather than an error. */
uint32_t look_skin(unsigned v, unsigned n);

/* Cloth for variant `v` of `n`, derived from `base` by blending toward a hue
 * the variant number chooses. `amount` is in 1/256ths, so 0 returns `base`
 * unchanged — the negative control for "the variation applied at all". */
uint32_t look_cloth(uint32_t base, unsigned v, unsigned n, unsigned amount);

/* The largest per-channel difference between two colours, 0..255.
 * THE TEST REPORTS THIS BESIDE ITS PIXEL COUNT, because a count of pixels that
 * resolve to DIFFERENT INDICES is satisfied by two entries that are nearly the
 * same colour — two colonists could differ at every variable pixel and be
 * indistinguishable. */
unsigned look_separation(uint32_t a, uint32_t b);

#endif /* TW_CORE_LOOK_H */
