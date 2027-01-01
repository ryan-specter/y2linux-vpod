# USB passthrough write speed, 2026-12-25

Mac host, Y2 guest running, Default passthrough. Volume `RYAN'S Y2` on `/dev/disk3s1`. Runner `a75b759f`. `PODIUM_DISK_VIEW=1`, `DISK_WRITE=1`. Mac `ioreg`: Apple iPod `05ac:1261`, serial `000A2700137F2820`, Device Speed 2, bcdUSB 512. Path includes a 5-Port USB 2.1 Hub at 480 Mbit/s.

## Measurement

20:05:33Z–20:05:49Z, 32 MiB file on the mounted volume, `fsync`, then sequential readback, then delete.

| Direction | Time | Rate |
|---|---|---|
| Write + fsync | 7.159 s | 4.69 MB/s (4.47 MiB/s) |
| Read | 8.913 s | 3.76 MB/s |

Scratch `Y2-USB-WRITE-SCRATCH-DELETE-ME.bin` deleted. Same 4.7 MB/s write as `docs/USB-ACCESS.md` (2026-12-05, 32 MiB in 6.9 s).

## SCSI shape in the same window

`usb-bridge.log` 1798229133–1798229141: 245 WRITE(10), 31,793,152 bytes. 242 of those were 32 blocks (128 KiB). 1798229140–1798229150: 264 of 275 READ(10) were also 32 blocks.

scsi timing:

- 1798229137 write window: 222 commands in 5016 ms; to first data 19.1 ms, data 1.1 ms, between 2.4 ms
- 1798229142 write/fsync: 169 commands in 5004 ms; to first data 15.4 ms, data 11.0 ms, between 3.0 ms
- 1798229147 read window: 159 commands in 5000 ms; to first data 9.0 ms, data 20.7 ms, between 1.7 ms

128 KiB / ~23 ms ≈ 5.6 MB/s during the bulk write. The write-side `data` timer is IN-oriented (`lat_event` in `usb_bridge.c`); treat write CBW-to-CSW as the useful number.

Local card grades the same day (`docs/evidence/2026-12-25-storage-speeds/`): SD uncached read ~42 MiB/s, 16 MiB fsync writes ~20 MiB/s.

## Camera

`cam-y2-2008.png` and `/tmp/cam-y2-usb-write.png` missed the player screen (keyboard close-up). Terminal only for the panel: `terminal only: camera framed the keyboard, not the Y2`. Classic not in frame.

## Not checked

Alternative/Linux disk mode speed, direct cable without the hub, Rockbox on the same path, isolated overlay-flush cost, Windows host.
