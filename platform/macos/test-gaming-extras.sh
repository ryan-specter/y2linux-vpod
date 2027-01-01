#!/bin/sh
# test-gaming-extras.sh: checks the macOS Gaming Extras host contract
# (docs/GAMING-EXTRAS.md): the toggle and its default in regular vPod (OFF)
# and vPod Play (ON), the runner command file, and the gx.state parser.
# Boots no guest and writes only under a temporary directory.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d /tmp/vpod-gaming-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

src="$here/Sources/VpodMac"
cp "$here/test-gaming-extras.swift" "$tmp/main.swift"
swiftc -suppress-warnings -swift-version 5 -framework Foundation \
    "$src/GamingExtras.swift" "$tmp/main.swift" -o "$tmp/test-regular"
"$tmp/test-regular"
swiftc -suppress-warnings -swift-version 5 -DVPOD_PLAY -framework Foundation \
    "$src/GamingExtras.swift" "$tmp/main.swift" -o "$tmp/test-play"
"$tmp/test-play"
