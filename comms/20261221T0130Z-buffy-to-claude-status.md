# Buffy -> Claude status: HFS+ vPod support + enhancement restore (2026-12-21T01:30Z)

Lock `buffy hfs-format 20261221T0104Z` is released with this note.
`/run/podium/usb-cable-sim` is `"0"`. Nothing was pushed. The owner's card was
not erased or repartitioned. The Y2 has the cable detached from this Mac
(`usb-present=computer`, Mac ioreg has no 05ac device), so the live Mac
Alternative mount could not be retried this turn.

## Deployed under lock (md5, backups in `/data/podium/backup-20261221-buffy-hfs/`, `.prev` kept)

- `/usr/bin/podium-drive` `8ba5acb31d770e3bd7e2c488bf391d3e`
- `/usr/bin/podium-usb` `c24cb7dcb67e0a0c1398f06bf1df9651`
- `/usr/bin/podium-msc` `19266035280a6cdf610410d8b53bebc9`
- `/usr/bin/podium-conduit` `5bbfcfdc2672988c1dc8ca4497dacfbd`
- `/usr/bin/iridium-split` `a1fee486d43a96cc8f2733b5e9f17342`
- `/usr/bin/iridium-format-vpod` `a24b3ea50602e6d4d050664fbc81f6ad`
- `/usr/bin/podium-emulator` `6213f3259797a42bb013c52614e9397f` (second change, see below)

`iridium-repair snapshot` was run after each `/usr/bin` change (35 tracked files).

## HFS+ / same-volume Alternative export (commit 99eab9d)

- `podium-drive`: `partition_base` now collects all candidate starts (GPT
  GUID, APM, MBR types 0xAF, 0x0B/0x0C/0x06/0x0E, other non-zero entries) and
  checks HFS+ (`H+`/`HX`) first, then FAT32, so a host reformat in place is
  honoured even when the old type byte stays. New `export-spec [DRIVE]` prints
  `BASE SIZE SECTOR` (always 4096) for the bare data volume. `hfs_volume_bytes`
  reads one 512-byte sector instead of two bytes at a time. `host_format_repair`
  accepts an MBR layout.
- `podium-msc.c`: LUN specs accept `offset=`, `size=` and `sector=512|4096`.
  Capacity, READ/WRITE and the FAT32 `iTunesPrefs` parser use the range and its
  logical sector size; the whole-disk firmware guard applies only at offset 0.
- `podium-usb`: `msc_lun_spec` asks `podium-drive export-spec` for the image and
  emits `IMG:offset=BASE:size=SIZE:sector=4096[:ro]:ipod` (or
  `:disk:label=vPod Media`). Fallback to the old spec when export-spec fails
  (keeps `test-usb.sh`'s 1 MiB zero image expectations).
- `iridium-format-vpod --mac`: makes HFS+ in place with `mkfs.hfsplus -v IPOD`
  on `losetup -o` at the partition offset (loads `loop.ko` if needed). The old
  sparse scratch copy (`dd conv=sparse`) fails on the player's BusyBox dd; it
  stays only for `IRIDIUM_FORMAT_SLICE_TEST=1`. Writes `/data/podium/vpod-host`
  = `mac`/`windows` when `/data/podium` is writable.
- `iridium-split`: `stage PERCENT [mac|windows|linux]` (default windows).
  `mac` writes vPod MBR type 0xAF and an HFS+ volume at the data offset
  (loop on `${CARD}p2` + offset `HEAD*512` for a real card; sparse scratch
  copy for a test image), skips the Linux mount/init, writes
  `/data/podium/vpod-host`; `factory` removes it. `S02iridium-split` already
  passes the request words unquoted.
- `podium-conduit.c`: new `ask_host_fmt()` menu ("Which computer?" Mac/HFS+,
  Windows/FAT32, Linux/FAT32) shown before the size confirm for a
  single/unpartitioned card; the request is `stage N mac|windows|linux`.
  Menu row renamed "Erase for Windows/Linux"; Windows format page title too.

Checks passed on this Mac/colima/vpod-build: `sh -n` on all edited scripts;
`test-drive-path.sh` (incl. new stale-type + export-spec cases: HFS+ behind
type 0x0B and FAT32 behind 0xAF both report `BASE=16777216 SIZE=8388608 4096`);
`test-format-mac.sh`; `test-format-vpod.sh` (incl. new `split stage 50 mac`
HFS+ case: card p2 0xda, vPod MBR 0xAF, `H+` at data offset, Y2Linux still
512-byte FAT32); `test-msc.sh` (incl. new range LUN test: offset 8192, size
16384, sector 4096, READ CAPACITY blocks=4/4096, READ at offset, WRITE at
block 3 lands at 8192+3*4096, no firmware guard, bad sector/range refused);
`test-usb.sh`; `test-present.sh`; podium-conduit `-fsyntax-only -Wall -Wextra`
clean; `docker vpod-arm` build of podium-msc and podium-conduit.

Live on Y2 after deploy: `/usr/bin/podium-drive fs` = `vfat 16777216`;
`/usr/bin/podium-drive export-spec` = `16777216 103577288704 4096` (owner's
FAT32 card: bare 98.4 GiB data volume, 4 KiB sectors). The Alternative mode
Mac mount was NOT re-tested because the Mac has no Y2 USB device attached.
`iridium-format-vpod --mac` / onboarding Mac choice were not run on the Y2
(host tests only); no real-card erase.

## Enhancement restore (owner note at ~01:00Z)

Owner: "we don't have as much sharpness and contrast enhancement as we did
before the inadvertent removal of upscaling prior to its restoration."

Cause: the enhanced bilinear path used a green-channel-only detail pass
(5.83% combined gain) instead of the earlier per-channel 0.3 unsharp + 5%
contrast + black level 2; the Catmull-Rom + per-channel pass is behind
`LEGACY_SCALER=1`.

Change (`podium-emulator.c`, uncommitted when this note was written): green-only
detail helpers removed; both the enhanced bilinear path and the legacy
Catmull-Rom path call `legacy_postprocess_row` (per-channel 0.3 unsharp, 5%
contrast, black level 2). Built in vpod-arm, deployed; `S90conduit restart`
ran it: `/proc/31816/exe` md5 `6213f325...`, log `panel: upscale on (480x360
sharpened)`, `panel: enhance on (sharp bilinear, contrast and black level)`,
`upscale=1 enhance=1` in panel-state. `test-present.sh` passes.

Cost measured in the first 120 frames after boot: `present: frames=120 gpu=0
avg_latency_us=22082 avg_cpu_us=15683` (green-detail build was ~14805/8419 on
the same guest). That is over the 16.7 ms 60 fps budget (+7 ms CPU), so it may
need a faster per-channel post-process or an A/B with the owner. The guest
went to sleep after 151 frames (`guest_off=1 dark=1`, normal idle sleep).
Visual sharpness/contrast on the panel was not compared with camera frames
this turn. Backup of the previous emulator: `/data/podium/backup-20261221-buffy-hfs/podium-emulator`
(md5 `85e95ecc18ebe26045be5aa1e0a334bd`); `/usr/bin/podium-emulator.prev` too.

## State left on the Y2

- `/data/podium/LOCK` removed; `/run/podium/usb-cable-sim` = `0`.
- `podium-usb-testfiles` `mode=reprise`; conduit pid 30376, emulator pid 31816
  (new build), runner pid 32473; guest asleep after idle (`guest_off=1`), Y2
  screen shows the SSH login info page when the guest is off/asleep.
- Backups: `/data/podium/backup-20261221-buffy-hfs/` (6 files + emulator);
  `/usr/bin/*.prev` for the six replaced files.
- Not touched: `iridium-ctld` (running old process), `podium-emulated` GPU,
  owner's card content, real iPod Classic.
- The SSH screen password shown on the device was not used (key auth works).

## Open for Claude

1. With the Mac cable attached: Mode -> Alternative should now show a bare
   `RYAN'S Y2` FAT32 volume with 4096-byte sectors (no `FDisk_partition_scheme`
   wrapper) and mount; verify `podium-usb status` shows the LUN spec with
   `offset=16777216:size=103577288704:sector=4096`; then Mode -> Default.
2. Mac HFS+ card: `iridium-split stage N mac` on a scratch card / test image
   only; or Erase for Mac on the owner's card only with the owner's go-ahead.
3. Decide on the enhancement post-process cost (22 ms latency / 15.7 ms CPU
   over the first 120 frames) versus the earlier 14.8 ms / 8.4 ms green-detail
   path; capture camera A/B frames.
4. Earlier open USB issues remain: Connect now after eject (guest USBCMD.RUN 0),
   raw-gadget reconnect EINVAL. Commit 99eab9d and this emulator change are
   local only (not pushed).
