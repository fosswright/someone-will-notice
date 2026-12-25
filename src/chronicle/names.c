#include <stdio.h>

#include "names.h"

static const char *HEAD[8] = { "KER", "MAL", "BRAN", "TOR", "SIL", "HAR", "VEN", "OD" };
static const char *TAIL[8] = { "WYN", "DIS", "MOR", "THE", "RIC", "VAL", "NAR", "SK" };

void name_for(uint32_t id, char *buf, size_t cap)
{
    /* The id is MIXED before it is sliced.
     *
     * The first version took bits 0-2 for the head and bits 3-5 for the tail.
     * Ids are monotonic and a colony starts at 1, so every pawn in the first
     * eight had `id >> 3 == 0` and therefore the SAME tail: HARWYN, VENWYN,
     * ODWYN, TORWYN, SILWYN, MALWYN. Sixty-four possible names, and the only
     * ones reachable in practice differed by one syllable.
     *
     * It looked like a working generator in every test that checked names were
     * distinct -- they were distinct -- and the failure was only visible by
     * reading a screen of them together. */
    uint32_t mixed = id * 2654435761u;   /* Knuth's multiplicative hash */

    (void)snprintf(buf, cap, "%s%s", HEAD[mixed & 7u], TAIL[(mixed >> 13) & 7u]);
}

/* ---- places (the overworld) -----------------------------------------------
 *
 * THE SAME MIX-THEN-SLICE THE PAWN NAMES LEARNED THE HARD WAY. The first
 * version of `name_for` took adjacent bits of a monotonic id and produced six
 * names ending -WYN; here the input is already an FNV hash, but the slices are
 * taken far apart anyway, because the seeds a sea and its islands get are
 * neighbours in the index space and the same collapse is one edit away.
 *
 * THE WORDS ARE THE GAME'S VOICE: northern-sea coast words -- holm, ness,
 * skerry, wick, garth, mere -- because that is the register the chronicle and
 * the tide gauge already speak in. Nothing here is Latin and nothing is
 * fantasy; these are the words for wet ground and hard landings. */

/* An island is HEAD + TAIL, both drawn from words that mean something on a
 * coast. Longest pair is SKER + STRAND = 10, inside the 14 the chart allows. */
static const char *const ISLE_HEAD[16] = {
    "KEL", "MOR", "BRAN", "TARN", "OSK", "HAL", "VEN", "DRIM",
    "SELK", "GARN", "ULL", "PEN", "CARR", "WICK", "FELL", "SKER"
};
static const char *const ISLE_TAIL[16] = {
    "MERE", "HOLM", "NESS", "REACH", "SKAW", "WICK", "FORD", "TOFT",
    "GARTH", "STRAND", "SCAR", "HOWE", "THWAITE", "BY", "DALE", "SKERRY"
};

/* A sea is DESCRIBED, not named: an adjective and a word for a body of water.
 * Longest pair is DROWNED + STRAIT = 14 with the space, which is the bound. */
static const char *const SEA_ADJ[16] = {
    "GREY", "LONG", "HOLLOW", "COLD", "BLACK", "STILL", "WIDE", "DROWNED",
    "BITTER", "PALE", "GREEN", "IRON", "SLOW", "DEEP", "WHITE", "LOW"
};
static const char *const SEA_NOUN[8] = {
    "REACH", "SOUND", "SEA", "BIGHT", "FIRTH", "GULF", "STRAIT", "WATER"
};

void name_island(uint32_t seed, char *buf, size_t cap)
{
    uint32_t mixed = seed * 2654435761u;

    (void)snprintf(buf, cap, "%s%s", ISLE_HEAD[mixed & 15u],
                   ISLE_TAIL[(mixed >> 13) & 15u]);
}

void name_sea(uint32_t seed, char *buf, size_t cap)
{
    uint32_t mixed = seed * 2246822519u;   /* a different multiplier, so a sea
                                            * and an island at neighbouring
                                            * seeds do not move in step */

    (void)snprintf(buf, cap, "%s %s", SEA_ADJ[mixed & 15u],
                   SEA_NOUN[(mixed >> 13) & 7u]);
}
