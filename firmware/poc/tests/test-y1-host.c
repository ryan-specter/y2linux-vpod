/*
 * test-y1-host: the Innioasis Y1 host profile against the parity contract.
 *
 * Compiled with -DIR_DEVICE_Y1_NUGGET=1: no player, no I2C, no framebuffer.
 * It checks the device profile's capability flags, the 8-pad wheel geometry
 * and the host gestures a player with no Power button relies on.
 */
#include "iridium-wheel-pad.h"
#include "iridium-overlay.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define PAD(p) (1 << (p))

int main(void)
{
    struct iridium_overlay_chord c;

    /* The capabilities the Y1 profile declares. The front end and the runner
     * gate on these, never on a platform name. */
    assert(strcmp(IR_DEV_SHORT_NAME, "Y1") == 0);
    assert(IR_DEV_HAS_POWER_KEY == 0);       /* Select is the wake button */
    assert(IR_DEV_HAS_VOLUME_KEYS == 0);
    assert(IR_DEV_HAS_WHEEL_I2C_PAD == 0);   /* /proc/y1_wheel_pads, 8 pads */
    assert(IR_DEV_HAS_GPU_DRM == 0);         /* the CPU scaler drives the panel */
    assert(IR_DEV_HAS_RAW_GADGET == 1);      /* USB role passthrough */
    assert(IR_DEV_HAS_ALSA == 1);            /* direct ALSA PCM, no amixer */
    assert(IR_DEV_PANEL_WIDTH == 480 && IR_DEV_PANEL_HEIGHT == 360);
    assert(IR_DEV_BACKLIGHT_MAX == 255u);
    assert(IR_DEV_FOLDER_DISK_ONLY == 1);    /* card-root store, no folder picker */
    assert(strcmp(IR_DEV_WHEEL_PADS_PROC, "/proc/y1_wheel_pads") == 0);

    /* The 8-pad wheel: pad 2 at 12 o'clock, 16 positions a turn, 8 rows a
     * turn — the contract's guest wire positions and row rate are the same
     * as the Y2's 15-pad ring. */
    assert(IWP_PADS == 8 && IWP_POSITIONS == 16 && IWP_ROW_POS == 8);
    assert(iwp_position(PAD(2)) == 0);
    assert(iwp_position(PAD(4)) == 4);
    assert(iwp_position(PAD(6)) == 8);
    assert(iwp_position(PAD(0)) == 12);
    assert(iwp_guest_position(iwp_position(PAD(2)) / 16.0) == 0);
    assert(iwp_guest_position(iwp_position(PAD(4)) / 16.0) == 30);  /* Next */
    assert(iwp_guest_position(iwp_position(PAD(6)) / 16.0) == 60);  /* Play */
    assert(iwp_guest_position(iwp_position(PAD(0)) / 16.0) == 90);  /* Previous */
    assert(iwp_compass(PAD(2)) == IWP_COMPASS_N);   /* Menu zone */

    /* No Power button: the Quick Menu opens with Menu+Play and with
     * Menu+Select, from any screen, and only while the host hold is off. */
    iridium_overlay_chord_reset(&c);
    assert(iridium_overlay_chord_event(0, 1, 0, 0, 0, 0, 1, &c) == IRIDIUM_OVERLAY_NONE);
    assert(iridium_overlay_chord_event(0, 0, 0, 0, 0, 1, 1, &c) == IRIDIUM_OVERLAY_MENU);
    iridium_overlay_chord_reset(&c);
    assert(iridium_overlay_chord_event(0, 1, 0, 0, 0, 0, 1, &c) == IRIDIUM_OVERLAY_NONE);
    assert(iridium_overlay_chord_event(0, 0, 1, 0, 0, 0, 1, &c) == IRIDIUM_OVERLAY_MENU);
    iridium_overlay_chord_reset(&c);
    assert(iridium_overlay_chord_event(0, 0, 0, 1, 0, 0, 1, &c) == IRIDIUM_OVERLAY_NONE);
    assert(iridium_overlay_chord_event(0, 0, 0, 0, 1, 0, 1, &c) == IRIDIUM_OVERLAY_NONE);
    assert(iridium_overlay_chord_event(0, 0, 0, 0, 0, 1, 1, &c) == IRIDIUM_OVERLAY_UPSCALE);

    /* With hold on the chords are refused and the chord state is forgotten:
     * a key still down across the unlock cannot complete a gesture. */
    iridium_overlay_chord_reset(&c);
    assert(iridium_overlay_chord_event(1, 1, 0, 0, 0, 0, 1, &c) == IRIDIUM_OVERLAY_NONE);
    assert(iridium_overlay_chord_event(1, 0, 0, 0, 0, 1, 1, &c) == IRIDIUM_OVERLAY_NONE);
    assert(c.menu_down == 0 && c.play_down == 0);
    assert(iridium_overlay_chord_event(0, 0, 0, 0, 0, 1, 2, &c) == IRIDIUM_OVERLAY_NONE);

    printf("test-y1-host: ok (Y1 profile: 480x360 panel, 8-pad wheel, Menu+Play Quick Menu)\n");
    return 0;
}
