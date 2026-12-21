#!/bin/sh
# Rig: the card-shaped FAT32 drive with Rockbox 6G's folder as .rockbox-ipod6g
# (the front end's ROCKBOX_ROOT name for the ipod6g build).
set -e
rig=/home/ryan.guest/usbrig; d=$rig/rb-fat
rm -rf $d; mkdir -p $d /mnt/rbfat
cp $rig/view-fat/drive.img $d/drive.img
mount -o loop,offset=16777216 $d/drive.img /mnt/rbfat
rm -f /mnt/rbfat/rig-write-test.txt
cp -r /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/rockbox/ipod6g/.rockbox /mnt/rbfat/.rockbox-ipod6g; cp -r /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/rockbox/ipod6g/.rockbox /mnt/rbfat/.rockbox
ls -a /mnt/rbfat | tr '\n' ' '; echo; df -h /mnt/rbfat | tail -1
umount /mnt/rbfat
