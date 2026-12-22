#!/bin/sh
# RepriseOS on a disk from tools/make-firmware-disk.py (the player's layout:
# firmware, a one-entry table block, the volume). First the library run
# (Songs, play the first track), then the Passthrough cycle on the disk the
# guest just used, with the host rewriting presented block 0 (the table).
# usage (VM, root): sh table-layout-check.sh LIBIMG
x=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp
rig=/home/ryan.guest/usbrig
export RUNNER_BIN=$rig/runner-host.audiofix
echo "runner $(md5sum $RUNNER_BIN | cut -c1-32) disk $(md5sum $1 | cut -c1-32)"
env NAME=tbl SECS=200 BOOT=75 LANG=1 DETENT=2.5 EXTRA=VPOD_ATA_TRACE=1 LIBIMG=$1 sh $x/reprise-play.sh > $x/tbl-play.txt 2>&1
echo "play: volume reads $(grep '^ata: read' $rig/tbl-run.log | awk '$4>=187488' | wc -l), writes $(grep -c '^ata: write' $rig/tbl-run.log), faults $(grep -c -E 'FATAL|data abort|software reset' $rig/tbl-run.log)"
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 4
REWRITE_LBA0=1 sh $x/cycle-head-bs-p10.sh VPOD_PC_HIT=0x0835E934,0x0810B5E0 > $x/tbl-cycle.txt 2>&1
cp $rig/run.log $x/tbl-cycle-run.log
grep -E "^(attach|fdisk|mount|write|eject|cable|readback|umount|lba0)" $x/tbl-cycle.txt
echo "cycle faults: $(grep -c -E 'FATAL|data abort|software reset|guest requested reboot' $x/tbl-cycle-run.log)  exits: $(grep 'runner exit' $x/tbl-cycle-run.log | tr '\n' ' ')"
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 2
cp $rig/disk.img.pre-ra $rig/disk.img
echo done
