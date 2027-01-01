// test-battery-passthrough.swift: checks the macOS host battery JSON contract
// (docs/BATTERY-PASSTHROUGH.md) and the opt-out toggle without booting a guest.
// Run through test-battery-passthrough.sh.

import Foundation

var failures = 0
func check(_ cond: Bool, _ what: String) {
    if cond { print("ok   \(what)") } else { print("FAIL \(what)"); failures += 1 }
}
func has(_ json: String, _ needle: String) -> Bool { json.contains(needle) }

let suiteName = "org.vpod.test.battery.\(getpid())"
let defaults = UserDefaults(suiteName: suiteName)!
defer { defaults.removePersistentDomain(forName: suiteName) }

// 1. Toggle default ON (opt-out) and persistence.
check(BatteryPassthroughSettings.isEnabled(defaults), "toggle defaults to ON")
BatteryPassthroughSettings.setEnabled(false, defaults)
check(!BatteryPassthroughSettings.isEnabled(defaults), "toggle OFF persists in UserDefaults")
let reread = UserDefaults(suiteName: suiteName)!
check(!BatteryPassthroughSettings.isEnabled(reread), "toggle OFF is read back from a new instance")
BatteryPassthroughSettings.setEnabled(true, defaults)
check(BatteryPassthroughSettings.isEnabled(reread), "toggle back ON persists")

// 2. JSON shapes from host snapshots.
let jBattery = BatteryPassthrough.powerJSON(snapshot: HostBatteryReader.snapshot(sim: "battery:42"), enabled: true)
check(has(jBattery, "\"percent\":42") && has(jBattery, "\"external_power\":false") &&
      has(jBattery, "\"charging\":false") && has(jBattery, "\"status\":\"Discharging\"") &&
      !has(jBattery, "Charging") && !has(jBattery, "Full"), "battery 42%: on battery, no bolt or Charged")
check(!jBattery.contains(": "), "compact JSON: no whitespace after colons (runner reads \"percent\":N)")

let jCharging = BatteryPassthrough.powerJSON(snapshot: HostBatteryReader.snapshot(sim: "charging:73"), enabled: true)
check(has(jCharging, "\"percent\":73") && has(jCharging, "\"external_power\":true") &&
      has(jCharging, "\"charging\":true") && has(jCharging, "\"status\":\"Charging\"") &&
      has(jCharging, "\"full_latched\":false"), "charging 73%: external power, bolt")

let jFull = BatteryPassthrough.powerJSON(snapshot: HostBatteryReader.snapshot(sim: "full"), enabled: true)
check(has(jFull, "\"percent\":100") && has(jFull, "\"external_power\":true") &&
      has(jFull, "\"charging\":false") && has(jFull, "\"full_latched\":true") &&
      has(jFull, "\"status\":\"Full\""), "full on power: 100% Charged")

let jResting = BatteryPassthrough.powerJSON(snapshot: HostBatteryReader.snapshot(sim: "notcharging:80"), enabled: true)
check(has(jResting, "\"percent\":80") && has(jResting, "\"external_power\":true") &&
      has(jResting, "\"charging\":false") && has(jResting, "\"status\":\"Not charging\"") &&
      !has(jResting, "\"Full\""), "external power, not charging: resting")

let jNone = BatteryPassthrough.powerJSON(snapshot: HostBatteryReader.snapshot(sim: "none"), enabled: true)
check(has(jNone, "\"has_battery\":false") && has(jNone, "\"percent\":100") &&
      has(jNone, "\"charging\":false") && has(jNone, "\"external_power\":false") &&
      has(jNone, "\"status\":\"Discharging\"") && !has(jNone, "Charging") && !has(jNone, "Full"),
      "no-battery Mac: 100% on battery, no bolt or Charged")

let jOff = BatteryPassthrough.powerJSON(snapshot: HostBatteryReader.snapshot(sim: "charging:73"), enabled: false)
check(has(jOff, "\"enabled\":false") && has(jOff, "\"percent\":100") &&
      has(jOff, "\"charging\":false") && has(jOff, "\"external_power\":false") &&
      has(jOff, "\"status\":\"Discharging\"") && !has(jOff, "\"charging\":true") && !has(jOff, "Full"),
      "toggle OFF: 100% on battery even while the host charges")

check(HostBatteryReader.snapshot(sim: "battery:150").percent == 100 &&
      HostBatteryReader.snapshot(sim: "battery:-5").percent == 0, "percent clamps to 0...100")

// 3. Writer: attach, toggle, and live edges rewrite power.json at once.
let tmp = NSTemporaryDirectory() + "vpod-battery-test-\(getpid())/"
try? FileManager.default.createDirectory(atPath: tmp, withIntermediateDirectories: true)
defer { try? FileManager.default.removeItem(atPath: tmp) }
let path = tmp + "power.json"
func fileJSON() -> String { (try? String(contentsOfFile: path, encoding: .utf8)) ?? "" }

setenv("VPOD_BATTERY_SIM", "charging:73", 1)
let bp = BatteryPassthrough(defaults: defaults)
bp.attach(path: path)
check(bp.jsonPath == path, "attach records the runner power.json path")
check(has(fileJSON(), "\"percent\":73") && has(fileJSON(), "\"charging\":true") &&
      has(fileJSON(), "\"external_power\":true"), "attach writes charging JSON to disk")
check((try? JSONSerialization.jsonObject(with: Data(fileJSON().utf8))) != nil, "written JSON parses")

bp.setEnabled(false)
check(!bp.isEnabled && !BatteryPassthroughSettings.isEnabled(defaults), "setEnabled(false) updates state and defaults")
check(has(fileJSON(), "\"enabled\":false") && has(fileJSON(), "\"percent\":100") &&
      !has(fileJSON(), "\"charging\":true") && !has(fileJSON(), "Charging") && !has(fileJSON(), "Full"),
      "toggle OFF rewrites the JSON at once")
bp.setEnabled(true)
check(has(fileJSON(), "\"percent\":73") && has(fileJSON(), "\"charging\":true"), "toggle ON restores the real reading")

setenv("VPOD_BATTERY_SIM", "charging:50", 1)
bp.refresh()
setenv("VPOD_BATTERY_SIM", "battery:50", 1)
bp.refresh()
check(has(fileJSON(), "\"percent\":50") && has(fileJSON(), "\"external_power\":false") &&
      !has(fileJSON(), "\"charging\":true") && has(fileJSON(), "\"status\":\"Discharging\""),
      "unplug edge (charging -> battery) rewrites to on battery")

setenv("VPOD_BATTERY_SIM", "full", 1)
bp.refresh()
check(has(fileJSON(), "\"status\":\"Full\"") && has(fileJSON(), "\"full_latched\":true") &&
      has(fileJSON(), "\"percent\":100"), "plug-to-full rewrites Full 100%")

setenv("VPOD_BATTERY_SIM", "none", 1)
bp.refresh()
check(has(fileJSON(), "\"has_battery\":false") && has(fileJSON(), "\"percent\":100") &&
      !has(fileJSON(), "\"charging\":true"), "no-battery host rewrites 100% on battery")

bp.detach()
unsetenv("VPOD_BATTERY_SIM")
check(!FileManager.default.fileExists(atPath: path + ".tmp"), "no temp file left behind")

// 4. Live IOKit read of this Mac.
let real = HostBatteryReader.readPowerSources()
print("real host battery: present=\(real.present) percent=\(real.percent) charging=\(real.charging) full=\(real.full) external=\(real.externalPower)")
check(real.percent >= 0 && real.percent <= 100, "IOKit percent in 0...100")
check(!real.charging || real.externalPower, "charging implies external power")
check(!real.full || real.externalPower, "full implies external power")
check(!(real.charging && real.full), "charging and full are exclusive")
if !real.present {
    check(real.percent == 100 && !real.charging && !real.full && !real.externalPower,
          "no-battery host reports 100% on battery")
}
let realJSON = BatteryPassthrough.powerJSON(snapshot: real, enabled: true)
check((try? JSONSerialization.jsonObject(with: Data(realJSON.utf8))) != nil, "real host JSON parses")

if failures > 0 {
    print("test-battery-passthrough: FAIL (\(failures))")
    exit(1)
}
print("test-battery-passthrough: PASS")
