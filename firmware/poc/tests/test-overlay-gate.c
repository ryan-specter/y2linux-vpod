/* test-overlay-gate: the Iridium host overlay must not open while the guest
 * shows its padlock, and a chord that began under the lock must not complete
 * after unlocking.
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

int main(void)
{
    struct iridium_overlay_chord c = { 0, 0 };
    int bad = 0;

    if (!iridium_overlay_allowed(0))
        bad += fail("hold off refused the overlay");
    if (iridium_overlay_allowed(1))
        bad += fail("hold on allowed the overlay");

    /* The ordinary chord: Left then Right opens once, on Right's press. */
    if (iridium_overlay_chord_event(0, 1, 0, 1, &c.left_down, &c.right_down))
        bad += fail("Left alone opened the menu");
    if (!iridium_overlay_chord_event(0, 0, 1, 1, &c.left_down, &c.right_down))
        bad += fail("Left+Right did not open the menu");
    if (c.left_down || c.right_down)
        bad += fail("the completed chord left a key down");
    if (iridium_overlay_chord_event(0, 0, 1, 2, &c.left_down, &c.right_down))
        bad += fail("autorepeat opened the menu");

    /* A held guest: both keys are still delivered by the caller, but the host
     * must never see a completed chord. */
    c.left_down = c.right_down = 0;
    if (iridium_overlay_chord_event(1, 1, 0, 1, &c.left_down, &c.right_down))
        bad += fail("Left opened the menu while held");
    if (iridium_overlay_chord_event(1, 0, 1, 1, &c.left_down, &c.right_down))
        bad += fail("Left+Right opened the menu while held");
    if (c.left_down || c.right_down)
        bad += fail("held chord left state behind");

    /* Left was already down when the switch was locked. The hold transition
     * clears the partial chord, so releasing or pressing Right after unlock
     * must not complete it. This is the pocket case: a thumb resting on Prev
     * when the owner locks, then unlocking with it still there. */
    c.left_down = 1;
    c.right_down = 0;
    iridium_overlay_chord_reset(&c);
    if (iridium_overlay_chord_event(0, 0, 1, 1, &c.left_down, &c.right_down))
        bad += fail("a key held across the lock completed a chord after unlock");

    /* A chord started under the lock, then unlocked with one key still down:
     * a release or an autorepeat must not complete the old chord. */
    if (iridium_overlay_chord_event(1, 1, 0, 1, &c.left_down, &c.right_down))
        bad += fail("locked chord pressed Left");
    if (iridium_overlay_chord_event(1, 0, 1, 1, &c.left_down, &c.right_down))
        bad += fail("locked chord pressed Right");
    if (iridium_overlay_chord_event(0, 0, 1, 2, &c.left_down, &c.right_down))
        bad += fail("unlock plus autorepeat completed the old chord");
    if (iridium_overlay_chord_event(0, 0, 1, 0, &c.left_down, &c.right_down))
        bad += fail("releasing the old chord opened the menu");
    if (iridium_overlay_chord_event(0, 1, 0, 1, &c.left_down, &c.right_down))
        bad += fail("a fresh Left after unlock opened the menu alone");
    if (!iridium_overlay_chord_event(0, 0, 1, 1, &c.left_down, &c.right_down))
        bad += fail("a fresh chord after unlock did not open the menu");

    /* An unrelated key must not disturb a legitimate chord. */
    if (iridium_overlay_chord_event(0, 0, 0, 1, &c.left_down, &c.right_down))
        bad += fail("an unrelated key opened the menu");

    if (!bad)
        printf("test-overlay-gate: ok\n");
    return bad ? 1 : 0;
}
