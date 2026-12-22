#!/bin/sh
# A disk state file left by a killed runner, and a runner that starts with
# the cable out: the file must be gone once the runner polls, before any
# USB session exists. Then the cable goes in and the guest must enumerate.
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p /run/podium; touch /run/podium/guest-usb-disk; echo 0 > /run/podium/usb-cable-sim
echo "before: $(ls /run/podium/guest-usb-disk 2>&1)"
sh "$here/rb-view-run-loop.sh" "" 60 PODIUM_USB_HOST=1 PODIUM_USB_CABLE=sim < /dev/null &
sleep 12
echo "cable out, 12 s after start: $(ls /run/podium/guest-usb-disk 2>&1)"
echo 1 > /run/podium/usb-cable-sim; touch /run/podium-usb-bridge
dev=
for i in $(seq 1 60); do
  for d in /sys/bus/usb/devices/*; do
    [ "$(cat $d/idVendor 2>/dev/null)" = 05ac ] &&
      grep -qx 08 $d/$(basename $d):*/bInterfaceClass 2>/dev/null && dev=$d
  done
  [ -n "$dev" ] && break; sleep 1
done
if [ -n "$dev" ]; then echo "cable in: attach $(basename $dev) $(cat $dev/idVendor):$(cat $dev/idProduct) after ${i}s"; else echo "cable in: no Apple device after 60 s"; fi
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 2
echo "faults: $(grep -c -E 'FATAL|guest requested reboot' /home/ryan.guest/usbrig/run.log)"
grep -E "bus reset|USBCMD.RUN 1" /home/ryan.guest/usbrig/run.log | head -4
