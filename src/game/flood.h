#ifndef TW_FLOOD_H
#define TW_FLOOD_H

/* Where the flood is, as the leader would hear it: the advancing front of a
 * rising tide near him, the nearest water's edge, and ground that has just
 * gone under. Read from the world's wet tiles; the sim is not touched. */

#define FLOOD_RADIUS 24   /* TUNE: tiles scanned around the leader (earshot) */
#define FLOOD_POINTS 4    /* nearest front points kept, for the direction */
/* How many band steps ahead the scan looks: ground the water takes at the
 * next step, the one after, and so on. Six spring steps is about 112 s at
 * 1x, so the roar can lead the water by most of two minutes and still be
 * counting down while it does. The fill walks the shoreline once per step,
 * so this is the scan's cost as well as its reach. */
#define FLOOD_AHEAD  6    /* TUNE */
#define FLOOD_ARRIVE 3    /* TUNE: tiles; water this close has reached him */

typedef struct {
    int rising;            /* the tide is coming in */
    int front_d;           /* octile tiles to the nearest front point; -1 none */
    int front_dx;          /* summed direction of the nearest points, tiles */
    int front_dy;
    int front_n;           /* points in that sum */
    int shore_d;           /* tiles to the nearest water's edge; -1 none */
    int flooded;           /* tiles in range that went under since the last scan */
    int creek_tile;        /* nearest of those that is a narrow channel; -1 none */
    int creek_d;
    int step_ticks;        /* ticks between the last two band steps up; 0 unknown */
    /* Ground still to go under, by how many band steps away it is: [0] is a
     * front in flight now, [k] floods when the line has risen k more bands.
     * For each, the nearest tile's distance (-1: none in range), when the
     * tide gets there in ticks (-1: not this rise), and the summed
     * direction of its nearest points. */
    int ahead_d[FLOOD_AHEAD + 1];
    int ahead_eta[FLOOD_AHEAD + 1];
    int ahead_dx[FLOOD_AHEAD + 1];
    int ahead_dy[FLOOD_AHEAD + 1];
    /* 0..100: how much of that step's nearest front is a CHANNEL rather than
     * open ground -- a carved creek bed, or ground with banks either side.
     * Water rushes up a channel and can be heard a long way off; a sheet
     * spreading over open flats makes no sound at all, so this is what the
     * roar is weighted by, and its complement is where the birds are. */
    int ahead_chan[FLOOD_AHEAD + 1];
    int ahead_tile[FLOOD_AHEAD + 1]; /* nearest front tile at that step; -1 none */
    int arrive_eta;        /* ticks until water is within FLOOD_ARRIVE of him; -1 */
} flood_view_t;

/* New or loaded world: forget what was wet. */
void flood_reset(void);

/* A dry tile the rising water takes next: the front, where the roar comes
 * from and the foam is drawn. 0 while the tide falls. */
int flood_is_front(int tile);

/* For a water tile: the sides (bit 0..3 = N E S W) it shares with the front,
 * where the foam goes. */
unsigned flood_foam_sides(int tile);

/* Scan the square of FLOOD_RADIUS around the leader. A few thousand tiles;
 * call it every few frames, not every frame. */
void flood_scan(flood_view_t *out);

#endif /* TW_FLOOD_H */
