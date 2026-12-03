#!/bin/sh
# Checks the USB mode tools where no player is needed: shell syntax, the
# identity table, and the default profile. The gadget itself can only be
# exercised on the player.
#
# Usage: sh firmware/poc/tests/test-usb.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

for f in podium-usb podium-usbd podium-drive S90conduit; do
    sh -n "$poc/$f" || fail "$f has a syntax error"
done

# The table must name every supported family with Apple's vendor id and a
# distinct profile per model line.
"$poc/podium-usb" identity list > "$tmp/list.txt" || fail "identity list failed"
for p in video video55 photo classic6 classic7 nano3 nano4 nano5; do
    grep -q "^$p " "$tmp/list.txt" || fail "identity list misses $p"
done
grep -q "(selected)" "$tmp/list.txt" || fail "no profile is marked selected"

# The default is a Video, the firmware this tree boots.
"$poc/podium-usb" identity show > "$tmp/show.txt" || fail "identity show failed"
grep -q "0x05ac:0x1209" "$tmp/show.txt" || fail "default identity is not an iPod Video"
grep -q "Apple   iPod" "$tmp/show.txt" || fail "no SCSI inquiry string"

# Usage with no arguments prints help and exits 2.
set +e
"$poc/podium-usb" > "$tmp/help.txt" 2>&1
rc=$?
set -e
[ "$rc" = 2 ] || fail "no-argument exit status is $rc, expected 2"
grep -q "disk on" "$tmp/help.txt" || fail "help does not describe disk mode"

echo "test-usb: ok"
