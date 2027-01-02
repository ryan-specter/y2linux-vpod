# vPod for Windows

Native Win32 desktop host for the shared iPod Classic machine (`firmware/runner`).
The window is the raw OS acrylic material — the iPod fascia, no painted iPod
shell — consuming
the `IPF1`/`IPE1` frame stream over a Win32 named pipe, and rendering audio
through WASAPI.

## Front-ends: WinUI 3 shell (primary) and Win32 host (fallback)

The flagship Windows front-end is the **WinUI 3 shell** in
[`winui/`](winui/README.md) — `vPod.Windows.exe` (C#/XAML): a real
Windows App SDK window with `DesktopAcrylicBackdrop` as the OS material, the
iPod silhouette and floating toolbar built from standard WinUI controls
(`ToggleButton`, `MenuFlyout`, `Slider`, `NavigationView` Quick Menu,
`ListView` Play shelf, `ProgressBar` install card), WinUI animations and the
guest's 320×240 frames drawn 2× nearest. It is a thin XAML front-end over
`vpod-engine.dll`, the C engine added in `src/vpod_engine.c` (same runner,
audio, input, Gaming Extras, SMTC, catalog and install services behind the C
ABI in `src/vpod_engine.h`). Build it with `build.ps1 -WinUIShell`.

The original **Win32/GDI host** (`vpod-win.exe`, built from `src/vpod_win.c`)
remains as the fallback front-end and carries the same features; its material
recipe is documented below. The engine is shared: both front-ends display the
shared frames unmodified and send the shared key bytes.

## Window material (owner recipe, 2026-12-30 23:36Z)

- **Windows 11 22H2+**: the DWM system acrylic backdrop
  (`DWMWA_SYSTEMBACKDROP_TYPE = DWMSBT_TRANSIENTWINDOW`, the Thin acrylic)
  behind an extended client frame; the client paints black so the material
  shows. Chrome (pills, wheel rims, glyphs) follows the Windows app theme
  (`AppsUseLightTheme`), the press/volume fill uses the user's accent color
  (`COLOR_HIGHLIGHT`).
- **Windows 10 1703+**: `SetWindowCompositionAttribute`
  `ACCENT_ENABLE_ACRYLICBLURBEHIND` with the recipe tint — icy blue
  (220,240,255) at TintOpacity ≈ 0.05 (gradient alpha 0x0D). The recipe's
  LuminosityOpacity layer has no Windows 10 equivalent.
- **FallbackColor**: when Windows transparency is off (`EnableTransparency =
  0`) or Battery Saver is engaged (on battery at low charge), the window
  paints the recipe's solid fallback instead — icy blue in light mode, dark
  slate in dark mode.
- **Theme switch / power changes**: `WM_SETTINGCHANGE` and
  `WM_POWERBROADCAST` re-read the theme, transparency and power state and
  re-apply the material. The Quick Menu's **Acrylic Backdrop** row switches
  between the acrylic material and the FallbackColor solid.
- **WinUI 3 note**: a full WinUI 3 host would implement the recipe directly
  with `DesktopAcrylicController` (`Kind = DesktopAcrylicKind.Thin`,
  `TintOpacity ≈ 0.05`, `LuminosityOpacity ≈ 0.15`, `FallbackColor`,
  `SystemBackdrop = DesktopAcrylicBackdrop`, `ExtendsContentIntoTitleBar`)
  on a WinUI 3 window; this host is plain Win32/GDI, so the DWM equivalents
  above deliver the same material. Porting the host to WinUI 3 replaces
  `apply_window_material()` with the controller calls one-to-one.
- **Ring and center (owner recipe, 2026-12-31 11:14Z)**: the acrylic material
  is the iPod fascia. The click-wheel ring reads on an opaque WinUI-style
  surface — a WinUI 3 port would draw the ring on the solid base/card
  material (`DesktopAcrylicKind.Base` with full opacity, or the Mica/card
  layer), aero-glass-like but opaque — while the center Select button stays
  completely transparent so the fascia material shows through. No theme
  colors: only the OS materials and the app-theme chrome.

## Build and run

Requirements on Windows 10/11: CMake 3.20+ and Visual Studio Build Tools (MSVC)
or MinGW-w64.

```powershell
.\platform\windows\build.ps1
# Include the shared runner target using the Win32 POSIX compatibility shim:
.\platform\windows\build.ps1 -BuildRunner
# Build the Store edition ("Rockbox UI Simulator", no bundled Apple firmware):
.\platform\windows\build.ps1 -StoreBuild
```

Environment variables:

- `VPOD_RUNNER`: path to `vpod-runner.exe` (default `vpod-runner.exe`).
- `VPOD_DATA_DIR`: directory holding `reprise.bin` (default), `osos.bin`,
  `rockbox.bin`, `podbox.bin`, or `rockpod.bin`.
- `VPOD_FOLDER`: host folder backed as live FAT32 via `VDISK` (default
  `%USERPROFILE%\Music\vPod`).
- `VPOD_DISK`: optional regular-file `disk.img` legacy fallback.
- `VPOD_STORE_BUILD=1`: enables the Store flavour (`Rockbox UI Simulator`,
  defaults to Rockbox, adds Developer Menu for firmware/games zip import).
- `VPOD_SYNC_SRC` / `VPOD_SYNC_MNT` / `VPOD_TOOLS_DIR`: folder-to-iTunesDB sync
  paths used by the Quick Menu / System menu action.
- `VPOD_YOUTUBE_CTL` / `VPOD_EXTENSION_CATALOG`: host extension bridge tools
  (`VPOD_EXTENSION_CATALOG` defaults to `vpod-install-ctl.cmd` beside the exe).
- `VPOD_BATTERY_PASSTHROUGH=0|1`: override the battery passthrough toggle for
  a run (default from `%APPDATA%\vPod\settings.ini`, ON).
- `VPOD_SETTINGS_FILE`: settings file path override (tests).

## Features and controls

- Borderless rounded simulator window on the raw Windows acrylic fascia
  material (Thin acrylic on Windows 11, accent acrylic with the icy-blue recipe tint
  on Windows 10, solid FallbackColor when transparency is off or Battery
  Saver is on; Acrylic toggleable from the Quick Menu; the wheel ring reads on
  an opaque WinUI-style surface with the center Select button fully
  transparent), draggable top toolbar and a top control bar
  in macOS order: HOLD pill switch (`H`), system selector pill (`iPod Classic`,
  `iPod Classic · Acc` in Accurate mode, `Press any key to release` while a wheel
  capture is active), `+` Get More (only when the guest firmware supports it:
  the iPod Classic (RepriseOS) guest on non-Store builds or an unlocked Store
  build; hidden for
  Rockbox / PodBox / RockPod and locked Store builds), mute button with an
  inline host volume slider (0..100 %, persisted `host_volume`), battery pill
  (`63%` / `AC` / `OFF`, toggles passthrough), settings/sliders (opens the
  Quick Menu) and close (`X`). The volume slider scales host output gain on
  top of the guest volume; the two stay independent.
- Right-click anywhere (or press `F10`) to open the **Quick Menu**: switch
  system (one **iPod Classic** entry, RepriseOS-powered, then Rockbox,
  PodBox, RockPod; Rockbox-only in Store builds until Developer Menu
  import), toggle Performance / Accurate, toggle Hold, Trackpad Wheel Mode
  (default ON), Mouse Lock (default OFF), sync folder to iTunesDB, YouTube
  Music, Get More…, Import Calendar (.ics)..., check updates, toggle Acrylic
  backdrop, battery passthrough, or quit.
- **RepriseOS toggle** (Quick Menu check item, shown when iPod Classic is
  the guest on non-Store builds or a Store build unlocked through the
  Developer Menu, like the Linux host; default ON, persisted as
  `repriseos=1|0` in `settings.ini`): decides whether iPod Classic boots
  RepriseOS or the stock Classic firmware. The stock firmware is never a
  selector row. Locked Store builds offer no toggle.
- Emulation mode toggle: **Performance** (augmented, default) vs **Accurate**
  (`VPOD_EMU_MODE=performance|accurate`, `VPOD_MODE=performance|accurate`,
  `VPOD_CLASSIC_RAM_MB=96|64`).
- `EVENT_BACKLIGHT` keeps desktop simulated backlight at 100% and draws a
  `BACKLIGHT LOW` hint when guest backlight drops to `<= 8/32`.
- WASAPI stereo 16-bit PCM output driven by `AUDIO_OUT=-`, adapting sample rate
  and gain from `IPE1` events (`EVENT_AUDIO_RATE`, `EVENT_VOLUME`), with the
  host volume slider applied as a separate output gain.
- Capacitive click wheel (`@xx` absolute 0..119 position + `&` lift) works on
  the wheel ring and anywhere on the body surface for MSI Claw 8 AI+ / touch
  ergonomics; ring sectors press MENU (`M`), Prev (`B`), Next (`F`), Play (`P`);
  center presses Select (`\n`/`0`); mouse wheel and single-step keyboard
  `W/A/S/D`, arrows, Enter, Space, Backspace/Escape, `H` (Hold), `F10` (Quick
  Menu).
- Absent hardware capabilities (FM radio, Bluetooth, Wi-Fi, raw USB gadget)
  stay inactive via `VpodExtBridge`.
- **Battery and charging passthrough** (`vpod_battery.c`, default ON, opt-out):
  `GetSystemPowerStatus()` is polled every 1 s and written in the shared
  battery contract (`firmware/runner/host_battery.h`,
  `docs/BATTERY-PASSTHROUGH.md`) to `%LOCALAPPDATA%\vPod\power\power.json`
  (`VPOD_DATA_DIR\power\power.json` when set), passed to the runner as
  `PODIUM_POWER_JSON`; `PODIUM_POWER_SUPPLY_DIR` points at an offline AC
  supply (`AC/online` = 0) so the USB cable switch stays off. Laptop on
  battery -> real percent, `external_power:false`; charging on AC -> bolt;
  full on AC -> 100 % Charged; plugged in not charging -> external, not
  charging; no battery (AC-only PC, `BATTERY_FLAG_NO_BATTERY`) ->
  `{"battery":{"has_battery":false}}` (100 %, no bolt, no Charged).
  Quick Menu **Battery Status Passthrough** toggles it (persisted
  `battery_passthrough=1|0` in `%APPDATA%\vPod\settings.ini`); off writes
  `{"battery":{"enabled":false}}` (100 %, no bolt, no Charged).

## Calendars

Quick Menu **Import Calendar (.ics)...** opens the file picker for a local
`.ics` calendar, stops the guest, validates and copies it into
`<drive>/Calendars/<own name>.ics` with the shared C helper
(`firmware/poc/vpod-calendar.c`), then starts the guest again and reports the
result in a dialog. `CMakeLists.txt` compiles the shared calendar source into
`vpod-win`. Windows has no single system calendar API in this target, so it
imports `.ics` files; see `docs/CALENDARS.md`.

## Toolbar, trackpad wheel mode and touch screens

The toolbar follows the macOS host: HOLD pill, system selector pill, `+` Get
More, mute + volume slider, battery pill, settings/sliders, close. `+` opens
Get More with the same groups as the Mac submenus and Android pages:
**Games**, **Apps**, **Extensions**, from the host
catalog tool `vpod-install-ctl.cmd` (shipped beside `vpod-win.exe`; override
with `VPOD_EXTENSION_CATALOG`; runs `vpod-install-ctl.ps1` on the built-in
Windows PowerShell 5.1). **Games** is ONE combined list of RepriseOS homebrew
games and click-wheel archive games sorted by name, and always ends with
**Install from File…** for a local unencrypted zip or `.ipg` bundle (a
RepriseOS homebrew package, or a click-wheel bundle with no `.sinf` and DRM
off), checked before anything is staged. Opening Get More refreshes the online
catalogs first (`--refresh-catalog`) so newly listed RepriseOS homebrew games
appear; when the catalog cannot be reached the Games submenu says so and
Install from File… is the row that works. Y2-only and host-provided extensions (Wi-Fi, Bluetooth, radio, TV-out,
YouTube Music, power off, RepriseOS update, ExtDiag, Get More, Voice Memos, USB
debug, iAP auth, battery percentage) are hidden. Choosing an item asks first
("Install <name>? … Install & Restart"), stops the guest, downloads and checks
the package, applies it to the folder drive, restarts the guest and says
"Installed <name> — vPod restarted to finish." (Remove asks the same way.) The
catalog tool verbs are `--list all`, `--stage KIND ID`, `--remove KIND ID`,
`--apply DIR`, `--inspect-file PATH`, `--install-file PATH`, `--pending`,
`--install-firmware PATH`, `--install-games PATH`, `--refresh-catalog`,
`--update-all` and `--update-reprise DIR`.
"Sync Folder to iTunesDB" warns that the iPod stops while the library updates,
stops and restarts the guest around the sync, and confirms the track count;
"Check System Updates" reports what happened and that anything new applies at
the next guest restart. Developer Menu imports (firmware zip, Reprise Games
zip) confirm and offer the same restart.

**Trackpad Wheel Mode** (default ON, persisted `trackpad_wheel=1|0` in
`%APPDATA%\vPod\settings.ini`): a click on the hardware view that Windows
reports as coming from a precision touchpad
(`GetCurrentInputMessageSource` -> `IMDT_TOUCHPAD`; the thread registers with
`RegisterTouchpadCapableThread`) enters capture instead of pressing the wheel
under the cursor. The pointer is hidden and confined to the window; touchpad
motion moves a virtual finger around the wheel with the macOS mapping (96
counts per turn, 3.75° each, `wirePos = ((raw * 5 + 3) / 4) % 120`); a click
presses the wheel button under the virtual finger (center Select, or
Menu/Next/Play/Prev sectors). Any key (Esc), right-click or focus loss exits.
A regular mouse move/click during trackpad capture exits it immediately, so
mice are unaffected. On Windows 10 (no `GetCurrentInputMessageSource`) the
source is unknown, so capture never engages from a click; Mouse Lock covers
regular mice there.

**Mouse Lock** (opt-in, default OFF, persisted `mouse_lock=1|0`): a regular
mouse click on the hardware view captures relative mouse motion onto the same
virtual wheel; click presses, any key, right-click or focus loss releases.

**Touch screens** (`WM_POINTER`, `PT_TOUCH`): finger down/move/up drive the
same wheel and toolbar hit-testing as the mouse; a tap selects the wheel
button under the finger, a circular drag drives the capacitive wheel, and
touches on toolbar buttons work. Promoted mouse messages are suppressed by
handling `WM_POINTER` for touch, so a tap does not double-fire.

## vPod Play (games shelf)

vPod Play is its own variety: start vPod with `VPOD_PLAY=1` or `--play` (the
Play launcher) to open the games shelf. The regular vPod Quick Menu has no
vPod Play row; games live under Get More. In vPod Play the shelf replaces the
guest screen and shows the installed games from `<drive>\Reprise\Games`:
with each game's icon (`iTunesArtwork`), name, version, developer/publisher,
release date and description. Metadata comes from `Manifest.plist`,
`iTunesMetaData` and `iTunesArtwork` inside the installed bundle, enriched by
`games\clickwheel-games\metadata.json` (beside the exe or from
`VPOD_GAMES_METADATA`). `W`/`S` or the arrow keys and mouse wheel select a
game; Enter or clicking the selected card launches it. **Add More** opens the
combined RepriseOS + click-wheel catalog in direct builds and the local game
zip picker in Store builds. Launching writes
`<drive>\Reprise\Data\Extensions\play-launcher\request`, copies
`play-launcher.rvx` beside the exe into `<drive>\Reprise\Extensions`, seeds
`<drive>\Reprise\Firmware\reprise.bin` and the bundled extensions, then starts
the guest straight into the game through the RepriseOS `play-launcher`
extension. In vPod Play the Quick Menu offers **Back to vPod Play Shelf** while
a game runs (the guest stops and the shelf returns), **Expose Full Firmware in
Play** and **Leave vPod Play (full vPod)**; the Play choice is persisted as
`play_mode=1|0` in `settings.ini`. In a Store build, firmware must first be
imported from Developer Menu; the shelf then switches to RepriseOS.

## Self-update

Quick Menu **Update RepriseOS & Extensions…** calls `vpod-install-ctl.ps1
--update-reprise DIR`. It stops the guest, reads the latest `RepriseOS/repriseos`
release, verifies `repriseos-classic.zip` against `SHA256SUMS`, installs any
core `.rvx` extensions named by the release manifest (schema 1; schema 2
releases with no core extension component are accepted without replacing
extensions), downloads the known-good RepriseOS body from the vPod repo
(`VPOD_REPRISE_BODY_URL`, backed up in `.vpod\backup\reprise.bin`), updates the
installed vPod/Iridium extensions from the vpod repo catalog
(`--update-all`/`--apply`), writes `Reprise\Version\repriseos` and
`Reprise\REPRISE-VERSION`, and restarts the guest when it was running. Store
builds refuse online update and catalog verbs; local `--install-file`,
`--install-firmware` and `--install-games` imports still work. The Developer
Menu now opens a file picker for firmware and game zips instead of requiring
`VPOD_FIRMWARE_ZIP`/`VPOD_GAMES_ZIP` environment variables (those overrides
still work).

## Packaging

`build.ps1` stages `.build\package` beside the built exe. Direct builds copy
`reprise.bin`, `osos.bin`, the bundled extensions (excluding
`excluded-extensions.txt` and `play-launcher`), `rockbox.bin`/`rockpod.bin`
when present, `play-launcher.rvx` and `games\clickwheel-games\metadata.json`.
Store builds copy only the host, catalog helper, `play-launcher.rvx` and game
metadata: no proprietary Apple firmware, extensions or games. When the checkout
has no firmware files, the packager warns and the user can set `VPOD_DATA_DIR`
to a folder holding them. The host defaults `VPOD_DATA_DIR` to the exe folder
when firmware is found there.

## Engine

On Windows x86_64 and arm64 hosts, the shared runner selects the host JIT where
permitted or falls back to the portable interpreter (`interp.c`).

## Storage location (unified store)

The Quick Menu's **Storage Location...** item picks where vPod keeps its
files, matching the macOS/Android store contract: any drive Windows shows —
a microSD card included, FAT32, exFAT or NTFS alike — or a folder on it. A
folder dialog explains the deal up front ("the folder itself becomes the vPod
drive; vPod keeps its metadata in .vpod-store inside it; existing files are
visible to the guest"). The chosen folder is the drive and vPod keeps its
metadata in `<location>\.vpod-store`, guarded by the `vpod-owned` marker;
older installs with `<location>\.vpod-store\drive` keep their nested drive.
Prefer a dedicated folder rather than your Music library, and nothing is
erased automatically (a fresh start stays a clearly-asked choice in setup,
never a host side effect). The
runner restarts onto the chosen drive right away. The choice persists as
`storage_location=...` in `%APPDATA%\vPod\settings.ini`; **Use Default vPod
Folder** appears under the same item to switch back (the previous location
stays untouched). `VPOD_DRIVE_LOCATION=DIR` overrides it for one run (the
same variable the macOS host takes); an unowned `.vpod-store` or a link in
its place is refused with an explanation dialog and nothing changes.

Tests: `test-store.c` compiles the contract helpers (claim, reuse,
refusal, preservation) with `x86_64-w64-mingw32-gcc -Wall -Wextra -Werror`
in Docker `vpod-mingw:latest`:
`docker run --rm -v "$PWD:/src" -w /src vpod-mingw:latest sh -c 'x86_64-w64-mingw32-gcc -O2 -std=gnu99 -Wall -Wextra -Werror test-store.c -o test-store.exe'`
from this directory. The same helpers run for real on POSIX hosts
(`platform/linux/test-storage.sh`).

## Wave 1 feature parity (2027-01-01)

The host driver for every capability the hardware supports is in place and
covered by portable tests (`test-*.c`, run on a POSIX build machine and
cross-compiled with MinGW `-Wall -Wextra -Werror`). Nothing here is claimed to
have been run on a Windows PC.

- **Gaming Extras (save states, pause, rewind)** — `src/vpod_gaming.c`. The
  Quick Menu has **Gaming Extras** (a persisted switch, `gaming_extras=1|0`,
  default ON in vPod Play and OFF in regular vPod until enabled; a change
  applies at the next guest start) and its submenu: Pause/Resume, Quick
  Save/Load, Save/Load Slot 1–3, Step Back, Step Forward, Rewind Hold. The
  host launches the runner with `VPOD_GAMING_EXTRAS=1`,
  `VPOD_GAMING_DIR=<data>\gaming\<guest>`, `VPOD_GAMING_GAME=<guest>`,
  writes each command to `<RUNNER_TMP>\gx.cmd.tmp` and renames it onto
  `gx.cmd`, and reads `gx.state` every 500 ms; a paused / rewind-span status
  pill sits between the guest panel and the wheel. `test-gaming.c` covers
  state parsing, command lines, slot rules and the default. The shared runner
  core from VPOD-100 (`machine.c` / `s5l8702.c`) is not on this branch yet —
  sync requested from the runner owner.
- **Now Playing / media keys (SMTC)** — `src/vpod_media.c`, `src/vpod_smtc.c`.
  The host takes the System Media Transport Controls for its window through
  the published WinRT ABI (no C++ projections): `ButtonPressed` becomes the
  shared media commands routed to guest input bytes (active → Click Wheel
  `P`/`F`/`B` press + release, background → Mikey centre `K`; a play while
  playing or pause while paused sends nothing), and the display updater
  carries the guest's title/artist/album and playback status. The track comes
  from `<RUNNER_TMP>\nowplaying` looked up read-only in the drive's own
  `iPod_Control/iTunes/iTunesDB`; without metadata the surface shows
  `vPod` / `vPod Play`. When SMTC is unavailable the keyboard media keys are
  registered as window hotkeys instead. `test-media.c` covers the iTunesDB
  parser (UTF-8 and UTF-16LE strings), lookup, the volume mapping and the
  routing table. The runner's `FRAMEOUT_EVENT_TRACK` (9) /
  `FRAMEOUT_EVENT_PLAYSTATE` (10) and `nowplaying` file are newer than the
  shared runner on this branch — sync requested.
- **Sleep suppression (idle screen)** — while a guest runs the host holds
  `SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED |
  ES_DISPLAY_REQUIRED)` and releases it when the guest stops, so the guest's
  own idle frame (backlight off, then its idle status/time) stays visible
  instead of the system sleeping the display or the machine.
- **Numeric install progress** — `src/vpod_install.c`. Catalog changes,
  Install from File and Update Installed Homebrew run on a worker thread with
  a progress card over the guest panel: the percentage follows the
  downloaded payload bytes during staging (`--stage`), then the verify,
  apply and restart phases (5 → 70 → 72 → 75 → 90 → 95 → 100 %), and a
  failure shows its reason on the card and in a dialog. `test-install.c`
  covers the percent ladder and labels.
- **Play no-GUI launch + exit return** — in vPod Play the guest's own boot
  GUI is not painted while a game starts (the shelf's *Starting <game>…*
  card shows the play-launcher status instead) until the extension reports
  `v7 launch row N`; when the guest leaves the game the extension writes
  `exit` to `Reprise\Data\Extensions\play-launcher\status`, which stops the
  guest and returns to the shelf. Quick Menu **Expose Full Firmware in Play**
  (`play_expose=1|0`, default off) shows the whole guest UI instead.
- **USB-debug on by default in Play** — every Play boot seeds
  `Reprise\Data\Extensions\usb-debug\.settings\0003` (Debugging on) and
  `0002` (Disk Mode off) with the two setting records, and stages the
  `play-usb-debug.rvx` companion beside `play-launcher.rvx` when it sits
  next to the exe. `test-play.c` checks the record bytes.
- **Homebrew catalog update state** — Get More shows `[Update available]`
  on rows the catalog reports as `update`, and both the Quick Menu and the
  Get More menu offer **Update Installed Homebrew…** (with the number
  available): it runs `vpod-install-ctl.ps1 --update-all` and `--apply`
  behind the progress card, or reports "Everything is already up to date".
  Hidden in Store builds alongside the other online paths.
- **Rockbox fork backups** — `src/vpod_forks.c`. On each guest start the
  drive's `/.rockbox`, `/.rockbox-podbox` and `/.rockbox-rockpod` folders are
  fingerprinted from their own files and copied to `<data>\rockbox\<fork>\.rockbox`
  with a `backup.json` (fork, signature, source); an unchanged folder is
  skipped, a missing fork folder is restored from its own backup, and forks
  never clobber each other. `test-forks.c` covers fingerprint, signature,
  backup, isolation and restore.
- **Storage onboarding** — a first run asks where the library should live
  (pick a folder or card, or use vPod's own folder under Music); the answer
  is persisted (`onboarded=1`) and the Quick Menu's **Storage Location…**
  stays available afterwards.
- **WinUI 3 shell** — `winui/` + `src/vpod_engine.c/h`. A native XAML
  front-end over the engine DLL: acrylic backdrop, floating toolbar, click
  wheel, Play shelf, progress card, status strip and a `NavigationView` Quick
  Menu with real WinUI controls on each capability page. Built/not compiled:
  the engine DLL cross-compiles clean with MinGW and its 24 exports match the
  C# P/Invoke list; the C#/XAML project could not be compiled on this Mac (no
  .NET SDK / Windows App SDK) — see `winui/README.md`.
- **Bundle policy** — `build.ps1` stages the full payload set (guest bodies,
  extensions, Rockbox and both fork bodies, catalog, preinstalled homebrew
  games, classic resource), zips the finished package (`direct` or `-StoreBuild`
  → `store`) and runs `tools/check-bundle.py --target windows --variant
  <direct|store>` on the zip. The direct zip passes 8/8 against the policy when
  the payload is present in the checkout; the policy has no `windows/store`
  variant yet (requested from the bundling owner).

Tests: `test-input.c`, `test-play.c`, `test-battery.c`, `test-gaming.c`,
`test-media.c`, `test-forks.c`, `test-install.c` (POSIX `cc -std=gnu99 -Wall
-Wextra -Werror -Isrc`, or `ctest`), plus `test-store.c` on Windows.

## Verification status

- **vPod Play, self-update and packaging (2027-01-01):** portable metadata unit
  test `test-play.c` PASS on macOS `clang -Wall -Wextra -Werror`; `test-input.c`
  PASS and `test-battery.c` PASS with `-Isrc`; the direct (`VPOD_STORE_BUILD=0`)
  and Store (`VPOD_STORE_BUILD=1`) hosts cross-compile and link cleanly with
  MinGW-w64 in Docker `vpod-mingw:latest` using a temporary
  `struct _stat` fix for the shared
  `firmware/poc/vpod-calendar.c` (`struct stat` mismatches MinGW `_stat`).
  **Known shared-file issue:** the checked-in
  `firmware/poc/vpod-calendar.c` still needs `struct _stat` under `_WIN32`
  before the Windows build passes with `-Werror`; that file is outside
  `platform/windows/` and was not changed here. PowerShell syntax was checked
  only with a brace/quote balance check because `pwsh` is not installed here
  (the Docker PowerShell image pull failed); the scripts have not been executed.
  The Play shelf UI, icon decoding on Windows, play-launcher boot, real
  firmware download/update and zip imports were not run on Windows; no live
  verification is claimed for them.

- **Built/checked on macOS 2026-12-30:** Portable C units (`vpod_extensions.c`,
  `vpod_wasapi.c`, `vpod_sync.c`, `vpod_win.c`, `vpod_win32_shim.c`) checked
  with `clang -Wall -Wextra -Werror -std=gnu99 -fsyntax-only`, and host unit
  tests verified `vpod_sync_escape_ps_single()` and `vpod_sync_is_safe_arg()`.
- **Cross-compiled on 2026-12-30:** The complete host (`vpod-win.exe`) compiled
  and linked with MinGW-w64 `x86_64-w64-mingw32-gcc` (`-Wall -Wextra -Werror`)
  for both `VPOD_STORE_BUILD=0` and `VPOD_STORE_BUILD=1` under Docker
  `linux/amd64` (fixed `_O_BINARY` include and local WASAPI GUID definitions).
- **Battery passthrough (2026-12-30):** `vpod_battery.c` + `vpod_win.c`
  compile clean with `clang -Wall -Wextra -Werror -std=gnu99` on macOS;
  `test-battery.c` (map, contract JSON, cable-off supply, settings) passes on
  macOS `clang` and Linux `gcc`; every published JSON was parsed through
  VPOD-8's `firmware/runner/host_battery.h` with the expected `c`/`u`/`f`/`r`
  state and percent (charging 63, on battery 63, full 100, not charging 80,
  99/100 charging, no battery, unknown, toggle off). The full host
  (`vpod-win.exe`) and the test cross-compiled and linked with MinGW-w64
  `x86_64-w64-mingw32-gcc -Wall -Wextra -Werror` (direct and Store flavours)
  in Docker `vpod-mingw:latest`.
- **Trackpad wheel mode, touch screens and toolbar parity (2026-12-30):**
  `src/vpod_input.c` holds the portable virtual wheel, toolbar layout, Get
  More TSV parser and settings helpers; `test-input.c` passes on macOS `clang`
  and MinGW-w64 (`x86_64-w64-mingw32-gcc -Wall -Wextra -Werror`). The full host
  (`vpod-win.exe`) cross-compiled and linked cleanly for both direct and Store
  flavours in Docker `vpod-mingw:latest`.
- **Not verified live (2026-12-30):** the new toolbar drawing (GDI icons,
  `iPod Classic · Acc` middle dot through the ANSI path, battery/volume pill), the
  Get More popup and catalog tool, Trackpad Wheel Mode on a real Windows
  Precision Touchpad (`GetCurrentInputMessageSource`, `ClipCursor`,
  `ShowCursor`, pointer recentering), Mouse Lock, `WM_POINTER` touch input on
  a Windows touch screen, WASAPI host volume, and `%APPDATA%` settings
  persistence were not run on a Windows PC; they are built, not verified.
- **Not verified live:** MSVC `cl.exe`, Mica / Acrylic DWM rendering, MSI Claw
  8 AI+ touch/gamepad ergonomics, WASAPI audio output, PowerShell
  `Mount-DiskImage` sync, live `GetSystemPowerStatus()` readings on a
  Windows PC, the Quick Menu toggle and `%APPDATA%` settings persistence on
  Windows, and live `firmware/runner` execution under `vpod_win32_shim.c`
  were not run on a Windows machine. The optional `-BuildRunner` target was
  not compile-checked (the Docker x86_64 QEMU layer crashed on compiler
  invocations); the shared runner battery change (`host_battery.h` +
  `s5l8702.c` battery lines) also needs syncing into this branch before the
  Windows runner shows the bolt/Charged.
- **Unified storage (2026-12-30):** the full host (`vpod-win.exe`) with the
  Storage Location cross-compile and link passes `-Wall -Wextra -Werror` in
  Docker `vpod-mingw:latest`; `test-store.c` (claim, reuse, refusal,
  preservation, location recovery) compiles clean the same way. The same
  contract helpers pass their runtime checks on POSIX
  (`platform/linux/test-storage.sh`). `firmware/runner/vpod-store.h` synced
  into this branch verbatim from the master working tree. Built, not
  verified on a Windows machine: the folder dialog itself, the store claim
  on a real FAT32/exFAT/NTFS card, the settings round-trip and a guest boot
  onto the store drive.


## Wave 1 verification (2027-01-01)

- **Portable tests PASS (macOS clang, `-Wall -Wextra -Werror`)**: `test-input`
  (incl. catalog bytes + update count), `test-play` (metadata, usb-debug
  records, play-launcher status), `test-battery`, `test-gaming`,
  `test-media`, `test-forks`, `test-install`.
- **MinGW-w64 cross-compile PASS** in Docker `vpod-mingw:latest`
  (`-std=gnu99 -Wall -Wextra -Werror`): `vpod-win.exe` direct and store, and
  all eight test executables.
- **Bundle check PASS**: the payload layout `build.ps1` stages was assembled
  on this Mac and `tools/check-bundle.py --target windows --variant direct`
  reported 8/8 requirements, 0 failed (41 files). `--variant store` exits 2:
  the bundle policy has no `windows/store` variant yet.
- **Not verified on a Windows PC**: SMTC registration and media keys, the
  sleep-suppression behavior, the progress card, trackpad wheel capture, the
  PowerShell build, `vpod-install-ctl.ps1` downloads, GUID/ABI calls at
  runtime, and the drive/folder dialogs. Built and unit-tested only.
- **Shared dependencies requested by comms note**: runner sync onto
  `platform/windows` for Gaming Extras (`VPOD_GAMING_EXTRAS`, `gx.cmd` /
  `gx.state`) and the media events (`FRAMEOUT_EVENT_TRACK` 9,
  `FRAMEOUT_EVENT_PLAYSTATE` 10, `$RUNNER_TMP/nowplaying`); a `windows/store`
  entry in `tools/bundle-policy.json`.


## WinUI shell pass (2027-01-01, owner steer 18:43Z)

- `src/vpod_engine.c/h`: the runner, frame/audio pipes, WASAPI output, key
  bytes, Gaming Extras, SMTC, play shelf, catalog, install jobs and storage
  behind a C ABI — built as `vpod-engine.dll` (24 exports). MinGW-w64
  `-Wall -Wextra -Werror` PASS. Status struct layout verified from C
  (`sizeof(VpodEngineStatus)=1240`, offsets checked against `VpodEngine.cs`).
- `winui/`: WinUI 3 XAML shell (`vPod.Windows.csproj`, `App.xaml`,
  `MainWindow.xaml(.cs)`, `VpodEngine.cs`, `app.manifest`). XAML/manifest/CSProj
  are well-formed XML; the C# project is **not compiled here** (no Windows,
  no .NET SDK) — `dotnet publish` on Windows is the first build.
- The Win32 host `vpod-win.exe` stays as the fallback with the wave-1 parity
  features intact (portable tests and MinGW builds still PASS).

## Cross-platform parity pass (2027-01-02)

- **Added:** `EVENT_GAME_LIFE` (7) and `EVENT_CLICKER` (8) handling in both
  `vpod_engine.c` and `vpod_win.c` (`clicker_on` initialized to 1 at init/start
  so scroll works before the first event, gating wheel drag in `vpod_win.c`);
  5-field `VPOD_PROGRESS_FILE` parsing (`vpod_install_parse_record`, bytes and
  ETA formatting in `vpod_install.c`, appended to `install_label` without
  changing `VpodEngineStatus` layout); chunked 256 KiB download progress with
  3 s rolling ETA, `STAGED`/`DONE` marks, single-level nested-zip unwrap and
  store Doom-to-Freedoom display rename in `vpod-install-ctl.ps1`; and the
  shared DMAC non-overlapping RAM `memcpy` fast path in
  `firmware/runner/s5l8702.c` (`test-s5l8702.c` includes `6a`/`6b` capture
  assertions and DMAC non-overlap/overlap tests).
- **Not verified on Windows hardware:** live Win32/WinUI 3 execution,
  PowerShell `vpod-install-ctl.ps1` execution (`pwsh` unavailable on this Mac;
  checked only for delimiter balance), and live downloads.
