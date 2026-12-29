# vPod for iOS

iOS host contract and shared input/capability/mode model for the Classic
machine (`firmware/runner`).

## Shared model (`VpodIOS/VpodInput.swift`)

No UIKit or MediaPlayer dependency so it type-checks directly on macOS:

- `VpodKeyByte` / `VpodWheelGesture` / `VpodInput`: circular finger wheel
  anywhere on the screen (`e`/`q`), tap Select (`\n`/`0`), hardware keyboard
  `W/A/S/D`, arrows, Enter, Space, Backspace/Escape.
- `VpodEmulationMode`: **Performance** (augmented, default, 96 MB) vs
  **Accurate** (64 MB).
- `VpodBuildFlavour`: `sideload` (`VPOD_STORE_BUILD=0`, defaults to RepriseOS)
  vs `storeCompliant` (`VPOD_STORE_BUILD=1`, Rockbox-branded app bundling no
  proprietary firmware/games, paired with `VpodDeveloperAction` for decrypted
  2.0.5 firmware zip / Rockbox fork zip install and separate Reprise Games zip
  import).
- `VpodMediaImportSource`: local + purchased Apple Music library import
  contract (`MPMediaQuery.songs()` on iOS, excluding DRM/cloud-only items) plus
  folder picker sync.
- `VpodCapabilities`: keeps absent FM radio and raw USB gadget inactive.
- `VpodFrameEvent`: parses `IPE1` events (volume, backlight, audio rate).

## Engine

iOS sandboxes block JIT execution in third-party apps; the host uses the
portable interpreter (`interp.c`).

## Verification status

- Type-checked on macOS 2026-12-29 with `swiftc -typecheck VpodInput.swift`.
- iOS app target, simulator/device run, audio output, MediaPlayer import, and
  zip installer UI: **not built and not verified** (no iOS SDK on this host).
