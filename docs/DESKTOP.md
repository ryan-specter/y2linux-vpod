# Desktop integration

The flash image does not contain a desktop. This documents the measured
constraint so the next change starts from facts rather than from a guess.

## What the player has

- `/` is a 487.6 MB ext4 root filesystem with about 285 MB free. It is a
  Buildroot image with glibc 2.44, but no Xorg, Wayland, LXDE, GTK, libgpod,
  music manager or display manager.
- `/data` is a 770.6 MB ext4 filesystem with about 186 MB free. It holds the
  vPod seed, the guest snapshot and logs; it is not large enough for a full
  Debian root filesystem.
- The microSD card has a 20 GB FAT32 data partition (the owner's media) and
  a 202 MB whole-iPod-disk partition (the vPod drive). FAT32 cannot hold a
  root filesystem's symlinks, ownership or execute bits.
- The kernel has no loop driver and the image has no `debootstrap`, `apt`,
  `qemu-user-static` or `rsync`. A chroot is possible (`chroot`, `mount` and
  the ARM toolchain exist), but the rootfs has to live on an ext4 filesystem.

## The two viable integrations

1. **Ext4 partition on the microSD.** Add a third partition in unallocated
   card space, format it ext4, and put a Debian armhf rootfs there. This is
   the only option with enough space for Xorg + LXDE + gtkpod + x11vnc. It
   needs a partition change, so it needs the device lock and a deliberate
   owner-approved step; the flash image cannot create it.
2. **A minimal X bundle in the system root.** Add only Xorg's fbdev server,
   a small window manager, gtkpod/libgpod and their libraries to the 285 MB
   free root. This avoids a partition change but leaves less headroom and is
   not a complete LXDE desktop. The system image is 512 MB and the package
   can carry the files, but this path has not been built or tested.

## Required behaviour, once installed

- Starting the desktop stops Reborn or the vPod first; only one experience
  owns the panel, audio and USB at a time.
- The desktop gets `/dev/fb0`, `/dev/input/event*` and `/dev/snd` from the
  host. Xorg must use the fbdev driver, 480x360, and the Y2's evdev keys.
- The vPod folder disk `/data/podium/disk` is the libgpod-syncable device.
  It is a complete iPod data volume with `iPod_Control`; gtkpod or a similar
  libgpod client can open it directly. The 202 MB card partition is a whole
  iPod disk, not a filesystem, so it is not a libgpod mountpoint without an
  inner-offset mount that this kernel cannot provide.
- Exiting the desktop returns to the Iridium selector. A desktop launcher on
  the panel can run `pkill` for the X session; the selector then reopens.
- A display manager (for example SLiM) provides the password prompt. Do not
  start X as root without a login step.
- Disable MTP while the vPod guest owns USB, as the existing USB supervisor
  already does; the desktop does not need MTP.

## Current status

Not implemented in this build. The Iridium selector, Reborn, vPod, Rockbox
and the wireless sender are present and tested; the desktop is the remaining
packaging dependency. The lock owner for the desktop test was Claude's
`iridium-desktop-test`; the Freebuff restart in the handoff log briefly
overwrote it and has restored the lock text.
