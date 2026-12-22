#!/bin/sh
# Rockbox 6G on the rig's virtual port: does the computer see a HID interface
# beside the disk, and do the player's buttons arrive at the computer as HID
# reports while Rockbox shows its USB screen?
#
# The runner reads its keys on stdin (s5l8702.c wheel_hold_bit: P/p Play
# press/release, F/f Next, B/b Previous, M/m Menu, C/c Select), so the keys go
# through a FIFO held open on fd 3. The computer side is this VM's own usbhid
# and hidraw. Uses the Rockbox view built by rb-view-setup.sh.
# usage: sudo sh rb-hid-probe.sh
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p /run/podium && echo 1 > /run/podium/usb-cable-sim
fifo=/tmp/rbkeys; rm -f $fifo; mkfifo $fifo
exec 3<>$fifo
before=$(ls /sys/class/hidraw 2>/dev/null | tr '\n' ' ')
echo "hidraw before: $before"
sh "$here/rb-view-run-loop.sh" "" 240 PODIUM_USB_HOST=1 PODIUM_USB_CABLE=sim < $fifo &

dev=
for i in $(seq 1 ${ATTACH_SECS:-180}); do
  for d in /sys/bus/usb/devices/*; do
    # The VM's own virtual tablet is also 05ac: take the device with a disk.
    [ "$(cat $d/idVendor 2>/dev/null)" = 05ac ] &&
      grep -qx 08 $d/$(basename $d):*/bInterfaceClass 2>/dev/null && dev=$d
  done
  [ -n "$dev" ] && break
  sleep 1
done
[ -n "$dev" ] || { echo "attach: no Apple device after ${i}s"; pkill -f '^/home/ryan.guest/usbrig/runner-host'; exit 1; }
echo "attach: $(basename $dev) $(cat $dev/idVendor):$(cat $dev/idProduct) after ${i}s"
sleep 5
echo "product: $(cat $dev/product 2>/dev/null) / $(cat $dev/manufacturer 2>/dev/null)"
for f in $dev/$(basename $dev):*; do
  [ -d "$f" ] || continue
  drv=$(readlink "$f/driver" 2>/dev/null); drv=${drv##*/}
  echo "interface $(basename $f): class $(cat $f/bInterfaceClass) sub $(cat $f/bInterfaceSubClass) proto $(cat $f/bInterfaceProtocol) driver ${drv:-none}"
done

hr=
for h in /sys/class/hidraw/*; do
  readlink -f "$h/device" | grep -q "/$(basename $dev):" && hr=$(basename $h)
done
echo "hidraw for the guest: ${hr:-none}"
if [ -n "$hr" ]; then
  echo "report descriptor:"; od -An -tx1 /sys/class/hidraw/$hr/device/report_descriptor | sed 's/^/  /'
  : > /tmp/hid.bin
  timeout ${READ_SECS:-14} cat /dev/$hr > /tmp/hid.bin & catpid=$!
  sleep 2
  # KEYS: letter:hold-seconds pairs. A tap is a release before Rockbox's key
  # repeat; a hold past it is the button's long action (Play held = Stop).
  for kh in ${KEYS:-P:0.4 F:0.4 B:0.4 M:0.4}; do
    k=${kh%%:*}; hold=${kh#*:}
    lo=$(printf '%s' $k | tr 'A-Z' 'a-z')
    echo "key: $k held ${hold}s"; printf '%s' $k >&3; sleep $hold; printf '%s' $lo >&3; sleep 2
  done
  wait $catpid
  echo "reports ($(wc -c < /tmp/hid.bin) bytes):"; od -An -tx1 /tmp/hid.bin | sed 's/^/  /'
fi
pkill -f '^/home/ryan.guest/usbrig/runner-host'; sleep 2
echo "faults: $(grep -c -E 'FATAL|guest requested reboot' /home/ryan.guest/usbrig/run.log)"
grep -i -E "hid|USBCMD" /home/ryan.guest/usbrig/run.log | head -8
