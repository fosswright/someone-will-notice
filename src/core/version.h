#ifndef TW_CORE_VERSION_H
#define TW_CORE_VERSION_H

#include <stdint.h>

#define TW_MAGIC 0x54574152u   /* "TWAR" */

/* Three independent numbers, and these two are separate
 * ON PURPOSE. Chronicles outlive the runs that wrote them: a sealed
 * chronicle seeds a future colony, so it must still parse months later.
 * Coupling it to the save schema would force a chronicle migration every time
 * a pawn field changes. Saves are disposable; chronicles are not. */
/* 4 since the elevation band and the per-tile seen state were appended to
 * the payload. */
/* 13 since First Tide: the slice block (camp, strangers, props, wood). */
/* 18 since the overworld chunk: the SITE and the REGION are in the file. A
 * save used to reload at the loading build's scale -- the tide's range, its
 * marks and its period all came from macros, so a file carried none of them.
 * Now they are the site's, and a site not in the save is a world that changes
 * shape when you open it. */
/* 19 since the generator: the whole ARCHIPELAGO is in the file. The island
 * alone was not enough -- the world persists for the save, and a file
 * holding one island would have the other forty redrawn from the seed, which
 * works only while the generator never changes. */
/* 25 since the roles table: a pawn's roles byte is a bit per SIM_ROLES entry. */
/* 26 since the roles widened: they and belief ride a people block at the end. */
/* 27 since practice: ticks of each role's work, per pawn, at the end. */
/* 28 since the five activities: role bits and practice fold into DIG, CUT,
 * GATHER, BUILD, HAUL. */
/* 29 since succession: the tick each person joined, at the end. */
/* 30 since seasons: the world's day of the year at the run's start. */
/* 31 since arrivals: the island's arrival clock and how each person came. */
/* 32 since wreckage: the wreckage clock and the pieces lying on the island. */
/* 33 since the camp's gate: whether a fire has been lit, in a byte wreckage
 * reserved. */
/* 34 since the short spell: whether its food line has been said, in the
 * byte wreckage reserved last. */
/* 35 since the warned climb: each colonist's home floor, in the byte
 * practice reserved. */
/* 36 since the later-tide line: whether it has been said, in the byte the
 * arrival clock's head reserved. */
/* 37 since the storms: the coming one's tide, how many were lived through and
 * the highest they brought the water, in a block at the end. */
/* 38 since the night's stories: how much of theirs each person has told, in
 * a block at the end. */
/* 39 since the storm's reckoning counts food: what the sea took of each, in
 * bytes the storms' block reserved. */
#define TW_SAVE_SCHEMA      39u
/* 3 since ref 0 was reserved as "none". A schema-2 chronicle
 * is REFUSED rather than migrated, because the conversion is not decidable --
 * `actor == 0` on an EV_ABANDONED record means either the pawn holding ref 0
 * or nobody, and nothing in the record separates them. The loader
 * refuses what it does not recognise rather than reading garbage. */
#define TW_CHRONICLE_SCHEMA 3u

uint32_t    tw_magic(void);
uint32_t    tw_save_schema(void);
uint32_t    tw_chronicle_schema(void);
const char *tw_product_version(void);

#endif /* TW_CORE_VERSION_H */
