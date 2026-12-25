# Iridium

Iridium is a modular Linux distribution for the Innioasis Y2, built on
**Y2Linux** and including **Reborn** (credited on the Iridium boot splash and
in **Settings > About this player**). One flash gives the player three
experiences, chosen from the Iridium menu:

> **Visual feature tour and current Y2/VM status:** See
> [docs/FEATURES-AND-PROGRESS.md](docs/FEATURES-AND-PROGRESS.md) for
> screenshots, architecture diagrams, controls, and what is verified on real
> Y2 hardware versus the VM rigs, or open the interactive mini-sites hub at
> [www/index.html](www/index.html) (hosted at
> [ryan-specter.github.io/y2linux-vpod](https://ryan-specter.github.io/y2linux-vpod/)).

## iPod Classic firmware releases for the Innioasis Y2

Iridium and vPod are for running your choice of iPod Classic firmware on the Innioasis Y2. These are the preview releases for each firmware flavour. Each release carries the same `rom_y2.zip` package for Innioasis Updater. RepriseOS and Rockbox are recommended for most people and come first. PodBox and RockPod are forks, iPod classic is the stock Apple firmware, and Iridium Full is at the bottom for developers and tinkerers.

- [RepriseOS (recommended) 0.5.5](https://github.com/y1-community/repriseos-vpod/releases/tag/0.5.5)
- [Rockbox (recommended) 4.0](https://github.com/y1-community/rockbox-vpod/releases/tag/4.0) - the stable iPod Classic Rockbox firmware and the most feature-complete and stable Rockbox port for the Y2
- [PodBox (fork) 26.12.19](https://github.com/y1-community/podbox-vpod/releases/tag/26.12.19)
- [RockPod (fork) 5.5](https://github.com/y1-community/rockpod-vpod/releases/tag/5.5)
- [iPod classic 2.0.5](https://github.com/y1-community/ipod-classic-vpod/releases/tag/2.0.5)
- [Iridium Full (developers and tinkerers) 0.9.0](https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0)

All six flavours and their download links are also listed in the [How to get it](https://ryan-specter.github.io/y2linux-vpod/get/) page.

**Video playback.** The 24 December RepriseOS preview fixes movie playback and scrubber seeking, confirmed on the Y2: play, pause and resume, replay, and seeking with the scrubber OSD. Holding Next/Previous recovery on RepriseOS remains a follow-up. Rockbox 4.0 plays MPEG-1 video with sound and held Previous/Next seek, confirmed on the test bench; Y2 playback is not yet measured. See [What works tonight](https://ryan-specter.github.io/y2linux-vpod/progress/) and the [RepriseOS Y2 evidence](docs/evidence/2026-12-24-video-swarm/repriseos-y2/README.md) / [Rockbox rig evidence](docs/evidence/2026-12-24-video-swarm/rockbox-video/README.md).

**Quick Menu on every firmware.** Hold **Menu/Back** and **Select/OK** together at any time, on any screen, to open the Quick Menu. It has Bluetooth, Wi-Fi and Audio Output settings. The Bluetooth and Wi-Fi Rockbox add-ons are a work in progress; the Quick Menu still works on Rockbox, PodBox and RockPod. Rockbox copies music as files over USB like any MP3 player, without iTunes. Themes from [themes.rockbox.org](https://themes.rockbox.org/index.php?target=ipod6g) install by copying the theme's `.rockbox` contents into the player's `.rockbox` folder.

**Power and Hold.** The Y2 has no separate Hold switch. A short press of **Power** turns Hold on or off on a lit screen. Hold on ignores the wheel, buttons and Quick Menu, but music keeps playing; press Power again to unlock. On a dark screen, Power only wakes the screen, so if Hold was on, press Power again to unlock. Hold Power for about 10 seconds to restart the Y2.

> **Credits and licences.** The vPod runner (`firmware/runner/`) builds on the
> research, findings, and code of **qemu-ipod-classic** (David Montero Crespo,
> GPL-2.0), **retailos-y1** (spirk0, GPL-2.0), **fliwheel** (xXJSONDeruloXx,
> GPL-3.0), and **clicky** (daniel5151), with `firmware/runner/` derived from
> the native runner of retailos-y1 (`licenses/GPL-2.0.txt`). We also thank
> **Chikuma** (manz) for clean-room documentation of the iPod classic’s
> hardware and firmware, and **Hemant Kumar** for reverse engineering the
> Mikey headphone remote and microphone chip and writing its Rockbox driver.
> `repriseOS-extensions/` and the RepriseOS guest files are GPL-3.0 work by
> lgreitis and the RepriseOS contributors. Every third-party file, its authors
> and its licence are listed in `licenses/THIRD-PARTY.md`.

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
| iPod, Rockbox, PodBox, RockPod | start that system |
| Reborn | the Y2's own player |
| Desktop | asks for the account and password, then starts the desktop |
| Tools | Wi-Fi, Bluetooth, Wireless audio (AirPlay, DLNA, Cast), System self-repair (`iridium-repair`) |
| Settings | Brightness, Click, start the last system at power-on, SSH on/off and login, Gemini AI, remote desktop (VNC), desktop password, About |
| Help | buttons, rescue, what each system is |

Hold **Menu/Back** and **Select/OK** together inside any iPod system to open the Iridium Quick Menu over it. This works at any time on every firmware: iPod classic, RepriseOS, Rockbox, PodBox and RockPod. It has Bluetooth, Wi-Fi, Audio Output, USB and Advanced. Press **Menu/Back** to close it. The Bluetooth and Wi-Fi Rockbox add-ons are a work in progress. In **Desktop** and
the Iridium menu, Volume+/Volume-
adjust ALSA `Master` volume cleanly; inside **iPod / Rockbox (vPod)** mode,
Volume+/Volume- act as click-wheel steps so Now Playing volume and menus work
directly from the side buttons. The guest's own volume is the player's volume:
full volume is unity at ALSA `Master` (the guest's PCM is not scaled) and its
bottom step is silent, so retail OS, Rockbox and the Linux side never disagree.

## Gemini Voice and Iridium AI

The LXDE desktop includes `iridium-ai` and the native `iridium-voice` service.
Connect a Google AI Studio API key via the desktop **Gemini Voice & AI**
launcher or `http://<player-ip>:7420/setup` (Companion Web UI), then dictate
verbatim text into browsers/editors or let Gemini synthesize safe Alpine shell
commands in `LXTerminal`. The Google Gemini CLI and its browser login are not
installed; `freebuff` offers the native AI client or an
`IRIDIUM_FREEBUFF_HOST` SSH bridge. See [docs/GEMINI-VOICE.md](docs/GEMINI-VOICE.md).

## The iPod drive and USB

The SD card's second partition is a whole iPod disk (the vPod drive). While
an iPod system runs, the USB port is that iPod's: a computer sees an iPod
(Apple's USB identity) and nothing of Linux, and syncs it as an iPod. When
no iPod system runs, the computer gets MTP (the SD card) instead. Reborn and
the desktop see the iPod drive's music through Linux.

## SSH, MacBook / Finder USB Bridge Debugging, and Testing

SSH is off in a fresh install and logs in with a username and password (no
key needed; **Settings > Remote Access > Show Login** shows the address and
password). **SSH over Wi-Fi** and **SSH over USB** turn each interface on or
off independently. **While iPod Runs** keeps Wi-Fi SSH up when a guest owns
the USB port. Deleting the file `ssh_no` from the SD card over MTP (or from the
iPod drive in disk mode) also turns both on. The Wi-Fi listener is separate
from USB, so only USB SSH goes away while a guest runs unless **While iPod
Runs** is on. Images built with `--ssh-on` keep SSH on by default; `ssh_on`
overrides the gate.

To debug iTunes/Finder USB syncing on a connected MacBook Air M1 over Wi-Fi SSH
without disturbing the USB port:

```sh
ssh root@<player-wifi-ip> '/usr/share/podium/bridge-session.sh & tail -f /data/podium/logs/usb-bridge.log'
```

Also inspect `/var/log/podium-usb.log` (`usb_bridge` trace) from the moment
Finder enumerates the virtual controller. `iridium-testkeys` presses the
player's buttons from a script for automated tests over SSH.

## Automated testing

`tools/test-all` runs every host test, cross-builds the ARM programs when a
source file changed, and performs a read-only health check over SSH when a
player is reachable. It writes per-test logs and a JSON report under
`firmware/.cache/tests/`, and `--watch` reruns automatically after each edit.
It never takes the device lock or changes the guest, USB or platform state.
See [docs/TESTING.md](docs/TESTING.md).

## Flashing

`firmware/make-flash-package.py` builds the flash folder and zip for SP Flash
Tool and mtkclient from the Y2Linux release, the iPod software, the Rockbox
zips, the desktop's root and the reviewed radio firmware. It writes only
BOOTIMG, RECOVERY, ANDROID and USRDATA. See
[docs/IRIDIUM-FLASH.md](docs/IRIDIUM-FLASH.md).

Flash first. The flash leaves the microSD card as it is. Put the card in if it
is out, then follow the first-start questions. Wi-Fi is optional: Select is
**Choose a Network**, Menu is **Don't connect**. If the player offers newer
iPod software, Menu is **Use this version**. A failed download offers
**Try Again**. To run those questions again later, open Settings, Reset,
**Set up again**. That keeps the music. The longer owner guide is
[docs/PREVIEW.md](docs/PREVIEW.md).

### Targeted builds

`firmware/iridium-build.py` (and its local GUI, `firmware/iridium-build-gui.py`)
builds a package for one experience instead of the full selector: `ipod`,
`rockbox` or `desktop` boots straight into that system, keeps the Iridium menu
for radio, networking, USB and SSH, and offers only **Restart <firmware>**.
A firmware porter can pass an IPSW or a decrypted, unpacked OS/firmware pair
and their own 4:3 240p–360p boot splash. Every package still carries the
Wi-Fi, Bluetooth and FM firmware in its first-boot seed. See
[docs/EXPERIENCES.md](docs/EXPERIENCES.md).

Current image: `firmware/out/iridium-9353-guide/`
`Iridium-1.0.0-beta.9.3.53-r4-first-flash.zip` (SHA-256 `67feea7d…`). It
carries Wi-Fi, Bluetooth and FM firmware in its first-boot seed, so a newly
flashed player does not need a `system.img` copy. It also bundles the verified
ARM `yt-dlp` at `/data/podium/bin/yt-dlp`, so YouTube downloads work without a
separate install (`ffmpeg` remains optional for conversion and cover art).

## Develop your own firmware

There are three ways to make custom firmware for the Innioasis Y2: start from an
Android base firmware, fork [Y2Linux](https://github.com/SchulzCode/Y2Linux) as a
Linux base (or fork Iridium if you want its selector, desktop and vPod), or take
your iPod Classic firmware (RepriseOS, RevisionOS, Rockbox, a Rockbox fork or an
iPod Classic 2.0.5 build) and run it in Iridium + vPod.

For the iPod Classic route, clone this repository and load the developer skill for
the task in `.agents/skills/` (`y2-ipod-firmware`, `y2-iridium-lab`,
`y2-firmware-extensions`, `y2-firmware-release`; mirrored in `.claude/skills/` for
Claude Code). The skills cover building a flavour-specific package for a Y2,
testing it on your player over SSH from Iridium Full or building it blind, writing
RepriseOS/RevisionOS extensions and Rockbox add-ons with their Linux half, and
releasing `rom_y2.zip` on your own repository. Start with
[docs/DEVELOPERS.md](docs/DEVELOPERS.md).

Every improvement, bug fix or performance enhancement found while testing a firmware
is checked for whether it benefits any firmware, and if it does it goes upstream as a
firmware-agnostic PR to `ryan-specter/y2linux-vpod` (`AGENTS.md` rule 2c). A fix for a
new or untested firmware must never regress a firmware where the feature already
works. Publishing and the optional, recommended listing in Innioasis Updater follow
the developer process at <https://innioasis.app/developers.html>.

## Read next

| | |
| --- | --- |
| [AGENTS.md](AGENTS.md) | Binding rules for everyone working here, the device lock, the handoff log |
| [docs/DEVELOPERS.md](docs/DEVELOPERS.md) | Three Y2 development paths, the upstream PR rule, AI agent skills, extensions, packaging and Innioasis Updater listing |
| [docs/plan/](docs/plan/README.md) | The plan of record: mental model, gated plan, firmware and sync surveys, validation lab, agent protocol |
| [PRODUCT.md](PRODUCT.md), [DESIGN.md](DESIGN.md) | Who Iridium is for, and how its screens look |
| [docs/USB-ACCESS.md](docs/USB-ACCESS.md) | One owner of the USB port, a guest's exclusive access, and what each presentation needs on the wire |
| [docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md) | The novel mechanisms in plain language: the compatibility layer, USB modes, one library, graphics |
| [docs/DESKTOP.md](docs/DESKTOP.md) | The desktop, the wheel pointer, the iPod drive in Linux |
| [docs/GEMINI-VOICE.md](docs/GEMINI-VOICE.md) | Gemini Voice/AI companion, Google OAuth/API key, Node/npm/`gemini` CLI, volume keys |
| [docs/UPDATES.md](docs/UPDATES.md) | Update channel, splash credits, modular overlay & `iridium-repair` |
| [docs/MODES.md](docs/MODES.md) | Every mode, file switch and recovery path |
| [docs/EXPERIENCES.md](docs/EXPERIENCES.md) | Single-system packages, the builder and GUI, custom splash, firmware porting |
| [docs/USB-SYNC.md](docs/USB-SYNC.md) | USB identities, host matrix, shared library views |
| [docs/USB-IP-LINK.md](docs/USB-IP-LINK.md) | USB/IP runbook: export the physical port, import on another machine, current blockers |
| [docs/YOUTUBE.md](docs/YOUTUBE.md) | YouTube and YouTube Music download and library ingest |
| [docs/GAMES.md](docs/GAMES.md) | Click-wheel game bundles and model layouts |
| [docs/CLASSIC-REPRISE.md](docs/CLASSIC-REPRISE.md) | The Classic guest set, its RVX extensions and the three update paths |
| [docs/EXTENSIONS.md](docs/EXTENSIONS.md) | Own extension packages, catalog sources, Linux payloads, Rockbox add-ons, Update Extensions and the zips |
| [docs/REPRISE-USB-DEBUG.md](docs/REPRISE-USB-DEBUG.md) | The USB Debug bridge: protocol, host tools, the loader's checks, the Y2's missing row |
| [docs/COVERAGE.md](docs/COVERAGE.md) | Status matrix of requested features and tests |
| [docs/TESTING.md](docs/TESTING.md) | Automated host, build and live test runner |
| [docs/RUNTIME-HAL.md](docs/RUNTIME-HAL.md) | How the runtime connects the iPod software to Linux |
| [docs/SYSTEM-MODEL.md](docs/SYSTEM-MODEL.md) | The technical model of both platforms |
| [firmware/poc/README.md](firmware/poc/README.md) | Building and deploying each program (`tools/build-poc.sh`) |

## Status (2026-12-03)

The current flash image is Y2Linux 1.0.0-beta.9.3.53 with Iridium revision 4.
It is host-verified, not flashed here: both ext4 images check clean, the
archive checksums pass, and its seed carries the reviewed Wi-Fi, Bluetooth and
FM files for first-boot installation.

Working on the player with earlier images: the Iridium menu and settings, the
iPod software with music from the iPod drive (real-time audio), Rockbox and its
builds, Reborn, the desktop with its login, wheel pointer, VNC and Rhythmbox
seeing the iPod drive, the USB port following the experience, Wi-Fi SSH, DLNA
audio to a TV. The 9.3.53 image has not been re-measured on hardware.
In progress: the iPod software's own USB connection screens (the computer
currently gets Linux's disk mode with the iPod's identity), real iTunes/Finder
sync on a Mac or Windows PC, AirPlay receiver discovery, and the drive tools
(format, updates over Wi-Fi). The Classic 6G/7G software is encrypted and not
supported.

The workspace also holds reference material that informed this work. It is
engineering input only and is never named in our files; see the first rule in
[AGENTS.md](AGENTS.md).
