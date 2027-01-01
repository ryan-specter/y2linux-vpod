// TrackpadReservation.swift: the "trackpad lock" event tap for Trackpad Wheel
// Mode.
//
// With Accessibility granted, an active event tap swallows trackpad-generated
// events (indirect-touch gesture events, touch-subtype mouse moves/clicks/
// drags, and continuous trackpad scrolls while fingers are down) and routes
// them to the wheel, while real Bluetooth/USB mouse events and keyboard input
// pass through to whichever app is focused. The trackpad therefore drives only
// the guest wheel and never moves the cursor, while the mouse keeps control of
// the cursor across macOS and its apps (and the capture survives focus loss).
//
// Without Accessibility an event tap receives nothing (verified on this Mac:
// an untrusted listen-only tap got zero events while a trusted one got them),
// so vPod falls back to exclusive capture: the pointer is warped to the wheel
// and disassociated/hidden, so trackpad input still cannot move the cursor.
// Real trackpad events measured on macOS 27.2: mouseMoved/dragged and clicks
// carry NSEventSubtypeTouch (3), scrolls are continuous with subtype 0.

import Cocoa
import ApplicationServices
import CoreGraphics
import os

/// What the reservation tap does with one event.
enum ReservedEventDecision: Equatable {
    case pass
    case swallow
    case swallowAndForward
}

class TrackpadReservation {
    /// Gesture (indirect touch) event from the tap; delivered on the main thread.
    var onGesture: ((NSEvent) -> Void)?
    /// Trackpad-generated mouse event (subtype touch) from the tap; main thread.
    var onTrackpadMouse: ((NSEvent) -> Void)?
    /// Esc pressed anywhere; main thread.
    var onEscape: (() -> Void)?
    /// A real (Bluetooth/USB) mouse pointer event passed through the tap;
    /// main thread. Lets the lock show the cursor while the mouse is in use.
    var onRealMouseMove: (() -> Void)?

    private var tap: CFMachPort?
    private var runLoop: CFRunLoop?
    private var thread: Thread?
    private let fingersLock = OSAllocatedUnfairLock(initialState: false)
    private var running = false

    /// Accessibility trust, required for an active event tap.
    static var isTrusted: Bool { AXIsProcessTrusted() }

    /// Ask macOS to show the Accessibility prompt for vPod (System Settings >
    /// Privacy & Security > Accessibility). Returns the current trust state.
    @discardableResult
    static func requestTrust() -> Bool {
        let key = kAXTrustedCheckOptionPrompt.takeUnretainedValue() as String
        return AXIsProcessTrustedWithOptions([key: true] as CFDictionary)
    }

    /// True while trackpad fingers are down, read by the tap thread to decide
    /// whether a continuous scroll belongs to the reserved trackpad.
    var fingersDown: Bool {
        get { fingersLock.withLock { $0 } }
        set { fingersLock.withLock { $0 = newValue } }
    }

    /// Pure swallow/pass rule for one event, unit-tested.
    static func decision(type: CGEventType, subtype: Int64, continuousScroll: Bool,
                         fingersDown: Bool, isEscape: Bool) -> ReservedEventDecision {
        if type == .tapDisabledByTimeout || type == .tapDisabledByUserInput { return .pass }
        if type.rawValue == NSEvent.EventType.gesture.rawValue { return .swallowAndForward }
        switch type {
        case .leftMouseDown, .leftMouseUp, .leftMouseDragged,
             .rightMouseDown, .rightMouseUp, .rightMouseDragged,
             .otherMouseDown, .otherMouseUp, .otherMouseDragged,
             .mouseMoved:
            let touch = subtype == Int64(NSEvent.EventSubtype.touch.rawValue)
            return touch ? .swallowAndForward : .pass
        case .scrollWheel:
            return continuousScroll && fingersDown ? .swallow : .pass
        case .keyDown:
            return isEscape ? .swallowAndForward : .pass
        default:
            return .pass
        }
    }

    /// True for a real (Bluetooth/USB) mouse pointer event passing the tap.
    /// Trackpad-generated events carry NSEventSubtypeTouch (3); real mouse
    /// events carry 0.
    static func isRealMouseEvent(type: CGEventType, subtype: Int64) -> Bool {
        guard subtype != Int64(NSEvent.EventSubtype.touch.rawValue) else { return false }
        switch type {
        case .mouseMoved, .leftMouseDragged, .rightMouseDragged, .otherMouseDragged,
             .leftMouseDown, .leftMouseUp, .rightMouseDown, .rightMouseUp,
             .otherMouseDown, .otherMouseUp:
            return true
        default:
            return false
        }
    }

    private static var eventMask: CGEventMask {
        let types: [CGEventType] = [
            .leftMouseDown, .leftMouseUp, .leftMouseDragged,
            .rightMouseDown, .rightMouseUp, .rightMouseDragged,
            .otherMouseDown, .otherMouseUp, .otherMouseDragged,
            .mouseMoved, .scrollWheel, .keyDown,
        ]
        var mask = CGEventMask(1) << CGEventMask(NSEvent.EventType.gesture.rawValue)
        for type in types { mask |= CGEventMask(1) << CGEventMask(type.rawValue) }
        return mask
    }

    /// Install the tap and start its run loop thread. Returns false when macOS
    /// refuses the tap (no Accessibility permission).
    func start() -> Bool {
        guard !running else { return true }
        let mask = Self.eventMask
        let refcon = Unmanaged.passUnretained(self).toOpaque()
        let created = CGEvent.tapCreate(tap: .cghidEventTap, place: .headInsertEventTap,
                                        options: .defaultTap, eventsOfInterest: mask,
                                        callback: Self.tapCallback, userInfo: refcon)
            ?? CGEvent.tapCreate(tap: .cgSessionEventTap, place: .headInsertEventTap,
                                 options: .defaultTap, eventsOfInterest: mask,
                                 callback: Self.tapCallback, userInfo: refcon)
        guard let tap = created,
              let source = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, tap, 0) else { return false }
        self.tap = tap
        let ready = DispatchSemaphore(value: 0)
        let thread = Thread { [weak self] in
            guard let self else { return }
            let rl = CFRunLoopGetCurrent()
            self.runLoop = rl
            CFRunLoopAddSource(rl, source, .commonModes)
            CGEvent.tapEnable(tap: tap, enable: true)
            ready.signal()
            CFRunLoopRun()
            withExtendedLifetime(self) {}
        }
        thread.name = "org.vpod.trackpad-reservation"
        thread.qualityOfService = .userInteractive
        self.thread = thread
        thread.start()
        _ = ready.wait(timeout: .now() + 1.0)
        running = true
        return true
    }

    func stop() {
        guard running || tap != nil else { return }
        running = false
        if let tap {
            CGEvent.tapEnable(tap: tap, enable: false)
            CFMachPortInvalidate(tap)
        }
        if let runLoop {
            CFRunLoopStop(runLoop)
            CFRunLoopWakeUp(runLoop)
        }
        tap = nil
        runLoop = nil
        thread = nil
    }

    private static let tapCallback: CGEventTapCallBack = { _, type, event, refcon in
        guard let refcon else { return Unmanaged.passUnretained(event) }
        let reservation = Unmanaged<TrackpadReservation>.fromOpaque(refcon).takeUnretainedValue()
        return reservation.handle(type: type, event: event)
    }

    private func handle(type: CGEventType, event: CGEvent) -> Unmanaged<CGEvent>? {
        let pass = Unmanaged.passUnretained(event)
        if type == .tapDisabledByTimeout || type == .tapDisabledByUserInput {
            if let tap { CGEvent.tapEnable(tap: tap, enable: true) }
            return pass
        }
        let subtype = event.getIntegerValueField(.mouseEventSubtype)
        let continuous = type == .scrollWheel && event.getIntegerValueField(.scrollWheelEventIsContinuous) != 0
        let isEscape = type == .keyDown && event.getIntegerValueField(.keyboardEventKeycode) == 53
        let decision = Self.decision(type: type, subtype: subtype, continuousScroll: continuous,
                                     fingersDown: fingersDown, isEscape: isEscape)
        switch decision {
        case .pass:
            if Self.isRealMouseEvent(type: type, subtype: subtype) {
                DispatchQueue.main.async { [weak self] in self?.onRealMouseMove?() }
            }
            return pass
        case .swallow:
            return nil
        case .swallowAndForward:
            // Trackpad pointer motion is swallowed here; nothing in vPod
            // needs a forwarded copy, and not forwarding keeps the cursor
            // pinned while the fingers drive the wheel.
            if type == .mouseMoved { return nil }
            forward(type: type, event: event)
            return nil
        }
    }

    private func forward(type: CGEventType, event: CGEvent) {
        let retained = Unmanaged.passRetained(event)
        DispatchQueue.main.async { [weak self] in
            let cg = retained.takeRetainedValue()
            guard let self else { return }
            if type == .keyDown {
                self.onEscape?()
                return
            }
            guard let ns = NSEvent(cgEvent: cg) else { return }
            if type.rawValue == NSEvent.EventType.gesture.rawValue {
                self.onGesture?(ns)
            } else {
                self.onTrackpadMouse?(ns)
            }
        }
    }
}
