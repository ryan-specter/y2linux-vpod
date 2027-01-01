// BatteryPassthrough: reads this Mac's power source through IOKit and
// publishes the host battery JSON the Classic runner reads from
// PODIUM_POWER_JSON (has_battery, external_power, charging, percent, status,
// full_latched). The "Battery Status Passthrough" toggle turns the real
// reading off: the guest then shows 100 % on battery, with no bolt or mark.

import Foundation
import IOKit.ps

struct HostBatterySnapshot: Equatable {
    var present: Bool
    var percent: Int
    var charging: Bool
    var full: Bool
    var externalPower: Bool

    static let none = HostBatterySnapshot(present: false, percent: 100, charging: false,
                                          full: false, externalPower: false)
}

enum BatteryPassthroughSettings {
    static let key = "vpod.batteryPassthrough"

    /// Default ON (opt-out) on general-purpose hosts.
    static func isEnabled(_ defaults: UserDefaults = .standard) -> Bool {
        guard defaults.object(forKey: key) != nil else { return true }
        return defaults.bool(forKey: key)
    }

    static func setEnabled(_ on: Bool, _ defaults: UserDefaults = .standard) {
        defaults.set(on, forKey: key)
    }
}

enum HostBatteryReader {
    /// Read the host battery. VPOD_BATTERY_SIM pins a state for tests:
    /// "none", "battery:42", "charging:73", "full", "notcharging:80".
    static func read() -> HostBatterySnapshot {
        if let sim = ProcessInfo.processInfo.environment["VPOD_BATTERY_SIM"], !sim.isEmpty {
            return snapshot(sim: sim)
        }
        return readPowerSources()
    }

    static func snapshot(sim spec: String) -> HostBatterySnapshot {
        let parts = spec.split(separator: ":", maxSplits: 1).map(String.init)
        let kind = parts.first?.lowercased() ?? ""
        let n = parts.count > 1 ? (Int(parts[1]) ?? 0) : 100
        switch kind {
        case "none":
            return .none
        case "battery":
            return HostBatterySnapshot(present: true, percent: clamp(n), charging: false,
                                       full: false, externalPower: false)
        case "charging":
            return HostBatterySnapshot(present: true, percent: clamp(n), charging: true,
                                       full: false, externalPower: true)
        case "full":
            return HostBatterySnapshot(present: true, percent: 100, charging: false,
                                       full: true, externalPower: true)
        case "notcharging":
            return HostBatterySnapshot(present: true, percent: clamp(n), charging: false,
                                       full: false, externalPower: true)
        default:
            return .none
        }
    }

    /// IOPSCopyPowerSourcesInfo / IOPSGetPowerSourceDescription: the internal
    /// battery's percent, charging/charged flags and AC vs battery state. A Mac
    /// with no battery (mini, Studio, Pro) returns `none`: 100 %, on battery.
    static func readPowerSources() -> HostBatterySnapshot {
        guard let info = IOPSCopyPowerSourcesInfo()?.takeRetainedValue(),
              let sources = IOPSCopyPowerSourcesList(info)?.takeRetainedValue() as? [CFTypeRef] else {
            return .none
        }
        for source in sources {
            guard let d = IOPSGetPowerSourceDescription(info, source)?.takeUnretainedValue() as? [String: Any] else { continue }
            let type = d[kIOPSTypeKey as String] as? String
            let hasCapacity = d[kIOPSCurrentCapacityKey as String] != nil && d[kIOPSMaxCapacityKey as String] != nil
            guard type == (kIOPSInternalBatteryType as String) || hasCapacity else { continue }
            let present = (d[kIOPSIsPresentKey as String] as? Bool) ?? true
            guard present else { return .none }
            let current = d[kIOPSCurrentCapacityKey as String] as? Int ?? 0
            let maximum = d[kIOPSMaxCapacityKey as String] as? Int ?? 100
            let pct = maximum > 0 ? clamp(Int((Double(current) * 100.0 / Double(maximum)).rounded())) : clamp(current)
            let onAC = (d[kIOPSPowerSourceStateKey as String] as? String) == (kIOPSACPowerValue as String)
            let isCharging = (d[kIOPSIsChargingKey as String] as? Bool) ?? false
            let isCharged = (d[kIOPSIsChargedKey as String] as? Bool) ?? false
            let full = onAC && (isCharged || (!isCharging && pct >= 100))
            let charging = onAC && isCharging && !full
            return HostBatterySnapshot(present: true, percent: pct, charging: charging,
                                       full: full, externalPower: onAC)
        }
        return .none
    }

    static func clamp(_ n: Int) -> Int { min(100, max(0, n)) }
}

/// Publishes the host battery JSON to the runner's PODIUM_POWER_JSON file and
/// follows power-source changes while a guest runs.
final class BatteryPassthrough {
    private let defaults: UserDefaults
    private var runLoopSource: CFRunLoopSource?
    private var timer: DispatchSourceTimer?
    private var lastJSON: String?
    private(set) var jsonPath: String?
    private(set) var snapshot: HostBatterySnapshot = .none
    private(set) var isEnabled: Bool

    init(defaults: UserDefaults = .standard) {
        self.defaults = defaults
        self.isEnabled = BatteryPassthroughSettings.isEnabled(defaults)
    }

    deinit {
        detach()
    }

    /// The JSON document for one host state. Compact (no spaces after the
    /// colons): the runner reads `"percent":42` without skipping whitespace.
    static func powerJSON(snapshot: HostBatterySnapshot, enabled: Bool) -> String {
        var fields: [String] = []
        if !enabled || !snapshot.present {
            fields.append("\"enabled\":\(enabled ? "true" : "false")")
            fields.append("\"has_battery\":\(snapshot.present ? "true" : "false")")
            fields.append("\"external_power\":false")
            fields.append("\"charging\":false")
            fields.append("\"full_latched\":false")
            fields.append("\"percent\":100")
            fields.append("\"status\":\"Discharging\"")
        } else if !snapshot.externalPower {
            fields.append("\"enabled\":true")
            fields.append("\"has_battery\":true")
            fields.append("\"external_power\":false")
            fields.append("\"charging\":false")
            fields.append("\"full_latched\":false")
            fields.append("\"percent\":\(HostBatteryReader.clamp(snapshot.percent))")
            fields.append("\"status\":\"Discharging\"")
        } else if snapshot.full {
            fields.append("\"enabled\":true")
            fields.append("\"has_battery\":true")
            fields.append("\"external_power\":true")
            fields.append("\"charging\":false")
            fields.append("\"full_latched\":true")
            fields.append("\"percent\":100")
            fields.append("\"status\":\"Full\"")
        } else if snapshot.charging {
            fields.append("\"enabled\":true")
            fields.append("\"has_battery\":true")
            fields.append("\"external_power\":true")
            fields.append("\"charging\":true")
            fields.append("\"full_latched\":false")
            fields.append("\"percent\":\(HostBatteryReader.clamp(snapshot.percent))")
            fields.append("\"status\":\"Charging\"")
        } else {
            fields.append("\"enabled\":true")
            fields.append("\"has_battery\":true")
            fields.append("\"external_power\":true")
            fields.append("\"charging\":false")
            fields.append("\"full_latched\":false")
            fields.append("\"percent\":\(HostBatteryReader.clamp(snapshot.percent))")
            fields.append("\"status\":\"Not charging\"")
        }
        return "{\"battery\":{" + fields.joined(separator: ",") + "}}"
    }

    /// Point the monitor at a runner's power.json, publish the first reading,
    /// and follow IOKit power-source changes plus a 5 s poll.
    func attach(path: String) {
        detach()
        jsonPath = path
        lastJSON = nil
        refresh()
        if let source = IOPSNotificationCreateRunLoopSource({ ctx in
            guard let ctx else { return }
            Unmanaged<BatteryPassthrough>.fromOpaque(ctx).takeUnretainedValue().refresh()
        }, Unmanaged.passUnretained(self).toOpaque())?.takeRetainedValue() {
            CFRunLoopAddSource(CFRunLoopGetMain(), source, .defaultMode)
            runLoopSource = source
        }
        let t = DispatchSource.makeTimerSource(queue: .main)
        t.schedule(deadline: .now() + 5, repeating: 5)
        t.setEventHandler { [weak self] in self?.refresh() }
        t.resume()
        timer = t
    }

    func detach() {
        timer?.cancel()
        timer = nil
        if let source = runLoopSource {
            CFRunLoopRemoveSource(CFRunLoopGetMain(), source, .defaultMode)
        }
        runLoopSource = nil
    }

    /// Toggle battery passthrough; persists the choice and rewrites the JSON at once.
    @discardableResult
    func setEnabled(_ on: Bool) -> Bool {
        isEnabled = on
        BatteryPassthroughSettings.setEnabled(on, defaults)
        lastJSON = nil
        refresh()
        return on
    }

    /// Read the host, rebuild the JSON and write it when it changed.
    func refresh() {
        guard let path = jsonPath else { return }
        snapshot = HostBatteryReader.read()
        let json = BatteryPassthrough.powerJSON(snapshot: snapshot, enabled: isEnabled)
        if json == lastJSON, FileManager.default.fileExists(atPath: path) { return }
        try? Data(json.utf8).write(to: URL(fileURLWithPath: path), options: .atomic)
        lastJSON = json
    }
}
