#!/bin/sh
# Checks that the firmware extent only covers a disk that really has a
# firmware partition.
#
# A drive *file* with a partition table has the firmware partition at sector
# 63, and standing in for it from the internal MMC is invisible. The card's
# vPod partition can instead be a whole FAT32 or HFS+ volume with no table
# inside it; its own boot sector, FAT and root directory live at those very
# sectors, so an extent there replaces the guest's file system with firmware
# bytes and its music reads back as noise. That map must stay empty.
#
# Usage: sh firmware/poc/tests/test-firmware-map.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

drv="$poc/podium-drive"
sh -n "$drv" || fail "podium-drive has a syntax error"

mkdir -p "$tmp/card"
printf 'firmware bytes for the partition\n' > "$tmp/fw.bin"

map() {             # map DRIVE_IMAGE OUT_FILE
    printf '%s\n' "$1" > "$tmp/scratch"
    PODIUM_CARD="$tmp/card" PODIUM_DRIVE_SCRATCH="$tmp/scratch" \
    PODIUM_PARTITION="$tmp/none" PODIUM_FIRMWARE="$tmp/fw.bin" \
        sh "$drv" firmware-map "$2" >"$tmp/out" 2>"$tmp/err"
}

# A disk with a partition table: sector 63 is the firmware partition and the
# data volume starts at 32768, so the map may cover 63.
truncate -s 4M "$tmp/tabled.img"
printf '\125\252' | dd of="$tmp/tabled.img" bs=1 seek=510 conv=notrunc 2>/dev/null
map "$tmp/tabled.img" "$tmp/m1"
grep -q '^63 ' "$tmp/m1" || fail "a tabled disk lost its firmware extent"
pass "a disk with a partition table keeps the firmware extent"

# A whole FAT32 volume: its boot sector carries 0x55AA just like a partition
# table does, which is why the signature alone is not the test.
truncate -s 4M "$tmp/bare.img"
printf '\353\130\220mkfs.fat\000\002\001\000\002\000\002\000\000\360\377\000' |
    dd of="$tmp/bare.img" conv=notrunc 2>/dev/null
printf 'FAT32   ' | dd of="$tmp/bare.img" bs=1 seek=82 conv=notrunc 2>/dev/null
printf '\125\252' | dd of="$tmp/bare.img" bs=1 seek=510 conv=notrunc 2>/dev/null
map "$tmp/bare.img" "$tmp/m2"
[ -s "$tmp/m2" ] && fail "a bare volume was given a firmware extent"
grep -q 'no partition table' "$tmp/err" || fail "the reason is not logged"
pass "a whole volume keeps its own sectors"

# A missing firmware still fails, as before: an empty map is not a silent
# success that hides a broken install.
mv "$tmp/fw.bin" "$tmp/fw.gone"
if map "$tmp/tabled.img" "$tmp/m3"; then
    fail "a missing firmware was accepted"
fi
pass "a missing firmware is still an error"

echo "test-firmware-map: ok"
