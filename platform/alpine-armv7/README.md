# vPod Alpine Linux armv7 host

Packages the shared Classic runner (`/usr/lib/vpod/runner`) and the Alpine
host front-end (`/usr/bin/vpod-host`) as an Alpine `armv7` APK built from the
local checkout. No release tag is cut or needed.

## The Alpine front-end

The host carries its own Alpine look instead of copying another desktop's:

- **Alpine Night** (default) — deep slate chrome with the Alpine blue accent
  lifted to `#3BA7D6`; **Alpine Ice** (`VPOD_THEME=light`) — glacier whites
  with the Alpine blue `#0D597F`. There is no GTK/Plasma/gsettings query: the
  host resolves `VPOD_THEME` and otherwise boots Alpine Night.
- **Wordmark** — the three-peak Alpine mark and ALPINE pill on the body's top
  band, an accent pinstripe along the body edge, and the ALPINE QUICK MENU
  header.
- **Status dock** under the guest panel — Now Playing (`PLAYING/PAUSED` and the
  track) or the system line, with HOLD / GAMING / PAUSED state pills on the
  right. The guest's 320x240 frames still fill the panel unmodified; the host
  never redraws them.
- **Toolbar pills** — HOLD switch, CLASSIC/ROCKBOX/… guest selector,
  PERFORMANCE/ACCURATE and close, sized for the 460x760 window so no label
  overlaps at double scale.
- Keyboard and mouse stay as everywhere: `W/A/S/D` or arrows scroll, Enter
  selects, Space plays/pauses, Backspace/Esc is Menu, `H` toggles Hold, right
  click or F10 opens the Quick Menu, `E` in the Play shelf toggles Expose full
  firmware. Media keys (Play/Pause, Stop, Next, Prev) drive the guest.
- The screen saver is disabled while the host runs (`SDL_DisableScreenSaver`)
  so the guest's own idle screen stays visible instead of a blanked panel.

## Files

- `vpod-nowplaying`: one-line Now Playing text for an Alpine desktop status
  bar, reading `vpod-host --now-playing` (`> track` playing, `|| track`
  paused, nothing when no track is open).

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

vPod Play is its own variety: `vpod-host --play` (or `VPOD_PLAY=1`, the Play
launcher) opens the Play shelf instead of starting the full Classic
immediately. The regular vPod Quick Menu has no Play row (games live under
Get More); in the Play shelf the Quick Menu **PLAY: ON/SHELF** row returns to
the shelf or leaves Play. It shows
installed games from `<drive>/Reprise/Games` as artwork tiles with name,
version, developer/publisher, release date and description. Metadata comes
from each installed game's `Manifest.plist`, `iTunesMetaData` and
`iTunesArtwork`, with the extracted `games/clickwheel-games/metadata.json`
(packaged at `/usr/share/vpod/games/clickwheel-games/metadata.json`) and the
click-wheel catalog as fallback.

- **Launch (no-GUI boot):** choosing a game writes `Reprise/Data/Extensions/
  play-launcher/request`, installs `play-launcher.rvx` into `Reprise/
  Extensions/`, and restarts the guest directly into the game. The shelf stays
  on screen while the guest boots — the iPod GUI is not painted — until the
  extension's `status` file reports `launched`; then the game's own frames are
  shown. `E` toggles **Expose full firmware** (paint the boot), as the other
  Play hosts do.
- **Exit to menu:** when the extension reports `exit` (the guest's game-exit
  hook) or a failed launch (`no-game`, `list-failed`), the host stops the guest
  and returns to the shelf, with the reason on the shelf status line. `PLAY`
  in the Quick Menu still returns to the shelf by hand.
- **USB debug on by default:** at every Play launch the host seeds the
  usb-debug extension's records (`Reprise/Data/Extensions/usb-debug/.settings/
  0003` = `01 04 01 00 00 00`, `0002` = `01 04 00 00 00 00`) when unset.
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
- **Shared progress, events, and backups:** `vpod-install-ctl` emits atomic
  5-field `VPOD_PROGRESS_FILE` records with a rolling 3 s ETA (slice 5..55%),
  unwraps single-level nested game `.zip` containers (ignoring `__MACOSX`) to
  `Reprise/Games/<id>/Manifest.plist`, and renames `Doom` to `Freedoom` when
  `VPOD_STORE_BUILD=1`. `vpod-host.c` reads the 2- and 5-field progress
  records, handles `EVENT_GAME_LIFE` (kind 7) and `EVENT_CLICKER` (kind 8,
  gating ring scroll while the piezo clicker is off), and writes `backup.json`
  beside backed-up Rockbox/fork folders.

## Gaming Extras (save states, pause, rewind)

The shared Gaming Extras core (`docs/GAMING-EXTRAS.md`) is in this branch's
runner (`firmware/runner/machine.c`, `s5l8702.c/.h`). The host wires it:

- the setting **GAMING EXTRAS: ON/OFF** in the Quick Menu, persisted as
  `gaming_extras=1|0`; default **ON in vPod Play**, **OFF in regular vPod**
  until enabled (`VPOD_GAMING_EXTRAS` overrides). A change takes effect on the
  next guest start.
- when on, the runner is launched with `VPOD_GAMING_EXTRAS=1`,
  `VPOD_GAMING_DIR=<drive>/.vpod-store/gaming/<guest or Play game id>` and
  `VPOD_GAMING_GAME=<tag>`; one slot folder per guest keeps a game's states
  together.
- Quick Menu rows **PAUSE/RESUME**, **SAVE STATE (QUICK)**, **LOAD STATE
  (QUICK)** and **REWIND BACK** write the one-line command files to
  `$RUNNER_TMP/gx.cmd` (atomic `.tmp` rename). Keyboard: `Pause` toggles,
  `F5` quick save, `F6` quick load, `F7` rewind back.
- `$RUNNER_TMP/gx.state` drives the dock's PAUSED pill and the rewind count
  in the REWIND row.
- CLI for scripts: `vpod-classic --gx pause|resume|save SLOT|load SLOT|delete
  SLOT|rewind back|on|off` and `vpod-classic --gx state`.

## Now Playing

The runner reports the open track (`FRAMEOUT_EVENT_TRACK`) and play state
(`FRAMEOUT_EVENT_PLAYSTATE`) and writes `$RUNNER_TMP/nowplaying`. The host
shows it in the status dock, sends the guest's play/pause and skip for the
media keys, and prints it for scripts (`vpod-host --now-playing` →
`track=…`, `state=playing|paused`). `vpod-nowplaying` turns that into a status
bar line.

## Install progress

Downloads made by `vpod-install-ctl` stream in chunks and report numeric
progress (`progress<TAB>id<TAB>percent`); the host reads those lines while the
tool runs and shows `DOWNLOADING <id> 42%` on the Play shelf / Add More
status line instead of a bare prompt.

## Fork backups

Before an update (`UPDATE: REPRISEO`) or a staged game install rewrites
on-drive guest data, the host copies the Rockbox fork folders (`.rockbox`,
`.podbox`, `.rockpod`) into `<drive>/.vpod-store/backups/<UTC stamp>/`. A
failed backup cancels the change with a notice instead of proceeding.

## USB import

`vpod-classic --usb-volumes` lists mounted removable volumes (`/run/media/$USER/*`,
`/media/*`; `VPOD_USB_ROOTS` overrides the scan roots for tests) and
`vpod-classic --import-usb [VOLUME] [DRIVE]` imports audio from them through
the same iTunesDB sync as `--sync`. USB passthrough itself is a Y1/Y2 hardware
capability; on this desktop host USB is a data source, not a gadget role.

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

Verified on this Mac (macOS `clang`, 2027-01-01) with `sh test-alpine-host.sh`:

- headless `cc -O2 -std=gnu99 -Wall -Wextra -Werror` build of `vpod-host.c`
  with the shared `vpod-calendar.c`, and the SDL2 build (`-DVPOD_USE_SDL2`,
  Homebrew SDL2) compiles clean.
- `vpod-host --self-test` passes in Alpine Night, Alpine Ice, store and Play
  modes: shell raster, palette contrast, wheel/keys, Quick Menu rows, Gaming
  Extras (toggle, `gx.cmd`, `gx.state`), Now Playing, Play no-GUI/exit, fork
  backup guard, USB volume scan, USB-debug seeding.
- `sh test-storage.sh` passes (`test-storage: ok (0 checks failed)`).
- `sh test-get-more.sh` passes, including `--update-all`, `--play-list`,
  local `.ipg`/`.zip` install, `--install-firmware`, `--update-reprise` and
  Store refusal of online updates.
- CLI: `--now-playing`, `--gx`, `--usb-volumes`, `--import-usb` and
  `--compose-frame` (the composed Alpine Night/Ice frames are the screenshots
  under the lane's renders folder).
- `vpod-launch`, `vpod-nowplaying`, `check-bundle.sh` and `APKBUILD` pass
  `sh -n`.
- Bundle policy: `sh check-bundle.sh direct <payload root>` stages the package
  layout and runs `tools/check-bundle.py --target alpine-armv7 --variant
  direct` — 6 of 7 requirements met on this Mac; `rockbox-forks` needs the
  PodBox fork binary that the local payload cache does not carry (the
  `forks/podbox/rockbox.bin` install is wired for a full build). The store
  flavour's policy entry does not exist yet (`unknown variant 'store' for
  alpine-armv7`): asked the bundling owner in a comms note.

Not verified in this round: `abuild -r` APK creation and armv7 boot, live SDL2
rendering/click interaction, real gameplay after the Play launcher request,
live GitHub downloads/updates, and real icon decoding on an Alpine desktop.
The low-disk environment also meant no headless camera/screenshot observation
of the SDL UI; the `--compose-frame` PPM output is the rendered shell.
