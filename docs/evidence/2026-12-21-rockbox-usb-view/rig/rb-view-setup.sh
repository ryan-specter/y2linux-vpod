#!/bin/sh
# Rig: a card-shaped FAT32 drive (512-byte-unit MBR, volume at sector
# 32768) with Rockbox 6G's folders, and the Classic view of it built by the
# tree's podium-drive rockbox-view (block 0 a 4 KiB-unit table, the rest the drive).
set -e
rig=/home/ryan.guest/usbrig; d=$rig/rb-view; src=/Users/ryan/Documents/GitHub/vpod-linux
rm -rf $d; mkdir -p $d /mnt/rbview
cp $rig/view-hfs/fw.bin $d/fw.bin
truncate -s 16M $d/drive.img
# A 512 MiB FAT32 volume of 4 KiB sectors, one per cluster: 130,000+ data
# clusters. Rockbox counts a volume under 65,525 clusters as FAT16 and this
# build refuses FAT16, so the old 256 MiB copy never mounted in Rockbox.
truncate -s 512M $d/vol.img
mkfs.vfat -F 32 -S 4096 -s 1 -n RBRIG $d/vol.img > /dev/null
dd if=$d/vol.img of=$d/drive.img bs=4096 seek=4096 conv=notrunc status=none
rm -f $d/vol.img
python3 - $d/drive.img <<'PY'
import sys, struct
f = open(sys.argv[1], 'r+b'); b = bytearray(512)
b[446:462] = bytes([0, 0xfe, 0xff, 0xff, 0x00, 0xfe, 0xff, 0xff]) + struct.pack('<II', 63, 32768 - 63)
b[462:478] = bytes([0, 0xfe, 0xff, 0xff, 0x0b, 0xfe, 0xff, 0xff]) + struct.pack('<II', 32768, 131072 * 8)
b[510:512] = b'\x55\xaa'; f.write(b); f.close()
PY
mount -o loop,offset=16777216 $d/drive.img /mnt/rbview
rm -f /mnt/rbview/rig-write-test.txt
cp -r $src/firmware/.cache/rockbox/ipod6g/.rockbox /mnt/rbview/.rockbox-ipod6g
cp -r $src/firmware/.cache/rockbox/ipod6g/.rockbox /mnt/rbview/.rockbox
umount /mnt/rbview
echo $d/drive.img > $d/scratch
export PODIUM_DRIVE_SCRATCH=$d/scratch PODIUM_CARD=/nonexistent PODIUM_ROCKBOX_VIEW_DIR=$d/view
sh $src/firmware/poc/podium-drive rockbox-view || { sh $src/firmware/poc/podium-drive mark; sh $src/firmware/poc/podium-drive rockbox-view; }
sed -n '/^[^#]/p' $d/view/rockbox.extents; cat $d/view/rockbox-view.size
od -An -tx1 -j 446 -N 32 $d/view/rockbox-view.img
md5sum $d/drive.img
