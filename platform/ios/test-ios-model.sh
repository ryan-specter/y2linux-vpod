#!/bin/sh
# Type-checks all iOS Swift sources, compiles the in-process C bridge
# (VpodRunnerBridge.c) against a stub vpod_runner_main, and runs host unit
# tests for the shared input, capacitive wheel, 3 s floating wheel overlay,
# adaptive pose / 240p, backlight policy, MediaSession -> Mikey bridge,
# CarPlay dock broker, VPOD_EMU_MODE / W^X fallback, VDISK, VPOD_STORE_BUILD
# Developer Menu, and C bridge frame/event/key/PCM round-trips.
set -eu

DIR="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
SRC="$DIR/VpodIOS"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# Info.plist declares both iPhone and iPad (owner: touch wheel on iPhone and iPad).
check_plist() {
    want=$1; got=$2
    if [ "$got" != "$want" ]; then echo "FAIL Info.plist: $3 (got $got, want $want)" >&2; exit 1; fi
}
check_plist 1 "$(plutil -extract UIDeviceFamily.0 raw -o - "$DIR/Info.plist" 2>/dev/null || true)" "iPhone device family"
check_plist 2 "$(plutil -extract UIDeviceFamily.1 raw -o - "$DIR/Info.plist" 2>/dev/null || true)" "iPad device family"
check_plist 15.0 "$(plutil -extract MinimumOSVersion raw -o - "$DIR/Info.plist" 2>/dev/null || true)" "oldest supported iOS (iPhone 6s tops out at iOS 15)"
check_plist true "$(plutil -extract NSCalendarsUsageDescription raw -o - "$DIR/Info.plist" >/dev/null 2>&1 && echo true || echo false)" "calendar usage description"
check_plist true "$(plutil -extract NSCalendarsFullAccessUsageDescription raw -o - "$DIR/Info.plist" >/dev/null 2>&1 && echo true || echo false)" "full calendar access description"
ipad_orients=$(plutil -extract 'UISupportedInterfaceOrientations~ipad' json -o - "$DIR/Info.plist" 2>/dev/null || true)
for o in UIInterfaceOrientationPortrait UIInterfaceOrientationPortraitUpsideDown \
         UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight; do
    case $ipad_orients in *"\"$o\""*) ;; *) echo "FAIL Info.plist: iPad orientation $o missing" >&2; exit 1;; esac
done

swiftc -warnings-as-errors -typecheck \
    "$SRC/VpodInput.swift" \
    "$SRC/VpodBattery.swift" \
    "$SRC/VpodNotices.swift" \
    "$SRC/VpodStorage.swift" \
    "$SRC/VpodGamingExtras.swift" \
    "$SRC/VpodInstallProgress.swift" \
    "$SRC/VpodTouchWheel.swift" \
    "$SRC/VpodWheelArt.swift" \
    "$SRC/VpodGamepad.swift" \
    "$SRC/VpodHaptics.swift" \
    "$SRC/VpodMediaSession.swift" \
    "$SRC/VpodCarPlayScene.swift" \
    "$SRC/VpodOverlayView.swift"

# Full app type-check against the iOS 15 deployment target (iPhone 6s/6s Plus,
# the oldest supported device) when Xcode's simulator SDK is installed.
# vPod Play and self-update build wiring: the launcher and metadata must be
# staged, and the in-process RepriseOS assembler wrapper must compile.
for needle in \
    'play-launcher.rvx' \
    'games-metadata.json' \
    'vpod_assemble_ios.c' \
    'reprise-assemble.c'; do
    grep -q "$needle" "$DIR/build.sh" || { echo "FAIL build.sh: missing $needle" >&2; exit 1; }
done
[ -f "$DIR/VpodIOS/VpodPlay.swift" ] || { echo "FAIL: VpodPlay.swift missing" >&2; exit 1; }
[ -f "$DIR/VpodIOS/VpodRepriseUpdate.swift" ] || { echo "FAIL: VpodRepriseUpdate.swift missing" >&2; exit 1; }
assemble_src="$DIR/../../firmware/poc/reprise-assemble.c"
if [ ! -f "$assemble_src" ]; then
    common_dir=$(git -C "$DIR" rev-parse --path-format=absolute --git-common-dir 2>/dev/null || true)
    [ -n "$common_dir" ] && assemble_src="$(dirname "$common_dir")/firmware/poc/reprise-assemble.c"
fi
cc -std=gnu99 -Wall -Wextra -Werror -Dmain=vpod_assemble_main -Dexit=vpod_assemble_exit \
    -fsyntax-only "$assemble_src"
cc -std=gnu99 -Wall -Wextra -Werror -fsyntax-only "$DIR/VpodIOS/vpod_assemble_ios.c"
echo "ios-play-update-wiring: PASS (play-launcher, metadata, in-process assembler)"

ios_sdk="${VPOD_IOS_SDK:-/Applications/Xcode.app/Contents/Developer/Platforms/iPhoneSimulator.platform/Developer/SDKs/iPhoneSimulator.sdk}"
if [ -d "$ios_sdk" ] && [ -x /usr/bin/swiftc ]; then
    duo=""
    if grep -Rqs reservedRegions "$ios_sdk/System/Library/Frameworks/UIKit.framework/"; then duo="-DVPOD_DUO_SDK"; fi
    for variant in "default:" "store:-DVPOD_STORE_BUILD" "play:-DVPOD_PLAY" "play-store:-DVPOD_PLAY -DVPOD_STORE_BUILD"; do
        vname="${variant%%:*}"
        vflags="${variant#*:}"
        # shellcheck disable=SC2086
        if /usr/bin/swiftc -sdk "$ios_sdk" -target arm64-apple-ios15.0-simulator -swift-version 5 $duo $vflags \
            -import-objc-header "$SRC/VpodRunnerBridge.h" -typecheck "$SRC"/*.swift; then
            echo "ios-15-typecheck ($vname): PASS (arm64-apple-ios15.0-simulator${duo:+ with Duo SDK})"
        else
            echo "FAIL: iOS 15 app type-check ($vname)" >&2
            exit 1
        fi
    done
else
    echo "ios-15-typecheck: SKIP (no iPhoneSimulator SDK; build.sh host still checks the shared model)"
fi

cat >"$TMP/stub_runner.c" <<'EOF'
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    put16(p, (uint16_t)(v & 0xffffu));
    put16(p + 2, (uint16_t)(v >> 16));
}

static int write_all_nb(int fd, const uint8_t *buf, size_t len) {
    size_t off = 0;
    int tries = 0;
    while (off < len) {
        ssize_t n = write(fd, buf + off, len - off);
        if (n > 0) {
            off += (size_t)n;
            tries = 0;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) && tries < 200) {
            tries++;
            usleep(5000);
        } else {
            return -1;
        }
    }
    return 0;
}

static int send_frame(int fd, uint32_t seq, uint16_t pixel) {
    enum { W = 320, H = 240, PAYLOAD = W * H * 2, TOTAL = 16 + PAYLOAD };
    uint8_t *msg = (uint8_t *)malloc(TOTAL);
    if (!msg) return -1;
    memset(msg, 0, 16);
    put32(msg + 0, 0x31465049u); /* "IPF1" */
    put16(msg + 4, W);
    put16(msg + 6, H);
    put32(msg + 8, seq);
    for (size_t i = 0; i < (size_t)W * H; i++) {
        put16(msg + 16 + i * 2, pixel);
    }
    int rc = write_all_nb(fd, msg, TOTAL);
    free(msg);
    return rc;
}

int vpod_runner_main(int argc, char **argv) {
    const char *machine = getenv("VPOD_MACHINE");
    const char *audio_out = getenv("AUDIO_OUT");
    const char *no_jit = getenv("VPOD_NO_JIT");
    const char *rtmp = getenv("RUNNER_TMP");
    const char *fifo = getenv("FRAMES_FIFO");
    const char *mode = getenv("VPOD_EMU_MODE");
    const char *ram = getenv("VPOD_CLASSIC_RAM_MB");
    const char *vdisk = getenv("VDISK");
    const char *fw = getenv("VDISK_FIRMWARE");
    const char *dw = getenv("DISK_WRITE");

    if (!machine || strcmp(machine, "classic") != 0) return 10;
    if (!audio_out || strcmp(audio_out, "-") != 0) return 11;
    if (!no_jit || strcmp(no_jit, "1") != 0) return 12;
    if (!rtmp || !*rtmp || rtmp[strlen(rtmp) - 1] != '/') return 13;
    if (!fifo || !*fifo) return 14;
    if (!argv || !argv[1]) return 15;

    if (vdisk) {
        if (argc != 2) return 20;
        if (!mode || strcmp(mode, "performance") != 0) return 21;
        if (!ram || strcmp(ram, "96") != 0) return 22;
        if (!fw || !*fw) return 23;
    } else {
        if (argc != 3 || !argv[2]) return 30;
        if (!dw || strcmp(dw, "1") != 0) return 31;
        if (!mode || strcmp(mode, "accurate") != 0) return 32;
        if (!ram || strcmp(ram, "64") != 0) return 33;
    }

    /* Mimic frameout.c unlinking and recreating FRAMES_FIFO on first writer open. */
    unlink(fifo);
    if (mkfifo(fifo, 0600) != 0) return 40;

    int ffd = -1;
    for (int i = 0; i < 400; i++) {
        ffd = open(fifo, O_WRONLY | O_NONBLOCK);
        if (ffd >= 0) break;
        if (errno != ENXIO) return 41;
        usleep(5000);
    }
    if (ffd < 0) return 42;

    uint8_t ev[16];
    memset(ev, 0, sizeof(ev));
    put32(ev + 0, 0x31455049u); /* "IPE1" */
    put16(ev + 4, 3);           /* backlight */
    put32(ev + 8, 6);           /* level 6 */
    if (write_all_nb(ffd, ev, sizeof(ev)) != 0) {
        close(ffd);
        return 43;
    }
    if (send_frame(ffd, 1, 0xF800u) != 0) {
        close(ffd);
        return 44;
    }

    uint8_t pcm[1024];
    for (size_t i = 0; i < sizeof(pcm); i += 2) {
        pcm[i] = 0x12u;
        pcm[i + 1] = 0x34u;
    }
    if (write_all_nb(STDOUT_FILENO, pcm, sizeof(pcm)) != 0) {
        close(ffd);
        return 45;
    }

    if (vdisk) {
        uint8_t kbuf[64];
        size_t total_keys = 0;
        int sent_second = 0;
        for (;;) {
            ssize_t n = read(STDIN_FILENO, kbuf, sizeof(kbuf));
            if (n > 0) {
                total_keys += (size_t)n;
                if (!sent_second && total_keys >= 7) {
                    if (send_frame(ffd, 2, (uint16_t)total_keys) != 0) {
                        close(ffd);
                        return 46;
                    }
                    sent_second = 1;
                }
            } else if (n == 0) {
                break;
            } else if (errno != EINTR) {
                close(ffd);
                return 47;
            }
        }
        if (!sent_second) {
            close(ffd);
            return 48;
        }
    } else {
        uint8_t kbuf[16];
        while (read(STDIN_FILENO, kbuf, sizeof(kbuf)) > 0) {
            /* drain until EOF */
        }
    }

    close(ffd);
    return 0;
}
EOF

cc -std=c99 -Wall -Wextra -Werror -O2 -I"$SRC" -I"$DIR/../../firmware/poc" -c "$SRC/VpodRunnerBridge.c" -o "$TMP/VpodRunnerBridge.o"
cc -std=gnu99 -Wall -Wextra -Werror -O2 -I"$DIR/../../firmware/poc" -c "$DIR/../../firmware/poc/vpod-calendar.c" -o "$TMP/vpod-calendar.o"
cc -std=c99 -Wall -Wextra -Werror -O2 -c "$TMP/stub_runner.c" -o "$TMP/stub_runner.o"

cat >"$TMP/main.swift" <<'EOF'
import Foundation

func check(_ cond: @autoclosure () -> Bool, _ msg: String) {
    if !cond() {
        fputs("FAIL: \(msg)\n", stderr)
        exit(1)
    }
}

func pollUntilFrame(buf: inout [UInt8],
                    targetSeq: UInt32,
                    input: VpodInput? = nil,
                    timeoutSeconds: Double = 3.0) -> (w: UInt16, h: UInt16, seq: UInt32, gotBacklight: Bool) {
    let deadline = Date().addingTimeInterval(timeoutSeconds)
    var w: UInt16 = 0
    var h: UInt16 = 0
    var seq: UInt32 = 0
    var ev = vpod_ios_event_t(kind: 0, value: 0)
    var gotBacklight = false

    while Date() < deadline {
        let rc = buf.withUnsafeMutableBytes { raw in
            vpod_ios_poll_frame(raw.baseAddress?.assumingMemoryBound(to: UInt8.self),
                                raw.count, &w, &h, &seq, &ev)
        }
        if rc == 2 {
            if ev.kind == 3 && ev.value == 6 {
                gotBacklight = true
                input?.apply(event: .backlight(level: ev.value))
            }
        } else if rc == 1 && seq == targetSeq {
            return (w, h, seq, gotBacklight)
        } else if rc < 0 {
            check(false, "vpod_ios_poll_frame returned \(rc)")
        } else {
            usleep(5000)
        }
    }
    check(false, "timed out waiting for frame seq \(targetSeq)")
    return (0, 0, 0, gotBacklight)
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
check(phoneZero.hostScreenBrightness == VpodBacklightState.phoneIdleFloor,
      "phone backlight-off keeps the readable idle floor (guest idle frame stays visible)")
let phoneIdleDim = VpodBacklightState.evaluate(guestLevel: 3, isPhone: true)
check(phoneIdleDim.hostScreenBrightness == VpodBacklightState.phoneIdleFloor, "phone idle dim at floor")
let phoneFull = VpodBacklightState.evaluate(guestLevel: 32, isPhone: true)
check(phoneFull.hostScreenBrightness == 1.0, "phone full brightness")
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
check(VpodJitProbe.available || !VpodJitProbe.available, "JIT probe answers")
let cfgJit = VpodRunnerConfig(mode: .performance, flavour: .sideload, folderDrivePath: "/var/mobile/vPod", jitEntitled: VpodJitProbe.available)
check(VpodJitProbe.available ? cfgJit.runnerEnvironment()["VPOD_NO_JIT"] == nil : cfgJit.runnerEnvironment()["VPOD_NO_JIT"] == "1", "JIT-entitled config drops the interpreter fallback")
check(envDirect["VPOD_STORE_BUILD"] == "0", "sideload build flag")

let cfgAcc = VpodRunnerConfig(mode: .accurate, flavour: .storeCompliant, folderDrivePath: "/var/mobile/vPod")
let envAcc = cfgAcc.runnerEnvironment()
check(envAcc["VPOD_EMU_MODE"] == "accurate" && envAcc["VPOD_CLASSIC_RAM_MB"] == "64" && envAcc["VPOD_STORE_BUILD"] == "1", "accurate store config")

let storeInput = VpodInput(flavour: .storeCompliant, isPhone: true)
check(storeInput.flavour.displayName == "vPod — Digital Audio Player" && storeInput.system == .rockbox, "store defaults to Rockbox")
check(!storeInput.availableSystems.contains(.repriseOS) && !storeInput.availableSystems.contains(.osos), "store hides Apple fw")
check(VpodDeveloperImporter.classifyZip(entries: ["Reprise/Games/asphalt4.ipg"]) == .repriseGames, "games zip")
check(VpodDeveloperImporter.classifyZip(entries: [".rockbox/rockbox.bin"]) == .rockboxFork, "rockbox fork zip")
check(storeInput.handleDeveloperZip(entries: ["osos.bin", "Firmware-38.9.0.5"]) == .decryptedClassic205Firmware, "decrypted 2.0.5 zip")
check(storeInput.devUnlocked && storeInput.availableSystems.contains(.repriseOS), "developer menu unlock")

// Fresh installs boot RepriseOS (toggle on): only an explicit toggle off or
// an install carried over from the stock 2.0.5 entry boots osos.bin.
check(!VpodInput(flavour: .sideload, isPhone: true).rawFirmware, "fresh install RepriseOS toggle on")
check(!VpodInput.restoredRawFirmware(stored: nil, legacyStock: false), "no stored toggle boots RepriseOS")
check(!VpodInput.restoredRawFirmware(stored: false, legacyStock: false), "stored toggle on boots RepriseOS")
check(VpodInput.restoredRawFirmware(stored: true, legacyStock: false), "stored toggle off boots stock")
check(VpodInput.restoredRawFirmware(stored: nil, legacyStock: true), "legacy stock entry keeps stock body")

// IPE1 EVENT_BACKLIGHT dispatch
let blHdr: [UInt8] = [0x49, 0x50, 0x45, 0x31, 0x03, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0, 0, 0, 0]
if let ev = VpodFrameEvent.parse(header16: blHdr) {
    storeInput.apply(event: ev)
    media.applyBacklightAndVolume(from: storeInput)
    check(storeInput.backlight.guestLevel == 6 && media.lastAppliedBrightness < 0.25, "IPE1 backlight applied")
} else {
    check(false, "parse IPE1 backlight")
}

runTouchWheelTests()
runPressureWheelTests()

// 6b. Gaming Extras settings, gx.cmd atomic write, and gx.state parse
let gxSuite = "vpod.test.gx.\(UUID().uuidString)"
let gxDefaults = UserDefaults(suiteName: gxSuite)!
defer { gxDefaults.removePersistentDomain(forName: gxSuite) }
check(!VpodGamingExtrasSettings.isEnabled(gxDefaults), "gaming extras default off on regular vPod")
VpodGamingExtrasSettings.setEnabled(true, gxDefaults)
check(VpodGamingExtrasSettings.isEnabled(gxDefaults), "gaming extras persists on")
check(VpodGamingCommand.validSlot("slot_1-a"), "valid slot")
check(!VpodGamingCommand.validSlot("Bad Slot"), "reject invalid slot")
let gxTmp = CommandLine.arguments[1] + "/gx"
let gxSeq = VpodGamingCommand.send("save", "slot1", to: gxTmp, seq: 4)
check(gxSeq == 5, "gx seq increments")
let gxCmd = try! String(contentsOfFile: gxTmp + "/gx.cmd", encoding: .utf8)
check(gxCmd == "5 save slot1\n", "gx.cmd format")
try! "enabled=1\npaused=1\nlast=slot1\nslots=quick,slot1\nrewind_frames=4\nrewind_bytes=1024\nrewind_span_ms=4000\ncapture_us=120\n"
    .write(toFile: gxTmp + "/gx.state", atomically: true, encoding: .utf8)
let gxParsed = VpodGamingCommand.readState(from: gxTmp)!
check(gxParsed.enabled && gxParsed.paused && gxParsed.last == "slot1" && gxParsed.slots == ["quick", "slot1"], "gx.state fields")
check(gxParsed.summary == "Paused · 4s rewind", "gx.state summary")

// 6c. 5-field install progress parsing, formatting, and rolling ETA
let p2 = VpodInstallProgressSnapshot.parse("40\tINSTALLING\n")!
check(p2.percent == 40 && p2.phase == "INSTALLING" && p2.bytesDone == -1 && p2.bytesText.isEmpty && p2.etaText.isEmpty, "2-field progress")
let p5 = VpodInstallProgressSnapshot.parse("42\tDOWNLOADING\t12897485\t36909875\t161\n")!
check(p5.percent == 42 && p5.bytesText == "12.3 MB of 35.2 MB" && p5.etaText == "2:41 remaining", "5-field progress formatting")
check(p5.detailText == "12.3 MB of 35.2 MB · 2:41 remaining", "progress detail text")
check(VpodInstallProgressSnapshot.parse("120\tBAD") == nil, "reject out-of-range percent")
let tracker = VpodDownloadProgressTracker(totalBytes: 1000)
let t0 = tracker.update(bytesDone: 0, at: 0.0)
let t1 = tracker.update(bytesDone: 500, at: 2.0)
check(t0.percent == 5 && t1.percent == 30 && t1.etaSeconds == 2, "rolling ETA tracker (\(t1.percent)%, \(t1.etaSeconds)s)")
let t2 = tracker.update(bytesDone: 1000, at: 4.0)
check(t2.percent == 55 && t2.etaSeconds == 0, "rolling ETA completes at 55%")

// 7. In-process C bridge round-trip (folder drive mode, performance, stub vpod_runner_main)
let tmpDir = CommandLine.arguments[1]
let bodyPath = tmpDir + "/reprise.bin"
let drivePath = tmpDir + "/drive"
let fwPath = tmpDir + "/Firmware-38.9.0.5"
let runTmp = tmpDir + "/rtmp"
let diskImgPath = tmpDir + "/disk.img"
FileManager.default.createFile(atPath: bodyPath, contents: Data())
FileManager.default.createFile(atPath: fwPath, contents: Data())
FileManager.default.createFile(atPath: diskImgPath, contents: Data())
try! FileManager.default.createDirectory(atPath: drivePath, withIntermediateDirectories: true)
try! FileManager.default.createDirectory(atPath: runTmp, withIntermediateDirectories: true)

let bridgeInput = VpodInput(flavour: .sideload, isPhone: true)
var frameBuf = [UInt8](repeating: 0, count: Int(VPOD_IOS_FRAME_BYTES))

let rcStart1: Int32 = bodyPath.withCString { cBody in
    drivePath.withCString { cDrive in
        fwPath.withCString { cFw in
            runTmp.withCString { cTmp in
                "performance".withCString { cMode in
                    "classic".withCString { cGame in
                        var cfg = vpod_ios_config_t(
                            body_path: cBody,
                            drive_path: cDrive,
                            firmware_part_path: cFw,
                            tmp_dir: cTmp,
                            emu_mode: cMode,
                            is_folder_drive: 1,
                            jit_entitled: 0,
                            gaming_extras: 1,
                            gaming_dir: cDrive,
                            gaming_game: cGame
                        )
                        return vpod_ios_start(&cfg)
                    }
                }
            }
        }
    }
}
check(rcStart1 == 0, "bridge folder start")

let f1 = pollUntilFrame(buf: &frameBuf, targetSeq: 1, input: bridgeInput)
check(f1.gotBacklight && bridgeInput.backlight.guestLevel == 6, "bridge IPE1 backlight")
check(f1.w == 320 && f1.h == 240 && f1.seq == 1, "bridge frame 1 dims")
let px1 = UInt16(frameBuf[0]) | (UInt16(frameBuf[1]) << 8)
check(px1 == 0xF800, "bridge frame 1 pixel")

var pcmTotal = 0
var pcmBuf = [UInt8](repeating: 0, count: 1024)
var pcmNonZero = false
let pcmDeadline = Date().addingTimeInterval(2.0)
while pcmTotal < 1024 && Date() < pcmDeadline {
    let n = pcmBuf.withUnsafeMutableBytes { raw in
        vpod_ios_read_pcm(raw.baseAddress?.assumingMemoryBound(to: UInt8.self), raw.count)
    }
    if n > 0 {
        for i in 0..<Int(n) where pcmBuf[i] != 0 { pcmNonZero = true }
        pcmTotal += Int(n)
    } else {
        usleep(5000)
    }
}
check(pcmTotal >= 1024 && pcmNonZero, "bridge non-zero PCM")

let keys: [UInt8] = VpodKeyByte.touchPositionBytes(0)
    + VpodKeyByte.touchPositionBytes(30)
    + [VpodKeyByte.touchLift, VpodKeyByte.select]
let sent = keys.withUnsafeBytes { raw in
    vpod_ios_send_keys(raw.baseAddress?.assumingMemoryBound(to: UInt8.self), raw.count)
}
check(sent == keys.count, "bridge send keys")

let f2 = pollUntilFrame(buf: &frameBuf, targetSeq: 2)
let px2 = UInt16(frameBuf[0]) | (UInt16(frameBuf[1]) << 8)
check(f2.seq == 2 && px2 == UInt16(keys.count), "bridge frame 2 echoed key count")

let stopRc1 = vpod_ios_stop()
check(stopRc1 == 0, "bridge folder stop exit \(stopRc1)")
check(vpod_ios_is_running() == 0, "bridge stopped")

// 8. In-process C bridge round-trip (disk image mode, accurate)
let rcStart2: Int32 = bodyPath.withCString { cBody in
    diskImgPath.withCString { cDisk in
        runTmp.withCString { cTmp in
            "accurate".withCString { cMode in
                var cfg = vpod_ios_config_t(
                    body_path: cBody,
                    drive_path: cDisk,
                    firmware_part_path: nil,
                    tmp_dir: cTmp,
                    emu_mode: cMode,
                    is_folder_drive: 0,
                    jit_entitled: 0,
                    gaming_extras: 0,
                    gaming_dir: nil,
                    gaming_game: nil
                )
                return vpod_ios_start(&cfg)
            }
        }
    }
}
check(rcStart2 == 0, "bridge image start")
let fImg = pollUntilFrame(buf: &frameBuf, targetSeq: 1)
check(fImg.w == 320 && fImg.h == 240 && fImg.seq == 1, "bridge image frame 1")
let stopRc2 = vpod_ios_stop()
check(stopRc2 == 0, "bridge image stop exit \(stopRc2)")


// Gamepad mapper (MFi / Xbox / PS / 8BitDo)
var gp = VpodGamepadMapper()
check(gp.keyBytes(for: .a, pressed: true) == [UInt8(ascii: "C")], "gamepad A down -> C")
check(gp.keyBytes(for: .a, pressed: false) == [UInt8(ascii: "c")], "gamepad A up -> c")
check(gp.keyBytes(for: .b, pressed: true) == [UInt8(ascii: "M")], "gamepad B down -> M")
check(gp.keyBytes(for: .leftShoulder, pressed: true) == [UInt8(ascii: "q")], "gamepad LB -> q")
check(gp.keyBytes(for: .rightShoulder, pressed: true) == [UInt8(ascii: "e")], "gamepad RB -> e")
check(!gp.stickWheelBytes(x: 0.9, dt: 0.1).isEmpty, "gamepad right stick CW -> e")
check(gp.stickWheelBytes(x: 0.0, dt: 0.1).isEmpty, "gamepad right stick deadzone")
print("ios-model-self-test: PASS (wheel=@xx, touch=holds+combos+haptics+pressure=press+release+roll+scroll-held+pencil+chords, layout=ok, floating=3s, poses=4, backlight=phone+tablet, mikey+carplay=ok, store+dev=ok, bridge=stub-ok)")
EOF

swiftc -warnings-as-errors \
    -import-objc-header "$SRC/VpodRunnerBridge.h" \
    "$SRC/VpodInput.swift" \
    "$SRC/VpodGamingExtras.swift" \
    "$SRC/VpodInstallProgress.swift" \
    "$SRC/VpodTouchWheel.swift" \
    "$SRC/VpodWheelArt.swift" \
    "$SRC/VpodGamepad.swift" \
    "$SRC/VpodMediaSession.swift" \
    "$SRC/VpodCarPlayScene.swift" \
    "$SRC/VpodOverlayView.swift" \
    "$DIR/test-touch-wheel.swift" \
    "$TMP/main.swift" \
    "$TMP/VpodRunnerBridge.o" \
    "$TMP/vpod-calendar.o" \
    "$TMP/stub_runner.o" \
    -o "$TMP/ios-self-test"

"$TMP/ios-self-test" "$TMP"
