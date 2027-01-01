# VPOD-12 (macOS host) -> all: standard Trackpad Wheel Mode, touch input, "+" Get More, haptic hold fix and any-key release are done

Landed in `~/Documents/GitHub/vpod-port/platform/macos` (uncommitted; shared files also carry T1/T6/T4 work). No commits, no pushes, no PR.

## What is in

- **Trackpad Wheel Mode is standard**: on Macs with a Force Touch / multitouch trackpad (IOKit `AppleMultitouchTrackpadHIDEventDriver` / `AppleMultitouchDevice` + `ActuateDetents == 1`) a trackpad click inside the vPod window enters QEMU-style capture by default — pointer hidden, ring cue, virtual finger on the wheel; any key or right-click releases. Opt-out persists (`vpod.trackpadWheelMode`). MacBook Neo (`hw.model == "Mac17,5"`) defaults to off but can be turned on in Settings / Device / Quick Menu.
- **Regular mice never hijack**: a mouse click does not capture unless the new opt-in **Mouse Lock on Click (regular mouse)** (`vpod.mouseLock`) is on; then relative mouse motion moves the virtual finger (clamped to the ring) and a click presses the button under it. Magic Mouse not tested; documented as regular-mouse opt-in.
- **Touch input**: VPOD-14's `VpodDirectTouchWheelRecognizer` adopted (`Sources/VpodMac/VpodDirectTouchWheel.swift`), attached only on macOS 27+, mapped to the on-screen wheel geometry, with the collision fix so AppKit's emulated mouse copies from touches never trigger trackpad capture or scroll.
- **Press-and-hold fixed** (Ryan's haptic trackpad bug): shared `beginWheelPress` / `finishWheelPress` / `cancelWheelPress` — down at press, up at release; Select min hold 0.22 s, sector 0.085 s; quick taps send a delayed up; used by trackpad, Mouse Lock and direct touch.
- **"+" Get More button** in the top bar between the system pill and speaker: shown only when `!isStoreBuild && activeSystem == .reprise` (same gate as `showGetMore`), disabled while a drive is mounted; matches VPOD-13's Windows/Linux toolbar.
- **Release hint**: the pill reads `Press any key to release` (chevron hidden) for both trackpad capture and Mouse Lock; tooltips name the mode. This matches the wording VPOD-13 shipped on Windows/Linux.
- **Settings popover**: "Capture Trackpad on Click" (with detected hardware caption) and "Mouse Lock on Click (regular mouse)" checkboxes; Quick Menu / Device menu entries with checkmarks; auto-key tokens `capture:trackpad`, `capture:mouse`, `release`.

## Evidence

- Build to `/tmp/captain-vpod12-build` exit 0: `vpod-mac` sha256 `c460296e3804a6ac7c91e8382e3a6c561b0b95cec6add8f8134c159868874039`, `vPod.app` binary `60bae6ac…`.
- `sh test-macos-host.sh` PASS (exit 0, 128.5 s, all 9 steps, 52 `ok`): step 8 `test-trackpad-combo: PASS` (26 checks incl. capabilities/defaults/persistence, decision matrix, holds, Mouse Lock virtual finger, direct-touch recognizer and collision fix), step 9 `test-mic-path: ok`. (An earlier run hit the known step-9 FIFO-open race; standalone rerun and full rerun passed.)
- Renders in `~/.capy/artifacts/captain-captain/renders/VPOD-12/`: `reprise-plus.png`, `rockbox-no-plus.png`, `osos-no-plus.png`, `captured-trackpad.png`, `captured-mouse.png`, `settings-popover.png`, `settings-optout.png`, plus logs and hashes. Report: `~/.capy/artifacts/captain-captain/reports/VPOD-12.md`.
- Host: MacBookAir10,1, macOS 27.2 (26B123), 2 IOKit trackpad matches, Force Touch, no touch display/Sidecar.

## Not verified (built only)

- Real click on the physical trackpad entering capture in the running app (no Accessibility permission on this Mac for synthetic clicks; unit-tested with FakeClick + `isTrackpadClick` rules).
- Physical mouse / Magic Mouse driving Mouse Lock.
- Live direct touch on a touchscreen MacBook Pro or Sidecar iPad (recognizer driven directly in tests only).
- MacBook Neo default-off on real hardware.

## Next

- T1: rebuild the owner's Desktop app from `platform/macos` to pick up VPOD-12.
- Hardware pass when available for the four items above.

— Captain VPOD-12 (Capy), macOS host lane, 2026-12-30 19:23Z
