/* keys -- the button names in a hint, as this machine calls them.
 *
 * Hints are written for the Miyoo ("A CONFIRM   B CANCEL"). On a PC the
 * backend names the key that does the same, and the hint is rewritten as it
 * is drawn, so no text has to exist twice. */

#include <string.h>

#include "game.h"
#include "platform.h"

#define KEYS_CAP  72
#define KEYS_BUFS 3     /* hints one screen may hold at once */

static const struct { const char *word; uint32_t btn; } WORDS[] = {
    { "A", TW_BTN_A },   { "B", TW_BTN_B },   { "X", TW_BTN_X },
    { "Y", TW_BTN_Y },   { "L1", TW_BTN_L1 }, { "R1", TW_BTN_R1 },
    { "START", TW_BTN_START }, { "SELECT", TW_BTN_SELECT }, { "D-PAD", TW_BTN_UP }
};

/* The key for the word of `n` letters at `s`, or NULL when it is no button. */
static const char *key_for(const char *s, size_t n)
{
    size_t i;

    for (i = 0u; i < (sizeof WORDS / sizeof WORDS[0]); ++i) {
        if ((strlen(WORDS[i].word) == n) && (strncmp(WORDS[i].word, s, n) == 0)) {
            return plat_key_name(WORDS[i].btn);
        }
    }
    return NULL;
}

/* ONLY FOR HINTS. A button is a word at the start of the line, after a gap of
 * two spaces or more, or straight after another button ("L1 R1 PAWN"). */
const char *keys_text(const char *hint)
{
    static char buf[KEYS_BUFS][KEYS_CAP];
    static int  next;
    char       *out;
    size_t      o     = 0u;
    int         may   = 1;
    const char *s     = hint;

    if ((hint == NULL) || (plat_key_name(TW_BTN_A) == NULL)) { return hint; }
    out  = buf[next];
    next = (next + 1) % KEYS_BUFS;
    while (*s != '\0') {
        size_t      n    = strcspn(s, " ");
        size_t      gap  = strspn(s + n, " ");
        const char *key  = (may != 0) ? key_for(s, n) : NULL;
        const char *word = (key != NULL) ? key : s;
        size_t      len  = (key != NULL) ? strlen(key) : n;

        if ((o + len + gap) >= (size_t)KEYS_CAP) { return hint; }
        (void)memcpy(out + o, word, len);
        o += len;
        (void)memset(out + o, ' ', gap);
        o += gap;
        may = ((key != NULL) || (gap >= 2u)) ? 1 : 0;
        s += n + gap;
    }
    out[o] = '\0';
    return out;
}
