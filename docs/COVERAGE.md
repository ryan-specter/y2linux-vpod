# What was asked for, and where it stands

A checklist across the requests that shaped this project, with the truth about
each one. "Done" means in this tree and checked at the smallest level named;
"device" means it still needs a run on the Y2. The hold and SSH checks in this
pass did run on the connected player; entries still marked device need their
own hardware session.

| Ask | State | Where |
|---|---|---|
| An iPod that Finder, iTunes, the Apple Devices app and Rhythmbox can sync | Linux disk mode presents Apple's ids and the model's SCSI identity, and the database it builds parses with libgpod 0.8.3 | `podium-usb`, `docs/USB-SYNC.md`, `test-itunesdb.sh` |
| The model matching the firmware (Video 5/5.5G, Photo, Classic 6/7G, nano 3/4/5) | identity profiles, remembered per player | `podium-usb identity`, `docs/USB-SYNC.md` |
| The firmware's own USB stack on the port, with its Connected/sync screens | partial: the power pins follow the live USB switch (no false FireWire), the guest's stack reaches the port with both bulk endpoints enabled and kept across a bus reset, and Rockbox's stack on the same bridge mounts a 96.5 GiB disk. On 2026-12-04 a Mac saw the retail guest's APM (`Apple_partition_map`, `Apple_MDFW`, `Apple_HFS IPOD`) and served 64-block READ data phases with no status-1 CSW after the ARC TD walk was raised to 4096. After `fsck_hfs` reported the volume OK, the Mac mounted `/Volumes/IPOD`, wrote and read `Import/native-usb-test.txt`, and ejected `disk5`; the Y2 was power-cycled and the same runner enumerated again on 2026-12-04, but its cable dropped before a larger write. The earlier 64 kHz cable-out IRQ storm is fixed and host-tested. A Finder/iTunes database sync and a large write are still open | `dev_i2c.c`, `usb_bridge.c`, `dev_arc.c` — device |
| Rockbox USB storage / HID | partial: Rockbox's USB detect pin is now driven while the bridge owns the port | `usb_bridge.c` — device |
| No MTP or USB SSH while the vPod software owns the port | disk mode removes MTP and the USB network; the guest path stops the platform USB services | `podium-usb`, `podium-usbd` |
| SSH easy to turn off, Wi-Fi kept for testing | `ssh_no` (all SSH off) and `ssh_usb_no` (Wi-Fi only) as files on the card or in `/data/podium` | `S90conduit`, `docs/MODES.md` |
| One music library, no duplication, shared by every experience | one real vPod drive for both guests: free-range `Music/` plus `iPod_Control/Music`; `iTunesDB` scans both in place; the folder disk is only a first-boot fallback. Host-verified, not run on hardware | `iridium-vpod sync`, `podium-library`, `podium-emulator`, `test-library-service.sh` |
| Drag-and-drop or MTP files join the iPod database | `Add-to-iPod` is ingested at every front-end start; the library service rebuilds the database and views | `podium-emulator.c`, `podium-library`, `iridium-library` |
| A tag/artist/album view for the desktop and MTP | desktop-facing tree done, including a separate `Synced from iTunes` view; MTP exports the shared volume, not the tag tree | `podium-library --views`; MTP open |
| The same large storage area on USB from retailOS and Rockbox | the card's vPod partition is one whole iPod disk; `podium-drive path` detects its volume at offset 0 or 16 MB, and both guests boot it once `drive-in-use` is written. The folder disk is the small fallback | `podium-drive`, `iridium-vpod`, `podium-emulator`, `test-drive-path.sh` |
| A Mac-formatted shared library visible to Linux, Reborn, the desktop and Rockbox | `hfsplus.ko` builds with the player's vermagic; `iridium-vpod` mounts HFS+; Rockbox reads a read-only generated FAT view. Writes from Rockbox stay in the runtime overlay. A Mac-created APM gets the `Apple_MDFW` entry and firmware `prepare-apm` requires, without moving the HFS+ volume | `build-modules.sh`, `iridium-vpod`, `podium-emulator`, `podium-drive`; HFS mount and APM host-tested, and on 2026-12-04 the retail guest's APM mounted and accepted a small file write from a Mac before ejecting; a Finder/iTunes database sync and a large write are still pending |
| YouTube login, playlists and downloads into the library | cookies sign-in, yt-dlp downloads, ingest into the same library | `podium-youtube`, `docs/YOUTUBE.md` |
| Sync click-wheel games, encrypted or unencrypted, to the vPod | bundle install/list/verify/remove for both model layouts; a real preserved `Phase.ipg` installed as `1D000` and verified on the host; `/media/sd/Games` bundles are ingested by `iridium-vpod sync`. Launch needs the guest OS (Video today, Classic runtime not in this tree) and its FairPlay for encrypted games | `podium-games`, `docs/GAMES.md`, `test-games.sh` |
| Tags and cover art for downloaded tracks | yt-dlp with ffmpeg embeds both; without ffmpeg the M4A stream is still playable | `podium-youtube` |
| Rockbox and its forks reading the same music | both boot the same real vPod drive; HFS+ is read through a read-only virtual FAT view, and fork-specific `.rockbox` folders remain separate | `podium-emulator`, `vdisk.c`, `rb_root.c`; forks untested |
| Flashable package with the iPod software, Rockbox and radio firmware | builder and inputs documented; static ARM tools build from `tools/build-poc.sh`, the dynamic front end/wireless need `SYSROOT` | `firmware/INPUTS.md`, `tools/build-poc.sh` |
| A package for one experience instead of the selector (iPod software, one Rockbox build, or the desktop), with a custom boot splash and a firmware porter's unpacked images | built and host-verified end to end (contract, 480x360 splash bytes, hashes, `e2fsck`, boot images); the selector's single-system menu and the splash on the panel were not run on hardware | `firmware/iridium-build.py`, `iridium-build-gui.py`, `podium-conduit`, `podium-emulator`, `docs/EXPERIENCES.md` |
| The Iridium menu flashing over a guest during USB use | a transient bridge I/O error no longer abandons the live guest to disk mode (the loop that repainted the menu); the retail firmware's own USB restart cycle still needs a hardware session | `podium-usbd` — device |
| A guest that neither cooks the player nor freezes on the USB screen | partial: cable-out used to leave `USBSTS.INT`, endpoint-complete, setup and endpoint status asserted along with armed TDs, so retailOS spun on the level-triggered IRQ (93% CPU, 70 C, ~64k IRQs/s) on "Do not disconnect"; `arc_disconnect()` now tears all of it down and the host test covers armed IN/OUT, a queued CBW and reconnect. The kernel trip is 80 C and `podium-thermal` caps the guest at 1.04 GHz (747 MHz at 80 C, 598 MHz at 88 C). Live afterwards: 66% CPU and 52.6 C, with `timer1` at the normal ~1 kHz. A 15-minute playback run and a real cable-out were not repeated | `dev_arc.c`, `S90conduit`, `podium-thermal`, `test-thermal.sh`, `test-usb-in-chunks.c` — device |
| Iridium's in-guest gestures respect the hold switch | While the hold switch is on, the front end drops every other guest key and wheel input, lit or dark, and refuses the Quick Menu chord (Menu + Select), the upscale chord (Left + Right + Play/Pause) and guest menu requests; Power still toggles hold and the volume screenshot chord still works. Outside the chords, button presses and holds, Menu included, reach the guest. Menu + Select also opens the Quick Menu on the boot, restart, stopped and error screens; its Advanced > Shut down iPod row stops the guest and returns to the selector. A chord started under the lock cannot complete after unlocking. While no running guest owns the panel, a Power press that would turn hold on is ignored. Host-tested (`test-overlay-gate.sh`, `test-emulator-hal.sh`: hold blocks lit input and chords, startup Power gate, Menu holds reach the guest, Menu + Select opens the Quick Menu); the earlier live gate check predates this front-end change, which was not tested on the player. | `podium-emulator.c`, `iridium-overlay.h`, `test-overlay-gate.c`, `test-emulator-hal.c` — host test |
| Wi-Fi SSH survives a restore that loses an execute bit | boot applies the watcher from `/bin/sh`, repairs mode 0644, S90 does the same, and `iridium-repair check/repair` now compares modes as well as hashes. The live listener was reached at both 192.168.1.108 and 10.42.0.1 after this pass's binaries were installed, including after two clean conduit restarts and a watcher stop/restore with `podium-flags` at 0644 | `S51podium-flags`, `S90conduit`, `podium-ssh`, `iridium-repair`, `test-repair-mode.sh` — device |
| Everything needed to pre-build on a fresh machine | cross compiler via Docker, build script, optional yt-dlp fetch | `tools/build-poc.sh`, `fetch-youtube-tools.sh` |
| Iridium rename, desktop session, app launcher, Reborn | not in this repository; those trees are separate | — |
| EQ, clicker, brightness, microphone in the guest | existing device models, unchanged in this pass | `firmware/runner/` |
| Performance: faster hooks, threads, AOT | unchanged in this pass | `docs/RUNTIME-HAL.md`, `docs/MODES.md` |
| The iPod radio remote (the guest's Radio menu, tuner, RDS, seek) | the accessory answers the dock serial's identification and every RF Tuner command on the host (62 packets of checks, the car profile included), the ARM runner builds with it, the capture path follows the menu's FM row, and the Quick Menu's Connect FM row is live on the player and calls `acc-fm`; the retail firmware's menu, the sound on a player and the authentication refusal were not run | `firmware/runner/dock.c`, `podium-radio.c`, `test-dock.sh`, `docs/FM-RADIO.md` |
| iPod car stereos and docking stations (30-pin accessory role) | the accessory's car profile declares General + advanced remote (4), runs a head unit's handshake (the advanced-remote mode request, then current mode, name, software version, model, protocol version, options), logging the device's answers; the host test checks the mask layout, the mode request, the six questions, the answers and the packet order. A real head unit, a PodEmu-style adapter and an authenticated accessory were not tried | `firmware/runner/dock.c`, `test-dock.sh`, `docs/CAR-STEREOS.md` |
| A computer sees exactly what the guest presents (no emulation-added USB function) | the bridge forwards the guest's device descriptor and only drops interfaces its controller cannot serve; a test proves no function is added and a surviving one keeps the guest's class/subclass/protocol. Checked on a host with Rockbox (disk and keypad) and the retail firmware; a Mac/Windows sync and emCORE/iPodLinux were not run | `usb_bridge.c`, `test-usb-remap.c`, `docs/USB-ACCESS.md` §4 |
| An iPod on the port with no guest at the menu, and MTP when it is chosen | the selector exports the vPod drive as an Apple iPod (`usb-when-idle` = `ipod`, the default): a Linux host listed `05ac:1261`, `96.5G`, and mounted `IPOD`; `podium-usb check` passed and the daemon adopted the export across its own restart. `disk` and `mtp` are the other choices. MTP mounts only when the port is Linux's own; on a Linux desktop the first client to open the interface holds it, so a second reports `Unable to open MTP device` until the first exits | `podium-usbd`, `podium-usb`, `docs/USB-ACCESS.md` §4 — device |
| The USB daemon surviving its own replacement, and a manual disk-off | a new `podium-usbd` adopts an exported disk instead of re-exporting it, and the panel notice is tracked by a pid file, so the copy that ends disk mode takes it down. Host test `test-usbd-adopt.sh`; a Classic profile's own `podium-usb check` case | `podium-usbd`, `podium-usb`, `test-usbd-adopt.sh`, `test-usb-presentation.sh` |
| Mac-formatting a vPod and hiding retailOS until FAT32 | the APM half is implemented: `podium-drive prepare-apm` inserts the firmware partition at sector 63 and leaves the HFS+ bytes and offset untouched; `S90conduit` and the runner call it before a guest starts. Host tests cover a Disk Utility-shaped APM, the preserved HFS+ header and a second idempotent run. On 2026-12-04 a Mac listed the resulting `Apple_MDFW` and `IPOD` HFS+ entries, the guest served its 64-block I/O, and after `fsck_hfs` the Mac mounted the volume, wrote and read back a file, and ejected it; the player was power-cycled and re-enumerated with the next runner, but its cable dropped before a larger write. The "hide retailOS until FAT32" policy is not implemented | `podium-drive`, `S90conduit`, `podium-emulator`, `test-drive-path.sh`; device APM, mount and small write seen, Finder sync not |
| Photo viewing, video playback and the panel itself, measured | the retail firmware's Photos and Videos menus render on the player's panel, and `tools/panel-shot` captures the live framebuffer as a PNG from any host over SSH. **2026-12-07:** the Movies list shows seven rows and the photo library 240 photos. Videos → Movies → the first row now **plays**: the ARM sends `load_application mplayer.vll` (`task=1`), presents a 33x33 handover (held), then `mp_selectplay passthru:0 0`; the host follows the guest's own FAT read to name the file (`media.c`) and `podium-video` decodes the card's H.264 from a read-only `/mnt/ipod` mount; **the selected row now plays its own clip**: a red row-1 clip and a blue row-4 clip on one card played red and blue respectively (`evidence/video-20261207/selection-row1-list.png`, `evidence/video-20261207/selection-row1-list2.png`, `evidence/video-20261207/selection-row1-play.png`, `evidence/video-20261207/selection-row1-red2.png`, `evidence/video-20261207/selection-row4-blue2.png`, `evidence/video-20261207/selection-row4-list.png`, `evidence/video-20261207/selection-row4-list2.png`, `evidence/video-20261207/selection-row4-play.png`), with `mp_get_status` reporting `duration=1133 ... state=playing`. The helper now plays once: a later run read `duration=1133 elapsed=1133 paused=0 state=eof` and the retail player restarted the movie by itself; the pause dispatch (argument parse, `mp_play` resume) is host-tested, but the on-panel pause key did not produce an `mp_pause`. The movie OSD is **not composited** (the player's 33x33 surfaces are held/skipped). **Center on a full-screen photo still goes black:** the slideshow's `ss_*` service is not implemented; the model fails those commands and every `load_application` but `mplayer.vll`; whether the guest paints its black region before a hold the model could take was not traced. **Rockbox:** the movie path rendered earlier (`evidence/video-20261207/panel-rockbox-video1.png`, `evidence/video-20261207/panel-rockbox-video2.png`); the current folder disk reports "Installation incomplete" for the selector's Rockbox/PodBox/RockPod builds, so PictureFlow and the 3D demos were not re-run | `tools/panel-shot`, `docs/evidence/video-20261207/`, `test-vc-blank.sh`, `test-video-find.sh`, `docs/VIDEO-PIPELINE.md`; retailOS video and menus seen, photo slideshow, movie OSD and Rockbox plugins not |
| A Windows-formatted vPod, a Mac-formatted vPod, and one repeatable host-format matrix | the Windows layout is the default disk: MBR type-0 at 63, FAT32 at 32768, label `IPOD`; the Mac layout is APM with `Apple_MDFW` at 63 and HFS+ after it. `tools/usb-host-matrix` now builds both images with the real firmware bytes and checks the firmware range, volume offset, filesystem header and label. On 2026-12-05 Linux `mkfs.fat` on the FAT32 volume passed with the MBR and firmware unchanged; a real macOS `diskutil eraseVolume HFS+ IPOD` on the APM's HFS+ entry passed with the map and firmware unchanged. macOS whole-disk `diskutil eraseDisk` drops `Apple_MDFW` and puts HFS+ at sector 64; it is refused rather than allowed to overwrite the firmware. No Windows host ran the PowerShell probe, no formatted image was booted, and no Finder/iTunes sync followed | `tools/usb-host-matrix`, `firmware/poc/tests/test-host-matrix.py`, `tools/usb-host-check.ps1`, `docs/USB-HOST-MATRIX.md`; image tests only |

## Checked in this pass

- `tools/usb-host-matrix` built a 128 MiB Windows-layout image and a 192 MiB
  APM image with the real 13.9 MB firmware; `linux-format` rewrote the FAT32
  volume in place and `mac-remote` ran a real `diskutil eraseVolume` on the
  HFS+ entry. Both checks passed: firmware at sector 63, volume at 32768 (FAT32)
  or 262208 (HFS+), MBR/APM unchanged, firmware bytes identical. The
  whole-disk macOS erase produced HFS+ at sector 64 with no `Apple_MDFW`, as
  designed; the vPod refuses that layout. `firmware/poc/tests/test-host-matrix.py`
  passes, including its negative cases (changed firmware, overlapping volume,
  wrong map).
- `test-drive-path.sh` now also feeds `prepare-apm` a sparse Disk Utility-style
  APM (map, free entry, HFS+ at sector 262208, free tail), checks the added
  `Apple_MDFW` entry and firmware bytes, checks the HFS+ header at the old
  offset is byte-identical, and runs the command a second time to prove it is
  idempotent. `sh -n` passes on `podium-drive`, `S90conduit` and
  `test-drive-path.sh`; `podium-emulator.c` passes `gcc -fsyntax-only` with the
  project's include paths.
- `tools/build-poc.sh` builds the runner, selector, front end and library for
  ARMv7 (Docker's Debian cross compiler), statically, with no warnings.
- `test-usb-remap.sh` passes with a 512-TD (32 KiB) large IN phase, a queued
  31-byte CBW against a 16 KiB TD followed by its data phase, a queued CBW
  against a 512-byte TD, and the existing excess-data and re-prime cases.
  The test harness records up to 128 IN writes and flags overflow instead of
  silently truncating. A bus-reset test queues a CBW with no TD, calls
  `arc_reset()`, then primes a TD and proves the old bytes are gone and a
  fresh host read is armed.
- On 2026-12-04 a Mac mounted the guest's `disk5s3` at `/Volumes/IPOD`
  (96 GiB free), wrote `Import/native-usb-test.txt`, read the same 19 bytes
  back (`md5 5a3387113226f7671bf1c548efd0edaf`), and ejected `disk5`. The
  Y2's Wi-Fi/SSH stopped answering during the preceding `fsck_hfs` and did
  not return after the eject, so the on-player copy was not re-read over
  SSH.
- `test-usb.sh`, `test-library.sh`, `test-youtube.sh`, `test-itunesdb.sh` and
  `test-games.sh` pass; the last one builds zip archives in the delivered
  `.ipg` shape, checks both layouts, one-line and pretty manifests, encryption
  reporting, missing executables, replacement, removal and a hostile archive.
  An earlier revision of `test-games.sh` also ran over SSH on the Y2 with
  BusyBox `unzip`; the parser and staging fixes have only been host-tested.
- Shell syntax of every installed script.

## Not checked

- A Windows host: no machine is enrolled, so `tools/usb-host-check.ps1` has
  not parsed a real Windows disk or run `Format-Volume`. Windows' built-in
  FAT32 formatter also stops at 32 GB, so a large vPod still needs the
  iPod-aware restore path or a large-FAT32 tool.
- A real Y2 over the cable formatted by macOS Disk Utility or by Windows. The
  matrix's Mac row is a real Disk Utility operation on a raw image; the guest
  was not booted from either formatted image, and no host mounted one.
- Finder and Music are not a finished sync path. Finder listed the vPod and a
  16 KiB file plus a WAVE round-tripped, but Music never showed the added track
  and no fresh-attach `ClearNotReadyStatus` READY line was seen. libgpod rewrote
  the database from v13 to v48; no retail firmware has been observed reading
  v48, and writing it back as v13 is the next fallback.
- The new ARC OUT phase fix and reset-queue fix (`7a15ad32b5fe8d9658179127ffcaa117`
  runner build) are host-tested but their deployment is unconfirmed: the
  deploy/restart over Wi-Fi timed out and the Y2's listener disappeared again.
  The Mac mount and small write succeeded on the runner that was active, but
  the 16 KiB write path has not been exercised on hardware. A power cycle and
  a checksum read are required.
- A Finder/iTunes database sync or a large native write. A small file was
  written and read back through the Mac mount on 2026-12-04.
- Photo display and a slideshow with real photos: the volume still carries no `Photos/Photo Database`, so the Photos menu has nothing to list. `firmware/poc/make-photos.py` writes that folder (the database, the full-resolution copies and the `Thumbs` files, from the firmware's own tags; `--selftest` checks the record sizes) but it has not been run against a player or the firmware's own reader. The VideoCore application that draws a full-screen photo is absent, so Center on a photo is only known to no longer blank the panel through the model's hold, not to show the photo.
- Video playback with real content: no movie entry and no H.264 file, so neither the panel path nor the decode cost has been measured, and the mplayer application that decodes is not emulated at all.
- Sleep and wake of the platform (a real suspend/resume); only the guest's repaint after a key is timed.
- Battery drain over a run: only instantaneous CPU and the hottest zone are recorded.
- The guest's own USB enumeration after a power cycle.
- Rockbox's USB screen and mass-storage class.
- A real Finder/iTunes/Rhythmbox sync.
- A real YouTube download: the tests use a stand-in yt-dlp, because no account
  and no network login were available here.
- Game playback: no game bundle was available, and the Classic 7G runtime does
  not exist in this tree. Only the storage and sync half is checked.
- The final `podium-games` parser/staging revision on the player's BusyBox
  shell: the player became unreachable during the restore, so only the host
  test ran after those edits.
