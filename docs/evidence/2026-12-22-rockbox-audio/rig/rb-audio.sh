#!/bin/sh
# Rockbox 6G plays a known MP3 on the rig with AUDIO_OUT capturing the PCM
# the guest sends to I2S, on the runner named by RUNNER_BIN. Keys go in
# through a FIFO: KEYS is a list of "delay:key" steps after boot (key is a
# runner stdin letter; uppercase press, lowercase release after 0.15 s).
# Frames are kept in $rig/$NAME-frames; PCM in $rig/$NAME.pcm.
x=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp
src=/Users/ryan/Documents/GitHub/vpod-linux
rig=/home/ryan.guest/usbrig; name=${NAME:-rb-audio}
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 2
mkdir -p /run/podium && echo 0 > /run/podium/usb-cable-sim
RB_EXTRA=${RB_EXTRA:-$src/firmware/.cache/media/01-waltz.mp3} sh $x/rb-view-setup.sh > $rig/$name-setup.txt 2>&1 || { echo setup failed; exit 1; }
rm -rf $rig/$name-frames $rig/tmp/frames.fifo $rig/$name.pcm; mkdir -p $rig/$name-frames $rig/tmp
keys=$rig/$name-keys.fifo; rm -f $keys; mkfifo $keys
sleep 600 > $keys & holder=$!
sh $x/rb-view-run-loop.sh x ${SECS:-120} AUDIO_OUT=$rig/$name.pcm ${EXTRA_ENV:-} < $keys &
for i in $(seq 1 50); do [ -p $rig/tmp/frames.fifo ] && break; sleep 0.2; done
python3 $src/tools/frame-capture read $rig/tmp/frames.fifo --frames 5000 --timeout $(( ${SECS:-120} - 5 )) \
    --out $rig/$name-frames --json $rig/$name-frames.json > $rig/$name-capture.txt 2>&1 &
fc=$!
for step in ${KEYS:-}; do
    d=${step%%:*}; k=${step#*:}
    sleep $d; printf '%s' "$k" > $keys; sleep 0.05; printf '%s' "$(echo $k | tr A-Z a-z)" > $keys
    echo "key $k at $(date -u +%T) frames $(ls $rig/$name-frames | wc -l)"
done
wait $fc 2>/dev/null; sleep 1
pkill -f '^/home/ryan.guest/usbrig/runner-host'; kill $holder 2>/dev/null; wait 2>/dev/null
rm -f /run/podium/usb-cable-sim
echo "pcm $(stat -c %s $rig/$name.pcm 2>/dev/null) bytes; frames $(ls $rig/$name-frames | wc -l); last $(ls $rig/$name-frames | tail -1)"
grep -c -E 'FATAL|data abort' $rig/run.log
