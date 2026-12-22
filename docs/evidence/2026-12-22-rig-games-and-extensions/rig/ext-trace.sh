#!/bin/sh
# Boot a RepriseOS body on a disk for SECS with the ATA trace on and no keys;
# keep the log as $rig/ext-trace-NAME.log. usage (VM, root):
# sh ext-trace.sh BODY DISK.img SECS NAME [ENV=VALUE...]
# PATCHES=none leaves IMAGE_PATCHES unset, as the player's front end does.
rig=/home/ryan.guest/usbrig
x=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp
export RUNNER_BIN=$rig/runner-host.audiofix
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 2
mkdir -p /run/podium && echo 0 > /run/podium/usb-cable-sim
body=$1 disk=$2 secs=$3 name=$4; shift 4
cp $disk $rig/disk.img
patch=IMAGE_PATCHES=$x/patch10.patch; [ "${PATCHES:-}" = none ] && patch=VPOD_NOTHING=1
sh $x/run-head.sh $body $secs $patch "$@" PODIUM_USB_CABLE=0 PODIUM_GUID=000A2700137F2820 VPOD_CLASSIC_RAM_MB=96 VPOD_ATA_TRACE=1 < /dev/null
cp $rig/run.log $rig/ext-trace-$name.log
cp $rig/disk.img.pre-ra $rig/disk.img
echo "$name: $(grep -c '^ata: read' $rig/ext-trace-$name.log) reads, rvx-area reads $(grep '^ata: read' $rig/ext-trace-$name.log | awk '$4>=189872 && $4<=190447' | wc -l), $(grep -m1 -o 'patches: .*' $rig/ext-trace-$name.log), $(grep -m1 -o '[0-9]* interrupt mask functions paravirtual' $rig/ext-trace-$name.log)"
