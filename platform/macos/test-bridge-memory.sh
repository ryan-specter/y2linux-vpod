#!/bin/sh
# test-bridge-memory.sh: feeds RunnerBridge about 200 MB of silent PCM and
# 250 frames from a stand-in runner and fails when the process keeps them.
# Opens no window, boots no guest.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d /tmp/vpod-memory-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

mkdir -p "$tmp/platform/macos"
echo 'print("{\"ok\": true, \"body\": \"none\"}")' > "$tmp/platform/macos/vpod-drive-ctl"
cat > "$tmp/runner" <<'PY'
#!/usr/bin/env python3
import os, struct, sys, time
os.mkfifo(os.environ["FRAMES_FIFO"])
fifo = os.open(os.environ["FRAMES_FIFO"], os.O_WRONLY)
pcm, pixels = bytes(4096), bytes(320 * 240 * 2)
for i in range(250):
    for _ in range(200):
        os.write(1, pcm)
    os.write(fifo, struct.pack("<4sHHII", b"IPF1", 320, 240, i, 0) + pixels)
    time.sleep(0.01)
sys.stdin.buffer.read()
PY
chmod +x "$tmp/runner"

cat > "$tmp/main.swift" <<'SWIFT'
import Foundation

// Mirrors the global normally defined in Popovers.swift, which this
// window-free test does not compile.
#if VPOD_STORE_BUILD
let isStoreBuild = true
#else
let isStoreBuild = false
#endif

/// Memory charged to this process, in MB.
func footprintMB() -> Int {
    var info = task_vm_info_data_t()
    var n = mach_msg_type_number_t(MemoryLayout<task_vm_info_data_t>.size / MemoryLayout<natural_t>.size)
    _ = withUnsafeMutablePointer(to: &info) {
        $0.withMemoryRebound(to: integer_t.self, capacity: Int(n)) {
            task_info(mach_task_self_, task_flavor_t(TASK_VM_INFO), $0, &n)
        }
    }
    return Int(info.phys_footprint >> 20)
}

/// Run the main loop until the bridge has taken `mb` MB of PCM.
func waitFor(_ mb: Int, _ bridge: RunnerBridge) {
    let end = Date().addingTimeInterval(60)
    while bridge.audio.totalBytesReceived < UInt64(mb) << 20 {
        if Date() > end { print("FAIL: no PCM from the stand-in runner"); bridge.stop(); exit(1) }
        RunLoop.main.run(until: Date().addingTimeInterval(0.05))
    }
}

let bridge = RunnerBridge()
bridge.start()
waitFor(40, bridge)
let before = footprintMB()
waitFor(190, bridge)
let after = footprintMB()
bridge.stop()
print("footprint \(before) MB after 40 MB of PCM, \(after) MB after 190 MB")
if after - before > 30 { print("FAIL: RunnerBridge keeps what it reads"); exit(1) }
print("test-bridge-memory: PASS")
SWIFT

src="$here/Sources/VpodMac"
swiftc -suppress-warnings -swift-version 5 \
    -framework Cocoa -framework CoreGraphics -framework ImageIO \
    -framework AudioToolbox -framework Accelerate -framework iTunesLibrary \
    "$src/VpodPlay.swift" "$src/GamingExtras.swift" "$src/NowPlaying.swift" "$src/NowPlayingCenter.swift" "$src/AudioEngine.swift" "$src/BatteryPassthrough.swift" "$src/HostMicrophone.swift" "$src/RestartNotice.swift" "$src/RockboxForkGuard.swift" "$src/TapticClicker.swift" "$src/RunnerBridge.swift" "$tmp/main.swift" -o "$tmp/test"

VPOD_ROOT="$tmp" VPOD_DATA_DIR="$tmp/data" VPOD_DISK="$tmp/drive" VPOD_DRIVE_MODE=folder \
    VPOD_RUNNER="$tmp/runner" VPOD_RUNNER_TMP="$tmp/" "$tmp/test"
