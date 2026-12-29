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
```

Environment variables:

- `VPOD_RUNNER`: path to `vpod-runner.exe` (default `vpod-runner.exe`).
- `VPOD_DATA_DIR`: directory holding `reprise.bin` (default), `osos.bin`,
  `rockbox.bin`, `podbox.bin`, or `rockpod.bin`.
- `VPOD_DISK`: path to `disk.img`.
- `VPOD_SYNC_SRC` / `VPOD_SYNC_MNT` / `VPOD_TOOLS_DIR`: folder-to-iTunesDB sync
  paths used by the System menu action.
- `VPOD_YOUTUBE_CTL` / `VPOD_EXTENSION_CATALOG`: host extension bridge tools.

## Features and controls

- Borderless rounded simulator window with Windows 11 Mica backdrop (Acrylic
  toggleable from the system menu), draggable body, and close button (`X`).
- System selector menu: **RepriseOS** (default), OSOS, Rockbox, PodBox, RockPod,
  plus updater, YouTube Music, Get More, and folder sync hooks.
- Emulation mode toggle: **Performance** (augmented, default) vs **Accurate**
  (`VPOD_MODE=performance|accurate`, `VPOD_CLASSIC_RAM_MB=96|64`).
- WASAPI stereo 16-bit PCM output driven by `AUDIO_OUT=-`, adapting sample rate
  and gain from `IPE1` events (`EVENT_AUDIO_RATE`, `EVENT_VOLUME`).
- Click wheel drag (`q`/`e`), ring sectors (MENU/`M`, Prev/`B`, Next/`F`,
  Play/`P`), center button (Select `\n`/`0`), mouse wheel, and keyboard
  `W/A/S/D`, arrows, Enter, Space, Backspace/Escape.
- Absent hardware capabilities (FM radio, Bluetooth, Wi-Fi, raw USB gadget)
  stay inactive via `VpodExtBridge`.

## Engine

The portable interpreter (`interp.c`) is the expected engine on Windows x86_64
and arm64; the existing ARM32 JIT requires an ARM32 host with executable guest
memory.

## Verification status

- **Built/checked on macOS 2026-12-29:** Portable C units (`vpod_extensions.c`,
  `vpod_wasapi.c`, `vpod_sync.c`) syntax-checked with `clang -Wall -Wextra -fsyntax-only`.
- **Not verified:** Native Windows compilation (`cl.exe` / MinGW-w64), Mica /
  Acrylic DWM rendering, WASAPI audio output, PowerShell `Mount-DiskImage` sync,
  and live `firmware/runner` execution under `vpod_win32_shim.c` were not run on
  a Windows machine. The full `firmware/runner` Win32 port still requires
  replacing Linux-only headers/signals inside `runner` builds with the shim.
