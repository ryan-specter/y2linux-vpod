# Rockbox 6G over USB: the 4 KiB-block view, and R0.24 for both firmwares

Terminal only: rig runs, no player, camera or Mac host (the Y2 refused SSH
on port 22 from 21:30Z to 22:00Z, so nothing here ran on it).

## What was wrong

On the rig, Rockbox 6G on the Classic machine failed R0.24 two ways. Both
failures predate the restart fix in 5f8e664.

1. **The computer could not mount the disk.** Rockbox presents the whole disk
   over USB in 4096-byte blocks (READ CAPACITY: last block 69631). The vPod
   drive's partition table counts 512-byte sectors, and a computer reads a
   table in the device's block unit. Linux therefore put the data partition
   at eight times its real offset, and the mount failed.
2. **There was no USBCMD.RUN after an eject and a replug.** This turned out
   to be the rig and not the USB model. When the cable left, Rockbox panicked
   with `mount: 0` in its post-USB remount: `panicf` at `0x080650cc` was
   called with the format `mount: %d` at `0x080aea29`, from `0x08064b1c`, and
   the panic screen then spun in `system_exception_wait` (`0x0807882c`).
   The disk trace (`rig/rockbox-256mib-mount-trace.txt`) shows the boot mount
   and the post-USB mount reading the same sectors: the table at LBA 0, then
   a boot sector at 4096, 8192, 16384 and 32768. The rig volume was 256 MiB
   with 4096-byte sectors and one sector per cluster, which gives 65,376 data
   clusters. A volume with fewer than 65,525 clusters is FAT16 by the FAT
   rule, and this Rockbox build does not mount FAT16. So the volume never
   mounted inside Rockbox: at boot Rockbox waited for USB, and after USB it
   panicked. Linux mounts such a volume anyway, which is why the host side
   worked. A real vPod partition is gigabytes, far above the limit.

## The fix

- `podium-drive rockbox-view` (ba8a8f3) writes a view of the drive in which
  block 0 is a table counting 4 KiB blocks: one FAT32 entry in the data slot
  a real Classic uses, at the drive's own offset. Every other sector, and
  every write, belongs to the drive. A FAT32 entry that is not on a 4 KiB
  boundary, or that runs past the end of the drive, is refused.
  `test-drive-path` covers the view and both refusals.
- `mach_disk_read_raw` (the Rockbox folder lookup's reader) is now bounded by
  the disk, not by the image file (ba8a8f3). In a view the image file is only
  the table block, so the lookup could not see a volume behind a view.
- `rb_root` finds the FAT32 volume behind a table in 512-byte or 4 KiB units
  (dcefc6f; `test-rbroot-guest` covers both).
- The front end gives a Classic Rockbox guest that view when podium-drive can
  build it, and the drive with its own table when it cannot (the commit after
  this folder). This is compiled, not run.
- The rig now builds a 512 MiB volume (130,000+ clusters).

## R0.24 on one runner build

Both firmwares ran on `runner-host.head`, built on the rig from the
`firmware/runner` of 2ce03b0 (md5 `7d6f38b8b3d0089618d5788da84dabb9`). That
runner includes 7eeb76c (wheel) and ba8a8f3.

| firmware | layout | result |
| --- | --- | --- |
| RepriseOS 0.5.5 (10-word patch set) | restart-fix layout: a table at presented block 0 (`gapbs10`), host rewrites the volume's boot sector | attach, mount, write, eject, cable out and in, attach, mount, read back, eject; `runner exit 0`, no `software reset` (`rig/reprise-cycle.txt`, `rig/reprise-run-excerpt.txt`) |
| Rockbox 6G | `podium-drive rockbox-view` of a 528 MiB drive (sda2 at 4 KiB block 4096) | the same cycle; USBCMD.RUN 25 ms after the replug, no FATAL, `runner exit 0`, and the file is on the drive file afterwards (`rig/rockbox-cycle.txt`, `rig/rockbox-run-excerpt.txt`) |

Commands: `rig/head-both.sh` runs both cycles. The RepriseOS part is `rig/head-gapbs10-run.sh`,
`rig/cycle-head-bs-p10.sh`, `rig/gap-mbr.py` and `rig/run-head.sh`, on the
restart-fix layout. The Rockbox part is
`rig/rb-view-setup.sh`, `rig/rb-view-run-loop.sh` and `rig/rb-view-cycle.sh`.

## Not verified

- Nothing on the player: no front-end run, no real cable, no Mac or iTunes.
- The front-end hook was compiled against HEAD (syntax only, in the ARM box);
  it has not started a guest.
- Rockbox HID over the port, and Rockbox on a Mac-formatted (HFS+) drive.
