// Shared vPod input model for the iOS host.
//
// This file has no UIKit dependency so it can be type-checked on macOS before
// an iOS SDK is available. It emits the same key-byte contract as the player.

import Foundation

public enum VpodKeyByte {
    public static let wheelDown: UInt8 = 0x65      // e
    public static let wheelUp: UInt8 = 0x71        // q
    public static let select: UInt8 = 0x0a         // line feed
    public static let release: UInt8 = 0x00
    public static let menuDown: UInt8 = 0x4d       // M
    public static let menuUp: UInt8 = 0x6d         // m
    public static let leftDown: UInt8 = 0x42       // B
    public static let leftUp: UInt8 = 0x62         // b
    public static let rightDown: UInt8 = 0x46      // F
    public static let rightUp: UInt8 = 0x66        // f
    public static let playDown: UInt8 = 0x50       // P
    public static let playUp: UInt8 = 0x70         // p
    public static let volumeUpDown: UInt8 = 0x56   // V
    public static let volumeUpUp: UInt8 = 0x76      // v
    public static let volumeDownDown: UInt8 = 0x4e // N
    public static let volumeDownUp: UInt8 = 0x6e    // n
}

/// Turns circular finger movement in degrees (positive = clockwise) into wheel
/// detents. One detent is emitted per STEP_DEG degrees, matching the touch
/// hosts. Works from any point around the panel centre, so a square phone does
/// not need a drawn wheel.
public final class VpodWheelGesture {
    public let stepDegrees: Double
    private var accumulator: Double = 0

    public init(stepDegrees: Double = 22.0) {
        self.stepDegrees = stepDegrees
    }

    public func reset() {
        accumulator = 0
    }

    public func add(deltaDegrees: Double) -> [UInt8] {
        // Shortest signed delta, in case a caller crosses the -180/180 seam.
        var d = deltaDegrees.truncatingRemainder(dividingBy: 360)
        if d > 180 { d -= 360 }
        if d < -180 { d += 360 }
        accumulator += d
        var bytes: [UInt8] = []
        while abs(accumulator) >= stepDegrees {
            let direction = accumulator > 0 ? 1.0 : -1.0
            bytes.append(direction > 0 ? VpodKeyByte.wheelDown : VpodKeyByte.wheelUp)
            accumulator -= direction * stepDegrees
        }
        return bytes
    }
}

/// Input state for one host session. Press and release can be scheduled by
/// the UI layer after calling `pressBytes`/`releaseBytes`.
public final class VpodInput {
    public let wheel = VpodWheelGesture()

    public init() {}

    public func selectDown() -> [UInt8] { [VpodKeyByte.select] }
    public func selectUp() -> [UInt8] { [VpodKeyByte.release] }
    public func menuDown() -> [UInt8] { [VpodKeyByte.menuDown] }
    public func menuUp() -> [UInt8] { [VpodKeyByte.menuUp] }
    public func leftDown() -> [UInt8] { [VpodKeyByte.leftDown] }
    public func leftUp() -> [UInt8] { [VpodKeyByte.leftUp] }
    public func rightDown() -> [UInt8] { [VpodKeyByte.rightDown] }
    public func rightUp() -> [UInt8] { [VpodKeyByte.rightUp] }
    public func playDown() -> [UInt8] { [VpodKeyByte.playDown] }
    public func playUp() -> [UInt8] { [VpodKeyByte.playUp] }

    /// A character from a hardware keyboard: W/A/S/D, arrow semantics, Enter,
    /// Space and Backspace/Escape. Returns nil for a key this host does not map.
    public func hardwareKey(_ key: String, down: Bool) -> [UInt8]? {
        switch key.lowercased() {
        case "w", "arrowup": return down ? [VpodKeyByte.wheelUp] : nil
        case "s", "arrowdown": return down ? [VpodKeyByte.wheelDown] : nil
        case "a", "arrowleft": return down ? leftDown() : leftUp()
        case "d", "arrowright": return down ? rightDown() : rightUp()
        case "\r", "\n", "enter": return down ? selectDown() : selectUp()
        case " ": return down ? playDown() : playUp()
        case "\u{7f}", "\u{1b}", "backspace", "escape": return down ? menuDown() : menuUp()
        default: return nil
        }
    }
}
