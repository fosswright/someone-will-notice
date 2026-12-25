/* FOOD ON THE FLATS: cockle beds on the bars and mudflat, samphire in the low
 * marsh, as worldgen grows them and as a save from before food is given them
 * on load. A pure function of the ground and the seed: no RNG stream, so
 * nothing else worldgen draws moves. */

#include "world.h"
#include "worldgen.h"

static uint32_t food_hash(uint32_t seed, uint32_t v)
{
    uint32_t h = (v ^ (seed * 0x9E3779B9u)) * 2654435761u;

    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h;
}

/* Beds come in patches: a coarse cell of TW_FOOD_CELL tiles is a patch or
 * not, and inside a patch some tiles carry the food. */
static int food_here(const world_t *world, int idx, uint32_t salt,
                     uint32_t patch_pct, uint32_t tile_pct)
{
    int      col  = idx % WORLD_W;
    int      row  = idx / WORLD_W;
    uint32_t cell = ((uint32_t)(row / TW_FOOD_CELL) * 256u) + (uint32_t)(col / TW_FOOD_CELL);

    if ((food_hash(world->seed ^ salt, cell) % 100u) >= patch_pct)            { return 0; }
    return (food_hash(world->seed ^ (salt * 7u), (uint32_t)idx) % 100u) < tile_pct;
}

void worldgen_food(world_t *world)
{
    worldgen_bands_t bands;
    int i;

    worldgen_bands(world, &bands);

    for (i = 0; i < WORLD_CELLS; ++i) {
        uint16_t b = world_band(world, i);

        if (world->kind[i] != (uint8_t)K_FLOOR)   { continue; }
        if (world->prop[i] != (uint8_t)PROP_NONE) { continue; }
        if (world->desig[i] != DESIG_NONE)        { continue; }
        if ((b >= bands.cockle_lo) && (b <= bands.cockle_hi)) {
            if (food_here(world, i, 0xC0C1u, TW_COCKLE_PATCH_PCT, TW_COCKLE_TILE_PCT)) {
                world->prop[i] = (uint8_t)PROP_COCKLES;
            }
        } else if ((b >= bands.samphire_lo) && (b <= bands.samphire_hi)) {
            if (food_here(world, i, 0x5A3Fu, TW_SAMPHIRE_PATCH_PCT, TW_SAMPHIRE_TILE_PCT)) {
                world->prop[i] = (uint8_t)PROP_SAMPHIRE;
            }
        } else {
            (void)0;
        }
    }
}
