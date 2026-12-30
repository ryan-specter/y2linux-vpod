# vPod Alpine Linux armv7 package

Packages the shared Classic runner (`/usr/lib/vpod/runner`) and the standalone
Linux desktop host (`/usr/bin/vpod-host`) as an Alpine `armv7` APK, keeping
firmware data and user disk images out of `/usr` runtime writes.

## Files

- `APKBUILD`: builds `vpod-runner` and `vpod-host` (enables SDL2 automatically
  when `sdl2-dev` is installed), installs launcher and desktop entry.
- `vpod-host.c`: synced from `platform/linux/vpod-host.c` so the APK can build
  standalone without requiring a cross-branch checkout.
- `vpod-launch`: installed as `/usr/bin/vpod-classic`.
- `vpod-classic.desktop`: installed under `/usr/share/applications/`.

## Verification

- `vpod-host.c` (byte-for-byte identical to `platform/linux/vpod-host.c`)
  compiled with `-Wall -Wextra -Werror` and passed `--self-test` (default,
  `VPOD_THEME=light`, `VPOD_THEME=dark`, `VPOD_STORE_BUILD=1`) in macOS `clang`,
  Docker `vpod-build:latest` (`gcc`), and Docker `vpod-arm:latest`
  (`arm-linux-gnueabihf-gcc`) on 2026-12-30; `APKBUILD` syntax checked with
  `sh -n`.
- Not verified live: full `abuild` APK creation and `abuild checksum` against a
  published release tarball on an Alpine armv7 host.
