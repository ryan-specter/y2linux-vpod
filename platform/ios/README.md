# vPod for iOS

iOS is an app target for the same production Classic machine. It is started on
this branch after Android, following the owner's order.

## Current state

- `VpodIOS/VpodInput.swift` holds the touch-wheel and keyboard input model with
  the shared key-byte contract. It has no UIKit dependency and can be checked
  with the host Swift compiler.
- No iOS UI target or IPA is built or verified yet. This machine has Apple
  Command Line Tools only (no iOS SDK, no simulator, no `xcodebuild`).
- The runner must be linked into the app as a static library or framework and
  run in-process, as on Android, because iOS forbids spawning a separate
  executable. Add an Objective-C/Swift entry that sets `RUNNER_TMP`,
  `FRAMES_FIFO`, `VPOD_MACHINE=classic`, `VPOD_CLASSIC_RAM_MB=96`,
  `TMPDIR`, and starts `vpod_runner_main` on a worker thread.

## UI and input contract

- Show the guest's 320x240 `IPF1` frames in a full-screen panel; the whole
  screen is the wheel surface, with circular finger drag around the centre
  for wheel detents and tap for Select.
- There is no system back button on iOS. Provide the Menu/Back action with an
  edge-swipe gesture or an on-screen Back area.
- Hardware keyboards support W/A/S/D, arrow keys, Enter, Space and
  Backspace/Escape. `VpodInput.hardwareKey` maps them to the shared bytes.

## Engine

iOS blocks writable-and-executable memory for third-party apps. Until an
allowed JIT or dual-mapped code cache exists, the host uses the portable
interpreter (`interp.c`) and keeps the same behavior. Record the engine and
measurements in this README once an iOS build runs.

## Build requirements (not present on this machine)

- Xcode with an iOS SDK and simulator or device.
- The shared `firmware/runner` C sources built for `iphoneos`/`iphonesimulator`
  with `usb_bridge_stub.c` instead of Linux raw-gadget.
- A SwiftUI/UIKit host that links the runner, reads `FRAMES_FIFO`, and presents
  the panel with the gesture and keyboard model above.

## Verified

- Input model: type-checked on macOS with `swiftc -typecheck` (see the branch
  commit/evidence note).
- iOS app, simulator, device, audio, USB and FM behavior: **not built and not
  verified**.
