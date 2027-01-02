package org.vpod.classic;

public final class VpodGamepadTest {
    private static int fails = 0;
    private static void check(boolean ok, String label) {
        if (!ok) { System.err.println("FAIL: " + label); fails++; }
    }
    public static void main(String[] args) {
        VpodGamepad gp = new VpodGamepad();
        check("C".equals(gp.keyBytes(VpodGamepad.KEYCODE_BUTTON_A, true)), "A down -> C");
        check("c".equals(gp.keyBytes(VpodGamepad.KEYCODE_BUTTON_A, false)), "A up -> c");
        check("M".equals(gp.keyBytes(VpodGamepad.KEYCODE_BUTTON_B, true)), "B down -> M");
        check("P".equals(gp.keyBytes(VpodGamepad.KEYCODE_BUTTON_Y, true)), "Y down -> P");
        check("B".equals(gp.keyBytes(VpodGamepad.KEYCODE_DPAD_LEFT, true)), "Left -> B");
        check("F".equals(gp.keyBytes(VpodGamepad.KEYCODE_DPAD_RIGHT, true)), "Right -> F");
        check("q".equals(gp.keyBytes(VpodGamepad.KEYCODE_BUTTON_L1, true)), "L1 -> q");
        check("e".equals(gp.keyBytes(VpodGamepad.KEYCODE_BUTTON_R1, true)), "R1 -> e");
        check("".equals(gp.keyBytes(VpodGamepad.KEYCODE_BUTTON_L1, false)), "L1 up -> empty");
        check(gp.isMenuButton(VpodGamepad.KEYCODE_BUTTON_START), "Start opens menu");
        check(gp.isRewindButton(VpodGamepad.KEYCODE_BUTTON_L2), "L2 triggers rewind");
        check(!gp.stickWheelBytes(0.9f, 0.1f).isEmpty(), "right stick CW emits e");
        check(gp.stickWheelBytes(0.1f, 0.1f).isEmpty(), "deadzone emits nothing");
        if (fails > 0) System.exit(1);
        System.out.println("PASS vpod-gamepad");
    }
}
