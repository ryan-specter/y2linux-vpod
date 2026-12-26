# Guest RAM and leftover Y2 memory, 2026-12-25

MacBookAir, read-only `tools/y2 ssh`. No LOCK taken. Guest pid 12199 kept running.
LOCK stayed `grok video-freeze 1798221525`. Camera `cam-y2-ram.png` at 18:19Z
shows the Y2 on the Connected / Eject before disconnecting screen, USB stick
in the side. Classic was not in the frame.

## Live measurements (Y2, 18:14–18:19Z)

| Item | Value | Command |
|---|---|---|
| MemTotal | 948120 kB | `/proc/meminfo` |
| MemAvailable | 660512 kB at 18:14:25Z; 662108 kB at 18:19:29Z | `/proc/meminfo` |
| Guest | Classic, `VPOD_MACHINE=classic`, `VPOD_CLASSIC_RAM_MB=96` | `/proc/12199/environ` |
| DRAM maps | `08000000-0e000000` (96 MiB) plus uncached aliases | `/proc/12199/maps` |
| Runner log | `96 MB DRAM`; firmware extents `in RAM` | `/data/podium/run/runner.log` |
| extra-ram flag | missing, default on | `/data/iridium/extra-ram` |
| runner RSS | 213176 kB | `/proc/12199/status` |
| runner md5 | `a75b759f6c9c0fedce7875eed721c521` | `md5sum` |
| Firmware store | 91.3 MiB, fully resident | `fincore /data/podium/fw-38.9.0.5` |
| Card data | 22.8 MiB of 104.8 GiB resident before probes | `fincore /dev/mmcblk1p2` |
| `.rockbox` | 67.9 MiB | `du -sh /mnt/ipod/.rockbox` |
| Artwork | 1.4 MiB | `du -sh /mnt/ipod/iPod_Control/Artwork` |
| Music | 79.3 MiB | `du -sh /mnt/ipod/iPod_Control/Music` |

`loop0` is `/dev/mmcblk1p2` at offset 16777216. A Linux read of
`/mnt/ipod/.rockbox/rockbox.ipod` raised card cache from 22.8 MiB to 25.4 MiB.

Cold vs warm Linux reads of uncached songs:

- `BSIS.mp3` 2.8 MiB: 0.07 s cold, 0.01 s warm
- `IOUW.mp3` 3.1 MiB: 0.08 s cold, 0.00 s warm
- `MATU.m4a` 10.8 MiB: 0.28 s cold, 0.02 s warm

## What was refused

A Linux ramdisk or FUSE broker of `.rockbox` / Reprise / osos does not serve
guest ATA reads. The HAL answers sectors (`docs/plan/14-storage-model.md`).
The page cache of `/dev/mmcblk1p2` is the path that already reaches those reads.

Guest DRAM was not enlarged. Classic Enhanced already maps 96 MiB
(`podium-emulator.c` Extra Memory default on). Accurate remains Extra Memory
off, runner default 64 MiB (`s5l8702.h` `S5L_DRAM_DEFAULT_MB`).

## What landed in the tree, not on the player

`podium-emulator.c` now reads `.rockbox`, `iPod_Control/Artwork` and
`iPod_Control/iTunes` after the read-only `/mnt/ipod` mount, capped at 96 MiB
and skipping files over 64 MiB. Host check: `test-emulator-hal.sh` PASS,
including `classic media prewarm fills the page cache`. Not deployed: LOCK held,
no guest stop.

Not checked: cold boot time on the Y2, Rockbox start, Cover Flow, Classic pair,
Video guest.

## Static binary inspection: `osos.bin`, `reprise.bin`, and Rockbox 4.0 (2026-12-25)

Static disassembly of `firmware/guest/classic-2.0.5/osos.bin` (`10,634,496 B`)
and `firmware/guest/classic-2.0.5/reprise.bin` (`10,733,560 B`; identical core
offsets with a `99,064 B` CFW payload appended at `0x08b3c000`) plus
`firmware/.cache/rockbox/ipod6g/.rockbox/rockbox.ipod` (`745,884 B`) and
`rockbox.map` (`arm-linux-gnueabihf-objdump`):

1. **Image header & BSS layout (`osos.bin` / `reprise.bin`)**:
   - Both images carry a `2048 B` (`0x800`) header before ARM entry `0x08000000` (`s5l8702.c` skips `0x800` bytes; guest VA `= 0x08000000 + file_off - 0x800`).
   - `0x08004808` zeroes IRAM BSS (`0x2200af98`, len `0x57dc`) and DRAM BSS (`0x08a18d64`, len `0x12244c`), ending at `0x08b3b1b0`. `reprise.bin` places its `99,064 B` payload at `0x08b3c000` and begins the heap at `0x08b42000`.
2. **SysInfo DRAM sizing & MMU (`osos.bin` / `reprise.bin`)**:
   - `0x08004554` (MMU init) reads `SysInfo+0xe0` (`DRAM_SIZE`) and `SysInfo+0xe4` (`DRAM_BASE = 0x08000000`) and builds 1 MiB cached (`0x08000000..end`) and uncached (`0x88000000..end|0x80000000`) section tables dynamically.
   - `0x0836b600` (`"IsyS"` at `0x0836b63c`) copies `0x120` bytes of SysInfo from `0x2203fe00` to `0x08a1a330`, placing `DRAM_SIZE` at `0x08a1a410` and `DRAM_BASE` at `0x08a1a414`.
3. **Dynamic heap arena & 1 MiB DMA reserve (`0x080563e0` -> `0x08076ecc` -> `0x080d70f8`)**:
   - `0x080563e0` reads `SysInfo+0xe4` (`0x08000000`) and `SysInfo+0xe0` (`DRAM_SIZE`), sets `*arena_start = 0x08b3b1b0` (`0x08b42000` with Reprise CFW) and `*arena_size = (DRAM_BASE + DRAM_SIZE) - arena_start`, storing both into globals `0x08a80274+0xd8` / `+0xdc` (`0x08a8034c` / `0x08a80350`).
   - `0x080d70f8` calls `0x080a2014`, which carves a 1 MiB-aligned `0x100000` block off the top of DRAM and maps VA `0x18000000..0x180fffff` uncached (`0x0809a8f8`), then passes the entire remainder to the dynamic allocator `0x0808f4ec` -> `0x0819d8ec` (`*(0x089d2c78)`). Unlike 5.5G iPod Video (`0x10000000` 64 MiB encoding cap), **`osos.bin` and `reprise.bin` impose zero hardcoded 64 MiB or 96 MiB ceiling**.
4. **Database, cache, and Block Manager diagnostics (`osos.bin` / `reprise.bin`)**:
   - `0x08267318` (diagnostics formatter) and `0x08266dc0` (counters `22..31` on struct offsets `+0x7c..+0xa0`) report: `Music database size` / `num songs`, `Album art database size` / `num images`, `Block Manager blocks: %d x %d KB = %d KB`, `Requested reserve heap size: %d KB`, and `Free reserve heap size: %d KB` — all allocated dynamically from the `0x0819d8ec` arena.
   - `0x08152214` (`"MaxTracks"` SysInfoExtended plist key) emits constant `0x0000fffe` (`65534`, `0x08152210`) only for USB host capability reporting.
   - `0x08380fc8` embeds SQLite `PRAGMA default_cache_size`, `page_size`, `max_page_count`, `locking_mode`, and `journal_mode`.
5. **Rockbox 4.0 (`rockbox.ipod`, `rockbox.map`, `core_alloc.c`)**:
   - Linker script hardcodes `_end = audiobuffer = 0x0819d498` and `audiobufend = 0x0bcfc000` (`59.37 MiB` buflib pool inside 64 MiB); `ipod6g.h` sets `PLUGIN_BUFFER_SIZE = 0x200000` (2 MiB) and `CODEC_SIZE = 0x80000` (512 KiB). `core_alloc.c:66` (`probed_ramsize`) only applies to `IPOD_VIDEO`, so `rockbox.ipod` ignores DRAM above 64 MiB unless re-linked.

## Runtime tests: `VPOD_CLASSIC_RAM_MB=64`, `96`, `128`, `256` on live Y2 (20:16–20:19Z)

Booted `/data/podium/guest/runner-y2` on Y2 (with `reprise.bin`, `osos-2.0.5.body`, and `rockbox.bin` against a read-only `fw-38.9.0.5` extent and disposable `/tmp/m1-disk.img`, `VPOD_PEEK=0x08a1a410,0x08a1a414,0x08a8034c,0x08a80350`, 4s and 10s runs):

| Guest | `RAM_MB` | `SysInfo+0xe0` (`0x08a1a410`) | Heap arena (`0x08a8034c..+size`) | Y2 `runner_VmRSS` / `MemAvailable` | Y2 JIT code-scan (`time 1`) |
|---|---|---|---|---|---|
| `reprise.bin` | 64 | `0x04000000` (64 MiB) | `0x08b42000` + `0x033be000` (51.74 MiB) | 169,832 kB / 464,104 kB | 420–586 ms |
| `reprise.bin` | 96 | `0x06000000` (96 MiB) | `0x08b42000` + `0x053be000` (83.74 MiB) | 202,700 kB / 431,840 kB | 678–942 ms |
| `reprise.bin` | 128 | `0x08000000` (128 MiB) | `0x08b42000` + `0x073be000` (115.74 MiB) | 235,200 kB / 395,640 kB | 923–930 ms |
| `reprise.bin` | 256 | `0x10000000` (256 MiB) | `0x08b42000` + `0x0f3be000` (243.74 MiB) | 276,164 kB / 354,660 kB | 1,908–1,910 ms |
| `osos-2.0.5.body` | 64 | `0x04000000` | `0x08b3b1b0` + `0x033c4e50` (51.77 MiB) | 169,856 kB / 467,192 kB | 411–446 ms |
| `osos-2.0.5.body` | 96 | `0x06000000` | `0x08b3b1b0` + `0x053c4e50` (83.77 MiB) | 202,628 kB / 434,556 kB | 654–660 ms |
| `osos-2.0.5.body` | 128 | `0x08000000` | `0x08b3b1b0` + `0x073c4e50` (115.77 MiB) | 235,268 kB / 394,856 kB | 902–907 ms |
| `osos-2.0.5.body` | 256 | `0x10000000` | `0x08b3b1b0` + `0x0f3c4e50` (243.77 MiB) | 258,920 kB / 373,060 kB | 1,902–2,163 ms |
| `rockbox.bin` | 64–256 | N/A (`audiobufend=0x0bcfc000`) | `59.37 MiB` static | 169,084–254,544 kB | 660 ms (`64M`) – 2,610 ms (`256M`), `presents 2` at 64–128 MiB in 4s |

Key sizing takeaway on Y2 (`948,120 kB` host RAM; `874,404 kB` available guest-stopped, `641,888–667,792 kB` available with `reprise.bin` at `96 MiB`):
- **64–128 MiB** boots cleanly with ~400–670 MiB Linux headroom (including `fw-38.9.0.5` `in RAM` + SD page cache) and ~0.4–0.9 s code-scan cost.
- **256 MiB** is accepted by `osos.bin` and `reprise.bin` (`0x0f3be000` = `243.74 MiB` guest heap), but increases `s5l8702` full-RAM code-scan latency to `1.9–2.6 s`, cuts handler throughput during boot (`~7.5k` vs `~16–21k` handlers/window), and leaves less Linux page-cache headroom (~355–373 MiB when a second guest runs, or ~500–600 MiB standalone). `96–128 MiB` is the balanced Enhanced ceiling unless testing a multi-hundred-thousand-track database.

Not checked: full Apple Library sync stress at 10k/50k/65k+ tracks against `256 MiB` vs `96 MiB` heap pressure, Rockbox rebuilt with `MEMORYSIZE > 64`, Cover Flow, or Classic pair hardware.
