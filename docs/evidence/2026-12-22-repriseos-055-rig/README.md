# RepriseOS 0.5.5 and the SDK 2.21 extension set on the rig (2026-12-22)

**Terminal only: the Y2 is offline.** These are frames from the runner's own
frame pipe on the rig (the Colima VM, `runner-host.audiofix`, the production
S5L8702 machine model), not camera frames. No real iPod Classic was compared.

## What ran

- Body: the tracked `firmware/guest/classic-2.0.5/reprise.bin`, the RepriseOS
  0.5.5 release file (md5 `b090a433`, sha256 `1a172158...`), as assembled
  from the 2.0.5 OS and the signed release recipe.
- Disk: `tools/make-firmware-disk.py --minimal-data --rvx
  firmware/guest/classic-2.0.5/extensions` (18 packages), plus
  `/Reprise/Firmware/reprise.bin` on the data volume, as
  `iridium-reprise-sync` installs it on the player.
- Session: `rig/game-session.sh DISK 900`, keys through `rig/gs-key.sh`.
  Select is the single-byte click (a space). A `C`/`c` pair sent 80 ms apart
  did nothing at first and was applied later, which is how the UI ended up in
  Spanish.

## What was seen

| Frame | Shows |
| --- | --- |
| `01-language.png` | The 0.5.5 core boots to its own Language screen |
| `02-main-menu.png` | Main menu with `Notas voz` (the voice-memos extension) |
| `03-settings-end.png` | Settings ends: Clicker `Ambos` (clicker-modes), CFW Info, **Update RepriseOS** (our SDK 2.21 build), **USB Debug**, Reset Settings |
| `04-extras.png` | Extras lists **Extensions** and **YouTube Music** (our SDK 2.21 builds); the clock reads 22 Dic. 2026 |
| `05-youtube-music-row.png` | The row's pane caption is the run-time text `Not signed in`; the pane has no picture |
| `06-youtube-music.png` | YouTube Music opens: Account / Sign in, Liked Music, Playlists / Sign in first, Search |

No `FATAL`, data abort or software reset in the run log.

Fixed after this run: Liked Music and Search repeated their own label as the
detail. Liked Music now reads `Sign in first` while signed out, like
Playlists, and Search has no detail. That build has not been run on the rig.

## Not verified

- On the player, with a camera, or beside the real Classic.
- The Extensions screen itself, and the Update RepriseOS request round trip.
  A burst of detents overshot onto Stopwatch, which was only viewed and then
  left with Menu.
- The YouTube Music pane picture: the `apps` bitmap the entry names may not
  exist in the 0.5.5 core.
- Audio: the session wrote the guest's PCM to a file, and no track was played.
