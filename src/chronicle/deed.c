#include "deed.h"

/* Only acts whose mechanics exist today. "Came back from the dark alone" is
 * not here: colonists will not go out in the dark alone, and nothing marks
 * the leader being out in it, so there is no moment to record. */
const deed_t DEEDS[] = {
    { (uint8_t)EV_FIRE_LIT,             0u, "LIT FIRE" },
    { (uint8_t)EV_STRANGER_FOUND_ALIVE, 1u, "FOUND ALIVE" },
    { (uint8_t)EV_STRANGER_FOUND_DEAD,  1u, "FOUND DEAD" },
    { (uint8_t)EV_HEARD_DEATH,          1u, "HEARD DEATH" },
};
const int DEED_N = (int)(sizeof DEEDS / sizeof DEEDS[0]);
typedef char tw_deed_max_check[
    ((sizeof DEEDS / sizeof DEEDS[0]) <= DEED_MAX) ? 1 : -1];

int deed_of(uint8_t event)
{
    int i;

    for (i = 0; i < DEED_N; ++i) {
        if (DEEDS[i].event == event) { return i; }
    }
    return -1;
}
