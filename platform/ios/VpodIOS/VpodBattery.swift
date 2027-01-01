// Host battery state mapped to the runner's host power contract
// (docs/BATTERY-PASSTHROUGH.md, PODIUM_POWER_JSON): has_battery,
// external_power, charging, percent, status and full_latched.
// Foundation only so test-ios-model.sh and test-battery.sh run it on macOS.

import Foundation

public enum VpodBatteryLevelState: String {
    case unknown, unplugged, charging, full
}

public struct VpodBatterySample: Equatable {
    public let hasBattery: Bool
    public let enabled: Bool
    public let percent: Int
    public let state: VpodBatteryLevelState

    /// The user turned passthrough off: fixed 100 % on battery, no bolt, no Charged.
    public static let disabled = VpodBatterySample(hasBattery: false, enabled: false, percent: 100, state: .unplugged)
    /// No battery (simulator/desktop) or no reading: fixed 100 % on battery.
    public static let absent = VpodBatterySample(hasBattery: false, enabled: true, percent: 100, state: .unplugged)

    public static func evaluate(enabled: Bool, level: Float, state: VpodBatteryLevelState) -> VpodBatterySample {
        guard enabled else { return .disabled }
        guard state != .unknown, level >= 0 else { return .absent }
        let pct = min(100, max(0, Int((level * 100).rounded())))
        return VpodBatterySample(hasBattery: true, enabled: true, percent: pct, state: state)
    }

    public var charging: Bool { hasBattery && state == .charging }
    public var full: Bool { hasBattery && state == .full }
    public var externalPower: Bool { charging || full }

    public var status: String {
        switch state {
        case .charging: return "Charging"
        case .full: return "Full"
        case .unplugged, .unknown: return "Discharging"
        }
    }

    public var json: String {
        if !enabled { return "{\"battery\":{\"enabled\":false}}" }
        if !hasBattery { return "{\"battery\":{\"has_battery\":false}}" }
        return "{\"battery\":{\"has_battery\":true,\"external_power\":\(externalPower),\"charging\":\(charging),"
            + "\"percent\":\(percent),\"status\":\"\(status)\",\"full_latched\":\(full)}}"
    }

    /// The runner polls this file (PODIUM_POWER_JSON) while the guest runs.
    public static var powerFileURL: URL {
        URL(fileURLWithPath: NSTemporaryDirectory() + "vpod/power.json")
    }

    public func write(to url: URL) throws {
        try FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        try Data(json.utf8).write(to: url, options: .atomic)
    }
}
