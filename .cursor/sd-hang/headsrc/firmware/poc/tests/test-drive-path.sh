#!/bin/sh
# test-drive-path: podium-drive path reports a drive only when its sectors
# really hold a FAT volume.
#
# Why: a card can carry the layout for a drive (a second partition marked
# type 0xda) with nothing formatted in it, and an interrupted create leaves a
# half-made drive file. Reporting either as the drive hands blank sectors to
# the front end, to USB disk mode and to iridium-rbroot, which swaps directory
# entries by offset. The copy of the script here points CARD, DRIVE and
# PARTITION at a temporary tree, so the check runs without a card; the
# partition branch needs a real block device and is left to the player.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

card=$tmp/card
mkdir -p "$card/.vpod"
# A copy with the paths of the temporary tree; nothing else about it changes.
sed -e "s|^CARD=.*|CARD=$card|" \
    -e "s|^DRIVE=.*|DRIVE=$card/.vpod/iPod.img|" \
    -e "s|^PARTITION=.*|PARTITION=$tmp/not-a-device|" \
    -e "s|^FIRMWARE=.*|FIRMWARE=$tmp/firmware.bin|" \
    "$here/../podium-drive" > "$tmp/podium-drive"
chmod +x "$tmp/podium-drive"
tool=$tmp/podium-drive

# A FAT32 boot sector at byte offset $2 of file $1: the volume name at BPB
# offset 82 and the 0x55AA signature at 510 are what has_fat looks for.
fat_boot() {
    python3 - "$1" "$2" <<'PY'
import sys
path, off = sys.argv[1], int(sys.argv[2])
with open(path, "r+b") as f:
    f.seek(off)
    boot = bytearray(512)
    boot[11:13] = (512).to_bytes(2, "little")
    boot[32:36] = (202299392).to_bytes(4, "little")
    boot[52:55] = b"FAT"
    boot[82:90] = b"FAT32   "
    boot[510:512] = b"\x55\xaa"
    f.write(boot)
PY
}

# Put one partition entry in a test image's MBR. LBA 0 is not part of the
# data volume; the entry is what a real disk uses to name the FAT32 or HFS+
# volume. A test that writes only the volume's boot sector would make the
# parser look at a table with no partitions, which is a truncated image, not
# a drive.
mbr_entry() {
    python3 - "$1" "$2" "$3" "$4" <<'PY'
import sys
path, start, kind, count = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4])
with open(path, "r+b") as f:
    f.seek(0)
    mbr = bytearray(f.read(512))
    off = 446
    mbr[off + 4] = kind
    mbr[off + 8:off + 12] = start.to_bytes(4, "little")
    mbr[off + 12:off + 16] = count.to_bytes(4, "little")
    mbr[510:512] = b"\x55\xaa"
    f.seek(0)
    f.write(mbr)
PY
}

# No drive file at all.
if "$tool" path >/dev/null 2>&1; then fail "path passed with no drive"; fi

# A half-made drive (an interrupted create): the file exists, the volume is
# still zeros.
truncate -s 4096K "$card/.vpod/iPod.img"
if "$tool" path >/dev/null 2>&1; then fail "path passed for an unformatted drive file"; fi

# A FAT boot sector at the start of the file is not the drive's volume: the
# volume begins at PART_LBA. Counting it would hide a truncated image.
fat_boot "$card/.vpod/iPod.img" 0
if "$tool" path >/dev/null 2>&1; then fail "path accepted a boot sector at offset 0"; fi

# The real thing: the volume's own boot sector at PART_LBA (32768 sectors).
fat_boot "$card/.vpod/iPod.img" $((32768 * 512))
mbr_entry "$card/.vpod/iPod.img" 32768 11 $((202332160 - 32768))
[ "$("$tool" path)" = "$card/.vpod/iPod.img" ] || fail "path did not report the drive file"

# The volume's sectors are the drive's sectors: what a reader finds at
# PART_LBA through the path is the FAT boot sector.
[ "$(dd if="$("$tool" path)" bs=512 skip=32768 count=1 2>/dev/null | od -An -c -j 82 -N 5 | tr -d ' ')" = "FAT32" ] \
    || fail "the reported drive does not start with its volume"

# The Classic view is rebuilt from the drive that is inserted now: its MBR
# names the firmware and the card's FAT32 partition at the card's own offset
# and size, and its extents point at the current drive path.
cvfw=$tmp/cv-fw.bin
cvdir=$tmp/cv-view
python3 - "$cvfw" <<'PY'
import sys
with open(sys.argv[1], "wb") as f:
    f.write(bytearray(8192))
    f.seek(0x100)
    f.write(b"]ih[")
PY
# A writable map left from an older layout is preferred by the front end, so
# the rebuild must not leave one behind.
mkdir -p "$cvdir"
echo "0 8 $cvdir/classic-view.img 0 w" > "$cvdir/classic.extents.w"
PODIUM_CLASSIC_FIRMWARE="$cvfw" PODIUM_CLASSIC_VIEW_DIR="$cvdir" \
    "$tool" classic-view > /dev/null || fail "classic-view failed"
[ ! -e "$cvdir/classic.extents.w" ] || fail "classic-view left a stale classic.extents.w"
[ "$(wc -c < "$cvdir/classic-view.img")" -eq 8192 ] || fail "view image is not two 4096-byte blocks"
[ "$(od -An -tx1 -j 446 -N 16 "$cvdir/classic-view.img" | tr -d ' \n')" = "00feffff00feffff0100000002000000" ] \
    || fail "view MBR firmware entry is wrong"
[ "$(od -An -tx1 -j 462 -N 16 "$cvdir/classic-view.img" | tr -d ' \n')" = "00feffff0bfeffff0400000000db8101" ] \
    || fail "view MBR data entry is wrong: $(od -An -tx1 -j 462 -N 16 "$cvdir/classic-view.img" | tr -d ' \n')"
[ "$(od -An -tx1 -j 510 -N 2 "$cvdir/classic-view.img" | tr -d ' \n')" = 55aa ] \
    || fail "view MBR has no signature"
# The disk the guest presents over USB starts after the firmware partition
# (view block 3) and, as on a real Classic, holds a table whose one FAT32
# entry starts at its block 1 (view block 4, the data entry above).
[ "$(od -An -tx1 -j $((4096 + 446)) -N 32 "$cvdir/classic-view.img" | tr -d ' \n')" = \
    "00feffff0bfeffff0100000000db810100000000000000000000000000000000" ] \
    || fail "presented-disk MBR entry is wrong: $(od -An -tx1 -j $((4096 + 446)) -N 16 "$cvdir/classic-view.img" | tr -d ' \n')"
[ "$(od -An -tx1 -j $((4096 + 510)) -N 2 "$cvdir/classic-view.img" | tr -d ' \n')" = 55aa ] \
    || fail "presented-disk MBR has no signature"
[ "$(sed -n '/^[^#]/p' "$cvdir/classic.extents")" = "0 8 $cvdir/classic-view.img 0 w
8 16 $cvfw 0 w
24 8 $cvdir/classic-view.img 8 w
32 202299392 $card/.vpod/iPod.img 32768 w" ] \
    || fail "classic-view extents do not name the current drive: $(cat "$cvdir/classic.extents")"
[ "$(cat "$cvdir/classic-view.size")" = $(( (32 + 202299392) * 512 )) ] \
    || fail "classic-view size is wrong"

# The iPod's firmware partition comes with the system image, and the iPod gets
# its own copy in /data. A first install, an erased /data and a copy cut short
# by a lost battery must all end with an iPod that finds its drive.
fwimg=$tmp/image-fw
mkdir -p "$tmp/data"
cp "$cvfw" "$fwimg"
fw_view() {         # fw_view COPY IMAGE
    PODIUM_CLASSIC_FIRMWARE="$1" PODIUM_CLASSIC_FIRMWARE_IMAGE="$2" \
    PODIUM_CLASSIC_VIEW_DIR="$cvdir" "$tool" classic-view
}
fw_view "$tmp/data/fw" "$fwimg" > /dev/null || fail "no view on a first install"
cmp -s "$fwimg" "$tmp/data/fw" || fail "the iPod did not get its firmware partition"
grep -qx "8 16 $tmp/data/fw 0 w" "$cvdir/classic.extents" || fail "the view does not use the iPod's own copy"
dd if="$fwimg" of="$tmp/data/fw" bs=4096 count=1 2>/dev/null
fw_view "$tmp/data/fw" "$fwimg" > /dev/null || fail "no view after a copy was cut short"
cmp -s "$fwimg" "$tmp/data/fw" || fail "a copy cut short was kept"
printf X | dd of="$tmp/data/fw" bs=1 seek=8000 conv=notrunc 2>/dev/null
fw_view "$tmp/data/fw" "$fwimg" > /dev/null || fail "no view on a later start"
[ "$(dd if="$tmp/data/fw" bs=1 skip=8000 count=1 2>/dev/null)" = X ] || fail "a later start undid the iPod's own write"
fw_view "$tmp/no-room/fw" "$fwimg" > /dev/null || fail "no view when /data has no room"
grep -qx "8 16 $fwimg 0 " "$cvdir/classic.extents" || fail "without a copy the image must be served read-only"
rc=0
fw_view "$tmp/no-room/fw" "$tmp/no-image" 2>"$tmp/fw.err" || rc=$?
[ "$rc" = 3 ] && grep -q "no Classic firmware" "$tmp/fw.err" || fail "missing firmware must end with status 3 (got $rc)"

# The Rockbox view is the drive with block 0 a table counting 4 KiB blocks:
# one FAT32 entry in slot 1 at the drive's own offset (32768 sectors = block
# 4096), and every other sector from the drive one for one. Its own 64 MiB
# drive, so the table and the file agree on the size.
rvdrv=$tmp/rb-drive.img
truncate -s 64M "$rvdrv"
fat_boot "$rvdrv" $((32768 * 512))
mbr_entry "$rvdrv" 32768 11 $((131072 - 32768))
echo "$rvdrv" > "$tmp/rb.scratch"
rvdir=$tmp/rb-view
PODIUM_DRIVE_SCRATCH="$tmp/rb.scratch" PODIUM_CARD=/nonexistent PODIUM_ROCKBOX_VIEW_DIR="$rvdir" \
    "$tool" rockbox-view > /dev/null || fail "rockbox-view failed"
[ "$(wc -c < "$rvdir/rockbox-view.img")" -eq 4096 ] || fail "Rockbox view table is not one 4096-byte block"
[ "$(od -An -tx1 -j 446 -N 32 "$rvdir/rockbox-view.img" | tr -d ' \n')" = \
    "0000000000000000000000000000000000feffff0bfeffff0010000000300000" ] \
    || fail "Rockbox view entries are wrong: $(od -An -tx1 -j 446 -N 32 "$rvdir/rockbox-view.img" | tr -d ' \n')"
[ "$(od -An -tx1 -j 510 -N 2 "$rvdir/rockbox-view.img" | tr -d ' \n')" = 55aa ] \
    || fail "Rockbox view table has no signature"
[ "$(sed -n '/^[^#]/p' "$rvdir/rockbox.extents")" = "0 8 $rvdir/rockbox-view.img 0 w
8 131064 $rvdrv 8 w" ] \
    || fail "rockbox-view extents are wrong: $(cat "$rvdir/rockbox.extents")"
[ "$(cat "$rvdir/rockbox-view.size")" = $((131072 * 512)) ] || fail "rockbox-view size is wrong"
# A FAT32 entry off a 4 KiB block is refused, not rounded, and so is one
# that runs past the end of the drive.
mbr_entry "$rvdrv" 32767 11 $((131072 - 32768))
if PODIUM_DRIVE_SCRATCH="$tmp/rb.scratch" PODIUM_CARD=/nonexistent PODIUM_ROCKBOX_VIEW_DIR="$tmp/rb-odd" \
    "$tool" rockbox-view > /dev/null 2>&1; then
    fail "rockbox-view accepted a FAT32 entry off a 4 KiB block"
fi
mbr_entry "$rvdrv" 32768 11 131072
if PODIUM_DRIVE_SCRATCH="$tmp/rb.scratch" PODIUM_CARD=/nonexistent PODIUM_ROCKBOX_VIEW_DIR="$tmp/rb-odd" \
    "$tool" rockbox-view > /dev/null 2>&1; then
    fail "rockbox-view accepted a FAT32 entry past the end of the drive"
fi
rm -f "$rvdrv"

# A Mac-formatted volume inside the same drive must be reported too, with its
# type and base offset. Rockbox cannot mount it, but Linux and the iPod
# software can, so drive_path must not call the drive absent.
python3 - "$card/.vpod/iPod.img" <<'PY'
import sys
path = sys.argv[1]
with open(path, "r+b") as f:
    f.seek(32768 * 512)
    f.write(bytearray(512))
    f.seek(32768 * 512 + 1024)
    f.write(b"H+")
PY
mbr_entry "$card/.vpod/iPod.img" 32768 175 $((202332160 - 32768))
[ "$("$tool" path)" = "$card/.vpod/iPod.img" ] || fail "path did not report the HFS+ drive"
[ "$("$tool" fs)" = "hfsplus 16777216" ] || fail "fs did not report HFS+ and its base"

# The Classic guest gets a Mac-formatted volume in the Mac layout its OS
# reads (block 0 "ER" -> map reader): the map in blocks 1-3 (the map,
# Apple_MDFW, Apple_HFS), the firmware from block 4 and the volume after it,
# served from the card at its own sector. No 0xAA55 in block 0, or the OS
# would read it as an MBR first.
python3 - "$card/.vpod/iPod.img" <<'PY'
import sys
with open(sys.argv[1], "r+b") as f:
    f.seek(32768 * 512 + 1024 + 40)      # an 8 MiB volume: 2048 4 KiB blocks
    f.write((4096).to_bytes(4, "big") + (2048).to_bytes(4, "big"))
    f.truncate(32768 * 512 + 2048 * 4096)
PY
PODIUM_CLASSIC_FIRMWARE="$cvfw" PODIUM_CLASSIC_VIEW_DIR="$cvdir" \
    "$tool" classic-view > /dev/null || fail "classic-view refused the HFS+ drive"
python3 - "$cvdir/classic-view.img" <<'PY' || fail "the HFS+ view map is wrong"
import sys
v = open(sys.argv[1], "rb").read()
assert len(v) == 4 * 4096, len(v)
assert v[0:4] == b"ER\x10\x00", v[0:4]
assert int.from_bytes(v[4:8], "big") == 6 + 2048
want = [(1, 3, b"Apple_partition_map"), (4, 2, b"Apple_MDFW"),
        (6, 2048, b"Apple_HFS")]
for i, (start, count, kind) in enumerate(want, 1):
    e = v[i * 4096:i * 4096 + 512]
    assert e[0:2] == b"PM" and int.from_bytes(e[4:8], "big") == 3, (i, e[:8])
    assert int.from_bytes(e[8:12], "big") == start, (i, e[8:12])
    assert int.from_bytes(e[12:16], "big") == count, (i, e[12:16])
    assert e[48:48 + len(kind)] == kind and e[48 + len(kind)] == 0, (i, e[48:80])
assert v[0x1fe:0x200] != b"\x55\xaa"
PY
[ "$(sed -n '/^[^#]/p' "$cvdir/classic.extents")" = "0 32 $cvdir/classic-view.img 0 w
32 16 $cvfw 0 w
48 16384 $card/.vpod/iPod.img 32768 w" ] \
    || fail "HFS+ view extents are wrong: $(cat "$cvdir/classic.extents")"
[ "$(cat "$cvdir/classic-view.size")" = $(( (48 + 16384) * 512 )) ] \
    || fail "HFS+ view size is wrong"

# A Mac-formatted iPod can use an Apple Partition Map instead of an MBR. The
# data volume begins at the block named by the map entry, not at a fixed
# 16 MiB offset. This is the layout a Mac's Disk Utility creates for an iPod
# when the Apple Partition Map scheme is chosen.
apm="$card/.vpod/iPod.img"
rm -f "$apm"
python3 - "$apm" <<'PY'
import sys
path = sys.argv[1]
size = 8 * 1024 * 1024
with open(path, "wb") as f:
    f.truncate(size)
    block0 = bytearray(512)
    block0[0:2] = b"ER"
    block0[2:4] = (512).to_bytes(2, "big")
    block0[4:8] = (size // 512).to_bytes(4, "big")
    f.seek(0); f.write(block0)
    block1 = bytearray(512)
    block1[0:2] = b"PM"
    block1[4:8] = (2).to_bytes(4, "big")
    block1[8:12] = (1).to_bytes(4, "big")
    block1[12:16] = (1).to_bytes(4, "big")
    block1[48:65] = b"Apple_partition_map"
    f.seek(512); f.write(block1)
    block2 = bytearray(512)
    block2[0:2] = b"PM"
    block2[4:8] = (2).to_bytes(4, "big")
    block2[8:12] = (8).to_bytes(4, "big")
    block2[12:16] = (15000).to_bytes(4, "big")
    block2[48:57] = b"Apple_HFS"
    f.seek(1024); f.write(block2)
    f.seek(8 * 512 + 1024); f.write(b"H+")
PY
[ "$("$tool" path)" = "$apm" ] || fail "path did not report the APM drive"
[ "$("$tool" fs)" = "hfsplus 4096" ] || fail "fs did not report APM HFS+"

# Disk Utility writes an APM with a map and the HFS+ data volume, but retailOS
# also looks for the firmware partition at sector 63 and the data volume in
# the third map slot. prepare-apm must insert only that entry and the firmware
# bytes; the HFS+ volume's offset and first header must survive exactly. The
# image is sparse, so this test does not write 103 GB.
rm -f "$apm"
python3 - "$apm" <<'PY'
import sys
path = sys.argv[1]
total = 202332160
hfs = 262208
hfs_count = 202069936
with open(path, "wb") as f:
    f.truncate(total * 512)
    block0 = bytearray(512)
    block0[0:2] = b"ER"
    block0[2:4] = (512).to_bytes(2, "big")
    block0[4:8] = total.to_bytes(4, "big")
    f.seek(0); f.write(block0)
    # Disk Utility's usual APM has three entries: the map, the HFS+ volume in
    # slot 2, and a final free entry. prepare-apm must move the HFS+ entry to
    # slot 3 without changing its start or length.
    def entry(i, start, count, name, kind):
        e = bytearray(512)
        e[0:2] = b"PM"
        e[4:8] = (3).to_bytes(4, "big")
        e[8:12] = start.to_bytes(4, "big")
        e[12:16] = count.to_bytes(4, "big")
        e[16:16 + len(name)] = name
        e[48:48 + len(kind)] = kind
        e[84:88] = count.to_bytes(4, "big")    # data area = the whole partition, as Disk Utility writes it
        f.seek(i * 512); f.write(e)
    entry(1, 1, 63, b"Apple", b"Apple_partition_map")
    entry(2, hfs, hfs_count, b"IPOD", b"Apple_HFS")
    entry(3, hfs + hfs_count, total - hfs - hfs_count, b"", b"Apple_Free")
    f.seek(hfs * 512 + 1024); f.write(b"H+")
    f.seek(hfs * 512 + 1024 + 40); f.write((4096).to_bytes(4, "big") + (25258742).to_bytes(4, "big"))
    f.seek(hfs * 512 + 1024 + 8); f.write((0x80000100).to_bytes(4, "big"))
PY
python3 - "$tmp/firmware.bin" <<'PY'
import sys
open(sys.argv[1], "wb").write(bytes(range(256)) * 40)
PY
PODIUM_APM_BACKUP="$tmp/apm-before.bin" "$tool" prepare-apm "$apm" "$tmp/firmware.bin" >/dev/null \
    || fail "prepare-apm rejected a Disk Utility APM"
python3 - "$apm" "$tmp/firmware.bin" <<'PY'
import sys, struct
path, fw = sys.argv[1], sys.argv[2]
with open(path, "rb") as f:
    b = f.read(5 * 512)
    f.seek(63 * 512)
    got = f.read(len(open(fw, "rb").read()))
for i in range(1, 5):
    e = b[i * 512:(i + 1) * 512]
    assert e[:2] == b"PM"
    assert struct.unpack(">I", e[4:8])[0] == 4
assert b[512:1024][16:48].rstrip(b"\0") == b"Apple"
assert struct.unpack(">I", b[512 + 12:512 + 16])[0] == 62
assert b[2 * 512:3 * 512][48:80].rstrip(b"\0") == b"Apple_MDFW"
assert struct.unpack(">I", b[2 * 512 + 8:2 * 512 + 12])[0] == 63
assert b[3 * 512:4 * 512][48:80].rstrip(b"\0") == b"Apple_HFS"
assert struct.unpack(">I", b[3 * 512 + 8:3 * 512 + 12])[0] == 262208
assert got == open(fw, "rb").read()
# Every entry's data area must be the whole partition: pmLgDataStart (a
# partition-relative block) is 0 and pmDataCnt is the partition's length.
# parted refuses the whole map otherwise.
for i in (1, 2, 3, 4):
    e = b[i * 512:(i + 1) * 512]
    count, lg, data = struct.unpack(">I", e[12:16])[0], *struct.unpack(">II", e[80:88])
    assert lg == 0, f"entry {i}: data starts at block {lg} of its partition"
    assert data == count, f"entry {i}: {data} data blocks in a {count}-block partition"
print("prepare-apm: map and firmware are correct")
PY
# parted is the reference APM reader on Linux; run it where it is installed.
if command -v parted >/dev/null 2>&1; then
    parted -s "$apm" unit s print 2>&1 | grep -q "Apple_MDFW\|firmware" \
        || fail "parted does not read the prepared map: $(parted -s "$apm" print 2>&1 | head -2)"
fi
[ "$(dd if="$apm" bs=512 skip=262210 count=1 2>/dev/null | od -An -tx1 -N 2 | tr -d ' \n')" = "482b" ] \
    || fail "prepare-apm moved or overwrote the HFS+ header"
PODIUM_APM_BACKUP="$tmp/apm-before2.bin" "$tool" prepare-apm "$apm" "$tmp/firmware.bin" >/dev/null \
    || fail "prepare-apm is not idempotent"
[ ! -e "$tmp/apm-before2.bin" ] \
    || fail "prepare-apm rewrote a correct map"
# The disk-mode exit path calls this after a Mac erases the IPOD volume in
# place. It must accept the new HFS+ volume and restore firmware bytes without
# moving the volume or rewriting a correct map.
"$tool" host-format-repair "$apm" "$tmp/firmware.bin" >/dev/null \
    || fail "host-format-repair rejected a prepared HFS+ APM"
[ "$(dd if="$apm" bs=512 skip=63 count=1 2>/dev/null | od -An -tx1 -N 2 | tr -d ' \n')" = "0001" ] \
    || fail "host-format-repair did not restore firmware bytes"
# A whole-disk Mac erase can put HFS+ at sector 64 while leaving an existing
# Apple_MDFW entry that claims the gap. The repair must refuse before writing
# anything: otherwise the firmware restore overwrites the new media.
bad=$tmp/hfs-sector64.img
python3 - "$bad" <<'PY'
import sys
path = sys.argv[1]
total = 2048
with open(path, "wb") as f:
    f.truncate(total * 512)
    block0 = bytearray(512)
    block0[0:2] = b"ER"
    block0[2:4] = (512).to_bytes(2, "big")
    block0[4:8] = total.to_bytes(4, "big")
    f.seek(0); f.write(block0)
    def entry(i, start, count, kind):
        e = bytearray(512)
        e[0:2] = b"PM"
        e[4:8] = (3).to_bytes(4, "big")
        e[8:12] = start.to_bytes(4, "big")
        e[12:16] = count.to_bytes(4, "big")
        e[48:48 + len(kind)] = kind
        f.seek(i * 512); f.write(e)
    entry(1, 1, 63, b"Apple_partition_map")
    entry(2, 63, 65536, b"Apple_MDFW")
    entry(3, 64, total - 64, b"Apple_HFS")
    f.seek(64 * 512 + 1024); f.write(b"H+")
PY
hfs_before=$(dd if="$bad" bs=512 skip=64 count=1 2>/dev/null | md5sum)
if "$tool" host-format-repair "$bad" "$tmp/firmware.bin" >/dev/null 2>&1; then
    fail "host-format-repair accepted an HFS+ volume at sector 64"
fi
[ "$(dd if="$bad" bs=512 skip=64 count=1 2>/dev/null | md5sum)" = "$hfs_before" ] \
    || fail "host-format-repair changed the HFS+ volume before refusing"
# The same refusal when the host's new map has no Apple_MDFW entry at all.
bad_absent=$tmp/hfs-sector64-no-mdfw.img
cp "$bad" "$bad_absent"
python3 - "$bad_absent" <<'PY'
import sys
path = sys.argv[1]
with open(path, "r+b") as f:
    f.seek(2 * 512 + 48); f.write(b"Apple_Free")
PY
hfs_before=$(dd if="$bad_absent" bs=512 skip=64 count=1 2>/dev/null | md5sum)
if "$tool" host-format-repair "$bad_absent" "$tmp/firmware.bin" >/dev/null 2>&1; then
    fail "host-format-repair accepted an HFS+ volume without a firmware entry"
fi
[ "$(dd if="$bad_absent" bs=512 skip=64 count=1 2>/dev/null | md5sum)" = "$hfs_before" ] \
    || fail "host-format-repair changed media with no firmware entry"
# The same whole-disk layout must stay refused even when the test image is
# only one sector: a one-sector gap at sector 63 is not room for a host map
# that starts media at 64.
printf 'F' > "$tmp/firmware-one.bin"
hfs_before=$(dd if="$bad_absent" bs=512 skip=64 count=1 2>/dev/null | md5sum)
if "$tool" host-format-repair "$bad_absent" "$tmp/firmware-one.bin" >/dev/null 2>&1; then
    fail "host-format-repair accepted sector-64 HFS+ with a one-sector image"
fi
[ "$(dd if="$bad_absent" bs=512 skip=64 count=1 2>/dev/null | md5sum)" = "$hfs_before" ] \
    || fail "host-format-repair changed media with a one-sector image"
# A firmware entry that is too small for the image must be refused before
# the map is repaired; otherwise the exit path leaves a half-corrected map.
short=$tmp/short-firmware.img
python3 - "$short" <<'PY'
import sys
path = sys.argv[1]
total = 4096
with open(path, "wb") as f:
    f.truncate(total * 512)
    block0 = bytearray(512)
    block0[0:2] = b"ER"
    block0[2:4] = (512).to_bytes(2, "big")
    block0[4:8] = total.to_bytes(4, "big")
    f.seek(0); f.write(block0)
    def entry(i, start, count, kind):
        e = bytearray(512)
        e[0:2] = b"PM"
        e[4:8] = (3).to_bytes(4, "big")
        e[8:12] = start.to_bytes(4, "big")
        e[12:16] = count.to_bytes(4, "big")
        e[48:48 + len(kind)] = kind
        f.seek(i * 512); f.write(e)
    entry(1, 1, 63, b"Apple_partition_map")
    entry(2, 63, 1, b"Apple_MDFW")
    entry(3, 1024, total - 1024, b"Apple_HFS")
    f.seek(1024 * 512 + 1024); f.write(b"H+")
PY
map_before=$(dd if="$short" bs=512 skip=1 count=3 2>/dev/null | md5sum)
if "$tool" host-format-repair "$short" "$tmp/firmware.bin" >/dev/null 2>&1; then
    fail "host-format-repair accepted a firmware entry shorter than the image"
fi
[ "$(dd if="$short" bs=512 skip=1 count=3 2>/dev/null | md5sum)" = "$map_before" ] \
    || fail "host-format-repair changed the map before refusing a short entry"
# A drive prepared by an older build: the firmware entry's data area starts
# at its absolute sector (63) and the map entry claims 63 data blocks over 62.
# prepare-apm must correct exactly those fields, and leave the HFS+ entry.
python3 - "$apm" <<'PY'
import sys
with open(sys.argv[1], "r+b") as f:
    f.seek(512 + 84); f.write((63).to_bytes(4, "big"))
    f.seek(1024 + 80); f.write((63).to_bytes(4, "big"))
PY
hfs_before=$(dd if="$apm" bs=512 skip=3 count=1 2>/dev/null | md5sum)
out=$(PODIUM_APM_BACKUP="$tmp/apm-before3.bin" "$tool" prepare-apm "$apm" "$tmp/firmware.bin") \
    || fail "prepare-apm refused a drive with old data-area fields"
case "$out" in *"entry 1 (Apple_partition_map)"*"entry 2 (Apple_MDFW)"*) ;;
*) fail "prepare-apm did not report both corrections: $out" ;; esac
[ -s "$tmp/apm-before3.bin" ] || fail "prepare-apm repaired the map without a backup"
[ "$(dd if="$apm" bs=512 skip=3 count=1 2>/dev/null | md5sum)" = "$hfs_before" ] \
    || fail "prepare-apm changed the HFS+ entry while repairing"
if command -v parted >/dev/null 2>&1; then
    parted -s "$apm" unit s print 2>&1 | grep -q "Apple_MDFW\\|firmware" \
        || fail "parted does not read the repaired map: $(parted -s "$apm" print 2>&1 | head -2)"
fi

# A GUID Partition Table is what Disk Utility uses by default on a new
# external disk. The protective MBR points at the GPT, and the HFS+ entry
# carries Apple's partition type GUID.
rm -f "$apm"
gpt="$card/.vpod/iPod.img"
python3 - "$gpt" <<'PY'
import sys
path = sys.argv[1]
size = 8 * 1024 * 1024
hfs_guid = bytes.fromhex("005346480000aa11aa1100306543ecac")
with open(path, "wb") as f:
    f.truncate(size)
    mbr = bytearray(512)
    mbr[446 + 4] = 0xEE
    mbr[446 + 8:446 + 12] = (1).to_bytes(4, "little")
    mbr[446 + 12:446 + 16] = (size // 512 - 1).to_bytes(4, "little")
    mbr[510:512] = b"\x55\xaa"
    f.seek(0); f.write(mbr)
    header = bytearray(512)
    header[0:8] = b"EFI PART"
    header[72:80] = (2).to_bytes(8, "little")
    header[80:84] = (1).to_bytes(4, "little")
    header[84:88] = (128).to_bytes(4, "little")
    f.seek(512); f.write(header)
    entry = bytearray(128)
    entry[0:16] = hfs_guid
    entry[32:40] = (8).to_bytes(8, "little")
    entry[40:48] = (15000).to_bytes(8, "little")
    f.seek(1024); f.write(entry)
    f.seek(8 * 512 + 1024); f.write(b"H+")
PY
[ "$("$tool" path)" = "$gpt" ] || fail "path did not report the GPT drive"
[ "$("$tool" fs)" = "hfsplus 4096" ] || fail "fs did not report GPT HFS+"

# The filesystem signature, not only the partition type, decides what volume
# the drive carries: a host reformat in place (Disk Utility, Windows Disk
# Management, GParted) can leave the old type byte behind. export-spec names
# the bare data volume and its 4 KiB logical blocks for the USB export.
stale="$card/.vpod/iPod.img"
rm -f "$stale"
python3 - "$stale" <<'PY'
import sys
path = sys.argv[1]
base = 32768 * 512
with open(path, "wb") as f:
    f.truncate(base + 8 * 1024 * 1024)
    mbr = bytearray(512)
    mbr[446 + 4] = 0x0B
    mbr[446 + 8:446 + 12] = (32768).to_bytes(4, "little")
    mbr[446 + 12:446 + 16] = (16384).to_bytes(4, "little")
    mbr[510:512] = b"\x55\xaa"
    f.seek(0); f.write(mbr)
    f.seek(base + 1024)
    f.write(b"H+")
    import struct
    f.seek(base + 1024 + 40)
    f.write(struct.pack(">II", 4096, 2048))
PY
[ "$("$tool" fs)" = "hfsplus 16777216" ] || fail "a stale MBR type hid the HFS+ volume"
[ "$("$tool" export-spec)" = "16777216 8388608 4096" ] \
    || fail "export-spec did not name the HFS+ data volume: $("$tool" export-spec)"
# And a FAT32 volume behind a stale HFS+ type byte is still found.
rm -f "$stale"
python3 - "$stale" <<'PY'
import sys
path = sys.argv[1]
base = 32768 * 512
with open(path, "wb") as f:
    f.truncate(base + 8 * 1024 * 1024)
    mbr = bytearray(512)
    mbr[446 + 4] = 0xAF
    mbr[446 + 8:446 + 12] = (32768).to_bytes(4, "little")
    mbr[446 + 12:446 + 16] = (16384).to_bytes(4, "little")
    mbr[510:512] = b"\x55\xaa"
    f.seek(0); f.write(mbr)
    boot = bytearray(512)
    boot[11:13] = (4096).to_bytes(2, "little")
    boot[32:36] = (2048).to_bytes(4, "little")
    boot[52:55] = b"FAT"
    boot[82:87] = b"FAT32"
    boot[510:512] = b"\x55\xaa"
    f.seek(base); f.write(boot)
PY
[ "$("$tool" fs)" = "vfat 16777216" ] || fail "a stale MBR type hid the FAT32 volume"
[ "$("$tool" export-spec)" = "16777216 8388608 4096" ] \
    || fail "export-spec did not name the FAT32 data volume: $("$tool" export-spec)"

echo "test-drive-path: ok"
