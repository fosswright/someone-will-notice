/* REEDS: the marsh by the creeks, as worldgen grows it and as a save from
 * before reeds existed is given it on load. */

#include <string.h>

#include "tide.h"
#include "world.h"
#include "worldgen.h"

#define REEDS_FAR 0x3FFF

static int16_t g_reed_dc[WORLD_CELLS];

/* The same scramble worldgen's props use, so the pass is a pure function of
 * the tile. */
static uint32_t reed_hash(int idx)
{
    uint32_t h = (uint32_t)idx * 2654435761u;

    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h;
}

/* Distance to the nearest creek tile, by the two-pass chamfer worldgen uses. */
static void reed_distance(int16_t *f)
{
    int row;

    for (row = 0; row < WORLD_H; ++row) {
        int col;

        for (col = 0; col < WORLD_W; ++col) {
            int idx = world_idx(col, row);
            int up  = (row > 0) ? (f[world_idx(col, row - 1)] + 1) : REEDS_FAR;
            int lf  = (col > 0) ? (f[world_idx(col - 1, row)] + 1) : REEDS_FAR;

            if (up < f[idx]) { f[idx] = (int16_t)up; }
            if (lf < f[idx]) { f[idx] = (int16_t)lf; }
        }
    }
    for (row = WORLD_H - 1; row >= 0; --row) {
        int col;

        for (col = WORLD_W - 1; col >= 0; --col) {
            int idx = world_idx(col, row);
            int dn  = (row < (WORLD_H - 1)) ? (f[world_idx(col, row + 1)] + 1) : REEDS_FAR;
            int rt  = (col < (WORLD_W - 1)) ? (f[world_idx(col + 1, row)] + 1) : REEDS_FAR;

            if (dn < f[idx]) { f[idx] = (int16_t)dn; }
            if (rt < f[idx]) { f[idx] = (int16_t)rt; }
        }
    }
}

/* THE STANDS PER HUNDRED THIS SITE GETS: the authored density, raised where
 * that would not meet the first camp's reed bill.
 *
 * REEDS WERE ALREADY A DENSITY -- `TW_REED_PER_HUNDRED` of the ground that
 * qualifies -- so a wide springs-only marsh already grew more stands than a
 * narrow one, which is what `worldgen.h`'s clay comment is now true of too.
 * WHAT WAS MISSING IS THE FLOOR UNDER IT: forty-five per hundred of six tiles
 * is two stands, and the camp needs four. MEASURED before this over 600
 * generated islands, the reed zone ran from 0 to 1,263 tiles and the stands
 * with it, so an island could be honestly marshy and still not hold a roof.
 *
 * SO THE SHARE RISES ON A THIN MARSH INSTEAD OF THE ISLAND BEING REFUSED FOR
 * IT. A marsh with eight tiles in it is all reed; one with four hundred is
 * forty-five per hundred, exactly as authored. Where the zone holds fewer tiles
 * than the bill, every one of them is a stand and the island is short -- the
 * chart says so (`site_yield`), because that is a fact about the place and not
 * something the generator should paper over. */
static uint32_t reed_share(int eligible)
{
    int want = TW_REED_FLOOR_TILES;
    int need;

    if (eligible <= 0) { return TW_REED_PER_HUNDRED; }
    if (((eligible * (int)TW_REED_PER_HUNDRED) / 100) >= want) {
        return TW_REED_PER_HUNDRED;
    }
    /* Round up, so the share cannot land one stand short of the bill. */
    need = ((want * 100) + eligible - 1) / eligible;
    if (need > 100) { need = 100; }
    return (uint32_t)need;
}

/* The tiles a stand could stand on: the same three tests the placing loop
 * applies, asked once before it so the share can be sized against them. */
static int reed_ground(const world_t *world, const worldgen_bands_t *bands)
{
    int n = 0;
    int i;

    for (i = 0; i < WORLD_CELLS; ++i) {
        uint16_t b = world_band(world, i);

        if (world->kind[i] != (uint8_t)K_FLOOR)     { continue; }
        if (world->ground[i] != (uint8_t)GROUND_OPEN) { continue; }   /* no reeds on rock */
        if (world->prop[i] != (uint8_t)PROP_NONE)   { continue; }
        if (world->desig[i] != DESIG_NONE)          { continue; }
        if ((b < bands->reed_lo) || (b > bands->reed_hi)) { continue; }
        if ((int)g_reed_dc[i] > TW_REED_CHAN_R)     { continue; }
        n++;
    }
    return n;
}

void worldgen_reeds(world_t *world)
{
    worldgen_bands_t bands;
    uint32_t share;
    int any_chan = 0;
    int i;

    worldgen_bands(world, &bands);

    for (i = 0; i < WORLD_CELLS; ++i) {
        if (world->chan[i] != 0u) { any_chan = 1; break; }
    }
    /* The creeks are the channel marks where worldgen just cut them. A loaded
     * world has no marks (they aren't saved), so the creeks are read from the
     * ground: every tile between the neap floor and the neap high lies in a
     * creek on the generated maps. */
    for (i = 0; i < WORLD_CELLS; ++i) {
        int creek;

        if (any_chan != 0) {
            creek = (world->chan[i] != 0u);
        } else {
            uint16_t b = world_band(world, i);

            creek = (world->kind[i] != (uint8_t)K_SEA) &&
                    (b >= (uint16_t)world->site.neap_floor_band) &&
                    (b <= (uint16_t)world->site.neap_high_band);
        }
        g_reed_dc[i] = (int16_t)((creek != 0) ? 0 : REEDS_FAR);
    }
    reed_distance(g_reed_dc);
    share = reed_share(reed_ground(world, &bands));

    for (i = 0; i < WORLD_CELLS; ++i) {
        uint16_t b = world_band(world, i);

        if (world->kind[i] != (uint8_t)K_FLOOR)                                 { continue; }
        if (world->ground[i] != (uint8_t)GROUND_OPEN)                           { continue; }
        if (world->prop[i] != (uint8_t)PROP_NONE)                               { continue; }
        if (world->desig[i] != DESIG_NONE)                                      { continue; }
        if ((b < bands.reed_lo) || (b > bands.reed_hi)) { continue; }
        if ((int)g_reed_dc[i] > TW_REED_CHAN_R)                                 { continue; }
        if ((reed_hash(i ^ 0x5EED) % 100u) >= share)                            { continue; }
        world->prop[i] = (uint8_t)PROP_REEDS;
    }
}
