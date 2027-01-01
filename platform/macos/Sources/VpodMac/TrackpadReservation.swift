// TrackpadReservation.swift: optional "Reserve the trackpad for vPod" mode.
//
// While active, an event tap swallows trackpad-generated events (indirect
// gesture touches, touch-subtype mouse moves/clicks/drags, and continuous
// trackpad scrolls while fingers are down) and routes them to the wheel, while
// real mouse events and keyboard input pass through to whichever app is
// focused. That lets vPod keep receiving trackpad input in the background
// while the mouse moves the cursor and other apps keep focus.
//
// An event tap receives nothing without Accessibility (AXIsProcessTrusted):
// verified on this Mac, an untrusted app's listen-only tap got zero events
// while a trusted one got them. Without Accessibility vPod falls back to the
// foreground-only local gesture monitor.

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

/// Swallows trackpad-generated pointer motion while a shared-cursor trackpad
/// capture is active. Normal Bluetooth/USB mouse movement passes through, so
/// an external mouse still moves the macOS cursor across every app. Unlike
/// CGAssociateMouseAndMouseCursorPosition(false) this is scoped to the
/// trackpad's touch-subtype events and never freezes the mouse.
final class TrackpadCursorShield {
    private var tap: CFMachPort?
    private var runLoop: CFRunLoop?
    private var thread: Thread?
    private var running = false

    /// Pure rule: true when an event is trackpad-originated pointer motion.
    static func shouldSwallow(type: CGEventType, subtype: Int64) -> Bool {
        switch type {
        case .mouseMoved, .leftMouseDragged, .rightMouseDragged, .otherMouseDragged:
            return subtype == Int64(NSEvent.EventSubtype.touch.rawValue)
        default:
            return false
        }
    }

    private static var eventMask: CGEventMask {
        let types: [CGEventType] = [.mouseMoved, .leftMouseDragged, .rightMouseDragged, .otherMouseDragged]
        var mask = CGEventMask(0)
        for type in types { mask |= CGEventMask(1) << CGEventMask(type.rawValue) }
        return mask
    }

    /// Install the tap and start its run loop thread. Returns false when macOS
    /// refuses the tap (no Accessibility permission).
    func start() -> Bool {
        guard !running else { return true }
        let mask = Self.eventMask
        let refcon = Unmanaged.passUnretained(self).toOpaque()
        let created = CGEvent.tapCreate(tap: .cgSessionEventTap, place: .headInsertEventTap,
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
        thread.name = "org.vpod.trackpad-cursor-shield"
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
        let shield = Unmanaged<TrackpadCursorShield>.fromOpaque(refcon).takeUnretainedValue()
        return shield.handle(type: type, event: event)
    }

    private func handle(type: CGEventType, event: CGEvent) -> Unmanaged<CGEvent>? {
        let pass = Unmanaged.passUnretained(event)
        if type == .tapDisabledByTimeout || type == .tapDisabledByUserInput {
            if let tap { CGEvent.tapEnable(tap: tap, enable: true) }
            return pass
        }
        let subtype = event.getIntegerValueField(.mouseEventSubtype)
        return Self.shouldSwallow(type: type, subtype: subtype) ? nil : pass
    }
}
