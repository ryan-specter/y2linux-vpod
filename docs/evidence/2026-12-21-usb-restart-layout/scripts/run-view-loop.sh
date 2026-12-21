#!/bin/sh
# run.sh for the podium-drive view: the front end's view switches, writes
# mirrored to the stores, and a restart on exit 75 as the front end does.
vdir=/home/ryan.guest/usbrig/view-fat/view; secs=${2:-2400}; shift 2
body=/Users/ryan/Documents/GitHub/vpod-linux/firmware/guest/classic-2.0.5/reprise.bin
out=/home/ryan.guest/usbrig
mkdir -p $out/tmp; dmesg -C; : > $out/run.log
end=$(( $(date +%s) + secs ))
while :; do
  left=$(( end - $(date +%s) )); [ $left -gt 0 ] || break
  touch /run/podium-usb-bridge
  env RUNNER_TMP=$out/tmp/ VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=96 \
      PODIUM_USB_CABLE=1 PODIUM_UDC_DRIVER=dummy_udc PODIUM_UDC_DEVICE=dummy_udc.0 \
      PODIUM_DISK_VIEW=1 PODIUM_DISK_BYTES=$(cat $vdir/classic-view.size) DISK_EXTENTS=$vdir/classic.extents DISK_WRITE=1 \
      "$@" timeout $left $out/runner-host "$body" $vdir/classic-view.img >> $out/run.log 2>&1
  rc=$?; echo "runner exit $rc" >> $out/run.log
  [ $rc = 75 ] || break
done
rm -f /run/podium-usb-bridge; dmesg > $out/dmesg.log
