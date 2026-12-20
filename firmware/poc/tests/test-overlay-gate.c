/* test-overlay-gate: host overlay gestures must honor the hold gate,
 * Menu+Select opens the Quick Menu, Left+Right+Play/Pause toggles upscaling,
 * and Left+Right alone stays guest navigation.
 *
 * Usage: compiled and run by test-overlay-gate.sh.
 */
#include "../iridium-overlay.h"

#include <stdio.h>

/* Report one failed assertion with a stable prefix. */
static int fail(const char *why)
{
    fprintf(stderr, "test-overlay-gate: FAIL: %s\n", why);
    return 1;
}

/* Fold one event into the chord: menu, select, left, right, play. */
static int ev(int hold_on, int menu, int select, int left, int right, int play,
              int value, struct iridium_overlay_chord *c)
{
    return iridium_overlay_chord_event(hold_on, menu, select, left, right,
                                       play, value, c);
}

int main(void)
{
    struct iridium_overlay_chord c;
    int bad = 0;

    if (!iridium_overlay_allowed(0))
        bad += fail("hold off refused the overlay");
    if (iridium_overlay_allowed(1))
        bad += fail("hold on allowed the overlay");

    /* Menu + Select opens the Quick Menu as soon as both are down, in either
     * order. */
    iridium_overlay_chord_reset(&c);
    if (ev(0, 1, 0, 0, 0, 0, 1, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Menu alone opened the Quick Menu");
    if (ev(0, 0, 1, 0, 0, 0, 1, &c) != IRIDIUM_OVERLAY_MENU)
        bad += fail("Menu+Select did not open the Quick Menu");
    if (ev(0, 0, 1, 0, 0, 0, 2, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("autorepeat reopened the Quick Menu");
    ev(0, 1, 0, 0, 0, 0, 0, &c);
    if (ev(0, 0, 1, 0, 0, 0, 0, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("releasing a completed Menu+Select produced another action");
    iridium_overlay_chord_reset(&c);
    ev(0, 0, 1, 0, 0, 0, 1, &c);
    if (ev(0, 1, 0, 0, 0, 0, 1, &c) != IRIDIUM_OVERLAY_MENU)
        bad += fail("Select then Menu did not open the Quick Menu");
    ev(0, 1, 0, 0, 0, 0, 0, &c);
    ev(0, 0, 1, 0, 0, 0, 0, &c);
    ev(0, 1, 0, 0, 0, 0, 1, &c);
    if (ev(0, 0, 1, 0, 0, 0, 1, &c) != IRIDIUM_OVERLAY_MENU)
        bad += fail("a fresh Menu+Select after release did not open the menu");
    ev(0, 1, 0, 0, 0, 0, 0, &c);
    ev(0, 0, 1, 0, 0, 0, 0, &c);

    /* Left + Right alone is guest navigation, not a host gesture. */
    iridium_overlay_chord_reset(&c);
    ev(0, 0, 0, 1, 0, 0, 1, &c);
    if (ev(0, 0, 0, 0, 1, 0, 1, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Left+Right alone opened the Quick Menu");
    ev(0, 0, 0, 1, 0, 0, 0, &c);
    ev(0, 0, 0, 0, 1, 0, 0, &c);

    /* Left + Right + Play/Pause toggles upscaling, in any key order. */
    iridium_overlay_chord_reset(&c);
    ev(0, 0, 0, 1, 0, 0, 1, &c);
    ev(0, 0, 0, 0, 1, 0, 1, &c);
    if (ev(0, 0, 0, 0, 0, 1, 1, &c) != IRIDIUM_OVERLAY_UPSCALE)
        bad += fail("Left+Right+Play did not toggle upscaling");
    if (ev(0, 0, 0, 0, 0, 1, 2, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("autorepeat toggled upscaling again");
    ev(0, 0, 0, 1, 0, 0, 0, &c);
    ev(0, 0, 0, 0, 1, 0, 0, &c);
    if (ev(0, 0, 0, 0, 0, 1, 0, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("releasing the upscaling chord produced another action");
    iridium_overlay_chord_reset(&c);
    ev(0, 0, 0, 0, 0, 1, 1, &c);
    ev(0, 0, 0, 1, 0, 0, 1, &c);
    if (ev(0, 0, 0, 0, 1, 0, 1, &c) != IRIDIUM_OVERLAY_UPSCALE)
        bad += fail("Play then Left+Right did not toggle upscaling");
    ev(0, 0, 0, 0, 0, 1, 0, &c);
    ev(0, 0, 0, 1, 0, 0, 0, &c);
    ev(0, 0, 0, 0, 1, 0, 0, &c);

    /* Hold gates both gestures and clears partial state. */
    iridium_overlay_chord_reset(&c);
    if (ev(1, 0, 1, 0, 0, 0, 1, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Select opened the Quick Menu while held");
    if (ev(1, 1, 0, 0, 0, 0, 1, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Menu+Select opened the Quick Menu while held");
    if (ev(1, 0, 0, 1, 0, 0, 1, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Left opened the chord while held");
    if (ev(1, 0, 0, 0, 1, 1, 1, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Left+Right+Play toggled upscaling while held");
    /* A key pressed under the lock is not part of a chord after unlock; a
     * fresh Menu+Select after unlock works. */
    ev(1, 1, 0, 0, 0, 0, 1, &c);
    if (ev(0, 0, 1, 0, 0, 0, 1, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Select after hold completed a chord that began while held");
    ev(0, 0, 1, 0, 0, 0, 0, &c);
    ev(0, 1, 0, 0, 0, 0, 1, &c);
    if (ev(0, 0, 1, 0, 0, 0, 1, &c) != IRIDIUM_OVERLAY_MENU)
        bad += fail("a fresh Menu+Select after hold did not open the menu");
    ev(0, 1, 0, 0, 0, 0, 0, &c);
    ev(0, 0, 1, 0, 0, 0, 0, &c);

    /* A key held across the lock cannot complete a chord after unlock. */
    iridium_overlay_chord_reset(&c);
    ev(0, 1, 0, 0, 0, 0, 1, &c);
    iridium_overlay_chord_reset(&c);
    if (ev(0, 0, 1, 0, 0, 0, 1, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("a key held across the lock completed a chord after unlock");
    iridium_overlay_chord_reset(&c);
    ev(0, 0, 0, 1, 0, 0, 1, &c);
    ev(0, 0, 0, 0, 1, 0, 1, &c);
    iridium_overlay_chord_reset(&c);
    if (ev(0, 0, 0, 0, 0, 1, 1, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("an old Left+Right pair completed upscaling after unlock");

    /* A chord started under the lock, then unlocked with one key still down:
     * a release or an autorepeat must not complete the old chord. */
    ev(1, 1, 0, 0, 0, 0, 1, &c);
    ev(1, 0, 0, 0, 0, 1, 1, &c);
    if (ev(0, 0, 1, 0, 0, 0, 1, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("unlock plus a fresh select completed the old chord");
    if (ev(0, 1, 0, 0, 0, 0, 2, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("unlock plus autorepeat completed the old chord");
    if (ev(0, 0, 1, 0, 0, 0, 0, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("releasing the old chord opened the menu");
    ev(0, 1, 0, 0, 0, 0, 1, &c);
    if (ev(0, 0, 1, 0, 0, 0, 1, &c) != IRIDIUM_OVERLAY_MENU)
        bad += fail("a fresh chord after unlock did not open the menu");
    ev(0, 1, 0, 0, 0, 0, 0, &c);
    ev(0, 0, 1, 0, 0, 0, 0, &c);

    /* An unrelated key must not disturb a legitimate chord. */
    iridium_overlay_chord_reset(&c);
    if (ev(0, 0, 0, 0, 0, 0, 1, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("an unrelated key opened the menu");

    if (!bad)
        printf("test-overlay-gate: ok\n");
    return bad ? 1 : 0;
}
