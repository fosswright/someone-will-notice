#ifndef TW_CHRONICLE_DEED_H
#define TW_CHRONICLE_DEED_H

#include <stdint.h>

#include "chron.h"

/* DEEDS: what a colonist is known for is a rare act, kept in the chronicle.
 * One table (deed.c) holds every kind: the event that records it, whether
 * it carries a second person, and a short name for tools. A new deed is one
 * line there plus the sim's emit of its event; the dossier, the tests and
 * the --events dump read the table and need nothing more.
 *
 * A deed with a second person records them as the event's target. Those are
 * the pair facts (who found whom, who heard whom die), for later readers.
 * A colonist keeps every deed, and none is shown as a title. */
typedef struct {
    uint8_t     event;       /* EV_*: the chronicle event that is the deed */
    uint8_t     has_target;  /* 1: the event names the other person */
    const char *name;        /* short, for tools */
} deed_t;

#define DEED_MAX 16
extern const deed_t DEEDS[];
extern const int    DEED_N;

/* The deed an event type records, as an index into DEEDS; -1 if none. */
int deed_of(uint8_t event);

#endif /* TW_CHRONICLE_DEED_H */
