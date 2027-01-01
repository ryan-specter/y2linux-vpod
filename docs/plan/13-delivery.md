# Delivery: the replacement an owner can download and use

Status: 2026-12-14. This page states what ships, what it runs, how it is
installed and recovered, and what each claim rests on. It is the page a release
is judged against.

"Replacement for an iPod Classic" is a product claim. It means: the owner's
library syncs, every format in the library plays, the games run, the wheel feels
right, the clock is right, the radio works with the remote, and a Mac or a PC
sees the same iPod it saw before. Nothing below is optional for that claim.

## 1. What the download is

| Artifact | Contents |
|---|---|
| `y2-ipod-classic-<version>.zip` | flashable system image, guest HLE runtime, HAL, selector, shared library, recovery |
| `firmware/` in the zip | the guest images the owner is licensed to use, checksummed and patchable in place |
| `SHA256SUMS` + `manifest.json` | every file, its size, its hash, the build inputs |
| `RECOVERY.md` | restore to stock, restore to the previous release, restore from SD |

The zip never contains a decrypted Apple image. The owner supplies the firmware
they already own; the builder records its hash and refuses a mismatched build
unless the patch set is removed (`11-hal-contract.md` §4).

**Single-firmware apps (owner, 2026-12-31):** only Y1/Y2 get flashable
firmware-specific Iridium builds and single-firmware packaged Reborn apps
(RepriseOS, Rockbox). All other UI hosts ship multi-firmware vPod emulator
builds from the shared code, with iOS/Android parity wherever the hardware
fits (`docs/PLATFORMS.md`).

## 2. Install and recovery

| Path | Steps | Proof |
|---|---|---|
| First install | SP Flash Tool folder, or MTKClient script; writes BOOTIMG, RECOVERY, ANDROID, USRDATA only | flashed on a spare Y2; boots; SSH answers |
| Update | signed package on the card or over the network | update, then roll back |
| Recovery, no computer | SD card image restores the last good system | restore from SD on a wiped player |
| Back to stock | documented image and steps, data preserved where possible | one owner unit returned to stock |
| Factory reset | refuses to erase the guest firmware bytes; keeps the library if asked | reset then boot |

A recovery that needs a working guest is not a recovery. The selector and the
recovery image are independent of every guest.

## 3. Firmware matrix (what runs)

| Family | Identity | Status target |
|---|---|---|
| Retail iPod OS 2.0.5 | Classic 6G/7G | boots, plays, syncs, games, video, photos, radio |
| RepriseOS | retail base + payload | boots, extensions, no crash |
| Rockbox `ipod6g` | Classic | boots, plays, USB storage, theme, radio, plugins |
| Rockbox `ipodvideo` | Video 5G/5.5G on the PP5022 machine | boots, plays, video |
| PodBox / RockPod | Rockbox forks | boots, named fork features |
| Unknown / future | anything written to the silicon's contracts | boots to its own UI, no patch |

The last row is the real goal: the HAL is judged by a firmware it has never seen.
`04-retail-and-reprise-internals.md`, `03-rockbox-internals.md` and
`02-firmware-matrix.md` hold the per-family detail.

## 4. Media

| Need | Owner | Proof |
|---|---|---|
| MP3, AAC-LC, ALAC, WAV, AIFF, Audible on retail | the guest's DSP job path | one file per codec, microphone pass |
| Same on Rockbox | the guest's CPU decoder | same |
| H.264 video, retail | the guest's player + the host plane | three movies with sound and seek |
| H.264 on Rockbox | mpegplayer | one movie |
| JPEG/PNG photos, slideshow | the guest's photo path | 100 photos, no black frame |
| FLAC, Ogg, Opus | Rockbox only | named as unsupported on retail |
| Protected AAC | FairPlay keys from a real device only | refused cleanly without them |
| Gapless, crossfade | the guest's own setting | album boundary has no gap |

No host decoder replaces a path the guest can already play. A host decoder is
only for a plane the guest exposes (`HAL-INTEGRATION.md` §3), which is how video
reaches the panel without a host UI.

## 5. Games

| Need | Contract |
|---|---|
| Encrypted `.ipg` titles | the guest OS checks the signature; we do not bypass it |
| Input | the fliwheel ABI: 256 ring, bit 30, four sectors, four taps |
| Saves | through the guest's own files |
| eApps | a signed homebrew eApp runs from Extras |
| Spore Origins | crash root-caused; the game plays |

A decrypted loader is not shipped. The four shipped titles, Asphalt 4, Tetris,
Phase and Spore, are the regression set.

## 6. Sync

| Host | Path | Proof |
|---|---|---|
| macOS Finder / Music | guest passthrough, no impersonation | one track, then a playlist, then the full library |
| Windows Apple Devices / iTunes | same | one real sync; the 32 GB format limit documented |
| Linux (Rhythmbox, gtkpod) | same | one sync |
| Rockbox storage | guest stack on the bridge | mount, round-trip, eject |

The ladder is L0-L6 in `05-sync-and-library.md`. A file write is not a sync. A
sync ends with the guest playing the new track, the play count written back, and
the library intact after a reboot.

## 7. Input, time, power: the three things an owner notices first

| Feature | Acceptance |
|---|---|
| Wheel | a slow finger moves the volume **1 px at a time**, monotonic, no bounce; one detent moves one row; 8 zones plus diagonals on camera |
| Touch | a finger on the ring scrolls and wakes the panel, and does not click; taps work in all four games |
| Buttons | Center/Menu/Prev/Next, hold switch, 100 ms early admission near the ring |
| Clock | the Clock screen and the AOD show the host's local time after a cold boot, after a resume, and with the network down |
| Battery | gauge, bolt and charger screen agree with the pack; no "Connect to Power" beside a full pack |
| USB toggle | on by default; off gives charger-only and a usable guest; on gives the guest's own USB screen |

The wheel numbers are compared unit by unit against a recorded real Classic
sweep. "Feels right" is not the gate; "same counts" is.

## 8. Radio and accessories

| Item | Acceptance |
|---|---|
| Radio Remote | the guest's Radio menu opens, tunes, seeks, shows RDS |
| Car stereo / dock | the head unit's handshake completes; audio and controls work |
| Line-out | the accessory gets the same PCM, not a re-mix |
| Authentication | a demanding accessory is refused cleanly, not half-connected |

## 9. Release gates

A release ships only when all of these are dated and linked:

1. The 30-minute "iPod tour" on camera: every top-level menu, every built-in app,
   a game, a video, a photo, radio, sleep, charge.
2. Ten minutes of audible music on speaker, jack and Bluetooth.
3. One full library sync plus a reboot, on two host operating systems.
4. Ten power-off/exit cycles that return to a live selector.
5. The coverage gate passes for retail, RepriseOS and Rockbox 6G.
6. The reference boot passes: no hooks, no patches, no PV page.
7. `tools/hwmap check` passes; the hole table has no unowned row.
8. Every claim in this page has an evidence path and a date, or is marked
   "not verified".

## 10. What is not in the download

- No Apple code, no decrypted image, no FairPlay keys.
- No host-drawn iPod UI and no substitute menu.
- No second LUN, no AFC/usbmuxd, no iOS lockdown service: a Classic has none.
- No per-firmware patch set required for core function.
- No feature that only works while an accelerator is on.
