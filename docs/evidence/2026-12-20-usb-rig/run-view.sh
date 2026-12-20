#!/bin/sh
# run.sh for a Classic view (the player's disk shape): DISK is the view image,
# with PODIUM_DISK_VIEW, PODIUM_DISK_BYTES and DISK_EXTENTS as the front end
# sets them. usage: sudo sh run-view.sh VIEWDIR SECONDS [env...]
body=/Users/ryan/Documents/GitHub/vpod-linux/firmware/guest/classic-2.0.5/reprise.bin
vdir=$1; secs=${2:-200}; shift 2
out=/home/ryan.guest/usbrig
mkdir -p $out/tmp
dmesg -C
: > $out/run-view.log
touch /run/podium-usb-bridge
env RUNNER_TMP=$out/tmp/ VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=96 \
    PODIUM_USB_CABLE=1 PODIUM_UDC_DRIVER=dummy_udc PODIUM_UDC_DEVICE=dummy_udc.0 \
    PODIUM_DISK_VIEW=1 PODIUM_DISK_BYTES=$(cat $vdir/classic-view.size) \
    DISK_EXTENTS=$vdir/classic.extents DISK_RO_OVERLAY=1 \
    "$@" timeout $secs $out/runner-host "$body" $vdir/classic-view.img >> $out/run-view.log 2>&1
echo "runner exit $?" >> $out/run-view.log
rm -f /run/podium-usb-bridge
dmesg > $out/dmesg-view.log
