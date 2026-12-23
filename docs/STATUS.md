> **Superseded.** This file is a point-in-time snapshot from 2026-12-05 and is superseded by [`docs/plan/README.md`](plan/README.md), [`docs/plan/01-implementation-plan.md`](plan/01-implementation-plan.md), and the current visual guide [`docs/FEATURES-AND-PROGRESS.md`](FEATURES-AND-PROGRESS.md). See also [`docs/USB-DEBUG-AND-DUAL-IPOD.md`](USB-DEBUG-AND-DUAL-IPOD.md) §7 and [`docs/REPRISE-USB-DEBUG.md`](REPRISE-USB-DEBUG.md) §11 for the 2026-12-15 RepriseOS 0.5.5 + Track 1 dual-iPod verification snapshot.

## 2026-12-15 Track 1 Update (RepriseOS 0.5.5 + Dual-iPod `RVUD v2` + Track 1 Rendering/JIT)

- **Guest & Extensions:** `y2pod` runs **RepriseOS 0.5.5** (`reprise.bin` `10,733,560 B`, md5 `b090a433efc88dca390c9d3e2d5aff10`) with 28 SDK 2.21 `.rvx` extensions active (`failure 0`, 10 quarantined in `ext21-quarantine/` + `appearance.rvx.055-quarantine`) and `Settings > USB Debug > Debugging Without Disk Mode` enabled. Both `000A2700137F2820` (Classic) and `000A27DEADBEEF01` (Y2) answer `RVUD v2` concurrently.
- **Track 1 Runner (`72986463f004efe4643c702bb5ba1f04`):** `s5l8702.c` (`FRGO` atomicity, 1 ms `DISP` burst settling, `(bg24 & 0x00ffffffu) == 0x00ffffffu`, LUT+NEON `disp_compose()`, `pmu_refresh_mbcs23()` 3.5mm FM Remote priority), `frameout.c` (contiguous copy), `jit.c`/`jit.h`/`privtrap.c`/`cpu.c` (Thumb-1 JIT, `r0..r6` cache + `cache_clobber_host`, Thumb-1 UB fix, `HOUSEKEEP_PERIOD_US=8000`, `TIMER_CHECK_INSNS=128`).
- **Dual-iPod Verification:** `tools/dual-ui-bench` captures in `docs/evidence/2026-12-14-dual-baseline/` (pre-M3/M4 baseline with white-backplane flashes), `docs/evidence/2026-12-15-dual-bench-check/` (`photos-slideshow` and `gameplay` `Doom`/`Bounce`), and `docs/evidence/2026-12-15-dual-final/` (0 camera flashes across all 6 windows, 0 panel flashes/tears across all 15 `panels/*.png`, `menu-transitions` 3.4x faster on Y2 `300.0 ms`/`26.7 FPS` vs Classic `1033.3 ms`/`7.7 FPS`; empty-media scenarios honestly `not-observed`, `audio-music-eq-sfx-sfx` `silence` `rc=2`). All 8 host tests + `hwmap check` pass. Remaining work (MSC `READ(10)`/`WRITE(10)` + iTunes sync, `podium-emulator.c` `scale_frame()` NEON/Lima, live `100%` `Charged` + hotplug parity) is handed off to the Freebuff track.

# Lab status and device handoff

Updated: 2026-12-05 11:39Z

## iTunes/Finder sync acceptance

The vPod is **ready for a host sync on the disk side**, but **no iTunes or
Finder library sync has been observed**. The Y2 is still on the Linux host.
The Mac runs macOS 27.2 with Music and Finder, no iTunes (macOS 27 uses Finder
for iPod sync), and no `/Volumes/IPOD`; it has no iPod on its USB bus. Music's scripting
dictionary has no sync or update command. Finder's device sync is a GUI action,
so a real host transfer cannot be started from this Linux session.

No claim below says a host wrote a track to the Y2.

### Evidence measured this pass

| Check | Observed |
| --- | --- |
| Linux USB presence | `PRESENT=yes HOLDER=linux ROLE=host DEVICE=05ac:1209 iPod BUSID=7-1.1 SERIAL=000A2709203608FA HOW=linux-sysfs` |
| Linux mount | `/run/media/deck/IPOD /dev/sdb3 hfsplus ro,nosuid,nodev,relatime,umask=22,uid=1000,gid=1000,nls=utf8` |
| HFS+ check, unmounted | `fsck_hfs 540.1-Linux`; extents, catalog, multi-linked files, catalog hierarchy, extended attributes, bitmap and volume information all checked; `** The volume IPOD appears to be OK.`; exit 0 |
| Volume header | `48 2b 00 04 80 00 00 00 ...` at byte 1024; non-journaled; volume name `IPOD` |
| Native database | 116,494 bytes; bytes `0x10..0x13 = 0d 00 00 00`; sha256 `206d7ee13679506c3f91e47b38af573e6d54395ddc402c143a81ed6c717a17a6` |
| Database parse | `version=13 tracks=148 playlists=1`; first track id 100 `Grunt` |
| Clean remount | unmounted, checked, remounted read-only; the same sha256 and 148-track parse remained |
| iTunesPrefs | 100 bytes, magic `frpd`; byte `0x1F = 01` (disk use enabled), so the agent should keep the volume mounted |
| SysInfo | `BoardHwName: iPod M25`, `pszSerialNumber: 8K729182V9R`, `ModelNumStr: MA450`, FireWire GUID `0x000A2709203608FA` |
| Library files | 61 regular files under `iPod_Control/Music` at the time of the count |
| Database shape test | `firmware/poc/tests/test-itunesdb.sh` -> `test-itunesdb: ok` (libgpod in a container parsed the writer's fresh database) |
| Host writer on a disposable copy | `tools/ipod-sync/ipod-sync /tmp/vpod-sync-proof ...` -> `added ... :iPod_Control:Music:F00:libgpod274507.mp3`, `library written: 149 tracks`; the copy's database then read `version 0x30` |
| Resume detector | `tools/sync-resume --check` on a writable test mount -> `SYNC_READY`, then `SYNC_WAITING`, then `SYNC_OBSERVED` after a changed database; on the real read-only mount -> `SYNC_BLOCKED mount-read-only` |

The disposable-copy result is **host-library-writer compatibility, not an
iTunes sync**. It also shows why the native writer exists: libgpod upgrades that
copy to database version `0x30`; the device's database stays `0x0d`. The copy
was under `/tmp`, never on `/dev/sdb3`.

### Host format path (new)

The Linux disk-mode responder now writes host READ/WRITE sectors directly to
the vPod backing device, but refuses writes inside the APM `Apple_MDFW` or MBR
type-0 firmware range. On disk-mode exit, `podium-usbd` runs
`podium-drive host-format-repair`, which accepts an in-place HFS+ volume,
restores `/data/podium/guest/firmware.bin` at sector 63, and keeps/repairs the
`Apple_MDFW` entry. It deliberately refuses an HFS+ volume starting at sector
64, where writing the firmware would overlap the media. Host tests pass:
`test-msc` (raw WRITE/READ plus firmware-range refusal) and `test-drive-path`
(APM preparation and post-erase repair). Deployed on the player:
`podium-msc` md5 `311b5f9d3ca30b97cb27d246ad0793fe`, `runner-y2` md5
`23b6b6e5d731316f768f814574ff461e` (guest running from
`/data/podium/guest/runner-y2`), `podium-usbd` md5
`07f0a361b5ceb3e2ae08153fdd77b308`, `podium-drive` md5
`a7f1353867b1b3621c694e5bc2fcad46`. The shared `firmware/runner/fwguard.h`
range check is also used by the guest IDE write-through path. A macOS 27.2
`diskutil eraseVolume HFS+ IPOD` on a raw APM image wrote a valid HFS+ header
at sector 1026 and left firmware bytes at 63 unchanged; `host-format-repair`
accepted it. That was an image, not the Y2 over USB. A live Mac Erase and a Windows
initialisation have not been run; the Mac must erase the **IPOD volume**, not
repartition the whole disk, until the guest-session broker exists. The guest
bridge now uses the same firmware range guard, but a format while the guest is
running can still race the guest's filesystem writes; stop the guest or set
`/data/podium/usb-linux-disk` for a format until that broker exists.

### What is not verified

- No Finder or iTunes host copied a track to the Y2.
- No host rewrote the device's `iTunesDB`; its sha256 is unchanged from the
  pre-sync read.
- No eject/replug cycle through a Mac, no Finder device-selection, no Music
  library sync, and no player-side playback of an iTunes-written track.
- The retail firmware's own database parser was not exercised this pass.

### Single blocking human action

Move the Y2's USB cable from the Linux host to the Mac and leave it attached.
Then open Finder, select the iPod in Locations, open its Music pane, choose the
library or playlist, and click Apply/Sync. The Mac must be the host because
Finder is the macOS 27 sync surface; Music alone has no sync command. Do not
erase the device if Finder offers to restore it before the existing library has
been backed up.

This is recorded in `comms/20261205T113900Z-sync-blocker-linux-to-mac.md` and is
the action the autonomous loop is waiting for.

## Resume rule and automatic detection

`tools/sync-resume` is read-only until the volume is both present and
read-write. It is called at the start of every `tools/council tick`, on the
machine that owns the device:

- absent: `SYNC_QUEUED device-absent`;
- present but no database mount: `SYNC_BLOCKED no-mount`;
- mounted read-only: `SYNC_BLOCKED mount-read-only` (the current Linux result);
- mounted read-write: records `db=<sha256> files=<n> bytes=<n>` and prints
  `SYNC_READY`; on a later tick, a changed database or file count prints
  `SYNC_OBSERVED` and appends the before/after line to
  `firmware/.cache/player-presence/sync-observed.log`.

`SYNC_OBSERVED` proves a host changed the database or file count; it is not by
itself proof of a completed Finder sync. The loop cannot click Finder's Sync
button; the human action above supplies that step. The detector does not mount,
unmount, open raw USB, restart a guest or take `/data/podium/LOCK`.

## Native database work

`tools/itunesdb-add-track.py` writes a track into the original version `0x0d`
database instead of letting libgpod upgrade it to `0x30`. The device copy now
re-opens as `version=13 tracks=148` after a clean read-only unmount/remount.
The retail firmware's own library UI/parser has still not been exercised on
this copy, so firmware-side enumeration is not claimed.

## Presence gate

`tools/player-presence` is read-only. It checks USB sysfs on Linux, `ioreg` on
macOS, and only `test -d /data/podium` over SSH for the player. It never mounts,
opens `/dev/bus/usb`, restarts a guest or touches `/data/podium/LOCK`.

```sh
tools/player-presence --local     # this host; exit 3 when absent
tools/player-presence --find      # local, then configured peers
tools/player-presence --find --queue  # also append the queued state
```

`tools/usb-matrix` runs this before `--physical` (local presence) or any
network/gadget pass (player reachable as a usbip client). A missing device
prints `QUEUED`, appends one line to `firmware/.cache/player-presence/queue.log`,
and exits 0; it does not retry in a loop. `tools/usb-matrix --dry-run` runs only
this gate. `tools/e2e-guest.sh` checks for `/data/podium` (or a reachable
`--host`) before taking the lock and queues without touching the guest when the
player is absent.

## Machines as last observed

- **linux**: Y2 enumerated as `05ac:1209 iPod` on bus 7, busid `7-1.1`; the
  HFS+ volume is mounted read-only at `/run/media/deck/IPOD`. No raw USB open,
  guest restart or lock claim was performed.
- **mac**: macOS 27.2 with Music and Finder; no iTunes app and no
  `/Volumes/IPOD`; no iPod in `ioreg`. `tools/mac-ipod-check` at 11:40:25Z
  reported `volume=absent`, `disk=none`, `ipod_driver=absent`, `usb=none none
  serial=none`, `itunesdb=absent`, exit 0. `com.apple.Music.sdef` has no sync
  or update command.
- **player**: the earlier handoff reported SSH reachable and `/data/podium/LOCK`
  free; it was not modified or restarted this pass.

## Configured peers and scheduler

`tools/peers` names exactly three lab correspondents: linux `deck@192.168.1.253`,
mac `ryan@192.168.1.217`, and player `root@192.168.1.229` (the Wi-Fi lease
measured on 2026-12-07). The Mac's
`com.vpod.council` launchd agent runs `tools/council tick --jitter` at load and
every 1800 seconds; the player's `/etc/crontabs/root` has one 30-minute council
entry. The Linux host has the same council tick; the sync detector runs there
before the task rotation.

## Retail Classic: where the boot is actually stopped (2026-12-10)

The firmware finds and registers its resource image and then refuses it in the
drive layer, before any read of the image: `0x82d71d8(1)` calls `0x82bcc4c` for
drive 1, gets 0, and returns error 4, so the open at `0x828dbc8` returns 16 and
`0x80bbad0` takes the shared failure path. The media volume uses index 0 and
passes the same code. The full register-level trace, the letter table and the
ruled-out causes are in
`docs/evidence/reprise-boot-20261210/host-20261210-lcd/README.md` and the handoff
log in `AGENTS.md`.

## Correction: the Classic image mount fails on content, not on a missing record
(2026-12-10, second pass)

`0x82bcc4c` returns 1 always (it is a counter), so the error-4 branch named in the
section above never runs. The mount reads one block through `0x82d84ac` and tests
its first byte for `0xE9`/`0xEB`; the media volume returns `0xEB` and is accepted,
while the resource image returns `0x00` and is refused. That block is zeros
because no ATA command is issued in the whole window around the mount and the
cache entry `0x82bcdf0` is always called with device 0, so the image device is
never passed down. Details and the next probe:
`docs/evidence/reprise-boot-20261210/host-drive-layer/README.md`.

### Follow-up: why the image's block read returns zeros

`0x82d84f8` shows drive 1 / LBA 0 / one block and `0x82bcc6c` returns 1, yet the
buffer's first byte is `0x00`. The block reader `0x835be00` is never sampled in
the image's window, so the read is answered in `0x82bcc6c`'s cache step. The
per-drive records at `0x08aee060` show drive 0 filled with `"IPOD"` at `+0x08`
and `0x80000003` at `+0x100`, and drive 1 empty at both. Details in
`docs/evidence/reprise-boot-20261210/host-drive-layer/README.md`.

### The drive-identity writer, measured (2026-12-10)

`VPOD_WATCH` with `VPOD_NO_DIRECT=1` (and `WATCH_WRITE` in `cpu.c`) both see guest
DRAM, so no new instrument was needed. The `"IPOD"` bytes in a drive record are
written by `0x082bb96c`, the byte-copy loop of `0x82bb960` reached from `0x82d8518`
— the identity is copied from the device's read buffer. That copy runs at the
image mount too, into a heap record (`0x0beddea1`), so the earlier "empty static
record" reading was of the wrong object and is withdrawn. The image's buffer holds
real data (`0x41615252`). Details:
`docs/evidence/reprise-boot-20261210/host-write-watch/README.md`.

### Descriptor bytes measured, and the image device named as the gap (2026-12-10)

New `VPOD_MEM_AT` prints memory at a register-held address at a gated pc. In one
run: the media volume's read buffer holds its FAT32 boot sector and its descriptor
carries the signature, BPB fields and `IPOD` label; the rsrc image's buffer is
already zeros when copied, its descriptor is zero, and the read returned 1. The
block reader `0x835be00(1, 0, buffer, 1)` is entered and no ATA command follows,
so the image's device answers from an empty cache page — it has no backing store.
Prior "block reader never entered" claim withdrawn (sample hit cap). Details:
`docs/evidence/reprise-boot-20261210/host-descriptor-bytes/README.md`.

### Fill, clear, copy: ordered (2026-12-10)

The watch log now prints the instruction count. In one run the image's read buffer
is filled at insns 43.1/45.8/47.3 M, cleared by the read path at 55,082,253, and
the descriptor copy at 55,082,377 reads the cleared page, so the 92-byte descriptor
is zero and `0x82d72a0` rejects it. The image's block read clears and never fills;
the media volume's read returns its boot sector. Details:
`docs/evidence/reprise-boot-20261210/host-fill-order/README.md`.

### Device number is an integer; two readings withdrawn (2026-12-10)

`0x835be00` receives `r0 = 1` as a number, not a pointer. Drive 0's `+0x100`
(`0x80000003` at 51 M) is transient state at 56 M, and `0x08b0f3c0` is a header
whose `+0x18` is the read buffer, not a device record — both earlier readings are
withdrawn. What stands: the image's read is entered, issues no ATA command, and
leaves the buffer cleared, so the descriptor is zero and rejected. Details:
`docs/evidence/reprise-boot-20261210/host-device-table/README.md`.

### A frame from the guest, and the harness file that is not here (2026-12-10)

`./tools/test-classic-ui` PASSes on this host with no manual post-processing: the
production machine boots the tracked retail body, builds its own disk, and reads
**1 frame at 834,632,615 instructions with 339 sampled and 406 exact colours**
(836,566,229 / 339 / 406 on a second run). The run stops at the first frame, so
the evidence point is pace-independent. Frame and capture JSON:
`docs/evidence/reprise-boot-20261210/production-frame/`.

The block-read chain is now read out of `dis.txt`: `0x82d84ac` clears `0x5c`
bytes, asks `0x82bcc6c` for a page, and `0x82bcc6c` -> `0x835be00` ->
`0x82bcdf0` -> `0x82bb8ac`, whose cache-miss path `0x8387548` returns 0 without a
device read, so the page keeps its zeros.

**Named gap:** `firmware/runner/classic.c` and `tools/test-vpod-classic.sh` are
not in this workspace and never were in git (`git ls-files firmware/runner` shows
only `usb_classic.c`/`.h`), and `VPOD_REGS_AT` exists only in prose. The
`VPOD_MEM_AT`/`VPOD_WATCH` call-site dump therefore cannot be built here. Also
corrected: `cc ... | head; echo $?` reported `head`'s status, so an earlier
"build=0" this session was not a build.
**Correction:** `firmware/runner/classic.c` and `tools/test-vpod-classic.sh` arrived
in the working tree from a parallel session at 23:20 the same evening, after the
check above; the gap is closed and the instruments can be extended here.

**Update (2026-12-10, later):** both files were then deleted. The production
machine is `firmware/runner/s5l8702.c`, the live UI gate is
`tools/test-classic-ui`, and nothing in this tree builds `vpod-classic`. The
paragraph above is the record of that session, not a current instruction.

### Every DMA transfer, printed from the storage layer (2026-12-10)

New opt-in instrument `VPOD_STORE_DUMP=1` in `firmware/runner/s5l8702.c` prints
each DMA transfer with LBA, sector count, buffer and the first eight bytes before
and after. One run gives 902 lines. **The retail guest does read real image
data**: LBA 187488 returns `eb 58 90 "mkfs.fat"` (the FAT32 boot sector), LBA 504
returns `7b 7b 7e 7e` (the firmware partition), and the walk continues at 560,
568, 576, 600, 648, 672, 888, 920, 928 and 1056.

**Overturned:** "the image device returns an unfilled page and issues no device
read" describes the duplicate model that peer commit `e007cfb` removed, not the
retail firmware on the production machine. It is withdrawn for this machine.
Also measured: `VPOD_ATA_TRACE` prints nothing while `ata=451/0` counts DMA
transfers, so this guest never uses the PIO path.

Still refused: `lba 0` is read twice and returns zeros, before and after. The run
ends at its instruction budget, before the application stage. Details:
`docs/evidence/reprise-boot-20261210/store-dump/README.md`.
The `--selftest` error is cleared: this runner takes no flags (`usage: <osos.bin>
[disk.img]` in `main.c`), so the string was loaded as an image. The check is
`tools/test-classic-ui`; a default run prints 0 `store` lines.

### One command keeps the store dump, and LBA 0 is explained (2026-12-10)

`tools/test-classic-ui` now copies its runner log when `CLASSIC_UI_RUN_LOG` names a
path, so
`VPOD_STORE_DUMP=1 CLASSIC_UI_RUN_LOG=docs/evidence/reprise-boot-20261210/store-dump/run.log ./tools/test-classic-ui`
is the whole procedure: one run, 73,309-byte log with 902 `store` lines, frame at
837,437,741 instructions, 406 exact colours, PASS. Default runs write nothing.

**Named cause of the zeros at LBA 0:** the instrument printed eight bytes, and a
sector whose boot code was never written starts with eight zeros. The dump now also
prints the partition entry at 0x1BE and the signature at 0x1FE:
`lba 0 after 00 00 ... pt 80 00 00 00 sig 55 aa`. The disk builder writes exactly
that (`mbr[446:462]`, `mbr[510:512]`). **Overturns** the previous note that a zero
sector 0 "is not what a real drive returns": it is, and the fault was the window.
The walk also reaches 37488, 67672, 86976, 98312, 110960 and 187488, all with real
bytes.

### The boot panic: DFAR/DFSR were never written (2026-12-10)

The panel photograph (`docs/evidence/reprise-panic-20261210/`) shows
`OS PANIC / DATA ABORT`, `PC 0817B444`, `EXLR 0817B44C`, `DFAR 00000000`,
`DFSR 00000000`, `R1 00000000`. `dis.txt` gives `817b444: ldr r1,[r1,#40]`, so the
faulting address is `0x28` and `EXLR = PC+8` confirms the abort entry.

**Named cause:** `cp15_fsr`/`cp15_far` in `s5l8702.c` are exposed to `MRC` and
written nowhere, so the guest reads the zeroes it was initialised with and the
faulting address is lost. **Fix:** `note_unmapped()` now writes
`cp15_far[0] = addr` and `cp15_fsr[0] = 0x805` (write) / `0x5` (read) -
"translation fault, section" with WnR. `tools/test-classic-ui` still PASSes
(837,761,397 instructions, 406 exact colours). **Not exercised on this host:** the
run takes zero unmapped accesses and does not reproduce the panic; the deployed
runner is a different build, so the new `DFAR` needs a deploy or a deliberate null
dereference to be seen.

### The fault state is stored, the CP15 readback is still zero (2026-12-10)

`note_unmapped()` now prints what it stores, and the unit-test binary shows
`s5l8702: fault state DFAR 0x3f000000 DFSR 0x00000005 (read)` - the fault address
and status are correct. The same values read back through the guest's `MRC` path
are still zero, with no `unhandled CP15` line, so the handler's read tail is the
open defect (the encodings are settled: `0xEE060F10` is `c6,c0` into r0,
`0xEE106F10` is `c0,c0` into r6). The abort test prints every value and fails on
the readback, so it cannot pass silently. `s5l8702.c` hunks stay unstaged because
the file carries another session's VPOD_USB_HOST work; the test file and these
documents are committed.

### The abort path is proven, page 0 is faithful, the guest boots (2026-12-10)

Commit `362fdc8`. The ARM926 fault state round-trips through the guest's own
`MRC` path, printed rather than assumed:

```
s5l8702: refusal 3f000000; MRC(DFSR) ee150f00 -> r0=00000005
s5l8702: MRC(DFAR) ee160f00 -> r0=3f000000; DFSR 0x805 for a refused write
```

The earlier zeros were a wrong nibble in the check (`0xEE106F10` is c0,c0 into
r6), not the handler. A repeated fault also used to keep the old DFAR/DFSR, so
the store now precedes the log dedup.

Boot, in the panic photograph's memory size (64 MiB, heap 54,292,448):
first frame at 834,696,715 instructions, 406 exact colours, PASS, and
`note_unmapped()` printed nothing - no access was refused in the whole run, so
the guest never took an abort and reached its own UI. The default 96 MiB gate
(PASS, 834,422,579 instructions) also passes. What is not proven: that
`0x0817b444` itself was executed; the gate has no per-PC trace.

Page 0 stays served: it is IRAM (real at `0x22000000`, `s5l8702.h:27`; the model
documents it at `docs/CLASSIC-6G.md:65`), and the panic's fault is
`DFAR 0xea00002a` with `R1 0xea000002`, a code word used as a pointer - not a
read of `0x28`. The mis-patch that put it there is closed with a guard: the slot
now carries a valid pointer, and a run that reaches the site with a branch in the
slot fails there instead of faulting later (see "The mis-patch is closed with a
guard" below).

`firmware/poc/tests/test-s5l8702.c` passes its abort checks and then stops in the
click-wheel section, red at `HEAD` too: the harness advanced a fake clock while
the model times the press guard on `CLOCK_MONOTONIC` (fixed), the scroll
assertions assume `WHEEL_PACKET=1` while the default is 2 (pinned), and the lift
expectation still disagrees with the current queue/lift semantics, which are the
other session's.

### Closed: the unit test is green, 0x0817b444 is fetched and passed (2026-12-10)

Commit `6bc7813`. `firmware/poc/tests/test-s5l8702.c` exits 0 and prints what it
observed: DFAR `3f000000` through `MRC 0xEE160F00` with DFSR `0x5` (read) and
`0x805` (write), scroll positions 2/4/6/8 and lift pos 8 touch 0, OOCSTAT `0xe5`.
Its three red sections were the test's stale contract (wire shape, direct map per
build, cable-present OOCSTAT), each corrected against the model's documented
behaviour; no assertion was loosened or removed.

The boot now reports the fetch itself, not an inference: with
`VPOD_PC_HIT=0x0817b444`, `interp.c` prints
`pc hit: 0817b444 fetched, r0=097150c0 r1=0898baec …` and
`pc hit: continued at 0817b448`, then the first frame at 834,462,099
instructions and `test-classic-ui: PASS`. `R1` there is a real pointer, so the
load read a structure instead of a code word.

The patch data that put `0xea000002` where a pointer belongs is not in this tree,
and the site is now guarded rather than trusted: `s5l8702_panic_site_check()`
fails a run that reaches `0x0817b444` with a branch encoding in the slot (see
"The mis-patch is closed with a guard" below).

### The pointer slot is valid in this build, measured at the fetch (2026-12-11)

Commit `6bc7813`'s probe now also prints the fetched instruction and the two
fetches after it. `VPOD_PC_HIT=0x0817b444 ./tools/test-classic-ui` prints:

```
pc hit: 0817b444 fetched insn=e5911028, r0=097150c0 r1=0898baec … lr=0826bf5c
pc hit: continued at 0817b448 · then at 0829149c · then at 082914a0
cpu: first frame presented at 834713184 instructions → test-classic-ui: PASS
```

`R1` is `0x0898baec`, the value held at the slot `0x097150c0`; the load is served,
the call goes to `0x0829149c`, and `note_unmapped()` prints nothing, so the run
takes zero data aborts. Nothing in this tree writes `0xea000002` into guest
memory (the patchers plant `0xe51ff004` or a UDF trap), and neither guest file
pairs `0x0817b444` with that word. The mis-patch is therefore closed with a
guard, not left open: the one path still unexplained is a guest writing that slot
itself, and the guard turns it into a hard failure at the site.

### The mis-patch is closed with a guard (2026-12-11)

`s5l8702_panic_site_check()` (in `s5l8702.c`, applied by the fetch probe at
`S5L_PANIC_SITE_PC`) requires the site word to be `ldr r1,[r1,#40]` and the slot
to hold a DRAM address in the machine's range. A run that reaches the site with
a branch encoding such as `0xea000002` exits 1 with the reason, so the
photographed abort cannot pass unnoticed again. Measured: the unit test prints
`guard site=e5911028 slot=0898baec -> pass` and four failing verdicts for
`ea000002`, `eb000002`, `e1a0000d` and `0x28`, then `s5l8702 unit tests: PASS`
(exit 0); the boot run prints `guard passed (site word e5911028, slot 0898baec)`
and the first frame at `834817575` instructions. The guard also covers the one
path still unexplained - a guest writing the slot itself.

The contract holds on the committed tree, not only in a working directory: a
clean export of `53964cf` (`git archive` into an empty directory, no uncommitted
change applied) runs `sh firmware/poc/tests/test-s5l8702.sh` to exit 0 with the
five verdicts above and `s5l8702 unit tests: PASS`, and
`VPOD_PC_HIT=0x0817b444 ./tools/test-classic-ui` to exit 0 with
`pc hit: guard passed (site word e5911028, slot 0898baec)` followed by
`cpu: first frame presented at 834894444 instructions` and `test-classic-ui:
PASS`, with no `fault state` line. The order is part of the contract: the
guard-passed line is printed before the frame-presentation line, so the check
runs at the site and the run continues to a frame only after it passes. The assertion at `test-s5l8702.c:112` that
made a clean export red was not relaxed: it now reads DFSR (c5) then DFAR (c6)
with op1=1 and requires DFAR to equal the refused address exactly, which is
stricter than the version that accepted a zero.

The first-frame instruction count varies between runs on the same tree
(`834391231`, `834817575`, `838926346` measured), so the check is that the line
appears, not the number in it.

### Correction: the task called USBPowerSense was AudioOutStateTask (2026-12-11)

The guest's task table (twenty entries of `0x14` bytes at `0x08a7dab8`, read
from a 60 M run's own DRAM dump) puts `AudioOutStateTask` at entry `0x08389a04`
and `USBPowerSense` at entry `0x0838a4e4`, id `0x0d`. Every earlier pass that
sampled `0x08389a04` as the power task was reading the audio task. Measured:
`VPOD_SAMPLE=0x080cccd4` shows the event-4 post with `lr 08389a60`, inside the
audio task; `VPOD_COUNT_PC=0x0838a4e4` gives one entry with `r0 = 0x0d`, and
`VPOD_EVENT_TRACE=0x0802cfc0:0x0802cfa8` shows `W id 0x00 from 0x0838a504` with
no signal for it at the traced signal pc in 60 M (bounded by that instrument). The USB gate is event 0, not the audio task's event 4. Full
table and disassembly in `docs/RETAIL-CABLE-PATH.md`.

### The USB power task waits on a semaphore nothing posts (2026-12-11)

Event 0 is signalled constantly in this boot (`VPOD_EVENT_TRACE=0x220043e0:0x22003d64`
shows `S id 0x00` from nine callers, including `0x22002dc8` x194 and `0x0807c5f4`
x19240), so the earlier "no signal for event 0" was an instrument artifact. The
USB power task waits on the object at `0x089d351c` instead: its stub reaches the
wait (`sample pc 0x0838a500 insn 4900083 r0 00000000 r1 089d351c`), never returns
(`entries at pc 0x0838a504 after 0: 0`), and a write watch over 40 M shows only
the region-init copy and the task's own store. The six image sites that reference
the object are `0x08087aa0`, `0x080a7c9c`, `0x080aad6c`, `0x080becd4`,
`0x080c8490`, `0x0839548c`; five never run and `0x0839548c` runs once at about
34.8 M, calling `0x08258708` with the object, and the wait still never returns.
The retail USB driver therefore still does not start, no host enumeration or
mount is claimed, and the next experiment is a watch over the whole object plus a
sample of the kernel wait at `0x220043e0`.

### The USB power task suspends itself and is never resumed (2026-12-11)

The thunk table at `0x0802cfa8` is `ldr pc,[pc,#-4]`, so each entry's target is
the word after the instruction; the earlier map was off by one. `USBPowerSense`'s
`bl 0x0802cfc0` at `0x0838a500` is therefore RTXC op 0x19 (25), not a wait on
`0x089d351c`, and the signal's event id is r1, not r0. With the id read from r1
the signals in 60 M are events 1, 2, 0x0a, 0x28, 0x32, 0x3c, 0x64, 0xe7d and
0xffa; no site signals event 0. `VPOD_SYSCALL_TRACE=1` shows the task's own
sequence: two op-0x0d calls, then `syscall op 0x19 a0 0x00000000 a1 0x333333c8
sp 0x08a7a608 at insn 4900083`, then a switch away at insn 4900159. The handler
at `0x22001b18` sets the task's state to `0xc01` and links its control block into
the list at `[0x22008af4+16]`. A watch over the block at `0x08a2ce78` shows its
saved sp written for the last time at insn 4,900,688 and never again, and
`0x0838a504` is entered 0 times. The retail USB driver still does not start, no
host enumeration or mount is claimed, and the next experiment is the RTXC resume
handler and its callers.

### The resume has one call site in the image, and it never runs (2026-12-11)

The op table is read from the image rather than guessed: with the dispatcher's
`addls pc, pc, r12, lsl #2` at `0x2200065c`, op N is the entry at
`0x22000664 + 4 N`. So **op 0x19 is `0x220008ec`** (which ORs bit 0 into the
current task's state word and unlinks its block - the suspend) and **op 0x1a is
`0x22000938`** (which clears bit 0 and links the block back through `0x22001a44`
- the resume). The `0x22001b18` named in the previous section is op 0x18, not the
suspend.

The resume wrapper `0x22004158` is reached by one thunk, `0x0802d3b8`, and that
thunk has **one** `bl` in DRAM and both IRAM halves, at `0x0838a8d4`. The
ready-queue link has one `bl` at `0x22000964`, inside the resume handler, and no
instruction in either IRAM half clears bit 0 into a block+28 store. There is
therefore no second way to free a suspended task.

That one site is a case in the message handler at `0x0838a730`, entered only from
`0x082b6510` in the dispatcher at `0x082b64ac`, which receives a 0x28-byte
message (`bl 0x082cd140`) and switches on its first byte; the case taken is
command `0x24`. The bytes beside it are ASCII command codes and the string
`\n** RTXC bug - `, so the resume is a kernel console command.

**Measured**, same invocation as above:

```
entries at pc 0x0802cfc0 after 0: 2      (self-check: the two suspends)
entries at pc 0x0838a8d4 after 0: 0      (200 M)
entries at pc 0x082b6510 after 0: 0      (60 M)
entries at pc 0x082cd140 after 0: 0      (60 M)
VPOD_SAMPLE=0x0838a8cc,0x0838a730,0x082cd140@0 -> no line in 60 M
```

So the task's park is released by one instruction, that instruction is behind a
message, and the kernel's message receive is never called in this boot. The
dependency is a software message that nothing sends, so no device register the
model could raise makes it true; posting the message from the harness would be
hand-set guest state and is not done. Nothing about enumeration or mount is
claimed. The one remaining experiment is the producer of that message - who
writes a 0x28-byte message whose first byte is `0x24` into the queue behind
`0x22008af8`, and what device condition it acts on.

### The producer is the debug console, and no task can replace it (2026-12-11)

The "message" above is a **line typed at the firmware's own console**, and the
`0x24` is the ASCII letter `$`, not an opcode. The earlier reading came from a
hand-written decoder that mis-decoded several encodings; every address in this
section is read from `llvm-objdump -d --arch-name=arm --triple=armv7-none-eabi`
over a minimal ELF wrapper of the dump at its real address.

`0x082b64ac` loads `r4 = 0x22008af8`, then loops at `0x082b64b8`: `bl 0x082cd140`
reads one line of text (`r0 = sp+4`, `r1 = 40`) after pushing a prompt through the
`udf #0x6005` trap, and `0x082b64d0 ldrb r0,[sp+4]` binary-searches the first
character - `!` `#` `$` `C` `G` `H` `K` `M`-`U` `X`. `$` (`0x24`) calls
`0x0838a730`, a second-level interpreter on the same line: `H`/`h` prints about
twenty help strings, `S` goes to `0x0838a8b0` (parse a task id, then
`blne 0x0802cfc0`, op 0x19), and `R`/`r` goes to `0x0838a8cc` (parse a task id,
then `blne 0x22004158`, op 0x1a). It is a debugger: park a task and resume a task.

**Exhaustive inside the loaded image.** Both IRAM halves disassemble to 9,475
instructions; 47 stores to a task state word (`#0x1c`), of which only
`0x22000954 bics r1,r1,#1` / `0x22000958 str r1,[r0,#0x1c]` in op 0x1a clears
bit 0. The ready-queue push `0x22001a44 str r0,[r7,#8]` is referenced once in all
of IRAM, by `b 0x22001a44` at `0x22000964`, inside op 0x1a. Across DRAM
`0x08000000..0x0C000000` and both IRAM halves the resume wrapper `0x22004158` is
one literal and one thunk target (`0x0802d3b8`), whose only `bl` is `0x0838a8d4`.
No task and no interrupt handler in the image can re-queue a suspended task.

**Measured.**

```
entries at pc 0x082cd140 after 0: 0     (console read, 60 M)
entries at pc 0x082b6510 after 0: 0     ('$' case, 60 M)
entries at pc 0x0838a8d4 after 0: 0     (resume, 200 M)
VPOD_SAMPLE=0x0838a8cc,0x0838a730@0 -> no line in 60 M
entries at pc 0x0802cfc0 after 0: 2     (self-check: the two suspends)
```

**No alternate USB enable task is missing.** All six task entries of the module
start, sampled in one 60 M run: `0x0838a47c` at 4,902,401 (id `0x11`),
`0x08060b60` USBRoleManager at 4,903,021 (`0x13`), `0x0838a328` at 5,030,631
(`0x14`), `0x0838a2cc` at 5,161,228 (`0x18`), `0x0838a1ac` at 5,164,808 (`0x19`),
`0x0838a3e4` at 5,165,127 (`0x1a`). The role manager starts 2,938 instructions
after the power task parks.

So this park is the task's designed end state and is not the USB gate. Nothing
the model can raise resumes it: the unlock is typed at a debugger.

### The boot's USB gate is the role manager's first wait (2026-12-11)

`0x08060b60` (USBRoleManager) ends its init with `mov r0,#60; bl 0x0802cfd0`, the
op-1 wait wrapper `0x22004388`, so it waits on **event 60 with no timeout**.

```
sample pc 0x08060bb4 insn 4913462 r0 0000003c r1 00000000 r2 08a2cfa4 lr 2200434c
VPOD_SAMPLE=0x08060bb8,0x08060bd4,0x08060be4,0x08060c00,0x08060bf0,0x08060c18@0
  -> no line in 60 M
```

`0x08060bb8` is the instruction after that wait. It is never reached, so the role
manager never runs its post-wait path or its polling loop, and the OTG window
stays at 0 accesses for a reason one wait away.

`VPOD_EVENT_TRACE` now records the task a call is for as well as its id - op 0x14
takes the target in r0 and 0 means "the caller", so a non-zero value is a real
task id, while a wait always carries the waiter's own id from its control block
at +0x20. One 60 M run, with the targets measured:

```
event W id 0x3c task 0x13 from 0x08060bb8 x1    (the role manager, insn 4,913,462)
event S id 0x3c task 0x00 from 0x0838a4a8 x1    (the only signal, insn 7,290,096)
```

**The waiter is task 0x13** - the role manager's own kernel id - and the
end-of-run dump has `slot 60 (0x3c) = 0x00000013` in the event table at
`0x08a2c760`, so it is armed and still blocked. **The only signal of that id
targets 0x00**, "the caller itself", so it sets bit 2 of its own control block
and never touches 0x13. It is not a race (7,290,096 is 2.38 M instructions after
the wait arms), it cannot be a different event slot (op 0x14 never writes the
event table), and the slot is sticky rather than level (it still holds 0x13).

The cross-task release does exist in the handler: with a target other than 0 it
unlinks that task, clears bit 2 and pushes it back on the ready list at
`0x22000e48`-`0x22000e5c`. **Nothing calls it that way.** The signal thunk
`0x0802cfb0` has 21 `bl` sites in DRAM and every one sets `r0 = 0` first; in the
run every signal id - 0x01, 0x0a, 0x32, 0x3c, 0x64, 0x7d0 - carries `task 0x00`,
and the count of signals targeting 0x13 is **0**.

So the USB investigation closes as a measured negative: only
`signal(task 0x13, event 0x3c)` would move the role manager, no such call exists
in DRAM or either IRAM half, and typing it in from the harness would be hand-set
guest state. The mount/read check is **not** added, no enumeration or mount is
claimed, and no guest state is set from the harness. The next open item is the
frame content pipeline.
### The four remaining channels, each measured (2026-12-11)

The signal-thunk sweep covered callers of `0x0802cfb0` only. A channel that does
not go through it could still set slot 60, so all four were measured in one 60 M
run plus static sweeps of DRAM and both IRAM halves.

**Channel A - a direct write to the slot.** No word in any of the three images
holds `0x08a2c850` (slot 60); the only literals are the table base `0x08a2c760`,
at seven pool words. Nine code sites load that base: DRAM `0x082b5e60`,
`0x082b6724`, `0x082b6dfc`, `0x082dd38c`, `0x082dd4d0`, `0x082dd548`,
`0x0838cfe0`; IRAM `0x22000640`, `0x22003ec0`. **Four of them are id-indexed
writers, which the previous pass did not cover**:

| site | instruction | what it writes |
|---|---|---|
| `0x082dd398` | `str r2, [r3, r1, lsl #2]`, `r3` = base | post: `r2 = 0xffffffff` |
| `0x082dd4f4` | `str r10, [r0]`, `r0` = base + id*4 | arm: a task id |
| `0x082dd564` | `strne r10, [r1]`, `r1` = base + id*4 | arm, conditional |
| `0x0838cff0` | `streq r1, [r2, r0, lsl #2]` | conditional indexed store |

Two of those execute, sampled with their operands: `0x082dd398` with `r1` =
0x3d, 0x07, 0x60 and `r2 = -1`; `0x082dd4f4` with `r0` = `0x08a2c77c` (slot 7),
`0x08a2c878` (slot 70), `0x08a2c778` (slot 6).

The exhaustive check is the bus watch. `VPOD_NO_DIRECT=1
VPOD_WATCH=0x08a2c850,0x08a2c760,0x08a2c764` sees every access, prints every hit
and a per-address count, and over 60 M instructions slot 60 has **four**:

```
wr pc 0x22000294 -> 0x00000000 at insn 2,009,466    zero fill
wr pc 0x0835f848 -> 0xffffffff at insn 2,154,422    per-slot init
rd pc 0x220007a8 -> 0xffffffff at insn 4,914,336
wr pc 0x220007fc -> 0x00000013 at insn 4,914,336    the wait arming
```

Counts were 4 / 1 / 2 hits, so no cap was reached and that is the whole run.
After the wait arms, nothing writes the slot: no post, no or-write, no
increment. A post of 0x3c would have shown as `wr -> 0xffffffff`.

**Channel B - the interrupt path.** `CP15 SCTLR 0x00001005 TTB 0x2200c000` (MMU
on). First-level descriptor 0 is `0x22000c12` - a **section to `0x22000000`** -
so vaddr `0x0` is IRAM0, and that is where the live vector table sits:

| vaddr | physical | vector |
|---|---|---|
| `0x00` | `0x22000000` | `b 0x22000010` |
| `0x04` | `0x22000004` | `b 0x22003428` |
| `0x08` | `0x22000008` | `b 0x22003430` |
| `0x0c` | `0x2200000c` | `b 0x22003438` |
| `0x10` | `0x22000010` | `b 0x22003440` |
| `0x14` | `0x22000014` | `b 0x22003448` |
| **`0x18`** | **`0x22000018`** | **`b 0x22003080`** (IRQ) |
| `0x1c` | `0x2200001c` | `b 0x22003450` |

The page is live, not a copy: `VPOD_SAMPLE=0x00000018` hits, 407 samples, each
one with `lr` inside the interrupted code. The IRQ handler `0x22003080` saves
`lr`/`spsr`, switches to SVC, pushes, and calls the C dispatcher `0x22008150`,
which calls `0x22004d9c` and `0x22004e1c` and tail-jumps `0x22001d10`. The other
seven vectors are `ldr pc, [pc, #-4]` thunks to stored pointers. **The watch in
channel A covers this whole path**: every handler that ran is inside its window,
and none of them wrote slot 60; the post and arm services an ISR would call are
the two sampled above, and they used ids 0x07, 0x3d, 0x60, 0x04, 0x21 - never
0x3c.

**Channel C - the emulated USB controller.** The OTG core drives **VIC0 source
19** (`IRQ_USB_FUNC`), raised by `dwc2_irq_sync` while `GINTSTS & GINTMSK` is
non-zero and re-evaluated only after a guest access to the DWC2 window. Both
registers are guest-programmed. Measured: `usb window accesses 0` in 60 M, `usb
host 0 requests, 0 descriptor bytes`, and the interrupts actually taken are
VIC0 lines **3, 8, 16, 21, 23, 29** - line 19 never appears, in the line counts
or in any window of the histogram. So the emulated hardware cannot assert a
legitimate condition on its own: the line is a function of registers only the
guest writes, and the guest writes none. The cable/OTG-ID and PHY state would
have to be armed by the role manager, which is behind the wait.

**Channel D - other waits, and code outside the image.** The wrapper trace shows
the role manager (task 0x13) makes **one** wait, id 0x3c. Every other task has
its own single id - 0x07, 0x08, 0x50, 0x55, 0x5a, 0x5b, 0x5d, 0x5e, 0x5f, 0x61,
0x62, 0x63 and so on - and none of those ids is 0x3c or would release 0x13. Disk
extensions never load (`find_image` returns 0), so no second-stage signaller
exists from disk. The 86,596-byte CFW payload placed at `0x08b3c000` does run
(1,802 pc samples) and is inside the same bus watch; it never wrote the slot.

**Verdict: final.** No direct store, no reachable interrupt family and no
emulated device condition sets slot 60 for task 0x13. **Only harness-typed guest
state would move the role manager**, and none is written. The mount/read check
was **not** added and no enumeration, mount or read is claimed. The next open
item remains the frame content pipeline.
