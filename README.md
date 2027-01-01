# Iridium and vPod

Iridium is a Linux for the Innioasis Y2, built on
[Y2Linux](https://github.com/SchulzCode/Y2Linux), the home of the music player
[Reborn](https://github.com/SchulzCode/Y2Reborn). vPod is the part of Iridium that runs
iPod Classic firmware on the Y2: the firmware runs on the Y2's own processor, and Linux
supplies the screen, the wheel, the sound, the disk, the battery and the USB port.

You choose a firmware, install one package, and the player starts it. The website shows
how that looks: [ryan-specter.github.io/y2linux-vpod](https://ryan-specter.github.io/y2linux-vpod/).

**This is a preview.** [What works so far](https://ryan-specter.github.io/y2linux-vpod/progress/)
has one line for every feature, with the day it was seen on a player and the proof, and
the known problems. Read it before you install.

## Get it

- [RepriseOS (recommended) 0.5.5](https://github.com/y1-community/repriseos-vpod/releases/tag/0.5.5)
- [Rockbox (recommended) 4.0](https://github.com/ryan-specter/Y2-Rockbox/releases/tag/4.0) - the stable iPod Classic Rockbox firmware and the most feature-complete and stable Rockbox port for the Y2
- [PodBox (fork) 26.12.19](https://github.com/y1-community/podbox-vpod/releases/tag/26.12.19)
- [RockPod (fork) 5.5](https://github.com/y1-community/rockpod-vpod/releases/tag/5.5)
- [iPod classic 2.0.5](https://github.com/y1-community/ipod-classic-vpod/releases/tag/2.0.5)
- [Iridium Full (developers and tinkerers) 0.9.0](https://github.com/ryan-specter/y2linux-vpod/releases/tag/0.9.0)
- [vPod for Mac, Android, Linux, Windows and iOS](https://github.com/ryan-specter/y2linux-vpod/releases/latest) - the vPod emulator builds; single-firmware Y2 builds stay in their own repositories.

[How to get it](https://ryan-specter.github.io/y2linux-vpod/get/) compares them, and the
[owner's guide](docs/PREVIEW.md) goes through the installation. Each release has the same
`rom_y2.zip` for Innioasis Updater. Take the microSD card out before you install, and put it
in when the player has started and asks for it: a new card is erased then and divided
between your iPod and the player's own Linux.

## Use it

- **Quick Menu.** Hold **Power** for 0.5 seconds, with or without releasing, in any
  firmware (default on; turn off **Hold Power for Quick Menu** in **Quick Menu > Advanced**
  to restore **Menu/Back + Select/OK**). When opened while Hold is on, an **Unlock** row
  appears at the top. It
  has **FM Radio** (**On** native Radio screen, **Alt** Classic Radio player, and
  **Online Station Info** with 3.5 mm headphones), Bluetooth, Wi-Fi, Audio Output, USB
  choices, and the way back to the Iridium menu.
- **Hold.** A short press of **Power** on a lit screen turns Hold on or off. The music
  plays on; the wheel and front buttons are ignored (pocket-safe), while holding **Power**
  for 0.5 seconds opens the Quick Menu with an **Unlock** row at the top (if you opted out,
  **Menu/Back + Select/OK** stays ignored while Hold is on). On a dark screen the first press
  only wakes it. Holding Power for about ten seconds restarts the Y2. To turn the Y2
  on from off, hold Power for at least 1.5 seconds (about two seconds in practice);
  a short tap does not start it.
- **The Iridium menu** has the firmwares of your package, **Get More** (music, games,
  extensions), **Settings** and **Power Off Y2**. A package for one firmware goes straight
  into it.
- **Music.** The second partition of the microSD card is a whole iPod disk. While a
  firmware runs, a computer on the cable sees an iPod. RepriseOS and iPod Classic are
  synced like one; which computers and programs have done it is on the page above.
  A drive a computer has already synced keeps its own iTunesDB, artwork and identity
  files inside vPod instead of being replaced by a generated library.
  Rockbox and its forks take files, like any other disk; their themes go into the
  player's `.rockbox` folder.
- **Remote access.** SSH is off until you turn it on. **Settings > Remote Access** has the
  switches and shows the address, the user name and the password.
- **The wheel on square screens (Android).** On Android hosts with a square-ish or
  keyboard-screen form factor — the Galaxy Z Flip cover display, the Unihertz Titan and
  their kin — vPod runs display-only: the iPod's screen fills the display and the whole
  glass works as the Click Wheel. Draw a circle of any size, anywhere, to scroll; a tap
  is Select/OK; the system back button or back swipe is Menu/Back. A small ring in a
  corner of the screen shows the wheel position the moment a finger touches, even
  without scrolling, the way the real wheel answers mere presence. Lift your finger and
  scrolling stops at once, but the wheel remembers where the finger was for about a
  second and a half: place it again inside that time and scrolling continues from where
  it left off — the ring's dot dims to a ghost so you can see what the next placement
  lands relative to, and the ring itself fades away after the idle time.

## Make your own

There are three ways to make firmware for the Y2: from Android, from Linux, or by taking
an iPod Classic firmware to the Y2 with Iridium and vPod.
[docs/DEVELOPERS.md](docs/DEVELOPERS.md) helps you choose.

For the third way, clone this repository. Four guides take you through it, whether you
read them yourself or give them to agentic development tools:

| Guide | For |
| --- | --- |
| [y2-ipod-firmware](.agents/skills/y2-ipod-firmware/SKILL.md) | from your firmware image to a tested `rom_y2.zip` |
| [y2-iridium-lab](.agents/skills/y2-iridium-lab/SKILL.md) | a Y2 with Iridium Full as your test bench, over SSH |
| [y2-firmware-extensions](.agents/skills/y2-firmware-extensions/SKILL.md) | extensions and plugins, and the Linux side they talk to |
| [y2-firmware-release](.agents/skills/y2-firmware-release/SKILL.md) | your release, and the listing in Innioasis Updater |

An improvement that helps other firmwares as well comes back here as a pull request, and
it must not break one that works. What that asks of you is in
[the pull request template](.github/PULL_REQUEST_TEMPLATE.md).

## Build and test

```sh
tools/fetch-first-install-inputs      # Y2Linux and the firmwares, each file checked
tools/build-poc.sh                    # the programs for the Y2 (needs an ARM compiler)
python3 firmware/make-flash-package.py --help
tools/test-all                        # the checks a computer can do
```

Packages and their options are in [docs/EXPERIENCES.md](docs/EXPERIENCES.md), the tests in
[docs/TESTING.md](docs/TESTING.md). A pass on a computer says nothing about the player:
that needs a Y2, a camera and an ear.

A package writes BOOTIMG, RECOVERY, ANDROID and USRDATA, nothing else. Never write the
preloader, the boot loader or the partition tables of a Y2: they are its only way back.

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
>
> [docs/CREDITS.md](docs/CREDITS.md) and the
> [credits page](https://ryan-specter.github.io/y2linux-vpod/credits/) say who did what,
> with links to their work and to the places where you can support them.

## Read next

| | |
| --- | --- |
| [docs/PREVIEW.md](docs/PREVIEW.md) | The owner's guide: install, first start, sync, repair |
| [docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md) | The ideas in plain language |
| [docs/DEVELOPERS.md](docs/DEVELOPERS.md) | Three ways to make firmware, the guides, the rule for pull requests |
| [docs/IRIDIUM-REPRISE-BRIDGE.md](docs/IRIDIUM-REPRISE-BRIDGE.md) | How an extension or a plugin asks Linux for something: every call |
| [docs/EXTENSIONS.md](docs/EXTENSIONS.md) | Extension packages, their catalogs and updates |
| [docs/EXPERIENCES.md](docs/EXPERIENCES.md) | Packages and what they start |
| [docs/ROCKBOX-DRIVERS.md](docs/ROCKBOX-DRIVERS.md) | What Rockbox needs from the machine |
| [docs/RUNTIME-HAL.md](docs/RUNTIME-HAL.md), [docs/HARDWARE-MAP.md](docs/HARDWARE-MAP.md) | How the runner models the iPod, and every address it relies on |
| [docs/USB-ACCESS.md](docs/USB-ACCESS.md), [docs/USB-SYNC.md](docs/USB-SYNC.md) | Who owns the USB port, and what a computer sees |
| [docs/DESKTOP.md](docs/DESKTOP.md) | The Linux desktop of Iridium Full |
| [docs/UPDATES.md](docs/UPDATES.md), [docs/IRIDIUM-FLASH.md](docs/IRIDIUM-FLASH.md) | Updates, repair and flashing |
| [docs/plan/](docs/plan/README.md) | The plan, and the checks that prove each part |
| [AGENTS.md](AGENTS.md) | The rules for everyone who works here |
