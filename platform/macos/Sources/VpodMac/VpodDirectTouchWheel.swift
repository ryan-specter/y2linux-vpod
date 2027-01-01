// Direct-touch Click Wheel for macOS 27 touch displays and Sidecar iPads.
//
// AppKit delivers direct touches (NSTouch of type .direct) only to gesture
// recognizers: the responder touchesBegan/Moved/Ended/Cancelled methods are
// for indirect touches and Touch Bar only, and event monitors never see
// touches. The recognizer feeds the same gesture contract as the iOS and
// Android touch hosts: 3.75 degrees per raw ring count (360 degrees = 96 raw
// counts), exact 0..95 -> 0..119 wire @xx mapping, touch-down sends @xx, lift
// sends &, tap clicks on release (Select is the 250 ms '\n' click), a 0.5 s
// rest holds the button under the finger, a second finger holds each button
// under its finger, crossing the centre lifts and re-anchors.

import AppKit
import CoreGraphics

/// The five Click Wheel buttons, numbered like the iOS host's sectors.
enum VpodDirectWheelButton: Int, CaseIterable {
    case select, menu, next, play, previous

    /// Runner byte that holds this button down; the lowercase byte releases it.
    var down: UInt8 { Array("CMFPB".utf8)[rawValue] }
    var up: UInt8 { down + 32 }
    var name: String { ["Select", "Menu", "Next", "Play/Pause", "Previous"][rawValue] }

    /// One short click. Select uses '\n' because the guest ignores a Select
    /// press shorter than about 200 ms and the runner stretches '\n' to 250 ms.
    var click: [UInt8] { self == .select ? [VpodDirectKey.select, VpodDirectKey.release] : [down, up] }
}

/// Runner key bytes for the touch wheel (same wire protocol as the iOS host).
enum VpodDirectKey {
    static let touchLift: UInt8 = 0x26 // &
    static let select: UInt8 = 0x0a    // line feed, stretched to 250 ms by the runner
    static let release: UInt8 = 0x00

    /// Encodes a capacitive touch-wheel position (0..119 clockwise from 12
    /// o'clock) into the runner's 3-byte `@xx` protocol.
    static func touchPositionBytes(_ pos: Int) -> [UInt8] {
        var p = pos % 120
        if p < 0 { p += 120 }
        return Array(String(format: "@%02x", p & 0x7f).utf8)
    }
}

/// Circle of the on-screen wheel in flipped view coordinates (y grows downward).
struct VpodDirectWheelGeometry: Equatable {
    var center: CGPoint
    var radius: CGFloat
    /// Same 40:112 proportion as the iOS and macOS wheels.
    var centerRadius: CGFloat { radius * 40 / 112 }

    /// Select hit zone: a rectangle with 31:42.5 half extents at r=112, the
    /// same shape as the macOS trackpad host. Area 4 * 31 * 42.5 = 5270 vs the
    /// drawn 40 pt circle's 5026 (+4.8%): slightly taller so a finger aiming
    /// Select that lands low presses Select instead of Play/Pause, and narrower
    /// at the sides so sideways drift does not add accidental Select presses.
    /// The drawn center button stays the 40:112 circle.
    var selectHalfWidth: CGFloat { radius * 31 / 112 }
    var selectHalfHeight: CGFloat { radius * 42.5 / 112 }

    func distance(_ p: CGPoint) -> CGFloat { hypot(p.x - center.x, p.y - center.y) }

    func isSelect(_ p: CGPoint) -> Bool {
        abs(p.x - center.x) <= selectHalfWidth && abs(p.y - center.y) <= selectHalfHeight
    }

    /// Degrees clockwise from 12 o'clock, 0..<360.
    func angle(_ p: CGPoint) -> Double {
        let a = atan2(Double(p.x - center.x), Double(center.y - p.y)) * 180 / .pi
        return a < 0 ? a + 360 : a
    }

    /// Raw ring count 0...95 (3.75 degrees each, one 1 px wheel count).
    func raw96(_ p: CGPoint) -> Int { min(95, Int(angle(p) / 3.75)) }

    /// Exact 0..95 -> 0..119 bijection (5 pad units per 4 raw counts), so the
    /// runner's `(pos * 96) / 120` recovers every single count.
    static func wirePos(raw96: Int) -> Int {
        let r = ((raw96 % 96) + 96) % 96
        return ((r * 5 + 3) / 4) % 120
    }

    /// Button under `p`; points beyond the rim belong to their quadrant.
    func button(_ p: CGPoint) -> VpodDirectWheelButton {
        if isSelect(p) { return .select }
        return VpodDirectWheelButton(rawValue: 1 + Int((angle(p) + 45) / 90) % 4)!
    }

    func point(angle: Double, radius r: CGFloat) -> CGPoint {
        let a = angle * .pi / 180
        return CGPoint(x: center.x + CGFloat(sin(a)) * r, y: center.y - CGFloat(cos(a)) * r)
    }
}

/// Turns direct touches into runner key bytes. Coordinates use y growing
/// downward; `fixed` is the drawn wheel, `surface` an optional whole-view
/// area that maps every point onto that wheel (like Trackpad Wheel Mode).
final class VpodDirectTouchWheel {
    static let stepDegrees = 3.75
    /// A still finger becomes a held button after this long.
    static let holdDelay = 0.5
    static let slop: CGFloat = 10

    var send: ([UInt8]) -> Void = { _ in }
    /// The drawn wheel; nil disables ring input.
    var fixed: VpodDirectWheelGeometry?
    /// Area whose every point maps onto `fixed`; nil means the wheel only.
    var surface: CGRect?

    private enum Kind { case fixed, off }
    private var kind = Kind.fixed
    private var wheel = VpodDirectWheelGeometry(center: .zero, radius: 100)
    private var fingers: [Int: CGPoint] = [:]
    private var primary: Int?
    private var start = CGPoint.zero
    private var startTime = 0.0
    private var startButton = VpodDirectWheelButton.select
    private var moved = false
    private var ringDown = false
    private var lastAngle = 0.0
    private var accum = 0.0
    private var pad = 0
    private var raw96 = 0
    /// Button each finger holds, during a hold or a combo.
    private(set) var held: [Int: VpodDirectWheelButton] = [:]
    private var inCombo = false

    var isActive: Bool { !fingers.isEmpty }
    var heldButtons: Set<VpodDirectWheelButton> { Set(held.values) }
    /// Button under a resting finger that has not clicked or scrolled yet.
    var touchedButton: VpodDirectWheelButton? {
        guard let id = primary, let p = fingers[id], !moved, held.isEmpty, !inCombo,
              kind == .fixed else { return nil }
        return wheel.button(p)
    }
    /// Where the scrolling finger is, for the tracking cue.
    var finger: CGPoint? { primary.flatMap { fingers[$0] } }

    private func onFixed(_ p: CGPoint) -> Bool {
        guard let f = fixed else { return false }
        if let s = surface { return s.contains(p) }
        return f.distance(p) <= f.radius * 1.15 // thumbs overshoot the rim
    }

    /// Fingers landing together arrive in one call so that a combo never
    /// starts as a single touch.
    func began(_ touches: [(id: Int, at: CGPoint)], time: Double) {
        guard !touches.isEmpty else { return }
        if fingers.isEmpty {
            let first = touches[0]
            fingers[first.id] = first.at
            begin(first.id, first.at, time)
            for t in touches.dropFirst() { join(t.id, t.at) }
        } else {
            for t in touches { join(t.id, t.at) }
        }
    }

    private func begin(_ id: Int, _ p: CGPoint, _ time: Double) {
        primary = id
        start = p
        startTime = time
        moved = false
        accum = 0
        inCombo = false
        startButton = .select
        if onFixed(p), let f = fixed {
            kind = .fixed
            wheel = f
        } else {
            kind = .off
            return
        }
        startButton = wheel.button(p)
        lastAngle = wheel.angle(p)
        if startButton != .select { touchDown(ringPosition(p)) }
    }

    private func ringPosition(_ p: CGPoint) -> Int {
        raw96 = wheel.raw96(p)
        return VpodDirectWheelGeometry.wirePos(raw96: raw96)
    }

    /// A further finger turns the gesture into a combo holding every button
    /// under a finger. Fingers off the wheel are ignored.
    private func join(_ id: Int, _ p: CGPoint) {
        guard kind == .fixed, onFixed(p) else { return }
        var pressed: [VpodDirectWheelButton] = []
        if !inCombo {
            inCombo = true
            moved = true
            if let first = primary, let q = fingers[first], held[first] == nil {
                held[first] = wheel.button(q)
                pressed.append(held[first]!)
            }
        }
        fingers[id] = p
        let b = wheel.button(p)
        if !held.values.contains(b) { pressed.append(b) }
        held[id] = b
        if !pressed.isEmpty {
            send(pressed.sorted { $0.rawValue < $1.rawValue }.map(\.down))
        }
    }

    private func touchDown(_ pos: Int) {
        pad = pos
        ringDown = true
        accum = 0
        send(VpodDirectKey.touchPositionBytes(pos))
    }

    private func lift() {
        guard ringDown else { return }
        ringDown = false
        send([VpodDirectKey.touchLift])
    }

    private func detent(_ dir: Int) {
        raw96 = (raw96 + dir + 96) % 96
        pad = VpodDirectWheelGeometry.wirePos(raw96: raw96)
        send(VpodDirectKey.touchPositionBytes(pad))
    }

    /// Spend accumulated degrees as detents: one raw count per 3.75 degrees,
    /// at most six per event so a fast spin cannot flood the guest.
    private func spend() {
        var n = 0
        while abs(accum) >= Self.stepDegrees && n < 6 {
            let dir = accum > 0 ? 1 : -1
            accum -= Double(dir) * Self.stepDegrees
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
        guard id == primary, held.isEmpty, !inCombo else { return } // drift keeps a hold
        let travel = hypot(p.x - start.x, p.y - start.y)
        guard kind == .fixed else {
            if travel > Self.slop * 1.5 { moved = true }
            return
        }
        let a = wheel.angle(p)
        defer { lastAngle = a }
        if wheel.isSelect(p) {
            lift()
            accum = 0
            if travel > Self.slop * 2 { moved = true }
            return
        }
        guard ringDown else { touchDown(ringPosition(p)); return }
        let d = Self.wrap(a - lastAngle)
        if abs(d) < 90 { accum += d }
        if travel > Self.slop * 1.5 { moved = true }
        spend()
    }

    /// Promote a still touch to a held button once `holdDelay` has passed.
    func tick(time: Double) {
        guard let id = primary, !moved, held.isEmpty, !inCombo, time - startTime >= Self.holdDelay else { return }
        held[id] = startButton
        send([startButton.down])
    }

    func ended(_ id: Int, time: Double) {
        guard fingers.removeValue(forKey: id) != nil else { return }
        if let b = held.removeValue(forKey: id) {
            if !held.values.contains(b) { send([b.up]) }
        } else if id == primary && !moved && !inCombo {
            send(startButton.click)
        }
        if id == primary { primary = nil }
        if fingers.isEmpty { finish() }
    }

    /// Release everything without clicking: cancelled touches, lost focus,
    /// the hold switch or a stopped guest.
    func cancel() {
        let up = heldButtons.sorted { $0.rawValue < $1.rawValue }.map(\.up)
        if !up.isEmpty { send(up) }
        fingers = [:]
        held = [:]
        primary = nil
        finish()
    }

    private func finish() {
        lift()
        inCombo = false
        moved = false
    }
}

/// Gesture recognizer that receives direct touches from a touch display or a
/// Sidecar-connected iPad (iPadOS 27, macOS 27). Attach it to the view that
/// draws the iPod body. It never consumes mouse or indirect trackpad events.
final class VpodDirectTouchWheelRecognizer: NSGestureRecognizer {
    let wheel = VpodDirectTouchWheel()
    /// Called when fingers, holds or highlights change, so the view can redraw.
    var onUpdate: (() -> Void)?

    private var ids: [AnyHashable: Int] = [:]
    private var nextID = 0
    private var tickTimer: Timer?

    override init(target: Any?, action: Selector?) {
        super.init(target: target, action: action)
        allowedTouchTypes = [.direct]
    }

    required init?(coder: NSCoder) {
        super.init(coder: coder)
        allowedTouchTypes = [.direct]
    }

    deinit { tickTimer?.invalidate() }

    private func id(_ t: NSTouch) -> Int {
        if let key = t.identity as? AnyHashable {
            if let i = ids[key] { return i }
            nextID += 1
            ids[key] = nextID
            return nextID
        }
        nextID += 1
        return nextID
    }

    /// View coordinates flipped so y grows downward, as the wheel expects.
    private func point(_ t: NSTouch) -> CGPoint? {
        guard let v = view else { return nil }
        let p = t.location(in: v)
        return CGPoint(x: p.x, y: v.isFlipped ? p.y : v.bounds.height - p.y)
    }

    private func startTicking() {
        guard tickTimer == nil else { return }
        let timer = Timer(timeInterval: 1.0 / 60.0, repeats: true) { [weak self] _ in
            guard let self else { return }
            self.wheel.tick(time: ProcessInfo.processInfo.systemUptime)
            self.onUpdate?()
            if !self.wheel.isActive {
                self.tickTimer?.invalidate()
                self.tickTimer = nil
            }
        }
        RunLoop.main.add(timer, forMode: .common)
        tickTimer = timer
    }

    private func stopTicking() {
        tickTimer?.invalidate()
        tickTimer = nil
    }

    override func touchesBegan(with event: NSEvent) {
        super.touchesBegan(with: event)
        guard let v = view else { return }
        let list: [(id: Int, at: CGPoint)] = event.touches(matching: .began, in: v).compactMap { t in
            guard let p = point(t) else { return nil }
            return (id(t), p)
        }
        guard !list.isEmpty else { return }
        wheel.began(list, time: event.timestamp)
        startTicking()
        state = state == .possible ? .began : .changed
        onUpdate?()
    }

    override func touchesMoved(with event: NSEvent) {
        super.touchesMoved(with: event)
        guard let v = view else { return }
        let moving = event.touches(matching: .moved, in: v)
        guard !moving.isEmpty else { return }
        for t in moving {
            guard let p = point(t) else { continue }
            wheel.moved(id(t), to: p, time: event.timestamp)
        }
        state = wheel.isActive ? .changed : .ended
        if !wheel.isActive { stopTicking() }
        onUpdate?()
    }

    override func touchesEnded(with event: NSEvent) {
        super.touchesEnded(with: event)
        guard let v = view else { return }
        let lifted = event.touches(matching: .ended, in: v)
        guard !lifted.isEmpty else { return }
        for t in lifted {
            wheel.ended(id(t), time: event.timestamp)
            if let key = t.identity as? AnyHashable { ids[key] = nil }
        }
        if wheel.isActive {
            state = .changed
        } else {
            stopTicking()
            state = .ended
        }
        onUpdate?()
    }

    override func touchesCancelled(with event: NSEvent) {
        super.touchesCancelled(with: event)
        wheel.cancel()
        ids = [:]
        stopTicking()
        state = .cancelled
        onUpdate?()
    }

    override func reset() {
        super.reset()
        wheel.cancel()
        ids = [:]
        stopTicking()
        onUpdate?()
    }

    /// Release every held button without clicking and leave a terminal state:
    /// call from the host on the Hold switch, guest stop, focus loss or a
    /// layout change. The recognizer cannot stay active or it blocks others.
    func cancelGesture() {
        wheel.cancel()
        ids = [:]
        stopTicking()
        if state != .possible { state = .cancelled }
        onUpdate?()
    }
}

/// Whether any attached screen currently accepts touch (a touch MacBook Pro
/// display, or any display while a touch-capable Sidecar iPad is connected).
enum VpodDirectTouchSupport {
    static var isAvailable: Bool {
        if #available(macOS 27.0, *) {
            return NSScreen.screens.contains { $0.touchCapabilities.contains(.multiTouch) }
        }
        return false
    }
}
