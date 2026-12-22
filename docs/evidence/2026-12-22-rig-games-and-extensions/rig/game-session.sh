#!/bin/sh
# RepriseOS on the rig with a key channel left open, cable out: keys are
# written to $rig/gs-keys.fifo from outside; every presented frame is kept in
# $rig/gs-frames and the guest's PCM in $rig/gs.pcm.
# usage (VM, root): sh game-session.sh DISK.img SECS
x=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp
src=/Users/ryan/Documents/GitHub/vpod-linux
rig=/home/ryan.guest/usbrig
export RUNNER_BIN=${RUNNER_BIN:-$rig/runner-host.audiofix}
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 2
mkdir -p /run/podium && echo 0 > /run/podium/usb-cable-sim
cp $1 $rig/disk.img
rm -rf $rig/gs-frames $rig/gs-keys.fifo $rig/gs.pcm $rig/tmp/frames.fifo
mkdir -p $rig/gs-frames $rig/tmp; mkfifo $rig/gs-keys.fifo; chmod 666 $rig/gs-keys.fifo
sleep $(( $2 + 30 )) > $rig/gs-keys.fifo & holder=$!
sh $x/run-head.sh ${BODY:-$src/firmware/guest/classic-2.0.5/reprise.bin} $2 \
    IMAGE_PATCHES=$x/patch10.patch PODIUM_USB_CABLE=0 PODIUM_GUID=000A2700137F2820 VPOD_CLASSIC_RAM_MB=${RAM:-96} AUDIO_OUT=$rig/gs.pcm ${EXTRA_ENV:-} < $rig/gs-keys.fifo &
for i in $(seq 1 50); do [ -p $rig/tmp/frames.fifo ] && break; sleep 0.2; done
python3 $src/tools/frame-capture read $rig/tmp/frames.fifo --frames 20000 --min-colors 1 --timeout $(( $2 - 5 )) \
    --out $rig/gs-frames --json $rig/gs-frames.json > $rig/gs-capture.txt 2>&1
pkill -f '^/home/ryan.guest/usbrig/runner-host'; kill $holder 2>/dev/null; wait 2>/dev/null
cp $rig/run.log $rig/gs-run.log
cp $rig/disk.img.pre-ra $rig/disk.img
echo "session over: $(ls $rig/gs-frames | wc -l) frames, faults $(grep -c -E 'FATAL|data abort|software reset' $rig/gs-run.log)"
