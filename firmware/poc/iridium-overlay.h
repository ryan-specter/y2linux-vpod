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
 *   - Menu/Back + Play/Pause opens the Quick Menu on both Y1 (no power
 *     button) and Y2 (alongside Y2's 0.5 s Power hold).
 *   - Menu + Select together also opens the Quick Menu (Menu/Back plus Center
 *     in evdev) when opted out of Hold Power.
 *   - Left + Right + Play/Pause together toggles guest upscaling, so the
 *     native 320x240 frame can be observed and compared.
 *   - A guest hypercall may ask for the Quick Menu page.
 *
 * There is no host "hold Menu to leave" gesture: every button press and hold
 * reaches the guest, so the firmware sees when the owner holds its buttons.
 * When hold is on, all of them are refused. Every key is still forwarded to
 * the guest in the normal path; on a completed gesture the caller sends the
 * releases itself and swallows the remaining chord-key events until every key
 * is up, so the guest cannot be left with a stuck key. The chord state is
 * reset while held, so unlocking with one finger still on a key cannot
 * complete a chord that began under the lock.
 */
#ifndef IRIDIUM_OVERLAY_H
#define IRIDIUM_OVERLAY_H

enum iridium_overlay_action {
    IRIDIUM_OVERLAY_NONE = 0,
    IRIDIUM_OVERLAY_MENU,
    IRIDIUM_OVERLAY_UPSCALE
};

struct iridium_overlay_chord {
    int menu_down;
    int select_down;
    int left_down;
    int right_down;
    int play_down;
    int fired;          /* the gesture resolved; wait for all keys to rise */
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
    chord->menu_down = 0;
    chord->select_down = 0;
    chord->left_down = 0;
    chord->right_down = 0;
    chord->play_down = 0;
    chord->fired = 0;
}

/* Fold one Menu/Select/Left/Right/Play event into the chord. Returns the
 * action this event completes, or IRIDIUM_OVERLAY_NONE. The caller still
 * forwards events to the guest; on a completed gesture it sends the releases
 * itself so the guest cannot be left with a stuck key.
 *
 * value is the evdev value: 0 release, 1 press, 2 autorepeat. Autorepeat
 * never starts a gesture. While hold is on the state is cleared on every
 * event, which makes the next chord start from a fresh press after unlock. */
static inline int iridium_overlay_chord_event(int hold_on, int is_menu,
                                              int is_select, int is_left,
                                              int is_right, int is_play,
                                              int value,
                                              struct iridium_overlay_chord *c)
{
    if (!is_menu && !is_select && !is_left && !is_right && !is_play)
        return IRIDIUM_OVERLAY_NONE;
    if (!iridium_overlay_allowed(hold_on)) {
        iridium_overlay_chord_reset(c);
        return IRIDIUM_OVERLAY_NONE;
    }

    if (value != 2) {
        if (is_menu)
            c->menu_down = value != 0;
        if (is_select)
            c->select_down = value != 0;
        if (is_left)
            c->left_down = value != 0;
        if (is_right)
            c->right_down = value != 0;
        if (is_play)
            c->play_down = value != 0;
    }

    if (!c->menu_down && !c->select_down &&
        !c->left_down && !c->right_down && !c->play_down) {
        c->fired = 0;
        return IRIDIUM_OVERLAY_NONE;
    }
    if (c->fired)
        return IRIDIUM_OVERLAY_NONE;

    if (c->menu_down && (c->select_down || c->play_down)) {
        c->fired = 1;
        return IRIDIUM_OVERLAY_MENU;
    }
    if (c->left_down && c->right_down && c->play_down) {
        c->fired = 1;
        return IRIDIUM_OVERLAY_UPSCALE;
    }
    return IRIDIUM_OVERLAY_NONE;
}

#endif
