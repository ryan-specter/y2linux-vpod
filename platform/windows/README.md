# vPod for Windows

Native Win32 desktop host for the shared iPod Classic machine (`firmware/runner`).
The window is the raw OS acrylic material — the iPod fascia, no painted iPod
shell — consuming
the `IPF1`/`IPE1` frame stream over a Win32 named pipe, and rendering audio
through WASAPI.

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
- `VPOD_YOUTUBE_CTL` / `VPOD_EXTENSION_CATALOG`: host extension bridge tools.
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
  Music, Get More…, check updates, toggle Acrylic backdrop, battery
  passthrough, or quit.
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

## Toolbar, trackpad wheel mode and touch screens

The toolbar follows the macOS host: HOLD pill, system selector pill, `+` Get
More, mute + volume slider, battery pill, settings/sliders, close. `+` opens
the Get More catalog menu (`iridium-extension-catalog list FILE` then `get ID`,
or `VPOD_EXTENSION_CATALOG`) with the macOS wording: "Choose an item to
install or update it", "The catalog is empty" / "Check the network connection
and try again.", "Could not change <name>". After an install or update
finishes, a dialog says so and asks "It applies when the guest restarts.
Restart now?" — Yes restarts the guest, No leaves it to the next restart.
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

## Verification status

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
