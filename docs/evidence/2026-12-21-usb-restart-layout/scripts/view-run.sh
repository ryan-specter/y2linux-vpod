#!/bin/sh
# $1 = bs or lba0: which block 0 the host rewrites after its first session.
sh /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/setup-view-fat.sh > /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/view-$1-setup.txt 2>&1 || { echo setup failed; exit 1; }
REWRITE_LBA0=1 sh /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/view-cycle-$1.sh VPOD_PC_HIT=0x0835E934,0x0810B5E0 VPOD_ATA_TRACE=1 > /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/view-$1-cycle.txt 2>&1
cp /home/ryan.guest/usbrig/run.log /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/view-$1-run.log
