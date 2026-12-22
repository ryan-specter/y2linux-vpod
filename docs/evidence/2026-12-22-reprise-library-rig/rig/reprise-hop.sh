#!/bin/sh
# RepriseOS on the rig, cable out, with the display trace on: boot to the main
# menu, hop the focus down and up the main menu one detent at a time (the right
# pane's backdrop changes on each hop), then open and leave a few menus so the
# slide transitions run. Keeps every presented frame (frame-capture), the
# composed frames and layer crops the model saw (DISP_DUMP, first 160), and the
# DISP write log with guest pcs (DISP_TRACE) in the run log.
# usage: sudo sh reprise-hop.sh   (RUNNER_BIN, NAME, BOOT, SECS optional)
x=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp
src=/Users/ryan/Documents/GitHub/vpod-linux
rig=/home/ryan.guest/usbrig; name=${NAME:-hop}
export RUNNER_BIN=${RUNNER_BIN:-$rig/runner-host.audiofix}
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 2
mkdir -p /run/podium && echo 0 > /run/podium/usb-cable-sim
cp $rig/exp-nodev.img $rig/exp-gap.img && python3 $x/gap-mbr.py $rig/exp-gap.img >/dev/null
cp $rig/exp-gap.img $rig/disk.img
rm -rf $rig/$name-frames $rig/$name-disp $rig/tmp/frames.fifo; mkdir -p $rig/$name-frames $rig/tmp
keys=$rig/$name-keys.fifo; rm -f $keys; mkfifo $keys
sleep 900 > $keys & holder=$!
sh $x/run-head.sh $src/firmware/guest/classic-2.0.5/reprise.bin ${SECS:-200} \
    IMAGE_PATCHES=$x/patch10.patch PODIUM_USB_CABLE=0 \
    DISP_TRACE=1 DISP_DUMP=$rig/$name-disp < $keys &
for i in $(seq 1 50); do [ -p $rig/tmp/frames.fifo ] && break; sleep 0.2; done
python3 $src/tools/frame-capture read $rig/tmp/frames.fifo --frames 6000 --timeout $(( ${SECS:-200} - 5 )) \
    --out $rig/$name-frames --json $rig/$name-frames.json > $rig/$name-capture.txt 2>&1 &
fc=$!
key() { printf '%s' "$1" > $keys; echo "key $1 at $(date -u +%T) frames $(ls $rig/$name-frames | wc -l)"; }
press() { key "$1"; sleep 0.05; key "$(echo $1 | tr A-Z a-z)"; }
sleep ${BOOT:-75}
for i in 1 2 3 4 5 6 7; do key e; sleep 1.2; done          # focus hops down
for i in 1 2 3 4 5 6 7; do key q; sleep 1.2; done          # and back up
for i in 1 2 3; do press C; sleep 2; press M; sleep 2; done # Music in and out
key e; sleep 1; press C; sleep 2; press M; sleep 2          # Videos in and out
key e; sleep 1; press C; sleep 2; press M; sleep 2          # Photos in and out
wait $fc 2>/dev/null; sleep 1
pkill -f '^/home/ryan.guest/usbrig/runner-host'; kill $holder 2>/dev/null; wait 2>/dev/null
rm -f /run/podium/usb-cable-sim
echo "frames $(ls $rig/$name-frames | wc -l); dumps $(ls $rig/$name-disp 2>/dev/null | grep -c '\.fb$')"
echo "faults $(grep -c -E 'FATAL|data abort' $rig/run.log)"
cp $rig/run.log $rig/$name-run.log
