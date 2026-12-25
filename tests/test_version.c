/* Unit test for src/core/version.c.
 *
 * Deliberately not using assert(): NDEBUG would silence it, and a test that
 * passes because its checks were compiled out is the same failure mode the
 * isolation selftest exists to prevent. */

#include <stdio.h>
#include <string.h>

#include "version.h"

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
    check(tw_magic() == 0x54574152u, "TW_MAGIC is \"TWAR\"");
    check(tw_save_schema() >= 1u, "save schema is at least 1");
    check(tw_chronicle_schema() >= 1u, "chronicle schema is at least 1");
    check(tw_product_version() != NULL, "product version is present");
    check(strlen(tw_product_version()) > 0u, "product version is not empty");

    if (fails != 0) {
        (void)printf("  test_version: %d failed\n", fails);
        return 1;
    }
    (void)printf("  test_version: OK (product %s, save schema %u, chronicle schema %u)\n",
                 tw_product_version(), tw_save_schema(), tw_chronicle_schema());
    return 0;
}
