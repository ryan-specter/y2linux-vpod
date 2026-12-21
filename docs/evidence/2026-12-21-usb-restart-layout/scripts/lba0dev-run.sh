#!/bin/sh
rig=/home/ryan.guest/usbrig
cp $rig/exp-dev.img $rig/disk.img
REWRITE_LBA0=1 sh /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/cycle-lba0.sh VPOD_PC_HIT=0x0835E934,0x0810A514,0x0810B5E0,0x081DC1D0,0x081DC1D8,0x0817D5F0,0x0817D634,0x081AEC04 > /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/lba0dev-cycle.txt 2>&1
cp $rig/run.log /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/lba0dev-run.log
cp $rig/disk.img.pre-exp $rig/disk.img
