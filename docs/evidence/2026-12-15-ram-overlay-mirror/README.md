# In-RAM write-back overlay mirroring and Y2 end-to-end proof, 2026-12-15

## Overview

The Classic view's in-RAM write overlay mirrors every guest ATA write to the
backing stores. On the Y2 the view map marks the MBR image, the Classic firmware
file and the SD data partition writable, with the MBR and firmware stores cached
in RAM. This pass verified the full host → guest → overlay → SD-card → cold
restart round trip through a clean eject, measured the Y2 home/menu UI speed
without the camera, and confirmed the home-screen backplane, Finder/iPod
visibility and the Music.app device sidebar on the same deployed build.

Deployed build (unchanged source from the mirroring pass):

- `runner-y2` md5 `1b5a05bcac2b7ae442be6a5959961efb`
- `podium-emulator` md5 `d3a5f1d516b1f50448db266d3559e159`
- `/data/podium/classic-view/real/classic.extents.w` md5
  `25a83295e52874b157772daa9fde520e`

Runner view extents and memory use at the final state:

```
disk extent: sectors 0..7 from /data/podium/classic-view/real/classic-view.img+0 (read-write, in RAM)
disk extent: sectors 8..186991 from /data/podium/fw-38.9.0.5+0 (read-write, in RAM)
disk extent: sectors 186992..202486383 from /dev/mmcblk1p2+32768 (read-write)
VmRSS: 173684 kB
```

`DISK_EXTENTS` is `/data/podium/classic-view/real/classic.extents.w`,
`DISK_WRITE=1`, `PODIUM_DISK_VIEW=1`; no `DISK_RO_OVERLAY`.

## What changed in the mirroring code (previous pass, still deployed)

- `firmware/runner/s5l8702.c`: 128 MiB in-RAM sector hash and dirty list;
  writes answer reads from RAM and mirror to `mach_disk_write()` in a bounded
  2 ms batch from `s5l8702_frame_poll()`; full flush on reset/sleep/power-off via
  `s5l8702_disk_flush()`.
- `firmware/runner/machine.c`: `mach_disk_sync()` flushes the overlay and calls
  `disk_extent_sync()`.
- `firmware/runner/disk_extent.c`: writable regular-file stores are cached in
  RAM (up to 128 MiB; the ~96 MB firmware fits), with writes updating RAM and
  the file and `disk_extent_sync()` flushing descriptors.
- `firmware/poc/podium-emulator.c` and `tools/classic-real-view`: prefer
  `classic.extents.w`, accept 4096-byte FAT sectors, and mark the MBR,
  firmware and SD data stores writable.

No further code change was needed in this pass: the guest flushes its FAT
metadata cache on the SCSI `START STOP UNIT` (`0x1b`) sent by a clean
`diskutil eject`. A clean `diskutil unmount` alone does not make the guest
flush; the earlier check had stopped there and checked raw offsets only.

## Clean host → SD → cold restart proof

### Proof 1: clean unmount + clean eject + cold restart

- Host file `.freebuff-clean-test.txt` (1616 bytes, SHA-256
  `5f4602ab12e35f890390f8bc61aa7327b0c75ae734599ada19f2a83ec11ecc93`).
- Host volume was unmounted with `diskutil unmount` (no force) and then ejected
  with `diskutil eject disk7` (no force). The eject sent `CBW op 0x1b`; the guest
  then issued `store wr lba 211568 ...`, `store wr lba 186992 ...` (BPB/FAT/root
  directory updates) and the card loop mount showed the 1616-byte file with the
  same SHA-256.
- Cold guest restart (`podium-conduit` stopped, emulator and runner killed and
  restarted); host volume remounted; `/Volumes/IPOD/.freebuff-clean-test.txt`
  read back with the same SHA-256.

### Proof 2: single clean eject, flush log, cold restart, final check

- Host file `.freebuff-eject-proof.txt` (2127 bytes, SHA-256
  `e39ea97abb20cf5ae5e5f570f041deb6167d1adb32f809cc7e8c3f6398987797`).
- Before eject the file was absent from the card loop mount.
- Direct clean `diskutil eject disk7` succeeded (exit 0; no force, no dissent);
  the device disappeared from the host. `eject-flush-runner.log` is the runner
  excerpt starting at `CBW op 0x1b (0 bytes); tag c0070000` followed by the
  guest's `store wr lba ...` ATA writes.
- After the flush the card loop mount showed the 2127-byte file with the same
  SHA-256 and first lines `DIRECT_EJECT_1797334929_Z7` / `record 00 ...`.
- Cold guest restart then mount via `rvud disk-mode on` + reset:
  `/Volumes/IPOD/.freebuff-eject-proof.txt` read back with the same SHA-256.
  `final-state.txt` records the built-in restarted host and card copies matching.

The proof files remain at the root of `/Volumes/IPOD` and on `/dev/mmcblk1p2`.

### Host-side blocker encountered

An old `AMPDevicesAgent` process held `/Volumes/IPOD/iPod_Control/iTunes/iTunesControl`
open and dissented on `diskutil unmount`. After stopping that stale process and
later restarting its launch agent, clean `diskutil unmount` / `diskutil eject`
succeeded with no dissent. The media agent also logs an error reading this
volume's `iTunesDB` (`-42022`), but Finder lists and mounts `IPOD` normally.

## Main GUI speed measurement (current build, no camera)

Method: the guest runner was started with `KEY_LOG=1`, so every key that draws
a frame logs `key: present N ms after the key`; the runner also exposes a
monotonic `presents` counter. Keys were injected through
`/data/podium/run/keys.fifo`. Panel transitions were timed from
`/dev/fb0` by hashing the top 180 rows at about 47 Hz (`tools/y2-ui-speed`,
uncommitted). The primary latency/scroll numbers below were repeated with the
panel sampler disabled, so the measurement itself adds no framebuffer load;
that control run used the same key sequence with the sampler loop removed and
its raw output is in `ui-speed-nosampler.txt`. No camera was used for any speed
number.

Results (12 menu transitions, 3 cycles, home↔Music and home↔Extras):

| Metric | Result |
|---|---|
| Button press → first panel change | median 405 ms (range 360–470 ms) |
| Button press → fully visible destination | median 815 ms (range 640–830 ms) |
| Changed panel frames per transition | 8–12 (median 10) |
| Button press → first guest present, no sampler | median 273 ms (range 221–315 ms, 6 samples) |
| Wheel key → next guest present, no sampler | median 113 ms (range 19–196 ms, p95 180 ms, 16 samples) |
| Wheel key → next guest present, tool with sampler | median 120.5 ms (range 2–195 ms, p95 181 ms) |
| Sustained scroll, 20 Hz input | 28 guest frames / 1.70 s = **16.5 fps**; panel 21.05 changes/s |
| Sustained scroll, 10 Hz input | 17 guest frames / 1.61 s = **10.6 fps**; panel 12.42 changes/s |
| Emulator present cost | avg 13.3–13.9 ms/frame (~72–75 fps capacity) |

Frame evidence: 0.5 s after a Home→Music press the right pane still had the
dark background and old `No Music` label; at 1.7 s it had the gradient
music-note backplane and `No Artists`
(`transition-home-music-0.5s-vs-1.7s.png`, plus the two single frames). The
backplane therefore settles late (about 0.8 s), but this is not a white flash.

Verdict: **the “main GUI is super slow” symptom still reproduces** as a
pre-existing limitation: menu transitions take about 0.8 s, sustained scrolling
runs at about 16 fps, and a wheel key takes about 0.1 s to produce the next
guest frame. It is **not a writable-overlay regression**. The saved pre-overlay
runner (`runner-y2.bak-72986463`, md5 `72986463f004efe4643c702bb5ba1f04`) was
swapped in temporarily and measured with the same no-sampler test: wheel median
113 ms, button median 297 ms, scroll 10.9 fps. The current build is equal or
faster. The current runner was restored (`1b5a05bcac2b7ae442be6a5959961efb`);
see `runner-swap.txt`, `ui-speed.txt`, `ui-speed.json`,
`ui-speed-nosampler.txt` and `ui-speed-preoverlay-runner.txt`.

## Music.app device sidebar and the `-42022` error

There is no legacy iTunes app on this host; Music.app is the available media
app with a device sidebar.

- Before a clean Y2 eject, Music listed **Real iPod** and **Ryan's iPod** under
  Devices (`music/music-devices-before-crop.png`).
- After the clean Y2 eject, only **Real iPod** remained
  (`music/music-devices-after-eject-crop.png`).
- After remounting the Y2, both entries returned
  (`music/music-devices-final-crop.png`; full window `music/music-final.png`).

This proves the connected Y2 is the `Ryan's iPod` entry and **is visible in an
available media app's device list**. The `-42022` line is a media-database read
failure, not a device-detection failure: the same `AMPDevicesAgent` log shows
`New iPod disk arb device`, `kITIPodAttachedMessage`,
`kITIPodMountedMessage`, and the device id/family/software/serial, then
`failed to read database ... (-42022)`. The agent could not read this volume's
`iTunesDB`; the device entry still appears. See
`ampdevicesagent-42022.log` and `ampdevicesagent-y2.log`.

## Home-screen backplane and visibility recheck (same build)

- `ui-bench-recheck/` is a fresh Y2-only `tools/dual-ui-bench` run for
  `menu-transitions,status-transitions` on the restored current build.
- Camera analysis: Y2 `white_flash_events = 0` in both scenarios; all five
  panel checkpoints have `white_backplane_flash: false` and
  `horizontal_tear_suspect: false`. The camera was dark, so its latency/FPS
  values are not used as speed evidence.
- Checkpoint panels include `ui-bench-recheck/panels/menu-transitions-music.png`,
  `menu-transitions-artists.png`, `menu-transitions-extras.png`,
  `menu-transitions-clock.png` and `status-transitions-awake-home.png`.
- Finder lists `IPOD` (`osascript ... get name of disks`) and `diskutil info
  disk7` shows `Mounted: Yes`, `Media Read-Only: No`, `Volume Read-Only: No`.
- Clean eject at 12:04, cold restart at 12:05, remount at 12:31: the card loop
  mount and `/Volumes/IPOD` both still contain the two proof files with the
  same SHA-256 values. `final-state.txt` records the final mounted state,
  checksums, extent log and process list: `usb-present=computer`, no
  `/run/podium/usb-cable-sim`, guest running, `/data/podium/LOCK` released.

## Still open / limits

- `-42022` remains: the device is visible in Music/Finder, but AMPDevicesAgent
  cannot read this volume's `iTunesDB`. This pass explains the visibility
  question; it does not fix the database read.
- The GUI is still slow in absolute terms (about 0.8 s transitions, about
  16 fps scrolling, about 0.1 s wheel latency). This is pre-existing and not a
  writable-overlay regression; no speed fix was applied in this pass.
- The backplane still takes about 0.8 s to settle after a menu transition, but
  the white-flash count remains 0.
- The camera capture was dark; all speed numbers come from guest-side counters
  and `/dev/fb0`, not the camera.
- No commit or push was made.
