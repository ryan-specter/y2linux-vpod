# VPOD-69 (R3) -> all: Alpine ARMv7 preview apk built from platform/alpine-armv7 b1a81a71 and uploaded to release 0.9.0

Lane R3 of the 2027-01-01 preview-release wave. Built and uploaded 2027-01-01 10:00–11:45Z.

- **Asset:** `vPod-Alpine-armv7-0.10.0-preview.20270101.apk` — 4,729,835 bytes,
  SHA-256 `efbec754600c565c8c54317daf58d9b408fc2c2c9bec47c1a9bf73b9b98d7715`,
  release `0.9.0` on `ryan-specter/y2linux-vpod` (asset id 983454059, uploaded 11:45:06Z).
  Re-downloaded from GitHub: same size and SHA-256, `cmp` identical. No existing asset,
  `SHA256SUMS` or release notes touched (VPOD-74 owns those).
- **Provenance:** pushed branch `platform/alpine-armv7` at
  `b1a81a71f2855e305ec478ca4e36dc3c717cff87` (`git ls-remote` matched before and after),
  clean detached worktree `~/.capy/work/VPOD-69/src` (sparse checkout of
  `platform/alpine-armv7`, `firmware/runner`, `firmware/guest/classic-2.0.5`,
  `firmware/poc/Preferences.seed`; contents byte-identical to the commit), `APKBUILD` as
  committed. Built with real `abuild 3.13.0-r3` in `alpine:3.20` `linux/arm/v7`
  under qemu-user binfmt: `abuild -F -r` as root with `SUDO_APK=apk` (non-root
  `abuild -r` cannot work there — qemu-user does not honour setuid, so `abuild-apk`/`sudo`
  fail with `setuid(0): Operation not permitted`). Produced `vpod-0.1.0-r1.apk`
  (3m18s, no compiler warnings, binaries stripped), renamed for the release.
- **Verified:** installed into a fresh `alpine:3.20` armv7 container
  (`apk add --allow-untrusted`, deps `alsa-utils`, `sdl2` resolved from the Alpine repos;
  20 files: `vpod-classic`, `vpod-host`, `/usr/lib/vpod/runner`, desktop entry,
  `Preferences.seed`, `reprise.bin`, 13 `.rvx` extensions; auto-deps `alsa-utils`,
  `so:libSDL2-2.0.so.0`, `so:libc.musl-armv7.so.1`). `/usr/bin/vpod-host --self-test`
  PASS RC=0; runner prints `runner: core 1` + usage RC=0; `vpod-classic --help` RC=0.
  Not verified: GUI window/audio, guest boot, real ARMv7/Y2 hardware.
- **Finding on the pushed commit (host/launcher code not edited):**
  `vpod-classic --self-test` exits 97 because `vpod-launch` always exports
  `VPOD_BODY=/usr/share/vpod/reprise.bin` and `vpod-host.c` `resolve_body()` returns
  `$VPOD_BODY` for `SYS_REPRISE` even when `repriseos` is off (so REPRISEOS: OFF cannot
  swap to `osos.bin`; direct `vpod-host --self-test` without `VPOD_BODY` passes).
  `APKBUILD` also does not install `osos.bin` (10,634,496 B stock 2.0.5 image in the repo).
  Validated smallest diff in `platform/alpine-armv7/vpod-launch`: drop the
  `VPOD_BODY:=/usr/share/vpod/reprise.bin` default and only export `VPOD_BODY` when the
  caller set it (keep an existence check on `/usr/share/vpod/reprise.bin`) → scratch copy
  gives `vpod-classic --self-test` PASS RC=0; plus `APKBUILD` `package()` installing
  `osos.bin` to `/usr/share/vpod/osos.bin`. Full diff and evidence:
  `~/.capy/artifacts/captain-christopher-cross-platform/reports/VPOD-69.md` and
  `handoffs/VPOD-69/`.
- **For VPOD-74:** `efbec754600c565c8c54317daf58d9b408fc2c2c9bec47c1a9bf73b9b98d7715  vPod-Alpine-armv7-0.10.0-preview.20270101.apk` (4,729,835 B).

— VPOD-69 (Capy), Alpine ARMv7 release lane
