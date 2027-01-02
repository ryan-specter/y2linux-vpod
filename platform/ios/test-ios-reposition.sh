#!/bin/sh
# Host check for free-scroll finger reposition / idle reset:
# the pure VpodWheelReposition model and its VpodTouchWheel integration.
set -eu

DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
SRC="$DIR/VpodIOS"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

cat >"$TMP/main.swift" <<'EOF'
import Foundation
import CoreGraphics

func check(_ ok: Bool, _ what: String) {
    if !ok { fputs("FAIL reposition: \(what)\n", stderr); exit(1) }
}

func near(_ got: Double, _ want: Double, _ eps: Double = 0.001, _ what: String) {
    check(abs(got - want) <= eps, "\(what) (got \(got), want \(want))")
}

// 1. Absolute fresh placement, relative landing, wrap, timeout reset.
var r = VpodWheelReposition()
let g = VpodWheelGeometry(center: CGPoint(x: 100, y: 100), radius: 112)
r.freshPlace(angleDeg: 90)
near(r.phaseDeg, 90, 0.001, "fresh placement is absolute")
r.beginTouch(at: 100)
near(r.dotAlpha(100), 0, 0.01, "entrance starts invisible")
near(r.ringAlpha(100 + VpodWheelReposition.showSeconds), 1, 0.001, "ring fully shown")
r.endTouch(at: 100 + VpodWheelReposition.showSeconds)
let L0 = 100 + VpodWheelReposition.showSeconds
near(r.ringAlpha(L0), 1, 0.001, "solid at lift")
r.remember(geometry: g, liftAngleDeg: 90)
check(r.inRepositionWindow(L0 + 0.5), "inside 1500 ms window")
check(r.inRepositionWindow(L0 + 1.499), "just inside window")
check(!r.inRepositionWindow(L0 + 1.5), "window closes at 1500 ms")
check(!r.inRepositionWindow(L0 - 0.1), "window never runs backwards")
let landed = r.land(newPoint: g.point(angle: 270, radius: 80))
check(landed != nil, "landing has an angle")
near(r.phaseDeg, 270, 0.001, "touch across the centre lands at Prev (270)")
r.land(deltaDeg: 200)
near(r.phaseDeg, 110, 0.001, "landing wraps in [0,360)")
r.land(deltaDeg: -360)
near(r.phaseDeg, 110, 0.001, "full-turn landing is a no-op")
r.land(deltaDeg: 0)
near(r.phaseDeg, 110, 0.001, "zero landing is a no-op")
check(r.land(newPoint: g.center) == nil, "near-centre placement has no angle")
near(r.phaseDeg, 110, 0.001, "near-centre leaves phase held")

// 2. Indicator stages after liftoff: hold, ghost through window, subtle ring.
var ind = VpodWheelReposition()
let T = 1000.0
ind.beginTouch(at: T)
near(ind.dotAlpha(T), 0, 0.001, "indicator starts invisible")
let L = T + VpodWheelReposition.showSeconds
ind.endTouch(at: L)
let WIN = VpodWheelReposition.windowSeconds
let HOLD = VpodWheelReposition.holdSeconds
let GHOST = VpodWheelReposition.ghostDotAlpha
let GF = VpodWheelReposition.ghostFadeSeconds
let IDLE = VpodWheelReposition.ringIdleAlpha
let RIDLE = VpodWheelReposition.ringIdleSeconds
let RF = VpodWheelReposition.ringFadeSeconds
near(ind.ringAlpha(L + HOLD / 2), 1, 0.001, "ring full through hold")
near(ind.dotAlpha(L + HOLD / 2), 1 - (1 - GHOST) * 0.5, 0.02, "dot dims through hold")
near(ind.dotAlpha(L + HOLD), GHOST, 0.01, "dot ghost at hold end")
near(ind.ringAlpha(L + WIN), IDLE, 0.01, "ring eased to subtle idle by window end")
near(ind.dotAlpha(L + WIN), GHOST, 0.01, "ghost dot through window")
near(ind.dotAlpha(L + WIN + GF / 2), GHOST / 2, 0.02, "ghost fades after window")
near(ind.dotAlpha(L + WIN + GF), 0, 0.001, "ghost gone; ring alone remains")
let idleEnd = L + WIN + GF + RIDLE
near(ind.ringAlpha(idleEnd), IDLE, 0.001, "subtle ring lingers")
near(ind.ringAlpha(idleEnd + RF / 2), IDLE / 2, 0.02, "ring final fade is linear")
near(ind.ringAlpha(idleEnd + RF), 0, 0.001, "ring gone until next touch")

// Reset from idle drops the stale indicator and stale phase.
ind.resetFromIdle()
near(ind.ringAlpha(idleEnd + 0.1), 0, 0.001, "reset from idle drops indicator")
ind.freshPlace(angleDeg: 45)
near(ind.phaseDeg, 45, 0.001, "fresh place sets absolute angle")
ind.addTurn(10)
near(ind.phaseDeg, 55, 0.001, "turns stay relative after fresh place")
ind.beginTouch(at: 2000)
ind.forceRest()
near(ind.ringAlpha(2000.1), 0, 0.001, "force rest hides indicator")
near(ind.phaseDeg, 55, 0.001, "force rest keeps phase until fresh place")
check(ind.atRest, "force rest puts model at rest")

// 3. VpodTouchWheel free-scroll: lift and re-place across remembered wheel.
var out = ""
let w = VpodTouchWheel()
w.fixed = VpodWheelGeometry(center: CGPoint(x: 200, y: 500), radius: 112)
w.area = CGRect(x: 0, y: 0, width: 400, height: 800)
w.send = { out += String(decoding: $0.filter { $0 != 0 }, as: UTF8.self) }
func take() -> String { let s = out; out = ""; return s }
func pads(_ s: String) -> [Int] {
    s.split(separator: "@").compactMap { Int($0.prefix(2), radix: 16) }
}

let curve = VpodWheelGeometry(center: CGPoint(x: 200, y: 150), radius: 60)
let p0 = curve.point(angle: 0, radius: 60)
w.began([(1, p0)], time: 30)
var lastPt = p0
for i in 1...20 {
    lastPt = curve.point(angle: Double(i) * 8, radius: 60)
    w.moved(1, to: lastPt, time: 30 + Double(i) * 0.02)
}
check(w.floating.isVisible, "floating wheel anchored")
check(pads(take()).count >= 5, "curved free-scroll emits positions")
let rest = VpodWheelGeometry(center: CGPoint(x: w.floating.anchorX, y: w.floating.anchorY),
                             radius: w.floating.radius)
let liftAngle = rest.angle(lastPt)
w.ended(1, time: 31)
check(take().hasSuffix("&"), "free-scroll lifts with &")

// Re-place 0.3 s later on the opposite side of the remembered wheel.
// The 180 degree landing sweeps in equal steps of at most 45 degrees at 20 ms
// cadence so the guest driver treats it as scrolling instead of a re-anchor.
let landPoint = rest.point(angle: liftAngle + 180, radius: 50)
w.began([(1, landPoint)], time: 31.3)
var landedOut = take()
check(landedOut.hasPrefix("@"), "re-placement emits initial swept @xx (got \(landedOut))")
check(w.hasPendingEdges, "180 degree landing queues remaining sweep steps")
var sweepStep = 0
while w.hasPendingEdges && sweepStep < 10 {
    sweepStep += 1
    w.tick(time: 31.3 + Double(sweepStep) * VpodTouchWheel.landSweepInterval)
    landedOut += take()
}
check(!w.hasPendingEdges, "sweep queue drains cleanly")
let sweepPads = pads(landedOut)
check(sweepPads.count >= 4, "180 degree landing emits >= 4 swept steps (got \(sweepPads.count))")
let landedPad = sweepPads.last ?? -1
let expectedAngle = VpodWheelReposition.wrap360(liftAngle + 180)
let expectedRaw = Int((expectedAngle / VpodTouchWheel.stepDegrees).rounded()) % 96
let expectedPad = VpodWheelGeometry.wirePos(raw96: expectedRaw)
check(landedPad == expectedPad,
      "re-placement sweeps to across remembered wheel (got \(landedPad), want \(expectedPad))")
near(VpodWheelReposition.wrap180(w.freeScrollPhaseDeg - expectedAngle), 0, 0.01,
     "landed phase matches remembered wheel angle")

// Check sweep helper cap: every step <= 45 degrees.
let steps180 = VpodTouchWheel.landSweepSteps(deltaDeg: 180)
check(steps180.count == 4 && steps180.allSatisfy { abs($0) <= VpodTouchWheel.landSweepMaxDeg + 0.001 },
      "landSweepSteps caps each step at 45 degrees")

// First movement after re-placement continues relative to the landed phase.
let movedPoint = rest.point(angle: liftAngle + 210, radius: 50)
w.moved(1, to: movedPoint, time: 31.42)
check(!take().isEmpty, "rotation after landing emits wheel steps")
near(w.freeScrollPhaseDeg, VpodWheelReposition.wrap360(liftAngle + 210), 0.01,
     "continued rotation is relative to the landed phase")
w.ended(1, time: 31.5)
check(take().hasSuffix("&"), "landed free-scroll lifts with &")

// 3b. Drifted phase: land(newPoint:) re-anchors absolutely to phaseDeg, never
// double-counting liftAngleDeg, and lifting mid-sweep restores target phase.
var drifted = VpodWheelReposition()
drifted.remember(geometry: rest, liftAngleDeg: 10)
drifted.setPhase(100)
let targetAbs = drifted.land(newPoint: rest.point(angle: 190, radius: 50))
check(targetAbs != nil, "drifted landing produces angle")
near(VpodWheelReposition.wrap180(drifted.phaseDeg - 190), 0, 0.01,
     "drifted landing re-anchors to absolute wheel angle (190)")

let cancelLand = rest.point(angle: liftAngle + 120, radius: 50)
w.began([(1, cancelLand)], time: 31.7)
_ = take()
check(w.hasPendingLandSweep, "mid-sweep landing starts pending queue")
w.ended(1, time: 31.705)
_ = take()
check(!w.hasPendingLandSweep, "lift cancels remaining landing sweep queue")
near(VpodWheelReposition.wrap180(w.freeScrollPhaseDeg - VpodWheelReposition.wrap360(liftAngle + 120)), 0, 0.01,
     "lift mid-sweep restores target phase")

// 4. Past the window, idle reset starts fresh at the touch's own angle.
let freshPoint = rest.point(angle: 0, radius: 50)
w.began([(1, freshPoint)], time: 33.5)
let freshOut = take()
check(freshOut.hasPrefix("@00"),
      "idle reset starts fresh at finger angle 0 (got \(freshOut))")
near(VpodWheelReposition.wrap360(w.freeScrollPhaseDeg), 0, 0.01,
     "idle reset drops stale phase")
w.ended(1, time: 33.3)
_ = take()
w.cancel(time: 33.4)

// 5. A fresh curved free-scroll gesture after idle also starts at its own angle.
w.floating = VpodFloatingWheelState()
let curve2 = VpodWheelGeometry(center: CGPoint(x: 200, y: 220), radius: 60)
let p2start = curve2.point(angle: 0, radius: 60)
w.began([(1, p2start)], time: 40)
var p2 = p2start
for i in 1...12 {
    p2 = curve2.point(angle: Double(i) * 8, radius: 60)
    w.moved(1, to: p2, time: 40 + Double(i) * 0.02)
}
check(w.floating.isVisible, "second free-scroll anchored")
let rest2 = VpodWheelGeometry(center: CGPoint(x: w.floating.anchorX, y: w.floating.anchorY),
                              radius: w.floating.radius)
near(VpodWheelReposition.wrap180(w.freeScrollPhaseDeg - rest2.angle(p2)), 0, 0.05,
     "fresh curved free-scroll starts at its own absolute angle")
w.cancel(time: 41)

// 6. The overlay stamp: the floating ring carries the placement dot —
// solid while placed, staged ghost after liftoff, gone with the window,
// hidden for straight swipes and the drawn wheel.
var dotOut = ""
let cue = VpodTouchWheel()
cue.fixed = VpodWheelGeometry(center: CGPoint(x: 200, y: 200), radius: 112)
cue.area = CGRect(x: 0, y: 0, width: 400, height: 800)
cue.send = { dotOut += String(decoding: $0.filter { $0 != 0 }, as: UTF8.self) }
let ring3 = VpodWheelGeometry(center: CGPoint(x: 200, y: 620), radius: 60)
let q0 = ring3.point(angle: 0, radius: 60)
cue.began([(1, q0)], time: 50)
var q = q0
for i in 1...16 {
    q = ring3.point(angle: Double(i) * 15, radius: 60)
    cue.moved(1, to: q, time: 50 + Double(i) * 0.02)
}
cue.ended(1, time: 51)
_ = dotOut
check(cue.floating.isVisible, "overlay ring visible after the lift")
cue.stampFreeScrollCue(now: 51)
check(cue.floating.dotAlpha > 0.9, "dot solid at the liftoff moment")
check(cue.floating.phaseDeg == cue.freeScrollPhaseDeg, "dot rides the landed phase")
cue.stampFreeScrollCue(now: 51 + 0.225)
check(cue.floating.dotAlpha > 0.6, "dot dims through the hold")
cue.stampFreeScrollCue(now: 51 + 0.8)
check(cue.floating.dotAlpha > 0.3, "ghost holds through the window")
cue.stampFreeScrollCue(now: 51 + VpodWheelReposition.windowSeconds + 0.19)
check(cue.floating.dotAlpha < 0.4, "ghost fades once the window closes")
cue.stampFreeScrollCue(now: 51 + VpodWheelReposition.windowSeconds + 0.2)
check(cue.floating.dotAlpha == 0, "ghost gone; the ring alone lingers")
// A straight swipe anchors the ring but never shows the placement dot.
cue.began([(1, CGPoint(x: 30, y: 400))], time: 60)
cue.moved(1, to: CGPoint(x: 34, y: 380), time: 60.05)
cue.moved(1, to: CGPoint(x: 38, y: 350), time: 60.15)
cue.moved(1, to: CGPoint(x: 42, y: 320), time: 60.3)
check(cue.floating.isVisible, "straight swipe anchors the ring")
cue.stampFreeScrollCue(now: 61)
check(cue.floating.dotAlpha == 0, "straight swipe shows no placement dot")
cue.ended(1, time: 61)
_ = dotOut
// A touch placed on the drawn wheel keeps the overlay dot hidden.
cue.began([(1, cue.fixed!.point(angle: 0, radius: 90))], time: 70)
cue.stampFreeScrollCue(now: 70)
check(cue.floating.dotAlpha == 0, "drawn-wheel placement shows no overlay dot")
cue.stampFreeScrollCue(now: 70.1)
check(cue.floating.dotAlpha == 0, "drawn-wheel placement keeps the dot hidden")
cue.cancel(time: 70.5)

print("ios-reposition-self-test: PASS (relative landing, wrap, idle reset, indicator stages, free-scroll integration)")
EOF

swiftc -warnings-as-errors \
    "$SRC/VpodInput.swift" \
    "$SRC/VpodTouchWheel.swift" \
    "$TMP/main.swift" \
    -o "$TMP/ios-reposition-test"

"$TMP/ios-reposition-test"
