// Taptic Engine feedback. Core Haptics plays guest clicker transients and
// tones shaped by the piezo pitch and duration; UIImpactFeedbackGenerator is
// the fallback when the engine cannot start.

#if canImport(UIKit) && os(iOS)
import UIKit
import CoreHaptics

final class VpodHaptics {
    var enabled = true
    /// Guest clicker state (`FRAMEOUT_EVENT_CLICKER`, IPE1 kind 8). While Off
    /// no guest pulse plays; host-only controls keep their own feedback.
    var clickerOn = true
    private var engine: CHHapticEngine?
    private var players: [VpodHaptic: CHHapticPatternPlayer] = [:]
    private let impact = UIImpactFeedbackGenerator(style: .rigid)
    private var lastGuest = 0.0
    private var lastHost = 0.0

    /// (intensity, sharpness) of the host-only control transient, 0...1.
    private static let shapes: [VpodHaptic: (Float, Float)] = [
        .click: (0.85, 0.55),
    ]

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
    }

    func suspend() {
        players = [:]
        engine?.stop(completionHandler: nil)
    }

    /// Feedback for host-only controls (the Hold switch, host menus), never
    /// for wheel buttons: those are felt only through guest piezo pulses.
    func play(_ kind: VpodHaptic) {
        guard enabled else { return }
        let now = CACurrentMediaTime()
        if now - lastHost < 0.050 { return }
        lastHost = now
        if let p = players[kind], (try? p.start(atTime: CHHapticTimeImmediate)) != nil { return }
        impact.impactOccurred()
    }

    /// Haptic feedback strictly driven by the guest's piezo `FRAMEOUT_EVENT_CLICK`
    /// payload (`hz << 16 | durMs`): one actuation per pulse, press and release
    /// edges included. Pulses closer than 20 ms are merged; there is no host
    /// suppression window and nothing plays while the guest clicker is Off.
    func guestClick(_ value: UInt32) {
        guard enabled, clickerOn else { return }
        let now = CACurrentMediaTime()
        if now - lastGuest < 0.020 { return }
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
