# vPod for Windows — WinUI 3 shell

`vPod.Windows.exe` is the native XAML front-end for Windows, the twin of the
macOS host: the iPod silhouette and floating toolbar on the OS's own material,
WinUI 3 controls and animations, and the guest's 320×240 frames drawn 2×
nearest-neighbour — never restyled.

| piece | where |
| --- | --- |
| engine (runner process, frame/audio pipes, WASAPI, input bytes, Gaming Extras, SMTC, catalog, install jobs) | `../src/vpod_engine.c` → `vpod-engine.dll` (C ABI in `../src/vpod_engine.h`) |
| XAML shell | `MainWindow.xaml(.cs)`, `App.xaml(.cs)`, `VpodEngine.cs` |
| project | `vPod.Windows.csproj` (.NET 8, Windows App SDK 1.6, unpackaged self-contained) |

## What the shell is

- **Backdrop**: `DesktopAcrylicBackdrop` (Win11 Thin acrylic as the OS material;
  `MicaBackdrop` fallback). The window is the material; the LCD sits on a WinUI
  card surface (`CardBackgroundFillColorDefaultBrush`), the wheel ring reads on
  the same opaque card and the centre Select stays transparent so the material
  shows through — the same recipe the Win32 host documented.
- **Floating toolbar** on the acrylic: HOLD pill (`ToggleButton`), guest
  selector (`Button` + `MenuFlyout`: iPod Classic / Rockbox / PodBox / RockPod,
  Accurate mode, RepriseOS), `+` Get More, mute + volume `Slider`, battery
  pill, settings (opens the Quick Menu) and close. Draggable via
  `SetTitleBar` with `ExtendsContentIntoTitleBar`.
- **LCD**: `Image` over a 640×480 `WriteableBitmap` filled from the engine's
  320×240 BGRA frame with 2× integer pixel doubling.
- **Overlays** drawn in XAML over the LCD: the vPod Play shelf (`ListView`,
  Add More, Back, opens the Get More catalog in a `ContentDialog`), the
  *Starting <game>…* card while the guest boots silently into a game, and the
  numeric install progress card (`ProgressBar` bound to the engine percent,
  error text and an OK button to dismiss).
- **Click wheel**: XAML ellipses and glyphs; pointer presses map the ring's
  sectors (Menu / Next / Play / Prev) and the centre Select, a drag on the ring
  drives the capacitive wheel with the finger dot, the mouse wheel steps.
- **Quick Menu**: a `NavigationView` (left pane) with the capability rows as
  pages, each using standard controls: Guest (`ComboBox`, `ToggleSwitch`), Audio
  & Volume (`Slider`, `ToggleSwitch`), Gaming Extras (switch + Pause/Resume,
  Quick Save/Load, Slots 1–3, Step Back/Forward, Rewind Hold), vPod Play (play
  mode, Expose Full Firmware, shelf buttons), Storage (`FolderPicker` →
  `.vpod-store`), Updates (RepriseOS + homebrew), Developer (battery
  passthrough, Get More, about).
- **Keyboard**: W/A/S/D, arrows, Enter, Space, Backspace/Escape, H (Hold), F10
  (Quick Menu), as on every host.
- **Status strip**: Gaming Extras summary (Paused · rewind span) and Now
  Playing (`title — artist`).
- **Media**: the engine takes the System Media Transport Controls for the
  window and routes its buttons to guest input bytes.

## Build

```powershell
# 1. Engine + tests (CMake/MinGW or MSVC)
.\platform\windows\build.ps1 -WinUIShell
#    or, separately:
cmake -S platform\windows -B platform\windows\.build && cmake --build platform\windows\.build --target vpod-engine
dotnet publish platform\windows\winui\vPod.Windows.csproj -c Release -r win-x64 --self-contained false -p:WindowsAppSDKSelfContained=true
```

Needs the .NET 8 SDK and the Windows App SDK 1.6 packages (NuGet). The engine
DLL (`vpod-engine.dll`) and `vpod-runner.exe` are copied beside the published
exe.

## Honest status

The engine DLL compiles with MinGW-w64 `-Wall -Wextra -Werror`; its exported
C ABI is checked against the C# P/Invoke list, and the status struct layout is
verified (`sizeof(VpodEngineStatus) == 1240`, offsets checked from the C side).
The XAML/C# project is **written, not compiled on this Mac** (no Windows,
no .NET SDK): `dotnet publish` on a Windows PC is the first real build. The
Win32 host (`vpod-win.exe`) remains the fallback front-end with the same
engine features.
