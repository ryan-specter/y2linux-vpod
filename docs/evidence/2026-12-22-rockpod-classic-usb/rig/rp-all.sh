#!/bin/sh
# Rockpod (a Rockbox fork, built for ipod6g from source) through the same rig
# checks as stock Rockbox 6G: the Rockbox view of a card-shaped drive, the
# Passthrough eject/replug cycle, then the HID tap probe, on the 9d5a046
# runner. Outputs rp-*.txt beside this script.
x=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp
rp=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/rockbox/forks/rockpod-6g
export RB_DIR=$rp RB_BODY=$rp/rockbox.bin RUNNER_BIN=/home/ryan.guest/usbrig/runner-host.fix KEYS="P:0.1 P:0.1 F:0.1 B:0.1 M:0.1"
echo "runner $(md5sum $RUNNER_BIN | cut -c1-32)  body $(md5sum $RB_BODY | cut -c1-32)"
sh $x/rb-view-setup.sh > $x/rp-setup.txt 2>&1 || { echo setup failed; cat $x/rp-setup.txt; exit 1; }
sh $x/rb-view-cycle.sh > $x/rp-cycle.txt 2>&1
cp /home/ryan.guest/usbrig/run.log $x/rp-cycle-run.log
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 4
echo "== cycle"; grep -E "^(attach|mount|write|eject|cable|readback)" $x/rp-cycle.txt
echo "faults: $(grep -c -E 'FATAL|data abort|guest requested reboot' $x/rp-cycle-run.log)"
sh $x/rb-hid-probe.sh > $x/rp-hid.txt 2>&1
cp /home/ryan.guest/usbrig/run.log $x/rp-hid-run.log
echo "== hid"; grep -v -E "^   [0-9a-f]{2} [0-9a-f]{2} [0-9a-f]{2} [0-9a-f]{2} [0-9a-f]{2} [0-9a-f]{2} [0-9a-f]{2} [0-9a-f]{2} [0-9a-f]{2} [0-9a-f]{2} [0-9a-f]{2}" $x/rp-hid.txt | head -30
sed -n '/^reports/,/^faults/p' $x/rp-hid.txt
