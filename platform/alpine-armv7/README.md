# vPod Alpine Linux armv7 package

Packages the shared Classic runner (`/usr/lib/vpod/runner`) and the standalone
Linux desktop host (`/usr/bin/vpod-host`) as an Alpine `armv7` APK built from
the local checkout. No release tag is cut or needed.

## Files

- `APKBUILD`: builds `vpod-runner` (with `vpu.c` and the vendored fixed-point
  FAAD objects, non-PIE at `0x30000000`) and `vpod-host` (enables SDL2
  automatically when `sdl2-dev` is installed) from `$startdir/../..`. Installs
  launcher, desktop entry, firmware, `Preferences.seed`, desktop `.rvx`
  extensions, `play-launcher.rvx` and the extracted game metadata into
  `/usr/share/vpod`; Y2 hardware and online-download extensions are left out.
- `vpod-host.c`: synced from `platform/linux/vpod-host.c` so the APK can build
  standalone without requiring a cross-branch checkout. Includes the vPod Play
  shelf, metadata/icon display, combined Add More catalog overlay and
  `UPDATE: REPRISEO`.
- `stb_image.h`: public-domain image loader used for game `iTunesArtwork`
  thumbnails in the Play shelf.
- `play-launcher.rvx`: RepriseOS extension that launches the game staged by
  the Play shelf at boot. It is inert when no request file exists, so the same
  image is safe inside a full vPod.
- `vpod-launch`: installed as `/usr/bin/vpod-classic`. The default drive is the
  app-owned folder `$XDG_DATA_HOME/vpod/drive` unless the user picked a
  storage location (Quick Menu STORAGE row or the saved `storage_location`);
  `VPOD_DRIVE_LOCATION` claims a store in a chosen folder or card,
  `VPOD_FOLDER` forces a folder directly, and `VPOD_DISK` selects an existing
  disk image. It exports `VPOD_ROOT=/usr/share/vpod` so the catalog helper
  finds the bundled click-wheel catalog and `metadata.json`.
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

## vPod Play (games-centric mode)

`vpod-host --play` (or `VPOD_PLAY=1`) opens the Play shelf instead of starting
the full Classic immediately. The Quick Menu **PLAY: OFF/ON/SHELF** row enters
and leaves the shelf, including from inside a running session. It shows
installed games from `<drive>/Reprise/Games` as artwork tiles with name,
version, developer/publisher, release date and description. Metadata comes
from each installed game's `Manifest.plist`, `iTunesMetaData` and
`iTunesArtwork`, with the extracted `games/clickwheel-games/metadata.json`
(packaged at `/usr/share/vpod/games/clickwheel-games/metadata.json`) and the
click-wheel catalog as fallback.

- **Launch:** choosing a game writes `Reprise/Data/Extensions/play-launcher/
  request`, installs `play-launcher.rvx` into `Reprise/Extensions/`, and
  restarts the guest directly into the game. Leaving the game returns to the
  shelf when the guest restarts, or `PLAY` in the Quick Menu returns to it.
- **Add More:** the Add More tile opens one combined RepriseOS + click-wheel
  catalog overlay (from `vpod-install-ctl --list all`). Choosing an item stages
  and applies it while the guest is stopped, then reloads the shelf. The last
  row installs a local `.zip`/`.ipg` game bundle (picker when zenity/kdialog is
  available, or `VPOD_GAME_ZIP` for scripted/headless use). Store builds skip
  the online catalog and allow only local game file imports.
- **Headless CLI:** `vpod-classic --get-more --play-list` prints installed game
  rows (`id`, `name`, `version`, `publisher`, `released`, `description`, icon
  path, game folder) for scripts. `--get-more --install-file FILE` stages a
  local game and `--get-more --apply "$VPOD_FOLDER"` applies it.
- Keyboard/touch: `W/A/S/D` or arrows move, Enter/Space plays or installs,
  `Esc`/F10 opens the Quick Menu, right-click toggles it; the mouse wheel scrolls
  and mouse clicks select tiles. In a headless build `--play` explains that the
  SDL2 window is needed.

## Self-update: RepriseOS build and extensions

Quick Menu **UPDATE: REPRISEO** (and `vpod-classic --get-more --update-reprise`)
updates from the network on direct/sideload builds:

- the RepriseOS build from the latest RepriseOS project GitHub release
  (`https://api.github.com/repos/RepriseOS/repriseos/releases/latest`, see
  `firmware/latest-inputs.json` and `tools/fetch-reprise`): verifies the release
  archive/SHA-256, backs up the drive's `reprise.bin`, installs `reprise.bin`,
  installs the release core extensions into `Reprise/Extensions/`, and records
  `Reprise/Version/repriseos`;
- installed RepriseOS/vPod extensions from the vpod repo catalog
  (`https://raw.githubusercontent.com/ryan-specter/y2linux-vpod/main/
  repriseOS-extensions/packages` + the RepriseOS extension catalog): newer
  installed extensions are staged with their dependencies and applied while the
  guest is stopped.

`vpod-classic --get-more --update-all` stages newer installed extension updates.
Store builds (`VPOD_STORE_BUILD=1`) refuse online catalog and update verbs;
they keep only manual imports.

## Store build and manual imports

`VPOD_STORE_BUILD=1 abuild -r` produces the Rockbox-branded store flavour:
it carries no proprietary Apple firmware, RepriseOS body, bundled RepriseOS
extensions, catalog downloads or games; it carries open-source Rockbox builds
when the build caches contain them. The Quick Menu **DEV** row opens a firmware
ZIP/picker and calls `vpod-install-ctl install-firmware FILE` (or
`vpod-classic --get-more --install-firmware FILE`), which copies allowed
firmware files into the host data directory. Games are imported through the
Play shelf's **Add More** local file row or the CLI commands above.

## Packaging

- **Direct/sideload package** bundles all firmware needed offline:
  `reprise.bin`, `osos.bin`, Rockbox/PodBox/RockPod when available,
  `Firmware-38.9.0.5` when available, desktop extensions, `Preferences.seed`,
  `play-launcher.rvx`, `games/clickwheel-games/metadata.json` and the
  click-wheel catalog.
- **Store package** bundles no Apple firmware or games: only open-source
  Rockbox/RockPod files when available, `Preferences.seed`, `play-launcher.rvx`
  and game metadata/catalog for display. Firmware and games come from manual
  imports.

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

The host has no Get More card on this target (headless-first), so Get More
rides the CLI with the same catalog tool the Mac and Linux hosts use
(`vpod-install-ctl`, installed at `/usr/lib/vpod/` and set as
`VPOD_EXTENSION_CATALOG` by `vpod-classic`):

```sh
vpod-classic --get-more --list all          # kind, id, name, version, bytes, state
vpod-classic --get-more --stage game demo   # download into the staging folder
vpod-classic --get-more --apply "$VPOD_FOLDER"
vpod-classic --get-more --inspect-file g.zip  # check a local zip/.ipg (unencrypted)
vpod-classic --get-more --install-file g.zip
vpod-classic --get-more --play-list         # installed Play shelf rows
vpod-classic --get-more --update-all        # latest vPod/RepriseOS extensions
vpod-classic --get-more --update-reprise    # RepriseOS build + extensions
```

## Calendars (.ics)

Quick Menu **CALENDAR: IMPORT** opens a zenity/kdialog `.ics` picker when one is
installed, stops the guest, validates and copies the file into
`<drive>/Calendars/<own name>.ics` with the shared C helper
(`firmware/poc/vpod-calendar.c`), then starts the guest again. For headless
hosts the same action is a CLI verb:

```sh
vpod-classic --import-calendar file.ics            # app-owned or saved drive
vpod-classic --import-calendar file.ics /path/drive
```

It prints `vpod-host: calendar imported: SRC -> DRIVE/Calendars/NAME.ics` on
success, or an error on stderr and exits non-zero for empty, non-`.ics` or
malformed files. `APKBUILD` and `test-storage.sh` compile the shared calendar
source into `vpod-host`; the host self-test checks the row and count. See
`docs/CALENDARS.md`.

Y2-only and host-provided extensions (Wi-Fi, Bluetooth, radio, TV-out, YouTube
Music, power off, RepriseOS update, ExtDiag, Get More, Voice Memos, USB debug,
iAP auth, battery percentage) are hidden by the tool and by the host's seeded
extension list. Every verb except `--list` prints
`vpod-host: done - the change takes effect when the guest restarts` when it
succeeds. A library sync (`--sync` / `--import`) runs with the guest stopped,
as before. The Quick Menu restart rows (system, mode) state their effect where
they always have.

## Engine and verification

The shared Classic runner includes the ARM JIT (`jit.c`) and interpreter
(`interp.c`); the host offers Performance and Accurate modes. This Alpine
verification did not build the armv7 runner in `abuild`, so the active engine
and frames per second on Alpine armv7 remain unmeasured here.

Verified on this Mac (macOS `clang`, headless build, 2027-01-01):

- `cc -O2 -std=gnu99 -Wall -Wextra -Werror` compile of `vpod-host.c` with the
  shared `vpod-calendar.c` passes.
- `vpod-host --self-test` passes in default, `VPOD_THEME=light`,
  `VPOD_THEME=dark` and `VPOD_STORE_BUILD=1` modes, including Play shelf
  metadata, launcher staging, catalog Add More install and local game import.
- `sh test-storage.sh` passes (`test-storage: ok (0 checks failed)`).
- `sh test-get-more.sh` passes, including `--update-all`, `--play-list`,
  local `.ipg`/`.zip` install, `--install-firmware`, `--update-reprise` and
  Store refusal of online updates.
- `vpod-launch` and `APKBUILD` pass `sh -n`.

Not verified in this round: `abuild -r` APK creation and armv7 boot (low disk
space), live SDL2 Play shelf rendering or click/keyboard interaction, real
gameplay after the Play launcher request, live GitHub downloads/updates, and
real icon decoding on an Alpine desktop. The low-disk environment also meant
no headless camera/screenshot observation of the SDL UI.
