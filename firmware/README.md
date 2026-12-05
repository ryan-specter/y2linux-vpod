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

## Build the Iridium image

Fetch the inputs once, then build. The radio folder must be the nine reviewed
files with their `SHA256SUMS`; the builder refuses a package whose radio set is
missing or altered.

```sh
TMPDIR="$PWD/firmware/.tmp" python3 firmware/make-flash-package.py \
  --release firmware/.cache/rel/Y2Linux-1.0.0-beta.9.3.53-first-install \
  --ipsw firmware/.cache/ipod/iPod_25.1.3.ipsw \
  --rockbox firmware/.cache/rockbox/rockbox-ipodvideo-4.0.zip \
  --rockbox-build "podbox=firmware/.cache/rockbox/podbox-ipodvideo-5g.zip=PodBox|Album art and colours from the playing track" \
  --rockbox-build "rockpod=firmware/.cache/rockbox/rockpod-ipodvideo-5g.zip=RockPod|A modern Rockbox build with its own themes" \
  --radio-firmware firmware/.cache/radiofw \
  --desktop-root firmware/.cache/iridium/desktop-root.tar \
  --no-owner-key --iridium-revision 4 \
  --out firmware/out/iridium-9353-guide
```

`firmware/poc/fetch-youtube-tools.sh` downloads the ARM `yt-dlp` and checks it
against GitHub's published digest. When it is present in
`firmware/.cache/media-tools/`, the builder seeds it at
`/data/podium/bin/yt-dlp`. Without that file the image still builds, but
`podium-youtube` reports that `yt-dlp` is not installed.

## Current package

`firmware/out/iridium-9353-guide/Iridium-1.0.0-beta.9.3.53-r4-first-flash.zip`

| File | Size | Purpose |
| --- | --- | --- |
| BOOTIMG.img | 7.3 MiB | Linux 6.18 kernel + rescue initramfs |
| RECOVERY.img | 7.3 MiB | Update/rollback image |
| Y2ROOT.img | 512 MiB | Root filesystem, seed, radio firmware and desktop |
| Y2DATA.img | 800 MiB | Data, desktop state, no owner key |
| MT6582_Android_scatter.txt | — | First install: the four rows above |
| MT6582_preserve_data_scatter.txt | — | Later updates: kernel + root only |
| flash-mtkclient.py | — | Linux flashing wrapper |
| install.md, VPOD-FLASH.md | — | First-install guide (same content) |
| manifest.json, SHA256SUMS | — | Receipt and integrity list |

Archive SHA-256:
`67feea7daf49567011887dce510f97db801041601df8f1f2ea0de32b3d1d997b`.
The archive is 343,343,118 bytes. `Y2ROOT.img` has 4,347 free 4 KiB blocks
(about 17 MiB) and `Y2DATA.img` has 133,624 (about 522 MiB).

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
