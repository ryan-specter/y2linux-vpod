package org.vpod.classic;

/**
 * Pure Java gamepad-to-guest key-byte mapper (Xbox / PlayStation / 8BitDo /
 * MFi / Android handheld controllers). No Android SDK dependency so host unit
 * tests exercise every binding directly.
 */
public final class VpodGamepad {
    // Numeric keycodes matching Android KeyEvent constants (for pure-Java tests).
    public static final int KEYCODE_DPAD_UP = 19;
    public static final int KEYCODE_DPAD_DOWN = 20;
    public static final int KEYCODE_DPAD_LEFT = 21;
    public static final int KEYCODE_DPAD_RIGHT = 22;
    public static final int KEYCODE_BUTTON_A = 96;
    public static final int KEYCODE_BUTTON_B = 97;
    public static final int KEYCODE_BUTTON_X = 99;
    public static final int KEYCODE_BUTTON_Y = 100;
    public static final int KEYCODE_BUTTON_L1 = 102;
    public static final int KEYCODE_BUTTON_R1 = 103;
    public static final int KEYCODE_BUTTON_L2 = 104;
    public static final int KEYCODE_BUTTON_START = 108;

    private float wheelAccum = 0f;

    /** Map a gamepad button press/release to guest key bytes (empty if unhandled). */
    public String keyBytes(int keyCode, boolean pressed) {
        switch (keyCode) {
            case KEYCODE_BUTTON_A: return pressed ? "C" : "c";
            case KEYCODE_BUTTON_B:
            case KEYCODE_DPAD_UP: return pressed ? "M" : "m";
            case KEYCODE_BUTTON_X:
            case KEYCODE_BUTTON_Y:
            case KEYCODE_DPAD_DOWN: return pressed ? "P" : "p";
            case KEYCODE_DPAD_LEFT: return pressed ? "B" : "b";
            case KEYCODE_DPAD_RIGHT: return pressed ? "F" : "f";
            case KEYCODE_BUTTON_L1: return pressed ? "q" : "";
            case KEYCODE_BUTTON_R1: return pressed ? "e" : "";
            default: return "";
        }
    }

    public boolean isMenuButton(int keyCode) {
        return keyCode == KEYCODE_BUTTON_START;
    }

    public boolean isRewindButton(int keyCode) {
        return keyCode == KEYCODE_BUTTON_L2;
    }

    /** Accumulate right-thumbstick horizontal axis into wheel detent bytes. */
    public String stickWheelBytes(float x, float dtSeconds) {
        if (Math.abs(x) < 0.28f) {
            wheelAccum = 0f;
            return "";
        }
        float dt = Math.max(0f, Math.min(dtSeconds, 0.1f));
        wheelAccum += x * 18f * dt;
        StringBuilder sb = new StringBuilder();
        while (wheelAccum >= 1f) { sb.append('e'); wheelAccum -= 1f; }
        while (wheelAccum <= -1f) { sb.append('q'); wheelAccum += 1f; }
        return sb.toString();
    }
}
