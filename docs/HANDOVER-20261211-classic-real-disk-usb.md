# Handover, 2026-12-11 evening: Classic 6G on the real vPod partition, and its USB disk

Read this before touching the player. It covers the evening's Classic work
(about 16:30 to 19:20 GMT, Freebuff session) and the Claude session that took
over at 19:23 GMT. Facts are marked **measured** (read off the player or the
Mac, with the command) or **inferred**.

## 1. Goal

The Classic 6G guest (RepriseOS, later Rockbox 6G) boots from the **real
103.6 GB vPod partition** (`/dev/mmcblk1p2`) through a 4 KiB-block view, and the
guest's **own** USB mass-storage stack serves that disk to a computer: the
computer mounts it, sees GB-scale capacity and the existing FAT32 library, and a
file copied either way reads back byte-identical. The library is the owner's
only copy: no reformat, no fsck repair, hashes of untouched files equal before
and after.

Out of scope for now: the display upscaling comparison (nearest, sharp-bilinear,
Lanczos2). Do not start it in this workstream.

## 2. State at 19:40 GMT (measured)

- **Lock, and who has the player now:** this session held
  `claude-mac classic-real-disk 1797017606` (taken over from
  `buffy classic-real-disk 1797016233`, the same workstream). At **19:37:55 GMT**
  another session (Claude Desktop) wrote `claude-mac classic-usb-scsi 1797017875`
  over it, restarted `podium-usbd` and started RepriseOS on the **shim**
  (`/media/sd/.vpod/classic-disk.img`). This session stopped all device work at
  that point. Everything below about pids and the running guest describes the
  player **before** that restart.
- **Login:** `ssh y2pod` (Wi-Fi `192.168.1.248`, key `~/.ssh/y2_ed25519`,
  user root). No password is needed; do not use the expect/askpass helpers.
- **Guest running:** `podium-emulator` pid 2246 and runner pid 2314, started
  19:18 with `PODIUM_DISK_IMAGE=/data/podium/classic-view/classic-view.img`,
  `DISK_EXTENTS=/data/podium/classic-view/classic.extents`,
  `PODIUM_DISK_BYTES=103594065920`, `PODIUM_DISK_VIEW=1`, `DISK_WRITE=1`. The
  panel shows the guest's own **"Connected / Eject before disconnecting"**
  screen. `ata=1021/0`: 1021 DMA reads and **zero writes**, and all four view
  files still match their originals.
- **Mac:** the guest enumerates as `05ac:1261`, serial `000A2709203608FA`
  (`ioreg -p IOUSB -w0`). macOS built the SCSI unit nub from a good INQUIRY
  (`Vendor Identification = Apple`, `Product Identification = iPod`), but **no
  block-storage driver attached**, so there is no `/dev/disk` and nothing in
  Finder. The device stayed "busy" for 90.6 s and then macOS gave up.
  `system_profiler SPUSBDataType` prints nothing on this macOS; use `ioreg`.
- **Bridge log** (`/data/podium/logs/usb-bridge.log`): enumeration, SET_CONFIGURATION 1,
  GET_MAX_LUN, then **330 × `SCSI CSW status 1, residue 0`** at about 4 per
  second from 19:18:56 to 19:20:26, and nothing after.
- **The real iPod** (`JOHNJ'S IPO`, serial `000A2700137F2820`, also `05ac:1261`)
  was unplugged by the owner at about 19:25 to rule out enumeration clashes.
  Never write to it.

## 3. Corrections to what the evening session believed

1. **Wrong deploy path.** The view-capable runner `02987335535d19ec58077751705e80c3`
   was copied to `/data/podium/runner-y2`. The front end runs
   **`/data/podium/guest/runner-y2`**, which is still `d12b81bb66806633617f567a820df18f`
   (deployed 18:32). `ls -l /proc/<runner pid>/exe` proves it. Every conclusion
   drawn from the 19:18 run is about `d12b81bb`, not the new build.
2. **"The guest never arms its OUT endpoint" is not established.** `d12b81bb`
   carries none of the OUT-arm, host-OUT or per-endpoint CBW log lines (checked
   with `grep -c` on the binary), so their absence from the log means nothing. The
   Mac holding the INQUIRY strings shows that at least one command block reached
   the guest and was answered. The failing commands are the ones **after**
   INQUIRY. Four failures a second for 90 s looks like macOS polling TEST UNIT
   READY on a unit that says "not ready" (**inferred**, not yet read off the wire).
3. **The 19:18 guest saw an 8-sector disk.** ATA IDENTIFY reports
   `mach_disk_sectors()` (`s5l8702.c`, `ata_identify_fill`). `d12b81bb` has no
   `PODIUM_DISK_BYTES` override, so the capacity was the 4 KiB base file. That run
   is not a test of the view. (The earlier shim-image runs also returned CSW
   status 1, and their capacity was right, so capacity is not the whole cause.)
4. **The view shrinks the volume.** `classic-bpb.bin` is the real first 4 KiB of
   the volume with only the FAT32 total-sector field changed, from `202,299,363`
   to `202,145,112`: 154,251 sectors (79 MB) are cut from the end so the view fits
   inside the card partition's own size. That is not needed. The view can be
   79 MB larger than the partition, because it is virtual. A shrunk BPB also
   risks a host fsck "repairing" any cluster chain that reaches the cut tail,
   which would write the real FAT. **Replace it** with a full-size view (section 5).
5. **`usb_classic.c` was taught to serve `/dev/mmcblk1p2` itself**
   (`PODIUM_REAL_DISK`, about 120 uncommitted lines). That is the model's own
   built-in MSC answering for the guest, which bypasses the guest's stack. The
   owner ruled that out ("fix the guest-side path rather than papering over
   it"). Revert it before committing; it never runs while the guest drives the
   core, which it does here.

### What earlier work already established about this refusal

Two shapes of "INQUIRY works, the disk does not" are documented, both from the
host-side harness driving the guest's own MSC:

- **A drive the model reports as empty** (`docs/RETAIL-CABLE-PATH.md`, "The
  status-1 refusal" and "Resolved"): IDENTIFY gave zero sectors, the guest's
  block read is bounded by the drive size (`0x808102c`/`0x808103c` in that
  image), every read was refused before an ATA command, the per-LUN ready byte
  stayed set, and **every medium command got a status-1 CSW with no data stage**
  while INQUIRY passed. That is exactly the 19:18 symptom, and the 19:18 runner
  reported an 8-sector drive (section 3.3).
- **A 4 KiB-block disk** (`docs/CLASSIC-6G.md`, "The bulk READ(10) result"):
  on `classic-disk.img` the guest declared 4096-byte blocks in READ CAPACITY,
  read the block from the drive (8 ATA sectors) and then **armed no IN data
  stage**; on the 512-byte harness image the same path returned block 0
  byte-identical. That was measured with Rockbox 6G, not RepriseOS.

So the first run with the right capacity decides which of these RepriseOS is
in. The guest's ATA driver needs 512-byte logical sectors in IDENTIFY (4 KiB
there stops it, `docs/CLASSIC-6G.md` "The second is the sector size"), while its
partition table counts in 4 KiB blocks (`tools/classic-disk-repair`); the
project's own disk builder formats the data volume with 512-byte FAT sectors on
that layout, as the real vPod volume is.

## 4. What is on the player (measured md5s)

| path | md5 | what |
| --- | --- | --- |
| `/data/podium/guest/runner-y2` | `d12b81bb66806633617f567a820df18f` | **the runner the front end starts**; wheel W1C/TX-busy fix, live cable |
| `/data/podium/runner-y2` | `02987335535d19ec58077751705e80c3` | view-capable build, **never run**; misplaced, delete once the right one is deployed |
| `/data/podium/runner-y2.prev-view`, `.prev-3c7c` | `7ccff534…` and others | strays from the same mistake |
| `/usr/bin/podium-emulator` | `699ec2c0863629ccfb2b873e147fd929` | front end; honours `PODIUM_DISK_IMAGE` |
| `/usr/bin/podium-usbd` | `ec5f189b2b271976141ab6780192264d` | guest kind `reprise` → `ipod`; 60 s wait for the guest's pull-up |
| `/data/podium/fw-38.9.0.5` | `6ee732abbed5767a22b7911a1def4ed4` | 95,735,808 B firmware partition from the on-card IPSW (`]ih[` at +0x100) |
| `/data/podium/classic-view/classic-view.img` | `e41a646498f280e16c737e8c45f78f97` | the view's 4 KiB block 0 (MBR in 4 KiB units) |
| `/data/podium/classic-view/classic-bpb.bin` | `8c178da5b37ec4bed61dfd63bad85798` | shrunk BPB copy (see 3.4); to be retired |
| `/data/podium/classic-view/classic.extents` | `316e8b172bb1b6fd9f00e2eac41e9162` | the map below |
| `/media/sd/.vpod/classic-disk.img` | — | the 364 MB shim, data partition test-formatted; backups `.preformat-20261211` (`579ad802…`) and `.fat32-20261211` |

The real partition, read-only (measured): `mmcblk1p2` is 103,594,065,920 bytes
(202,332,160 sectors). Its 512-byte MBR has the firmware entry at sector 63
(type 0x00, 32,705 sectors) and the data entry at sector 32,768 (type 0x0b,
202,299,392 sectors). The FAT32 BPB at sector 32,768 has 512 bytes/sector,
64 sectors/cluster, 64 reserved, 2 FATs of 24,704 sectors, root cluster 2,
FSInfo 1, backup boot sector 6, hidden sectors 0, total 202,299,363, label `IPOD`.
Linux does not mount `mmcblk1p2` (only `mmcblk1p1` at `/media/sd`).

## 5. The view, as it should be (`tools/classic-real-view` makes it; not on the player yet)

All units are 512-byte sectors of the guest's disk; the guest's own MBR counts in
4 KiB blocks (×8).

```
# guest_lba  count       store                    store_lba  mode
0            8           classic-view.img         0               # 4 KiB MBR block
8            186984      /data/podium/fw-38.9.0.5 0               # firmware, block 1..23373
187048       202299392   /dev/mmcblk1p2           32768      w    # the whole real data partition
```

- MBR (4 KiB units): firmware entry start 1, size 23,373; data entry start
  23,381, size 25,287,424 (202,299,392 / 8). The current view lists the
  firmware entry first (type 0x3f) and the data entry second (type 0x0c); the
  shim lists them the other way round. Both boot to the menu. Which order and
  type the retail disk-mode code expects is not known yet.
- `PODIUM_DISK_BYTES` = (187,048 + 202,299,392) × 512 = **103,673,057,280**.
- No BPB copy: the volume's own first sectors are served, so Linux, the computer
  (through the guest) and the guest all read and write the same bytes, FSInfo
  included.
- Sectors 186,992 to 187,047 are an unmapped gap and read as zeros.
- Make it with a script in `tools/` so it can be rebuilt from the partition's own
  MBR. The evening's files were made by hand in `/tmp/classic-view` on the Mac.

## 6. Next steps, in order

1. **Instrument, don't guess — built, not deployed.** `firmware/.cache/poc/runner-y2`
   md5 **`bed8f34b187f322b790081b7db2ac2fd`** (`tools/build-poc.sh` rc 0, 19:40)
   carries, in the working tree:
   - `usb_bridge.c`: every 31-byte `USBC` block is logged with its opcode and tag
     on **any** bulk OUT endpoint (`HEAD` only looked at endpoint 1, the Video's,
     so it never logged a Classic command: the Classic's OUT endpoint is 2). A
     failed CSW now names the refused opcode and says when its tag does not match
     the last command. The guest's REQUEST SENSE answer is decoded
     (`REQUEST SENSE: key, ASC, ASCQ`, only when not "no sense") and so is READ
     CAPACITY (`last block, N-byte blocks, MB`).
   - `machine.c`: in a view (`PODIUM_DISK_VIEW`), a write that no writable extent
     took is reported as failed, so the Classic ATA path keeps it in its in-RAM
     overlay. Before, it vanished and the guest read stale data back.
   - `tools/classic-real-view` (new) builds the full-size view of section 5 from
     the partition's own MBR and boot sector over SSH, read-only unless
     `--writable`. Its output for this card is in `/tmp/classic-view-full` on the
     Mac (`classic-view.size` = 103,673,057,280); it is **not** on the player yet.
     Put it in `/data/podium/classic-view/` only with the guest stopped, and keep
     the shrunk set aside (`shrunk-20261211/`).
2. **Deploy to the right path:** `scp` to `/data/podium/guest/runner-y2.new`,
   check the md5, `chmod 755`, keep the old one as `runner-y2.prev-d12b`, `mv`.
3. **Run write-safe:** start the guest on the full-size view with
   **`DISK_RO_OVERLAY=1`** (every guest ATA write stays in RAM; the card is never
   written) and `VPOD_ATA_TRACE=1`, with the Mac attached. Launch command:
   ```sh
   ssh y2pod 'kill $(pidof podium-emulator) 2>/dev/null; sleep 2; \
     setsid env PMU_TRACE=1 PODIUM_MODE=reprise PODIUM_COLD_BOOT=1 \
       PODIUM_DISK_IMAGE=/data/podium/classic-view/classic-view.img \
       PODIUM_DISK_BYTES=103673057280 PODIUM_DISK_VIEW=1 \
       DISK_EXTENTS=/data/podium/classic-view/classic.extents \
       DISK_RO_OVERLAY=1 VPOD_ATA_TRACE=1 \
       /usr/bin/podium-emulator /dev/fb0 </dev/null >/data/podium/logs/emulator-wheel.log 2>&1 &'
   ```
   `podium-usbd` and `iridium-testkeys` must already be running
   (`setsid /usr/bin/podium-usbd …`, `setsid /usr/bin/iridium-testkeys /run/iridium/keys …`);
   write `enter` to `/run/iridium/keys` to press Select at the front end.
4. **Read the answer:** which opcode fails and with what sense. Then follow it
   into the guest's own code (the retail OS is the RepriseOS body at
   `0x08000000`; earlier USB work cites `0x08076968`, `0x08076ad0`,
   `0x080fd35c` for the DWC2 driver). Fix the model where the guest is waiting on
   hardware the model does not provide. Do not answer SCSI for the guest.
5. **Before the first write-enabled run:** with no guest running, mount the
   volume read-only on the player (a read-only loop device at byte 16 MiB:
   `losetup -r -o 16777216 -f --show /dev/mmcblk1p2`, then `mount -t vfat -o ro`),
   and record a manifest: every file's path, size and
   mtime, plus SHA-256 of a fixed sample (the whole `iPod_Control/iTunes` folder and
   200 seeded-random tracks). Keep it in `/data/podium/classic-view/` and on the Mac.
6. Then drop `DISK_RO_OVERLAY`, let the Mac mount through the guest, and prove:
   `diskutil info` capacity (expect about 103.5 GB), `ls` of the library,
   `shasum -a 256` of a file copied Mac→player read back on the player from
   `/dev/mmcblk1p2` (mounted read-only after the guest stops), and a file put on
   the volume by Linux read back on the Mac. Re-hash the manifest sample.
7. Rockbox 6G through the same bridge: mass storage, HID, and one wheel detent per item.

## 7. Safety rules for this workstream

- **Never** run fsck with repair, `mkfs`, or a format on `mmcblk1p2` or its
  volume. Never mount it read-write on Linux while a guest has it open.
- A guest started with `DISK_WRITE=1` and a `w` extent on `/dev/mmcblk1p2` writes
  the library directly. Use `DISK_RO_OVERLAY=1` for every diagnostic run.
- Stop the guest by killing `podium-emulator` (its runner follows). Do not kill
  `podium-usbd` while USB SSH matters; over Wi-Fi it is safe to restart.
- Stale `sh -c "tail -f /dev/null | env … podium-emulator"` wrappers (pids 810,
  5489, 7380, 8824, 14587, 18579, 23693, 26110 at 19:30) are left from the evening's
  launches. They are harmless; kill them by pid, never by name.

## 8. The working tree

Uncommitted, from today's sessions (`git status`): the wheel model fix, the
Classic USB bridge (`usb_bridge_dwc2.c`), cable-live PMU work, the front end's
Classic disk guard, `podium-usbd` changes, and the view support in `machine.c`
(`PODIUM_DISK_VIEW`, `PODIUM_DISK_BYTES`). Diagnostic-only edits to keep out of
a commit unless they prove useful: the one-shot `classic:` log lines in
`usb_bridge_dwc2.c` (`said[]` counters) and the `PODIUM_REAL_DISK` path in
`usb_classic.c` (section 3.5). This session added the command/sense logging in
`usb_bridge.c`, the view write fallback in `machine.c` and `tools/classic-real-view`
(section 6.1), and this file. Nothing was committed or pushed.

## 9. Measured 19:37-20:00 GMT (Claude on the Mac, lock `claude-mac classic-usb-scsi`)

Step 1 of section 6 is answered. Evidence: `docs/evidence/classic-usb-scsi-20261211/`
(panel shots) and `/data/podium/logs/usb-bridge.log` on the player.

**What the 19:34 reboot did (measured).** `S90conduit` runs `iridium-repair check || repair`
at every boot, which restores `/usr/bin` from `/data/iridium/overlay` (snapshot taken
09:35), and it removes `/data/podium/LOCK`. That put back podium-emulator `2bf64f52`
and podium-usbd `a98e0220`. The old front end found `/media/sd` read-only, booted
RepriseOS on `/dev/mmcblk1p2` (no `]ih[`), and the guest hit OS PANIC `0x0817B444`
and spun in abort mode at `0x0802DD40` on a full core (from the side session "btw:
RepriseOS/Rockbox boot crashes", runner.log). Fixed for now: podium-emulator
`699ec2c0`, podium-usbd `ec5f189b` and runner `20d8c5e1` deployed, then
`iridium-repair snapshot` (34 files; check clean). Rule: every `/usr/bin` deploy is
followed by a snapshot.

**The refusal, read off the wire** (RepriseOS on `/media/sd/.vpod/classic-disk.img`,
Mac attached, bridge logging REQUEST SENSE):

```
CBW INQUIRY evpd 0 page 0x00 alloc 36        -> answered
CBW op 0x00 (TEST UNIT READY)                 -> SCSI CSW status 1
CBW op 0x03 (REQUEST SENSE, 18 bytes)         -> SCSI sense key 2 asc 04 ascq 01
... repeated about 4 times a second until macOS drops the device
```

**Where the guest decides it (retail 2.0.5 body, static, file offset = address - 0x08000000).**
These are read from `firmware/guest/classic-2.0.5/reprise.bin` with
`arm-linux-gnueabihf-objdump -D -b binary -marm --adjust-vma=0x08000000`. A PC-hit at
`0x08168c84` fetched `e59400a8` where the file holds `e92d4070`, so confirm each address
on the running guest before relying on it.

- `0x080f89c4`: SCSI dispatch on CDB byte 0 (0x00 -> `0x080f8bd8` -> `0x080fc288`).
- `0x080fc288` TEST UNIT READY calls `0x080fcc10(out, unit, wait)`:
  - `0x08168fdc(unit+8)`: true when the media arbiter's owner `[arb+32]` is this
    client (`0x08168b60`). True means GOOD status.
  - Otherwise `0x0813b548`: `[client+13] == 1`, "hand-over in progress". If 0, sense
    2/3A/00 (medium not present). If 1, it waits up to 8 s (50 ms steps, with `wait`),
    then sense 2 / `0x0401`, which is what the Mac gets.
  - `0x08284ac4(result, status, key, asc<<8|ascq)` writes the sense.
- Arbiter: `0x08168c84` registers a request (`[arb+36]` = waiting client; the owner
  gets a vtable callback). `0x08168bf0` is the owner's release: ownership moves to
  `[arb+36]` only there. State byte `[client+13]`: set 1 by `0x0813b530`, 2 by
  `0x0813b50c`, cleared by `0x0813b53c`/`0x0813b55c`.

**So:** USB asked for the disk and the OS's own disk user (file system / library)
never releases it. The model is not answering a hardware wait the release needs: every
other ATA command completes at once (`s5l8702.c`, ATA command write at 0x70), so
look at what the holder's release callback waits on (a task event, a timer, the
database flush, the PMU or the backlight). Do not answer SCSI for the guest.

**Next runnable step.** The host harness (`VPOD_USB_HOST=1`) never reaches TEST UNIT
READY (it sends READ CAPACITY first and gets no answer in 36 s of guest time), so this has to be traced on the player:
`VPOD_PC_HIT` (interpreter only; it disables the JIT) at `0x08168bf0` and `0x08168c84`
with the Mac attached, to name the arbiter, its holder and whether a release ever
runs, then read the holder's vtable.

**Heat (measured).** With the guest idle on "Connected", `runner-y2` holds 25% (one of
four cores) at `pc 0x22008948`, `wfi=0`, "asleep 0 ms"; cpu-thermal rose 53 -> 62 C in
20 minutes. The retail idle loop is never turned into host sleep.

**Charge icon (measured).** `/run/y2/power.json`: 80%, `Charging`, `full_latched:false`, 4.04 V.
The guest's bolt is correct for that. The full state reaches the guest as `'f'` in the
front end's `%NNN` message (GPIO 11.4 released, `s5l8702.c` ~3632). Whether retail
draws the plug from it is unverified: test it at a latched full charge.

**My message to the Freebuff session (github-ae) expired undelivered**, because it holds cross-session messages for approval. Coordinate through the lock and this file.

## 10. Update 20:25 GMT: the guest is responsive, the real view runs, and the slowdown was host-side

**Input (measured).** A clean `PODIUM_COLD_BOOT=1` boot, with `iridium-testkeys`
started **before** the front end, reads every wheel packet and moves the UI:
Language -> 日本語 -> the Videos menu -> the main menu (Music, Videos, Photos,
Podcasts, Extras, Settings) -> Music (Cover Flow, Genius Mix, Playlists,
Artists, Albums, Compilations, Songs, Genres, Composers). The earlier frozen guest
was a separate bad state: counters frozen at `0x22003500` (an IRAM veneer to
`0x082439d8`), `wfi=0`, `cpsr=0x60000093`, `usb=0/0`; the healthy idle loop is
`0x22003b70` with `wfi=1` and `usb` packets flowing. The cause of the frozen
conduit guest is not proven; the conduit/usbd hand-over is the remaining suspect.
The physical wheel was not turned by this session; the test keys use the same
front-end input path after the kernel. Select is ignored while the ring is moving
(the documented at-rest rule), so pause before clicking in tests.

**The slowdown (measured).** `s5l8702_frame_poll` called `disp_compose()` every
5 ms even on a still panel, which is a full 480x360 fill, layer blit and memcmp.
It now composes at most once per 16 ms. Housekeeping also moved from 5 to 10 ms.
`TICK_PROF=1` on the player: `house 1029487 us` per 2 s before; `226212 us`
(static) to `381847 us` (animating menu) per 2 s after; the guest reports
`1980-1994 ms of 2000 ms wall` and `gt=414232ms` after about 7 minutes. Measured at 14:50 elapsed: `top` 12% at idle, `ps` 7:34 CPU over 14:50 (about 51%
average including boot), thermal 56.8/58.2 °C. The old one-full-core figure in
section 9 was the `wfi=0` guest; this guest sleeps between frames.

**The real view (measured).** `/data/podium/classic-view/real/` is the full-size
view: `classic-view.img` (MBR block 0), `classic.extents` and `classic-view.size`
= 103,673,057,280 bytes. The extent map is MBR block 0 from the image, sectors
8..186991 from `/data/podium/fw-38.9.0.5`, and sectors 187048..202486439 from
`/dev/mmcblk1p2+32768`; every extent is read-only and guest writes land in the
in-RAM overlay. The guest read the data BPB at LBA 187048 and booted the real
menu. Launch command (usbd left stopped; conduit stopped):

```sh
ssh y2pod 'kill -9 $(pidof podium-emulator) 2>/dev/null; \
  setsid /usr/bin/iridium-testkeys /run/iridium/keys </dev/null \
    >/data/podium/logs/testkeys.log 2>&1 & sleep 1; \
  SIZE=$(cat /data/podium/classic-view/real/classic-view.size); \
  setsid env PMU_TRACE=1 WHEEL_TRACE=1 TICK_PROF=1 VPOD_ATA_TRACE=1 \
    PODIUM_MODE=reprise PODIUM_COLD_BOOT=1 \
    PODIUM_DISK_IMAGE=/data/podium/classic-view/real/classic-view.img \
    PODIUM_DISK_BYTES=$SIZE PODIUM_DISK_VIEW=1 \
    DISK_EXTENTS=/data/podium/classic-view/real/classic.extents \
    DISK_RO_OVERLAY=1 PODIUM_DISK_OVERLAY=1 \
    /usr/bin/podium-emulator /dev/fb0 </dev/null \
    >/data/podium/logs/emulator-realview.log 2>&1 &'
```

**Library safety (measured).** With the guest running, the partition was looped
read-only at byte 16 MiB and mounted read-only; `sha256sum -c` over
`/data/podium/classic-view/library-before.sha256` gave **1719 OK, 0 bad**, exit 0.
The loop was detached afterwards. No card write was made.

**Not done.** The real view is a manual launch; the conduit still starts the shim.
The song list and playback are not confirmed (the Music menu's Songs row showed
only "曲が" in the clipped preview; the list was not opened); the DB parse needs
a real track list before sync work. The USB
disk hand-over (section 9) is unchanged. The 320x240 Classic UI is still unscaled
in the 480x360 panel; the display comparison stays out of scope.

## 11. Update 23:20 GMT: JOHNJ read, mirror blocked by the cable

**The real unit was reachable again.** `JOHNJ'S IPO` mounted on the Mac as
`disk2s1` (119.8 GB, 1.8 GiB used, 2251 files). Read-only facts, for the host
conformance page (`docs/HOST-CONFORMANCE.md`): serial `8M8371TA2C7`, FireWire
GUID `000A2700137F2820`, `ModelNumStr: xB565`, `FamilyID: 11`,
`UpdaterFamilyID: 38`, build 2.0.5, 120 GB Black 6.5G, `USBProductID 0x1261`.
`iTunesPrefs` is 1232 bytes, `frpd`, byte `0x1F = 1`. `iTunesDB` is 187,530
bytes. `Reprise/` holds `Crashes`, `Data`, `Extensions` (11 `.rvx`, including
`appearance.rvx` and `iap-auth-bypass.rvx`) and `Firmware`.

**The vPod data volume mounts directly, with an offset.** Earlier notes said
Linux cannot mount `mmcblk1p2`; the reason was the volume's own 4 KiB MBR and
firmware partition. The FAT volume starts at byte 16,777,216:

```sh
mount -t vfat -o rw,offset=16777216 /dev/mmcblk1p2 /mnt/real
```

That volume has 1.6 GiB used, 94.4 GiB free, no `Reprise/`, no `iTunesPrefs`,
and a 162,824-byte `iTunesDB` (a different library). Its `SysInfo` already has
JOHNJ's serial and GUID but says `ModelNumStr: MB565`, not `xB565`. The existing
`iTunesDB` was backed up to `/data/podium/backup/iTunesDB.before-johnj`
(md5 `42118f023266934b59ff6e55f03afeca`) before any write.

**The copy did not finish.** The Y2 has no `rsync`; a `tar` stream stopped at
13.4 MB of 1.8 GiB, and then the unit left the Mac's USB bus (no `diskutil`
entry, no `ioreg` entry). It was mounted read-only throughout, so the real
library was not written. The staging folder was removed, the volume unmounted,
and `podium-conduit` restarted (pid 12077). `JOHNJ` must be reconnected to
finish.

To finish: remount the unit, copy its content to a staging folder on the vPod
volume, merge without overwrite, then replace only `iTunesDB` (and the DB
companion files) with the unit's, verify file count and sizes against the
source, eject, and boot the guest. The backup above restores the old library
view if needed.

## 12. Update 2026-12-12 00:45 GMT: the USB disk hand-over, read from the code

**Correction to sections 9 and 6.** `0x08168bf0` and `0x08168c84` are not a
release and a request. Both sit inside one function that polls a list of
status values and, for each one that changed, calls the observer's method
`+0x58` with a property id (`0x60bd` at `0x08168c00`, `0x60ef` at `0x08168c70`,
`0x60f0` at `0x08168ca8`): they are change notifications. `0x080fcc10` is not
the TEST UNIT READY path either: it is in the DWC2 driver (it sets `DCTL`
`0x38400804` bit 7 and waits on `GINTSTS` bit 6). Decoded with
`arm-linux-gnueabihf-objdump -D -b binary -marm --adjust-vma=0x07ff5068` on
`firmware/guest/classic-2.0.5/reprise.bin` (the body offset `0xAF98` folded
into the vma).

**The real path, statically:**

| Address | What it is |
|---|---|
| `0x080eda30` | SCSI dispatch: `ldrb r0,[cdb]`, then compares for `0x00`, `0x03`, `0x12`, `0x15`, `0x1a`-`0x1e`, `0x25`, `0x28`, `0x2a`, `0x2f`, `0x35`, `0x3b`, `0x3c`, and vendor opcodes |
| `0x080f12f0` | TEST UNIT READY: calls the readiness check below, then (when ready and not yet announced) posts event 18 and calls the LUN's `+0x18` once (`[lun+0x51]` latches it) |
| `0x080f1c78` | readiness: when `0x0815e044(lun+8)` says the USB client does **not** own the disk, the sense is `02/3a/00` (no medium) if the client's state byte `[client+13]` is not 1, and `02/04/01` (becoming ready, literal `0x401` at `0x080f1d60`) if it is 1, i.e. a request is pending |
| `0x0815dbc8` | "does this client own the disk": `[arb+0x20] == client` under the arbiter's lock |
| `0x0815dc00` | set owner: `[arb+0x20] = client`, then `client->+0x08` (granted) |
| `0x0815dc3c` | set pending: `[arb+0x24] = client`, then `client->+0x10` (queued; this is what puts 1 in `[client+13]`) |
| `0x0815dcec` | request: no owner -> grant at once; an owner -> ask it `owner->+0x28` (at `0x0815dd94`, "will you yield?"); yes and nobody queued -> set pending; no -> `client->+0x0c` (refused) |
| `0x0815dc58` | release: clears a matching pending entry; when the caller is the owner, hands the disk to the pending client through `0x0815dc00` and calls `client->+0x1c` |

**So the measured `02/04/01` means:** the USB client asked, the current owner
agreed to yield (otherwise the sense would be `02/3a/00` after a refusal), the
client was queued, and the owner never called `0x0815dc58`. The model is not
asked anything on this path; it is the guest's own disk user that does not
finish letting go.

**Who owns the disk, statically.** Three classes are arbiter clients
(their vtables share the base slots `0x0815e000`/`0x0815e004`):

| vtable | client | yield (`+0x28`) |
|---|---|---|
| `0x0898c96c` | USB mass storage (`+0x08` granted `0x08130574` sets state 2 and posts event 18; `+0x10` pending `0x08130598` sets state 1; `+0x0c` refused `0x081305a4` sets 0) | `0x0815dff0`: never |
| `0x08996b78` | the OS's own disk user, a singleton at `0x08a7e920` made by `0x081d8288` and fetched with `0x081d81f0` | `0x081d8258`: the first time it is asked it posts **system event 8** (`0x0807c5b4(8)`), marks itself yielding (`[this+8]=1`) and answers yes |
| `0x089af370` | the base class | `0x0815dff0`: never |

Only the second class can answer yes, so it is the owner the USB client is
queued behind. Its yield does not release anything: the release is
`0x081dc004`, which calls `0x0802cf38(13)` and then `0x0815e020`
(release, i.e. `0x0815dc58`) on the singleton. `0x081dc004` has no direct
caller; it sits in a method table at `0x08996cfc`..`0x08996d3c` (neighbours
`0x081dc140`, `0x081dc144`, `0x081dc1d0`, `0x081dc024`), so it runs when
whatever handles event 8 calls that slot. Wrappers: `0x0815e020` release,
`0x0815e02c` request, `0x0815e038` register (each loads the arbiter from
`[client+4]`).

**Next measurement (one address each, no code change):** with the computer
attached, `VPOD_PC_HIT=0x081d8258` (was the owner asked to yield?) and
`VPOD_PC_HIT=0x081dc004` (did anything start the release?). Asked but never
released means event 8's handler is the gap; find it from the poster
`0x0807c5b4` and the table at `0x08996cfc`.

**Earlier plan, still valid:** run the guest with the
computer attached and `VPOD_PC_HIT=0x0815dd94` (JIT off for the run). The first
hit prints `r0` = the owning object and `r1` = its yield method; read that
method to see what the release waits for (a task it posts to, an unmount, a
database flush), then watch that task. `VPOD_PC_HIT=0x0815dc58` shows whether
any release is ever attempted. Do not answer SCSI for the guest.
