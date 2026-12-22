#!/bin/sh
# A/B for the disk state left by a killed runner: plant the file, then boot
# Rockbox 6G with the cable in on the runner named by RUNNER_BIN. The old
# runner reads the file, ignores the computer's bus resets and never
# enumerates; the fixed one clears it and enumerates.
# usage: sudo env RUNNER_BIN=... sh rb-stale-ab.sh
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p /run/podium; touch /run/podium/guest-usb-disk; echo 1 > /run/podium/usb-cable-sim
echo "runner: $(md5sum ${RUNNER_BIN:-/home/ryan.guest/usbrig/runner-host.head} | cut -c1-32)"
echo "planted: $(ls -la /run/podium/guest-usb-disk)"
sh "$here/rb-view-run-loop.sh" "" 75 PODIUM_USB_HOST=1 PODIUM_USB_CABLE=sim < /dev/null &
dev=
for i in $(seq 1 60); do
  for d in /sys/bus/usb/devices/*; do
    [ "$(cat $d/idVendor 2>/dev/null)" = 05ac ] &&
      grep -qx 08 $d/$(basename $d):*/bInterfaceClass 2>/dev/null && dev=$d
  done
  [ -n "$dev" ] && break; sleep 1
done
if [ -n "$dev" ]; then echo "attach: $(basename $dev) $(cat $dev/idVendor):$(cat $dev/idProduct) after ${i}s"
else echo "attach: no Apple device after 60 s"; fi
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 2
echo "bus reset ignored: $(grep -c 'bus reset ignored' /home/ryan.guest/usbrig/run.log)"
echo "reset passed to guest: $(grep -c 'to guest: bus reset' /home/ryan.guest/usbrig/run.log)"
echo "descriptor stalls: $(grep -c 'guest: stall/timeout' /home/ryan.guest/usbrig/run.log)"
echo "faults: $(grep -c -E 'FATAL|guest requested reboot' /home/ryan.guest/usbrig/run.log)"
rm -f /run/podium/guest-usb-disk
