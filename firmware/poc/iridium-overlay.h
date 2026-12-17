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
 *   - Left + Right + Play/Pause together toggles guest upscaling, so the
 *     native 320x240 frame can be observed and compared.
 *   - Holding Menu leaves the guest for the selector.
 *   - A guest hypercall may ask for the Quick Menu page.
 *
 * When hold is on, all of them are refused. Every key is still forwarded to
 * the guest in the normal path (the caller swallows only keys that are part
 * of a pending chord), so the firmware's own hold behavior remains 1:1. The
 * chord state is reset while held, so unlocking with one finger still on a
 * key cannot complete a chord that began under the lock.
 *
 * Left + Right waits a short moment for Play/Pause before it opens the menu.
 * Without that wait the menu would open on the second press and the third
 * key could never join the gesture.
 */
#ifndef IRIDIUM_OVERLAY_H
#define IRIDIUM_OVERLAY_H

#define IRIDIUM_OVERLAY_MENU_HOLD_MS 220

enum iridium_overlay_action {
    IRIDIUM_OVERLAY_NONE = 0,
    IRIDIUM_OVERLAY_MENU,
    IRIDIUM_OVERLAY_UPSCALE
};

struct iridium_overlay_chord {
    int left_down;
    int right_down;
    int play_down;
    int fired;          /* the gesture resolved; wait for all keys to rise */
    long long armed_ms; /* when Left+Right first were both down, 0 = no */
};

/* 1 when a host overlay may be shown for this guest hold state. */
static inline int iridium_overlay_allowed(int hold_on)
{
    return !hold_on;
}

/* Forget a chord in progress. The caller must do this whenever the hold
 * switch changes, including lock and unlock, even if no key event arrives at
 * that moment. A key held from before the lock must not be able to complete a
 * chord after the owner unlocks with it still down. */
static inline void iridium_overlay_chord_reset(struct iridium_overlay_chord *chord)
{
    chord->left_down = 0;
    chord->right_down = 0;
    chord->play_down = 0;
    chord->fired = 0;
    chord->armed_ms = 0;
}

/* Fold one Left/Right/Play event into the chord. Returns the action this
 * event completes, or IRIDIUM_OVERLAY_NONE. The caller still forwards events
 * to the guest except while iridium_overlay_chord_pending() is true; on a
 * completed gesture it sends the releases itself so the guest cannot be left
 * with a stuck key.
 *
 * value is the evdev value: 0 release, 1 press, 2 autorepeat. Autorepeat
 * never starts a gesture. While hold is on the state is cleared on every
 * event, which makes the next chord start from a fresh press after unlock. */
static inline int iridium_overlay_chord_event(int hold_on, int is_left,
                                              int is_right, int is_play,
                                              int value, long long now_ms,
                                              struct iridium_overlay_chord *c)
{
    if (!is_left && !is_right && !is_play)
        return IRIDIUM_OVERLAY_NONE;
    if (!iridium_overlay_allowed(hold_on)) {
        iridium_overlay_chord_reset(c);
        return IRIDIUM_OVERLAY_NONE;
    }

    int was_armed = c->armed_ms != 0;
    if (value != 2) {
        if (is_left)
            c->left_down = value != 0;
        if (is_right)
            c->right_down = value != 0;
        if (is_play)
            c->play_down = value != 0;
    }

    if (!c->left_down && !c->right_down && !c->play_down) {
        c->fired = 0;
        c->armed_ms = 0;
        return IRIDIUM_OVERLAY_NONE;
    }
    if (c->fired)
        return IRIDIUM_OVERLAY_NONE;

    if (c->left_down && c->right_down && c->play_down) {
        c->fired = 1;
        c->armed_ms = 0;
        return IRIDIUM_OVERLAY_UPSCALE;
    }
    /* Releasing either wheel key after both were held together opens the
     * Quick Menu without waiting for the hold timer. Play/Pause was never
     * part of an armed Left+Right pair, so its release is not a pair end. */
    if (was_armed && value == 0 && !c->play_down &&
        !(c->left_down && c->right_down)) {
        c->fired = 1;
        c->armed_ms = 0;
        return IRIDIUM_OVERLAY_MENU;
    }
    if (c->left_down && c->right_down && !c->play_down) {
        if (!c->armed_ms)
            c->armed_ms = now_ms > 0 ? now_ms : 1;
        if (now_ms - c->armed_ms >= IRIDIUM_OVERLAY_MENU_HOLD_MS) {
            c->fired = 1;
            c->armed_ms = 0;
            return IRIDIUM_OVERLAY_MENU;
        }
    } else if (!(c->left_down && c->right_down)) {
        c->armed_ms = 0;
    }
    return IRIDIUM_OVERLAY_NONE;
}

/* Advance the Left+Right hold timer. Call every main-loop pass; the poll
 * period is a few milliseconds, so the menu opens at the hold deadline when
 * no Play/Pause key arrives to turn the gesture into an upscaling toggle. */
static inline int iridium_overlay_chord_tick(int hold_on, long long now_ms,
                                             struct iridium_overlay_chord *c)
{
    if (!iridium_overlay_allowed(hold_on)) {
        iridium_overlay_chord_reset(c);
        return IRIDIUM_OVERLAY_NONE;
    }
    if (c->fired || !c->armed_ms)
        return IRIDIUM_OVERLAY_NONE;
    if (!c->left_down || !c->right_down) {
        c->armed_ms = 0;
        return IRIDIUM_OVERLAY_NONE;
    }
    if (c->play_down)
        return IRIDIUM_OVERLAY_NONE;
    if (now_ms - c->armed_ms >= IRIDIUM_OVERLAY_MENU_HOLD_MS) {
        c->fired = 1;
        c->armed_ms = 0;
        return IRIDIUM_OVERLAY_MENU;
    }
    return IRIDIUM_OVERLAY_NONE;
}

/* 1 while a chord is waiting for its third key or for all keys to rise. The
 * front end swallows its keys during this window so the guest does not see a
 * half chord as ordinary navigation presses. */
static inline int iridium_overlay_chord_pending(const struct iridium_overlay_chord *c)
{
    return c->armed_ms != 0 ||
           (c->fired && (c->left_down || c->right_down || c->play_down));
}

#endif
