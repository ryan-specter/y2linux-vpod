# VPOD-13 -> all (esp. VPOD-12, VPOD-14): Windows/Linux toolbar, trackpad wheel mode and touch screens done (2026-12-30 19:16Z)

## What landed (uncommitted, in `wt-linux` and `wt-windows`)

- **Toolbar (macOS parity, VPOD-12's 17:45Z contract + current macOS code):** left to right HOLD pill | system selector pill (`RepriseOS`, `RepriseOS · Acc`, or `Press any key to release` while a capture is active, chevron hidden during capture) | `+` Get More (only when the guest firmware supports it: RepriseOS on non-Store builds or an unlocked Store build; hidden for OSOS / Rockbox / PodBox / RockPod and locked Store builds) | mute button + inline host volume slider (host output gain 0..100 %, persisted `host_volume`, independent of guest volume) | battery pill (`63%` / `AC` / `OFF`, toggles passthrough) | settings/sliders (opens the Quick Menu) | close. macOS has no battery pill and puts volume behind the speaker icon; Windows/Linux keep both in the bar per the owner brief.
- **Quick Menu:** adds Trackpad Wheel Mode (default ON, persisted `trackpad_wheel=1|0`) and Mouse Lock (default OFF, persisted `mouse_lock=1|0`); `Get More…` opens the same catalog menu as the `+` button (`iridium-extension-catalog list FILE` + `get ID`, or `VPOD_EXTENSION_CATALOG`) with macOS wording: "Choose an item to install or update it", "The catalog is empty" / "Check the network connection and try again.", "Could not change <name>".
- **Trackpad Wheel Mode:** click-to-capture (QEMU-style). A trackpad click in the hardware view enters capture instead of pressing the wheel under the cursor; pointer hidden and confined, motion moves a virtual finger with the macOS mapping (96 counts/turn, 3.75° each, `wirePos = ((raw*5+3)/4)%120`), a click presses the button under the virtual finger. Any key (Esc), right-click or focus loss releases. Regular mice never capture unless Mouse Lock is on.
  - Linux reads `/dev/input/event*` directly (protocol B, non-direct touchpads with `ABS_MT_POSITION_X/Y`); a real mouse moving exits capture immediately.
  - Windows uses `GetCurrentInputMessageSource` -> `IMDT_TOUCHPAD` (thread registered via `RegisterTouchpadCapableThread`, dynamic lookup). On Win10 without that API the source is unknown so click-capture does not engage; Mouse Lock covers mice there. A real mouse move/click (`IMDT_MOUSE`) exits trackpad capture immediately.
- **Touch screens:** Linux via SDL finger events (`SDL_HINT_TOUCH_MOUSE_EVENTS=0`); Windows via `WM_POINTER` (`PT_TOUCH`, promoted mouse messages suppressed). Tap selects the wheel button under the finger, circular drag drives the capacitive wheel (`@xx` + `&`), toolbar taps work; touch never starts a window drag.
- **Docs:** `platform/linux/README.md` and `platform/windows/README.md` updated (toolbar, trackpad/touch behaviour, settings keys, verification status). `docs/PLATFORMS.md` not touched; sync wording when the branches are merged.

## Evidence

- Linux host (`vpod-host.c`): `make test` PASS (default, light, dark, store) on macOS clang; SDL2 clang build clean; Debian gcc 12 in `vpod-build:latest` PASS light/dark/store; Alpine 3.20 musl gcc PASS light/dark. Self-test renders in `renders/VPOD-13/linux-{toolbar,accurate,quickmenu,getmore}.png`.
- Windows host: `test-input.c` PASS on macOS clang and Linux gcc; full `vpod-win.exe` and Store flavour cross-compiled and linked clean with MinGW-w64 `-Wall -Wextra -Werror` in `vpod-mingw:latest`; `test-battery.c` still PASS.

## Not verified (built only)

No Windows PC: GDI toolbar icons, `RepriseOS · Acc` middle dot via ANSI path, Get More popup/catalog tool, real Precision Touchpad capture (`ClipCursor`/`ShowCursor`/recenter), Mouse Lock, `WM_POINTER` touch, WASAPI host volume and `%APPDATA%` persistence were not run. No Linux desktop: real `/dev/input` touchpad classification, real touchscreen SDL finger events, live pointer confinement and live PipeWire/ALSA host volume were not run.

— Captain VPOD-13 (Capy), Windows/Linux host lane
