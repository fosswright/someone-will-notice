/* The string table's runtime half: placeholder filling and names. The
 * strings themselves are in text_table.h, generated from content/text.md. */

#include <stdio.h>
#include <string.h>

#include "chron.h"
#include "game.h"
#include "names.h"

/* Appends `src` to out[*len], never past cap-1. */
static void put(char *out, size_t cap, size_t *len, const char *src)
{
    size_t i;

    for (i = 0u; (src[i] != '\0') && ((*len + 1u) < cap); ++i) {
        out[*len] = src[i];
        (*len)++;
    }
    out[*len] = '\0';
}

size_t text_fill(char *out, size_t cap, const char *tmpl, const char *name,
                 const char *name2, const char *leader, int n)
{
    size_t len = 0u;
    size_t i   = 0u;
    int    names_used = 0;
    char   num[16];

    if ((out == NULL) || (cap == 0u)) { return 0u; }
    out[0] = '\0';
    if (tmpl == NULL) { return 0u; }
    (void)snprintf(num, sizeof num, "%d", n);

    while ((tmpl[i] != '\0') && ((len + 1u) < cap)) {
        if (strncmp(&tmpl[i], "{NAME}", 6u) == 0) {
            const char *who = (names_used == 0) ? name : name2;

            if (who == NULL) { who = (name != NULL) ? name : "SOMEONE"; }
            put(out, cap, &len, who);
            names_used++;
            i += 6u;
        } else if (strncmp(&tmpl[i], "{LEADER}", 8u) == 0) {
            put(out, cap, &len, (leader != NULL) ? leader : "THE ELDER");
            i += 8u;
        } else if (strncmp(&tmpl[i], "{N}", 3u) == 0) {
            put(out, cap, &len, num);
            i += 3u;
        } else {
            out[len++] = tmpl[i++];
            out[len]   = '\0';
        }
    }
    return len;
}

void text_pawn_name(int pawn, char *buf, size_t cap)
{
    if ((pawn < 0) || (pawn >= g_sim.pawn_n)) {
        (void)snprintf(buf, cap, "SOMEONE");
        return;
    }
    /* The same derivation as the dossier, so a name matches everywhere. */
    name_for((chron_run_ordinal() * 65537u) ^ g_sim.pawn[pawn].id.v, buf, cap);
}

int text_alive_count(void)
{
    int n = 0;
    int i;

    /* "Of you": the colony, not the strangers nobody has found yet. */
    for (i = 0; i < g_sim.pawn_n; ++i) {
        if ((g_sim.pawn[i].alive != 0u) && (g_sim.pawn[i].joined != 0u)) { n++; }
    }
    return n;
}
