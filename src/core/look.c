#include "look.h"

/* One channel of a linear interpolation, `t` in 1/256ths. */
static unsigned lerp8(unsigned a, unsigned b, unsigned t);

static unsigned lerp8(unsigned a, unsigned b, unsigned t)
{
    return ((a * (256u - t)) + (b * t)) >> 8;
}

uint32_t look_skin(unsigned v, unsigned n)
{
    unsigned t;
    unsigned r;
    unsigned g;
    unsigned b;

    if (n <= 1u) { return (uint32_t)LOOK_SKIN_LIGHT; }
    if (v >= n)  { v = n - 1u; }
    /* THE ENDS ARE BOTH REACHED. `t` runs 0 .. 256 inclusive across `n` steps
     * rather than 0 .. 255, so the darkest variant is the dark endpoint exactly
     * and not almost -- otherwise the range being judged is narrower
     * than the range proposed. */
    t = (v * 256u) / (n - 1u);
    r = lerp8((LOOK_SKIN_LIGHT >> 16) & 0xFFu, (LOOK_SKIN_DARK >> 16) & 0xFFu, t);
    g = lerp8((LOOK_SKIN_LIGHT >> 8) & 0xFFu,  (LOOK_SKIN_DARK >> 8) & 0xFFu,  t);
    b = lerp8(LOOK_SKIN_LIGHT & 0xFFu,         LOOK_SKIN_DARK & 0xFFu,         t);
    return (r << 16) | (g << 8) | b;
}

uint32_t look_cloth(uint32_t base, unsigned v, unsigned n, unsigned amount)
{
    /* THE HUE IS DERIVED FROM THE VARIANT'S POSITION ON THE WHEEL, NOT LOOKED
     * UP IN A TABLE -- and the first version of this DID use a table of six
     * corners, which was wrong twice over.
     *
     * IT COLLIDED: `v % 6` with eight variants gave 0 and 6 the same garment,
     * and the test caught it -- worst pair (0,6), 22 of 264 pixels
     * differing, minimum separation 0. Two colonists differing only in 22
     * pixels of face is variety that is not there.
     *
     * AND IT CONTRADICTED ITS OWN DESCRIPTION. Clothing is the axis where
     * NOBODY PICKS ANYTHING; six hand-written corners are picked colours
     * wearing a table's clothes. A ramp round the wheel has no author.
     *
     * `n` VARIANTS SPAN THE WHEEL ONCE, so no two collide by construction
     * rather than by choosing a table length coprime with something. */
    unsigned h;
    unsigned sector;
    unsigned frac;
    unsigned hr = 0u;
    unsigned hg = 0u;
    unsigned hb = 0u;
    unsigned r;
    unsigned g;
    unsigned b;

    if (n == 0u) { n = 1u; }
    if (v >= n)  { v = n - 1u; }
    if (amount > 256u) { amount = 256u; }

    h      = (v * 1536u) / n;   /* 6 sectors x 256 steps */
    sector = h / 256u;
    frac   = h % 256u;
    switch (sector) {
    case 0u:  hr = 255u;         hg = frac;         hb = 0u;           break;
    case 1u:  hr = 255u - frac;  hg = 255u;         hb = 0u;           break;
    case 2u:  hr = 0u;           hg = 255u;         hb = frac;         break;
    case 3u:  hr = 0u;           hg = 255u - frac;  hb = 255u;         break;
    case 4u:  hr = frac;         hg = 0u;           hb = 255u;         break;
    default:  hr = 255u;         hg = 0u;           hb = 255u - frac;  break;
    }
    r = lerp8((base >> 16) & 0xFFu, hr, amount);
    g = lerp8((base >> 8) & 0xFFu,  hg, amount);
    b = lerp8(base & 0xFFu,         hb, amount);
    return (r << 16) | (g << 8) | b;
}

unsigned look_separation(uint32_t a, uint32_t b)
{
    unsigned dr = ((a >> 16) & 0xFFu) > ((b >> 16) & 0xFFu)
                    ? (((a >> 16) & 0xFFu) - ((b >> 16) & 0xFFu))
                    : (((b >> 16) & 0xFFu) - ((a >> 16) & 0xFFu));
    unsigned dg = ((a >> 8) & 0xFFu) > ((b >> 8) & 0xFFu)
                    ? (((a >> 8) & 0xFFu) - ((b >> 8) & 0xFFu))
                    : (((b >> 8) & 0xFFu) - ((a >> 8) & 0xFFu));
    unsigned db = (a & 0xFFu) > (b & 0xFFu)
                    ? ((a & 0xFFu) - (b & 0xFFu))
                    : ((b & 0xFFu) - (a & 0xFFu));

    if (dg > dr) { dr = dg; }
    if (db > dr) { dr = db; }
    return dr;
}
