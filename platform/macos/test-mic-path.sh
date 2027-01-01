#!/bin/sh
# test-mic-path.sh: builds HostMicrophone's self-test harness and the runner's
# accessory/I2S capture models (acc.c, dev_i2s.c, ...) with the macOS runner
# stub, and checks that the tone HostMicrophone writes into the capture FIFO
# reaches the guest's I2S capture reads. No player, no microphone, no root.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
runner="$here/../../firmware/runner"
src="$here/Sources/VpodMac"
tmp=$(mktemp -d /tmp/vpod-mic-path-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

mkdir -p "$tmp/harness"
cp "$here/test-host-mic.swift" "$tmp/harness/main.swift"
swiftc -O -suppress-warnings -swift-version 5 -target arm64-apple-macos13.0 \
    -framework AVFoundation -framework AudioToolbox \
    "$src/HostMicrophone.swift" "$tmp/harness/main.swift" -o "$tmp/test-host-mic"

cc -O2 -Wall -Wextra -I"$runner" "$here/test-mic-path.c" \
    "$runner/acc.c" "$runner/dock.c" "$runner/dev_i2s.c" "$runner/dev_i2c.c" \
    "$runner/dev_gpio.c" "$runner/cable.c" "$runner/usb_role.c" "$runner/dev_arc.c" \
    "$runner/usb_bridge_stub.c" -lpthread -lm -o "$tmp/test-mic-path"

"$tmp/test-mic-path" "$tmp/test-host-mic" 2
