#!/bin/sh
# Linux read-write mount of a Mac-format HFS+ vPod, and the same write on FAT32.
#
# What it proves, as root on a kernel with hfsplus, loop and the player tools:
# a journaled HFS+ volume refuses a write while mounted read-only; iridium-vpod
# and podium-drive turn the journal off, mount rw, take a mkdir and a file
# copy, unmount, and fsck.hfsplus -f -n reports the volume OK; the same
# sequence still works after the journal bits are set again, as a Mac does;
# a missing iridium-1 driver makes podium-drive rw fail instead of mounting
# read-only; FAT32 takes the same mkdir and copy.
#
# The unmount step is the 32-bit check: mkfs.hfsplus stamps the root atime as
# 2040-02-06, mountpoint(1) then fails with EOVERFLOW, and an unmount that
# asked mountpoint left the volume mounted (2026-12-23).
#
# Skips on a host that cannot mount HFS+ (macOS, or Linux without root).
#
# Usage: sh firmware/poc/tests/test-hfs-rw-mount.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
fail() { echo "FAIL: $*" >&2; exit 1; }

if [ "$(uname -s)" != Linux ]; then
    echo "SKIP: HFS+ write mount needs Linux"
    exit 0
fi
if [ "$(id -u)" != 0 ]; then
    echo "SKIP: HFS+ write mount needs root"
    exit 0
fi
if ! command -v mkfs.hfsplus >/dev/null 2>&1 || ! command -v fsck.hfsplus >/dev/null 2>&1; then
    echo "SKIP: mkfs.hfsplus or fsck.hfsplus is missing"
    exit 0
fi
if ! grep -q hfsplus /proc/filesystems && ! modprobe hfsplus 2>/dev/null; then
    echo "SKIP: this kernel has no hfsplus driver"
    exit 0
fi
modprobe nls_utf8 2>/dev/null || :
modprobe vfat 2>/dev/null || :
[ -e /dev/loop-control ] || fail "no loop device"

tmp=$(mktemp -d)
cleanup() {
    for d in "$tmp/mnt" "$tmp/fmnt" "$tmp/ro" "$tmp/dmnt" "$tmp/dfmnt"; do
        if awk -v d="$d" '$2 == d { found = 1 } END { exit !found }' /proc/mounts; then
            umount "$d" 2>/dev/null || umount -l "$d" 2>/dev/null || :
        fi
    done
    for l in $(losetup -a 2>/dev/null | awk -F: -v t="$tmp" '$2 ~ t { print $1 }'); do
        losetup -d "$l" 2>/dev/null || :
    done
    rm -rf "$tmp"
}
trap cleanup EXIT

mkdir -p "$tmp/mnt" "$tmp/fmnt" "$tmp/ro" "$tmp/dmnt" "$tmp/dfmnt" /run/iridium /data/podium/logs
echo iridium-1 > "$tmp/hfs-driver"
echo hello > "$tmp/src.txt"

journal_on() {
    python3 - "$1" <<'PY'
import struct, sys
path = sys.argv[1]
img = bytearray(open(path, "rb").read())
for at in (1024, len(img) - 1024):
    attr = struct.unpack_from(">I", img, at + 4)[0] | 0x2100
    struct.pack_into(">I", img, at + 4, attr)
    struct.pack_into(">I", img, at + 12, 2)
open(path, "wb").write(img)
PY
}

journal_off() {
    python3 - "$1" <<'PY'
import struct, sys
img = open(sys.argv[1], "rb").read()
for at in (1024, len(img) - 1024):
    attr = struct.unpack_from(">I", img, at + 4)[0]
    jib = struct.unpack_from(">I", img, at + 12)[0]
    assert attr & 0x2000 == 0, (hex(at), hex(attr))
    assert jib == 0, (hex(at), jib)
    assert attr & 0x0100, (hex(at), hex(attr))
PY
}

mounted() {
    awk -v d="$1" '$2 == d { found = 1 } END { exit !found }' /proc/mounts
}

# --- HFS+ ---
truncate -s 96M "$tmp/hfs.img"
LOOP=$(losetup -f --show "$tmp/hfs.img")
mkfs.hfsplus -J -v IPOD "$LOOP" >/dev/null || fail "mkfs.hfsplus -J failed"

mount -t hfsplus -o ro,loop "$tmp/hfs.img" "$tmp/ro" || fail "read-only HFS+ mount failed"
if mkdir "$tmp/ro/old-ro" 2>/dev/null; then
    fail "old read-only HFS+ mount accepted a write"
fi
umount "$tmp/ro" || fail "could not unmount the read-only HFS+ volume"
echo "ok: read-only HFS+ refuses mkdir"

export IRIDIUM_VPOD_DEV="$LOOP" IRIDIUM_HFS_DRIVER="$tmp/hfs-driver"
sh "$poc/iridium-vpod" mount "$tmp/mnt" rw || fail "iridium-vpod did not mount HFS+ rw"
mounted "$tmp/mnt" || fail "HFS+ rw mount is not in /proc/mounts"
awk -v d="$tmp/mnt" '$2 == d { o = "," $4 "," } END { exit o !~ /,rw,/ }' /proc/mounts ||
    fail "HFS+ mounted read-only"
mkdir "$tmp/mnt/LinuxWrite" || fail "mkdir on HFS+ rw failed"
cp "$tmp/src.txt" "$tmp/mnt/LinuxWrite/copied.txt" || fail "copy onto HFS+ failed"
cmp -s "$tmp/src.txt" "$tmp/mnt/LinuxWrite/copied.txt" || fail "HFS+ copy differs"
for i in 1 2 3 4 5 6 7 8 9 10 11 12; do
    mkdir "$tmp/mnt/d$i" || fail "mkdir d$i on HFS+ failed"
done
sh "$poc/iridium-vpod" umount "$tmp/mnt" || fail "iridium-vpod umount failed"
mounted "$tmp/mnt" && fail "iridium-vpod umount left HFS+ mounted"
sync
journal_off "$tmp/hfs.img" || fail "journal still on after the Linux write"
fsck.hfsplus -f -n "$LOOP" > "$tmp/fsck1" 2>&1 || { cat "$tmp/fsck1"; fail "fsck after HFS+ write"; }
grep -q "appears to be OK" "$tmp/fsck1" || { cat "$tmp/fsck1"; fail "fsck after HFS+ write"; }
echo "ok: HFS+ journal off, rw write, unmount, fsck"

losetup -d "$LOOP"
journal_on "$tmp/hfs.img" || fail "could not set the journal bits again"
LOOP=$(losetup -f --show "$tmp/hfs.img")
export IRIDIUM_VPOD_DEV="$LOOP"
sh "$poc/iridium-vpod" mount "$tmp/mnt" rw || fail "HFS+ rw mount failed after journal re-enable"
mkdir "$tmp/mnt/AfterHostJournal" || fail "mkdir after journal re-enable failed"
echo again > "$tmp/mnt/AfterHostJournal/file.txt" || fail "write after journal re-enable failed"
sh "$poc/iridium-vpod" umount "$tmp/mnt" || fail "umount after journal re-enable failed"
mounted "$tmp/mnt" && fail "umount left HFS+ mounted after journal re-enable"
sync
journal_off "$tmp/hfs.img" || fail "journal stayed on after the second Linux mount"
fsck.hfsplus -f -n "$LOOP" > "$tmp/fsck2" 2>&1 || { cat "$tmp/fsck2"; fail "fsck after journal re-enable"; }
grep -q "appears to be OK" "$tmp/fsck2" || { cat "$tmp/fsck2"; fail "fsck after journal re-enable"; }
echo "ok: journal re-enable is turned off again, fsck OK"
losetup -d "$LOOP"

# --- podium-drive HFS+ ---
# podium-drive path accepts a bare HFS+ volume only as a block device.
truncate -s 96M "$tmp/drive.img"
LOOP=$(losetup -f --show "$tmp/drive.img")
mkfs.hfsplus -J -v IPOD "$LOOP" >/dev/null || fail "mkfs.hfsplus -J for podium-drive failed"
echo "$LOOP" > "$tmp/drive-scratch"
export PODIUM_DRIVE_SCRATCH="$tmp/drive-scratch" IRIDIUM_HFS_DRIVER="$tmp/hfs-driver"

echo stock > "$tmp/stock-driver"
if IRIDIUM_HFS_DRIVER="$tmp/stock-driver" sh "$poc/podium-drive" mount "$tmp/dmnt" rw; then
    fail "podium-drive mounted HFS+ rw without the iridium-1 driver"
fi
mounted "$tmp/dmnt" && fail "podium-drive left HFS+ mounted after a refused rw"
echo "ok: podium-drive rw refuses HFS+ without the write-safe driver"

sh "$poc/podium-drive" mount "$tmp/dmnt" rw || fail "podium-drive did not mount HFS+ rw"
mounted "$tmp/dmnt" || fail "podium-drive HFS+ rw mount is not in /proc/mounts"
awk -v d="$tmp/dmnt" '$2 == d { o = "," $4 "," } END { exit o !~ /,rw,/ }' /proc/mounts ||
    fail "podium-drive mounted HFS+ read-only"
mkdir "$tmp/dmnt/DriveWrite" || fail "mkdir on podium-drive HFS+ rw failed"
cp "$tmp/src.txt" "$tmp/dmnt/DriveWrite/copied.txt" || fail "copy onto podium-drive HFS+ failed"
cmp -s "$tmp/src.txt" "$tmp/dmnt/DriveWrite/copied.txt" || fail "podium-drive HFS+ copy differs"
sh "$poc/podium-drive" umount "$tmp/dmnt" || fail "podium-drive umount failed"
mounted "$tmp/dmnt" && fail "podium-drive umount left HFS+ mounted"
sync
losetup "$LOOP" >/dev/null 2>&1 || LOOP=$(losetup -f --show "$tmp/drive.img")
journal_off "$tmp/drive.img" || fail "journal still on after the podium-drive write"
fsck.hfsplus -f -n "$LOOP" > "$tmp/fsckd1" 2>&1 || { cat "$tmp/fsckd1"; fail "fsck after podium-drive HFS+ write"; }
grep -q "appears to be OK" "$tmp/fsckd1" || { cat "$tmp/fsckd1"; fail "fsck after podium-drive HFS+ write"; }
echo "ok: podium-drive HFS+ journal off, rw write, unmount, fsck"

losetup -d "$LOOP" 2>/dev/null || :
journal_on "$tmp/drive.img" || fail "could not set the podium-drive journal bits again"
LOOP=$(losetup -f --show "$tmp/drive.img")
echo "$LOOP" > "$tmp/drive-scratch"
sh "$poc/podium-drive" mount "$tmp/dmnt" rw || fail "podium-drive HFS+ rw mount failed after journal re-enable"
mkdir "$tmp/dmnt/AfterHostJournal" || fail "mkdir after podium-drive journal re-enable failed"
echo again > "$tmp/dmnt/AfterHostJournal/file.txt" || fail "write after podium-drive journal re-enable failed"
sh "$poc/podium-drive" umount "$tmp/dmnt" || fail "podium-drive umount after journal re-enable failed"
mounted "$tmp/dmnt" && fail "podium-drive umount left HFS+ mounted after journal re-enable"
sync
losetup "$LOOP" >/dev/null 2>&1 || LOOP=$(losetup -f --show "$tmp/drive.img")
journal_off "$tmp/drive.img" || fail "journal stayed on after the second podium-drive mount"
fsck.hfsplus -f -n "$LOOP" > "$tmp/fsckd2" 2>&1 || { cat "$tmp/fsckd2"; fail "fsck after podium-drive journal re-enable"; }
grep -q "appears to be OK" "$tmp/fsckd2" || { cat "$tmp/fsckd2"; fail "fsck after podium-drive journal re-enable"; }
echo "ok: podium-drive journal re-enable is turned off again, fsck OK"
losetup -d "$LOOP" 2>/dev/null || :

# --- FAT32 ---
if command -v mkfs.vfat >/dev/null 2>&1; then
    truncate -s 96M "$tmp/fat.img"
    mkfs.vfat -F 32 -n IPOD "$tmp/fat.img" >/dev/null || fail "mkfs.vfat failed"
    FLOOP=$(losetup -f --show "$tmp/fat.img")
    export IRIDIUM_VPOD_DEV="$FLOOP"
    sh "$poc/iridium-vpod" mount "$tmp/fmnt" rw || fail "FAT32 rw mount failed"
    mkdir "$tmp/fmnt/LinuxWrite" || fail "mkdir on FAT32 failed"
    cp "$tmp/src.txt" "$tmp/fmnt/LinuxWrite/copied.txt" || fail "copy onto FAT32 failed"
    sh "$poc/iridium-vpod" umount "$tmp/fmnt" || fail "FAT32 umount failed"
    mounted "$tmp/fmnt" && fail "FAT32 umount left the volume mounted"
    if command -v fsck.vfat >/dev/null 2>&1; then
        fsck.vfat -n "$FLOOP" > "$tmp/fsckfat" 2>&1 || { cat "$tmp/fsckfat"; fail "fsck.vfat"; }
    fi
    losetup -d "$FLOOP"
    echo "ok: FAT32 rw write still works"

    truncate -s 96M "$tmp/dfat.img"
    DFLOOP=$(losetup -f --show "$tmp/dfat.img")
    mkfs.vfat -F 32 -n IPOD "$DFLOOP" >/dev/null || fail "mkfs.vfat for podium-drive failed"
    echo "$DFLOOP" > "$tmp/drive-scratch"
    sh "$poc/podium-drive" mount "$tmp/dfmnt" rw || fail "podium-drive FAT32 rw mount failed"
    mkdir "$tmp/dfmnt/DriveWrite" || fail "mkdir on podium-drive FAT32 failed"
    cp "$tmp/src.txt" "$tmp/dfmnt/DriveWrite/copied.txt" || fail "copy onto podium-drive FAT32 failed"
    sh "$poc/podium-drive" umount "$tmp/dfmnt" || fail "podium-drive FAT32 umount failed"
    mounted "$tmp/dfmnt" && fail "podium-drive FAT32 umount left the volume mounted"
    losetup "$DFLOOP" >/dev/null 2>&1 || DFLOOP=$(losetup -f --show "$tmp/dfat.img")
    if command -v fsck.vfat >/dev/null 2>&1; then
        fsck.vfat -n "$DFLOOP" > "$tmp/fsckdfat" 2>&1 || { cat "$tmp/fsckdfat"; fail "fsck.vfat podium-drive"; }
    fi
    losetup -d "$DFLOOP" 2>/dev/null || :
    echo "ok: podium-drive FAT32 rw write still works"
else
    echo "SKIP: mkfs.vfat missing; FAT32 write not run"
fi

echo "test-hfs-rw-mount: PASS"
