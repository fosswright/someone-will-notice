#include "rng.h"

#define PCG_MULT 6364136223846793005uLL

void rng_seed(rng_t *rng, uint64_t seed, uint64_t seq)
{
    rng->state = 0uLL;
    rng->inc   = (seq << 1u) | 1uLL;
    (void)rng_next(rng);
    rng->state += seed;
    (void)rng_next(rng);
}

uint32_t rng_next(rng_t *rng)
{
    uint64_t old = rng->state;
    uint32_t xorshifted;
    uint32_t rot;

    rng->state = (old * PCG_MULT) + rng->inc;
    xorshifted = (uint32_t)(((old >> 18u) ^ old) >> 27u);
    rot        = (uint32_t)(old >> 59u);
    return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
}

uint32_t rng_below(rng_t *rng, uint32_t bound)
{
    uint32_t threshold;
    uint32_t r;

    if (bound == 0u) { return 0u; }

    /* Reject the low values that would otherwise be over-represented. Loops at
     * most a handful of times in expectation; bounded by construction because
     * the acceptance region is always at least half the range. */
    threshold = (0u - bound) % bound;
    do {
        r = rng_next(rng);
    } while (r < threshold);
    return r % bound;
}
