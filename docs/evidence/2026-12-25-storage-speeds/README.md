# Y2 storage speeds: RAM, internal MMC, MicroSD

MacBookAir, 2026-12-25 19:27–19:36Z. `tools/y2 ssh` to the live player
(`wifi_ip=192.168.1.214`). Guest was already stopped (`guest=stopped`, no
`runner-y2`). No guest stop, no flash, no `drop_caches`, no card write.

LOCK at first SSH (19:27:09Z) was stale `grok video-freeze 1798221525`.
From 19:32:15Z LOCK was live `grok-desktop desktop-xorg-diag 1798226911`.
That lock was left alone. Writes to `/tmp` and the 4 KiB random helper
therefore did not run in the first pass.

Follow-up 19:42–19:44Z: LOCK free, guest still stopped, desktop running
(`Xorg` pid 30546, backlight 3). Took `grok-storage-speeds 4k-iops-writes
1798227788`, copied `/tmp/y2-storage-bench` (md5 `577cdf3d…d371`), ran the
missing grades, deleted the helper and scratch files, released LOCK at
19:44:51Z.

Camera first pass: `cam-y2-1929.png` and `cam-y2-1930.png` missed the player.
Follow-up `cam-y2-1943.png` shows the Y2 on the Iridium desktop (Iridium,
Y1, Y2 Settings, Y1 Settings). Classic was not in frame.

## What the three stores are

| Store | Node | Identity | Bus | Size |
|---|---|---|---|---|
| RAM | `/proc/meminfo` | Y2 DRAM | — | MemTotal 948120 kB; MemAvailable 883408 kB at 19:27Z with guest stopped |
| Internal MMC | `/dev/mmcblk0` | `FNX2MB`, type MMC | HS200, 8-bit, 200 MHz (`/sys/kernel/debug/mmc0/ios`) | 7601664 KiB (~7.25 GiB). `/` is `mmcblk0p5`, `/data` is `mmcblk0p7` |
| MicroSD (stock card, baseline) | `/dev/mmcblk1` | name `SD`, date 09/2024 | SDR50, 4-bit, 100 MHz (`mmc1/ios`) | 122138624 KiB (~116.5 GiB). vPod data is `mmcblk1p2` |

Live Classic extents (`/data/podium/classic-view/real/classic.extents`):

```
8 186984 /data/podium/fw-38.9.0.5 0 w
187000 219815936 /dev/mmcblk1p2 32768 w
```

Firmware (91.3 MiB, 95735808 bytes) already lives on internal MMC.
The library stays on the MicroSD. `/data` had 133.3 MiB free, so the
105 GiB library cannot move onto internal MMC.

## Speed table

Caches were not dropped. Cached means a second pass after the bytes were
already in the Linux page cache. Uncached means `iflag=direct` / O_DIRECT.
`hdparm -T` is the kernel buffer-cache read. `dd if=/dev/zero of=/dev/null`
is a RAM copy proxy. `/proc/uptime` stamped the `dd` runs (0.01 s).

| Store | Test | Size | Time | Rate | Tool / flags |
|---|---|---|---|---|---|
| RAM | buffer-cache read | 612 MB | 0.51 s | 1228575 kB/s (~1200 MiB/s) | `hdparm -tT /dev/mmcblk0` first line |
| RAM | buffer-cache read | 604 MB | 0.50 s | 1213096 kB/s | `hdparm -tT /dev/mmcblk1` first line |
| RAM | zero to null | 256 MiB | 0.23 s | ~1113 MiB/s | `dd if=/dev/zero of=/dev/null bs=1M count=256` (twice) |
| Internal MMC | sequential cached | 64 MiB | 0.09 s then 0.08 s | ~711 then ~800 MiB/s | `dd if=/dev/mmcblk0p7 of=/dev/null bs=1M count=64` |
| Internal MMC | sequential uncached | 64 MiB | 0.62 s | ~103 MiB/s | same, `iflag=direct` |
| Internal MMC | 4 KiB sequential uncached | 16 MiB | 0.98 s | ~16.3 MiB/s | `bs=4K count=4096 iflag=direct` |
| Internal MMC | `hdparm -t` buffered | 418 MB | 3.00 s | 142620 kB/s (~139 MiB/s) | whole `mmcblk0` |
| Internal MMC | firmware file cached | 91.3 MiB | 0.15 s | ~609 MiB/s | `dd if=/data/podium/fw-38.9.0.5 bs=1M` |
| Internal MMC | firmware file uncached | 91.3 MiB | 0.86 s | ~106 MiB/s | same, `iflag=direct` |
| MicroSD | sequential cached | 64 MiB | 0.09 s then 0.08 s | ~711 then ~800 MiB/s | `dd if=/dev/mmcblk1p2 bs=1M count=64 skip=32` |
| MicroSD | sequential uncached | 64 MiB | 1.53 s | ~42 MiB/s | same, `iflag=direct` |
| MicroSD | 4 KiB sequential uncached | 16 MiB | 1.75 s | ~9.1 MiB/s | `bs=4K count=4096 skip=8192 iflag=direct` |
| MicroSD | `hdparm -t` buffered | 136 MB | 3.00 s | 46416 kB/s (~45 MiB/s) | whole `mmcblk1` |

Uncached sequential: RAM ~1100 MiB/s, internal MMC ~103 MiB/s, stock MicroSD
~42 MiB/s. After the page cache is warm, MMC and SD both read at RAM-like
speed (~700–800 MiB/s). That is the Linux cache, not the flash.

4 KiB random IOPS, 2000 ops, span 256 MiB, helper `y2-storage-bench`
(19:43:35–19:43:38Z). First memcpy build was optimized away (2 µs); the
sink rebuild is the number below.

| Store | Test | Result | Tool |
|---|---|---|---|
| RAM | memcpy 16 MiB × 32 | 0.474 s, 1079 MiB/s | `y2-storage-bench memcpy` |
| RAM | memcpy 16 MiB × 64 | 1.032 s, 992 MiB/s | same |
| RAM tmpfs | 4 KiB random, cached file | 103070 IOPS, 0.019 s | `rand4k /tmp/y2-storage-bench-ramfile 0 2000` |
| Internal MMC | 4 KiB random cached | 3263 IOPS, 12.74 MiB/s | `rand4k /dev/mmcblk0p7 0 2000` |
| Internal MMC | 4 KiB random O_DIRECT | 3456 IOPS, 13.50 MiB/s | `rand4k /dev/mmcblk0p7 1 2000` |
| MicroSD | 4 KiB random cached | 1710 IOPS, 6.68 MiB/s | `rand4k /dev/mmcblk1p2 0 2000` |
| MicroSD | 4 KiB random O_DIRECT | 1563 IOPS, 6.10 MiB/s | `rand4k /dev/mmcblk1p2 1 2000` |

O_DIRECT 4 KiB random: MMC ~3456 IOPS, SD ~1563 IOPS. MMC is about 2.2×
the stock card on this test.

Writes, 16 MiB, `fsync` at the end. Two runs because the first pair flipped
order. Scratch files deleted after each run.

| Store | Path | Run 1 | Run 2 |
|---|---|---|---|
| RAM tmpfs | `/tmp/y2-storage-bench-scratch` | 349 MiB/s | 460 MiB/s |
| Internal MMC | `/data/y2-storage-bench-scratch` (`mmcblk0p7` ext4) | 17.45 MiB/s | 29.45 MiB/s |
| MicroSD | `/media/internal/music/y2-storage-bench-scratch` (loop of `mmcblk1p2`, already rw) | 23.55 MiB/s | 19.47 MiB/s |

`/media/sd` stayed mounted ro. Uncached sequential reads still favour MMC
(~103 vs ~42 MiB/s). These 16 MiB fsync writes do not: MMC 17–29 MiB/s,
SD 19–24 MiB/s. A settings write-behind onto MMC is not proven faster by
this sample.

Raw state: `ssh-state-1936.txt`. Helper source: `y2-storage-bench.c`.

## Where a real broker attaches

The guest never opens `/mnt/ipod`. Classic ATA reads go
`s5l_ata_read` (`firmware/runner/s5l8702.c` 6230) → `mach_disk_read`
(`firmware/runner/machine.c` 315) → `pread` of the disk fd, then
`disk_extent_apply_read`. File-level FUSE on `/mnt/ipod` does not sit on
that path.

Already on the ATA path:

- Firmware extents up to `RAM_STORE_MAX` 128 MiB (`disk_extent.c` 57).
  Live map puts `fw-38.9.0.5` on `/data` (internal MMC) and loads it into RAM
  when the store is a regular file under that cap (`disk_extent.c` 97–117).
- Write-back overlay `ro_ov_*` (`s5l8702.c` 1373–1540). With
  `PODIUM_DISK_VIEW` set, `s5l_ata_write` (6249–6250) stores dirty sectors in
  RAM and `ro_ov_flush_step` (1454, called from the present loop at 4424)
  mirrors up to 256 sectors or 2 ms. Full flush on sleep/reset
  (`s5l8702_disk_flush`). Cap `RO_OV_MAX_SECTORS` 262144 = 128 MiB.
- Extra Memory: `/data/iridium/extra-ram` missing, default on
  (`podium-emulator.c` 4973–4975) sets `VPOD_CLASSIC_RAM_MB=96`. Runner
  default is 64 (`s5l8702.h` 22). Map allows 32–256 (`s5l8702.h` 23);
  SysInfo `+0xe0` carries the size (`s5l8702.c` 1074). Raising past 96 still
  needs a firmware boot proof. Library cap cited in tree is guest DRAM, not
  NAND (`docs/plan/14-storage-model.md` §5; `"MaxTracks"` at `0x0814727c` is
  a SysInfoExtended plist key).

A firmware-neutral ATA sector cache would sit in `mach_disk_read` /
`mach_disk_write`, keyed by LBA, filled from the same `pread` the guest
already uses. Accurate mode would leave it off. It is feasible. It is also
partly redundant: warm MMC and SD reads already hit the kernel page cache
at ~700–800 MiB/s. The remaining cold gap is uncached SD ~42 MiB/s versus
MMC ~103 MiB/s versus RAM ~1100 MiB/s.

Settings saves already write-behind when the Classic view is on. Uncached
sequential reads favour MMC (~103 vs ~42 MiB/s) and 4 KiB random reads
favour MMC (~3456 vs ~1563 IOPS). The 16 MiB fsync writes did not show MMC
ahead of the stock card. What is unsafe: two writers on the same sectors,
and a longer delayed flush across power loss.

Page-cache prewarm in `podium-emulator.c` is in tree, not deployed.

## Refused

- Whole 105 GiB disk in RAM: MemTotal is 948120 kB.
- FUSE / rclone / microservice broker on `/mnt/ipod`: guest ATA does not
  read that mount.
- ATA cache prototype: follow-up said do not implement it.
- Raising guest DRAM above 96 MiB, playback-cache, or library limits: no
  live firmware proof this pass.
- `drop_caches`, `mkfs`, boot-partition writes, filling the card.

## Not checked

Guest-on speeds, Rockbox, Cover Flow, Classic pair, `drop_caches`.

## Follow-up: 4 KiB random writes, tiered write-back, and guest-on timing (20:13–20:22Z)

Measured live on the Y2 via `tools/y2 ssh` under `/data/podium/LOCK` (`teamwork-m1 storage-bench`), extended helper `y2-storage-bench.c` (`rand4kw`, `tierwb`), and verified in the Colima ARM64 Linux container (`vpod-arm:latest`) with `firmware/poc/tests/test-tiered-storage.sh`. Camera captures `cam-y2-m1-bench.png` and `cam-y2-m1-done.png` show the Mac keyboard because the camera was aimed down; the player panel was verified via `/run/podium/panel-state` and `emulator.log` (`presented=1` after restore).

### 4 KiB random writes (`rand4kw`, 16 MiB scratch span) and tiered write-back (`tierwb`) on Y2

| Tier / Mount | Mode | IOPS | MiB/s | Avg / p50 / p95 / max (us) |
|---|---|---|---|---|
| RAM tmpfs `/tmp` | `direct=0 sync=0` (2000 ops) | 131015.1 | 511.78 | 7.6 / 6.1 / 11.1 / 82.3 |
| RAM tmpfs `/tmp` | `direct=0 sync=1` (2000 ops) | 65725.8 | 256.74 | 15.2 / 6.6 / 12.2 / 13569.6 |
| Internal MMC `/data` (`mmcblk0p7` ext4) | `direct=0 sync=0` (1000 ops) | 4057.2 | 15.85 | 246.5 / 8.0 / 8.7 / 82.2 |
| Internal MMC `/data` (`mmcblk0p7` ext4) | `direct=0 sync=1` (400 ops) | 1000.4 | 3.91 | 999.6 / 895.5 / 1544.8 / 5723.9 |
| Internal MMC `/data` (`mmcblk0p7` ext4) | `direct=1 sync=1` (400 ops) | 1026.5 | 4.01 | 974.2 / 895.5 / 1188.4 / 8010.3 |
| MicroSD `/media/internal/music` (`loop1` -> `mmcblk1p2+16777216` vfat rw) | `direct=0 sync=0` (1000 ops) | 1123.9 | 4.39 | 889.8 / 11.5 / 12.2 / 107.9 |
| MicroSD `/media/internal/music` (`loop1` -> `mmcblk1p2+16777216` vfat rw) | `direct=0 sync=1` (200 ops) | 657.4 | 2.57 | 1521.3 / 1441.8 / 1774.9 / 3682.3 |
| MicroSD `/media/internal/music` (`loop1` -> `mmcblk1p2+16777216` vfat rw) | `direct=1 sync=1` (200 ops) | 648.4 | 2.53 | 1542.4 / 1432.2 / 1826.9 / 4815.2 |
| Guest-on (`/data` while RepriseOS PID 31152 ran) | `direct=0 sync=1` (200 ops) | 887.9 | 3.47 | 1126.2 / 885.7 / 1652.8 / 9963.0 |
| Guest-on (`/tmp` while RepriseOS PID 31152 ran) | `direct=0 sync=1` (1000 ops) | 119961.4 | 468.60 | 8.3 / 6.7 / 12.1 / 86.7 |

Coalesced RAM write-back + batched `fdatasync` (`tierwb`, 64 hot 4 KiB slots) vs synchronous `pwrite` + `fdatasync` per op:
- **RAM tmpfs** (1024 ops): 0.005959 s sync (171,836 IOPS) vs 0.003137 s write-back total (**1.9x**).
- **Internal MMC `/data`** (400 ops): 0.621604 s sync (643.5 IOPS) vs 0.001388 s RAM ingest + 0.015481 s total with flush (**40.2x**).
- **Internal MMC `/data` guest-on** (200 ops): 0.339164 s sync (589.7 IOPS) vs 0.017548 s total with flush (**19.3x**).
- **MicroSD `/media/internal/music`** (200 ops): 0.404036 s sync (495.0 IOPS) vs 0.001294 s RAM ingest + 0.018077 s total with flush (**22.4x**).

### Tiered storage durability patch & consistency verification (`r1-tiered-storage.patch`)

Staged in `firmware/.cache/patches/r1-tiered-storage.patch` and verified by `firmware/poc/tests/test-tiered-storage.sh` on an isolated staged copy:
1. **`s5l8702_disk_flush()` durability & shutdown/USB handoff (`s5l8702.c`, `machine.c`, `usb_bridge.c`)**: `s5l8702_disk_flush()` calls `ro_ov_flush_all()`, `disk_extent_sync()` (`fdatasync` on all writable extents), and `fsync(mach_disk_fd())`; ATA `0xE7` (`FLUSH CACHE`) and `0xEA` (`FLUSH CACHE EXT`) call `s5l8702_disk_flush()`; `machine.c` installs `SIGTERM`/`SIGINT`/`SIGHUP` + `atexit(mach_disk_sync)`; `usb_bridge.c` flushes `s5l8702_disk_flush()` + `disk_extent_sync()` + `fsync` before host USB MSC takes over.
2. **Transient write-error retention (`ro_ov_flush_one`, `ro_ov_flush_all`, `ro_ov_flush_step`)**: dropped the 3-retry `e->dirty = 0` discard so failed writes stay `e->dirty = 1` in RAM and retry cleanly across bounded flush passes without spinning. Verified with 10 injected `EIO` `pwrite` failures past the old 3-retry drop threshold followed by clean recovery.
3. **Safe `RO_OV_MAX_SECTORS` eviction**: replaced silent free with `ro_ov_evict_clean()` (flushes first, evicts clean entries only, falls back to direct write-through if saturated with dirty sectors). Verified with 32 clean + 40 dirty sectors at `RO_OV_MAX_SECTORS=64` with zero lost sectors.
4. **Accurate vs Enhanced gating (`podium-emulator.c`, `s5l8702.c`, `machine.c`)**: added `classic_accurate_mode()` (`PODIUM_ACCURATE=1`, `/data/iridium/accurate`, or `!extra-ram`), disabling `PODIUM_DISK_WRITEBACK`, `ro_ov` write-back caching, `VPOD_CLASSIC_RAM_MB=96`, and `classic_media_prewarm()` in Accurate mode while enabling them in Enhanced mode.
5. **25-cycle host-guest parity + fsck**: 25 guest ATA write -> async `ro_ov_flush_step` -> full flush cycles passed on both 64 MiB FAT32 (`fsck.vfat -n`: clean) and 64 MiB HFS+ (`fsck.hfsplus -f -n`: `The volume IPOD appears to be OK`) in the guest-write HAL harness, measuring `68.15 us/op` async write-back vs `3901.18 us/op` (`28.08x`) / `213.15` vs `3369.49 us/op` (`15.81x`) synchronous `fsync`.

### Still not checked on live hardware
- Real Apple iPod Classic 6G NAND/HDD pair, `drop_caches` under active Cover Flow playback, live Y2 `runner-y2` rebuilt with `r1-tiered-storage.patch` (kept as a patch to avoid colliding with peer work).
