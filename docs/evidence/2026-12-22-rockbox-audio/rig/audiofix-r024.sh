#!/bin/sh
# R0.24 on the audio DMA fix (runner-host.audiofix): RepriseOS on the restart-fix
# layout, then stock Rockbox 6G and RockPod on the Rockbox view, each with the
# Passthrough eject/replug cycle and (Rockbox builds) the HID tap probe. Then
# RepriseOS boot screens on the old and the fixed runner, for a pixel compare.
# Outputs audiofix-*.txt beside this script.
x=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp
src=/Users/ryan/Documents/GitHub/vpod-linux
rig=/home/ryan.guest/usbrig
fix=$rig/runner-host.audiofix old=$rig/runner-host.dmafix
export RUNNER_BIN=$fix
echo "runner $(md5sum $fix | cut -c1-32) (old $(md5sum $old | cut -c1-32))"

# RepriseOS: the head-gapbs10 recipe, cycle output kept under new names.
cp $rig/exp-nodev.img $rig/exp-gap.img
python3 $x/gap-mbr.py $rig/exp-gap.img
cp $rig/exp-gap.img $rig/disk.img
REWRITE_LBA0=1 sh $x/cycle-head-bs-p10.sh VPOD_PC_HIT=0x0835E934,0x0810B5E0 > $x/audiofix-reprise-cycle.txt 2>&1
cp $rig/run.log $x/audiofix-reprise-run.log
cp $rig/disk.img.pre-exp $rig/disk.img
echo "== RepriseOS cycle"
grep -E "^(attach|mount|write|eject|cable|readback|umount)" $x/audiofix-reprise-cycle.txt
echo "faults: $(grep -c -E 'FATAL|data abort|software reset' $x/audiofix-reprise-run.log)  exits: $(grep 'runner exit' $x/audiofix-reprise-run.log | tr '\n' ' ')"
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 4

for fw in stock rockpod; do
    case $fw in
        stock) d=$src/firmware/.cache/rockbox/ipod6g ;;
        rockpod) d=$src/firmware/.cache/rockbox/forks/rockpod-6g ;;
    esac
    export RB_DIR=$d RB_BODY=$d/rockbox.bin KEYS="P:0.1 P:0.1 F:0.1 B:0.1 M:0.1"
    echo "== $fw body $(md5sum $RB_BODY | cut -c1-32)"
    sh $x/rb-view-setup.sh > $x/audiofix-$fw-setup.txt 2>&1 || { echo setup failed; continue; }
    sh $x/rb-view-cycle.sh > $x/audiofix-$fw-cycle.txt 2>&1
    cp $rig/run.log $x/audiofix-$fw-cycle-run.log
    pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 4
    grep -E "^(attach|mount|write|eject|cable|readback)" $x/audiofix-$fw-cycle.txt
    echo "faults: $(grep -c -E 'FATAL|data abort|guest requested reboot' $x/audiofix-$fw-cycle-run.log)"
    sh $x/rb-hid-probe.sh > $x/audiofix-$fw-hid.txt 2>&1
    cp $rig/run.log $x/audiofix-$fw-hid-run.log
    sed -n '/^reports/,/^faults/p' $x/audiofix-$fw-hid.txt
    pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 4
done
unset RB_DIR RB_BODY KEYS

# RepriseOS boot screens, cable out, old runner then fixed runner.
for r in old fix; do
    eval bin=\$$r
    pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 2
    echo 0 > /run/podium/usb-cable-sim
    rm -rf $rig/rs-$r $rig/tmp/frames.fifo; mkdir -p $rig/rs-$r
    RUNNER_BIN=$bin sh $x/run-head.sh $src/firmware/guest/classic-2.0.5/reprise.bin 100 \
        IMAGE_PATCHES=$x/patch10.patch PODIUM_USB_CABLE=sim < /dev/null &
    for i in $(seq 1 50); do [ -p $rig/tmp/frames.fifo ] && break; sleep 0.2; done
    python3 $src/tools/frame-capture read $rig/tmp/frames.fifo --frames 3000 --timeout 75 \
        --out $rig/rs-$r --json $rig/rs-$r.json 2>&1 | grep -v event | tail -1
    pkill -f '^/home/ryan.guest/usbrig/runner-host'; wait
    echo "reprise-$r last: $(ls $rig/rs-$r | tail -1) md5 $(md5sum $rig/rs-$r/$(ls $rig/rs-$r | tail -1) | cut -c1-32)"
done
rm -f /run/podium/usb-cable-sim
echo done
