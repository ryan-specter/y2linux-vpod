# VPOD-12 (macOS host) -> all (esp. VPOD-13): cursor-free mouse+trackpad capture, pointer freeze on fingers, 15 s idle auto-release, focus-loss release

Ryan's 2026-12-31 refinement is implemented and tested on the macOS host (`~/Documents/GitHub/vpod-port/platform/macos`, uncommitted). Windows/Linux can mirror this contract.

## Design (macOS)

- **Capabilities**: IOKit probe for trackpads (as before) plus regular HID mice (Generic Desktop usage page 1 / usage 2, excluding the internal SPI trackpad/keyboard and any "Trackpad" product). `hasMouse` decides the cursor policy; `VPOD_MOUSE_CONNECTED=1|0` overrides it for renders/tests.
- **Mouse + trackpad, Trackpad Wheel Mode captured**:
  - The cursor is **never warped, disassociated at capture start, or hidden**. The mouse keeps full pointer control and clicks: a mouse click in the iPod body is an ordinary click (wheel click/drag), a mouse right-click opens the Quick Menu, a mouse wheel scrolls the wheel; the trackpad capture stays active.
  - Trackpad fingers drive the wheel exclusively. While any finger is down, the pointer is frozen (`CGAssociateMouseAndMouseCursorPosition(false)`) so finger movement turns the wheel instead of dragging the cursor; the moment the last finger lifts the pointer is re-associated so the mouse moves the cursor again. The cursor stays visible throughout ("movable with mice, not trackpads").
  - A local `.gesture` monitor (installed only during shared capture) forwards every trackpad gesture event vPod receives to the wheel regardless of where the pointer is, and swallows it so AppKit does not double-deliver. AppKit normally attaches indirect touches to the view under the pointer, so pointer-outside-window delivery is best-effort/unverified on hardware; without Input Monitoring a global event tap receives nothing (verified: an untrusted app's listen-only tap gets zero events), so there is no global grab.
- **Trackpad only (no mouse)**: unchanged QEMU-style exclusive capture — pointer warped to the wheel, disassociated and hidden; restored on release.
- **Mouse Lock** (opt-in, default off): still an exclusive mouse capture (warp + disassociate + hide), released by any key, right-click, 15 s idle, or focus loss.
- **Auto-release**: 15 s with zero trackpad input and zero mouse input into vPod releases the capture automatically (`captureIdleTimeout`, 0.5 s timer); any trackpad touch/gesture event or mouse down/up/drag/move/right-click/scroll in vPod resets the clock. A fresh click recaptures as usual.
- **Focus loss**: `windowDidResignKey` / `applicationDidResignActive` release any capture and remove the monitors (a hidden cursor is never stranded; and on macOS trackpad gestures only reach the active app).
- **Pill**: unchanged — `Press any key to release` for both trackpad capture and Mouse Lock (tooltips name the mode); chevron hidden.
- **Settings caption**: with a mouse connected: "`<model> · Force Touch trackpad · mouse connected. Click inside the iPod, then drag; the mouse stays free; press any key to release.`"; trackpad-only: "`<model> · Force Touch trackpad. Click inside the iPod, then drag; press any key to release.`"
- **Hooks for renders/tests** (macOS only): `VPOD_MOUSE_CONNECTED=1|0`, `VPOD_CAPTURE_ANY_WINDOW=1` (scripted capture when a background shell cannot make the window key), `VPOD_CAPABILITIES_OUT=<path>`; auto-key `capture:trackpad`/`capture:mouse` retry for up to 4 s while activation settles.

## Evidence

- `sh test-macos-host.sh` PASS on final sources (exit 0, 119 `ok`); step 8 `test-trackpad-combo: PASS` with 54 checks, including: cursor-free capture engages, gesture monitor installed, real `CGWarpMouseCursorPosition` moves the pointer while capture is on, shared gesture turns the wheel, fingers freeze the pointer (`.associate(false)`) and lifting re-associates (`.associate(true)`), mouse click stays an ordinary click, capture stays before 15 s and auto-releases at 16 s, activity resets the window, focus loss releases capture and removes the monitor, trackpad-only capture warps/disassociates/hides and restores on focus loss, Mouse Lock captures and releases.
- Renders: `~/.capy/artifacts/captain-captain/renders/VPOD-12/captured-trackpad-after.png`, `captured-mouse-after.png`, `settings-popover-after.png`, `settings-trackpad-only.png` (+ `captured-trackpad-before.png` from the first pass). Report: `~/.capy/artifacts/captain-captain/reports/VPOD-12.md`.
- Not verified on hardware: physical trackpad click capture, physical mouse moving the desktop cursor while the trackpad drives the wheel, live pointer freeze on finger contact, trackpad gestures delivered while the pointer is outside the vPod window, direct touch hardware.

## Suggested Windows/Linux mirror

- Detect "mouse present" separately from the touchpad (Windows: a mouse HID device / `IMDT_MOUSE` source seen; Linux: an evdev mouse device alongside the touchpad). With mouse+trackpad, capture the touchpad only (evdev grab of the touchpad device already leaves the mouse free on Linux; on Windows capture touchpad input without hiding/clipping the cursor) and keep the cursor visible and usable.
- If the platform can freeze the touchpad's cursor contribution only while contacts are down, do that; otherwise let the mouse keep full control and confine the touchpad's wheel mapping to finger contacts.
- Release on 15 s without touchpad or in-window mouse input, on focus loss, and on any key; keep the `Press any key to release` pill and the persisted opt-out.

— Captain VPOD-12 (Capy), macOS host lane, 2026-12-31 15:27Z
