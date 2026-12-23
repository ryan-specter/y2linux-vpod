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

for f in podium-usb podium-usbd podium-drive podium-powerlink podium-youtube podium-radio-ctl podium-port S90conduit; do
    sh -n "$poc/$f" || fail "$f has a syntax error"
done

# The table must name every supported family with Apple's vendor id and a
# distinct profile per model line.
"$poc/podium-usb" identity list > "$tmp/list.txt" || fail "identity list failed"
for p in video video55 photo classic6 classic7 nano3 nano4 nano5; do
    grep -q "^$p " "$tmp/list.txt" || fail "identity list misses $p"
done
grep -q "(selected)" "$tmp/list.txt" || fail "no profile is marked selected"

# The default ("auto" with Classic 6.5G / MB565 fallback, promoting to real
# when a captured unit identity is installed).
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity show > "$tmp/show.txt" || fail "identity show failed"
grep -q "0x05ac:0x1261" "$tmp/show.txt" || fail "default identity is not an iPod Classic 6.5G"
grep -q "MB565" "$tmp/show.txt" || fail "default identity model is not MB565"
grep -q "Apple   iPod" "$tmp/show.txt" || fail "no SCSI inquiry string"
grep -q "serial:   8" "$tmp/show.txt" || fail "missing automatic Apple serial"
grep -q "2C7" "$tmp/show.txt" || fail "default serial does not match MB565 (2C7)"
grep -q "guid:     000A27" "$tmp/show.txt" || fail "missing Apple FireWire GUID"

# Auto identity reads guest/identity (e.g. video55 -> MA450).
echo "video55" > "$tmp/guest_id"
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity show > "$tmp/show55.txt" || fail "identity auto show failed"
grep -q "MA450" "$tmp/show55.txt" || fail "auto identity did not follow guest/identity=video55"

# The GUID identifies the device and survives a model change. The serial
# names the model, so it must follow it: a Video serial on a Classic, or a
# manufacture week before the model shipped, is two devices in one answer.
echo "classic7" > "$tmp/guest_id"
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity show > "$tmp/showc7.txt" || fail "identity classic7 show failed"
grep -q "MC297" "$tmp/showc7.txt" || fail "auto identity did not follow guest/identity=classic7"
a=$(sed -n 's/^guid: *//p' "$tmp/show55.txt")
b=$(sed -n 's/^guid: *//p' "$tmp/showc7.txt")
[ -n "$a" ] && [ "$a" = "$b" ] || fail "guid changed with the model"
! grep -q '^warning:' "$tmp/show55.txt" "$tmp/showc7.txt" ||
    fail "an automatic serial does not name its model"
python3 - "$tmp/show55.txt" "$tmp/showc7.txt" <<'PY' || fail "a serial does not name its model"
import re
import sys


def field(path, name):
    for line in open(path):
        match = re.match(r"%s:\s+(\S+)$" % name, line)
        if match:
            return match.group(1)
    raise SystemExit("no %s in %s" % (name, path))


def parts(serial):
    assert re.fullmatch(r"8K[0-9][0-9]{2}[0-9A-Z]{6}", serial), serial
    return int(serial[2]), int(serial[3:5]), serial[8:]


video = field(sys.argv[1], "serial")
classic = field(sys.argv[2], "serial")
assert video != classic, (video, classic)
video80 = set("V9R V9S V95 V96 WUC".split())
year, week, suffix = parts(video)
assert suffix in video80, video
assert (year == 6 and 36 <= week <= 52) or (year == 7 and 1 <= week <= 38), video
year, week, suffix = parts(classic)
assert suffix == "9ZU", classic
assert (year == 9 and 36 <= week <= 52) or (0 <= year <= 5 and 1 <= week <= 52), classic
PY

# The serial the player used until 2026-12-04 was 2006-W06 on a late-2006
# Video: five months before the model shipped. The view must say so.
printf '8K606XMVV9K\n' > "$tmp/serial"
echo "video55" > "$tmp/guest_id"
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity show > "$tmp/showbad.txt" || fail "identity show failed on an old serial"
grep -q '^warning:.*another model than MA450' "$tmp/showbad.txt" ||
    fail "a serial from before the model existed was accepted"
rm -f "$tmp/serial"
echo "classic7" > "$tmp/guest_id"

# A real Classic serial came from another factory (Q2) and was built in
# 2015-W16. It names its model, and heal must never replace it.
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" serial set Q251607Y9ZU >/dev/null || fail "serial set of a real Classic serial failed"
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity show > "$tmp/showreal.txt" || fail "identity show failed on a real serial"
! grep -q '^warning:' "$tmp/showreal.txt" || fail "a real Classic serial was called another model"
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" serial heal > "$tmp/healed.txt" || fail "serial heal failed"
grep -qx 'Q251607Y9ZU' "$tmp/healed.txt" || fail "heal replaced the owner's serial"

# `serial set auto` drops the pin, and heal (not the pin) replaces a number
# that no longer names the model. A pinned mismatch is the owner's choice: it
# stays and is reported.
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" serial set auto >/dev/null || fail "serial set auto failed"
[ ! -e "$tmp/serial.pin" ] || fail "serial set auto left the pin behind"
printf '8K606XMVV9K\n' > "$tmp/serial"
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" serial heal > "$tmp/healed2.txt" || fail "serial heal failed without a pin"
! grep -qx '8K606XMVV9K' "$tmp/healed2.txt" || fail "heal kept a serial that names another model"
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" serial set 8K606XMVV9K >/dev/null || fail "serial set of a mismatched pin failed"
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity show > "$tmp/showpin.txt" || fail "identity show failed on a pinned mismatch"
grep -q '^warning:.*another model than MC297' "$tmp/showpin.txt" || fail "a pinned mismatched serial is not reported"
[ "$(cat "$tmp/serial")" = "8K606XMVV9K" ] || fail "a pinned serial was replaced"

# A 12-character serial is an older device's valid layout; the 11-character
# check must not call it another model.
printf '8K606XMVV9KX\n' > "$tmp/serial"
rm -f "$tmp/serial.pin"
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity show > "$tmp/show12.txt" || fail "identity show failed on a 12-character serial"
! grep -q '^warning:' "$tmp/show12.txt" || fail "a 12-character serial was judged by the 11-character layout"
rm -f "$tmp/serial" "$tmp/serial.pin"

# The identity view must name the whole model record, not just the USB ids: a
# sync host reads the family and the firmware version out of the device, so a
# value the operator cannot see in one place is one that can disagree.
# 11/38 is the Classic (6 is the Video family), and 2.0.5 is a firmware
# version, not the INQUIRY revision the two share.
grep -q "family 11/38" "$tmp/showc7.txt" || fail "identity show does not name family 11/38"
grep -q "firmware: 2.0.5" "$tmp/showc7.txt" || fail "identity show does not name firmware 2.0.5"
grep -q "board:    0x00130000" "$tmp/showc7.txt" || fail "identity show does not name the board revision"
grep -q "DBVersion 3" "$tmp/showc7.txt" || fail "identity show does not name DBVersion 3"
grep -q "agree:    yes" "$tmp/showc7.txt" || fail "matching guest and descriptor are not reported as agreeing"

# A descriptor that disagrees with the installed guest must be reported. The
# 13:00 failure was exactly this: the port said Classic while the installed
# firmware was the Video's, so the drive and the bus named two devices.
# Both files are written explicitly: with no identity file the descriptor
# follows the guest (auto), which is the agreement case, not this one.
echo "classic7" > "$tmp/id"
echo "video55" > "$tmp/guest_id"
PODIUM_IDENTITY_FILE="$tmp/id" \
PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" \
PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity show > "$tmp/showno.txt" || fail "identity show failed on a mismatch"
grep -q "agree:    NO" "$tmp/showno.txt" || fail "a descriptor that disagrees with the guest is not reported"
echo "classic7" > "$tmp/guest_id"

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
# The Checkpoint must carry the whole model record. FamilyID 6 is the Video
# family and used to be written for every model; a Classic that reports it has
# two identities, and a host that reads the bus and the plist gets different
# answers about what it is talking to.
python3 - "$tmp/vol/iPod_Control/Device/SysInfoExtended" <<'PY' || fail "classic7 Checkpoint record is wrong"
import plistlib, sys
with open(sys.argv[1], "rb") as f:
    d = plistlib.load(f)
assert d["FamilyID"] == 11, d
assert d["UpdaterFamilyID"] == 38, d
assert d["DBVersion"] == 3, d
assert d["VisibleBuildID"] == "2.0.5", d
assert d["BuildID"] == 33882112, d
assert d["VolumeFormat"] == "HFS+", d
PY
grep -q "BoardHwSwInterfaceRev: 0x00130000 (2.0.5)" "$tmp/vol/iPod_Control/Device/SysInfo" || fail "SysInfo does not name the board revision with the firmware version"

# The checkpoint plist and the volume's SysInfo must name the same device.
python3 - "$tmp/vol/iPod_Control/Device/SysInfoExtended" "$tmp/vol/iPod_Control/Device/SysInfo" <<'PY' || fail "SysInfo and checkpoint disagree"
import plistlib, sys
with open(sys.argv[1], "rb") as f:
    d = plistlib.load(f)
sysinfo = open(sys.argv[2]).read()
assert f"pszSerialNumber: {d['SerialNumber']}" in sysinfo, (d, sysinfo)
assert f"0x{d['FireWireGUID']}".lower() in sysinfo.lower(), (d, sysinfo)
PY

# The captured unit's profile: the descriptor, serial, GUID, Checkpoint and
# SysInfo all have to be the unit's own values, not a generated Classic.
real_dir="$tmp/real"
mkdir -p "$real_dir"
cat > "$real_dir/real-identity.env" <<'EOF'
MODEL=MB565
SERIAL=8M8371TA2C7
GUID=000A2700137F2820
HWV=0x00130100
BOARD=iPod P39
FAMILY=11
UPDATER=33
BUILD=33882112
VISIBLE=2.0.5
DB=3
VOLUME_FORMAT=HFS+
EOF
printf 'the unit SysInfo\n' > "$real_dir/SysInfo"
printf 'the unit SysInfoExtended\n' > "$real_dir/SysInfoExtended"
echo real > "$tmp/id"
echo classic65 > "$tmp/guest_id"
PODIUM_IDENTITY_FILE="$tmp/id" PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_REAL_IDENTITY_FILE="$real_dir/real-identity.env" PODIUM_REAL_DIR="$real_dir" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" identity show > "$tmp/showreal.txt" || fail "identity show real failed"
grep -q "identity: real" "$tmp/showreal.txt" || fail "real profile was not selected"
grep -q "model:    MB565" "$tmp/showreal.txt" || fail "real profile lost the model"
grep -q "serial:   8M8371TA2C7" "$tmp/showreal.txt" || fail "real profile lost the unit serial"
grep -q "guid:     000A2700137F2820" "$tmp/showreal.txt" || fail "real profile lost the unit GUID"
grep -q "agree:    yes" "$tmp/showreal.txt" || fail "real profile disagrees with the Classic guest"
mkdir -p "$tmp/realvol"
PODIUM_IDENTITY_FILE="$tmp/id" PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_REAL_IDENTITY_FILE="$real_dir/real-identity.env" PODIUM_REAL_DIR="$real_dir" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" PODIUM_SERIAL_FILE="$tmp/serial" \
    "$poc/podium-usb" write-sysinfo "$tmp/realvol" || fail "write-sysinfo real failed"
cmp "$real_dir/SysInfo" "$tmp/realvol/iPod_Control/Device/SysInfo" \
    || fail "the unit SysInfo was not copied byte for byte"
cmp "$real_dir/SysInfoExtended" "$tmp/realvol/iPod_Control/Device/SysInfoExtended" \
    || fail "the unit SysInfoExtended was not copied byte for byte"

# Dry-run checks for podium-msc single-LUN (ipod), dual-LUN (disk), busy SD fallback, and guest.
# A sized image, because the tool refuses to present a disk with no media.
truncate -s 1M "$tmp/ipod.img"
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

# The disk exported for a Rockbox build answers with Rockbox's own identity and
# SCSI strings, not Apple's: the computer must see the system the disk stands
# in for.
PODIUM_USB_DRYRUN=1 \
PODIUM_IDENTITY_FILE="$tmp/id" PODIUM_GUEST_IDENTITY_FILE="$tmp/guest_id" \
PODIUM_FIREWIRE_GUID_FILE="$tmp/guid" PODIUM_SERIAL_FILE="$tmp/serial" \
PODIUM_CHECKPOINT_FILE="$tmp/cp.xml" \
    "$poc/podium-usb" disk on "$tmp/ipod.img" rockbox > "$tmp/dry_rockbox.txt" || fail "dryrun rockbox disk on failed"
grep -q -- "--lun $tmp/ipod.img:disk:label=vPod Media" "$tmp/dry_rockbox.txt" || fail "rockbox disk missing LUN0"
grep -q -- "--vendor Rockbox" "$tmp/dry_rockbox.txt" || fail "rockbox disk did not announce Rockbox's SCSI vendor"

# The trace view must count what the guest's own stack answered. It is the
# quickest way to tell a guest that is serving the disk from one that only
# enumerated, so a wrong count is worse than no count.
cat > "$tmp/bridge.log" <<'LOG'
-- enter 1796393992
1796393992 CBW op 0x28 lba 0 blocks 256 (131072 bytes); tag 01000000
1796393993 CBW op 0x28 lba 256 blocks 256 (131072 bytes); tag 02000000
1796393994 CBW op 0x2a lba 512 blocks 16 (8192 bytes); tag 03000000
1796393995 CBW INQUIRY evpd 0 page 0x00 alloc 36 (36 bytes); tag 04000000
1796393996 SCSI CSW status 1, residue 512: the guest refused the command
LOG
PODIUM_BRIDGE_LOG="$tmp/bridge.log" "$poc/podium-usb" trace > "$tmp/trace.txt" || fail "trace failed"
grep -q "read(10):  2" "$tmp/trace.txt" || fail "trace miscounted read(10)"
grep -q "write(10): 1" "$tmp/trace.txt" || fail "trace miscounted write(10)"
grep -q "inquiry:   1" "$tmp/trace.txt" || fail "trace miscounted INQUIRY"
grep -q "refused:   1" "$tmp/trace.txt" || fail "trace miscounted refusals"
grep -q "not Linux's disk" "$tmp/trace.txt" || fail "trace does not say the guest served the disk"

# Usage with no arguments prints help and exits 2.
set +e
"$poc/podium-usb" > "$tmp/help.txt" 2>&1
rc=$?
set -e
[ "$rc" = 2 ] || fail "no-argument exit status is $rc, expected 2"
grep -q "disk on" "$tmp/help.txt" || fail "help does not describe disk mode"

echo "test-usb: ok"
