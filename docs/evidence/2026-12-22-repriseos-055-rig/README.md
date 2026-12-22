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
Playlists, and Search has no detail. The second pass below ran that build.

## Second pass, 10:00-10:45Z: playback, USB Debug, the YouTube Music fix

Same runner (`runner-host.audiofix`, md5 `f0a20e06`), same 0.5.5 body. Inputs
went through `gs-seq.sh` (in this folder), which sends a whole sequence inside
the VM in one go. It starts with Hold on, then off, because the guest dims
after about 10 s idle and then drops the first input that follows.

| Frame | Shows |
| --- | --- |
| `07-lock-screen-then-main-menu.png` | Hold on brings up the lock-screen extension's clock ("Switch Hold off to unlock"); Hold off returns to the menu |
| `08-settings-end.png` | Clicker `Both`, CFW Info, Update RepriseOS, USB Debug, Reset Settings |
| `09-usb-debug.png` | USB Debug opens its own page: Debugging `Off`, "Ignores Debug Requests" |
| `10-youtube-music-fixed.png` | The rebuilt YouTube Music: Liked Music and Playlists read `Sign in first`, Search has no detail |
| `11-extras.png` | Extras: Apps, Extensions, YouTube Music |
| `12-standby-clock.png` | The idle clock with a play mark and the battery |
| `13-now-playing-with-extensions.png` | Test Tone Waltz plays, 0:07 then 0:35 |

**Music plays with 0.5.5 and the 18 packages.** The track is
`ra-tracks/POD0001.MP3` (1,081,644 B), RMS -13.98 dB and peak -8.21 dB
decoded by ffmpeg. The guest PCM is a 10 s window taken 14 s after Select:

| Disk | Extensions | Decode jobs | Guest PCM |
| --- | --- | --- | --- |
| `ra-gap-afix.img` (the morning's disk, md5 `dd196f42`) | none | 1340 | RMS -20.00 dB, peak -14.24 dB |
| the same plus `/Reprise` (18 packages, release file) | 18 | 1415 | RMS -20.00 dB, peak -14.24 dB |
| `make-firmware-disk.py --minimal-data` (the player's layout), that library and the release file | 18 | 1430 | RMS -20.00 dB, peak -14.24 dB |

The PCM is 6.02 dB below the source, the guest's volume at 128 of 256, which
is the same gain the morning's run measured. The windows were compared by
level only, not sample by sample.

**A library that lists songs but plays none.** Copying `iPod_Control` from
the rig image `reprise-audio.img` (12-20) gave `3 Songs`. Arpeggio Run and
Test Tone Waltz then sat at 0:00 with no decode jobs and the PCM all zero
(`15-silent-12-20-library.png`). That happened with and without `dsp.rvx`, and
with the 0.5.1 body. The same MP3 bytes play from the morning's library, and
the database paths match the files, so the fault is in that database's track
records. Neither a release nor a sync writes it; its cause was not chased.

**0.5.1 body with the 2.21 packages.** The previous body (md5 `cf03a063`)
with the new set reached RepriseOS's own error screen
(`14-051-body-crash.png`, report `BF9CAA55.TXT`). The session ended before
the report was written. No build ships that pairing.

**Rig input, recorded and not changed** (the wheel code needs the owner):
- After a button press, or when the direction reverses, the first notch is
  often lost.
- Notches closer than about 1 s can move extra rows.
- Menu from YouTube Music and from USB Debug went to the main menu twice,
  while Menu from Stopwatch went back one level. It is not known whether the
  guest or the rig's input caused this.
- A misplaced Select opened Screen Lock's New Combination page. Menu left it
  with no combination set.

## Third pass, 10:25-11:20Z: Extras > Extensions

The Extensions screen opens (`16-extensions-before.png`) with two faults an
owner would see on a freshly set-up player:

- **"Installed: None yet" with 18 packages loaded.** The app lists
  `installed.txt` from its own data folder. The guest makes an extension's
  folder only when that extension first saves something: after the app was
  opened, the volume had `/Reprise/Data/Extensions/` folders for
  album-artists, appearance, equalizer and playback-queue only. Iridium's sync
  wrote the list only into an existing folder, and returned early on an
  up-to-date set before the list, so the list was never written.
  `iridium-reprise-sync` now makes the folder when the app is installed and
  refreshes the list on every run, rewriting it only when it changed;
  `iridium-reprise-update.sh` makes the folder too.
- **The caption was cut to "Install, remove,".** The pane shows one line;
  "Customize Main Menu" (19 characters) fits, "Install, remove, update" (23)
  did not. It now reads "Add or remove" (`17-extensions-caption-fixed.png`).

Checked on the rig with the real tool: `iridium-reprise-sync ensure` ran
against the rig image's FAT volume, mounted in the VM, which had no `Data`
folder (18 packages and the body installed, `fsck.fat -n` clean, a second run
took the up-to-date path). Booted on that volume, the app reads
"Installed: Choose to remove" and "Last answer: 18 extensions installed"
(`18-extensions-list-written.png`). The installed list showed raw lines
(`ext:album-artists.rvx`); it now shows the package id (`album-artists`) and
marks game folders "Game" (`19-installed-names.png`). The game row itself
was not reached on screen: the scroll after the Select was lost. Host test
`firmware/poc/tests/test-reprise-body.sh`: 13 checks pass on macOS and under
BusyBox in the ARM container, and the three list checks fail on the previous
sync tool.

`extension-manager.rvx` 0.2.1 (2704 B) was built with the SDK 2.21 toolchain,
`-Werror` clean. Its one warning (the `Installed` literal in a dynamic list
row) predates this change. `reprise-update.rvx` and `youtube-music.rvx` came
out byte-identical from the same build.

Also seen: one Select on an installed row queues its removal with no
confirmation. Iridium removes it only when its RepriseOS extensions tool
runs, so nothing is deleted at once.

**Rig input in these sessions** (not changed; the wheel code needs the owner):
after a Select, the next 15-20 s of input often did nothing, then a few
notches landed late. 2.5 s between notches moved nothing twice in one session
while 1.8 s moved one row each. An explicit press and release did not open a
row either. The Update RepriseOS request was not tried for that reason: its
row is two above Reset Settings, and a late Select there is not a risk worth
taking.

## Not verified

- On the player, with a camera, or beside the real Classic.
- The Update RepriseOS request round trip (see the rig input note above).
- The game row of the installed list on screen, and a removal request end to
  end.
- The YouTube Music pane picture: the `apps` bitmap the entry names may not
  exist in the 0.5.5 core.
- Audio heard in the air: everything here is the runner's PCM file, at no
  volume, with no microphone. AAC and the M4V were not played.
