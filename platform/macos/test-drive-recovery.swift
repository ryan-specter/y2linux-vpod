// test-drive-recovery.swift: checks the drive ejection/removal fail-soft path
// without booting a real guest (docs/ONBOARDING.md §2): the drive-removed
// stop notice copy and effect, driveAvailable(), reapplyDriveLocation() in
// both directions, and the vanish watcher stopping a running stand-in guest
// exactly once. Run through test-drive-recovery.sh.

import Foundation

var failures = 0
func check(_ cond: Bool, _ what: String) {
    if cond { print("ok   \(what)") } else { print("FAIL \(what)"); failures += 1 }
}

// 1. The drive-removed stop notice: kind, policy and copy.
check(RestartNoticeKind.driveRemoved.rawValue == "drive-removed", "drive-removed kind")
check(RestartNoticeKind.driveRemoved.notifiesBeforeRunning, "drive removal notifies, it never gates")
check(!RestartNoticeKind.driveRemoved.asksBeforeRunning, "drive removal does not ask")
check(!RestartNoticeKind.driveRemoved.announcesBeforeRunning, "drive removal is not an announce")
let stop = RestartNotice(kind: .driveRemoved, subjects: [], phase: .before, effect: .stop)
check(stop.effect == .stop, "the removal notice stops the guest, it does not restart it")
check(stop.beforeLine() == "vPod's drive folder is gone — vPod will stop cleanly.", "before line says what happens")
check(stop.doneLine() == "vPod stopped. Set up its drive again to continue.", "done line says what to do next")
let still = RestartNotice(kind: .librarySync, subjects: [], phase: .before)
check(still.effect == .restart, "existing notices keep the restart effect by default")

// 2. The bridge: drive reachability and re-pointing after onboarding.
let bridge = RunnerBridge()
check(bridge.driveUsesFolder, "the test bridge is a folder drive")
let picked = ProcessInfo.processInfo.environment["VPOD_PICKED"]!
check(!bridge.driveAvailable(), "a place that was never prepared is not available")

// Re-point to a picked place: the stub init creates it, the path follows.
var res = bridge.reapplyDriveLocation(picked)
check(res.ok && (res.json["store"] as? Bool) == true, "a picked location inits its store")
check(bridge.diskPath == picked, "the selected folder itself is the drive")
check(bridge.driveAvailable(), "a prepared store drive is available")
check(UserDefaults.standard.string(forKey: RunnerBridge.storeLocationKey(dataDir: bridge.dataDir)) == picked,
      "the re-pointed location is saved like onboarding saves it")

// 3. The vanish watcher: a running stand-in guest stops once, notices first.
var notices: [(kind: String, phase: String, effect: String)] = []
var removedFired = 0
bridge.onRestartNotice = { n in
    notices.append((n.kind.rawValue, n.phase.rawValue, n.effect.rawValue))
}
bridge.onDriveRemoved = { removedFired += 1 }

func waitFor(_ cond: @autoclosure () -> Bool, _ what: String, seconds: Double = 15) {
    let end = Date().addingTimeInterval(seconds)
    while !cond() {
        if Date() > end { print("FAIL: \(what)"); failures += 1; bridge.stop(); return }
        RunLoop.main.run(until: Date().addingTimeInterval(0.05))
    }
    print("ok   \(what)")
}

let systemBeforeRemoval = bridge.activeSystem
bridge.start()
waitFor(bridge.isRunning, "the stand-in guest boots on the picked drive")

// Eject: the place disappears under the running guest.
try? FileManager.default.removeItem(atPath: picked)
waitFor(removedFired == 1, "the watcher stops the guest and offers re-onboarding once")
check(!bridge.isRunning, "the guest is stopped after the removal")
check(removedFired == 1, "the removal offer fired exactly once")
check(notices.count == 2 && notices[0].phase == "before" && notices[1].phase == "done",
      "the removal announced before and after the stop")
check(notices.allSatisfy { $0.kind == "drive-removed" && $0.effect == "stop" },
      "both notices are drive-removed stops")

// 4. Re-onboarding after the removal: back to vPod's folder, or pick again —
// nothing erased, the firmware choice untouched.
res = bridge.reapplyDriveLocation(nil)
check(res.ok, "returning to vPod's own folder succeeds")
check(bridge.storeLocation == nil, "no store location after the default")
check(bridge.diskPath == bridge.dataDir + "/Drive", "the default drive is the app's own folder")
check(bridge.driveAvailable(), "the default folder exists after the switch")
check(UserDefaults.standard.string(forKey: RunnerBridge.storeLocationKey(dataDir: bridge.dataDir)) == nil,
      "the saved choice is cleared with the default")

res = bridge.reapplyDriveLocation(picked)
check(res.ok && bridge.driveAvailable(), "picking the place again re-creates the store")
check(bridge.activeSystem == systemBeforeRemoval, "the removal never touched the firmware choice")

UserDefaults.standard.removeObject(forKey: RunnerBridge.storeLocationKey(dataDir: bridge.dataDir))
if failures > 0 { print("test-drive-recovery: FAIL (\(failures))"); exit(1) }
print("test-drive-recovery: PASS")
