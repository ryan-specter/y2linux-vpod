// test-gaming-extras.swift: checks the macOS Gaming Extras host contract
// (docs/GAMING-EXTRAS.md) without booting a guest: the persisted toggle and
// its per-build default, the runner command file and the gx.state parser.
// Run through test-gaming-extras.sh (it compiles this twice: regular and
// vPod Play).

import Foundation

var failures = 0
func check(_ cond: Bool, _ what: String) {
    if cond { print("ok   \(what)") } else { print("FAIL \(what)"); failures += 1 }
}

#if VPOD_PLAY
let isPlay = true
#else
let isPlay = false
#endif

let suiteName = "org.vpod.test.gaming.\(getpid())"
let defaults = UserDefaults(suiteName: suiteName)!
defer { defaults.removePersistentDomain(forName: suiteName) }

// 1. Toggle default: ON in vPod Play, OFF in regular vPod until enabled.
check(GamingExtrasSettings.isEnabled(defaults) == isPlay,
      "toggle default is \(isPlay ? "ON (vPod Play)" : "OFF (regular vPod)")")
GamingExtrasSettings.setEnabled(true, defaults)
check(GamingExtrasSettings.isEnabled(defaults), "toggle ON persists in UserDefaults")
let reread = UserDefaults(suiteName: suiteName)!
check(GamingExtrasSettings.isEnabled(reread), "toggle ON is read back from a new instance")
GamingExtrasSettings.setEnabled(false, defaults)
check(!GamingExtrasSettings.isEnabled(reread), "toggle OFF persists")
if isPlay {
    // Explicit OFF must win over the Play default.
    check(!GamingExtrasSettings.isEnabled(reread), "vPod Play: the user can still turn it OFF")
}
GamingExtrasSettings.setEnabled(true, defaults)

// 2. Command lines and the atomic command file.
check(GamingCommand.line(seq: 1, verb: "pause") == "1 pause\n", "pause command line")
check(GamingCommand.line(seq: 12, verb: "save", arg: "slot1") == "12 save slot1\n", "save command line")
check(GamingCommand.line(seq: 3, verb: "rewind", arg: "on") == "3 rewind on\n", "rewind command line")

let tmpDir = NSTemporaryDirectory() + "vpod-gaming-test-\(getpid())/"
try? FileManager.default.createDirectory(atPath: tmpDir, withIntermediateDirectories: true)
defer { try? FileManager.default.removeItem(atPath: tmpDir) }

var seq = 0
seq = GamingCommand.send("pause", to: tmpDir, seq: seq)
seq = GamingCommand.send("save", "quick", to: tmpDir, seq: seq)
check(seq == 2, "sequence counter advances per command")
let cmdText = (try? String(contentsOfFile: tmpDir + "gx.cmd", encoding: .utf8)) ?? ""
check(cmdText == "2 save quick\n", "the command file holds the newest command")
check(!FileManager.default.fileExists(atPath: tmpDir + "gx.cmd.tmp"), "no temporary command file is left behind")

// 3. gx.state parsing and the summary line.
let stateText = """
enabled=1
paused=1
seq=2
last=saved quick
game=reprise
interval_ms=1000
rewind_frames=30
rewind_bytes=15728640
rewind_span_ms=30000
capture_us=5200
guest_us=55723000000
pause_us=55722000000
slots=quick,slot1
"""
let st = GamingState(text: stateText)
check(st != nil, "gx.state parses")
check(st?.enabled == true && st?.paused == true, "enabled and paused flags")
check(st?.last == "saved quick", "last action message")
check(st?.slots == ["quick", "slot1"], "slot list")
check(st?.rewindFrames == 30 && st?.rewindSpanMs == 30000, "rewind ring size and span")
check(st?.summary == "Paused · 30s rewind", "summary line for the status bar")
check(GamingState(text: "no equals signs here\n") == nil, "a file without enabled= is not a state")
var live = GamingState()
live.enabled = true
live.rewindFrames = 12
live.rewindSpanMs = 12000
check(live.summary == "12s rewind", "live (unpaused) summary")

// 4. Slot names the runner accepts.
check(GamingCommand.validSlot("quick"), "quick is a valid slot")
check(GamingCommand.validSlot("slot_2-a"), "slot_2-a is a valid slot")
check(!GamingCommand.validSlot(""), "empty slot name rejected")
check(!GamingCommand.validSlot("../escape"), "path escape rejected")
check(!GamingCommand.validSlot("Upper"), "uppercase rejected")
check(!GamingCommand.validSlot(String(repeating: "a", count: 25)), "over-long slot name rejected")

// 5. Missing state file reads as nil (runner not started yet).
check(GamingCommand.readState(from: tmpDir + "missing/") == nil, "missing gx.state reads nil")

print(failures == 0 ? "ALL PASS (\(isPlay ? "play" : "regular"))" : "\(failures) FAILED")
exit(failures == 0 ? 0 : 1)
