# vPod Alpine Linux armv7 package

Packages the shared Classic runner (`/usr/lib/vpod/runner`) and the standalone
Linux desktop host (`/usr/bin/vpod-host`) as an Alpine `armv7` APK built from
the local checkout. No release tag is cut or needed.

## Files

- `APKBUILD`: builds `vpod-runner` (with `vpu.c` and the vendored fixed-point
  FAAD objects, non-PIE at `0x30000000`) and `vpod-host` (enables SDL2
  automatically when `sdl2-dev` is installed) from `$startdir/../..`. Installs
  launcher, desktop entry, RepriseOS body, `Preferences.seed` and the desktop
  `.rvx` extensions into `/usr/share/vpod`; Y2 hardware and online-download
  extensions are left out.
- `vpod-host.c`: synced from `platform/linux/vpod-host.c` so the APK can build
  standalone without requiring a cross-branch checkout.
- `vpod-launch`: installed as `/usr/bin/vpod-classic`. The default drive is the
  app-owned folder `$XDG_DATA_HOME/vpod/drive` unless the user picked a
  storage location (Quick Menu STORAGE row or the saved `storage_location`);
  `VPOD_DRIVE_LOCATION` claims a store in a chosen folder or card,
  `VPOD_FOLDER` forces a folder directly, and `VPOD_DISK` selects an existing
  disk image instead.
- `vpod-classic.desktop`: installed under `/usr/share/applications/`.

## The guest selector and the RepriseOS toggle

The Quick Menu's **SYS** row shows one **iPod Classic** entry — RepriseOS-
powered — and cycles only Rockbox, PodBox and RockPod after it. The stock
firmware is not a selector row: the **REPRISEOS: ON/OFF** Quick Menu row
(default ON, persisted as `repriseos=1|0` in `$XDG_CONFIG_HOME/vpod/
settings.conf`; `VPOD_REPRISEOS=0|1` overrides) decides whether iPod Classic
boots RepriseOS or the stock Classic firmware. With the toggle off the host
also stops staging the RepriseOS body into the drive. Store builds offer the
toggle only with the Developer unlock. `--system osos` means iPod Classic with
the stock firmware; `--system reprise` and `--system iPod Classic` mean the
default. `vpod-host.c --self-test` covers the row set, the toggle's body swap
and persistence.

## Battery and charging passthrough

`vpod-host.c` carries the same battery passthrough as the Linux host: it
reads `/sys/class/power_supply` every 1 s and writes the shared contract JSON
(`firmware/runner/host_battery.h`) to `$XDG_DATA_HOME/vpod/power/power.json`
(`PODIUM_POWER_JSON`), with `PODIUM_POWER_SUPPLY_DIR` keeping the USB cable
switch off. Quick Menu `BATTERY: ON/OFF` (default ON) persists
`battery_passthrough=1|0` in `$XDG_CONFIG_HOME/vpod/settings.conf`; off or a
host with no battery reports 100 % on battery (no bolt, no Charged).
`VPOD_BATTERY_PASSTHROUGH`, `VPOD_SETTINGS_FILE` and `VPOD_HOST_POWER_DIR`
override it for tests.

## Storage location (unified store)

The Quick Menu's **STORAGE** row picks where vPod keeps its files, matching
the macOS/Android store contract: the app-owned drive folder, or the
microSD card and other mounted volumes found under `/media` and
`/run/media/<user>` — on the Y2 the card mount is `/media/sd`, offered first
and labelled SD CARD. The chosen folder itself becomes the iPod drive and
vPod keeps its metadata in `<location>/.vpod-store` behind the `vpod-owned`
marker, whatever filesystem the card carries; existing files show up as drive
contents (prefer a dedicated folder), and nothing is erased automatically (a
fresh start stays a clearly-asked choice in setup, never a host side effect).
Older installs with `<location>/.vpod-store/drive` keep using that nested
drive. The choice persists as `storage_location=...` in
`$XDG_CONFIG_HOME/vpod/settings.conf` and switching rows restarts the runner
onto the new drive. `VPOD_DRIVE_LOCATION=DIR` overrides it for one run, and
`vpod-classic` passes it through; a folder ON the card (for example
`/media/sd/Music`) is chosen that way. An unowned `.vpod-store` or a link in
its place is refused with an explanation on stderr and the app-owned drive
stays. Tests: `sh test-storage.sh` (the same contract unit checks and a
headless fake-runner run as the Linux desktop platform).

## Install and restart notices

The host has no Get More card on this target (headless-first), so the notice
rides the CLI: `--get-more get|update` prints
`vpod-host: done - the change takes effect when the guest restarts` when the
catalog tool succeeds. A library sync (`--sync` / `--import`) runs with the
guest stopped, as before. The Quick Menu restart rows (system, mode) state
their effect where they always have.

## Verification

- `vpod-host.c` is a trimmed copy of `platform/linux/vpod-host.c` (no
  trackpad/store code here): single-file host compile with
  `-Wall -Wextra -Werror` and `--self-test`
  pass on macOS `clang` and Alpine 3.20 `musl gcc` in Docker (default, light,
  dark, Store modes, battery checks included) on 2026-12-30. `APKBUILD` and
  `vpod-launch` pass `sh -n`.
- Not built in this round (low-disk limit): `abuild` APK creation and any
  armv7 boot are **built, not verified** — the new `-no-pie
  -Wl,-Ttext-segment=0x30000000` runner link has not been exercised with the
  Alpine musl toolchain.
