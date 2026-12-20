#!/bin/sh
# Mac-format cycle with a replug, against the guest on the VM's virtual port:
# attach, mount, write, unmount, eject; cable out, cable in; attach again,
# mount, read the file back, unmount, eject. The cable is the runner's
# /run/podium/usb-cable-sim switch, the same one the player honours.
# usage: sudo sh cycle2.sh [extra env...]
here=$(dirname "$0")
sim=/run/podium/usb-cable-sim
mkdir -p /run/podium && echo 1 > $sim

wait_dev() {
  dev=
  for i in $(seq 1 150); do
    dev=$(lsblk -dn -o NAME,VENDOR 2>/dev/null | awk '$2=="Apple"{print $1; exit}')
    [ -n "$dev" ] && [ -b /dev/$dev ] && [ "$(cat /sys/block/$dev/size)" != 0 ] && break
    sleep 1
  done
  echo "attach$1: dev=$dev after ${i}s"
  sleep 3
}

session() {  # $1 = pass number
  wait_dev "$1"
  [ -n "$dev" ] || return 1
  mkdir -p /mnt/vpod
  # Pass 1 erases the volume as a Mac does (HFS+ in place, no partition map);
  # pass 2 mounts what the guest kept.
  if [ "$1" = 1 ]; then
    mkfs.hfsplus -v IPOD /dev/$dev >/dev/null 2>&1 && echo "format1: hfs+ ok" || echo "format1: FAILED"
  fi
  if mount -t hfsplus -o rw,force /dev/$dev /mnt/vpod; then
    echo "mount$1: ok"; ls /mnt/vpod | head
    if [ "$1" = 1 ]; then
      date > /mnt/vpod/rig-write-test.txt && sync && echo "write1: ok" || echo "write1: FAILED"
    else
      echo "readback$1: $(cat /mnt/vpod/rig-write-test.txt 2>&1)"
    fi
    umount /mnt/vpod && echo "umount$1: ok" || echo "umount$1: FAILED"
  else
    echo "mount$1: FAILED"
  fi
  eject /dev/$dev && echo "eject$1: sent" || echo "eject$1: FAILED"
  sleep 10
}

sh "$here/run.sh" "" 480 IMAGE_PATCHES=/Users/ryan/Documents/GitHub/vpod-linux/firmware/patches/classic/read10-direct-055.patch \
    PODIUM_USB_HOST=1 PODIUM_USB_CABLE=sim "$@" &
session 1
echo 0 > $sim; echo "cable: out"; sleep 8
echo 1 > $sim; touch /run/podium-usb-bridge; echo "cable: in (bridge offered again, as podium-usbd does)"
session 2
pkill -f runner-host
wait
rm -f $sim
