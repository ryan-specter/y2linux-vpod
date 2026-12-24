#!/bin/sh
# test-cable: run the 30-pin role-ordering state machine's host test.
# The machine decides when the accessory is present and when USB insertion is
# allowed; dock.c and usb_bridge.c both call it, so it has its own check.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -O2 -Wall -Wextra -I"$root/firmware/runner" \
    "$here/test-cable.c" "$root/firmware/runner/cable.c" -o "$tmp/test-cable"
"$tmp/test-cable"
