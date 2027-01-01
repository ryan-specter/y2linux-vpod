#!/bin/sh
# test-trackpad-combo.sh: builds the macOS host view with the combo test and a
# stand-in runner that only records its input. Opens no window, boots no guest.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d /tmp/vpod-combo-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

mkdir -p "$tmp/platform/macos"
echo 'print("{\"ok\": true, \"body\": \"none\"}")' > "$tmp/platform/macos/vpod-drive-ctl"
printf '#!/bin/sh\nexec cat >> "$FAKE_KEYS"\n' > "$tmp/runner"
chmod +x "$tmp/runner"

src="$here/Sources/VpodMac"
cp "$here/test-trackpad-combo.swift" "$tmp/main.swift"
swiftc -suppress-warnings -swift-version 5 \
    -framework Cocoa -framework CoreGraphics -framework ImageIO \
    -framework AudioToolbox -framework Accelerate -framework iTunesLibrary \
    "$src/VpodPlay.swift" "$src/GamingExtras.swift" "$src/NowPlaying.swift" "$src/NowPlayingCenter.swift" "$src/AudioEngine.swift" "$src/BatteryPassthrough.swift" "$src/HostMicrophone.swift" "$src/RestartNotice.swift" "$src/RockboxForkGuard.swift" "$src/TapticClicker.swift" "$src/RunnerBridge.swift" "$src/Popovers.swift" \
    "$src/TrackpadReservation.swift" "$src/VpodDirectTouchWheel.swift" "$src/SimulatorView.swift" \
    "$here/test-direct-touch-wheel.swift" "$tmp/main.swift" -o "$tmp/test"

VPOD_ROOT="$tmp" VPOD_DATA_DIR="$tmp/data" VPOD_DISK="$tmp/drive" VPOD_DRIVE_MODE=folder \
    VPOD_RUNNER="$tmp/runner" VPOD_RUNNER_TMP="$tmp/" FAKE_KEYS="$tmp/keys" "$tmp/test"
