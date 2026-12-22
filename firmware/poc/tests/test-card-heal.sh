#!/bin/sh
# Checks that iridium-vpod opens a Windows-format vPod for writing whenever the
# card allows it, on real FAT32 volumes behind real loop devices:
#   - a volume that was not closed and has damage in it is repaired, its files
#     kept, and mounted for writing;
#   - a folder the kernel has turned read-only is opened again for writing;
#   - a card that takes no writes at all is refused with words for its owner;
#   - several parts of Iridium at once share one file system, which no repair
#     touches while it is open.
# It does not prove what a worn-out card does, only one that says it is
# read-only. Needs root, loop devices, mkfs.vfat and fsck.vfat:
#   sudo sh firmware/poc/tests/test-card-heal.sh
set -u
[ "$(id -u)" = 0 ] && command -v mkfs.vfat >/dev/null && command -v losetup >/dev/null ||
    { echo "test-card-heal: SKIP (needs root, loop devices and mkfs.vfat)"; exit 0; }
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d); at=$tmp/at; dev=
mkdir -p "$at" /data/podium/logs
vpod() { IRIDIUM_VPOD_DEV=$dev IRIDIUM_VPOD_SHARE=$tmp/share sh "$here/../iridium-vpod" "$@"; }
done_with() {
    mountpoint -q "$at" && vpod umount "$at"
    [ -z "$dev" ] || losetup -d "$dev" 2>/dev/null
}
trap 'done_with; rm -rf "$tmp"' EXIT
fail() { echo "test-card-heal: FAIL: $*"; tail -5 /data/podium/logs/vpod-mount.log; exit 1; }
is_rw() { awk -v d="$at" '$2 == d { o = "," $4 "," } END { exit o !~ /,rw,/ }' /proc/mounts; }

truncate -s 300M "$tmp/card.img"
mkfs.vfat -F 32 -n IPOD "$tmp/card.img" >/dev/null
dev=$(losetup -f --show "$tmp/card.img")
vpod mount "$at" rw || fail "a good volume did not mount"
is_rw || fail "a good volume is read-only"
mkdir -p "$at/iPod_Control/Music"
head -c 3000000 /dev/urandom > "$at/iPod_Control/Music/song"
want=$(md5sum < "$at/iPod_Control/Music/song")
vpod umount "$at"

# What a lost battery leaves: the volume still marked open, and a chain of
# clusters in both FATs that no file owns.
python3 -I - "$dev" <<'PY'
import struct, sys
f = open(sys.argv[1], "r+b")
b = f.read(512)
bps, spc, rsv, nfat = struct.unpack_from("<HBHB", b, 11)
size = struct.unpack_from("<I", b, 36)[0]
f.seek(65); f.write(b"\x01")
for n in range(nfat):
    fat = (rsv + n * size) * bps
    f.seek(fat + 40000 * 4); f.write(struct.pack("<III", 40001, 40002, 0x0FFFFFFF))
f.flush()
PY
fsck.vfat -n "$dev" >/dev/null 2>&1 && fail "the damage is not there"
vpod mount "$at" rw || fail "a damaged volume was not repaired"
is_rw || fail "a repaired volume is read-only"
[ "$(md5sum < "$at/iPod_Control/Music/song")" = "$want" ] || fail "the repair lost a song"

# The kernel's answer to a mistake it meets: read-only from then on.
mount -o remount,ro "$at"
is_rw && fail "the folder did not turn read-only"
vpod mount "$at" rw || fail "a read-only folder was not opened again"
is_rw && touch "$at/written" || fail "the folder still takes no writes"
vpod umount "$at"
fsck.vfat -n "$dev" >/dev/null 2>&1 || fail "the volume is still damaged"

# Two parts of Iridium at once: one file system, and no repair under it.
at2=$tmp/at2; repairs=$(grep -c 'repair' /data/podium/logs/vpod-mount.log)
vpod mount "$at" rw && echo one > "$at/from-a" || fail "the first user got no card"
vpod mount "$at2" rw || fail "the second user got no card"
[ "$(cat "$at2/from-a" 2>/dev/null)" = one ] || fail "the second user does not see the first one's file"
[ "$(stat -c %d "$at")" = "$(stat -c %d "$at2")" ] || fail "the card was opened as two file systems"
vpod umount "$at"
echo two > "$at2/from-b" || fail "the second user lost the card with the first"
vpod umount "$at2"
[ "$(grep -c 'repair' /data/podium/logs/vpod-mount.log)" = "$repairs" ] || fail "an open card was repaired"

# Ten that start in the same moment, as at a start of the player.
for i in 0 1 2 3 4 5 6 7 8 9; do
    ( vpod mount "$tmp/m$i" rw && head -c 200000 /dev/zero > "$tmp/m$i/file$i"; vpod umount "$tmp/m$i" ) &
done
wait
fsck.vfat -n "$dev" >/dev/null 2>&1 || fail "ten users at once damaged the volume"
vpod mount "$at" ro
for i in 0 1 2 3 4 5 6 7 8 9; do
    [ "$(stat -c %s "$at/file$i" 2>/dev/null)" = 200000 ] || fail "file$i of ten users at once is missing"
done
[ "$(md5sum < "$at/iPod_Control/Music/song")" = "$want" ] || fail "ten users at once lost a song"
vpod umount "$at"
[ -z "$(losetup -a | grep -F "$dev:" -v | grep -F "$dev")" ] || fail "a loop device was left behind"

losetup -d "$dev"; dev=$(losetup -r -f --show "$tmp/card.img")
said=$(vpod mount "$at" rw 2>&1) && fail "a write-protected card was mounted for writing"
case "$said" in *"can't be written to"*) ;; *) fail "no reason for a write-protected card: $said";; esac
echo "test-card-heal: PASS"
