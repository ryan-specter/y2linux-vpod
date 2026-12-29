# vPod for Alpine Linux armv7

vPod is an Alpine Package Keeper (apk) application for armv7 Linux, separate
from Iridium Linux and the Y2. It installs the shared Classic runner, the
Classic body, a launcher and desktop entry.

## Package layout

- `/usr/bin/vpod-classic`: launcher (`vpod-launch`).
- `/usr/lib/vpod/runner`: shared `firmware/runner` built for armv7/musl.
- `/usr/share/vpod/reprise.bin`: tracked Classic body.
- `/usr/share/applications/vpod-classic.desktop`: desktop entry.
- User disk: `$XDG_DATA_HOME/vpod/disk.img` (override with `VPOD_DISK`).

`APKBUILD` is the build template. Run `abuild checksum` after tagging a source
release; the checksum must not be invented. `abuild -r` builds the package.

## Front end dependency

The APK launch path expects `/usr/bin/vpod-host`, the desktop window host owned
by the `platform/linux` target. `platform/alpine-armv7` carries packaging and
layout; merge the Linux host before publishing the apk. `vpod-launch` exits
with a clear message when the host is absent.

## Engine and parity

- On armv7 the guest and host share the ARM instruction set. The existing
  runner can use native/JIT execution where Alpine permits executable guest
  mappings; record the chosen engine and a boot measurement here when built.
- Input, frame protocol (320x240 RGB565 `IPF1`) and capability gating follow
  `docs/PLATFORMS.md`. No FM radio hardware means FM features stay inactive.
- Required keyboard controls: W/A/S/D, arrow keys, Enter, Backspace/Escape.

## Verified

- Nothing has been built or run on Alpine armv7 yet; the apk is not published.
  Built, not verified.
