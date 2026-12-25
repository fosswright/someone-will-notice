#ifndef TW_GAME_WORLDMAP_H
#define TW_GAME_WORLDMAP_H

/* THE CHART: the overworld map screen.
 *
 * This is the colony's own chart, not a satellite view. It draws ONLY what the
 * colony knows: the island it woke on -- PER TILE, from the fog they
 * have actually walked -- the shapes they can see from the ground they have
 * managed to look out from, and whatever they have learned since. Everything
 * else is uncharted water -- hatched, not blank -- so the player can tell "we
 * have not been there" from "there is nothing there". The screen never draws a
 * name, a tide, a resource or a coastline the colony has not earned, and where
 * a thing is not yet earned it SAYS SO rather than leaving a gap.
 *
 * THE DATA IS A CONTRACT, NOT A MODEL. The generator owns the world; this file
 * owns the drawing, and `wmap_fill` is the one place the two meet. It is a
 * PROJECTION of `overworld_t` and holds nothing the record does not: every
 * position, radius, tide, name, coast, creek count and resource on this screen
 * is read or derived from the sim's own record, so a test can compare the two
 * and a drawing cannot quietly invent a world. (The placeholder archipelago
 * that stood here while the screen was designed is gone with the generator's
 * arrival.)
 *
 * Scopes: the tide belongs to a SEA, not to an island, because
 * range and regime come from basin resonance and shelf width. The chart shows
 * it that way -- the range rides with the sea's name, and the cursor's island
 * shows its sea's tide -- so neighbours share a tide by construction and the
 * player learns that they do. */

#include <stdint.h>

#include "overworld.h"
#include "platform.h"
#include "world.h"

#define WMAP_MAX_SEAS     8
#define WMAP_MAX_ISLANDS  64
#define WMAP_NAME_MAX     16   /* uppercase ASCII 32..95; the font has no more */

/* World coordinates: a sheet of water 4096 x 2048 units, powers of two so the
 * chart's mapping is an integer multiply and a shift. The 2:1 shape is not
 * arbitrary -- it is roughly the panel's water area, so the chart can show the
 * whole world at one uniform scale and never has to move or rescale as the
 * colony learns. A chart that reframed itself would make "we found something"
 * look like "everything moved". */
#define WMAP_WORLD_W      4096
#define WMAP_WORLD_H      2048

/* How much of an island the colony has. Ordered: a later state knows
 * more. Mirrors `overworld.h`, which owns the rule; `worldmap.c` checks it. */
enum {
    WMAP_UNKNOWN  = 0,  /* not drawn at all -- the water there reads uncharted */
    WMAP_GLIMPSED = 1,  /* a smudge over the horizon: no shape, no name */
    WMAP_SKETCHED = 2,  /* a shape that can be drawn, and so can be named */
    WMAP_CHARTED  = 3   /* walked: coast, creeks, and what grows there */
};

/* HOW MUCH OF THE TIDE THE COLONY HAS READ. Each rung is a thing they
 * watched, and the chart says only what the rung reached carries.
 *
 * `[NOT MINE. THE STAGES ARE THE SIM'S.]` The chart is a READER of this
 * ladder: `wmap_learn` maps `sim_tide_stage` onto it and reads the vertical
 * off `sim_high_water_mark`. The stub that counted tide cycles off the clock
 * is gone. */
enum {
    WMAP_TIDE_NONE = 0,   /* nothing watched: the chart says so and stops */
    WMAP_TIDE_MOVES,      /* it comes and it goes */
    WMAP_TIDE_RHYTHM,     /* one a day, two even, or two unequal: the SHAPE */
    WMAP_TIDE_HIGHEST,    /* the highest water actually seen (provisional) */
    WMAP_TIDE_SEA         /* the sea learned: it predicts, and the range is known */
};

/* Tide regime. Diurnal and mixed are in from the start so that "which
 * low is the good one" becomes knowledge worth having. */
enum {
    WMAP_SEMIDIURNAL = 0,   /* two even tides a day */
    WMAP_DIURNAL     = 1,   /* one tide a day */
    WMAP_MIXED       = 2    /* two a day, one greater */
};

/* How the shore reads from the water. One word-pair each, drawn as text. */
enum {
    WMAP_COAST_SANDS = 0,
    WMAP_COAST_MARSH,
    WMAP_COAST_CLIFFS,
    WMAP_COAST_DROWNED,   /* a ria: drowned hills, a dendritic coast */
    WMAP_COAST_REEF,
    WMAP_COAST_COUNT
};

/* What the colony has seen growing or lying there. A bitmask: absence is a
 * real answer, and an island with none is drawn saying so. */
#define WMAP_RES_WOOD   0x01u
#define WMAP_RES_CLAY   0x02u
#define WMAP_RES_REED   0x04u
#define WMAP_RES_STONE  0x08u

/* AND HOW MUCH OF IT, WHICH IS WHAT MAKES CHOOSING A LANDING A DECISION.
 * Presence alone says the same thing about an island with thirteen tiles of
 * flats and one with ninety, and the first cannot keep a colony in clay while
 * the second can. One bit each, set when the yield is `WORLDGEN_YIELD_LITTLE`,
 * so the line reads `WOOD CLAY(LITTLE) REED STONE`. */
#define WMAP_SCARCE_WOOD   0x01u
#define WMAP_SCARCE_CLAY   0x02u
#define WMAP_SCARCE_REED   0x04u
#define WMAP_SCARCE_STONE  0x08u

typedef struct {
    char     name[WMAP_NAME_MAX];
    uint16_t range_cm;    /* mean spring range, peak to trough */
    uint8_t  regime;      /* WMAP_SEMIDIURNAL / _DIURNAL / _MIXED */
    uint8_t  pad;
    int16_t  x;           /* where the sea's name and tide trace sit */
    int16_t  y;
} wmap_sea_t;

/* --- THE ISLAND THEY WOKE ON --------------------------------------------- */

/* Your own island is known PER TILE, from the fog.
 *
 * A COARSE GRID AND NOT THE FOG ITSELF. The chart holds a screen's worth of
 * data and no more, so the site's play area folds into `WMAP_SKETCH_N` squares
 * a side -- three tiles to a cell at today's 96 -- which is about one chart
 * pixel per cell at the scale the sheet draws an island. Any finer would be
 * detail the drawing cannot show; any coarser and the shore stops growing a
 * cell at a time. */
#define WMAP_SKETCH_N 32

/* What the colony has made of one cell. Ordered by how much ground it is. */
enum {
    WMAP_G_UNKNOWN = 0,   /* nobody has seen it: it is not drawn */
    WMAP_G_WATER,         /* water that is always water */
    WMAP_G_FLATS,         /* ground the tide takes and gives back */
    WMAP_G_LAND           /* ground the spring tide never reaches */
};

typedef struct {
    uint8_t  cell[WMAP_SKETCH_N * WMAP_SKETCH_N];   /* WMAP_G_* */
    uint8_t  have;         /* 1 once a colony's knowledge has been read in */
    uint8_t  found;        /* WMAP_RES_* the colony has actually found */
    uint8_t  coast_seen;   /* 1 once enough shore has been walked to say what it is */
    uint8_t  creeks_seen;  /* 0 none seen, 1 a few, 2 many -- of what they SAW */
    uint8_t  tide_stage;   /* WMAP_TIDE_* */
    uint8_t  named;        /* 1 once the colony knows the place well enough to name it */
    uint16_t tide_seen_cm; /* the highest water watched; 0 while none */
    int      known_pct;    /* share of the island's land the colony holds */
    uint16_t eye_dm;       /* the highest ground they hold, tenths of a metre */
    uint32_t cycles;       /* tide cycles run -- the STUB's input; see worldmap.c */
} wmap_home_t;

typedef struct {
    char     name[WMAP_NAME_MAX];   /* "" until the place is known well enough */
    int16_t  x;            /* world units, 0..WMAP_WORLD_W */
    int16_t  y;            /* world units, 0..WMAP_WORLD_H */
    uint16_t radius;       /* mean coastal radius, world units */
    uint16_t charted_r;    /* how far out from it the colony has charted water;
                            * 0 for an island nobody has been near. On the home
                            * island it is the horizon from the ground they
                            * hold, so the wash widens as they climb. */
    uint32_t shape_seed;   /* the coastline's own seed: the outline is generated */
    uint8_t  sea;          /* index into wmap_world_t.seas */
    uint8_t  know;         /* WMAP_UNKNOWN / _GLIMPSED / _SKETCHED / _CHARTED */
    uint8_t  home;         /* 1 on the island the colony woke on */
    /* WHAT THE ISLAND IS, which is not what the colony knows of it. These
     * three are the RECORD's answers and the landing chart's; on the island
     * the colony lives on, the screen reads `wmap_home_t` instead and shows
     * only what has been walked and found. */
    uint8_t  coast;        /* WMAP_COAST_* */
    uint8_t  creeks;       /* 0 none, 1 a few, 2 many */
    uint8_t  resources;    /* WMAP_RES_* bits */
    uint8_t  scarce;       /* WMAP_SCARCE_* bits, a subset of `resources` */
    uint8_t  unfit;        /* non-zero: fails the camp test, not offered as a
                            * start (the island stays on the chart) */
} wmap_island_t;

typedef struct {
    uint32_t      seed;
    /* NON-ZERO WHILE THE PLAYER IS CHOOSING WHERE TO LAND, and it changes what
     * the chart is ENTITLED TO SAY rather than what it draws. Before the
     * colony exists, the marked island is where the sea WOULD put them and A
     * puts them somewhere else; after they land it is where they ARE and A
     * does nothing. One word each, and both would be a lie in the other
     * state. */
    int           choosing;
    int           n_seas;
    int           n_islands;
    wmap_sea_t    seas[WMAP_MAX_SEAS];
    wmap_island_t islands[WMAP_MAX_ISLANDS];
    wmap_home_t   home;       /* what they know of the island they woke on */
} wmap_world_t;

/* Mark every island that fails the camp test (`worldgen_floor_met`) as unfit
 * to start on. Builds each island in `scratch`, so it resets the arena: call it
 * only when no world is live. */
void wmap_mark_unfit(wmap_world_t *w, const overworld_t *o, world_t *scratch);

/* --- the screen ----------------------------------------------------------- */

/* Project `o` onto the chart's data.
 *
 * `reveal` is the one thing here that is not the record: with it zero the chart
 * draws what the colony KNOWS, and with it non-zero it draws the whole
 * world charted AND sets `choosing`. The second is the LANDING CHOICE and
 * nothing else -- picking where to put ashore happens before the colony
 * exists, so there is no knowledge to respect yet; the moment they land, the
 * chart is theirs and knows only what the colony has earned. */
void wmap_fill(wmap_world_t *w, const overworld_t *o, int reveal);

/* AND THEN WHAT THE COLONY ACTUALLY KNOWS.
 *
 * `wmap_fill` projects the RECORD -- where the islands are, what the world
 * says about them. This reads the colony over the top of it and takes away
 * everything they have not earned: the home island's outline becomes the fog
 * they have walked, its facts become what they have found, the tide becomes
 * what they have watched, and every other island's quality is recomputed from
 * the highest ground they have actually stood on.
 *
 * IT CAN TAKE GROUND AWAY. The fog is the union over LIVING colonists plus the
 * record, so a death that leaves nobody who knew a hill shortens the
 * horizon and empties the shore back out. That is intended, not a defect.
 *
 * Call it after `wmap_fill(w, o, 0)` and before `wmap_open`. The landing chart
 * (`reveal` non-zero) must NOT call it: there is no colony yet. */
void wmap_learn(wmap_world_t *w, const world_t *world);

/* Open the chart over `w`. The cursor starts on the home island. `w` must
 * outlive the screen: the chart holds the pointer, it does not copy. */
void wmap_open(const wmap_world_t *w);

/* One frame of input. Returns 1 while the chart stays up. B leaves (sets
 * g_mode back to MODE_MAP); A picks the island under the cursor, which is what
 * the landing toggle at NEW will read. */
int  wmap_input(uint32_t edge);

/* The island the cursor last picked with A, or -1. The NEW flow reads this. */
int  wmap_chosen(void);

void wmap_draw(fb_t *fb);

#endif /* TW_GAME_WORLDMAP_H */
