#!/bin/sh
# Run the Classic guest against the VM's virtual USB port (dummy_hcd + raw_gadget).
# usage: sudo sh run.sh BODY SECONDS [extra env assignments...]
body=${1:-/Users/ryan/Documents/GitHub/vpod-linux/firmware/guest/classic-2.0.5/reprise.bin}
secs=${2:-240}
shift 2 2>/dev/null
out=/home/ryan.guest/usbrig
mkdir -p $out/tmp
dmesg -C
cd $out
: > $out/run.log
end=$(( $(date +%s) + secs ))
# A guest that asks for a reboot (exit 75) is started again, as the player's
# front end does; the bridge request is offered again as podium-usbd would.
while :; do
  left=$(( end - $(date +%s) ))
  [ $left -gt 0 ] || break
  touch /run/podium-usb-bridge
  env RUNNER_TMP=$out/tmp/ VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=96 \
      PODIUM_USB_CABLE=1 PODIUM_UDC_DRIVER=dummy_udc PODIUM_UDC_DEVICE=dummy_udc.0 \
      "$@" timeout $left ${RUNNER_BIN:-$out/runner-host.head} "$body" $out/disk.img >> $out/run.log 2>&1
  rc=$?
  echo "runner exit $rc" >> $out/run.log
  [ $rc = 75 ] || break
done
rm -f /run/podium-usb-bridge
dmesg > $out/dmesg.log
