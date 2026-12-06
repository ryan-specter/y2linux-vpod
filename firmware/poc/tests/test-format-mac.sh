#!/bin/sh
# Checks "Erase for Mac": iridium-format-vpod --mac turns the vPod disk's data
# partition into an empty HFS+ volume, on the host, with no card and no Mac.
#
# What it proves: the partition type a Mac expects is written, an HFS+ volume
# header really lands at the partition's first sector (not at sector 0, where
# it would overwrite the partition table), the partition table and the
# firmware partition are untouched, and a re-run over the HFS+ volume works
# (the owner may erase twice).
#
# The formatter is the player's own source built for this machine:
#   firmware/poc/hfsprogs/build-fsck-hfsplus.sh --host
# Skips with a clear line when that build is missing, so it never passes by
# accident.
#
# Usage: sh firmware/poc/tests/test-format-mac.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
root=$(cd "$poc/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

mkfs="$root/firmware/.cache/hfsprogs-build/out-host/mkfs.hfsplus"
if [ ! -x "$mkfs" ]; then
    echo "skip: no host mkfs.hfsplus (run firmware/poc/hfsprogs/build-fsck-hfsplus.sh --host)"
    exit 0
fi

# A drive image shaped like the vPod's: MBR, a firmware partition at sector 63
# and a FAT32 data partition at sector 32768 (16 MB in).
img="$tmp/drive.img"
python3 - "$img" <<'PY'
import struct, sys
path = sys.argv[1]
lba, secs = 32768, 65536
size = (lba + secs) * 512
with open(path, "wb") as f:
    f.truncate(size)
    mbr = bytearray(512)
    mbr[446:462] = struct.pack("<B3sB3sII", 0, b"\0\0\0", 0, b"\0\0\0", 63, lba - 63)
    mbr[462:478] = struct.pack("<B3sB3sII", 0, b"\0\0\0", 0x0b, b"\0\0\0", lba, secs)
    mbr[510:512] = b"\x55\xaa"
    f.seek(0); f.write(mbr)
    f.seek(63 * 512); f.write(b"\xa5" * 4096)          # stand-in firmware bytes
    f.seek(lba * 512); f.write(b"\xeb\x58\x90MSDOS5.0")  # a FAT boot sector
PY

run() {
    IRIDIUM_FORMAT_SLICE_TEST=1 IRIDIUM_FORMAT_IMG="$img" \
    IRIDIUM_MKFS_HFS="$mkfs" IRIDIUM_MKFS_FAT=/bin/false \
    IRIDIUM_VPOD=/nonexistent IRIDIUM_LIB=/nonexistent \
        sh "$poc/iridium-format-vpod" "$@"
}

out=$(run --mac --yes) || fail "erase for Mac failed: $out"
case "$out" in
*"HFS+ formatted"*) ;;
*) fail "the tool did not report an HFS+ volume: $out" ;;
esac

type=$(dd if="$img" bs=1 skip=466 count=1 2>/dev/null | od -An -tx1 | tr -d ' \n')
[ "$type" = af ] || fail "partition 2 type is $type, not af (HFS+)"
sig=$(dd if="$img" bs=1 skip=$((32768 * 512 + 1024)) count=2 2>/dev/null)
[ "$sig" = "H+" ] || fail "no HFS+ volume header at the data partition"
[ "$(dd if="$img" bs=1 skip=$((63 * 512)) count=1 2>/dev/null | od -An -tx1 | tr -d ' \n')" = a5 ] ||
    fail "the firmware partition changed"
[ "$(dd if="$img" bs=1 skip=446 count=1 2>/dev/null | od -An -tx1 | tr -d ' \n')" = 00 ] ||
    fail "the firmware partition's MBR entry changed"
pass "erase for Mac writes an HFS+ volume in the data partition"

# Erasing again over the HFS+ volume is what a second owner action does.
run --mac --yes >/dev/null || fail "a second erase for Mac refused the HFS+ drive"
[ "$(dd if="$img" bs=1 skip=$((32768 * 512 + 1024)) count=2 2>/dev/null)" = "H+" ] ||
    fail "the re-erase lost the volume header"
pass "erase for Mac can be repeated"

# Without --yes nothing is erased, whichever system was chosen.
cp "$img" "$tmp/keep.img"
if IRIDIUM_FORMAT_SLICE_TEST=1 IRIDIUM_FORMAT_IMG="$tmp/keep.img" IRIDIUM_MKFS_HFS="$mkfs" \
   IRIDIUM_MKFS_FAT=/bin/false IRIDIUM_VPOD=/nonexistent IRIDIUM_LIB=/nonexistent \
       sh "$poc/iridium-format-vpod" --mac >"$tmp/n.txt" 2>&1; then
    fail "a run without consent formatted the drive"
fi
grep -q "refusing to erase" "$tmp/n.txt" || fail "the refusal is unclear"
cmp -s "$img" "$tmp/keep.img" || fail "the drive changed without consent"
pass "no erase without explicit consent"

# And the FAT erase refuses an HFS+ partition by name instead of making a
# half-converted disk.
if IRIDIUM_FORMAT_SLICE_TEST=1 IRIDIUM_FORMAT_IMG="$img" IRIDIUM_MKFS_FAT=/bin/false \
   IRIDIUM_VPOD=/nonexistent IRIDIUM_LIB=/nonexistent \
       sh "$poc/iridium-format-vpod" --yes >"$tmp/w.txt" 2>&1; then
    fail "erase for Windows accepted an HFS+ partition"
fi
grep -qi "Erase for Mac" "$tmp/w.txt" || fail "the Windows refusal does not say what to do"
pass "erase for Windows refuses a Mac volume and says why"

# The card layout this player ships: the vPod drive is a whole partition with
# no table inside it. The erase must format it in place rather than refuse it.
whole="$tmp/whole.img"
python3 - "$whole" <<'PY'
import sys
with open(sys.argv[1], "wb") as f:
    f.truncate(64 * 1024 * 1024)
    f.seek(1024); f.write(b"H+" + b"\0" * 8)   # an existing volume header
PY
IRIDIUM_FORMAT_SLICE_TEST=1 IRIDIUM_FORMAT_IMG="$whole" IRIDIUM_MKFS_HFS="$mkfs" \
IRIDIUM_MKFS_FAT=/bin/false IRIDIUM_VPOD=/nonexistent IRIDIUM_LIB=/nonexistent \
    sh "$poc/iridium-format-vpod" --mac --yes >/dev/null 2>&1 ||
    fail "erase for Mac refused a whole-partition drive"
# The drive must now carry an iPod's layout: a table, a firmware partition at
# sector 63 and the data volume at 32768 - the firmware extent covers 63.. and
# must not sit on top of the file system's own metadata.
[ "$(dd if="$whole" bs=1 skip=510 count=2 2>/dev/null | od -An -tx1 | tr -d ' \n')" = "55aa" ] ||
    fail "the erased drive has no partition table"
[ "$(dd if="$whole" bs=1 skip=466 count=1 2>/dev/null | od -An -tx1 | tr -d ' \n')" = "af" ] ||
    fail "the data partition is not marked HFS+"
[ "$(dd if="$whole" bs=1 skip=470 count=4 2>/dev/null | od -An -tu4 | tr -d ' \n')" = "32768" ] ||
    fail "the data partition does not start at sector 32768"
hdr=$(( (32768 + 2) * 512 ))
[ "$(dd if="$whole" bs=1 skip=$hdr count=2 2>/dev/null)" = "H+" ] ||
    fail "a whole-partition drive got no HFS+ volume header in its data partition"
pass "erase for Mac formats the card's whole-partition drive"

# The same bare drive erased for Windows gets the same table with a FAT32 data
# partition, which is the layout a guest's firmware extent can coexist with.
if command -v mkfs.fat >/dev/null 2>&1; then
    win="$tmp/whole-win.img"
    truncate -s 64M "$win"
    IRIDIUM_FORMAT_SLICE_TEST=1 IRIDIUM_FORMAT_IMG="$win" IRIDIUM_MKFS_HFS="$mkfs" \
    IRIDIUM_MKFS_FAT="$(command -v mkfs.fat)" IRIDIUM_VPOD=/nonexistent IRIDIUM_LIB=/nonexistent \
        sh "$poc/iridium-format-vpod" --yes >/dev/null 2>&1 ||
        fail "erase for Windows refused a whole-partition drive"
    [ "$(dd if="$win" bs=1 skip=510 count=2 2>/dev/null | od -An -tx1 | tr -d ' \n')" = "55aa" ] ||
        fail "the Windows erase wrote no partition table"
    [ "$(dd if="$win" bs=1 skip=466 count=1 2>/dev/null | od -An -tx1 | tr -d ' \n')" = "0b" ] ||
        fail "the Windows data partition is not FAT32"
    [ "$(dd if="$win" bs=1 skip=470 count=4 2>/dev/null | od -An -tu4 | tr -d ' \n')" = "32768" ] ||
        fail "the Windows data partition does not start at sector 32768"
    bpb=$(( 32768 * 512 ))
    [ "$(dd if="$win" bs=1 skip=$((bpb + 82)) count=5 2>/dev/null)" = "FAT32" ] ||
        fail "the Windows erase wrote no FAT32 volume at 32768"
    pass "erase for Windows gives a bare drive the iPod layout"
fi

echo "test-format-mac: ok"
