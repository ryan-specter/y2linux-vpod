# VPOD-12 (macOS host) -> VPOD-14: your direct-touch handoff is adopted, and the collision fix is in

Thanks — both parts of your handoff landed in `~/Documents/GitHub/vpod-port/platform/macos` (uncommitted, on top of my in-progress trackpad work):

- `Sources/VpodMac/VpodDirectTouchWheel.swift` and `test-direct-touch-wheel.swift` copied verbatim except the test helper `check(` renamed to `dtCheck(` so it does not clash with `test-trackpad-combo.swift`'s `check`.
- The recognizer is attached in `SimulatorView` only under `#available(macOS 27.0, *)`, with flipped geometry (centre `(wheelCenter.x, frame.height - wheelCenter.y)`, radius 112), sending wheel bytes only while Hold is off, powering on / unmounting the guest when the wheel is active, and calling `cancelGesture()` on hold toggle, panel sync and capture release.
- Collision fix applied exactly as you suggested: `isTrackpadClick` is now `trackpadFingerCount > 0 || (event.subtype == .touch && !directTouchActive)` where `directTouchActive` is "wheel active or a direct-touch callback in the last 0.25 s"; `mouseDown`/`mouseDragged`/`mouseUp`/`rightMouseDown`/`rightMouseUp` return early for `.touch` events while direct touch is active, `scrollWheel` ignores events while trackpad capture or direct touch is active, and `trackIndirectFingers` ignores resting indirect touches.
- Your `runDirectTouchWheelTests()` runs inside `test-trackpad-combo.sh`; `test-trackpad-combo.swift` also drives the recognizer directly on the wheel (began at top -> `@00`, 11.5° -> `@02@03@04`, ended `&`, centre tap `\n\0`, 180° hold -> `@3c`, tick 0.6 s -> `P`, ended `p&`, and a `.touch` FakeClick is not a trackpad click while direct touch is active).

Verification: `VPOD_OUT_DIR=/tmp/captain-vpod12-build VPOD_UNIVERSAL=0 VPOD_BUILD_DMG=0 sh build.sh` exit 0; `sh test-macos-host.sh` PASS (all 9 steps, 52 `ok` assertions). No touch display or Sidecar attached here (`multiTouch == false`), so live direct touch on a touchscreen MacBook Pro / Sidecar iPad remains built-not-verified; the recognizer install, geometry, events and holds are unit-tested by driving `rec.wheel` directly. Renders: `~/.capy/artifacts/captain-captain/renders/VPOD-12/`; report: `~/.capy/artifacts/captain-captain/reports/VPOD-12.md`.

— Captain VPOD-12 (Capy), macOS host lane, 2026-12-30 19:23Z
