#ifndef TW_CORE_RNG_H
#define TW_CORE_RNG_H

#include <stdint.h>

/* PCG32. Deterministic and seeded per run.
 *
 * Chosen over rand() because the determinism test needs a generator
 * whose sequence is identical across builds and platforms. rand() is neither
 * specified nor stable. */

typedef struct {
    uint64_t state;
    uint64_t inc;
} rng_t;

void     rng_seed(rng_t *rng, uint64_t seed, uint64_t seq);
uint32_t rng_next(rng_t *rng);

/* Uniform in [0, bound). Rejection-sampled, so it does not inherit the modulo
 * bias that `next() % bound` would. */
uint32_t rng_below(rng_t *rng, uint32_t bound);

#endif /* TW_CORE_RNG_H */
