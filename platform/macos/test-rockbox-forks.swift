// test-rockbox-forks.swift: host-level checks for the Rockbox fork-switch
// warning on an actual iPod Classic and for the runner exit explanations.
// Compiled standalone with Sources/VpodMac/RockboxForkGuard.swift.
import Foundation

func check(_ cond: Bool, _ msg: String) {
    if !cond {
        FileHandle.standardError.write(("FAIL: " + msg + "\n").data(using: .utf8)!)
        exit(1)
    }
}

let warn = RockboxForkGuard.forkSwitchWarning(picked: "rockpod", detected: "podbox", realIpod: true)
check(warn != nil, "switching to another fork on a real iPod must warn")
check(warn!.contains("iPod Classic") && warn!.contains("Application Support"),
      "warning names the iPod and the recommended location")
check(warn!.contains("may replace Rockbox settings or files on the iPod"),
      "warning states the stakes on the iPod")
check(RockboxForkGuard.forkSwitchWarning(picked: "podbox", detected: "podbox", realIpod: true) == nil,
      "the fork the iPod already runs does not warn")
check(RockboxForkGuard.forkSwitchWarning(picked: "rockbox", detected: "podbox", realIpod: true) == nil,
      "the Rockbox entry boots the iPod's own build, no warning")
check(RockboxForkGuard.forkSwitchWarning(picked: "podbox", detected: "rockbox", realIpod: true) != nil,
      "adding a fork to a stock-Rockbox iPod warns")
check(RockboxForkGuard.forkSwitchWarning(picked: "podbox", detected: "podbox", realIpod: false) == nil,
      "a vPod drive never warns")
check(RockboxForkGuard.forkSwitchWarning(picked: "reprise", detected: "podbox", realIpod: true) == nil,
      "non-Rockbox guests never warn")
check(RockboxForkGuard.updateWarning(realIpod: true) != nil && RockboxForkGuard.updateWarning(realIpod: false) == nil,
      "update warning only on a real iPod")
let e1 = RockboxForkGuard.explainExit(1, lastRunnerLine: "runner: cannot build the disk from /Volumes/X/.vpod-store/drive",
                                      diskPath: "/Volumes/X/.vpod-store/drive")
check(e1.contains("Drive folder unavailable") && e1.contains("/Volumes/X"), "exit 1 missing drive is explained: \(e1)")
let e2 = RockboxForkGuard.explainExit(78, lastRunnerLine: "rockbox root: .rockbox-podbox: .rockbox is missing from the vPod drive; it will not be started on the stock /.rockbox",
                                      diskPath: "/tmp/d")
check(e2.contains("Rockbox fork folder is missing"), "exit 78 is explained: \(e2)")
let e3 = RockboxForkGuard.explainExit(1, lastRunnerLine: nil, diskPath: "/tmp/d")
check(e3.contains("Guest exited (1)"), "exit 1 without a log line is still explained")
let e4 = RockboxForkGuard.explainExit(0, lastRunnerLine: nil, diskPath: "/tmp/d")
check(e4 == "Guest exited (0)", "a clean exit keeps the plain line")
print("test-rockbox-forks (swift): PASS")
