#!/bin/sh
# Type-checks all iOS Swift sources and runs host unit tests for the shared
# input, capacitive wheel, 3 s floating wheel overlay, adaptive pose / 240p,
# backlight policy, MediaSession -> Mikey bridge, CarPlay dock broker,
# VPOD_EMU_MODE / W^X fallback, VDISK, and VPOD_STORE_BUILD Developer Menu.
set -eu

DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
SRC="$DIR/VpodIOS"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

swiftc -warnings-as-errors -typecheck \
    "$SRC/VpodInput.swift" \
    "$SRC/VpodMediaSession.swift" \
    "$SRC/VpodCarPlayScene.swift" \
    "$SRC/VpodOverlayView.swift"

cat >"$TMP/main.swift" <<'EOF'
import Foundation

func check(_ cond: @autoclosure () -> Bool, _ msg: String) {
    if !cond() {
        fputs("FAIL: \(msg)\n", stderr)
        exit(1)
    }
}

// 1. Real capacitive @xx wheel + thumb-wiggle + & lift
check(String(bytes: VpodKeyByte.touchPositionBytes(0), encoding: .utf8) == "@00", "pos 0")
check(String(bytes: VpodKeyByte.touchPositionBytes(30), encoding: .utf8) == "@1e", "pos 30")
check(String(bytes: VpodKeyByte.touchPositionBytes(60), encoding: .utf8) == "@3c", "pos 60")
check(String(bytes: VpodKeyByte.touchPositionBytes(90), encoding: .utf8) == "@5a", "pos 90")
check(VpodCapacitiveWheel.position(centerX: 100, centerY: 100, x: 100, y: 20) == 0, "12 o'clock")
check(VpodCapacitiveWheel.position(centerX: 100, centerY: 100, x: 180, y: 100) == 30, "3 o'clock")
check(VpodCapacitiveWheel.position(centerX: 100, centerY: 100, x: 100, y: 180) == 60, "6 o'clock")
check(VpodCapacitiveWheel.position(centerX: 100, centerY: 100, x: 20, y: 100) == 90, "9 o'clock")

let cap = VpodCapacitiveWheel()
cap.begin(centerX: 100, centerY: 100, x: 100, y: 20)
check(cap.move(x: 101, y: 20).isEmpty, "below drag threshold stays tap")
let wiggle1 = cap.move(x: 106, y: 20) // crosses threshold -> emits @00 + new pos
check(wiggle1.count >= 6 && wiggle1[0] == UInt8(ascii: "@"), "drag emits @xx")
let wiggleBack = cap.move(x: 100, y: 20)
check(String(bytes: wiggleBack, encoding: .utf8) == "@00", "thumb wiggle hops back to @00")
let lift = cap.end()
check(lift.wasDrag && lift.bytes == [VpodKeyByte.touchLift], "end emits & lift")

// Stationary tap does not emit lift
cap.begin(centerX: 100, centerY: 100, x: 100, y: 20)
let tapEnd = cap.end()
check(!tapEnd.wasDrag && tapEnd.bytes.isEmpty, "tap stays tap")

// 2. Floating ~3 s re-anchoring virtual scrollwheel overlay + offset cue
var fw = VpodFloatingWheelState()
fw.reanchor(atX: 200, y: 400, now: 10.0, viewportWidth: 390, viewportHeight: 844)
check(fw.isVisible && fw.anchorX == 200 && fw.anchorY == 400, "reanchor sets center")
check(fw.hasFingerCue && fw.fingerCueY < 400, "cue offset away from finger")
fw.updateFingerCue(touchX: 260, touchY: 400, now: 10.5)
check(fw.fingerCueX > 260, "cue stays offset outward away from finger")
fw.endTouch(now: 11.0)
check(fw.tick(now: 13.4) && fw.isVisible, "still visible before 3 s")
check(fw.tick(now: 13.8) && fw.alpha < fw.restingAlpha, "fading in final 0.5 s")
check(!fw.tick(now: 14.0) && !fw.isVisible && fw.alpha == 0, "hidden after 3 s idle")

// 3. Adaptive poses + legacy 240p 1:1 rule
let legacy = VpodLayoutMetrics.compute(pixelWidth: 320, pixelHeight: 240)
check(legacy.pose == .legacy240p && legacy.displayScale == 1.0 && !legacy.showChrome && !legacy.useNearestNeighbor && legacy.fullScreenWheel, "240p 1:1 rule")
let compact = VpodLayoutMetrics.compute(pixelWidth: 720, pixelHeight: 720)
check(compact.pose == .compactFullScreen && compact.showAssistiveTouch && compact.fullScreenWheel, "compact pose")
let duo = VpodLayoutMetrics.compute(pixelWidth: 1170, pixelHeight: 1600, isDualScreen: true)
check(duo.pose == .duoDualPane && duo.showChrome, "iPhone Duo dual-pane")
let portrait = VpodLayoutMetrics.compute(pixelWidth: 1170, pixelHeight: 2532)
check(portrait.pose == .portraitFascia && portrait.showChrome && !portrait.showAssistiveTouch, "portrait fascia")

// 4. EVENT_BACKLIGHT phone brightness vs non-phone 100% + low hint
let phoneDim = VpodBacklightState.evaluate(guestLevel: 4, isPhone: true)
check(phoneDim.hostScreenBrightness < 0.2 && !phoneDim.showsLowBacklightHint, "phone drives brightness")
let phoneZero = VpodBacklightState.evaluate(guestLevel: 0, isPhone: true)
check(phoneZero.hostScreenBrightness == 0.05, "phone dim floor")
let ipadDim = VpodBacklightState.evaluate(guestLevel: 4, isPhone: false)
check(ipadDim.hostScreenBrightness == 1.0 && ipadDim.showsLowBacklightHint, "non-phone 100% + low hint")
let ipadBright = VpodBacklightState.evaluate(guestLevel: 24, isPhone: false)
check(!ipadBright.showsLowBacklightHint, "non-phone bright hides hint")
check(VpodBacklightState.volumeGain(packedCb: 0xffff) == 0.0, "muted volume gain")
check(VpodBacklightState.volumeGain(packedCb: 0) == 1.0, "0 dB volume gain")

// 5. MPNowPlaying / MPRemoteCommand -> Mikey bridge + CarPlay dock broker
var sentBytes: [[UInt8]] = []
let media = VpodMediaSessionBridge { sentBytes.append($0) }
media.activate()
check(media.isActive, "media active")
media.dispatch(.play)
media.dispatch(.nextTrack)
media.dispatch(.previousTrack)
check(sentBytes == [
    [VpodKeyByte.playDown, VpodKeyByte.playUp],
    [VpodKeyByte.rightDown, VpodKeyByte.rightUp],
    [VpodKeyByte.leftDown, VpodKeyByte.leftUp]
], "Mikey key bytes")

let broker = VpodCarPlayDockBroker(mediaSession: media, tracks: [
    VpodCarPlayTrack(id: "t1", title: "Track One", artist: "Artist", album: "Album", durationSeconds: 210)
])
check(broker.rootCategories().contains(.nowPlaying) && broker.rootCategories().contains(.songs), "CarPlay categories")
let picked = broker.selectTrack(id: "t1")
check(picked?.id == "t1" && media.nowPlaying.title == "Track One" && media.nowPlaying.isPlaying, "CarPlay track select")

// 6. VPOD_EMU_MODE, W^X fallback (VPOD_NO_JIT=1), VDISK, VPOD_STORE_BUILD + Developer Menu
let cfgDirect = VpodRunnerConfig(mode: .performance, flavour: .sideload, folderDrivePath: "/var/mobile/vPod", firmwarePartitionPath: "/var/mobile/Firmware-38.9.0.5")
let envDirect = cfgDirect.runnerEnvironment()
check(envDirect["VPOD_EMU_MODE"] == "performance" && envDirect["VPOD_MODE"] == "performance", "emu mode performance")
check(envDirect["VPOD_CLASSIC_RAM_MB"] == "96" && envDirect["VPOD_NO_JIT"] == "1", "W^X interp fallback")
check(envDirect["VDISK"] == "/var/mobile/vPod" && envDirect["VDISK_FIRMWARE"] == "/var/mobile/Firmware-38.9.0.5", "VDISK env")
check(envDirect["VPOD_STORE_BUILD"] == "0", "sideload build flag")

let cfgAcc = VpodRunnerConfig(mode: .accurate, flavour: .storeCompliant, folderDrivePath: "/var/mobile/vPod")
let envAcc = cfgAcc.runnerEnvironment()
check(envAcc["VPOD_EMU_MODE"] == "accurate" && envAcc["VPOD_CLASSIC_RAM_MB"] == "64" && envAcc["VPOD_STORE_BUILD"] == "1", "accurate store config")

let storeInput = VpodInput(flavour: .storeCompliant, isPhone: true)
check(storeInput.flavour.displayName == "Rockbox UI Simulator" && storeInput.system == .rockbox, "store defaults to Rockbox")
check(!storeInput.availableSystems.contains(.repriseOS) && !storeInput.availableSystems.contains(.osos), "store hides Apple fw")
check(VpodDeveloperImporter.classifyZip(entries: ["Reprise/Games/asphalt4.ipg"]) == .repriseGames, "games zip")
check(VpodDeveloperImporter.classifyZip(entries: [".rockbox/rockbox.bin"]) == .rockboxFork, "rockbox fork zip")
check(storeInput.handleDeveloperZip(entries: ["osos.bin", "Firmware-38.9.0.5"]) == .decryptedClassic205Firmware, "decrypted 2.0.5 zip")
check(storeInput.devUnlocked && storeInput.availableSystems.contains(.repriseOS), "developer menu unlock")

// IPE1 EVENT_BACKLIGHT dispatch
let blHdr: [UInt8] = [0x49, 0x50, 0x45, 0x31, 0x03, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0, 0, 0, 0]
if let ev = VpodFrameEvent.parse(header16: blHdr) {
    storeInput.apply(event: ev)
    media.applyBacklightAndVolume(from: storeInput)
    check(storeInput.backlight.guestLevel == 6 && media.lastAppliedBrightness < 0.25, "IPE1 backlight applied")
} else {
    check(false, "parse IPE1 backlight")
}

print("ios-model-self-test: PASS (wheel=@xx, floating=3s, poses=4, backlight=phone+tablet, mikey+carplay=ok, store+dev=ok)")
EOF

swiftc -warnings-as-errors \
    "$SRC/VpodInput.swift" \
    "$SRC/VpodMediaSession.swift" \
    "$SRC/VpodCarPlayScene.swift" \
    "$SRC/VpodOverlayView.swift" \
    "$TMP/main.swift" \
    -o "$TMP/ios-self-test"

"$TMP/ios-self-test"
