// Shared vPod input, capability, mode, build-flavour, floating scrollwheel,
// adaptive pose, backlight policy, runner env, media-import, and frame-event
// model for the iOS host.
//
// Zero UIKit/MediaPlayer/CarPlay imports here so it type-checks and runs unit
// tests directly on macOS even without an iOS SDK. Matches docs/PLATFORMS.md
// and AGENTS.md §2e/§2f/§2g.

import Foundation

public enum VpodKeyByte {
    public static let wheelDown: UInt8 = 0x65      // e
    public static let wheelUp: UInt8 = 0x71        // q
    public static let touchLift: UInt8 = 0x26      // &
    public static let holdToggle: UInt8 = 0x48     // H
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
    public static let volumeUpUp: UInt8 = 0x76     // v
    public static let volumeDownDown: UInt8 = 0x4e // N
    public static let volumeDownUp: UInt8 = 0x6e   // n

    /// Encodes a capacitive touch-wheel absolute position (0..119 clockwise
    /// from 12 o'clock) into the runner's 3-byte `@xx` protocol.
    public static func touchPositionBytes(_ rawPos: Int) -> [UInt8] {
        var pos = rawPos % 120
        if pos < 0 { pos += 120 }
        let hex = String(format: "@%02x", pos & 0x7f)
        return Array(hex.utf8)
    }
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

    public var displayName: String { self == .storeCompliant ? "vPod — Digital Audio Player" : "vPod" }
    public var defaultSystem: VpodGuestSystem {
        #if VPOD_PLAY
        return .repriseOS
        #else
        return self == .storeCompliant ? .rockbox : .repriseOS
        #endif
    }
    public var bundlesProprietaryFirmware: Bool { self == .sideload }

    public static func fromEnvironment(_ env: [String: String] = ProcessInfo.processInfo.environment) -> VpodBuildFlavour {
        if let v = env["VPOD_STORE_BUILD"]?.lowercased(), v == "1" || v == "true" {
            return .storeCompliant
        }
        return .sideload
    }
}

/// Runtime check for executable memory: an App Store build's sandbox refuses
/// RWX pages, while a jailbroken device or an AltStore/sideload build launched
/// with a debugger (get-task-allow + dynamic-codesigning) allows them. The
/// runner's arm64 JIT turns on only when this probe succeeds; otherwise it
/// runs the W^X-safe interpreter (VPOD_NO_JIT=1).
public enum VpodJitProbe {
    public private(set) static var available: Bool = probe()

    /// Map one RWX page (what the JIT does) and a RW->RX mprotect round trip.
    static func probe() -> Bool {
        let page = Int(sysconf(Int32(_SC_PAGESIZE)))
        let size = max(page, 4096)
        #if os(iOS)
        guard let p = mmap(nil, size, PROT_READ | PROT_WRITE | PROT_EXEC,
                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0),
              p != MAP_FAILED else { return false }
        let ok = mprotect(p, size, PROT_READ | PROT_EXEC) == 0
        munmap(p, size)
        return ok
        #else
        return true
        #endif
    }
}

/// Adaptive pose contract for standard portrait iPhones, compact/square poses,
/// dual-screen iPhone Duo poses, and legacy 240p 1:1 displays (AGENTS.md §2f).
public enum VpodDevicePose: Equatable {
    case legacy240p            // Physical min dimension <= 240 px: 1:1 unscaled, no chrome, full-screen wheel
    case portraitFascia        // Tall phone: Classic body + on-screen Click Wheel
    case compactFullScreen     // Square/compact/folded pose: maximized 320x240 + AssistiveTouch + anywhere wheel
    case duoDualPane           // Dual-screen / unfolded pose: upper display + lower wheel/library deck

    public static func resolve(pixelWidth: Double,
                               pixelHeight: Double,
                               isDualScreen: Bool = false) -> VpodDevicePose {
        let minDim = min(pixelWidth, pixelHeight)
        if minDim > 0 && minDim <= 240.0 {
            return .legacy240p
        }
        if isDualScreen {
            return .duoDualPane
        }
        let maxDim = max(pixelWidth, pixelHeight)
        let aspect = minDim > 0 ? (maxDim / minDim) : 1.0
        if aspect <= 1.25 {
            return .compactFullScreen
        }
        return .portraitFascia
    }
}

public struct VpodLayoutMetrics: Equatable {
    public let pose: VpodDevicePose
    public let displayScale: Double
    public let showChrome: Bool
    public let showAssistiveTouch: Bool
    public let useNearestNeighbor: Bool
    public let fullScreenWheel: Bool

    public static func compute(pixelWidth: Double,
                               pixelHeight: Double,
                               isDualScreen: Bool = false) -> VpodLayoutMetrics {
        let pose = VpodDevicePose.resolve(pixelWidth: pixelWidth,
                                          pixelHeight: pixelHeight,
                                          isDualScreen: isDualScreen)
        switch pose {
        case .legacy240p:
            return VpodLayoutMetrics(pose: pose,
                                     displayScale: 1.0,
                                     showChrome: false,
                                     showAssistiveTouch: false,
                                     useNearestNeighbor: false,
                                     fullScreenWheel: true)
        case .compactFullScreen:
            let scale = min(pixelWidth / 320.0, pixelHeight / 240.0)
            return VpodLayoutMetrics(pose: pose,
                                     displayScale: max(1.0, scale),
                                     showChrome: false,
                                     showAssistiveTouch: true,
                                     useNearestNeighbor: true,
                                     fullScreenWheel: true)
        case .duoDualPane:
            let scale = min(pixelWidth / 320.0, (pixelHeight * 0.5) / 240.0)
            return VpodLayoutMetrics(pose: pose,
                                     displayScale: max(1.0, scale),
                                     showChrome: true,
                                     showAssistiveTouch: false,
                                     useNearestNeighbor: true,
                                     fullScreenWheel: true)
        case .portraitFascia:
            let scale = max(1.0, (pixelWidth * 0.86) / 320.0)
            return VpodLayoutMetrics(pose: pose,
                                     displayScale: scale,
                                     showChrome: true,
                                     showAssistiveTouch: false,
                                     useNearestNeighbor: true,
                                     fullScreenWheel: false)
        }
    }
}

/// Backlight & media-volume contract per AGENTS.md §2f:
/// - Phones drive real UIScreen brightness (0..32 -> 0.10..1.0) and media volume.
/// - Non-phone hosts (iPad / desktop) keep simulated backlight at 100% and show
///   a hint when guest backlight is low (<= 8/32).
public struct VpodBacklightState: Equatable {
    public let guestLevel: Int
    public let hostScreenBrightness: Double
    public let showsLowBacklightHint: Bool
    /// Dim readable floor for guest backlight off (0) and its idle dim (level 3).
    /// The phone has no transflective LCD: the guest keeps drawing its own idle
    /// status/time frame after its backlight goes off, and that frame has to
    /// stay visible instead of going black.
    public static let phoneIdleFloor = 0.10

    public static func evaluate(guestLevel rawLevel: UInt32, isPhone: Bool) -> VpodBacklightState {
        let level = min(32, max(0, Int(rawLevel & 0xff)))
        if isPhone {
            let norm = Double(level) / 32.0
            let brightness = max(phoneIdleFloor, min(1.0, norm))
            return VpodBacklightState(guestLevel: level,
                                      hostScreenBrightness: brightness,
                                      showsLowBacklightHint: false)
        } else {
            return VpodBacklightState(guestLevel: level,
                                      hostScreenBrightness: 1.0,
                                      showsLowBacklightHint: level > 0 && level <= 8)
        }
    }

    /// Converts packed IPE1 EVENT_VOLUME centibels (0 = 0 dB, 0xffff = muted)
    /// into linear host playback gain 0.0...1.0.
    public static func volumeGain(packedCb: UInt32) -> Float {
        let cb = packedCb & 0xffff
        if cb == 0xffff { return 0.0 }
        let gain = pow(10.0, -(Double(cb) / 200.0))
        return Float(max(0.0, min(1.0, gain)))
    }
}

public enum VpodGuestSystem: String, CaseIterable {
    case repriseOS = "reprise.bin"
    case rockbox = "rockbox.bin"
    case osos = "osos.bin"
    case podbox = "podbox.bin"
    case rockpod = "rockpod.bin"

    public var isProprietaryApple: Bool {
        self == .repriseOS || self == .osos
    }
}

/// Store-compliant Developer Menu actions (never bundles proprietary assets).
public enum VpodDeveloperAction {
    case installFirmwareZip  // Detects decrypted 2.0.5 firmware zip or Rockbox fork zip
    case installRepriseGames // Imports game zips separately into the virtual drive
}

public enum VpodZipImportKind: Equatable {
    case decryptedClassic205Firmware
    case rockboxFork
    case repriseGames
    case unknown
}

/// Classifies user-supplied zip archives imported through the Store Developer Menu.
public enum VpodDeveloperImporter {
    public static func classifyZip(entries: [String]) -> VpodZipImportKind {
        let lowered = entries.map { $0.lowercased() }
        if lowered.contains(where: { $0.hasSuffix(".ipg") || $0.contains("reprise/games/") || $0.hasPrefix("games/") }) {
            return .repriseGames
        }
        if lowered.contains(where: { $0.hasSuffix("osos.bin") || $0.hasSuffix("reprise.bin") || $0.contains("firmware-38.9.0.5") }) {
            return .decryptedClassic205Firmware
        }
        if lowered.contains(where: { $0.hasSuffix("rockbox.bin") || $0.contains(".rockbox/") || $0.hasSuffix("rockpod.bin") }) {
            return .rockboxFork
        }
        return .unknown
    }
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

/// Real iPod capacitive scrollwheel tracker: maps circular finger gestures
/// anywhere on screen to absolute 0..119 `@xx` pad positions with `&` lift,
/// so slight thumb wiggles hop cleanly between adjacent rows.
public final class VpodCapacitiveWheel {
    public let dragThresholdPt: Double
    private var active = false
    private var moved = false
    private var centerX: Double = 0
    private var centerY: Double = 0
    private var downX: Double = 0
    private var downY: Double = 0
    private var downPos: Int = 0
    private var lastPos: Int = -1

    public init(dragThresholdPt: Double = 3.0) {
        self.dragThresholdPt = dragThresholdPt
    }

    public static func position(centerX: Double, centerY: Double, x: Double, y: Double) -> Int {
        let dx = x - centerX
        let dy = y - centerY
        var deg = atan2(dx, -dy) * 180.0 / Double.pi
        if deg < 0 { deg += 360.0 }
        var pos = Int((deg / 3.0).rounded())
        if pos >= 120 { pos -= 120 }
        if pos < 0 { pos += 120 }
        return pos
    }

    public func begin(centerX: Double, centerY: Double, x: Double, y: Double) {
        self.active = true
        self.moved = false
        self.centerX = centerX
        self.centerY = centerY
        self.downX = x
        self.downY = y
        self.downPos = Self.position(centerX: centerX, centerY: centerY, x: x, y: y)
        self.lastPos = downPos
    }

    public func move(x: Double, y: Double) -> [UInt8] {
        guard active else { return [] }
        var out: [UInt8] = []
        if !moved {
            let dist = abs(x - downX) + abs(y - downY)
            guard dist >= dragThresholdPt else { return [] }
            moved = true
            out.append(contentsOf: VpodKeyByte.touchPositionBytes(downPos))
            lastPos = downPos
        }
        let pos = Self.position(centerX: centerX, centerY: centerY, x: x, y: y)
        if pos != lastPos {
            lastPos = pos
            out.append(contentsOf: VpodKeyByte.touchPositionBytes(pos))
        }
        return out
    }

    /// Ends the touch. Returns `[touchLift]` if the gesture moved, or `[]` if
    /// it was a stationary tap (allowing caller to treat it as Select/ring tap).
    public func end() -> (wasDrag: Bool, bytes: [UInt8]) {
        let wasDrag = active && moved
        active = false
        moved = false
        lastPos = -1
        return (wasDrag, wasDrag ? [VpodKeyByte.touchLift] : [])
    }
}

/// Floating translucent ~3 s re-anchoring virtual scrollwheel overlay state +
/// subtle offset hairline finger-follow cue (matches docs/PLATFORMS.md).
public struct VpodFloatingWheelState: Equatable {
    public var isVisible: Bool = false
    public var anchorX: Double = 0
    public var anchorY: Double = 0
    public var radius: Double = 84
    public var alpha: Double = 0
    public var fingerCueX: Double = 0
    public var fingerCueY: Double = 0
    public var hasFingerCue: Bool = false
    public var lastGestureTime: TimeInterval = 0
    public let timeoutSeconds: TimeInterval = 3.0
    public let restingAlpha: Double = 0.24
    public let fingerCueOffsetPt: Double = 22.0
    /// Free-scroll placement dot: the virtual finger's angle on the ring
    /// (degrees, 0 = 12 o'clock) and its staged opacity from the
    /// VpodWheelReposition model (solid while placed, ghost after liftoff,
    /// gone once the reposition window closes).
    public var phaseDeg: Double = 0
    public var dotAlpha: Double = 0

    public init() {}

    /// Picks small / medium / large dynamic circle radius for the viewport.
    public static func dynamicRadius(viewportMinDim: Double) -> Double {
        if viewportMinDim <= 320 { return 64.0 }
        if viewportMinDim <= 430 { return 84.0 }
        return 108.0
    }

    /// Re-anchors the floating wheel around a new gesture center (clamped inside
    /// viewport bounds) and resets the ~3 s visibility timer.
    public mutating func reanchor(atX x: Double,
                                  y: Double,
                                  now: TimeInterval,
                                  viewportWidth: Double,
                                  viewportHeight: Double) {
        let r = Self.dynamicRadius(viewportMinDim: min(viewportWidth, viewportHeight))
        radius = r
        let margin = r + 12.0
        anchorX = min(max(x, margin), max(margin, viewportWidth - margin))
        anchorY = min(max(y, margin), max(margin, viewportHeight - margin))
        isVisible = true
        alpha = restingAlpha
        lastGestureTime = now
        updateFingerCue(touchX: x, touchY: y, now: now)
    }

    /// Updates the subtle hairline finger-follow cue, offset outward away from
    /// the fingertip so the finger never obscures the visual cue.
    public mutating func updateFingerCue(touchX: Double, touchY: Double, now: TimeInterval) {
        let dx = touchX - anchorX
        let dy = touchY - anchorY
        let dist = hypot(dx, dy)
        if dist > 1.0 {
            let ux = dx / dist
            let uy = dy / dist
            fingerCueX = touchX + ux * fingerCueOffsetPt
            fingerCueY = touchY + uy * fingerCueOffsetPt
        } else {
            fingerCueX = touchX
            fingerCueY = touchY - fingerCueOffsetPt
        }
        hasFingerCue = true
        isVisible = true
        alpha = restingAlpha
        lastGestureTime = now
    }

    public mutating func endTouch(now: TimeInterval) {
        hasFingerCue = false
        lastGestureTime = now
    }

    /// Advances the ~3 s fade/hide timer. Returns true while visible.
    @discardableResult
    public mutating func tick(now: TimeInterval) -> Bool {
        guard isVisible else { return false }
        let idle = now - lastGestureTime
        if idle >= timeoutSeconds {
            isVisible = false
            hasFingerCue = false
            alpha = 0
            return false
        }
        // Gentle fade over the final 0.5 s of the 3 s window.
        let fadeStart = timeoutSeconds - 0.5
        if idle > fadeStart {
            let frac = 1.0 - ((idle - fadeStart) / 0.5)
            alpha = restingAlpha * max(0.0, min(1.0, frac))
        } else {
            alpha = restingAlpha
        }
        return true
    }
}

/// Turns circular finger movement in degrees (positive = clockwise) into discrete
/// wheel detents. Kept alongside VpodCapacitiveWheel for hardware wheel/keyboard fallback.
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

/// Unified runner launch environment for the shared Classic machine on iOS.
public struct VpodRunnerConfig: Equatable {
    public let mode: VpodEmulationMode
    public let flavour: VpodBuildFlavour
    public let system: VpodGuestSystem
    public let folderDrivePath: String
    public let firmwarePartitionPath: String?
    public let jitEntitled: Bool

    public init(mode: VpodEmulationMode = .performance,
                flavour: VpodBuildFlavour = .sideload,
                system: VpodGuestSystem? = nil,
                folderDrivePath: String,
                firmwarePartitionPath: String? = nil,
                jitEntitled: Bool = false) {
        self.mode = mode
        self.flavour = flavour
        self.system = system ?? flavour.defaultSystem
        self.folderDrivePath = folderDrivePath
        self.firmwarePartitionPath = firmwarePartitionPath
        self.jitEntitled = jitEntitled
    }

    /// Environment passed into firmware/runner; enforces honest `interp_run`
    /// W^X fallback on non-JIT iOS sandboxes and live folder-backed `VDISK`.
    public func runnerEnvironment() -> [String: String] {
        var env: [String: String] = [
            "VPOD_MACHINE": "classic",
            "VPOD_EMU_MODE": mode.rawValue,
            "VPOD_MODE": mode.rawValue,
            "VPOD_CLASSIC_RAM_MB": String(mode.classicRamMB),
            "VPOD_STORE_BUILD": String(flavour.rawValue),
            "VDISK": folderDrivePath,
            "AUDIO_OUT": "-"
        ]
        if !jitEntitled {
            env["VPOD_NO_JIT"] = "1"
        }
        if let fw = firmwarePartitionPath, !fw.isEmpty {
            env["VDISK_FIRMWARE"] = fw
        }
        return env
    }
}

/// Input, mode, system, flavour, backlight, and capability state for one iOS host session.
public final class VpodInput {
    public let wheel = VpodWheelGesture()
    public let capacitiveWheel = VpodCapacitiveWheel()
    public var floatingWheel = VpodFloatingWheelState()
    public let capabilities: VpodCapabilities
    public let flavour: VpodBuildFlavour
    public var devUnlocked: Bool
    /// The RepriseOS toggle: iPod Classic boots RepriseOS (true) or the stock
    /// firmware (false). Never offered in the App Store flavour.
    public var rawFirmware: Bool = false
    public var mode: VpodEmulationMode
    public var system: VpodGuestSystem
    public var holdOn: Bool = false
    public private(set) var backlight: VpodBacklightState
    public private(set) var audioGain: Float = 1.0
    public private(set) var audioRateHz: UInt32 = 44100
    public let isPhone: Bool

    public init(capabilities: VpodCapabilities = .iosDefault,
                flavour: VpodBuildFlavour = .fromEnvironment(),
                mode: VpodEmulationMode = .performance,
                system: VpodGuestSystem? = nil,
                isPhone: Bool = true,
                devUnlocked: Bool = false) {
        self.capabilities = capabilities
        self.flavour = flavour
        self.devUnlocked = devUnlocked
        self.mode = mode
        self.isPhone = isPhone
        let chosen = system ?? flavour.defaultSystem
        #if VPOD_PLAY
        self.system = chosen
        #else
        if flavour == .storeCompliant && !devUnlocked && chosen.isProprietaryApple {
            self.system = .rockbox
        } else {
            self.system = chosen
        }
        #endif
        self.backlight = VpodBacklightState.evaluate(guestLevel: 32, isPhone: isPhone)
    }

    public var availableSystems: [VpodGuestSystem] {
        #if VPOD_PLAY
        if flavour == .storeCompliant { return [.repriseOS] }
        #endif
        // One iPod Classic entry (RepriseOS-powered); the stock firmware is
        // reachable only through the RepriseOS toggle, never as its own row.
        let base = (flavour == .sideload || devUnlocked)
            ? VpodGuestSystem.allCases
            : VpodGuestSystem.allCases.filter { !$0.isProprietaryApple }
        return base.filter { $0 != .osos }
    }

    /// True when iPod Classic is the active system (the only system the
    /// RepriseOS toggle applies to).
    public var repriseosToggleAvailable: Bool { system == .repriseOS && flavour != .storeCompliant }

    /// The RepriseOS toggle restored from storage (true = boot the stock
    /// 2.0.5 body). A fresh install leaves the toggle on, so iPod Classic
    /// boots RepriseOS; only an older install that had picked the stock
    /// firmware entry, or an explicit toggle off, boots the stock body.
    public static func restoredRawFirmware(stored: Bool?, legacyStock: Bool) -> Bool {
        legacyStock ? true : (stored ?? false)
    }

    /// Processes a firmware zip imported via the Store Developer Menu.
    @discardableResult
    public func handleDeveloperZip(entries: [String]) -> VpodZipImportKind {
        let kind = VpodDeveloperImporter.classifyZip(entries: entries)
        if kind == .decryptedClassic205Firmware {
            devUnlocked = true
        }
        return kind
    }

    /// Applies an IPE1 event from the runner frame stream.
    public func apply(event: VpodFrameEvent) {
        switch event {
        case .volume(let packedCb):
            audioGain = VpodBacklightState.volumeGain(packedCb: packedCb)
        case .backlight(let level):
            backlight = VpodBacklightState.evaluate(guestLevel: level, isPhone: isPhone)
        case .audioRate(let hz):
            if hz >= 8000 && hz <= 96000 { audioRateHz = hz }
        }
    }

    public func toggleHold() -> [UInt8] {
        holdOn.toggle()
        return [VpodKeyByte.holdToggle]
    }

    public func selectDown() -> [UInt8] { holdOn ? [] : [VpodKeyByte.select] }
    public func selectUp() -> [UInt8] { holdOn ? [] : [VpodKeyByte.release] }
    public func menuDown() -> [UInt8] { holdOn ? [] : [VpodKeyByte.menuDown] }
    public func menuUp() -> [UInt8] { holdOn ? [] : [VpodKeyByte.menuUp] }
    public func leftDown() -> [UInt8] { holdOn ? [] : [VpodKeyByte.leftDown] }
    public func leftUp() -> [UInt8] { holdOn ? [] : [VpodKeyByte.leftUp] }
    public func rightDown() -> [UInt8] { holdOn ? [] : [VpodKeyByte.rightDown] }
    public func rightUp() -> [UInt8] { holdOn ? [] : [VpodKeyByte.rightUp] }
    public func playDown() -> [UInt8] { holdOn ? [] : [VpodKeyByte.playDown] }
    public func playUp() -> [UInt8] { holdOn ? [] : [VpodKeyByte.playUp] }

    public func hardwareKey(_ key: String, down: Bool) -> [UInt8]? {
        if key.lowercased() == "h" {
            return down ? toggleHold() : nil
        }
        if holdOn { return nil }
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
