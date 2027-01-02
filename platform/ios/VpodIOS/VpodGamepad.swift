// Game controller bridge (MFi / Xbox / PlayStation / 8BitDo via GameController)
// for the iOS host. Pure button/stick-to-key-byte mapping compiles on every
// platform so model tests exercise it without a physical controller.

import Foundation
#if canImport(GameController) && os(iOS)
import GameController
#endif

public enum VpodGamepadButton: Equatable {
    case a          // Select
    case b          // Menu
    case x          // Play/Pause
    case y          // Play/Pause
    case dpadUp     // Menu
    case dpadDown   // Play/Pause
    case dpadLeft   // Previous
    case dpadRight  // Next
    case leftShoulder   // Wheel CCW
    case rightShoulder  // Wheel CW
    case menu       // Host Controls / Pause
    case leftTrigger    // Gaming Extras rewind
}

public struct VpodGamepadMapper {
    public private(set) var wheelAccum: Float = 0

    public init() {}

    public func keyBytes(for button: VpodGamepadButton, pressed: Bool) -> [UInt8] {
        switch button {
        case .a: return [pressed ? UInt8(ascii: "C") : UInt8(ascii: "c")]
        case .b, .dpadUp: return [pressed ? UInt8(ascii: "M") : UInt8(ascii: "m")]
        case .x, .y, .dpadDown: return [pressed ? UInt8(ascii: "P") : UInt8(ascii: "p")]
        case .dpadLeft: return [pressed ? UInt8(ascii: "B") : UInt8(ascii: "b")]
        case .dpadRight: return [pressed ? UInt8(ascii: "F") : UInt8(ascii: "f")]
        case .leftShoulder: return pressed ? [UInt8(ascii: "q")] : []
        case .rightShoulder: return pressed ? [UInt8(ascii: "e")] : []
        case .menu, .leftTrigger: return []
        }
    }

    /// Accumulates right-thumbstick horizontal input into wheel detent bytes.
    public mutating func stickWheelBytes(x: Float, dt: Float) -> [UInt8] {
        let deadzone: Float = 0.28
        if abs(x) < deadzone {
            wheelAccum = 0
            return []
        }
        let rate: Float = x * 18.0 * max(0.0, min(dt, 0.1))
        wheelAccum += rate
        var out: [UInt8] = []
        while wheelAccum >= 1.0 {
            out.append(UInt8(ascii: "e"))
            wheelAccum -= 1.0
        }
        while wheelAccum <= -1.0 {
            out.append(UInt8(ascii: "q"))
            wheelAccum += 1.0
        }
        return out
    }
}

#if canImport(GameController) && os(iOS)
public final class VpodGamepadBridge {
    private var mapper = VpodGamepadMapper()
    private var observers: [NSObjectProtocol] = []
    private var timer: Timer?
    private let onKeys: ([UInt8]) -> Void
    private let onMenu: () -> Void
    private let onRewind: () -> Void

    public init(onKeys: @escaping ([UInt8]) -> Void,
                onMenu: @escaping () -> Void,
                onRewind: @escaping () -> Void) {
        self.onKeys = onKeys
        self.onMenu = onMenu
        self.onRewind = onRewind
    }

    public func start() {
        stop()
        let nc = NotificationCenter.default
        observers.append(nc.addObserver(forName: .GCControllerDidConnect, object: nil, queue: .main) { [weak self] n in
            if let c = n.object as? GCController { self?.attach(c) }
        })
        for c in GCController.controllers() { attach(c) }
        timer = Timer.scheduledTimer(withTimeInterval: 1.0 / 30.0, repeats: true) { [weak self] _ in
            guard let self else { return }
            for c in GCController.controllers() {
                guard let pad = c.extendedGamepad else { continue }
                let bytes = self.mapper.stickWheelBytes(x: pad.rightThumbstick.xAxis.value, dt: 1.0 / 30.0)
                if !bytes.isEmpty { self.onKeys(bytes) }
            }
        }
    }

    public func stop() {
        timer?.invalidate()
        timer = nil
        for o in observers { NotificationCenter.default.removeObserver(o) }
        observers.removeAll()
    }

    private func attach(_ c: GCController) {
        guard let pad = c.extendedGamepad else { return }
        func bind(_ input: GCControllerButtonInput?, _ button: VpodGamepadButton) {
            input?.pressedChangedHandler = { [weak self] _, _, pressed in
                guard let self else { return }
                let bytes = self.mapper.keyBytes(for: button, pressed: pressed)
                if !bytes.isEmpty { DispatchQueue.main.async { self.onKeys(bytes) } }
            }
        }
        bind(pad.buttonA, .a)
        bind(pad.buttonB, .b)
        bind(pad.buttonX, .x)
        bind(pad.buttonY, .y)
        bind(pad.dpad.up, .dpadUp)
        bind(pad.dpad.down, .dpadDown)
        bind(pad.dpad.left, .dpadLeft)
        bind(pad.dpad.right, .dpadRight)
        bind(pad.leftShoulder, .leftShoulder)
        bind(pad.rightShoulder, .rightShoulder)
        pad.buttonMenu.pressedChangedHandler = { [weak self] _, _, pressed in
            if pressed { DispatchQueue.main.async { self?.onMenu() } }
        }
        pad.leftTrigger.pressedChangedHandler = { [weak self] _, _, pressed in
            if pressed { DispatchQueue.main.async { self?.onRewind() } }
        }
    }

    deinit { stop() }
}
#endif
