/* Keep screen on (USB): the decision and the input it sends.
 * See keep_awake.h for the contract; this file holds no state. */
#include "keep_awake.h"

int keep_awake_tick(const struct keep_awake_io *io, char power_state,
                    int guest_running, long now_s, long *next_s)
{
    if (now_s < *next_s)
        return 0;
    *next_s = now_s + KEEP_AWAKE_S;
    /* 'c' is charging, 'f' is powered with the battery full, and 'r' is
     * external power resting (Not charging): all three mean a cable. Anything
     * else is the battery, and the setting does not apply unless the testing
     * override asked for it. */
    int forced = io->force_present && io->force_present();
    if (!forced && power_state != 'c' && power_state != 'f' && power_state != 'r')
        return 0;
    if (!guest_running)
        return 0;
    /* Someone is using the player: their input keeps the backlight on, and an
     * 'e','q' pair interleaved with their own detents shifts their selection
     * (the guest drops counts its interface has not fetched when a new touch
     * begins, so the pair need not cancel). */
    if (io->last_input_s) {
        long last = io->last_input_s();
        if (last > 0 && now_s - last < KEEP_AWAKE_S)
            return 0;
    }
    if (!io->flag_present())
        return 0;
    /* 'e' is one detent forward and 'q' one back, so the position returns to
     * where it started. The guest sees two detents, which is the input its
     * backlight timer answers to. */
    io->key('e');
    io->key('q');
    return 1;
}
