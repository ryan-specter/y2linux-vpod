#!/bin/sh
# test-toolbar-drag.sh: builds the macOS host toolbar drag handle with the
# click-vs-drag test. Opens no window, boots no guest.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d /tmp/vpod-toolbar-drag-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

src="$here/Sources/VpodMac"
cp "$here/test-toolbar-drag.swift" "$tmp/main.swift"
# Every host source except the app entry point and the popovers (which own
# the app-level isStoreBuild the test provides as false).
srcs=$(ls "$src"/*.swift | grep -v -E '/(main|Popovers)\.swift$')
swiftc -suppress-warnings -swift-version 5 \
    -framework Cocoa -framework CoreGraphics -framework ImageIO \
    -framework AudioToolbox -framework Accelerate -framework iTunesLibrary \
    -framework MediaPlayer \
    $srcs "$tmp/main.swift" -o "$tmp/test"

"$tmp/test"
