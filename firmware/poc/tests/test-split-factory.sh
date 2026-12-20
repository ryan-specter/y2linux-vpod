#!/bin/sh
# Checks the first step of Iridium's full reset (vPod Drive > Erase microSD
# card): `iridium-split factory` puts a card that was split between Y2Linux
# and the vPod drive back the way a new card comes - one exFAT partition,
# 4 MiB aligned, that card-info reports as "single", so Iridium offers the
# card's set-up again. Then `stage` sets the erased card up as a new one, so
# the reset ends in a card the player can use. The card is an image file;
# the internal-storage refusal is checked with a name, not a device.
#
# Usage: sh firmware/poc/tests/test-split-factory.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

for t in mkfs.exfat fsck.exfat mkfs.fat sfdisk; do
    if ! command -v "$t" >/dev/null 2>&1; then
        echo "skip: $t is not installed"
        exit 0
    fi
done
img="$tmp/card.img"
truncate -s 2G "$img"

split() {
    IRIDIUM_SPLIT_CARD="$img" IRIDIUM_SPLIT_STATE="$tmp/state" \
    IRIDIUM_MKFS_FAT="$(command -v mkfs.fat)" \
    IRIDIUM_MKFS_EXFAT="$(command -v mkfs.exfat)" \
    IRIDIUM_VPOD=/nonexistent IRIDIUM_PODIUM_USB=/nonexistent \
    IRIDIUM_PODIUM_LIBRARY=/nonexistent IRIDIUM_SPLIT_MIN_SIDE=262144 \
        sh "$poc/iridium-split" "$@"
}

# A split card first: the state the owner's card is in before a reset.
split stage 50 > "$tmp/stage1" 2>&1 || true
[ "$(split card-info)" = "split 2048" ] ||
    fail "the card was not split before the reset: $(split card-info); $(cat "$tmp/stage1")"
mkdir -p "$tmp/state" && : > "$tmp/state/journal"

split factory > "$tmp/out" 2>&1 || { cat "$tmp/out" >&2; fail "factory failed"; }
[ "$(split card-info)" = "single 2048" ] ||
    fail "after factory the card reads '$(split card-info)', not a new card"
start=$(sfdisk -d "$img" | awk -F'[=,]' '/start=/{gsub(/ /,"",$2); print $2; exit}')
[ "$start" = 8192 ] || fail "the partition starts at sector $start, not 8192 (4 MiB)"
sfdisk -d "$img" | grep -q "type=7" || fail "the partition type is not 7 (exFAT)"
dd if="$img" of="$tmp/p1" bs=4194304 skip=1 count=8 2>/dev/null
[ "$(dd if="$tmp/p1" bs=1 skip=3 count=8 2>/dev/null)" = "EXFAT   " ] ||
    fail "the partition has no exFAT boot sector"
[ ! -e "$tmp/state" ] || fail "the old split's undo record was kept"
pass "factory erases a split card to one aligned exFAT partition"

# The erased card is set up again as a new card.
split stage 50 > "$tmp/stage2" 2>&1 || true
[ "$(split card-info)" = "split 2048" ] ||
    fail "the erased card could not be set up again: $(cat "$tmp/stage2")"
pass "an erased card is set up again as a new one"

# Internal storage is never erased.
if IRIDIUM_SPLIT_CARD=/dev/mmcblk0 sh "$poc/iridium-split" factory > "$tmp/int" 2>&1; then
    fail "factory ran on internal storage"
fi
grep -q "refusing to partition internal storage\|no microSD card" "$tmp/int" ||
    fail "internal storage was refused for the wrong reason: $(cat "$tmp/int")"
pass "factory refuses internal storage"

echo "test-split-factory: ok"
