# Iridium

Iridium is a modular Linux distribution for the Innioasis Y2, built on
**Y2Linux** and including **Reborn** (credited on the Iridium boot splash and
in **Settings > About this player**). One flash gives the player three
experiences, chosen from the Iridium menu:

- **iPod systems.** The iPod software (iPod Video 1.3), stock Rockbox and the
  Rockbox builds PodBox and RockPod, run natively by the vPod runtime: the
  iPod software runs on the Y2's own CPU and Linux serves its disk, panel,
  audio, wheel, battery and USB. Each Rockbox build keeps its own settings;
  the music is shared.
- **Reborn**, the Y2's own music player, which also plays the iPod drive's
  music.
- **Desktop**, a small LXDE-style desktop (Openbox, PCManFM, LXTerminal,
  Rhythmbox) on the 480x360 panel, driven by the wheel or over VNC, where the
  iPod drive is a syncable iPod.

Only one experience runs at a time, so each one has the whole player.

## The Iridium menu

| Row | What it does |
|---|---|
| iPod, Rockbox, PodBox, RockPod | start that system; hold Menu 2 s inside it to come back |
| Reborn | the Y2's own player |
| Desktop | asks for the account and password, then starts the desktop |
| Tools | Wi-Fi, Bluetooth, Wireless audio (AirPlay, DLNA, Cast), System self-repair (`iridium-repair`) |
| Settings | Brightness, Click, start the last system at power-on, SSH on/off and login, Gemini AI, remote desktop (VNC), desktop password, About |
| Help | buttons, rescue, what each system is |

Left and Right held together inside an iPod system open the Wi-Fi, Bluetooth
and audio menu over it. In **Desktop** and the Iridium menu, Volume+/Volume-
adjust ALSA `Master` volume cleanly; inside **iPod / Rockbox (vPod)** mode,
Volume+/Volume- act as click-wheel steps so Now Playing volume and menus work
directly from the side buttons. The guest's own volume is the player's volume:
full volume is unity at ALSA `Master` (the guest's PCM is not scaled) and its
bottom step is silent, so retail OS, Rockbox and the Linux side never disagree.

## Gemini Voice, AI, and Developer Shell

The LXDE desktop includes Node.js 24 (`nodejs`), `npm`, `@google/gemini-cli`
(`gemini` on `/opt/apps/npm-global`), `iridium-ai`, and the static C service
`iridium-voice` (< 5 MB RSS). Connect a Google AI Studio API key or Google
OAuth 2.0 account via the desktop **Gemini Voice & AI** launcher or
`http://<player-ip>:7420/setup` (Companion Web UI), then dictate verbatim text
into browsers/editors or let Gemini synthesize safe Alpine shell commands in
`LXTerminal`. Note that upstream `freebuff` only ships 64-bit (`x64`/`arm64`)
binaries; on 32-bit ARMv7 (`armv7l`), the `freebuff` wrapper points to local
`gemini` CLI or `IRIDIUM_FREEBUFF_HOST` SSH. See [docs/GEMINI-VOICE.md](docs/GEMINI-VOICE.md).

## The iPod drive and USB

The SD card's second partition is a whole iPod disk (the vPod drive). While
an iPod system runs, the USB port is that iPod's: a computer sees an iPod
(Apple's USB identity) and nothing of Linux, and syncs it as an iPod. When
no iPod system runs, the computer gets MTP (the SD card) instead. Reborn and
the desktop see the iPod drive's music through Linux.

## SSH, MacBook / Finder USB Bridge Debugging, and Testing

SSH is off in a fresh install. Turn it on in Settings > SSH, or delete the
file `ssh_no` from the SD card over MTP (or from the iPod drive in disk mode).
Wi-Fi SSH keeps working while an iPod system has the USB port.

To debug iTunes/Finder USB syncing on a connected MacBook Air M1 over Wi-Fi SSH
without disturbing the USB port:

```sh
ssh root@<player-wifi-ip> '/usr/share/podium/bridge-session.sh & tail -f /data/podium/logs/usb-bridge.log'
```

Also inspect `/var/log/podium-usb.log` (`usb_bridge` trace) from the moment
Finder enumerates the virtual controller. `iridium-testkeys` presses the
player's buttons from a script for automated tests over SSH.

## Flashing

`firmware/make-flash-package.py` builds the flash folder and zip for SP Flash
Tool and mtkclient from the Y2Linux release, the iPod software, the Rockbox
zips and the desktop's root. It writes only BOOTIMG, RECOVERY, ANDROID and
USRDATA. See [docs/IRIDIUM-FLASH.md](docs/IRIDIUM-FLASH.md).

## Read next

| | |
| --- | --- |
| [AGENTS.md](AGENTS.md) | Binding rules for everyone working here, the device lock, the handoff log |
| [PRODUCT.md](PRODUCT.md), [DESIGN.md](DESIGN.md) | Who Iridium is for, and how its screens look |
| [docs/DESKTOP.md](docs/DESKTOP.md) | The desktop, the wheel pointer, the iPod drive in Linux |
| [docs/GEMINI-VOICE.md](docs/GEMINI-VOICE.md) | Gemini Voice/AI companion, Google OAuth/API key, Node/npm/`gemini` CLI, volume keys |
| [docs/UPDATES.md](docs/UPDATES.md) | Update channel, splash credits, modular overlay & `iridium-repair` |
| [docs/MODES.md](docs/MODES.md) | Every mode, file switch and recovery path |
| [docs/USB-SYNC.md](docs/USB-SYNC.md) | USB identities, host matrix, shared library views |
| [docs/YOUTUBE.md](docs/YOUTUBE.md) | YouTube and YouTube Music download and library ingest |
| [docs/GAMES.md](docs/GAMES.md) | Click-wheel game bundles and model layouts |
| [docs/COVERAGE.md](docs/COVERAGE.md) | Status matrix of requested features and tests |
| [docs/RUNTIME-HAL.md](docs/RUNTIME-HAL.md) | How the runtime connects the iPod software to Linux |
| [docs/SYSTEM-MODEL.md](docs/SYSTEM-MODEL.md) | The technical model of both platforms |
| [firmware/poc/README.md](firmware/poc/README.md) | Building and deploying each program (`tools/build-poc.sh`) |

## Status (2026-12-01)

Working on the player: the Iridium menu and settings, the iPod software with
music from the iPod drive (real-time audio), Rockbox and its builds, Reborn,
the desktop with its login, wheel pointer, VNC and Rhythmbox seeing the iPod
drive, the USB port following the experience, Wi-Fi SSH, DLNA audio to a TV.
In progress: the iPod software's own USB connection screens (the computer
currently gets Linux's disk mode with the iPod's identity), Rockbox playback
speed, AirPlay receiver discovery, the drive tools (format, updates over
Wi-Fi). The Classic 6G/7G software is encrypted and not supported.

The workspace also holds reference material that informed this work. It is
engineering input only and is never named in our files; see the first rule in
[AGENTS.md](AGENTS.md).
