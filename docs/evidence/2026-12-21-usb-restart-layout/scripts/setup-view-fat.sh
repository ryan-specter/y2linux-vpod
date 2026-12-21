#!/bin/sh
# Rig: a card-shaped FAT32 drive (MBR, volume at sector 32768) and its Classic
# view, built by the tree's podium-drive. The volume is the rig's FAT test volume.
set -e
rig=/home/ryan.guest/usbrig; d=$rig/view-fat
rm -rf $d; mkdir -p $d
cp $rig/view-hfs/fw.bin $d/fw.bin
truncate -s 16M $d/drive.img
dd if=$rig/exp-nodev.img of=$d/drive.img bs=4096 skip=23436 count=65536 seek=4096 conv=notrunc status=none
python3 - $d/drive.img <<'PY'
import sys, struct
f = open(sys.argv[1], 'r+b'); b = bytearray(512)
b[446:462] = bytes([0, 0xfe, 0xff, 0xff, 0x00, 0xfe, 0xff, 0xff]) + struct.pack('<II', 63, 32768 - 63)
b[462:478] = bytes([0, 0xfe, 0xff, 0xff, 0x0b, 0xfe, 0xff, 0xff]) + struct.pack('<II', 32768, 65536 * 8)
b[510:512] = b'\x55\xaa'; f.write(b); f.close()
PY
echo $d/drive.img > $d/scratch
export PODIUM_DRIVE_SCRATCH=$d/scratch PODIUM_CARD=/nonexistent PODIUM_CLASSIC_FIRMWARE=$d/fw.bin PODIUM_CLASSIC_VIEW_DIR=$d/view
echo "0 8 stale 0 w" > /dev/null
sh /Users/ryan/Documents/GitHub/vpod-linux/firmware/poc/podium-drive classic-view || { sh /Users/ryan/Documents/GitHub/vpod-linux/firmware/poc/podium-drive mark; sh /Users/ryan/Documents/GitHub/vpod-linux/firmware/poc/podium-drive classic-view; }
sed -n '/^[^#]/p' $d/view/classic.extents; cat $d/view/classic-view.size
