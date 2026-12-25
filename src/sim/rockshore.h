#ifndef TW_SIM_ROCKSHORE_H
#define TW_SIM_ROCKSHORE_H

#include "world.h"

/* A ROCKY SHORE: a cliff that has retreated and left its footing behind as a
 * rock platform. Site-scoped: it is how a site's
 * coast is shaped, never a world fact. The kelp shelf is the first user; any
 * later rocky coast (a sea stack coast, a boulder shore, a geo-cut headland)
 * supplies its own `rockshore_params_t` and gets the same shape.
 *
 * Seaward to landward along one side of the map:
 *   sea | platform (a ramp from below the spring low to the spring high, cut
 *   by gullies along the rock's grain and pitted with pools) | boulders | cliff | land
 * with one or more sand coves between headlands where the cliff is absent.
 *
 * FEEDS: heights, kinds and the ground class (`world_t.ground`), which feed
 * walking (the slick tax), the tide's flood order (gullies fill first), the
 * camp test and the art. FED BY: the site's tide marks and range, and the
 * seed. SLOTS: per-zone food (WILD), driftwood in the coves, surge in geos. */

/* THE ZONES a tile can be in. Derived, never stored in the world. */
enum {
    RS_LAND = 0,  /* behind the cliff, or a cove's backshore */
    RS_SEA,       /* the open sea along the seaward edge */
    RS_PLATFORM,  /* the rock platform */
    RS_COVE,      /* sand on the platform, in a pocket cove */
    RS_GULLY,     /* a gully cut into the platform, or a geo into the cliff */
    RS_POOL,      /* a hollow in the weed bands */
    RS_BOULDER,   /* the boulder band at the cliff foot */
    RS_CLIFF      /* the cliff itself: impassable rock */
};

/* What makes one rocky coast differ from another. Every number is chosen,
 * not documented: no source gives joint spacing, gully counts or pool density. */
typedef struct rockshore_params_s {
    uint8_t width_min;      /* platform width, tiles, at a 1 m tide */
    uint8_t width_max;      /* ... at SITE_TIDE_RANGE_MAX_M */
    uint8_t coves_min;      /* pocket coves per island */
    uint8_t coves_max;
    uint8_t cove_half_min;  /* a cove's half-width, tiles */
    uint8_t cove_half_span;
    uint8_t cove_bite;      /* how far a cove's bay cuts back into the cliff line */
    uint8_t headland;       /* how far the cliff juts out beside a cove */
    uint8_t wander;         /* the cliff line's slow wander either way */
    uint8_t gully_gap_min;  /* tiles between two gullies along the shore, at least */
    uint8_t gully_gap_span; /* ... plus up to this many more, so the spacing varies */
    uint8_t gully_bend;     /* how far a gully wanders either side of its line, tiles */
    uint8_t gully_fork;     /* per hundred gullies that fork once */
    uint8_t pool_per_mille; /* weed-band tiles that are a pool's first tile */
    uint8_t boulder_max;    /* the widest boulder band, tiles */
    uint8_t cliff_wide;     /* cliff thickness, tiles (a geo cuts one of them) */
} rockshore_params_t;

#define ROCKSHORE_MAX_COVES     2
#define ROCKSHORE_MAX_GULLIES   32   /* enough for the tightest spacing along the shore */
#define ROCKSHORE_COVE_HALF_MAX 12   /* TUNE: the widest cove, either side of its middle */
#define ROCKSHORE_SEA_ROWS  (WORLD_MARGIN + 1)   /* open sea along the edge */

/* One island's shore, drawn from the seed and the site alone, so it is drawn
 * again identically after a load. */
typedef struct {
    uint8_t  side;             /* the sea's edge: 0 top, 1 bottom, 2 left, 3 right */
    uint8_t  width;            /* the plain platform width, tiles */
    uint32_t key;              /* hash key for every per-tile choice */
    int8_t   grain;            /* the rock's grain: 16ths of a tile along shore per tile across */
    int8_t   sweep;            /* how far the grain turns from one end of the shore to the other */
    uint8_t  gully_n;
    int16_t  g_u0[ROCKSHORE_MAX_GULLIES];     /* where a gully meets the sea, along shore */
    int8_t   g_slope[ROCKSHORE_MAX_GULLIES];  /* its own line, 16ths per tile */
    uint8_t  g_reach[ROCKSHORE_MAX_GULLIES];  /* how far up the platform, per hundred */
    uint8_t  g_wide[ROCKSHORE_MAX_GULLIES];   /* 1 or 2 at the sea; it tapers to 1 */
    uint8_t  g_fork[ROCKSHORE_MAX_GULLIES];   /* where it forks, per hundred of its run; 0 none */
    int8_t   g_fslope[ROCKSHORE_MAX_GULLIES]; /* the branch's line */
    uint8_t  g_flen[ROCKSHORE_MAX_GULLIES];   /* the branch's length, tiles */
    uint8_t  cove_n;
    int16_t  cove_u[ROCKSHORE_MAX_COVES];
    uint8_t  cove_half[ROCKSHORE_MAX_COVES];
    int16_t  foot[WORLD_W];    /* first tile past the platform, per along-shore u */
    uint8_t  boulder[WORLD_W]; /* boulder band width at u */
    uint8_t  cliff[WORLD_W];   /* cliff thickness at u; 0 in a cove */
    int8_t   cove_at[WORLD_W]; /* the cove at u, or -1 */
} rockshore_plan_t;

void rockshore_plan(const world_t *w, const rockshore_params_t *p,
                    rockshore_plan_t *out);

/* Along-shore u and depth d (tiles from the sea's edge) of a tile. */
void rockshore_ud(const rockshore_plan_t *plan, int idx, int *u, int *d);

/* Every tile's zone into `zone` (WORLD_CELLS bytes). Pure: seed, site, plan. */
void rockshore_zones(const world_t *w, const rockshore_params_t *p,
                     const rockshore_plan_t *plan, uint8_t *zone);

/* The shape. `h` holds the land's heights on entry (height units, never below
 * the platform the tide cannot reach); on return the sea, platform, boulders,
 * cliff and cove backshores are written over it, and sea tiles are K_SEA. */
void rockshore_shape(world_t *w, const rockshore_params_t *p,
                     const rockshore_plan_t *plan, const uint8_t *zone,
                     int16_t *h, int land_top);

/* After the kinds pass: the cliff is rock, the shore below it is ground. */
void rockshore_kinds(world_t *w, const uint8_t *zone);

/* The ground classes, from the zones and the site's tide marks. */
void rockshore_ground(world_t *w, const rockshore_params_t *p,
                      const rockshore_plan_t *plan, const uint8_t *zone);

#endif /* TW_SIM_ROCKSHORE_H */
