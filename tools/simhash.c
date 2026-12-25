/* Host half of the determinism check: prints the same report as the game's
 * --simhash, from the same function, so host and device output can be diffed. */

#include <stdlib.h>

#include "scenario.h"

int main(int argc, char **argv)
{
    int ticks = 4000;

    if (argc > 1) {
        long v = strtol(argv[1], NULL, 10);

        if ((v > 0L) && (v < 1000000L)) { ticks = (int)v; }
    }
    scenario_print_hashes(ticks);
    return 0;
}
