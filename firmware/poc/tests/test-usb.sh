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

for f in podium-usb podium-usbd podium-drive podium-powerlink podium-youtube podium-radio-ctl S90conduit; do
    sh -n "$poc/$f" || fail "$f has a syntax error"
done

# The table must name every supported family with Apple's vendor id and a
# distinct profile per model line.
"$poc/podium-usb" identity list > "$tmp/list.txt" || fail "identity list failed"
for p in video video55 photo classic6 classic7 nano3 nano4 nano5; do
    grep -q "^$p " "$tmp/list.txt" || fail "identity list misses $p"
done
grep -q "(selected)" "$tmp/list.txt" || fail "no profile is marked selected"

# The default ("auto" with video55 guest hint or video fallback).
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity show > "$tmp/show.txt" || fail "identity show failed"
grep -q "0x05ac:0x1209" "$tmp/show.txt" || fail "default identity is not an iPod Video"
grep -q "Apple   iPod" "$tmp/show.txt" || fail "no SCSI inquiry string"
grep -q "serial:   8K" "$tmp/show.txt" || fail "missing automatic Apple serial"
grep -q "guid:     000A27" "$tmp/show.txt" || fail "missing Apple FireWire GUID"

# Auto identity reads guest/identity (e.g. video55 -> MA446).
echo "video55" > "$tmp/guest_id"
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity show > "$tmp/show55.txt" || fail "identity auto show failed"
grep -q "MA446" "$tmp/show55.txt" || fail "auto identity did not follow guest/identity=video55"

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
grep -q "<key>VisibleBuildID</key>" "$tmp/vol/iPod_Control/Device/SysInfoExtended" || fail "SysInfoExtended missing VisibleBuildID"

# Dry-run checks for podium-msc single-LUN (ipod), dual-LUN (disk), busy SD fallback, and guest.
: > "$tmp/ipod.img"
: > "$tmp/sd.dev"
PODIUM_USB_DRYRUN=1 \
PODIUM_IDENTITY_FILE="$tmp/id" PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" PODIUM_SERIAL_FILE="$tmp/serial" \
PODIUM_CHECKPOINT_FILE="$tmp/cp.xml" PODIUM_SD_DEV="$tmp/sd.dev" \
    "$poc/podium-usb" ipod on "$tmp/ipod.img" > "$tmp/dry_ipod.txt" || fail "dryrun ipod on failed"
grep -q -- "--lun $tmp/ipod.img:ipod" "$tmp/dry_ipod.txt" || fail "ipod on did not select :ipod LUN"
[ -s "$tmp/cp.xml" ] || fail "ipod on did not generate checkpoint XML"

PODIUM_USB_DRYRUN=1 \
PODIUM_IDENTITY_FILE="$tmp/id" PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" PODIUM_SERIAL_FILE="$tmp/serial" \
PODIUM_CHECKPOINT_FILE="$tmp/cp.xml" PODIUM_SD_DEV="$tmp/sd.dev" \
    "$poc/podium-usb" disk on "$tmp/ipod.img" > "$tmp/dry_disk.txt" || fail "dryrun disk on failed"
grep -q -- "--lun $tmp/ipod.img:disk:label=vPod Media" "$tmp/dry_disk.txt" || fail "disk on missing LUN0"
grep -q -- "--lun $tmp/sd.dev:disk:label=Y2Linux" "$tmp/dry_disk.txt" || fail "disk on missing Y2Linux LUN1"

PODIUM_USB_DRYRUN=1 PODIUM_TEST_SD_BUSY=1 \
PODIUM_IDENTITY_FILE="$tmp/id" PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" PODIUM_SERIAL_FILE="$tmp/serial" \
PODIUM_CHECKPOINT_FILE="$tmp/cp.xml" PODIUM_SD_DEV="$tmp/sd.dev" \
    "$poc/podium-usb" disk on "$tmp/ipod.img" > "$tmp/dry_busy.txt" || fail "dryrun busy disk on failed"
! grep -q "Y2Linux" "$tmp/dry_busy.txt" || fail "busy SD must skip Y2Linux LUN1"

PODIUM_USB_DRYRUN=1 \
PODIUM_IDENTITY_FILE="$tmp/id" PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" PODIUM_SERIAL_FILE="$tmp/serial" \
PODIUM_CHECKPOINT_FILE="$tmp/cp.xml" \
    "$poc/podium-usb" guest on ipod > "$tmp/dry_guest.txt" || fail "dryrun guest on failed"
grep -q -- "--lun none:ipod" "$tmp/dry_guest.txt" || fail "guest on did not use none:ipod"

# Usage with no arguments prints help and exits 2.
set +e
"$poc/podium-usb" > "$tmp/help.txt" 2>&1
rc=$?
set -e
[ "$rc" = 2 ] || fail "no-argument exit status is $rc, expected 2"
grep -q "disk on" "$tmp/help.txt" || fail "help does not describe disk mode"

echo "test-usb: ok"
