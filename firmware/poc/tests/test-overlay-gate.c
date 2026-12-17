/* test-overlay-gate: host overlay gestures must honor the hold gate, Left+Right
 * opens the Quick Menu, and Left+Right+Play/Pause toggles upscaling.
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

/* Fold one event into the chord. */
static int ev(int hold_on, int left, int right, int play, int value,
              long long now_ms, struct iridium_overlay_chord *c)
{
    return iridium_overlay_chord_event(hold_on, left, right, play, value,
                                       now_ms, c);
}

int main(void)
{
    struct iridium_overlay_chord c;
    int bad = 0;

    if (!iridium_overlay_allowed(0))
        bad += fail("hold off refused the overlay");
    if (iridium_overlay_allowed(1))
        bad += fail("hold on allowed the overlay");

    /* The ordinary chord: Left then Right arms it and the hold deadline opens
     * the menu; releasing the pair earlier opens it at the release. */
    iridium_overlay_chord_reset(&c);
    if (ev(0, 1, 0, 0, 1, 1000, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Left alone opened the menu");
    if (ev(0, 0, 1, 0, 1, 1010, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Left+Right opened the menu before the hold deadline");
    if (!iridium_overlay_chord_pending(&c))
        bad += fail("an armed Left+Right pair was not pending");
    if (iridium_overlay_chord_tick(0, 1100, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Left+Right opened the menu too early");
    if (iridium_overlay_chord_tick(0, 1010 + IRIDIUM_OVERLAY_MENU_HOLD_MS, &c) !=
        IRIDIUM_OVERLAY_MENU)
        bad += fail("Left+Right hold did not open the menu");
    if (ev(0, 0, 1, 0, 2, 1300, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("autorepeat reopened the menu");
    if (ev(0, 1, 0, 0, 0, 1400, &c) != IRIDIUM_OVERLAY_NONE ||
        ev(0, 0, 1, 0, 0, 1410, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("releasing a completed chord produced another action");
    if (iridium_overlay_chord_pending(&c))
        bad += fail("state stayed pending after every key was released");

    /* Releasing either key after both went down opens the menu at once. */
    iridium_overlay_chord_reset(&c);
    ev(0, 1, 0, 0, 1, 2000, &c);
    ev(0, 0, 1, 0, 1, 2010, &c);
    if (ev(0, 1, 0, 0, 0, 2040, &c) != IRIDIUM_OVERLAY_MENU)
        bad += fail("releasing Left+Right did not open the menu");
    ev(0, 0, 1, 0, 0, 2050, &c);

    /* Left+Right+Play/Pause toggles upscaling and never opens the menu. */
    iridium_overlay_chord_reset(&c);
    ev(0, 1, 0, 0, 1, 3000, &c);
    ev(0, 0, 1, 0, 1, 3010, &c);
    if (ev(0, 0, 0, 1, 1, 3060, &c) != IRIDIUM_OVERLAY_UPSCALE)
        bad += fail("Left+Right+Play did not toggle upscaling");
    if (iridium_overlay_chord_tick(0, 3400, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("the upscaling chord also opened the menu");
    ev(0, 1, 0, 0, 0, 3410, &c);
    ev(0, 0, 1, 0, 0, 3420, &c);
    ev(0, 0, 0, 1, 0, 3430, &c);
    if (iridium_overlay_chord_pending(&c))
        bad += fail("upscaling chord stayed pending after release");

    /* Play down first, then Left and Right, is the same gesture. */
    iridium_overlay_chord_reset(&c);
    ev(0, 0, 0, 1, 1, 4000, &c);
    ev(0, 1, 0, 0, 1, 4020, &c);
    if (ev(0, 0, 1, 0, 1, 4030, &c) != IRIDIUM_OVERLAY_UPSCALE)
        bad += fail("Play then Left+Right did not toggle upscaling");
    ev(0, 0, 0, 1, 0, 4100, &c);
    ev(0, 1, 0, 0, 0, 4100, &c);
    ev(0, 0, 1, 0, 0, 4100, &c);

    /* A held guest: nothing opens, and state is cleared. */
    iridium_overlay_chord_reset(&c);
    if (ev(1, 1, 0, 0, 1, 5000, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Left opened the menu while held");
    if (ev(1, 0, 1, 0, 1, 5010, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Left+Right opened the menu while held");
    if (ev(1, 0, 0, 1, 1, 5020, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("Left+Right+Play toggled upscaling while held");
    if (iridium_overlay_chord_pending(&c))
        bad += fail("held chord left state behind");
    if (iridium_overlay_chord_tick(1, 5400, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("held tick opened the menu");

    /* Left was already down when the switch was locked. The hold transition
     * clears the partial chord, so releasing or pressing Right after unlock
     * must not complete it. This is the pocket case. */
    ev(0, 1, 0, 0, 1, 6000, &c);
    iridium_overlay_chord_reset(&c);
    if (ev(0, 0, 1, 0, 1, 6010, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("a key held across the lock completed a chord after unlock");

    /* A chord started under the lock, then unlocked with one key still down:
     * a release or an autorepeat must not complete the old chord. */
    ev(1, 1, 0, 0, 1, 7000, &c);
    ev(1, 0, 1, 0, 1, 7010, &c);
    if (ev(0, 0, 1, 0, 2, 7020, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("unlock plus autorepeat completed the old chord");
    if (ev(0, 0, 1, 0, 0, 7030, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("releasing the old chord opened the menu");
    if (ev(0, 1, 0, 0, 1, 7040, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("a fresh Left after unlock opened the menu alone");
    ev(0, 0, 1, 0, 1, 7050, &c);
    if (iridium_overlay_chord_tick(0, 7050 + IRIDIUM_OVERLAY_MENU_HOLD_MS, &c) !=
        IRIDIUM_OVERLAY_MENU)
        bad += fail("a fresh chord after unlock did not open the menu");

    /* An unrelated key must not disturb a legitimate chord. */
    iridium_overlay_chord_reset(&c);
    if (ev(0, 0, 0, 0, 1, 8000, &c) != IRIDIUM_OVERLAY_NONE)
        bad += fail("an unrelated key opened the menu");

    if (!bad)
        printf("test-overlay-gate: ok\n");
    return bad ? 1 : 0;
}
