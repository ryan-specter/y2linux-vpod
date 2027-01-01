package org.vpod.classic;

/** Host check of the phone-host backlight floor; run with test-backlight.sh. */
public final class VpodBacklightTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    public static void main(String[] args) {
        // Guest backlight off: readable dim floor, never black.
        check(VpodBacklight.screenBrightness(0) == VpodBacklight.IDLE_FLOOR, "level 0 keeps the idle floor");
        check(VpodBacklight.IDLE_FLOOR >= 0.08f && VpodBacklight.IDLE_FLOOR <= 0.2f, "floor is dim but readable");
        // The guest's own idle dim (level 3) and lower steps sit at the floor.
        check(VpodBacklight.screenBrightness(3) == VpodBacklight.IDLE_FLOOR, "level 3 at the floor");
        check(VpodBacklight.screenBrightness(1) == VpodBacklight.IDLE_FLOOR, "level 1 at the floor");
        // Full brightness is still full, and the scale is monotonic above the floor.
        check(VpodBacklight.screenBrightness(32) == 1.0f, "level 32 is full brightness");
        check(VpodBacklight.screenBrightness(16) == 0.5f, "level 16 is half brightness");
        float prev = 0f;
        for (int lvl = 0; lvl <= 32; lvl++) {
            float b = VpodBacklight.screenBrightness(lvl);
            check(b >= VpodBacklight.IDLE_FLOOR && b <= 1.0f, "in range at " + lvl);
            check(b >= prev, "monotonic at " + lvl);
            prev = b;
        }
        // Out-of-range values clamp instead of throwing or going dark.
        check(VpodBacklight.screenBrightness(-5) == VpodBacklight.IDLE_FLOOR, "negative clamps to floor");
        check(VpodBacklight.screenBrightness(99) == 1.0f, "above 32 clamps to full");
        System.out.println("backlight-host-test: PASS (floor=" + VpodBacklight.IDLE_FLOOR + ")");
    }
}
