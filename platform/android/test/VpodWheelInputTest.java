package org.vpod.classic;

/** Host check of the display-only wheel input model; run with test-wheel-input.sh. */
public final class VpodWheelInputTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    private static void checkNear(float got, float want, float eps, String what) {
        check(Math.abs(got - want) <= eps, what + " (got " + got + ", want " + want + ")");
    }

    public static void main(String[] args) {
        placementShowsIndicator();
        liftoffReplaceContinues();
        landingLandsRelatively();
        windowExpiryRests();
        idleResetFreshPlacement();
        indicatorStagesAfterLiftoff();
        liftoffDuringEntranceScales();
        velocityDecaysAfterLiftoff();
        phaseWraps();
        pulseTailGuard();
        midFadeReplaceContinues();
        landingDeltaPure();
        landingSweepPackets();
        reAnchorAbsolute();
        placementAbsolute();
        forceRest();
        System.out.println("VpodWheelInputTest: all checks passed");
    }

    // A finger placed on the glass without any movement shows the indicator.
    private static void placementShowsIndicator() {
        VpodWheelInput w = new VpodWheelInput();
        long t0 = 1000;
        w.onTouchDown(t0);
        check(w.pulseRequested(), "fresh placement wants a touch pulse");
        checkNear(w.ringAlpha(t0), 0f, 0.01f, "entrance starts from invisible");
        checkNear(w.ringAlpha(t0 + 55), 0.75f, 0.06f, "entrance eases out fast");
        checkNear(w.ringAlpha(t0 + VpodWheelInput.INDICATOR_SHOW_MS), 1f, 0.001f, "ring fully shown with zero movement");
        checkNear(w.dotAlpha(t0 + VpodWheelInput.INDICATOR_SHOW_MS), 1f, 0.001f, "dot solid with zero movement");
        checkNear(w.phaseDeg(), 0f, 0.001f, "no movement, no phase change");
    }

    // Lift mid-scroll, re-place inside the window: the wheel continues from where
    // the last touch ended — relative deltas, never an absolute re-anchor.
    private static void liftoffReplaceContinues() {
        VpodWheelInput w = new VpodWheelInput();
        long t = 10_000;
        w.onTouchDown(t);
        w.addTurn(30f, t + 16);
        checkNear(w.phaseDeg(), 30f, 0.001f, "scroll moves the virtual finger");
        w.onTouchUp(t + 150);
        check(w.inRepositionWindow(t + 150), "window opens at liftoff");
        checkNear(w.ringAlpha(t + VpodWheelInput.INDICATOR_HOLD_MS), 1f, 0.001f,
                "ring holds full through the brief post-liftoff hold");

        w.onTouchDown(t + 600);
        check(w.pulseRequested(), "pulse again once the runner's lift tail has expired");
        w.land(20f);
        w.addTurn(15f, t + 620);
        checkNear(w.phaseDeg(), 65f, 0.001f, "re-placed finger continues from the held phase");
        w.addTurn(-10f, t + 640);
        checkNear(w.phaseDeg(), 55f, 0.001f, "deltas stay relative after re-place");

        // Once the window has closed the state is idle: a fresh placement resets
        // from idle instead of keeping the old phase.
        w.onTouchUp(t + 700);
        long idleAt = t + 700 + VpodWheelInput.REPOSITION_WINDOW_MS + 100;
        check(!w.inRepositionWindow(idleAt), "window closed after expiry");
        w.resetFromIdle();
        w.onTouchDown(idleAt);
        w.freshPlace(200f);
        checkNear(w.phaseDeg(), 200f, 0.001f, "fresh placement after idle lands at its own angle");
        w.addTurn(5f, idleAt + 10);
        checkNear(w.phaseDeg(), 205f, 0.001f, "deltas after fresh placement stay relative to it");
    }

    // Past the window the model resets from idle: stale lift motion is dropped
    // and the next placement aligns the virtual finger with its own angle.
    private static void idleResetFreshPlacement() {
        VpodWheelInput w = new VpodWheelInput();
        long t = 25_000;
        w.onTouchDown(t);
        for (int i = 1; i <= 10; i++) w.addTurn(12f, t + i * 16);
        w.onTouchUp(t + 200);
        long expired = t + 200 + VpodWheelInput.REPOSITION_WINDOW_MS + 1;
        check(!w.inRepositionWindow(expired), "window closed");
        w.resetFromIdle();
        check(w.atRest(expired), "reset from idle drops stale lift state and velocity");
        w.onTouchDown(expired + 1);
        check(w.pulseRequested(), "fresh placement asks for its own presence pulse");
        w.freshPlace(200f);
        checkNear(w.phaseDeg(), 200f, 0.001f, "phase aligns with the new finger angle");
        w.addTurn(15f, expired + 10);
        checkNear(w.phaseDeg(), 215f, 0.001f, "turn after reset is relative to the fresh angle");
        w.freshPlace(-90f);
        checkNear(w.phaseDeg(), 270f, 0.001f, "fresh placement normalizes negative angles");
        w.freshPlace(360f);
        checkNear(w.phaseDeg(), 0f, 0.001f, "fresh placement wraps a full turn");
    }

    // A re-placed finger lands where it sits on the remembered wheel: the
    // landing is a relative jump on the held phase (Next -> touch left -> Prev),
    // not motion — the tracked velocity is untouched.
    private static void landingLandsRelatively() {
        VpodWheelInput w = new VpodWheelInput();
        long t = 15_000;
        w.onTouchDown(t);
        w.addTurn(90f, t + 16);
        checkNear(w.phaseDeg(), 90f, 0.001f, "virtual finger at Next");
        w.onTouchUp(t + 200);

        // The view feeds land() the angle of the new touch around the remembered
        // wheel centre relative to the angle the finger left at; a touch placed
        // across the centre reads as the opposite side of the wheel.
        w.onTouchDown(t + 400);
        float vBefore = w.settledVelocity(t + 400);
        w.land(180f);
        checkNear(w.phaseDeg(), 270f, 0.001f, "touch to the left of a Next-position finger lands at Prev");
        checkNear(w.settledVelocity(t + 400), vBefore, 0.001f,
                "a landing is not motion: tracked velocity untouched");

        // Landing wraps like the phase does.
        w.land(200f);
        checkNear(w.phaseDeg(), 110f, 0.001f, "landing wraps in [0, 360)");
        w.land(-360f);
        checkNear(w.phaseDeg(), 110f, 0.001f, "full-turn landing is a no-op");
        w.land(0f);
        checkNear(w.phaseDeg(), 110f, 0.001f, "zero landing is a no-op");
    }

    // After the window the state is at rest, the ghost dot has gone and only the
    // subtle ring lingers before fading away entirely.
    private static void windowExpiryRests() {
        VpodWheelInput w = new VpodWheelInput();
        long t = 20_000;
        w.onTouchDown(t);
        w.addTurn(90f, t + 16);
        w.onTouchUp(t + 200);
        long lift = t + 200;
        long windowEnd = lift + VpodWheelInput.REPOSITION_WINDOW_MS;
        check(!w.inRepositionWindow(windowEnd + 1), "window closed");
        check(w.atRest(windowEnd + 100), "state at rest after the window");
        checkNear(w.phaseDeg(), 90f, 0.001f, "expiry releases the wheel, not the phase");
        checkNear(w.dotAlpha(windowEnd + VpodWheelInput.GHOST_FADE_MS + 1), 0f, 0.001f,
                "ghost dot fades once the window closed");
        checkNear(w.ringAlpha(windowEnd + 1), VpodWheelInput.RING_IDLE_ALPHA, 0.02f,
                "ring lingers subtle past the window");
        long ringEnd = windowEnd + VpodWheelInput.GHOST_FADE_MS + VpodWheelInput.RING_IDLE_MS
                + VpodWheelInput.RING_FADE_MS;
        checkNear(w.ringAlpha(ringEnd + 1), 0f, 0.001f, "ring fades away after more idle time");
    }

    // The full post-liftoff indicator timeline: hold with the dot dimming
    // (finger no longer placed), ghost dot through the window, ghost fades
    // leaving the subtle ring, ring fades after more idle time.
    private static void indicatorStagesAfterLiftoff() {
        VpodWheelInput w = new VpodWheelInput();
        long t = 80_000;
        w.onTouchDown(t);
        w.onTouchUp(t + 300); // entrance complete: captured opacity 1
        long L = t + 300;
        long HOLD = VpodWheelInput.INDICATOR_HOLD_MS;
        long WIN = VpodWheelInput.REPOSITION_WINDOW_MS;

        checkNear(w.ringAlpha(L + HOLD / 2), 1f, 0.001f, "ring remains at full opacity through the hold");
        checkNear(w.dotAlpha(L + HOLD / 2), 1f - (1f - VpodWheelInput.GHOST_DOT_ALPHA) * 0.5f, 0.02f,
                "dot dims through the hold: the finger is no longer placed");
        checkNear(w.dotAlpha(L + HOLD), VpodWheelInput.GHOST_DOT_ALPHA, 0.01f, "dot reaches its ghost opacity");
        float midRing = 1f + (VpodWheelInput.RING_IDLE_ALPHA - 1f)
                * ((L + 975f - L - HOLD) / (WIN - HOLD));
        checkNear(w.ringAlpha(L + 975), midRing, 0.02f, "ring eases toward its idle alpha through the window");
        checkNear(w.dotAlpha(L + WIN), VpodWheelInput.GHOST_DOT_ALPHA, 0.01f,
                "ghost dot marks the relative landing point until the window closes");
        checkNear(w.dotAlpha(L + WIN + VpodWheelInput.GHOST_FADE_MS / 2), VpodWheelInput.GHOST_DOT_ALPHA / 2f, 0.02f,
                "ghost dot fades after the window");
        checkNear(w.dotAlpha(L + WIN + VpodWheelInput.GHOST_FADE_MS), 0f, 0.001f, "ghost gone; ring alone remains");
        long ringIdleEnd = L + WIN + VpodWheelInput.GHOST_FADE_MS + VpodWheelInput.RING_IDLE_MS;
        checkNear(w.ringAlpha(ringIdleEnd), VpodWheelInput.RING_IDLE_ALPHA, 0.001f,
                "subtle ring lingers through the idle time");
        checkNear(w.ringAlpha(ringIdleEnd + VpodWheelInput.RING_FADE_MS / 2),
                VpodWheelInput.RING_IDLE_ALPHA / 2f, 0.02f, "ring's final fade is linear");
        checkNear(w.ringAlpha(ringIdleEnd + VpodWheelInput.RING_FADE_MS), 0f, 0.001f,
                "ring gone until the next touch");

        // Redraw scheduling: animate through every ramp, sleep through the
        // static ring plateau, settle at the end.
        checkNear(w.alphaRedrawDelayMs(L + HOLD / 2), 0f, 0.5f, "hold dims continuously: animate");
        checkNear(w.alphaRedrawDelayMs(L + 975), 0f, 0.5f, "window ring ease: animate");
        checkNear(w.alphaRedrawDelayMs(L + WIN + 100), 0f, 0.5f, "ghost fade: animate");
        long plateau = L + WIN + VpodWheelInput.GHOST_FADE_MS + 300;
        checkNear(w.alphaRedrawDelayMs(plateau), (float) (L + WIN + VpodWheelInput.GHOST_FADE_MS
                + VpodWheelInput.RING_IDLE_MS - plateau), 0.5f, "static subtle ring: sleep to the boundary");
        checkNear(w.alphaRedrawDelayMs(ringIdleEnd + 100), 0f, 0.5f, "final fade: animate");
        check(w.alphaRedrawDelayMs(ringIdleEnd + VpodWheelInput.RING_FADE_MS + 1)
                == Long.MAX_VALUE, "settled: no further self-wake");
        w.onTouchDown(ringIdleEnd + VpodWheelInput.RING_FADE_MS + 50);
        check(w.alphaRedrawDelayMs(ringIdleEnd + VpodWheelInput.RING_FADE_MS + 50) == 0L,
                "a new touch animates the entrance again");
    }

    // A quick tap still in mid-entrance: the whole post-liftoff timeline scales
    // by the opacity captured at liftoff instead of popping to full.
    private static void liftoffDuringEntranceScales() {
        VpodWheelInput w = new VpodWheelInput();
        long t = 85_000;
        w.onTouchDown(t);
        w.onTouchUp(t + 55); // entrance about half done
        float captured = w.ringAlpha(t + 55);
        check(captured > 0.5f && captured < 1f, "captured mid-entrance opacity");
        long WIN = VpodWheelInput.REPOSITION_WINDOW_MS;
        long L = t + 55;
        checkNear(w.ringAlpha(L + VpodWheelInput.INDICATOR_HOLD_MS), captured, 0.02f,
                "hold scales by the captured opacity");
        checkNear(w.dotAlpha(L + WIN), captured * VpodWheelInput.GHOST_DOT_ALPHA, 0.02f,
                "ghost dot scales by the captured opacity");
        checkNear(w.ringAlpha(L + WIN + VpodWheelInput.RING_IDLE_MS), captured * VpodWheelInput.RING_IDLE_ALPHA, 0.02f,
                "idle ring scales by the captured opacity");
    }

    // The tracked velocity decays after liftoff; nothing scrolls by itself.
    private static void velocityDecaysAfterLiftoff() {
        VpodWheelInput w = new VpodWheelInput();
        long t = 30_000;
        w.onTouchDown(t);
        for (int i = 1; i <= 10; i++) w.addTurn(12f, t + i * 16);
        check(w.settledVelocity(t + 160) > 100f, "fast scroll tracked as velocity");
        w.onTouchUp(t + 200);
        float v0 = w.settledVelocity(t + 200);
        float v1 = w.settledVelocity(t + 460);
        checkNear(v1, v0 / 2.718f, v0 * 0.05f, "velocity decays one time constant after liftoff");
        long rest = t + 200 + VpodWheelInput.REPOSITION_WINDOW_MS + 100;
        check(w.settledVelocity(rest) < VpodWheelInput.REST_VELOCITY_DPS, "velocity settles to rest");
        check(w.atRest(rest), "rest once the window closed and velocity settled");
    }

    private static void phaseWraps() {
        VpodWheelInput w = new VpodWheelInput();
        long t = 40_000;
        w.onTouchDown(t);
        w.addTurn(350f, t + 16);
        w.addTurn(20f, t + 32);
        checkNear(w.phaseDeg(), 10f, 0.001f, "phase wraps in [0, 360)");
        w.addTurn(-30f, t + 48);
        checkNear(w.phaseDeg(), 340f, 0.001f, "wrap handles negative deltas");
    }

    // A placement pulse never lands inside the runner's own 80 ms lift tail.
    private static void pulseTailGuard() {
        VpodWheelInput w = new VpodWheelInput();
        long t = 50_000;
        w.onTouchDown(t);
        w.noteWheelTraffic(t); // the view sent the placement pulse
        w.addTurn(10f, t + 16);
        w.onTouchUp(t + 32);
        w.onTouchDown(t + 60);
        check(!w.pulseRequested(), "no pulse while the runner tail is live");
        w.onTouchUp(t + 80);
        w.onTouchDown(t + 300);
        check(w.pulseRequested(), "pulse again once the tail is gone");
    }

    // A re-place mid-fade continues the indicator instead of restarting it.
    private static void midFadeReplaceContinues() {
        VpodWheelInput w = new VpodWheelInput();
        long t = 60_000;
        w.onTouchDown(t);
        w.onTouchUp(t + 50); // entrance partway done
        check(w.ringAlpha(t + 100) > 0.4f, "hold keeps the captured opacity");
        w.onTouchDown(t + 100);
        check(w.ringAlpha(t + 110) > 0.9f, "re-place continues the entrance");
        checkNear(w.ringAlpha(t + 250), 1f, 0.001f, "reaches full opacity");
    }

    // Hold engaged or the host went away: everything stops at once.
    private static void forceRest() {
        VpodWheelInput w = new VpodWheelInput();
        long t = 70_000;
        w.onTouchDown(t);
        w.addTurn(45f, t + 16);
        w.forceRest();
        checkNear(w.ringAlpha(t + 100), 0f, 0.001f, "ring gone immediately");
        checkNear(w.dotAlpha(t + 100), 0f, 0.001f, "dot gone immediately");
        check(w.atRest(t + 100), "model at rest immediately");
    }

    // The pure landing rule both touch paths share (the portrait fascia's
    // screen area and the display-only wheel): a re-placed finger takes the
    // angle it sits at around the remembered gesture centre minus the angle
    // the finger lifted at, as the shortest jump. The owner's example works:
    // a finger that lifted at Next and is placed back left of the prior spot
    // along the horizontal through the centre lands at Prev.
    private static void landingDeltaPure() {
        float d = VpodWheelInput.landDelta(40, 100, 100, 100, (float) Math.PI / 2, 5f);
        checkNear(d, -180f, 0.001f, "finger placed across the centre lands at the opposite spot");
        checkNear(VpodWheelInput.landDelta(190, 100, 100, 100, (float) Math.PI / 2, 5f), 0f, 0.001f,
                "same-spot re-place lands unchanged");
        check(VpodWheelInput.landDelta(102, 101, 100, 100, (float) Math.PI / 2, 5f) == 0f,
                "touches near the remembered centre give no angle");
        check(VpodWheelInput.landDelta(0, 0, 100, 100, Float.NaN, 5f) == 0f,
                "no remembered leaving angle, no landing");
        checkNear(VpodWheelInput.landDelta(100, 40, 100, 100, (float) Math.toRadians(350), 5f), 10f, 0.01f,
                "landing takes the shortest jump across the 0/360 seam");
        float half = VpodWheelInput.landDelta(100, 160, 100, 100, 0f, 5f);
        checkNear(Math.abs(half), 180f, 0.01f, "half-turn landing normalizes to 180");
    }

    // A re-placed finger's landing reaches the guest as a swept gesture, not
    // one teleporting position: the guest's wheel driver acts on the movement
    // it sees between consecutive touch packets and re-bases on a touch's
    // first packet, so a landing delivered as a single packet re-anchors the
    // wheel without the wheel ever turning (measured on the headless runner:
    // one packet never scrolls, two or more swept packets do). The sweep
    // covers the whole landing in steps a fast real finger could cross, and a
    // landing smaller than one wheel position stays a single packet because
    // it does not move the wheel a whole position.
    private static void landingSweepPackets() {
        float[] half = VpodWheelInput.landSweepDeg(-180f);
        check(half.length >= 2, "a half-turn landing is more than one packet");
        float sum = 0f;
        for (float s : half) {
            check(Math.abs(s) <= VpodWheelInput.LAND_STEP_DEG + 0.01f,
                    "no landing packet crosses more than one fast finger step");
            sum += s;
        }
        checkNear(sum, -180f, 0.01f, "the sweep ends exactly at the landing");
        for (int i = 1; i < half.length; i++) {
            check(Math.signum(half[i]) == Math.signum(half[0]),
                    "the sweep turns one way, like a finger does");
        }

        float[] wrap = VpodWheelInput.landSweepDeg(200f);
        sum = 0f;
        for (float s : wrap) sum += s;
        checkNear(sum, -160f, 0.01f, "a landing past the seam takes the shortest way round");
        check(wrap.length >= 2, "the shortest way round is still swept");

        check(VpodWheelInput.landSweepDeg(0f).length == 1,
                "a same-spot re-place is the single re-touch packet it always was");
        check(VpodWheelInput.landSweepDeg(2f).length == 1,
                "a landing under one wheel position rides the re-touch packet");
        check(VpodWheelInput.landSweepDeg(4f).length >= 2,
                "a landing past one wheel position is swept so the guest sees it");
    }

    // The landing is an absolute re-anchor: the wheel position becomes the
    // angle the re-placed finger sits at around the fixed wheel centre, and
    // the travel to get there is measured from the wheel's own current phase.
    // The phase is an accumulator that drifts from the finger's geometric
    // angle over a gesture, so a travel from the remembered lift angle would
    // land the wheel wherever the drift left it — the owner's case (wheel at
    // 9 o'clock, finger re-placed right at 3 o'clock) must end at exactly
    // 3 o'clock, and so must the drifted case.
    private static void reAnchorAbsolute() {
        checkNear(VpodWheelInput.landTravelDeg(270f, 90f), -180f, 0.001f,
                "wheel at 9 o'clock, finger placed right: half-turn to 3 o'clock");
        checkNear(VpodWheelInput.landTravelDeg(90f, 270f), -180f, 0.001f,
                "wheel at 3 o'clock, finger placed left: half-turn (wrap's leftward pick; the end angle is the same either way)");
        checkNear(VpodWheelInput.landTravelDeg(90f, 260f), 170f, 0.001f,
                "a near half-turn takes the short way round");
        checkNear(VpodWheelInput.landTravelDeg(40f, 90f), 50f, 0.001f,
                "drifted wheel still re-anchors at the finger's angle, not the lift angle");
        checkNear(VpodWheelInput.landTravelDeg(90f, 90f), 0f, 0.001f,
                "same-spot re-place continues without a jump");

        // End-to-end over the sweep: applying the swept travel lands the
        // wheel exactly on the finger's angle, drifted start included.
        VpodWheelInput w = new VpodWheelInput();
        w.freshPlace(-90f); // wheel at 9 o'clock as the finger sits there
        for (float s : VpodWheelInput.landSweepDeg(
                VpodWheelInput.landTravelDeg(w.phaseDeg(),
                        VpodWheelInput.placementAngleDeg(140, 100, 100, 100, 5f)))) {
            w.land(s);
        }
        checkNear(w.phaseDeg(), 90f, 0.01f, "9 o'clock wheel re-placed right lands at 3 o'clock");

        VpodWheelInput drifted = new VpodWheelInput();
        drifted.freshPlace(40f); // the accumulator drifted away from geometry
        for (float s : VpodWheelInput.landSweepDeg(
                VpodWheelInput.landTravelDeg(drifted.phaseDeg(),
                        VpodWheelInput.placementAngleDeg(40, 100, 100, 100, 5f)))) {
            drifted.land(s);
        }
        checkNear(drifted.phaseDeg(), 270f, 0.01f,
                "drifted wheel re-placed at 9 o'clock lands at 9 o'clock, not at the drift");

        checkNear(VpodWheelInput.wrap180(200f), -160f, 0.001f, "wrap takes the shortest way round");
        checkNear(VpodWheelInput.wrap180(-200f), 160f, 0.001f, "wrap is symmetric");
    }

    // A fresh placement reports its own absolute position around the fixed
    // virtual wheel centre at touch-down: putting a finger down left of the
    // last spot lands on the Prev side without needing any drag.
    private static void placementAbsolute() {
        checkNear(VpodWheelInput.placementAngleDeg(140, 100, 100, 100, 5f), 90f, 0.001f,
                "right of centre is Next (90)");
        checkNear(VpodWheelInput.placementAngleDeg(40, 100, 100, 100, 5f), -90f, 0.001f,
                "left of centre is Prev (-90)");
        checkNear(VpodWheelInput.placementAngleDeg(100, 40, 100, 100, 5f), 0f, 0.001f,
                "above centre is 0");
        checkNear(VpodWheelInput.placementAngleDeg(100, 160, 100, 100, 5f), 180f, 0.001f,
                "below centre is 180");
        check(Float.isNaN(VpodWheelInput.placementAngleDeg(102, 101, 100, 100, 5f)),
                "touch near the centre has no reliable placement angle");

        // Lift at the right side, place left of it: the landing turns the
        // wheel a half turn left instead of staying put around a stale spot.
        VpodWheelInput w = new VpodWheelInput();
        long t = 90_000;
        w.onTouchDown(t);
        float right = VpodWheelInput.placementAngleDeg(140, 100, 100, 100, 5f);
        w.freshPlace(right);
        checkNear(w.phaseDeg(), 90f, 0.001f, "fresh right placement is Next");
        w.onTouchUp(t + 100);
        float left = VpodWheelInput.placementAngleDeg(40, 100, 100, 100, 5f);
        float delta = VpodWheelInput.landDelta(40, 100, 100, 100, (float) Math.toRadians(right), 5f);
        w.land(delta);
        checkNear(w.phaseDeg(), 270f, 0.001f, "re-placed left of the previous spot lands at Prev");
        checkNear(left, -90f, 0.001f, "left placement is measured from the fixed centre");
    }
}
