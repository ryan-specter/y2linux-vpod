package org.vpod.classic;

/**
 * Input model for the display-only wheel (square/compact Android hosts, where the
 * guest panel fills the screen and the wheel works anywhere on the glass).
 *
 * The real Classic's wheel knows where the finger is only while it touches. On a
 * flat glass there is no wheel to re-place the finger onto, so the host keeps a
 * virtual finger: an accumulated wheel phase that survives a liftoff for a short
 * reposition window. A finger placed again inside the window lands relative to
 * where the last touch ended — its angle on the remembered wheel (the last
 * gesture's centre and the angle the finger left at) is applied to the held
 * phase, never an arbitrary reset. Once the window closes the state is idle:
 * the next placement resets from idle and starts at its own absolute angle,
 * instead of carrying a stale phase. The tracked velocity decays after liftoff
 * the way the capacitive wheel settles; it never moves the wheel by itself — a
 * real Classic scrolls only while the finger moves.
 *
 * The placement indicator mirrors this in stages: solid while the finger is
 * down; on liftoff it briefly remains while the dot dims (the finger is no
 * longer placed); through the rest of the window the dot is a ghost showing
 * what the next placement lands relative to; past the window the ghost fades
 * and only the subtle ring remains, which itself fades away after more idle
 * time — until the next touch.
 *
 * Pure Java (no android imports) so the host JVM tests it: test-wheel-input.sh.
 */
final class VpodWheelInput {
    /** Reposition window: how long the wheel state and ghost dot survive a liftoff. */
    static final long REPOSITION_WINDOW_MS = 1500;
    /** The indicator briefly remains after liftoff, its dot dimming to the ghost. */
    static final long INDICATOR_HOLD_MS = 450;
    /** The ghost dot's own fade once the reposition window has closed. */
    static final long GHOST_FADE_MS = 200;
    /** Idle time the subtle ring lingers past the window before its own fade. */
    static final long RING_IDLE_MS = 1200;
    /** Final fade of the lingering ring. */
    static final long RING_FADE_MS = 500;
    /** Ghost-dot opacity: the landing point the next placement is relative to. */
    static final float GHOST_DOT_ALPHA = 0.35f;
    /** The ring's subtle idle opacity once the ghost is gone. */
    static final float RING_IDLE_ALPHA = 0.45f;
    /** Indicator fade-in on placement; the real wheel answers at once. */
    static final long INDICATOR_SHOW_MS = 110;
    /** Decay time constant of the tracked velocity after movement stops. */
    static final float VELOCITY_TAU_MS = 260f;
    /** The runner keeps the wheel touched about 80 ms after the last movement; a
     * placement pulse inside that tail would drop its pending movement units. */
    static final long RUNNER_LIFT_TAIL_MS = 120;
    /** Tracked velocity below this is at rest. */
    static final float REST_VELOCITY_DPS = 4f;
    /** Largest arc one landing-sweep packet covers. A real finger re-placing
     * itself crosses the wheel in small fast steps, and the guest's wheel
     * driver acts on the movement it sees between consecutive touch packets:
     * a landing delivered as one teleporting position is read and re-based
     * without the wheel ever turning. Steps stay inside what a fast finger
     * sweeps between two samples. */
    static final float LAND_STEP_DEG = 45f;
    /** One wheel position in degrees (120 positions round the wheel). A
     * landing smaller than this does not move the wheel a whole position, so
     * it rides the single re-touch packet. */
    static final float WHEEL_POS_DEG = 3f;
    /** Pace of the landing sweep's packets, close to a fast finger's sample
     * rate on the glass. */
    static final long LAND_SWEEP_MS = 20;

    private float phaseDeg;          // virtual finger position on the wheel, [0, 360)
    private boolean touched;         // finger on the glass
    private long shownAtMs;          // placement indicator entrance start
    private float alphaAtLift;       // ring opacity captured at liftoff
    private long liftedAtMs;         // 0 = at rest, no window running
    private float velocityDps;       // tracked wheel velocity, deg/s
    private long lastMoveMs;
    private long lastWheelTrafficMs; // last wheel byte sent to the runner (@xx or lift)
    private boolean pulseRequested;  // this placement wants a rest-and-lift touch pulse

    /** Finger placed on the glass, possibly without moving. */
    void onTouchDown(long now) {
        pulseRequested = lastWheelTrafficMs == 0 || now - lastWheelTrafficMs >= RUNNER_LIFT_TAIL_MS;
        // A re-place mid-fade continues the indicator from its current opacity.
        float a = ringAlpha(now);
        touched = true;
        shownAtMs = a > 0.02f ? now - Math.round(a * INDICATOR_SHOW_MS) : now;
    }

    /** Finger lifted: input to the guest stops at once; the wheel state holds
     * for the reposition window, then the indicator settles away in stages. */
    void onTouchUp(long now) {
        alphaAtLift = ringAlpha(now);
        touched = false;
        liftedAtMs = now;
    }

    /** Hold engaged or the host went away: drop the window and the indicator at once. */
    void forceRest() {
        touched = false;
        liftedAtMs = 0;
        velocityDps = 0f;
    }

    /** Idle reset: the reposition window has closed, so the stale lift geometry
     * and tracked motion are dropped before the next fresh placement. */
    void resetFromIdle() {
        liftedAtMs = 0;
        velocityDps = 0f;
        lastMoveMs = 0;
    }

    /** A fresh placement's absolute finger position on its new gesture centre:
     * after idle the virtual finger starts here instead of keeping the old phase. */
    void freshPlace(float angleDeg) {
        phaseDeg = ((angleDeg % 360f) + 360f) % 360f;
        velocityDps = 0f;
        lastMoveMs = 0;
    }

    /** Relative wheel delta from the finger's own motion; the phase is not
     * re-anchored during a gesture or inside the reposition window. */
    void addTurn(float deltaDeg, long now) {
        phaseDeg = ((phaseDeg + deltaDeg) % 360f + 360f) % 360f;
        float dtMs = lastMoveMs == 0 ? 16f : Math.max(1f, now - lastMoveMs);
        velocityDps = 0.7f * settledVelocity(now) + 0.3f * (deltaDeg * 1000f / dtMs);
        lastMoveMs = now;
    }

    /** A re-placed finger's landing: the wheel takes the position the finger
     * sits at on the remembered wheel, as one relative jump — not motion, so
     * the tracked velocity is left alone. */
    void land(float deltaDeg) {
        if (deltaDeg == 0f) return;
        phaseDeg = ((phaseDeg + deltaDeg) % 360f + 360f) % 360f;
    }

    /** A re-placed finger's landing delta on the remembered wheel: the angle
     * the touch sits at around the remembered gesture centre, relative to the
     * angle the finger lifted at, in degrees as the shortest jump in
     * [-180, 180). Zero when the wheel was never turned (no remembered
     * leaving angle) or the touch is too near the remembered centre to give a
     * reliable angle. `restAngle` is radians, exactly what the view stores at
     * liftoff. Pure, so both Android touch paths and the host JVM test share
     * one landing rule. */
    static float landDelta(float x, float y, float restCx, float restCy, float restAngle, float slopPx) {
        if (Float.isNaN(restAngle)) return 0f;
        float rdx = x - restCx;
        float rdy = y - restCy;
        if ((float) Math.hypot(rdx, rdy) < slopPx) return 0f;
        float ra = (float) Math.atan2(rdx, -rdy); // 0 = top, +CW, same as the view
        float d = (ra - restAngle) * 180f / (float) Math.PI;
        return wrap180(d);
    }

    /** A re-placed finger's landing, divided into the packets a fast sweeping
     * finger would produce: equal steps along the shortest way from the lift
     * position to the landing, each at most `LAND_STEP_DEG`, in order, summing
     * to the shortest landing delta. A landing of at most one wheel position
     * comes back as the single step it is — it does not move the wheel a whole
     * position, so the re-touch packet carries it alone. Pure, so the view's
     * paced emission and the host JVM test share one sweep rule. */
    static float[] landSweepDeg(float deltaDeg) {
        float d = wrap180(deltaDeg);
        if (Math.abs(d) <= WHEEL_POS_DEG) return new float[] { d };
        int n = Math.max(2, (int) Math.ceil(Math.abs(d) / LAND_STEP_DEG));
        float[] steps = new float[n];
        float step = d / n;
        for (int i = 0; i < n; i++) steps[i] = step;
        return steps;
    }

    /** Shortest signed arc in degrees, in [-180, 180). */
    static float wrap180(float dDeg) {
        return ((dDeg % 360f) + 540f) % 360f - 180f;
    }

    /** The wheel travel a re-placed finger commands: an absolute re-anchor.
     * The wheel position becomes the angle the finger now sits at around the
     * fixed virtual wheel centre, so the travel is measured from the wheel's
     * own current phase — never from the remembered lift angle. The phase is
     * an accumulator whose zero point drifts from the finger's geometric
     * angle over a gesture (movement reads around the gesture's blended
     * centre, and past-window fresh placements are the only other anchor), so
     * a travel from the remembered lift angle would land the wheel wherever
     * the drift put it, not where the finger is. */
    static float landTravelDeg(float phaseDeg, float placedDeg) {
        return wrap180(placedDeg - phaseDeg);
    }

    /** Absolute wheel angle of a touch around the virtual wheel's fixed centre:
     * 0 = top, +clockwise, degrees in [-180, 180]. NaN when the touch sits too
     * near the centre to give a reliable angle. The free-scroll layouts map the
     * finger's placement on the glass to this angle, so a finger put down left
     * of the previous spot reads as a leftward wheel position (Prev side), not
     * as an unchanged radial point around a forgotten gesture centre. */
    static float placementAngleDeg(float x, float y, float cx, float cy, float slopPx) {
        float dx = x - cx, dy = y - cy;
        if ((float) Math.hypot(dx, dy) < slopPx) return Float.NaN;
        return (float) (Math.atan2(dx, -dy) * 180.0 / Math.PI);
    }

    /** Wheel byte reached the runner (@xx position, lift or placement pulse). */
    void noteWheelTraffic(long now) {
        lastWheelTrafficMs = now;
    }

    /** True right after placement when a rest-and-lift touch pulse should tell the
     * guest a finger is present (the capacitive wheel answering without movement). */
    boolean pulseRequested() {
        return pulseRequested;
    }

    /** Inside the window after a liftoff: a re-placed finger lands relative to it. */
    boolean inRepositionWindow(long now) {
        return liftedAtMs != 0 && now - liftedAtMs < REPOSITION_WINDOW_MS;
    }

    /** Tracked velocity decayed to now; after liftoff this is the capacitive settle. */
    float settledVelocity(long now) {
        if (lastMoveMs == 0 || velocityDps == 0f) return 0f;
        long since = now - lastMoveMs;
        if (since <= 0) return velocityDps;
        return (float) (velocityDps * Math.exp(-since / (double) VELOCITY_TAU_MS));
    }

    /** True once the window has closed and the tracked velocity has settled. */
    boolean atRest(long now) {
        return !touched && !inRepositionWindow(now) && settledVelocity(now) < REST_VELOCITY_DPS;
    }

    boolean isTouched() {
        return touched;
    }

    float phaseDeg() {
        return phaseDeg;
    }

    private float entrance(long now) {
        long since = now - shownAtMs;
        if (since >= INDICATOR_SHOW_MS) return 1f;
        if (since <= 0) return 0f;
        float t = since / (float) INDICATOR_SHOW_MS;
        return t * (2f - t); // ease-out: fast start, gentle settle
    }

    private static float lerp(float a, float b, float t) {
        if (t <= 0f) return a;
        if (t >= 1f) return b;
        return a + (b - a) * t;
    }

    /** Ring opacity: full while placed, holds briefly after liftoff, eases to a
     * subtle idle ring through the window, lingers past it, and fades after
     * more idle time — until the next touch. */
    float ringAlpha(long now) {
        if (touched) return entrance(now);
        if (liftedAtMs == 0) return 0f;
        long s = now - liftedAtMs;
        if (s <= INDICATOR_HOLD_MS) return alphaAtLift;
        if (s <= REPOSITION_WINDOW_MS) {
            return alphaAtLift * lerp(1f, RING_IDLE_ALPHA,
                    (s - INDICATOR_HOLD_MS) / (float) (REPOSITION_WINDOW_MS - INDICATOR_HOLD_MS));
        }
        long idleEnd = REPOSITION_WINDOW_MS + GHOST_FADE_MS + RING_IDLE_MS;
        if (s <= idleEnd) return alphaAtLift * RING_IDLE_ALPHA;
        long fade = s - idleEnd;
        if (fade >= RING_FADE_MS) return 0f;
        return alphaAtLift * RING_IDLE_ALPHA * (1f - fade / (float) RING_FADE_MS);
    }

    /** Dot opacity (the virtual finger): solid while placed, dims through the
     * hold to a ghost that marks what the next placement lands relative to,
     * and fades once the window closes — the ring alone lingers. */
    float dotAlpha(long now) {
        if (touched) return entrance(now);
        if (liftedAtMs == 0) return 0f;
        long s = now - liftedAtMs;
        if (s <= INDICATOR_HOLD_MS) return alphaAtLift * lerp(1f, GHOST_DOT_ALPHA, s / (float) INDICATOR_HOLD_MS);
        if (s <= REPOSITION_WINDOW_MS) return alphaAtLift * GHOST_DOT_ALPHA;
        long fade = s - REPOSITION_WINDOW_MS;
        if (fade >= GHOST_FADE_MS) return 0f;
        return alphaAtLift * GHOST_DOT_ALPHA * (1f - fade / (float) GHOST_FADE_MS);
    }

    /** Redraw scheduling for the indicator's current stage: 0 = animate
     * continuously (inside a smooth ramp), positive = sleep until the next
     * stage boundary, Long.MAX_VALUE = settled (nothing visible, or solid
     * while placed — touch events redraw those). */
    long alphaRedrawDelayMs(long now) {
        if (touched) return now < shownAtMs + INDICATOR_SHOW_MS ? 0L : Long.MAX_VALUE;
        if (liftedAtMs == 0) return Long.MAX_VALUE;
        long s = now - liftedAtMs;
        if (s < REPOSITION_WINDOW_MS + GHOST_FADE_MS) return 0L;
        if (s < REPOSITION_WINDOW_MS + GHOST_FADE_MS + RING_IDLE_MS)
            return REPOSITION_WINDOW_MS + GHOST_FADE_MS + RING_IDLE_MS - s;
        if (s < REPOSITION_WINDOW_MS + RING_IDLE_MS + RING_FADE_MS) return 0L;
        return Long.MAX_VALUE;
    }
}
