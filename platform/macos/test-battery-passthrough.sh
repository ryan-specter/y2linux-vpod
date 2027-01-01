#!/bin/sh
# test-battery-passthrough.sh: checks the macOS host battery/charging JSON
# contract and the opt-out toggle, plus a live IOKit read of this Mac.
# Boots no guest and writes only under a temporary directory.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d /tmp/vpod-battery-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

src="$here/Sources/VpodMac"
cp "$here/test-battery-passthrough.swift" "$tmp/main.swift"
swiftc -suppress-warnings -swift-version 5 -framework Foundation -framework IOKit \
    "$src/BatteryPassthrough.swift" "$tmp/main.swift" -o "$tmp/test"
"$tmp/test"
