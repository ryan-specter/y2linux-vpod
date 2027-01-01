// TapticClicker.swift: the trackpad's click feedback for the guest's piezo
// clicker. Haptics fire only when the runner reports a guest piezo pulse
// (FRAMEOUT_EVENT_CLICK), never for host-invented presses. On a Force Touch
// trackpad the click can carry the piezo's own pitch as sound through the
// trackpad driver's tone actuation (resolved at run time; not used in the
// App Store build), with NSHapticFeedbackManager as the fallback when the
// motor tones are unavailable.

import Cocoa
import Darwin

/// One tone-shaped click for the trackpad motor.
struct TapticActuation: Equatable {
    let hz: Double
    let durationMs: Double
    let level: Float
}

final class TapticClicker {
    /// Stock Classic piezo pitch when the runner does not know it (hz 0).
    static let defaultHz: Double = 1250
    /// A piezo click rings for a few milliseconds; longer tones are capped.
    static let clickMs: Double = 6
    static let maxToneMs: Double = 150

    private typealias ActuatorCreate = @convention(c) (UInt64) -> Unmanaged<CFTypeRef>?
    private typealias ActuatorOpen = @convention(c) (CFTypeRef) -> Int32
    private typealias ActuatorClose = @convention(c) (CFTypeRef) -> Int32
    private typealias ActuationCreate = @convention(c) (CFDictionary, Int32) -> UnsafeMutableRawPointer?
    private typealias ActuationPlay = @convention(c) (UnsafeMutableRawPointer, UnsafeMutableRawPointer, UInt32, Float, Float) -> Int32

    private var actuator: CFTypeRef?
    private var createFn: ActuationCreate?
    private var playFn: ActuationPlay?
    private var closeFn: ActuatorClose?
    private var openTried = false

    /// Off for the App Store build (private framework) and via VPOD_TAPTIC_TONES=0.
    var motorTonesEnabled: Bool
    /// True when the tone path resolved and the actuator opened.
    private(set) var motorTonesAvailable = false
    /// Why the tone path is off or failed, for logs and evidence.
    private(set) var motorTonesNote: String = "not probed"

    /// Test seams: when set, the click is reported here instead of driving the motor.
    var actuationSink: ((TapticActuation) -> Void)?
    var fallbackSink: ((NSHapticFeedbackManager.FeedbackPattern) -> Void)?

    init() {
        #if VPOD_STORE_BUILD
        motorTonesEnabled = false
        #else
        motorTonesEnabled = ProcessInfo.processInfo.environment["VPOD_TAPTIC_TONES"] != "0"
        #endif
    }

    deinit {
        if let actuator, let closeFn { _ = closeFn(actuator) }
    }

    /// The tone for a guest piezo event: pitch Hz << 16 | duration ms.
    /// Duration 0 or under 20 ms is one short click; 20 ms or more is a tone
    /// (stock alert tones), capped near 150 ms.
    static func actuation(hz: Int, durMs: Int) -> TapticActuation {
        let pitch = hz > 0 ? Double(hz) : defaultHz
        let clamped = min(max(pitch, 80), 4000)
        if durMs >= 20 {
            return TapticActuation(hz: clamped, durationMs: min(Double(durMs), maxToneMs), level: 0.5)
        }
        return TapticActuation(hz: clamped, durationMs: clickMs, level: 0.8)
    }

    /// Public haptic pattern fallback (also the legacy-runner mapping).
    static func pattern(hz: Int, durMs: Int) -> NSHapticFeedbackManager.FeedbackPattern {
        if hz == 0 && durMs >= 20 { return .alignment }
        if durMs >= 20 { return .levelChange }
        if hz > 0 && hz < 400 { return .generic }
        return .alignment
    }

    /// One guest piezo pulse.
    func click(hz: Int, durMs: Int) {
        let act = Self.actuation(hz: hz, durMs: durMs)
        if let sink = actuationSink { sink(act); return }
        if play(act) { return }
        let pat = Self.pattern(hz: hz, durMs: durMs)
        if let sink = fallbackSink { sink(pat); return }
        NSHapticFeedbackManager.defaultPerformer.perform(pat, performanceTime: .now)
    }

    /// Resolve the trackpad driver and open its actuator once.
    @discardableResult
    func openMotor() -> Bool {
        if openTried { return motorTonesAvailable }
        openTried = true
        guard motorTonesEnabled else {
            motorTonesNote = "off (App Store build or VPOD_TAPTIC_TONES=0)"
            return false
        }
        guard let lib = dlopen("/System/Library/PrivateFrameworks/MultitouchSupport.framework/MultitouchSupport", RTLD_NOW) else {
            motorTonesNote = "trackpad driver not loadable"
            return false
        }
        func sym<T>(_ name: String, _ type: T.Type) -> T? {
            guard let p = dlsym(lib, name) else { return nil }
            return unsafeBitCast(p, to: T.self)
        }
        typealias CreateList = @convention(c) () -> Unmanaged<CFArray>?
        typealias GetID = @convention(c) (UnsafeMutableRawPointer, UnsafeMutablePointer<UInt64>) -> Int32
        typealias IsBuiltIn = @convention(c) (UnsafeMutableRawPointer) -> Bool
        guard let createList = sym("MTDeviceCreateList", CreateList.self),
              let getID = sym("MTDeviceGetDeviceID", GetID.self),
              let isBuiltIn = sym("MTDeviceIsBuiltIn", IsBuiltIn.self),
              let actuatorCreate = sym("MTActuatorCreateFromDeviceID", ActuatorCreate.self),
              let actuatorOpen = sym("MTActuatorOpen", ActuatorOpen.self),
              let actuationCreate = sym("MTActuationCreateFromDictionary", ActuationCreate.self),
              let actuationPlay = sym("MTActuationActuate", ActuationPlay.self) else {
            motorTonesNote = "trackpad tone functions unavailable"
            return false
        }
        guard let list = createList()?.takeRetainedValue(), CFArrayGetCount(list) > 0 else {
            motorTonesNote = "no trackpad found"
            return false
        }
        var ids: [(id: UInt64, builtIn: Bool)] = []
        for i in 0..<CFArrayGetCount(list) {
            guard let raw = CFArrayGetValueAtIndex(list, i) else { continue }
            let dev = UnsafeMutableRawPointer(mutating: raw)
            var id: UInt64 = 0
            if getID(dev, &id) == 0 { ids.append((id, isBuiltIn(dev))) }
        }
        for d in ids.sorted(by: { $0.builtIn && !$1.builtIn }) {
            guard let ref = actuatorCreate(d.id)?.takeRetainedValue() else { continue }
            if actuatorOpen(ref) == 0 {
                actuator = ref
                createFn = actuationCreate
                playFn = actuationPlay
                closeFn = sym("MTActuatorClose", ActuatorClose.self)
                motorTonesAvailable = true
                motorTonesNote = "actuator open (device \(d.id))"
                return true
            }
        }
        motorTonesNote = "actuator open failed"
        return false
    }

    /// Play one tone through the motor; false when the tone path is unavailable.
    private func play(_ act: TapticActuation) -> Bool {
        guard openMotor(), let create = createFn, let playFn, let actuator else { return false }
        let shape: [String: Any] = [
            "BaseWaveform": ["Type": "Gaussian", "Amplitude": 0.0, "DurationMS": act.durationMs],
            "Tones": [["Type": "Sine", "Amplitude": 1.0, "DurationMS": act.durationMs,
                       "DelayMS": 0.0, "FrequencykHz": act.hz / 1000.0]],
        ]
        guard let actPtr = create(shape as CFDictionary, 0) else {
            motorTonesNote = "actuation create failed"
            return false
        }
        let motor = Unmanaged.passUnretained(actuator).toOpaque()
        let rc = playFn(actPtr, motor, 0, act.level, 0)
        Unmanaged<AnyObject>.fromOpaque(actPtr).release()
        if rc != 0 {
            motorTonesNote = "actuation play rc \(rc)"
            return false
        }
        return true
    }

    /// Evidence probe: resolves the trackpad driver and tries one stock click tone.
    func probe() -> String {
        let ok = openMotor()
        var played = "not attempted"
        if ok, let create = createFn, let playFn, let actuator {
            let act = Self.actuation(hz: Int(Self.defaultHz), durMs: 0)
            let shape: [String: Any] = [
                "BaseWaveform": ["Type": "Gaussian", "Amplitude": 0.0, "DurationMS": act.durationMs],
                "Tones": [["Type": "Sine", "Amplitude": 1.0, "DurationMS": act.durationMs,
                           "DelayMS": 0.0, "FrequencykHz": act.hz / 1000.0]],
            ]
            if let actPtr = create(shape as CFDictionary, 0) {
                let rc = playFn(actPtr, Unmanaged.passUnretained(actuator).toOpaque(), 0, act.level, 0)
                Unmanaged<AnyObject>.fromOpaque(actPtr).release()
                played = "play rc \(rc)"
            } else {
                played = "create failed"
            }
        }
        return "taptic: tones=\(motorTonesEnabled) available=\(ok) note=\(motorTonesNote) \(played)"
    }
}
