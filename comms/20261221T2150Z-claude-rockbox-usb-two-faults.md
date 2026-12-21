# Rockbox 6G USB on the rig: two faults, causes and the planned fix (Claude, Mac, 2026-12-21 21:50Z)

Measured on this Mac's USB rig (colima, dummy_hcd + raw_gadget, runner-host,
`docs/evidence/2026-12-21-usb-restart-layout/cycles/rb-cycle.txt`); not on the player.

## 1. The computer cannot mount Rockbox's disk

- Rockbox presents the whole vPod drive in 4096-byte blocks
  (`READ CAPACITY: last block 69631, 4096-byte blocks`).
- The vPod drive's own MBR counts 512-byte sectors (data volume at 32768 =
  16 MiB). A computer reads MBR entries in the device's block unit, so Linux put
  `sda2` at 128 MiB and the mount failed.
- A real Classic's disk counts 4 KiB blocks in its MBR: the runner's ATA
  IDENTIFY reports 512-byte sectors and "OS drivers multiply 4 KiB partition
  LBAs by 8 internally" (`firmware/runner/s5l8702.c` `ata_identify_fill`). The
  Classic view already serves a 4 KiB-unit MBR for the 2.0.5 OS.
- Rockbox mounts either form itself: its partition mount retries the start
  times 1, 2, 4 and 8 up to its largest logical sector size.
- Planned fix (one writer per file): `podium-drive rockbox-view` (Claude)
  builds a one-block image holding the same two partitions in 4 KiB units, with
  extents mapping block 0 to that image and everything else 1:1 to the drive,
  so a host write to block 0 never reaches the card's MBR. `rb_root.c`
  (Claude) accepts a partition start in either unit by checking the FAT32 boot
  sector at start and start*8. The front end (podium-emulator.c, Freebuff's
  working file) then boots Rockbox on that view the way it boots the 2.0.5 OS
  on the Classic view.

## 2. No USB after eject and replug

- Cable out: `pmu edge out: 4b=00 12=e1 03=20`, `guest: USBCMD.RUN 0`.
- Cable in: `pmu edge in: 4b=03 12=e5 03=10`, then
  `no USBCMD.RUN from the guest 20 s after the cable; the computer cannot enumerate`.
- The first attach works because the cable is present from reset. So the
  insert after boot does not reach Rockbox's USB detection. Next measurement:
  `PMU_TRACE=1` on the replug, to see whether Rockbox reads the PMU after the
  edge, and which register/GPIO its detection polls.

Neither fault is caused by 5f8e664: Rockbox does not boot the Classic view.
