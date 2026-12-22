# RepriseOS on the USB rig: the test library never loads (2026-12-22)

Rig only (Colima VM, cable out). Terminal and panel frames only: the Y2 has
been off the network since before 00:35Z, so nothing here ran on the player and
there is no camera frame or microphone recording.

Runner `runner-host.audiofix` md5 `f0a20e06…` (commit 4573629),
body `firmware/guest/classic-2.0.5/reprise.bin`, `IMAGE_PATCHES=patch10.patch`,
`PODIUM_USB_CABLE=0`. Library image: `reprise-audio.img` (364,429,312 bytes),
three songs (`Arpeggio Run`, `Left Right Check`, `Test Tone Waltz`) and a video
from `iPod_Control/Music/F00`, with a 10,080-byte `iTunesDB` (`mhbd` version
0x30, hash scheme 1).

## What was measured

| run | change | identity the guest presents | screen | PCM |
| --- | --- | --- | --- | --- |
| 1 | the run as written | `guid=000A27B5FC5117BD` | Music: **No Music**, No Playlists, No Artists, No Albums | 274 s written; only clicker ticks (peak 8) and six 0.1-0.2 s bursts (peak 5722); no track |
| 2 | `PODIUM_GUID=000A2700137F2820`, detents 1.5 s apart | `guid=000A2700137F2820` | **No Music** | no track |
| 3 | as 2, on a library volume rebuilt as valid FAT32 | `guid=000A2700137F2820` | **No Music** | no track |
| 4 | as 3, database written by libgpod 0.8.3, detents 2.5 s apart | `guid=000A2700137F2820` | Songs: **No Songs** | no track |

`run*.png` are the guest's own frames from each run (`tools/frame-capture`).

## Two faults found, one still open

1. **The volume was not valid FAT32.** The data volume has 4096-byte sectors,
   one per cluster, and 256 MiB of them leave **65,376 clusters**, under the
   65,525 FAT32 needs (`fsck.fat -n`: "has only 65376 clusters, less than the
   required minimum"). A FAT driver that types the volume by its cluster count
   reads it as FAT16. After run 1 the guest had written to it, and
   `fsck.fat -n` counted 2,500 files where there had been 30; the guest's new
   `Reprise/Crashes` folder gives an I/O error when read. mtools refuses the
   volume too ("Error reading FAT"). The same count is on the R0.24 rig image
   `exp-nodev.img`, so its USB passes rest on a Linux host trusting the boot
   sector. `tools/make-firmware-disk.py --minimal-data` now formats 512 MiB
   (131,072 clusters), commit 1c50620; run 3 used a disk built that way with
   the same `iPod_Control` tree copied in.
2. **The database is signed for another GUID than the rig presents.**
   `sign-db.py --guid=000A2700137F2820` reproduces the stored hash58
   (`d272098f…`), and the rig's default identity is `000A27B5FC5117BD`. Run 2
   and 3 set `PODIUM_GUID` to match.
3. **Still open: the guest loads no library on the rig at all.** Run 4 built
   the library with libgpod 0.8.3 (`rig/gpod-add.c`, Debian bookworm), the
   writer whose 0x30 database the guest listed on the player on 2026-12-18:
   8,776 bytes, version 0x30, hash58 `cce6c8d0…` for `000A2700137F2820`, on a
   fresh 512 MiB volume, with `PODIUM_GUID` matching. The guest still shows
   **No Songs** (`run4-libgpod-database.png`). So the database is not the
   cause; the rig's machine or boot is. Run 5 repeated run 4 at 64 MB
   (`RAM=64`, log `64 MB DRAM`): still **No Songs** (`run5-libgpod-64mb.png`),
   so the memory size is ruled out; `patch10.patch` and the first-run disk
   remain. Next: an ATA trace of whether
   the guest reads the `iTunesDB` clusters at all.

Not a finding about audio: none of the three runs reached a track, so this
says nothing about RepriseOS playback on 4573629. The Rockbox playback fix is
verified separately in `docs/evidence/2026-12-22-rockbox-audio/`.

Also seen, not changed (the wheel code needs the owner): six `e` detents after
entering Music moved four rows at 0.8 s spacing, five at 1.5 s, and exactly
six at 2.5 s (run 4 reached Songs). A person turns the wheel far faster than
one detent per 0.8 s, so detents closer together being dropped is worth an
owner-approved look at the wheel model's resting-touch timing.

## Tools

- `rig/reprise-play.sh`: the run with `PODIUM_GUID` and `DETENT` settable.
- `pcm-match.py`: names which reference track a guest PCM plays, and the span
  that matches under 2 LSB. Self-test: a 10 s clip cut from `Arpeggio Run`
  matched at 1.3-11.2 s with 0.00 LSB residual and gain 1.0000.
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
0 faults; 160 composed frames and layer crops kept in the VM
(`/home/ryan.guest/usbrig/hop-disp`). The rig composes on the CPU with no
upscaler, so the owner's rainbow first/last frames are not reproduced by the
guest's layer and blend writes as this model composes them. What is left is
the Y2's own presentation path (panel presenter, upscaler, its timing), which
needs the player: terminal only, the Y2 is offline.
