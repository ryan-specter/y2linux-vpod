// Touch-screen Click Wheel and per-pose layout for the iOS host.
//
// The wheel carries the feature set of the macOS Trackpad Wheel Mode
// (platform/macos SimulatorView.swift on platform/macos) over to glass:
// absolute capacitive touch-down, 3.75 degree raw ring steps (1 px wheel),
// holds and multi-finger button combos. No UIKit here, so test-ios-model.sh drives it
// on macOS. Coordinates are points with y growing downward.

import Foundation
import CoreGraphics

/// The five Click Wheel buttons, numbered like the macOS host's sectors.
enum VpodWheelButton: Int, CaseIterable {
    case select, menu, next, play, previous

    /// Runner byte that holds this button down; the lowercase byte releases it.
    var down: UInt8 { Array("CMFPB".utf8)[rawValue] }
    var up: UInt8 { down + 32 }
    var name: String { ["Select", "Menu", "Next", "Play/Pause", "Previous"][rawValue] }

    /// One short click. Select uses '\n' because the guest ignores a Select
    /// press shorter than about 200 ms and the runner stretches '\n' to 250 ms.
    var click: [UInt8] { self == .select ? [VpodKeyByte.select, VpodKeyByte.release] : [down, up] }
}

/// One touch's pressure sample. `maximum` is the input's `maximumPossibleForce`
/// (0 when the touch reports no pressure: a finger on a Haptic Touch phone or
/// an iPad). Force Touch (3D Touch) and Apple Pencil report 0...maximum.
struct VpodPressure: Equatable {
    var force: Double
    var maximum: Double

    /// 0...1 relative to the input's maximum. Apple reports 1.0 as the force
    /// of an average touch; iPhone 6s tops out near 6.67, Apple Pencil near 4.17.
    var normalized: Double {
        maximum > 0 ? min(1, max(0, force / maximum)) : 0
    }
}

/// Host-only control feedback. Guest clicks arrive as `FRAMEOUT_EVENT_CLICK`
/// (IPE1 kind 1) and are played by VpodHaptics.guestClick. Force Touch buttons
/// add a press and a release transient for each button.
enum VpodHaptic: Hashable {
    case click
    case press(VpodWheelButton)
    case release(VpodWheelButton)
}

/// Decoded payload of a guest `FRAMEOUT_EVENT_CLICK` (`IPE1` kind 1):
/// bits 31..16 = pitch Hz (0 = legacy runner), bits 15..0 = duration ms (0 = unknown).
struct VpodPiezoHapticSpec: Equatable {
    let hz: UInt16
    let durationMs: UInt16
    let sharpness: Float
    let continuousSeconds: Double // 0 = transient click

    static func decode(_ value: UInt32) -> VpodPiezoHapticSpec {
        let hz = UInt16((value >> 16) & 0xffff)
        let durMs = UInt16(value & 0xffff)
        let sharp: Float = hz == 0 ? 0.85 : max(0, min(1, Float(log2(Double(hz) / 200.0) / 4.0)))
        // Legacy runners send 11380 (hz == 0, durMs == 11380); treat as a short transient tick.
        let cont: Double = (hz > 0 && durMs >= 20) ? min(0.150, Double(durMs) / 1000.0) : 0
        return VpodPiezoHapticSpec(hz: hz, durationMs: durMs, sharpness: sharp, continuousSeconds: cont)
    }
}

/// How finger rotation reaches the guest.
enum VpodWheelFeel: String, CaseIterable {
    case stepped   // Mac trackpad feel: absolute touch-down, then one 0..95 raw count per 3.75 degrees
    case absolute  // 1:1 capacitive position under the finger, for games that read the angle
    case relative  // discrete q/e steps, like the Mac's two-finger scroll
}

/// Circle of one wheel in view coordinates.
struct VpodWheelGeometry: Equatable {
    var center: CGPoint
    var radius: CGFloat
    /// Same 40:112 proportion as the macOS wheel.
    var centerRadius: CGFloat { radius * 40 / 112 }

    func distance(_ p: CGPoint) -> CGFloat { hypot(p.x - center.x, p.y - center.y) }

    /// Degrees clockwise from 12 o'clock, 0..<360.
    func angle(_ p: CGPoint) -> Double {
        let a = atan2(Double(p.x - center.x), Double(center.y - p.y)) * 180 / .pi
        return a < 0 ? a + 360 : a
    }

    /// Pad position 0...119 (3 degrees each), for games and the absolute feel.
    func pad(_ p: CGPoint) -> Int { min(119, Int(angle(p) / 3)) }

    /// Raw ring count 0...95 (3.75 degrees each, one 1 px wheel count).
    func raw96(_ p: CGPoint) -> Int { min(95, Int(angle(p) / 3.75)) }

    /// Exact 0..95 -> 0..119 bijection (5 pad units per 4 raw counts), so a
    /// stepped guest sees the same angular position as the fluid wheel.
    static func wirePos(raw96: Int) -> Int {
        let r = ((raw96 % 96) + 96) % 96
        return ((r * 5 + 3) / 4) % 120
    }

    /// Button under `p`; points beyond the rim belong to their quadrant.
    func button(_ p: CGPoint) -> VpodWheelButton {
        if distance(p) <= centerRadius { return .select }
        return VpodWheelButton(rawValue: 1 + Int((angle(p) + 45) / 90) % 4)!
    }

    func point(angle: Double, radius r: CGFloat) -> CGPoint {
        let a = angle * .pi / 180
        return CGPoint(x: center.x + CGFloat(sin(a)) * r, y: center.y - CGFloat(cos(a)) * r)
    }
}

/// Free-scroll finger reposition model for off-wheel touches (screen-only,
/// floating, landscape and full-surface gestures that are not on the drawn
/// wheel). Mirrors Android's VpodWheelInput: a lifted finger leaves a virtual
/// wheel position and the angle it lifted at for a 1500 ms reposition window.
/// A re-placement inside the window lands relative to that angle on the held
/// phase; after the window is idle, the next placement starts fresh at its own
/// absolute angle instead of keeping stale phase.
struct VpodWheelReposition {
    static let windowSeconds: TimeInterval = 1.5
    static let holdSeconds: TimeInterval = 0.45
    static let ghostFadeSeconds: TimeInterval = 0.2
    static let ringIdleSeconds: TimeInterval = 1.2
    static let ringFadeSeconds: TimeInterval = 0.5
    static let showSeconds: TimeInterval = 0.11
    static let ghostDotAlpha = 0.35
    static let ringIdleAlpha = 0.45
    static let landingSlop: CGFloat = 5

    private(set) var phaseDeg: Double = 0
    private(set) var touched = false
    private var shownAt: TimeInterval = 0
    private var alphaAtLift: Double = 0
    private(set) var liftedAt: TimeInterval?
    private(set) var restGeometry: VpodWheelGeometry?
    private(set) var liftAngleDeg: Double = 0

    static func wrap360(_ degrees: Double) -> Double {
        let d = degrees.truncatingRemainder(dividingBy: 360)
        return d < 0 ? d + 360 : d
    }

    static func wrap180(_ degrees: Double) -> Double {
        var d = degrees.truncatingRemainder(dividingBy: 360)
        if d > 180 { d -= 360 }
        if d < -180 { d += 360 }
        return d
    }

    var hasRestGeometry: Bool { restGeometry != nil }
    var atRest: Bool { !touched && restGeometry == nil }

    mutating func beginTouch(at time: TimeInterval) {
        let a = ringAlpha(time)
        touched = true
        shownAt = a > 0.02 ? time - a * Self.showSeconds : time
    }

    mutating func endTouch(at time: TimeInterval) {
        alphaAtLift = ringAlpha(time)
        touched = false
        liftedAt = time
    }

    /// Drop the window and stale geometry at once (hold, cancellation, loss).
    mutating func forceRest() {
        touched = false
        liftedAt = nil
        restGeometry = nil
        liftAngleDeg = 0
        alphaAtLift = 0
    }

    /// The reposition window closed while idle: drop stale lift geometry.
    mutating func resetFromIdle() {
        liftedAt = nil
        restGeometry = nil
        liftAngleDeg = 0
    }

    /// A fresh placement after idle: absolute finger angle on its new centre.
    mutating func freshPlace(angleDeg: Double) {
        phaseDeg = Self.wrap360(angleDeg)
        restGeometry = nil
        liftAngleDeg = 0
    }

    mutating func addTurn(_ deltaDeg: Double) {
        phaseDeg = Self.wrap360(phaseDeg + deltaDeg)
    }

    /// Relative landing on the held phase: a jump, not motion.
    @discardableResult
    mutating func land(deltaDeg: Double) -> Double {
        if deltaDeg != 0 { phaseDeg = Self.wrap360(phaseDeg + deltaDeg) }
        return phaseDeg
    }

    /// Landing for a touch placed at `point` relative to the remembered wheel
    /// and the angle the finger lifted at. Nil when no wheel is remembered or
    /// the touch is too near its centre to give a reliable angle.
    @discardableResult
    mutating func land(newPoint: CGPoint) -> Double? {
        guard let g = restGeometry else { return nil }
        guard g.distance(newPoint) >= Self.landingSlop else { return nil }
        let delta = Self.wrap180(g.angle(newPoint) - liftAngleDeg)
        return land(deltaDeg: delta)
    }

    mutating func remember(geometry: VpodWheelGeometry, liftAngleDeg: Double) {
        restGeometry = geometry
        self.liftAngleDeg = Self.wrap360(liftAngleDeg)
    }

    func inRepositionWindow(_ time: TimeInterval) -> Bool {
        guard let lifted = liftedAt else { return false }
        let elapsed = time - lifted
        return elapsed >= 0 && elapsed < Self.windowSeconds
    }

    private static func lerp(_ a: Double, _ b: Double, _ t: Double) -> Double {
        if t <= 0 { return a }
        if t >= 1 { return b }
        return a + (b - a) * t
    }

    private func entrance(_ time: TimeInterval) -> Double {
        let since = time - shownAt
        if since >= Self.showSeconds { return 1 }
        if since <= 0 { return 0 }
        let t = since / Self.showSeconds
        return t * (2 - t)
    }

    /// Ring opacity: solid while placed, briefly held after liftoff, eases to
    /// the subtle idle ring through the window, lingers past it, then fades.
    func ringAlpha(_ time: TimeInterval) -> Double {
        if touched { return entrance(time) }
        guard let lifted = liftedAt else { return 0 }
        let s = time - lifted
        if s <= Self.holdSeconds { return alphaAtLift }
        if s <= Self.windowSeconds {
            return alphaAtLift * Self.lerp(1, Self.ringIdleAlpha,
                (s - Self.holdSeconds) / (Self.windowSeconds - Self.holdSeconds))
        }
        let idleEnd = Self.windowSeconds + Self.ghostFadeSeconds + Self.ringIdleSeconds
        if s <= idleEnd { return alphaAtLift * Self.ringIdleAlpha }
        let fade = s - idleEnd
        if fade >= Self.ringFadeSeconds { return 0 }
        return alphaAtLift * Self.ringIdleAlpha * (1 - fade / Self.ringFadeSeconds)
    }

    /// Dot opacity: solid while placed, dims to the ghost through the hold,
    /// holds the ghost through the window, then fades once the window closes.
    func dotAlpha(_ time: TimeInterval) -> Double {
        if touched { return entrance(time) }
        guard let lifted = liftedAt else { return 0 }
        let s = time - lifted
        if s <= Self.holdSeconds {
            return alphaAtLift * Self.lerp(1, Self.ghostDotAlpha, max(0, s) / Self.holdSeconds)
        }
        if s <= Self.windowSeconds { return alphaAtLift * Self.ghostDotAlpha }
        let fade = s - Self.windowSeconds
        if fade >= Self.ghostFadeSeconds { return 0 }
        return alphaAtLift * Self.ghostDotAlpha * (1 - fade / Self.ghostFadeSeconds)
    }
}

/// Turns raw multi-touch into runner key bytes and haptics. The owner feeds
/// touches and calls `tick` while `isActive`. It never draws.
final class VpodTouchWheel {
    static let stepDegrees = 3.75
    /// Pad units per linear step in the absolute feel (10 = 30 degrees).
    /// The stepped feel instead advances one 0..95 raw count per detent.
    var padPerStep = 10
    /// A still finger becomes a held button after this long. Glass has no
    /// physical click, so a shorter touch is a click on release.
    static let holdDelay = 0.5
    /// Pace of a straight swipe held away from where it began.
    static let repeatInterval = 0.18
    static let slop: CGFloat = 10

    var send: ([UInt8]) -> Void = { _ in }
    var haptic: (VpodHaptic) -> Void = { _ in }
    var feel = VpodWheelFeel.stepped
    /// Force Touch (3D Touch): buttons click from pressure, and fingers that
    /// land together stay independent until one presses. Off on phones
    /// without pressure, which keep the multitouch fallback (tap, rest-hold,
    /// multi-finger combos). Apple Pencil pressure works either way because
    /// each touch carries its own maximumPossibleForce.
    var pressureEnabled = false
    /// Fraction of maximumPossibleForce that presses and releases a button.
    /// Hysteresis keeps a button held between the two values.
    static let pressForce = 0.35
    static let releaseForce = 0.20
    /// The drawn wheel; nil when the layout has none.
    var fixed: VpodWheelGeometry?
    /// Area whose every point maps onto `fixed`, like the whole trackpad on the Mac.
    var surface: CGRect?
    /// Bounds for the floating wheel that appears under off-wheel touches.
    var area = CGRect.zero
    var floating = VpodFloatingWheelState()
    private var reposition = VpodWheelReposition()
    private var freeScrollLanded = false
    /// Current virtual finger angle for free-scroll placement (degrees, 0 = 12 o'clock).
    var freeScrollPhaseDeg: Double { reposition.phaseDeg }

    private enum Kind { case fixed, floating, seeking, linear, edge }
    private var kind = Kind.fixed
    private var wheel = VpodWheelGeometry(center: .zero, radius: 100)
    private var fingers: [Int: CGPoint] = [:]
    private var primary: Int?
    private var start = CGPoint.zero
    private var startTime = 0.0
    private var startButton = VpodWheelButton.select
    private var moved = false
    private var ringDown = false
    private var lastAngle = 0.0
    private var accum = 0.0
    private var pad = 0
    private var raw96 = 0
    private var heading: Double?
    private var lastPoint = CGPoint.zero
    private var nextRepeat = 0.0
    /// Button each finger holds, during a hold, a combo or a pressure press.
    private(set) var held: [Int: VpodWheelButton] = [:]
    private var inCombo = false
    /// Normalized pressure of each finger that reported one.
    private var pressure: [Int: Double] = [:]
    /// Button each finger currently presses with pressure.
    private var pressed: [Int: VpodWheelButton] = [:]
    /// Fingers that already clicked (or pressed) during this touch, so lifting
    /// does not click a second time.
    private var clicked: Set<Int> = []

    var isActive: Bool { !fingers.isEmpty }
    var heldButtons: Set<VpodWheelButton> { Set(held.values) }
    /// Button under a resting finger that has not clicked or scrolled yet.
    var touchedButton: VpodWheelButton? {
        guard let id = primary, let p = fingers[id], !moved, held[id] == nil, pressed[id] == nil, !inCombo,
              kind == .fixed || kind == .floating else { return nil }
        return wheel.button(p)
    }
    /// Where the scrolling finger is, for the tracking cue.
    var finger: CGPoint? { primary.flatMap { fingers[$0] } }
    /// True while the current gesture, combo included, belongs to `fixed`.
    var onFixedWheel: Bool { isActive && kind == .fixed }

    private var floatingGeometry: VpodWheelGeometry {
        VpodWheelGeometry(center: CGPoint(x: floating.anchorX, y: floating.anchorY), radius: floating.radius)
    }

    /// Fingers landing together arrive in one call so that a combo never
    /// starts as a single touch. `pressures` carries each touch's force
    /// sample; touches without pressure (maximum 0) are plain touches.
    func began(_ touches: [(id: Int, at: CGPoint)], pressures: [Int: VpodPressure] = [:], time: Double) {
        guard !touches.isEmpty else { return }
        if fingers.isEmpty {
            let first = touches[0]
            fingers[first.id] = first.at
            begin(first.id, first.at, time)
            for t in touches.dropFirst() { join(t.id, t.at, time: time) }
        } else {
            for t in touches { join(t.id, t.at, time: time) }
        }
        for (id, sample) in pressures {
            pressure(id, force: sample.force, maximum: sample.maximum, time: time)
        }
    }

    private func onFixed(_ p: CGPoint) -> Bool {
        guard let f = fixed else { return false }
        if let s = surface { return s.contains(p) }
        return f.distance(p) <= f.radius * 1.15 // thumbs overshoot the rim
    }

    private func begin(_ id: Int, _ p: CGPoint, _ time: Double) {
        primary = id
        start = p
        lastPoint = p
        startTime = time
        moved = false
        accum = 0
        heading = nil
        inCombo = false
        startButton = .select
        freeScrollLanded = false
        if onFixed(p), let f = fixed {
            kind = .fixed
            wheel = f
            reposition.resetFromIdle()
        } else if p.x - area.minX < 20 { // the physical left edge of the usable area
            kind = .edge
            reposition.resetFromIdle()
            return
        } else if reposition.inRepositionWindow(time), let rest = reposition.restGeometry {
            // Free-scroll re-placement inside the reposition window: the
            // finger lands where it sits on the remembered wheel, relative to
            // the angle it lifted at, on the held phase.
            reposition.beginTouch(at: time)
            kind = .floating
            wheel = rest
            freeScrollLanded = true
            startButton = wheel.button(p)
            lastAngle = wheel.angle(p)
            _ = reposition.land(newPoint: p)
            if floating.isVisible { floating.updateFingerCue(touchX: p.x, touchY: p.y, now: time) }
            if startButton != .select { touchDownAtPhase() }
            return
        } else {
            reposition.resetFromIdle()
            reposition.beginTouch(at: time)
            if floating.isVisible && floatingGeometry.distance(p) <= floatingGeometry.radius {
                kind = .floating
                wheel = floatingGeometry
                floating.updateFingerCue(touchX: p.x, touchY: p.y, now: time)
                startButton = wheel.button(p)
                lastAngle = wheel.angle(p)
                reposition.freshPlace(angleDeg: lastAngle)
                if startButton != .select { touchDown(ringPosition(p)) }
                return
            }
            kind = .seeking
            return
        }
        startButton = wheel.button(p)
        lastAngle = wheel.angle(p)
        if startButton != .select { touchDown(ringPosition(p)) }
    }

    /// Hand the scroll tracking to another finger (one that is not holding a
    /// button) without emitting a touch-down of its own.
    private func adopt(_ id: Int, _ p: CGPoint, time: Double) {
        primary = id
        start = p
        lastPoint = p
        startTime = time
        moved = false
        startButton = wheel.button(p)
        lastAngle = wheel.angle(p)
        accum = 0
        heading = nil
    }

    /// Touch-down position for the selected feel: the stepped feel keeps its
    /// own 0..95 ring count and maps it onto the 0..119 wire position.
    private func ringPosition(_ p: CGPoint) -> Int {
        raw96 = wheel.raw96(p)
        return feel == .stepped ? VpodWheelGeometry.wirePos(raw96: raw96) : wheel.pad(p)
    }

    private func padForPhase(_ phase: Double) -> Int {
        let angle = VpodWheelReposition.wrap360(phase)
        return min(119, Int(angle / 3.0))
    }

    private func raw96ForPhase(_ phase: Double) -> Int {
        let angle = VpodWheelReposition.wrap360(phase)
        return Int((angle / Self.stepDegrees).rounded()) % 96
    }

    /// Touch-down at the held free-scroll phase, never an absolute re-anchor.
    private func touchDownAtPhase() {
        let phase = reposition.phaseDeg
        switch feel {
        case .stepped:
            raw96 = raw96ForPhase(phase)
            touchDown(VpodWheelGeometry.wirePos(raw96: raw96))
        case .absolute, .relative:
            touchDown(padForPhase(phase))
        }
    }

    /// A further finger turns the gesture into a combo holding every button
    /// under a finger (multitouch fallback). On a Force Touch wheel, or once a
    /// button is already held, the new finger is independent: it can tap, rest
    /// to hold, press with pressure or scroll the ring while the button stays
    /// held. Fingers off the wheel are ignored.
    private func join(_ id: Int, _ p: CGPoint, time: Double) {
        guard kind == .fixed ? onFixed(p) : (kind == .floating && wheel.distance(p) <= wheel.radius * 1.3) else { return }
        fingers[id] = p
        if pressureEnabled || !held.isEmpty {
            if primary == nil || held[primary!] != nil || pressed[primary!] != nil {
                adopt(id, p, time: time)
            }
            return
        }
        var down: [VpodWheelButton] = []
        if !inCombo {
            inCombo = true
            moved = true
            if let first = primary, let q = fingers[first], held[first] == nil {
                held[first] = wheel.button(q)
                down.append(held[first]!)
            }
        }
        let b = wheel.button(p)
        if !held.values.contains(b) { down.append(b) }
        held[id] = b
        if !down.isEmpty {
            send(down.sorted { $0.rawValue < $1.rawValue }.map(\.down))
        }
    }

    /// Press `b` with finger `id`, replacing whatever that finger held.
    private func holdButton(_ id: Int, _ b: VpodWheelButton, haptic: Bool) {
        if held[id] == b { return }
        if let old = held[id] { releaseButton(id, old, haptic: haptic) }
        let shared = held.values.contains(b)
        held[id] = b
        if !shared {
            send([b.down])
            if haptic { self.haptic(.press(b)) }
        }
    }

    /// Release the button finger `id` holds; the button goes up once, when no
    /// other finger still holds it.
    private func releaseButton(_ id: Int, _ b: VpodWheelButton, haptic: Bool) {
        guard held[id] == b else { return }
        held.removeValue(forKey: id)
        if !held.values.contains(b) {
            send([b.up])
            if haptic { self.haptic(.release(b)) }
        }
    }

    /// New pressure sample for a finger already down. `maximum` is the input's
    /// maximumPossibleForce; 0 means the input reports no pressure.
    func pressure(_ id: Int, force: Double, maximum: Double, time: Double) {
        guard fingers[id] != nil, maximum > 0 else { return }
        let p = min(1, max(0, force / maximum))
        pressure[id] = p
        guard kind == .fixed || kind == .floating, let point = fingers[id] else { return }
        let button = wheel.button(point)
        if p >= Self.pressForce {
            guard pressed[id] != button else { return }
            if let old = pressed[id] {
                pressed.removeValue(forKey: id)
                releaseButton(id, old, haptic: true)
            }
            pressed[id] = button
            holdButton(id, button, haptic: true)
            clicked.insert(id)
        } else if p <= Self.releaseForce, let old = pressed.removeValue(forKey: id) {
            releaseButton(id, old, haptic: true)
        }
    }

    private func touchDown(_ pos: Int) {
        pad = pos
        ringDown = true
        accum = 0
        // Relative steps leave the touch to the runner: an early '&' would
        // discard steps it still has queued.
        if feel != .relative { send(VpodKeyByte.touchPositionBytes(pos)) }
    }

    private func lift() {
        guard ringDown else { return }
        ringDown = false
        if feel != .relative { send([VpodKeyByte.touchLift]) }
    }

    private func detent(_ dir: Int) {
        switch feel {
        case .stepped:
            raw96 = (raw96 + dir + 96) % 96
            pad = VpodWheelGeometry.wirePos(raw96: raw96)
            send(VpodKeyByte.touchPositionBytes(pad))
        case .relative:
            send([dir > 0 ? VpodKeyByte.wheelDown : VpodKeyByte.wheelUp])
        case .absolute:
            if kind == .linear { // a straight swipe has no angle to report
                pad = (pad + dir * padPerStep + 120) % 120
                send(VpodKeyByte.touchPositionBytes(pad))
            }
        }
    }

    /// Spend accumulated degrees as detents: at most six per event, so a fast
    /// spin cannot flood the guest. Wheel haptics come strictly from the
    /// guest's own piezo `FRAMEOUT_EVENT_CLICK` events.
    private func spend() {
        var n = 0
        // The stepped feel moves one 1 px count every 3.75 degrees. At 1:1 a
        // row takes the ring's own angle (3 degrees per pad unit).
        let step = feel == .absolute && kind != .linear ? Double(padPerStep * 3) : Self.stepDegrees
        while abs(accum) >= step && n < 6 {
            let dir = accum > 0 ? 1 : -1
            accum -= Double(dir) * step
            detent(dir)
            moved = true
            n += 1
        }
    }

    private static func wrap(_ d: Double) -> Double {
        var d = d.truncatingRemainder(dividingBy: 360)
        if d > 180 { d -= 360 }
        if d < -180 { d += 360 }
        return d
    }

    func moved(_ id: Int, to p: CGPoint, time: Double) {
        guard fingers[id] != nil else { return }
        fingers[id] = p
        // Rolling a pressed finger: the old button releases (haptic) and the
        // button under the finger now presses (haptic). The rotation still
        // scrolls the ring below.
        if let b = pressed[id], kind == .fixed || kind == .floating {
            let nb = wheel.button(p)
            if nb != b {
                pressed[id] = nb
                releaseButton(id, b, haptic: true)
                holdButton(id, nb, haptic: true)
                clicked.insert(id)
            }
        }
        if pressed[id] == nil {
            if held[id] != nil { return } // drift keeps a rest-hold
            if inCombo { return }
        }
        if id != primary {
            // On a Force Touch wheel fingers are independent: the finger that
            // moves on the ring drives the scroll, even while another button
            // is held or pressed.
            guard pressureEnabled, kind == .fixed || kind == .floating, onFixed(p) else { return }
            adopt(id, p, time: time)
        }
        let travel = hypot(p.x - start.x, p.y - start.y)

        switch kind {
        case .edge:
            if p.x - start.x > 50 && abs(p.y - start.y) < p.x - start.x && !moved {
                moved = true
                send(VpodWheelButton.menu.click)
            } else if !moved && abs(p.y - start.y) > 30 {
                kind = .seeking
            }
            return
        case .seeking:
            seek(p, travel: travel, time: time)
            return
        case .linear:
            // Swiping down turns clockwise, 14 points per detent.
            accum += Double(p.y - lastPoint.y) / 14 * Self.stepDegrees
            if abs(p.y - lastPoint.y) > 1 { nextRepeat = time + Self.holdDelay }
            lastPoint = p
            spend()
            floating.updateFingerCue(touchX: p.x, touchY: p.y, now: time)
            return
        case .fixed, .floating:
            break
        }

        if kind == .floating { floating.updateFingerCue(touchX: p.x, touchY: p.y, now: time) }
        let a = wheel.angle(p)
        defer { lastAngle = a }
        if wheel.distance(p) <= wheel.centerRadius {
            lift()
            accum = 0
            if travel > Self.slop * 2 { moved = true }
            return
        }
        guard ringDown else {
            if kind == .floating && freeScrollLanded {
                // Dragging out of the Select centre keeps the landed phase.
                touchDownAtPhase()
            } else {
                if kind == .floating { reposition.freshPlace(angleDeg: a) }
                touchDown(ringPosition(p))
            }
            lastAngle = a
            return
        }
        let d = Self.wrap(a - lastAngle)
        if abs(d) < 90 {
            accum += d
            if kind == .floating { reposition.addTurn(d) }
        }
        if feel == .absolute {
            let pos = (kind == .floating && freeScrollLanded) ? padForPhase(reposition.phaseDeg) : wheel.pad(p)
            if pos != pad { pad = pos; send(VpodKeyByte.touchPositionBytes(pos)) }
        }
        if travel > Self.slop * 1.5 { moved = true }
        spend()
    }

    /// Find the circle an off-wheel drag is drawing. The side the path bends
    /// toward holds the centre; a long straight vertical swipe scrolls linearly.
    private func seek(_ p: CGPoint, travel: CGFloat, time: Double) {
        let r = CGFloat(VpodFloatingWheelState.dynamicRadius(viewportMinDim: Double(min(area.width, area.height))))
        func dir(_ a: CGPoint, _ b: CGPoint) -> Double { atan2(Double(b.x - a.x), Double(a.y - b.y)) * 180 / .pi }
        guard let h = heading else {
            if travel >= Self.slop * 1.2 {
                heading = dir(start, p)
                lastPoint = p
                moved = true
            }
            return
        }
        guard hypot(p.x - lastPoint.x, p.y - lastPoint.y) >= Self.slop else { return }
        let turn = Self.wrap(dir(lastPoint, p) - h)
        lastPoint = p
        if abs(turn) >= 20 {
            // Clockwise travel keeps the centre on the right of the heading.
            let side = h + (turn > 0 ? 90 : -90)
            let c = VpodWheelGeometry(center: start, radius: r).point(angle: side, radius: r * 0.7)
            anchorFloating(c, finger: p, time: time)
            wheel = floatingGeometry
            kind = .floating
            freeScrollLanded = false
            touchDown(ringPosition(start))
            reposition.freshPlace(angleDeg: wheel.angle(start))
            let a = wheel.angle(p)
            accum = Self.wrap(a - wheel.angle(start))
            reposition.addTurn(accum)
            lastAngle = a
            if feel == .absolute {
                pad = padForPhase(reposition.phaseDeg)
                send(VpodKeyByte.touchPositionBytes(pad))
            }
            spend()
        } else if travel >= 44 {
            let dy = p.y - start.y
            guard abs(dy) > abs(p.x - start.x) else { heading = nil; start = p; return }
            anchorFloating(CGPoint(x: start.x - r * 0.7, y: start.y), finger: p, time: time)
            kind = .linear
            nextRepeat = time + Self.holdDelay
            raw96 = 24
            touchDown(30)
            accum = Double(dy) / 14 * Self.stepDegrees
            spend()
        }
    }

    private func anchorFloating(_ c: CGPoint, finger p: CGPoint, time: Double) {
        floating.reanchor(atX: Double(c.x - area.minX), y: Double(c.y - area.minY), now: time,
                          viewportWidth: Double(area.width), viewportHeight: Double(area.height))
        floating.anchorX += Double(area.minX)
        floating.anchorY += Double(area.minY)
        floating.updateFingerCue(touchX: p.x, touchY: p.y, now: time)
    }

    /// Promote a still touch to a held button once `holdDelay` has passed,
    /// and keep scrolling while a straight swipe is held out like a joystick.
    func tick(time: Double) {
        if kind == .linear, let p = finger, time >= nextRepeat {
            nextRepeat = time + Self.repeatInterval
            let dy = p.y - start.y
            if abs(dy) > 30 { accum += dy > 0 ? Self.stepDegrees : -Self.stepDegrees; spend() }
            return
        }
        guard let id = primary, !moved, held[id] == nil, pressed[id] == nil, !inCombo, kind != .edge,
              time - startTime >= Self.holdDelay else { return }
        holdButton(id, startButton, haptic: false)
    }

    func ended(_ id: Int, time: Double) {
        guard fingers.removeValue(forKey: id) != nil else { return }
        pressure.removeValue(forKey: id)
        let pressButton = pressed.removeValue(forKey: id)
        let clickedAlready = clicked.remove(id) != nil
        if let b = held.removeValue(forKey: id) {
            if !held.values.contains(b) {
                send([b.up])
                if pressButton == b { haptic(.release(b)) }
            }
        } else if id == primary && !moved && !inCombo && kind != .edge && !clickedAlready && pressButton == nil {
            send(startButton.click)
        }
        if id == primary {
            primary = nil
            // Hand the scroll to a finger still resting on the ring.
            if let next = fingers.keys.sorted().first(where: {
                held[$0] == nil && pressed[$0] == nil && (kind == .fixed ? onFixed(fingers[$0]!) : false)
            }) {
                adopt(next, fingers[next]!, time: time)
            }
        }
        if fingers.isEmpty { finish(time) }
    }

    /// Release everything without clicking: cancelled touches, lost focus,
    /// a layout change, the hold switch or a stopped guest.
    func cancel(time: Double = 0) {
        let up = heldButtons.sorted { $0.rawValue < $1.rawValue }.map(\.up)
        if !up.isEmpty { send(up) }
        fingers = [:]
        held = [:]
        pressed = [:]
        pressure = [:]
        clicked = []
        primary = nil
        finish(time)
        reposition.forceRest()
        freeScrollLanded = false
    }

    private func finish(_ time: Double) {
        lift()
        if kind == .floating && moved {
            // A real free-scroll gesture leaves its wheel geometry, virtual
            // finger phase and lift angle for the reposition window.
            reposition.remember(geometry: wheel, liftAngleDeg: lastAngle)
        }
        reposition.endTouch(at: time)
        inCombo = false
        moved = false
        freeScrollLanded = false
        if floating.hasFingerCue { floating.endTouch(now: time) }
    }

    /// Stamps the floating overlay's free-scroll placement dot: solid at the
    /// virtual finger while it rides the floating wheel, the staged ghost dot
    /// after liftoff — what the next re-placement lands relative to. Hidden
    /// for anything without a remembered free-scroll wheel (the drawn wheel,
    /// straight swipes, edge gestures).
    func stampFreeScrollCue(now: Double) {
        guard floating.isVisible else { return }
        guard (isActive && kind == .floating)
            || (!isActive && reposition.liftedAt != nil && kind == .floating) else {
            if floating.dotAlpha != 0 { floating.dotAlpha = 0 }
            return
        }
        floating.phaseDeg = reposition.phaseDeg
        floating.dotAlpha = reposition.dotAlpha(now)
    }
}

/// Where the screen, wheel and toolbar go for one window shape.
struct VpodLayout: Equatable {
    enum Arrangement { case stacked, sideBySide, screenOnly }
    var arrangement: Arrangement
    var screen: CGRect
    var wheel: VpodWheelGeometry?
    var toolbar: CGRect
    /// Region that belongs to the wheel; it never crosses the fold.
    var deck: CGRect

    static let barHeight: CGFloat = 44
    static let minRadius: CGFloat = 70
    static let maxRadius: CGFloat = 170

    /// Largest 4:3 rectangle centred in `r`.
    static func fit(_ r: CGRect) -> CGRect {
        let w = max(0, min(r.width, r.height * 4 / 3))
        return CGRect(x: r.midX - w / 2, y: r.midY - w * 3 / 8, width: w, height: w * 3 / 4)
    }

    /// Shrink `r` on the cheapest side until no occlusion overlaps it.
    static func clear(_ r: CGRect, of occlusions: [CGRect]) -> CGRect {
        var r = r
        for o in occlusions where r.intersects(o) {
            let options = [
                CGRect(x: r.minX, y: o.maxY, width: r.width, height: r.maxY - o.maxY),
                CGRect(x: r.minX, y: r.minY, width: r.width, height: o.minY - r.minY),
                CGRect(x: o.maxX, y: r.minY, width: r.maxX - o.maxX, height: r.height),
                CGRect(x: r.minX, y: r.minY, width: o.minX - r.minX, height: r.height),
            ].filter { $0.width > 0 && $0.height > 0 }
            if let best = options.max(by: { $0.width * $0.height < $1.width * $1.height }) { r = best }
        }
        return r
    }

    private static func wheel(in r: CGRect, fill: Bool) -> VpodWheelGeometry {
        let fitR = max(0, min(r.width, r.height) / 2)
        let radius = fill ? fitR : min(maxRadius, fitR, max(minRadius, r.width * 0.40))
        // Sit slightly below centre in tall decks, nearer the thumb.
        let slack = max(0, r.height / 2 - radius)
        return VpodWheelGeometry(center: CGPoint(x: r.midX, y: r.midY + min(slack * 0.3, 24)), radius: radius)
    }

    private static func bar(top r: CGRect) -> (CGRect, CGRect) {
        let w = min(r.width, 420)
        return (CGRect(x: r.midX - w / 2, y: r.minY, width: w, height: barHeight),
                CGRect(x: r.minX, y: r.minY + barHeight + 12, width: r.width, height: max(0, r.height - barHeight - 12)))
    }

    /// Lay out inside `safe`. `fold` is the hinge band in the same
    /// coordinates, active or not, so folding does not move the controls.
    /// `fill` grows the wheel to the whole deck for full-surface mode.
    static func compute(safe: CGRect, fold: CGRect? = nil, occlusions: [CGRect] = [], fill: Bool = false) -> VpodLayout {
        let m: CGFloat = min(safe.width, safe.height) >= 600 ? 24 : 16
        func inset(_ r: CGRect) -> CGRect { clear(r, of: occlusions).insetBy(dx: m, dy: m * 0.75) }

        if let f = fold, safe.intersects(f) {
            let vertical = f.height > f.width
            let a = vertical ? CGRect(x: safe.minX, y: safe.minY, width: f.minX - safe.minX, height: safe.height)
                             : CGRect(x: safe.minX, y: safe.minY, width: safe.width, height: f.minY - safe.minY)
            let b = vertical ? CGRect(x: f.maxX, y: safe.minY, width: safe.maxX - f.maxX, height: safe.height)
                             : CGRect(x: safe.minX, y: f.maxY, width: safe.width, height: safe.maxY - f.maxY)
            if min(a.width, a.height, b.width, b.height) >= 2 * minRadius + 2 * m {
                let (tb, rest) = bar(top: inset(vertical ? b : a))
                let screenPane = vertical ? inset(a) : rest
                let deck = vertical ? rest : inset(b)
                return VpodLayout(arrangement: vertical ? .sideBySide : .stacked, screen: fit(screenPane.insetBy(dx: 8, dy: 8)),
                                  wheel: wheel(in: deck, fill: fill), toolbar: tb, deck: deck)
            }
        }

        let r = inset(safe)
        if r.width > r.height * 1.15 {
            let deckW = min(r.height, r.width * 0.42)
            let deckCol = CGRect(x: r.maxX - deckW, y: r.minY, width: deckW, height: r.height)
            let (tb, deck) = bar(top: deckCol)
            let pane = CGRect(x: r.minX, y: r.minY, width: r.width - deckW - m, height: r.height)
            let w = wheel(in: deck, fill: fill)
            if w.radius >= minRadius {
                return VpodLayout(arrangement: .sideBySide, screen: fit(pane.insetBy(dx: 8, dy: 8)), wheel: w, toolbar: tb, deck: deck)
            }
        } else {
            let (tb, rest) = bar(top: r)
            // Leave the wheel at least 40% of the height on short windows.
            let sw = min(rest.width - 16, rest.height * 0.52 * 4 / 3)
            let screen = CGRect(x: rest.midX - sw / 2, y: rest.minY + 8, width: sw, height: sw * 3 / 4)
            let deck = CGRect(x: rest.minX, y: screen.maxY + 24, width: rest.width, height: max(0, rest.maxY - screen.maxY - 24))
            let w = wheel(in: deck, fill: fill)
            if w.radius >= minRadius {
                return VpodLayout(arrangement: .stacked, screen: screen, wheel: w, toolbar: tb, deck: deck)
            }
        }
        let (tb, rest) = bar(top: r)
        return VpodLayout(arrangement: .screenOnly, screen: fit(rest), wheel: nil, toolbar: tb, deck: r)
    }
}
