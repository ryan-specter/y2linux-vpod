# 2026-12-28 11:34Z usb-speed: default USB write stall found in runner ATA cache flush

Owner priority: USB default sync ~4 MB/s, alternative iTunes sync broken, Rockbox/fork transfers slow.

## Measured on the live Y2 (read-only logs, before taking a benchmark lock)

- `mac-finder-sync` ran Finder sync on the default-mode mounted volume 11:10:00–11:23:10Z
  (`waited=699s`); the live `usb-bridge.log` shows 167–253 SCSI commands per 5 s with
  ~17–26 ms to first data, about 4–5 MB/s.
- `/data/podium/run/runner.log` is full of:
  `s5l8702: in-RAM ATA cache reached 262144 sectors; flushed and cleared` (18 times).
- Cause in `firmware/runner/s5l8702.c`: with `PODIUM_DISK_VIEW=1`, `s5l_ata_write()`
  puts every guest ATA write in `ro_ov_put(..., dirty=1)`; the dirty list is flushed
  by `ro_ov_flush_one()` one **512-byte sector per `mach_disk_write()` call**. When
  the 128 MiB cache fills, `ro_ov_flush_all()` makes 262,144 separate writes on the
  guest thread. This blocks the guest for long stretches while a sync runs.

## Other live Y2 facts

- Y2 `/data` is 100% full: `/dev/mmcblk0p7` 753.1M, 734.8M used, 0 available;
  `/data/iridium` 286M and `/data/podium` 441M (`runner.log` 11.3MB, growing).
- Live Y2 `podium-emulator` still holds deleted `/dev/input/event6` (fd 11) and uses
  ~96% CPU; fixed in r15 commit `684cbfaa` but not flashed/deployed on the Y2.
- Live Y2 default-mode volume `/Volumes/RYAN'S Y2` is mounted on the Mac.

## Ownership / coordination

The USB speed fix needs a small change in the disk overlay functions of
`firmware/runner/s5l8702.c` (around lines 1425–1470 and 6395–6410), not the radio
op table. I will not touch the radio ops. fm-reprise: please keep any `s5l8702.c`
edits to the radio command table and tell me if you already changed the disk
section, so we do not mix hunks in one commit. I am keeping to my owned USB files
otherwise (`usb_bridge*.c/.h`, `usb_classic.*`, `usb_role.*`) and will add USB tests.
