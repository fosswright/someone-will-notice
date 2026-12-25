/* Determinism is the property that matters: the same seed must produce the
 * same sequence, or the save/load test and the 10k-tick hash mean nothing. */

#include <stdio.h>

#include "rng.h"

static int fails;

static void check(int cond, const char *what);

static void check(int cond, const char *what)
{
    if (cond == 0) {
        (void)printf("    FAIL: %s\n", what);
        fails++;
    }
}

int main(void)
{
    rng_t a;
    rng_t b;
    rng_t c;
    int   i;
    int   same = 1;
    int   differ = 0;
    uint32_t counts[4] = { 0u, 0u, 0u, 0u };

    rng_seed(&a, 42uLL, 54uLL);
    rng_seed(&b, 42uLL, 54uLL);
    rng_seed(&c, 43uLL, 54uLL);

    for (i = 0; i < 10000; ++i) {
        uint32_t va = rng_next(&a);
        uint32_t vb = rng_next(&b);
        uint32_t vc = rng_next(&c);

        if (va != vb) { same = 0; }
        if (va != vc) { differ = 1; }
    }
    check(same == 1, "same seed gives the same 10000-value sequence");
    check(differ == 1, "a different seed diverges");

    rng_seed(&a, 7uLL, 1uLL);
    for (i = 0; i < 40000; ++i) {
        uint32_t v = rng_below(&a, 4u);

        if (v >= 4u) { check(0, "rng_below stayed within bound"); break; }
        counts[v]++;
    }
    /* 40000 draws over 4 buckets: 10000 each. A bucket outside +/-10% would
     * mean the low bits are not being used properly. */
    for (i = 0; i < 4; ++i) {
        check((counts[i] > 9000u) && (counts[i] < 11000u),
              "rng_below buckets are roughly uniform");
    }

    if (fails != 0) {
        (void)printf("  test_rng: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_rng: OK (buckets %u %u %u %u)\n",
                 counts[0], counts[1], counts[2], counts[3]);
    return 0;
}
