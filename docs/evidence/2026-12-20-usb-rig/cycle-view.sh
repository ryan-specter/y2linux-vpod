#!/bin/sh
# Boot the guest on an HFS+ Classic view (podium-drive classic-view) and
# check the guest's own partition reader found the volume: the computer sees
# a disk, mounts it as HFS+ read-only and reads the file the host wrote.
# usage: sudo sh cycle-view.sh VIEWDIR
here=$(dirname "$0")
sh "$here/run-view.sh" "$1" 150 IMAGE_PATCHES=/Users/ryan/Documents/GitHub/vpod-linux/firmware/patches/classic/read10-direct-055.patch PODIUM_USB_HOST=1 &
dev=
for i in $(seq 1 120); do
  dev=$(lsblk -dn -o NAME,VENDOR 2>/dev/null | awk '$2=="Apple"{print $1; exit}')
  [ -n "$dev" ] && [ -b /dev/$dev ] && [ "$(cat /sys/block/$dev/size)" != 0 ] && break
  sleep 1
done
echo "attach: dev=$dev after ${i}s"
sleep 3
if [ -n "$dev" ]; then
  echo "blkid: $(blkid -o export /dev/$dev | tr '\n' ' ')"
  mkdir -p /mnt/vview
  if mount -t hfsplus -o ro /dev/$dev /mnt/vview; then
    echo "mount: ok"; echo "readback: $(cat /mnt/vview/rig-write-test.txt 2>&1)"
    umount /mnt/vview
  else
    echo "mount: FAILED"
  fi
  eject /dev/$dev && echo "eject: sent"
fi
sleep 5
pkill -f runner-host
wait
