#!/bin/sh
# RepriseOS on the USB rig (Colima VM, dummy_hcd + raw_gadget), cable out:
# boot with a library disk image, walk Language > Music > Songs, play the
# first track, keep every presented frame and AUDIO_OUT PCM for the run.
#
# usage: sudo env RUNNER_BIN=/home/ryan.guest/usbrig/runner-host.audiofix \
#           NAME=ra-afix SECS=175 BOOT=75 LANG=1 sh reprise-audio-run.sh
# LANG=1 accepts English on the first-run Language screen (fresh disk copy);
# LANG=0 boots straight to the main menu (disk that already chose a language).
x=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp
src=/Users/ryan/Documents/GitHub/vpod-linux
rig=/home/ryan.guest/usbrig; name=${NAME:-ra}
libimg=${LIBIMG:-$rig/reprise-audio.img}
export RUNNER_BIN=${RUNNER_BIN:-$rig/runner-host.audiofix}
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 2
mkdir -p /run/podium && echo 0 > /run/podium/usb-cable-sim
cp $libimg $rig/disk.img
rm -rf $rig/$name-frames $rig/$name-keys.fifo $rig/$name.pcm $rig/tmp/frames.fifo
mkdir -p $rig/$name-frames $rig/tmp
keys=$rig/$name-keys.fifo; mkfifo $keys
sleep 900 > $keys & holder=$!
sh $x/run-head.sh $src/firmware/guest/classic-2.0.5/reprise.bin ${SECS:-175} \
    IMAGE_PATCHES=${PATCHES:-$x/patch10.patch} PODIUM_USB_CABLE=0 PODIUM_GUID=${GUID:-000A2700137F2820} VPOD_CLASSIC_RAM_MB=${RAM:-96} AUDIO_OUT=$rig/$name.pcm $EXTRA < $keys &
for i in $(seq 1 50); do [ -p $rig/tmp/frames.fifo ] && break; sleep 0.2; done
python3 $src/tools/frame-capture read $rig/tmp/frames.fifo --frames 6000 --timeout $(( ${SECS:-175} - 5 )) \
    --out $rig/$name-frames --json $rig/$name-frames.json > $rig/$name-capture.txt 2>&1 &
fc=$!
key() { printf '%s' "$1" > $keys; echo "key $1 at $(date -u +%T) frames $(ls $rig/$name-frames | wc -l)"; }
press() { key "$1"; sleep 0.05; key "$(echo $1 | tr A-Z a-z)"; }
sleep ${BOOT:-75}
if [ "${LANG:-1}" = 1 ]; then
    press C; sleep 8            # Language screen: English is the first row
fi
press C; sleep 4                # main menu: Music is the first row
for i in 1 2 3 4 5 6; do key e; sleep ${DETENT:-1.5}; done   # Cover Flow -> ... -> Songs
sleep 1; press C; sleep 4       # open Songs
press C; sleep ${PLAY:-50}      # select the first track; Now Playing opens
pkill -f '^/home/ryan.guest/usbrig/runner-host'
wait $fc 2>/dev/null; kill $holder 2>/dev/null; wait 2>/dev/null
cp $rig/run.log $rig/$name-run.log
rm -f /run/podium/usb-cable-sim
echo "pcm $(stat -c %s $rig/$name.pcm 2>/dev/null) bytes; frames $(ls $rig/$name-frames | wc -l); faults $(grep -c -E 'FATAL|data abort' $rig/$name-run.log); playing $(grep -c 'now playing' $rig/$name-run.log)"
