# What was asked for, and where it stands

A checklist across the requests that shaped this project, with the truth about
each one. "Done" means in this tree and checked at the smallest level named;
"device" means it still needs a run on the Y2, which was unreachable for this
pass.

| Ask | State | Where |
|---|---|---|
| An iPod that Finder, iTunes, the Apple Devices app and Rhythmbox can sync | Linux disk mode presents Apple's ids and the model's SCSI identity, and the database it builds parses with libgpod 0.8.3 | `podium-usb`, `docs/USB-SYNC.md`, `test-itunesdb.sh` |
| The model matching the firmware (Video 5/5.5G, Photo, Classic 6/7G, nano 3/4/5) | identity profiles, remembered per player | `podium-usb identity`, `docs/USB-SYNC.md` |
| The firmware's own USB stack on the port, with its Connected/sync screens | partial: power pins corrected (no false FireWire), connect status no longer deadlocks `USBCMD.RUN`, bridge builds | `dev_i2c.c`, `usb_bridge.c`, `dev_arc.c` — device |
| Rockbox USB storage / HID | partial: Rockbox's USB detect pin is now driven while the bridge owns the port | `usb_bridge.c` — device |
| No MTP or USB SSH while the vPod software owns the port | disk mode removes MTP and the USB network; the guest path stops the platform USB services | `podium-usb`, `podium-usbd` |
| SSH easy to turn off, Wi-Fi kept for testing | `ssh_no` (all SSH off) and `ssh_usb_no` (Wi-Fi only) as files on the card or in `/data/podium` | `S90conduit`, `docs/MODES.md` |
| One music library, no duplication, shared by every experience | files once in `Music`; iPod database through a manifest, tag tree through symlinks | `podium-library`, `--ingest`, `--views` |
| Drag-and-drop or MTP files join the iPod database | `Add-to-iPod` is ingested at every front-end start | `podium-emulator.c`, `podium-library` |
| A tag/artist/album view for the desktop and MTP | desktop-facing tree done; MTP still exports the card, not the tree | `podium-library --views`; MTP open |
| YouTube login, playlists and downloads into the library | cookies sign-in, yt-dlp downloads, ingest into the same library | `podium-youtube`, `docs/YOUTUBE.md` |
| Sync click-wheel games, encrypted or unencrypted, to the vPod | bundle install/list/verify/remove for both model layouts, tested on the host (the player's shell ran an earlier revision); launch needs the guest OS (Video today, Classic runtime not in this tree) and its FairPlay for encrypted games | `podium-games`, `docs/GAMES.md`, `test-games.sh` |
| Tags and cover art for downloaded tracks | yt-dlp with ffmpeg embeds both; without ffmpeg the M4A stream is still playable | `podium-youtube` |
| Rockbox and its forks reading the same music | the manifest supplies the same volume to both guests; forks untested | `vdisk.c`, device |
| Flashable package with the iPod software, Rockbox and radio firmware | builder and inputs documented; ARM programs now have a reproducible build | `firmware/INPUTS.md`, `tools/build-poc.sh` |
| Everything needed to pre-build on a fresh machine | cross compiler via Docker, build script, optional yt-dlp fetch | `tools/build-poc.sh`, `fetch-youtube-tools.sh` |
| Iridium rename, desktop session, app launcher, Reborn | not in this repository; those trees are separate | — |
| EQ, clicker, brightness, microphone in the guest | existing device models, unchanged in this pass | `firmware/runner/` |
| Performance: faster hooks, threads, AOT | unchanged in this pass | `docs/RUNTIME-HAL.md`, `docs/MODES.md` |
| Mac-formatting a vPod and hiding retailOS until FAT32 | not done | open |

## Checked in this pass

- `tools/build-poc.sh` builds the runner, selector, front end and library for
  ARMv7 (Docker's Debian cross compiler), statically, with no warnings.
- `test-usb.sh`, `test-library.sh`, `test-youtube.sh`, `test-itunesdb.sh` and
  `test-games.sh` pass; the last one builds zip archives in the delivered
  `.ipg` shape, checks both layouts, one-line and pretty manifests, encryption
  reporting, missing executables, replacement, removal and a hostile archive.
  An earlier revision of `test-games.sh` also ran over SSH on the Y2 with
  BusyBox `unzip`; the parser and staging fixes have only been host-tested.
- Shell syntax of every installed script.

## Not checked

- Anything on the player: no SSH route during this pass.
- The guest's own USB enumeration with the corrected connect order.
- Rockbox's USB screen and mass-storage class.
- A real Finder/iTunes/Rhythmbox sync.
- A real YouTube download: the tests use a stand-in yt-dlp, because no account
  and no network login were available here.
- Game playback: no game bundle was available, and the Classic 7G runtime does
  not exist in this tree. Only the storage and sync half is checked.
- The final `podium-games` parser/staging revision on the player's BusyBox
  shell: the player became unreachable during the restore, so only the host
  test ran after those edits.
