# Inputs for a flashable build

Everything the package builders need, where each input goes and what it
produces. No input listed here is in source control: `firmware/.cache/` and
`firmware/out/` are ignored, and the blobs travel in release assets (see
`AGENTS.md` §5).

## First: build the programs

```sh
tools/build-poc.sh
```

Builds the runtime, the selector, the front end and the library for ARMv7,
statically, into `firmware/poc/` and `firmware/.cache/poc/`. It uses an ARM
cross compiler when one is on `PATH` and otherwise a Debian container. The
builders refuse to package until these exist; they are build artifacts and are
not committed.

Optional, for `podium-youtube` on the player:

```sh
firmware/poc/fetch-youtube-tools.sh
```

Fetches the ARMv7 yt-dlp release, checks GitHub's published SHA-256, and leaves
it in `firmware/.cache/media-tools/`, where the builders stage it as
`/data/bin/yt-dlp`. ffmpeg is not fetched (no verifiable upstream static ARMv7
build); add one at `/data/bin/ffmpeg` for conversion and cover art.

## What to have before starting

| Input | What it is | Where the builder wants it |
|---|---|---|
| Y2Linux first-install release | the unpacked release folder (`BOOTIMG.img`, `RECOVERY.img`, `Y2ROOT.img`, `Y2DATA.img`, scatter files, `manifest.json`) | `--release DIR` |
| iPod software | `.ipsw` for the iPod Video (5G/5.5G) | `--ipsw FILE` |
| Rockbox | a Rockbox build for the iPod Video, `.zip` | `--rockbox FILE` |
| Radio firmware | the stock Innioasis `system.img`, or the verified `firmware/.cache/radiofw` directory; required so Wi-Fi, Bluetooth and FM work after flashing | `--radio-firmware FILE_OR_DIR` (defaults to the cache) |
| Host toolchain | Python 3, `debugfs`, `mkfs.fat`, `mtools`, `e2fsck`, `zip`; Docker or an ARM cross compiler for `tools/build-poc.sh` | `PATH` |

The builders verify every byte they copy: the release against its own manifest
and checksum list, the radio files against their expected digests, and the
image they write with `e2fsck`. A missing or altered input stops the build; it
does not produce a package with a hole in it.

## Build

```sh
# A flashable folder and zip for this player, with the vPod inside the
# ANDROID partition and its files seeded under /usr/share/podium/seed.
python3 firmware/make-flash-package.py \
    --release <unpacked Y2Linux first-install folder> \
    --ipsw    <iPod Video .ipsw> \
    --rockbox <Rockbox for iPod Video .zip> \
    --no-owner-key --out out/    # radio firmware defaults to firmware/.cache/radiofw

# An update package for a player that already runs this system: copy
# vpod-update.tar to the card and restart. Same inputs, no flashing.
python3 firmware/install-vpod.py --ipsw <ipsw> --rockbox <zip> \
    --bundle vpod-update.tar
```

`--no-owner-key` keeps the owner's SSH key out of the package, and the USB
network stays off in a release; both are development-only switches.

## What the package contains

- `BOOTIMG.img`, `RECOVERY.img`, `Y2ROOT.img`, `Y2DATA.img` and a scatter that
  selects exactly those rows. The preloader, LK, the partition tables, NVRAM,
  calibration, PROTECT and SECCFG are never written.
- The runtime and its seed filesystem: `podium-conduit`, `podium-emulator`,
  `runner-y2`, `podium-usb`, `podium-usbd`, `podium-drive`, `podium-library`,
  `podium-radio`, the init scripts and the guest images.
- The shared firmware base in every package, whatever `--experience` preset is
  used: RepriseOS, Apple's unencrypted 2.0.5 OS image, the iPod Classic 2.0.5
  firmware partition, Rockbox 6G, PodBox and RockPod (image, drive folder,
  `label`, `url` and `classic` marker), the stock `.rockbox` placeholder, the
  RVX extensions, the tracked release metadata, and the desktop when
  `--desktop-root` is passed. The experience contract only decides what boots
  by default and which menu rows are shown, so any package can switch flavour
  or re-onboard offline.
- The reviewed radio firmware, so Wi-Fi, Bluetooth and FM are set up in one
  flash; the player never needs a `system.img` copied to it afterwards.
- `SHA256SUMS` over every file and `manifest.json` describing the images.

## Shared base inputs

The Classic Rockbox zips default to the copies under
`firmware/.cache/ci-inputs/` (`rockbox-ipod6g-4.0.zip`,
`podbox-rockbox-ipod6g.zip`, `rockpod-rockbox-ipod6g.zip`), which
`tools/fetch-first-install-inputs` fetches and verifies; RepriseOS and the
unencrypted 2.0.5 OS are tracked in `firmware/guest/classic-2.0.5/`, and the
iPod Classic firmware partition comes from `tools/fetch-classic-firmware`.
The builder refuses a package when any of these is missing. `--desktop-root`
adds the desktop files to every preset (the preset's contract still hides the
desktop rows for flavours that do not offer it); `--no-desktop` is the explicit
development override. `firmware/latest-inputs.json` records the pinned
versions, digests and upstream/backup sources; `tools/latest-inputs check`
verifies the local copies against it.

## Building the runtime

The cross compiler is expected outside git, under
`firmware/.cache/tools/arm-gnu-toolchain-*/bin/`. With it on `PATH`:

```sh
cd firmware/runner
arm-none-linux-gnueabihf-gcc -std=gnu99 -O2 -marm -march=armv7-a -static -I. -Wall \
    *.c -lpthread -Wl,-Ttext-segment=0x20000000 -Wl,-z,noseparate-code -o runner-y2
```

and the Y2Linux-side programs as described in `firmware/poc/README.md`. Only a
build whose `SHA256SUMS` check passes should be flashed.
