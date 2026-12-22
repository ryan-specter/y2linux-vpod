#!/bin/sh
# run.sh for Rockbox 6G on the card-shaped drive, as the front end starts it.
secs=${2:-2400}; shift 2
d=/home/ryan.guest/usbrig/rb-fat; out=/home/ryan.guest/usbrig
body=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/rockbox/ipod6g/rockbox.bin
mkdir -p $out/tmp; dmesg -C; : > $out/run.log
end=$(( $(date +%s) + secs ))
while :; do
  left=$(( end - $(date +%s) )); [ $left -gt 0 ] || break
  touch /run/podium-usb-bridge
  env RUNNER_TMP=$out/tmp/ VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=96 ROCKBOX_ROOT=.rockbox-ipod6g DISK_WRITE=1 \
      PODIUM_USB_CABLE=1 PODIUM_UDC_DRIVER=dummy_udc PODIUM_UDC_DEVICE=dummy_udc.0 \
      "$@" timeout $left $out/runner-host "$body" $d/drive.img >> $out/run.log 2>&1
  rc=$?; echo "runner exit $rc" >> $out/run.log
  [ $rc = 75 ] || break
done
rm -f /run/podium-usb-bridge; dmesg > $out/dmesg.log
