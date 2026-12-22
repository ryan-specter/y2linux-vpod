#!/bin/sh
# Log every DMA channel register write (DMAREG_TRACE) for Rockbox 6G and
# RepriseOS, cable out, so the order a guest programs a task in is on record.
x=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp
out=/home/ryan.guest/usbrig
bin=${RUNNER_BIN:-$out/runner-host.dmatrace}
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 2
mkdir -p /run/podium && echo 0 > /run/podium/usb-cable-sim
RUNNER_BIN=$bin sh $x/rb-view-run-loop.sh x ${RB_SECS:-40} DMAREG_TRACE=1
grep '^dmareg' $out/run.log > $out/dma-rockbox.txt; grep -c -E 'FATAL|data abort' $out/run.log
RUNNER_BIN=$bin sh $x/run-head.sh /Users/ryan/Documents/GitHub/vpod-linux/firmware/guest/classic-2.0.5/reprise.bin ${RP_SECS:-90} \
    IMAGE_PATCHES=$x/patch10.patch DMAREG_TRACE=1
grep '^dmareg' $out/run.log > $out/dma-reprise.txt; grep -c -E 'FATAL|data abort' $out/run.log
rm -f /run/podium/usb-cable-sim
wc -l $out/dma-rockbox.txt $out/dma-reprise.txt
