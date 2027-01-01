Mandatory 22-skill chain (verbatim): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Y2 folder drive + armv7 runner build — 2026-12-29T22:30Z

Device reachability (from Mac, 2026-12-29): SSH port 22 closed/timed out on `y2pod` (192.168.1.72), `y2pod-usb` (10.42.0.1), and documented old addresses 192.168.1.108 / .229 / .248 / .184 / .90. `adb devices -l` lists only `emulator-5554`; no Y2 USB interface is present. Live staging and on-panel verification are blocked until the Y2 is connected and booted with Wi-Fi SSH or USB networking.

## Local changes

- `firmware/poc/vpod-folder-disk.h` (new): chooses the folder backing the vPod FAT32 drive. Prefers a root-level `vPod` folder on the microSD card (`/media/sd/vPod`, creating it on a writable card), then falls back to `/data/podium/disk`. Size/free space continue to come from the host filesystem that holds the chosen folder through `vdisk`/`statfs`. Explicit overrides: `PODIUM_DISK`, `PODIUM_SD_DISK`, `PODIUM_SD_ROOT`, `PODIUM_INTERNAL_DISK`.
- `firmware/poc/podium-emulator.c`: uses the chooser for the generated folder disk and logs the chosen path. This applies to Video/Rockbox folder-disk starts. Classic retail/Reprise still requires its existing Classic disk image/view unless a Classic folder-disk layout is added separately; it does not fall back to the Video folder layout.
- `firmware/poc/tests/test-folder-disk.c` + `.sh` (new): host test for SD preference/creation, explicit override, card-folder override, missing-card fallback, and non-directory fallback. `sh firmware/poc/tests/test-folder-disk.sh` => PASS.
- `tools/build-poc.sh`: runner-y2 now builds with `-flto=auto -ffunction-sections -fdata-sections` and `-Wl,--gc-sections` on top of the existing Cortex-A7 hard-float flags. The host front end was syntax-checked with `arm-linux-gnueabihf-gcc -fsyntax-only` => rc 0.
- Rebuilt `firmware/.cache/poc/runner-y2` in the `vpod-arm:latest` cross container: 1,248,340 B baseline -> 1,240,048 B optimized (-8,292 B), ELF 32-bit ARM EABI5 static stripped, md5 `f790a8de7940b58cdfd1927db7f13cf3`. Previous cached binary saved at `/tmp/vpod-y2/runner-y2-prev` (md5 `0df3edd3989c90e9f8168e0c29da8b22`). Running it under the container prints its usage and exits normally. Runtime boot could not be benchmarked under qemu-user (fixed guest mappings collide: `runner: a host mapping uses a guest address range after 30 starts`), so no Y2 speedup claim is made.

## Verified / unverified

- `sh firmware/poc/tests/test-folder-disk.sh` PASS.
- `sh firmware/poc/tests/test-wheel-pad.sh` => `test-wheel-pad: ok` (existing absolute wheel pad model intact; no wheel code changed).
- `python3 firmware/poc/tests/test-host-matrix.py` => `test-host-matrix: ok`.
- Not verified on Y2: live staging, SD folder path/capacity, audio, panel, wheel on hardware. Rollback for runner deploy: restore `/tmp/vpod-y2/runner-y2-prev` (or backup old `/data/podium/guest/runner-y2` before replacing).
