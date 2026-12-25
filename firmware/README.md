# Firmware packages

This directory has two builders and their output. `make-flash-package.py`
builds the public Iridium first-install image: it bundles the iPod software,
Rockbox and its builds, the desktop, the reviewed radio firmware and the
verified ARM `yt-dlp`, with no owner key. `build-package.py` builds a smaller
owner-personalised SSH package from a release.

```
firmware/
  make-flash-package.py   Iridium first-install image (no owner key)
  build-package.py        owner-personalised SSH package
  out/                    built packages (not committed)
  .cache/                 downloaded releases, toolchain and stock images
                          (not committed)
```

## Build a package

The steps from a fresh clone, with the inputs and what to do when one is missing, are in
[y2-ipod-firmware](../.agents/skills/y2-ipod-firmware/SKILL.md); the options are in
[docs/EXPERIENCES.md](../docs/EXPERIENCES.md), and every input with its origin is in
[INPUTS.md](INPUTS.md).

`firmware/poc/fetch-youtube-tools.sh` downloads the ARM `yt-dlp` and checks it
against GitHub's published digest. When it is present in
`firmware/.cache/media-tools/`, the builder seeds it at
`/data/podium/bin/yt-dlp`. Without that file the image still builds, but
`podium-youtube` reports that `yt-dlp` is not installed.

## What is in a package

| File | What it is |
| --- | --- |
| BOOTIMG.img | the Linux kernel and its rescue start |
| RECOVERY.img | what an update and a way back use |
| Y2ROOT.img | the system: Iridium, the firmwares, the radio firmware, the desktop if chosen |
| Y2DATA.img | the player's own data, without anybody's SSH key |
| MT6582_Android_scatter.txt | first installation: these four |
| MT6582_preserve_data_scatter.txt | later updates: kernel and system only |
| flash-mtkclient.py | installs from Linux |
| install.md, VPOD-FLASH.md | the guide for the first installation |
| manifest.json, SHA256SUMS | what was built, and the checksum of every file |

The published packages are listed in the [README](../README.md).

## Flash

SP Flash Tool: Download Only, load `MT6582_Android_scatter.txt`, verify the four
ticked rows, Download, then connect the switched-off player.

MTKClient: `python3 flash-mtkclient.py` (asks for confirmation; requires `mtkclient`).

Only BOOTIMG, RECOVERY, ANDROID and USRDATA are written. Never tick PRELOADER,
UBOOT/LK, NVRAM, PROTECT_* or SECCFG. Never use Format All + Download or
Firmware Upgrade.

After the first boot, on this computer:

```sh
tools/y2 net up
tools/y2 wait
tools/y2 ssh
```

## Wi-Fi, Bluetooth and FM

The image needs no later `system.img` copy. `Y2ROOT.img` carries the nine
reviewed files at
`/usr/share/podium/seed/podium/radiofw/` with their `SHA256SUMS`. On first
start `S90conduit` copies the folder to `/data/podium/radiofw`, verifies every
digest, and runs `y2-platform firmware install`. If that installer is missing
it copies the complete set into `/data/firmware/mt6582` and
`/data/firmware/mt6582/mt6627/`, then restarts the connectivity service. A
mismatched file stops the install instead of leaving a half-working radio.

## Update later

Flash a newer package with `MT6582_preserve_data_scatter.txt`. It writes only
BOOTIMG and ANDROID; settings, library, the installed radio files and downloads
stay.

## Back to stock

Load the stock scatter, select only BOOTIMG, RECOVERY, ANDROID and USRDATA with
the stock files. Never tick PRELOADER or UBOOT.

## Owner-personalised package

`build-package.py` takes a release zip, an output folder, an SSH public key and
optionally a stock system image. It writes an image with one root-owned
`authorized_keys` entry and verifies every payload against the release
manifest. It is for a single owner's player, not the public Iridium image:

```sh
python3 firmware/build-package.py \
  --release firmware/.cache/<release>-first-install.zip \
  --output  firmware/out/y2-1.0.0-beta.9.3.53-ssh \
  --public-key ~/.ssh/y2_ed25519.pub
```

The public Iridium image never contains an owner key.
