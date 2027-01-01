// Taptic Engine feedback. Core Haptics plays guest clicker transients and
// tones shaped by the piezo pitch and duration; UIImpactFeedbackGenerator is
// the fallback when the engine cannot start.

#if canImport(UIKit) && os(iOS)
import UIKit
import CoreHaptics

final class VpodHaptics {
    var enabled = true
    private var engine: CHHapticEngine?
    private var players: [VpodHaptic: CHHapticPatternPlayer] = [:]
    private let impact = UIImpactFeedbackGenerator(style: .rigid)
    private let softImpact = UIImpactFeedbackGenerator(style: .soft)
    private var lastGuest = 0.0
    private var lastHost = 0.0
    private var lastButton = 0.0

    /// (intensity, sharpness) of the host-only transients, 0...1. Each wheel
    /// button gets its own press and release: the press is firm (Select
    /// heaviest), the release lighter.
    private static let shapes: [VpodHaptic: (Float, Float)] = {
        var s: [VpodHaptic: (Float, Float)] = [.click: (0.85, 0.55)]
        for b in VpodWheelButton.allCases {
            s[.press(b)] = b == .select ? (0.95, 0.50) : (0.82, 0.58)
            s[.release(b)] = (0.42, 0.82)
        }
        return s
    }()

    init() {
        guard CHHapticEngine.capabilitiesForHardware().supportsHaptics,
              let e = try? CHHapticEngine() else { return }
        e.playsHapticsOnly = true
        // Players die with the engine, so it runs while the app is active and
        // `suspend` stops it.
        e.resetHandler = { [weak self] in DispatchQueue.main.async { self?.prepareEngine() } }
        e.stoppedHandler = { [weak self] _ in DispatchQueue.main.async { self?.players = [:] } }
        engine = e
        prepareEngine()
    }

    private func prepareEngine() {
        guard let e = engine else { return }
        players = [:]
        guard (try? e.start()) != nil else { return }
        for (kind, s) in Self.shapes {
            let ev = CHHapticEvent(eventType: .hapticTransient, parameters: [
                CHHapticEventParameter(parameterID: .hapticIntensity, value: s.0),
                CHHapticEventParameter(parameterID: .hapticSharpness, value: s.1),
            ], relativeTime: 0)
            if let pattern = try? CHHapticPattern(events: [ev], parameters: []) {
                players[kind] = try? e.makePlayer(with: pattern)
            }
        }
    }

    /// Wake the engine when a finger lands so the first tick is not late.
    func prepare() {
        guard enabled else { return }
        if players.isEmpty { prepareEngine() }
        impact.prepare()
        softImpact.prepare()
    }

    func suspend() {
        players = [:]
        engine?.stop(completionHandler: nil)
    }

    /// Feedback for host controls: the Hold switch and host menus (`.click`),
    /// and each Force Touch button's press and release. Press/release pairs
    /// are not throttled against each other, so a roll across two buttons
    /// plays its release and its press.
    func play(_ kind: VpodHaptic) {
        guard enabled else { return }
        let now = CACurrentMediaTime()
        if case .click = kind {
            if now - lastHost < 0.050 { return }
            lastHost = now
        } else {
            lastButton = now
        }
        if let p = players[kind], (try? p.start(atTime: CHHapticTimeImmediate)) != nil { return }
        switch kind {
        case .click: impact.impactOccurred()
        case .press: impact.impactOccurred(intensity: 1.0)
        case .release: softImpact.impactOccurred(intensity: 0.7)
        }
    }

    /// Haptic feedback strictly driven by the guest's piezo `FRAMEOUT_EVENT_CLICK`
    /// payload (`hz << 16 | durMs`). Events closer than 20 ms are merged, and a
    /// guest click right after a host button press/release is skipped so the
    /// pressure click is not felt twice.
    func guestClick(_ value: UInt32) {
        guard enabled else { return }
        let now = CACurrentMediaTime()
        if now - lastGuest < 0.020 || now - lastButton < 0.080 { return }
        lastGuest = now
        let spec = VpodPiezoHapticSpec.decode(value)
        if let e = engine {
            if players.isEmpty { prepareEngine() }
            let type: CHHapticEvent.EventType = spec.continuousSeconds > 0 ? .hapticContinuous : .hapticTransient
            let intensity: Float = spec.continuousSeconds > 0 ? 0.75 : 0.55
            let ev = CHHapticEvent(eventType: type, parameters: [
                CHHapticEventParameter(parameterID: .hapticIntensity, value: intensity),
                CHHapticEventParameter(parameterID: .hapticSharpness, value: spec.sharpness),
            ], relativeTime: 0, duration: spec.continuousSeconds)
            if let pattern = try? CHHapticPattern(events: [ev], parameters: []),
               let player = try? e.makePlayer(with: pattern),
               (try? player.start(atTime: CHHapticTimeImmediate)) != nil {
                return
            }
        }
        impact.impactOccurred()
    }
}
#endif
