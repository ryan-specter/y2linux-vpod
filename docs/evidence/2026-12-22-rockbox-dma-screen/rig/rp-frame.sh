#!/bin/sh
# RockPod's own screens on the rig: boot it on the Rockbox view with the
# cable out, read the runner's frame pipe for 60 s, keep the frames, then
# press Menu once and read again. Prints the frame report and the last frame.
x=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp
src=/Users/ryan/Documents/GitHub/vpod-linux
rp=${RP_DIR:-$src/firmware/.cache/rockbox/forks/rockpod-6g}
out=/home/ryan.guest/usbrig; fr=$out/${FR_NAME:-rp-frames}
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 2
mkdir -p /run/podium && echo 0 > /run/podium/usb-cable-sim
rm -rf $fr $out/tmp/frames.fifo; mkdir -p $fr $out/tmp
keys=$out/rp-keys.fifo; rm -f $keys; mkfifo $keys
# Keep the key pipe open so the runner's stdin never sees end of file.
sleep 400 > $keys &
holder=$!
RB_DIR=$rp RB_BODY=$rp/rockbox.bin RUNNER_BIN=${RUNNER_BIN:-$out/runner-host.fix} \
    sh $x/rb-view-run-loop.sh x 300 < $keys &
for i in $(seq 1 50); do [ -p $out/tmp/frames.fifo ] && break; sleep 0.2; done
echo "fifo: $(ls -l $out/tmp/frames.fifo 2>&1)"
python3 $src/tools/frame-capture read $out/tmp/frames.fifo --frames 2000 --timeout 60 \
    --out $fr/boot --json $fr/boot.json 2>&1 | tail -4
printf 'M' > $keys; sleep 0.3; printf 'm' > $keys
python3 $src/tools/frame-capture read $out/tmp/frames.fifo --frames 200 --timeout 15 \
    --out $fr/menu --json $fr/menu.json 2>&1 | tail -4
pkill -f '^/home/ryan.guest/usbrig/runner-host'; kill $holder 2>/dev/null
ls $fr/boot | tail -2; ls $fr/menu 2>/dev/null | tail -2
grep -c -E 'FATAL|data abort' $out/run.log
