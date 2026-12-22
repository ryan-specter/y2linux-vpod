#!/bin/sh
# Boot RepriseOS on each disk for 60 s with the ATA trace on, no keys; print
# how often the guest reads and writes the data volume (blocks >= its MBR start).
# usage (in the VM, as root): sh boot-trace.sh DIR NAME...
dir=$1; shift
rig=/home/ryan.guest/usbrig
for n in "$@"; do
  pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 1
  cp $dir/$n.img $rig/disk.img
  start=$(python3 -c "import struct;d=open('$rig/disk.img','rb').read(512);print(struct.unpack('<I',d[470:474])[0]*8)")
  sh /Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/run-head.sh /Users/ryan/Documents/GitHub/vpod-linux/firmware/guest/classic-2.0.5/reprise.bin 60 \
     IMAGE_PATCHES=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/patch10.patch PODIUM_USB_CABLE=0 PODIUM_GUID=000A2700137F2820 VPOD_ATA_TRACE=1 < /dev/null
  cp $rig/run.log $dir/$n-boot.log
  echo "$n data-start-lba $start reads $(grep '^ata: read' $rig/run.log | awk -v s=$start '$4>=s-8' | wc -l) writes $(grep -c '^ata: write' $rig/run.log) first-after-mbr $(grep '^ata:' $rig/run.log | awk '$4>=180000' | head -1 | awk '{print $4}')"
done
