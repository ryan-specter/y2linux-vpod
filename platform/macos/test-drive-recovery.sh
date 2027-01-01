#!/bin/sh
# test-drive-recovery.sh: the drive ejection/removal fail-soft path on macOS
# (docs/ONBOARDING.md §2), compiled headless from RunnerBridge.swift like
# test-bridge-memory.sh: the drive-removed stop notice, drive reachability,
# re-pointing after onboarding, and the vanish watcher stopping a running
# stand-in guest exactly once. Opens no window, boots no real guest.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d /tmp/vpod-recovery-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

mkdir -p "$tmp/platform/macos"
cat > "$tmp/platform/macos/vpod-drive-ctl" <<'PY'
import json, os, sys
args = sys.argv[1:]
if args and args[0] == "init":
    path = [a for a in args[1:] if a != "--location"][0]
    os.makedirs(path, exist_ok=True)
    if "--location" in args:
        store = os.path.join(path, ".vpod-store")
        os.makedirs(store, exist_ok=True)
        open(os.path.join(store, "vpod-owned"), "w").write("vpod-store 1\n")
    print(json.dumps({"ok": True, "store": True, "body": "none"}))
else:
    print(json.dumps({"ok": True, "body": "none"}))
PY
cat > "$tmp/runner" <<'PY'
#!/usr/bin/env python3
import os, sys, time
os.mkfifo(os.environ["FRAMES_FIFO"])
fifo = os.open(os.environ["FRAMES_FIFO"], os.O_WRONLY)
time.sleep(0.2)
os.write(fifo, b"")
sys.stdin.buffer.read()
PY
chmod +x "$tmp/runner"

cp "$here/test-drive-recovery.swift" "$tmp/main.swift"

src="$here/Sources/VpodMac"
swiftc -suppress-warnings -swift-version 5 \
    -framework Cocoa -framework CoreGraphics -framework ImageIO \
    -framework AudioToolbox -framework Accelerate -framework iTunesLibrary \
    "$src/VpodPlay.swift" "$src/GamingExtras.swift" "$src/NowPlaying.swift" "$src/NowPlayingCenter.swift" "$src/AudioEngine.swift" "$src/BatteryPassthrough.swift" "$src/HostMicrophone.swift" \
    "$src/RestartNotice.swift" "$src/RockboxForkGuard.swift" "$src/TapticClicker.swift" "$src/RunnerBridge.swift" "$tmp/main.swift" -o "$tmp/test"

VPOD_ROOT="$tmp" VPOD_DATA_DIR="$tmp/data" VPOD_DRIVE_MODE=folder \
    VPOD_DRIVE_LOCATION="$tmp/picked" VPOD_PICKED="$tmp/picked" \
    VPOD_RUNNER="$tmp/runner" VPOD_RUNNER_TMP="$tmp/" "$tmp/test"
