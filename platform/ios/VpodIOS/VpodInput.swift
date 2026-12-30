// Shared vPod input, capability, mode, build-flavour, media-import, and
// frame-event model for the iOS host.
//
// No UIKit/MediaPlayer import here so it type-checks cleanly on macOS before
// an iOS SDK is available. Matches docs/PLATFORMS.md.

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

public enum VpodEmulationMode: String, CaseIterable {
    case performance
    case accurate

    public var classicRamMB: Int { self == .accurate ? 64 : 96 }
}

/// Build flavour matching VPOD_STORE_BUILD=0 (sideload) vs 1 (App Store).
public enum VpodBuildFlavour: Int {
    case sideload = 0
    case storeCompliant = 1

    public var displayName: String { self == .storeCompliant ? "Rockbox UI Simulator" : "vPod" }
    public var defaultSystem: VpodGuestSystem { self == .storeCompliant ? .rockbox : .repriseOS }
    public var bundlesProprietaryFirmware: Bool { self == .sideload }
}

/// Adaptive pose contract for standard portrait iPhones vs dual/compact poses (iPhone Duo).
public enum VpodDevicePose {
    case portraitFascia        // Tall phone: Classic body + on-screen Click Wheel
    case compactFullScreen     // Square/compact/folded pose: maximized 320x240 + AssistiveTouch + anywhere wheel
    case duoDualPane           // Dual-screen / unfolded pose: upper display + lower wheel/library deck
}

public enum VpodGuestSystem: String, CaseIterable {
    case repriseOS = "reprise.bin"
    case rockbox = "rockbox.bin"
    case osos = "osos.bin"
    case podbox = "podbox.bin"
    case rockpod = "rockpod.bin"
}

/// Store-compliant Developer Menu actions (never bundles proprietary assets).
public enum VpodDeveloperAction {
    case installFirmwareZip // Detects decrypted 2.0.5 firmware zip or Rockbox fork zip
    case installRepriseGames // Imports game zips separately into the virtual drive
}

/// Local + purchased Apple Music import contract backed by MediaPlayer on iOS.
public enum VpodMediaImportSource {
    case appleMusicLocalAndPurchased // MPMediaQuery.songs(), excluding DRM/cloud-only items
    case folderPicker                // UIDocumentPickerViewController folder-to-iTunesDB sync
}

public struct VpodCapabilities: OptionSet {
    public let rawValue: UInt32
    public init(rawValue: UInt32) { self.rawValue = rawValue }

    public static let display     = VpodCapabilities(rawValue: 1 << 0)
    public static let touchWheel  = VpodCapabilities(rawValue: 1 << 1)
    public static let keyboard    = VpodCapabilities(rawValue: 1 << 2)
    public static let audioOut    = VpodCapabilities(rawValue: 1 << 3)
    public static let storage     = VpodCapabilities(rawValue: 1 << 5)
    public static let usbRole     = VpodCapabilities(rawValue: 1 << 6)
    public static let fmRadio     = VpodCapabilities(rawValue: 1 << 8)

    /// Absent FM radio and raw USB gadget stay inactive on iOS sandboxes.
    public static let iosDefault: VpodCapabilities = [.display, .touchWheel, .keyboard, .audioOut, .storage]
}

public enum VpodFrameEvent: Equatable {
    case volume(packedCb: UInt32)
    case backlight(level: UInt32)
    case audioRate(hz: UInt32)

    public static func parse(header16: [UInt8]) -> VpodFrameEvent? {
        guard header16.count >= 16 else { return nil }
        let magic = UInt32(header16[0]) | (UInt32(header16[1]) << 8)
                  | (UInt32(header16[2]) << 16) | (UInt32(header16[3]) << 24)
        guard magic == 0x3145_5049 else { return nil } // "IPE1"
        let kind = UInt16(header16[4]) | (UInt16(header16[5]) << 8)
        let val = UInt32(header16[8]) | (UInt32(header16[9]) << 8)
                | (UInt32(header16[10]) << 16) | (UInt32(header16[11]) << 24)
        switch kind {
        case 2: return .volume(packedCb: val)
        case 3: return .backlight(level: val)
        case 5: return .audioRate(hz: val)
        default: return nil
        }
    }
}

/// Turns circular finger movement in degrees (positive = clockwise) into wheel
/// detents. One detent is emitted per STEP_DEG degrees, matching the touch hosts.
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

/// Input, mode, system, flavour, and capability state for one iOS host session.
public final class VpodInput {
    public let wheel = VpodWheelGesture()
    public let capabilities: VpodCapabilities
    public let flavour: VpodBuildFlavour
    public var mode: VpodEmulationMode
    public var system: VpodGuestSystem

    public init(capabilities: VpodCapabilities = .iosDefault,
                flavour: VpodBuildFlavour = .sideload,
                mode: VpodEmulationMode = .performance,
                system: VpodGuestSystem? = nil) {
        self.capabilities = capabilities
        self.flavour = flavour
        self.mode = mode
        self.system = system ?? flavour.defaultSystem
    }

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
