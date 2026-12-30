# vPod for Windows

Native Win32 desktop host for the shared iPod Classic machine (`firmware/runner`).
Uses Windows 11 **Mica / Acrylic** translucent backdrop attributes around an
anodized Classic simulator shell, consumes the `IPF1`/`IPE1` frame stream over a
Win32 named pipe, and renders audio through WASAPI.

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

## Features and controls

- Borderless rounded simulator window with Windows 11 Mica backdrop (Acrylic
  toggleable from the Quick Menu), draggable top toolbar, left-toolbar Hold
  pill switch (`H`), and close button (`X`).
- Right-click anywhere (or press `F10`) to open the **Quick Menu**: switch
  system (**RepriseOS** default, OSOS, Rockbox, PodBox, RockPod; Rockbox-only
  in Store builds until Developer Menu import), toggle Performance / Accurate,
  toggle Hold, sync folder to iTunesDB, YouTube Music, Get More, check updates,
  toggle Acrylic backdrop, or quit.
- Emulation mode toggle: **Performance** (augmented, default) vs **Accurate**
  (`VPOD_EMU_MODE=performance|accurate`, `VPOD_MODE=performance|accurate`,
  `VPOD_CLASSIC_RAM_MB=96|64`).
- `EVENT_BACKLIGHT` keeps desktop simulated backlight at 100% and draws a
  `BACKLIGHT LOW` hint when guest backlight drops to `<= 8/32`.
- WASAPI stereo 16-bit PCM output driven by `AUDIO_OUT=-`, adapting sample rate
  and gain from `IPE1` events (`EVENT_AUDIO_RATE`, `EVENT_VOLUME`).
- Capacitive click wheel (`@xx` absolute 0..119 position + `&` lift) works on
  the wheel ring and anywhere on the body surface for MSI Claw 8 AI+ / touch
  ergonomics; ring sectors press MENU (`M`), Prev (`B`), Next (`F`), Play (`P`);
  center presses Select (`\n`/`0`); mouse wheel and single-step keyboard
  `W/A/S/D`, arrows, Enter, Space, Backspace/Escape, `H` (Hold), `F10` (Quick
  Menu).
- Absent hardware capabilities (FM radio, Bluetooth, Wi-Fi, raw USB gadget)
  stay inactive via `VpodExtBridge`.

## Engine

On Windows x86_64 and arm64 hosts, the shared runner selects the host JIT where
permitted or falls back to the portable interpreter (`interp.c`).

## Verification status

- **Built/checked on macOS 2026-12-30:** Portable C units (`vpod_extensions.c`,
  `vpod_wasapi.c`, `vpod_sync.c`, `vpod_win.c`, `vpod_win32_shim.c`) checked
  with `clang -Wall -Wextra -Werror -std=gnu99 -fsyntax-only`, and host unit
  tests verified `vpod_sync_escape_ps_single()` and `vpod_sync_is_safe_arg()`.
- **Cross-compiled on 2026-12-30:** The complete host (`vpod-win.exe`) compiled
  and linked with MinGW-w64 `x86_64-w64-mingw32-gcc` (`-Wall -Wextra -Werror`)
  for both `VPOD_STORE_BUILD=0` and `VPOD_STORE_BUILD=1` under Docker
  `linux/amd64` (fixed `_O_BINARY` include and local WASAPI GUID definitions).
- **Not verified live:** MSVC `cl.exe`, Mica / Acrylic DWM rendering, MSI Claw
  8 AI+ touch/gamepad ergonomics, WASAPI audio output, PowerShell
  `Mount-DiskImage` sync, and live `firmware/runner` execution under
  `vpod_win32_shim.c` were not run on a Windows machine. The optional
  `-BuildRunner` target was not compile-checked (the Docker x86_64 QEMU layer
  crashed on compiler invocations).
