# RepriseOS on the USB rig: the library loads and plays once the OS can mount its volume (2026-12-22)

Rig only (Colima VM, cable out). Terminal, panel frames and the guest's own
PCM only: the Y2 has been off the network since before 00:35Z, so nothing here
ran on the player and there is no camera frame or microphone recording.

Runner `runner-host.audiofix` md5 `f0a20e06…` (commit 4573629),
body `firmware/guest/classic-2.0.5/reprise.bin`, `IMAGE_PATCHES=patch10.patch`,
`PODIUM_USB_CABLE=0`, `PODIUM_GUID=000A2700137F2820` from run 2 on. Songs:
`Arpeggio Run` (MP3, 40 s), `Left Right Check` (AAC, 30 s), `Test Tone Waltz`
(MP3, 45 s).

## Result

Run 7 (`run7-marked-volume.png`): a disk built by the fixed
`tools/make-firmware-disk.py --minimal-data`, library written by libgpod 0.8.3
(`rig/gpod-add.c`). The guest reads the data volume 305 times and writes it 159
times (`run7-first-disk-reads.txt`: partition table, the volume's first block,
then its FAT). Songs reads **3 Songs**, Select plays `Arpeggio Run`
(`1 of 3`, 0:18 / -0:21), and the lock-screen extension draws its clock, so
the RepriseOS extensions load too. The guest's PCM, compared with ffmpeg
decodes of the same files (`pcm-match.py`):

| PCM span | track | residual | gain | matching 0.1 s blocks |
| --- | --- | --- | --- | --- |
| 205-238 s | Arpeggio Run | 0.45 LSB | 0.5000 (-6.0 dB) | 329 (5.4-38.3 s of the track) |
| 240-296 s | Test Tone Waltz | 0.64 LSB | 0.5000 (-6.0 dB) | 183 (26.1-45.0 s) |

Both MP3 tracks are bit-exact at the guest's own volume (128/256, half
scale). `Left Right Check` is AAC and is skipped in about 8 s: the runner
decodes MP3 jobs only (handoff log 2026-12-12), unchanged here. So RepriseOS
playback works on runner 4573629, the second firmware the audio fix needed
(Rockbox: `docs/evidence/2026-12-22-rockbox-audio/`).

## Run 8: the player's layout, then a USB session

Run 7's disk put a bare marked volume straight after the firmware. That
mounts, but it is the layout that restarted the guest after a USB session
whose host wrote the volume's boot sector
(`docs/evidence/2026-12-21-usb-restart-layout/`), and it is not what the
player serves. The builder now writes the player's layout
(`podium-drive classic-view`): the firmware partition, then one block with a
one-entry table (FAT32, start 1), then the volume, block 23437.

`rig/table-layout-check.sh` ran both halves on one disk (md5 `0a8d7af4…`),
same runner (`f0a20e06…`):

- **Library and playback:** 305 data-volume reads and 159 writes, 0 faults;
  Songs lists the three songs and Select plays `Arpeggio Run`, `1 of 3`
  (`run8-table-layout.png`). PCM (`pcm-match.py`): 205-238 s is `Arpeggio Run`, 0.45 LSB, gain 0.5000,
  329 blocks (4.8-37.7 s of the track); 249-290 s is `Test Tone Waltz`,
  0.60 LSB, gain 0.5000, 322 blocks (11.7-44.9 s). Host tests on this layout:
  `tools/test-classic-disk` (19 of 19 extensions) and
  `firmware/poc/tests/test-classic-usb.sh` (presented table at block 23436,
  volume at 23437, enumeration PASS).
- **Passthrough cycle on the disk the guest had just used**
  (`run8-usb-cycle.txt`): attach after 19 s, the host sees the table
  (`sda1` start 1, 131072 blocks, W95 FAT32), mounts, writes a file, unmounts,
  rewrites the volume's boot sector unchanged, ejects; cable out 8 s and in;
  attach after 4 s, mount, the file reads back, eject. `software reset`,
  `guest requested reboot`, `data abort` and `FATAL`: 0; `runner exit 0`.

## Why runs 1-6 showed No Music

| run | disk | screen | data-volume reads / writes |
| --- | --- | --- | --- |
| 1 | Freebuff's 256 MiB image, rig default GUID | No Music | mounted, then damaged |
| 2 | as 1, `PODIUM_GUID` matching the database | No Music | 600 ATA commands / 133 writes |
| 3 | 512 MiB volume from the builder, same `iPod_Control` | No Music | not traced |
| 4 | as 3, libgpod database | No Songs | not traced |
| 5 | as 4 at 64 MB | No Songs | not traced |
| 6 | as 4 without `IMAGE_PATCHES` (`run6-no-patches.png`) | No Songs | 451 ATA commands / 0 writes |
| 7 | builder with the volume mark, libgpod | 3 Songs, plays | 305 / 159 |

1. **The builder's fresh volume lacked the mark the OS probes for.** The
   Classic OS opens the data volume at the block right after the firmware
   partition and probes it like a disk: 0xAA55 plus a partition table at 0x1BE
   or `FAT` at 0x34 (measured on the player 2026-12-12; `tools/classic-real-view`,
   `podium-drive mark`). `mkfs.fat` writes neither. With the ATA trace on
   (`VPOD_ATA_TRACE=1`) the guest read that block once and went on to the
   firmware partition, never reading a FAT. Freebuff's image happened to carry
   a one-entry partition table in a spare block before its volume, so it
   mounted; every disk from the builder did not. The stock path was not
   affected: the copied stock volume already carries the mark. Layout
   experiments (`rig/boot-trace.sh`, 60 s boots): only a probed block with a
   table or the mark mounts; the card's raw partition order (volume entry
   first) without either, a firmware partition ending at the volume, and
   gaps of 1, 2 or 7 blocks all read once and stop. The builder first fixed
   this with the mark (commit cc9ef1c, run 7), then moved to the table
   layout the player uses (run 8).
2. **Freebuff's 256 MiB volume is not valid FAT32**: 65,376 clusters at
   4096-byte sectors, under 65,525. After run 1, `fsck.fat -n` counted 2,500
   files where there had been 30. The builder's fresh volume is 512 MiB
   (131,072 clusters) since commit 1c50620; that size was not the cause of
   runs 3-6 (a 512 MiB volume behind Freebuff's table mounted: 161 reads, 142
   writes).
3. **The database was signed for another GUID than the rig presents**
   (`sign-db.py --guid=000A2700137F2820` reproduces `d272098f…`; the rig's
   default is `000A27B5FC5117BD`). Fixed from run 2 on with `PODIUM_GUID`.

The earlier note in this file blamed the rig's machine or boot for runs 4-5.
That was wrong; the boot traces above replace it.

**Not affected:** the R0.24 USB passes. `exp-nodev.img` has no mark, but the
R0.24 recipe runs `gap-mbr.py` on it first, which ends the firmware partition
one block early and writes a one-entry partition table into that block, the
other form the probe accepts (the same layout as Freebuff's image). A plain
`exp-nodev.img` would not mount; none of the R0.24 runs used it plain.

Also seen, not changed (the wheel code needs the owner): six `e` detents after
entering Music moved four rows at 0.8 s spacing, five at 1.5 s, and exactly
six at 2.5 s. A person turns the wheel far faster than one detent per 0.8 s,
so detents closer together being dropped is worth an owner-approved look at
the wheel model's resting-touch timing.

## Tools

- `rig/reprise-play.sh`: the run; `GUID`, `DETENT`, `RAM`, `PATCHES` and
  `EXTRA` (more runner settings, such as `VPOD_ATA_TRACE=1`) are settable.
- `rig/boot-trace.sh`: boots each named disk for 60 s with the ATA trace and
  prints its data-volume reads and writes.
- `rig/gpod-add.c`: writes a library onto a mounted volume with libgpod.
- `pcm-match.py`: names which reference track a guest PCM plays, and the span
  that matches under 2 LSB. Self-test: a 10 s clip cut from `Arpeggio Run`
  matched at 1.3-11.2 s with 0.00 LSB residual and gain 1.0000. Give it a span
  that starts after a track's fade-in, because its probe takes the first
  second of sound.
- `rig/reprise-hop.sh` and `rig/frame-outliers.py`: the focus-hop display
  trace for the rainbow transition frames, and its detector (0 of 11 RepriseOS
  and 0 of 146 Rockbox frames flagged; a planted striped frame flagged at noise
  88.2).

## Transition-glitch trace on the rig: no garbled frame

`rig/reprise-hop.sh` (same runner, cable out, `DISP_TRACE=1`, `DISP_DUMP`)
ran 200 s: 7 wheel detents down and 7 up, three enter/back pairs, then two
more hops with enter/back. The disk was a first-run copy, so the first hops
scrolled the Language list and the Select chose Čeština; the later ones moved
the main menu, whose right pane changes icon per row, and slid into and out of
submenus (`hop-trace-sheet.png`). `frame-outliers.py` over all 279 presented
frames: **0 flagged**, max adjacent-pixel noise 9.8, max transient ratio 1.7;
0 faults. The 160 composed frames and layer crops were deleted afterwards to
free disk space. The rig composes on the CPU with no upscaler, so the owner's
rainbow first/last frames are not reproduced by the guest's layer and blend
writes as this model composes them. What is left is the Y2's own presentation
path (panel presenter, upscaler, its timing), which needs the player: terminal
only, the Y2 is offline.
