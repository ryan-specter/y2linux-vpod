#!/bin/sh
rig=/home/ryan.guest/usbrig
cp $rig/exp-nodev.img $rig/exp-gap.img
python3 /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/gap-mbr.py $rig/exp-gap.img
cp $rig/exp-gap.img $rig/disk.img
REWRITE_LBA0=1 sh /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/cycle-part-p10.sh VPOD_PC_HIT=0x0835E934,0x0810B5E0 VPOD_ATA_TRACE=1 > /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/gapmbr10-cycle.txt 2>&1
cp $rig/run.log /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/gapmbr10-run.log
cp $rig/disk.img.pre-exp $rig/disk.img
