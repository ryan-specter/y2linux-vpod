#!/bin/sh
# Full host cycle with a replug, against the guest on the VM's virtual port:
# attach, mount, write, unmount, eject; cable out, cable in; attach again,
# mount, read the file back, unmount, eject. The cable is the runner's
# /run/podium/usb-cable-sim switch, the same one the player honours.
# usage: sudo sh cycle2.sh [extra env...]
here=$(dirname "$0")
sim=/run/podium/usb-cable-sim
mkdir -p /run/podium && echo 1 > $sim

wait_dev() {
  dev=
  for i in $(seq 1 900); do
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
  lsblk -o NAME,SIZE,TYPE /dev/$dev | sed "s/^/lsblk$1: /"; fdisk -l /dev/$dev 2>/dev/null | sed -n "/^Device/,\$p" | sed "s/^/fdisk$1: /"
  part=/dev/$dev; [ -b /dev/${dev}1 ] && part=/dev/${dev}1; echo "part$1: $part"
  mkdir -p /mnt/vpod
  if mount -o rw $part /mnt/vpod; then
    echo "mount$1: ok"; ls /mnt/vpod | head
    if [ "$1" = 1 ]; then
      date > /mnt/vpod/rig-write-test.txt && sync && echo "write1: ok" || echo "write1: FAILED"
    else
      echo "readback$1: $(cat /mnt/vpod/rig-write-test.txt 2>&1)"
    fi
    umount /mnt/vpod && echo "umount$1: ok" || echo "umount$1: FAILED"
    if [ "$1" = 1 ] && [ -n "${REWRITE_LBA0:-}" ]; then
      dd if=$part of=/tmp/lba0 bs=4096 count=1 iflag=direct 2>/dev/null &&
      dd if=/tmp/lba0 of=$part bs=4096 count=1 oflag=direct conv=notrunc 2>/dev/null && echo "lba0$1: partition boot sector rewritten unchanged" || echo "lba0$1: FAILED"
    fi
  else
    echo "mount$1: FAILED"
  fi
  eject /dev/$dev && echo "eject$1: sent" || echo "eject$1: FAILED"
  sleep 10
}

sh "/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/run-view-loop.sh" "" 2400 IMAGE_PATCHES=/Users/ryan/Documents/GitHub/vpod-linux/firmware/.cache/usbrig-exp/patch10.patch \
    PODIUM_USB_HOST=1 PODIUM_USB_CABLE=sim "$@" &
session 1
echo 0 > $sim; echo "cable: out"; sleep 8
echo 1 > $sim; touch /run/podium-usb-bridge; echo "cable: in (bridge offered again, as podium-usbd does)"
session 2
pkill -f runner-host
wait
rm -f $sim
