#ifndef TW_CHRONICLE_NAMES_H
#define TW_CHRONICLE_NAMES_H

#include <stddef.h>
#include <stdint.h>

/* Spec 7.6's syllable table, minimal version.
 *
 * Deterministic from the entity id: no state, no storage, and the same pawn is
 * the same name in every reading of the chronicle -- including a sealed one
 * read by a later colony, which is the property that matters.
 *
 * THE EPITHET SYSTEM IS NOT BUILT. 7.6's "Called the Unmourned" is derived
 * from chronicle queries and is the half that makes a name into a
 * characterisation. What exists here is the naming half only. */
void name_for(uint32_t id, char *buf, size_t cap);

/* PLACES, FROM THE SAME MACHINERY AND FOR THE SAME REASON.
 *
 * DETERMINISTIC FROM THE SEED AND STORED NOWHERE. An island's name is a
 * function of the seed the generator gave it, so the overworld record carries
 * no strings at all -- 256 names at 16 bytes would be 4 KiB in the save
 * describing something the seed already says. The same island is the same name
 * in every session and in a chronicle read years later, which is the property
 * `name_for` exists for, one scope out.
 *
 * UPPERCASE AND AT MOST 14 CHARACTERS: the font has no lower case, and the
 * chart's cartouche and the sea's label are laid out against that bound.
 *
 * A SEA IS TWO WORDS AND AN ISLAND IS ONE, which is how charts read: the water
 * is described and the land is named. */
#define NAME_PLACE_MAX 15u   /* 14 characters and a terminator */

void name_island(uint32_t seed, char *buf, size_t cap);
void name_sea(uint32_t seed, char *buf, size_t cap);

#endif /* TW_CHRONICLE_NAMES_H */
