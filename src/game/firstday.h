#ifndef TW_FIRSTDAY_H
#define TW_FIRSTDAY_H

/* THE FIRST DAY'S STANDING LINE: one goal at a time, dim, in a corner of the
 * map, then gone for the run. Each goal clears on its own signal, in any
 * order -- the leader's first drink, the first fire lit, the camp placed --
 * and the line shows the first goal not yet met. The camp's goal is held,
 * the plate blank, until BUILD CAMP is offered. It goes once all are met or
 * at the second dawn, whichever comes first.
 *
 * Fed by the alerts layer (the bus) and the leader's own state; feeds only
 * the HUD. Game-layer state, not saved: a continue from a day-1 save starts
 * it over, and from a later save it is gone on the first frame. */

#define FIRSTDAY_GOALS 4
#define FD_DRINK  0
#define FD_FIRE   1
#define FD_OTHERS 2   /* the others come before the camp */
#define FD_CAMP   3
/* The second dawn: day length is the world's, and run day 2 starts here. */
#define FIRSTDAY_END_TICK SIM_DAY_TICKS

/* New world: back to the first goal. */
void firstday_reset(void);
/* After a save is loaded: set the goals already met from the colony's state. */
void firstday_resume(void);

/* The leader chose DRINK: at a full skin the drink is over in one tick, too
 * quick for the frame below to see. */
void firstday_drank(void);

/* An event drained from the bus (alerts_frame calls this for each). */
void firstday_event(int kind);

/* Once a frame, after alerts_frame: the drink and the dawn. Prints a line
 * when the goal shown changes or the line goes. Returns 1 on a change, so
 * the frame is redrawn in full. */
int firstday_frame(void);

/* The goal shown (0-based), or -1 once the line is gone for the run. */
int firstday_goal(void);

/* Its text, or NULL once gone or while the camp's goal is held. */
const char *firstday_line(void);

#endif /* TW_FIRSTDAY_H */
