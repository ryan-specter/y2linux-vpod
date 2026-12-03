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
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity show > "$tmp/show.txt" || fail "identity show failed"
grep -q "0x05ac:0x1209" "$tmp/show.txt" || fail "default identity is not an iPod Video"
grep -q "Apple   iPod" "$tmp/show.txt" || fail "no SCSI inquiry string"
grep -q "serial:   8K" "$tmp/show.txt" || fail "missing automatic Apple serial"
grep -q "guid:     000A27" "$tmp/show.txt" || fail "missing Apple FireWire GUID"

# Explicit serial override and write-sysinfo output.
PODIUM_IDENTITY_FILE="$tmp/id" PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity set classic7 >/dev/null || fail "identity set classic7 failed"
PODIUM_IDENTITY_FILE="$tmp/id" PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" serial set 8K912ABC9ZS >/dev/null || fail "serial set failed"
mkdir -p "$tmp/vol"
PODIUM_IDENTITY_FILE="$tmp/id" PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" write-sysinfo "$tmp/vol" || fail "write-sysinfo failed"
grep -q "ModelNumStr: MC297" "$tmp/vol/iPod_Control/Device/SysInfo" || fail "SysInfo missing MC297"
grep -q "pszSerialNumber: 8K912ABC9ZS" "$tmp/vol/iPod_Control/Device/SysInfo" || fail "SysInfo missing serial"
grep -q "<integer>6</integer>" "$tmp/vol/iPod_Control/Device/SysInfoExtended" || fail "SysInfoExtended missing FamilyID"

# Usage with no arguments prints help and exits 2.
set +e
"$poc/podium-usb" > "$tmp/help.txt" 2>&1
rc=$?
set -e
[ "$rc" = 2 ] || fail "no-argument exit status is $rc, expected 2"
grep -q "disk on" "$tmp/help.txt" || fail "help does not describe disk mode"

echo "test-usb: ok"
