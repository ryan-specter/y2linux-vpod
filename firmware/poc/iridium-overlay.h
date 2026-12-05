/* Iridium overlays inside a running vPod guest.
 *
 * The guest owns the click wheel and buttons. RetailOS, Rockbox and their
 * forks also own the meaning of their hold switch: a firmware may ignore
 * every key while the padlock is shown, or deliberately keep some controls
 * (a Rockbox setting, a dock remote) alive. The host must not invent a
 * different policy.
 *
 * These helpers therefore gate only the host-side gestures:
 *
 *   - Left + Right together opens the Quick Menu (previous + next on the
 *     wheel; KEY_LEFT/KEY_RIGHT in evdev).
 *   - Holding Menu leaves the guest for the selector.
 *   - A guest hypercall may ask for the Quick Menu page.
 *
 * When hold is on, all three are refused. Every key is still forwarded to
 * the guest in the normal path, so the firmware's own hold behavior remains
 * exactly 1:1. The chord state is reset while held, so unlocking with one
 * finger still on a key cannot complete a chord that began under the lock.
 */
#ifndef IRIDIUM_OVERLAY_H
#define IRIDIUM_OVERLAY_H

struct iridium_overlay_chord {
    int left_down;
    int right_down;
};

/* 1 when a host overlay may be shown for this guest hold state. */
static inline int iridium_overlay_allowed(int hold_on)
{
    return !hold_on;
}

/* Forget a chord in progress. The caller must do this whenever the hold
 * switch changes, including lock and unlock, even if no Left/Right event
 * arrives at that moment. A key held from before the lock must not be able to
 * complete a chord after the owner unlocks with it still down. */
static inline void iridium_overlay_chord_reset(struct iridium_overlay_chord *chord)
{
    chord->left_down = 0;
    chord->right_down = 0;
}

/* Fold one Left/Right event into the chord and return 1 only when this event
 * completes a permitted chord. The caller still forwards the event to the
 * guest; on a completed chord it sends both releases, as the old inline code
 * did, so the guest cannot be left with a stuck key.
 *
 * value is the evdev value: 0 release, 1 press, 2 autorepeat. Autorepeat
 * never opens a menu. While hold is on the remembered state is cleared on
 * every event, which makes the next chord start from a fresh press after the
 * owner unlocks.
 */
static inline int iridium_overlay_chord_event(int hold_on, int is_left,
                                              int is_right, int value,
                                              int *left_down, int *right_down)
{
    if (!is_left && !is_right)
        return 0;
    if (!iridium_overlay_allowed(hold_on)) {
        *left_down = 0;
        *right_down = 0;
        return 0;
    }
    if (value != 2) {
        if (is_left)
            *left_down = value != 0;
        if (is_right)
            *right_down = value != 0;
    }
    if (*left_down && *right_down && value == 1) {
        *left_down = 0;
        *right_down = 0;
        return 1;
    }
    return 0;
}

#endif
