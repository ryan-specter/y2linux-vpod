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

# IRIDIUM_MKFS_HFS picks another build (the 32-bit ARM pass uses the
# player's static one); the default is the host build.
mkfs=${IRIDIUM_MKFS_HFS:-"$root/firmware/.cache/hfsprogs-build/out-host/mkfs.hfsplus"}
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
    IRIDIUM_VPOD=/nonexistent IRIDIUM_LIBRARY=/nonexistent \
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
[ "$(dd if="$img" bs=1 skip=$((32768 * 512 + 3)) count=8 2>/dev/null)" != "MSDOS5.0" ] ||
    fail "erase for Mac left a stale FAT boot sector behind"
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
   IRIDIUM_MKFS_FAT=/bin/false IRIDIUM_VPOD=/nonexistent IRIDIUM_LIBRARY=/nonexistent \
       sh "$poc/iridium-format-vpod" --mac >"$tmp/n.txt" 2>&1; then
    fail "a run without consent formatted the drive"
fi
grep -q "refusing to erase" "$tmp/n.txt" || fail "the refusal is unclear"
cmp -s "$img" "$tmp/keep.img" || fail "the drive changed without consent"
pass "no erase without explicit consent"

# Converting a Mac-formatted (0xAF) drive back to FAT32 must clear the old
# HFS+ header and switch the MBR partition type back to 0x0B.
if command -v mkfs.fat >/dev/null 2>&1; then
    rt="$tmp/roundtrip.img"
    truncate -s 320M "$rt"
    python3 - "$rt" <<'PY'
import struct, sys
lba, secs = 32768, 320 * 2048 - 32768
with open(sys.argv[1], "r+b") as f:
    mbr = bytearray(512)
    mbr[446:462] = struct.pack("<B3sB3sII", 0, b"\0\0\0", 0, b"\0\0\0", 63, lba - 63)
    mbr[462:478] = struct.pack("<B3sB3sII", 0, b"\0\0\0", 0x0b, b"\0\0\0", lba, secs)
    mbr[510:512] = b"\x55\xaa"
    f.seek(0); f.write(mbr)
    f.seek(lba * 512); f.write(b"\xeb\x58\x90MSDOS5.0")
PY
    IRIDIUM_FORMAT_SLICE_TEST=1 IRIDIUM_FORMAT_IMG="$rt" \
    IRIDIUM_MKFS_HFS="$mkfs" IRIDIUM_MKFS_FAT="$(command -v mkfs.fat)" \
    IRIDIUM_VPOD=/nonexistent IRIDIUM_LIBRARY=/nonexistent \
        sh "$poc/iridium-format-vpod" --mac --yes >/dev/null ||
        fail "roundtrip erase for Mac failed"
    [ "$(dd if="$rt" bs=1 skip=466 count=1 2>/dev/null | od -An -tx1 | tr -d ' \n')" = af ] ||
        fail "roundtrip partition type is not af"
    [ "$(dd if="$rt" bs=1 skip=$((32768 * 512 + 3)) count=8 2>/dev/null)" != "MSDOS5.0" ] ||
        fail "roundtrip erase for Mac kept stale FAT header"
    IRIDIUM_FORMAT_SLICE_TEST=1 IRIDIUM_FORMAT_IMG="$rt" \
    IRIDIUM_MKFS_HFS="$mkfs" IRIDIUM_MKFS_FAT="$(command -v mkfs.fat)" \
    IRIDIUM_VPOD=/nonexistent IRIDIUM_LIBRARY=/nonexistent \
        sh "$poc/iridium-format-vpod" --yes >/dev/null ||
        fail "erase for Windows refused to convert an HFS+ volume"
    [ "$(dd if="$rt" bs=1 skip=466 count=1 2>/dev/null | od -An -tx1 | tr -d ' \n')" = 0b ] ||
        fail "roundtrip partition type did not return to 0b (FAT32)"
    [ "$(dd if="$rt" bs=1 skip=$((32768 * 512 + 82)) count=5 2>/dev/null)" = "FAT32" ] ||
        fail "roundtrip FAT32 signature missing"
    [ "$(dd if="$rt" bs=1 skip=$((32768 * 512 + 1024)) count=2 2>/dev/null)" != "H+" ] ||
        fail "erase for Windows left a stale HFS+ header behind"
    pass "erase switches cleanly between Mac (HFS+) and Windows (FAT32)"
fi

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
IRIDIUM_MKFS_FAT=/bin/false IRIDIUM_VPOD=/nonexistent IRIDIUM_LIBRARY=/nonexistent \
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
# The image is a real FAT32 volume, not zeroes: a bare volume's boot sector
# ends in 0x55AA exactly like a partition table, and reading that as a table
# gave partition type 0x00 and refused the erase on the layout the player
# shipped with.
if command -v mkfs.fat >/dev/null 2>&1; then
    win="$tmp/whole-win.img"
    rm -f "$win"
    truncate -s 64M "$win"
    mkfs.fat -F 32 -n IPOD "$win" >/dev/null 2>&1 || fail "could not make the bare FAT32 test drive"
    IRIDIUM_FORMAT_SLICE_TEST=1 IRIDIUM_FORMAT_IMG="$win" IRIDIUM_MKFS_HFS="$mkfs" \
    IRIDIUM_MKFS_FAT="$(command -v mkfs.fat)" IRIDIUM_VPOD=/nonexistent IRIDIUM_LIBRARY=/nonexistent \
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

# The FAT32 erase writes the volume's first iPod files (SysInfo and the empty
# iTunesDB), and a failure after the mount still unmounts. The mount itself is
# a stand-in - a host has no player volume - but the tool, the library writer
# and the cleanup path are the real ones.
if command -v cc >/dev/null 2>&1 && command -v mkfs.fat >/dev/null 2>&1; then
    lib="$tmp/podium-library"
    cc -std=gnu99 -O2 -o "$lib" "$poc/podium-library.c" || fail "could not build the host library writer"
    cat > "$tmp/fake-vpod" <<'EOF'
#!/bin/sh
# A stand-in for iridium-vpod: mount succeeds and the calls are recorded.
echo "$1 ${2:-}" >> "$FAKE_VPOD_LOG"
[ "$1" = umount ] && [ "${FAKE_VPOD_FAIL_UMOUNT:-}" = 1 ] && exit 1
exit 0
EOF
    cat > "$tmp/fake-usb" <<'EOF'
#!/bin/sh
# write-sysinfo MOUNT: the real tool writes the model and serial here.
[ "$1" = write-sysinfo ] || exit 1
mkdir -p "$2/iPod_Control/Device" && echo "model=Iridium" > "$2/iPod_Control/Device/SysInfo"
EOF
    chmod 755 "$tmp/fake-vpod" "$tmp/fake-usb"
    fake_log="$tmp/vpod.log"
    round="$tmp/fat32.img"
    # Over 256 MiB so the 4096-byte-sector FAT32 erase has 65525 clusters.
    truncate -s 320M "$round"
    mkfs.fat -F 32 -n IPOD "$round" >/dev/null 2>&1 || fail "could not make the FAT32 test drive"
    mkdir -p "$tmp/mnt-run"
    run_fat() {        # extra NAME=value assignments in "$@"
        env TMPDIR="$tmp/mnt-run" IRIDIUM_FORMAT_IMG="$round" \
            IRIDIUM_MKFS_FAT="$(command -v mkfs.fat)" IRIDIUM_VPOD="$tmp/fake-vpod" \
            IRIDIUM_PODIUM_USB="$tmp/fake-usb" IRIDIUM_PODIUM_LIBRARY="$lib" \
            IRIDIUM_VOLUME_MANIFEST="$tmp/manifest" IRIDIUM_LIBRARY=/bin/true \
            FAKE_VPOD_LOG="$fake_log" "$@" \
            sh "$poc/iridium-format-vpod" --yes
    }
    : > "$fake_log"
    out=$(run_fat 2>&1) || fail "the FAT32 erase failed: $out"
    case "$out" in *"FAT32 formatted"*) ;; *) fail "the tool did not report a FAT32 volume: $out" ;; esac
    grep -q '^mount ' "$fake_log" || fail "the fake volume was never mounted"
    grep -q '^umount ' "$fake_log" || fail "the fake volume was not unmounted"
    db=$(find "$tmp/mnt-run" -name iTunesDB -type f 2>/dev/null | head -n 1)
    [ -n "$db" ] || fail "the erase wrote no iTunesDB"
    [ "$(dd if="$db" bs=1 count=4 2>/dev/null)" = mhbd ] || fail "the erase's iTunesDB is not an mhbd database"
    sys=$(find "$tmp/mnt-run" -name SysInfo -type f 2>/dev/null | head -n 1)
    [ -n "$sys" ] || fail "the erase wrote no SysInfo"
    pass "the FAT32 erase writes SysInfo and the empty database"

    # A writer failure after the mount must unmount: before this fix the die
    # left the volume mounted and the next erase could not mount it.
    : > "$fake_log"
    if out=$(run_fat IRIDIUM_PODIUM_LIBRARY=/bin/false 2>&1); then
        fail "the FAT32 erase reported success with a failing database writer"
    fi
    case "$out" in
    *"iTunesDB could not be written"*) ;;
    *) fail "the failure does not name the database: $out" ;;
    esac
    grep -q '^umount ' "$fake_log" || fail "a failed erase left the volume mounted"
    pass "a failed erase unmounts the volume"

    # A normal unmount failure must not report a ready volume: the next erase
    # would not be able to mount it.
    : > "$fake_log"
    if out=$(run_fat FAKE_VPOD_FAIL_UMOUNT=1 2>&1); then
        fail "a failing unmount was reported as a ready volume"
    fi
    case "$out" in
    *"could not be unmounted"*) ;;
    *) fail "the unmount failure is not named: $out" ;;
    esac
    grep -q '^umount ' "$fake_log" || fail "the unmount was not attempted"
    pass "a failing unmount is fatal"
else
    echo "skip: no cc or mkfs.fat for the FAT32 erase test"
fi

echo "test-format-mac: ok"
