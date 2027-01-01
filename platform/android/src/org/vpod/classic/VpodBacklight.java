package org.vpod.classic;

/**
 * Phone-host screen brightness for the guest's backlight level (EVENT_BACKLIGHT).
 *
 * The guest's level is 0 (its backlight is off) or 1..32. A phone screen has no
 * transflective LCD, so guest level 0 must not make the screen black: the guest
 * keeps drawing its own idle status/time screen (the while-playing idle display)
 * after its backlight goes off, and that frame has to stay readable. The phone
 * brightness therefore never drops below {@link #IDLE_FLOOR}, about the guest's
 * own idle dim (level 3 of 32). Desktop hosts keep simulated backlight at 100 %.
 */
public final class VpodBacklight {
    /** Dim readable floor for the guest's backlight-off / idle-dim states. */
    public static final float IDLE_FLOOR = 0.10f;

    public static float screenBrightness(int level) {
        float norm = Math.max(0, Math.min(32, level)) / 32f;
        return Math.max(IDLE_FLOOR, Math.min(1.0f, norm));
    }

    private VpodBacklight() { }
}
