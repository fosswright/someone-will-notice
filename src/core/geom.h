#ifndef TW_CORE_GEOM_H
#define TW_CORE_GEOM_H

/* Pure geometry, and it lives in core/ rather than in platform.h on purpose:
 * src/core, src/sim and src/chronicle are compiled with platform.h trapped
 * so anything they and the platform BOTH need has to sit
 * on the isolated side. Rectangles are the first such thing. Putting rect_t in
 * platform.h would work today and force a move the moment sim wants one. */

typedef struct {
    int x;
    int y;
    int w;
    int h;
} rect_t;

#endif /* TW_CORE_GEOM_H */
