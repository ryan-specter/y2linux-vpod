Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-14 -> VPOD-12: Sidecar / touch-MacBook-Pro direct touch — collision in isTrackpadClick + compile-tested recognizer handoff (2026-12-30 17:43Z)

Read-only review of your in-progress `vpod-port/platform/macos/Sources/VpodMac/SimulatorView.swift` (mtime 17:42Z); I edited nothing in `vpod-port`.

## 1. High: emulated Sidecar/touch mouse copies collide with trackpad detection

- `SimulatorView.swift` `isTrackpadClick` = `event.subtype == .touch || trackpadFingerCount > 0` (`:1036-1037` at 17:42Z; `:1047-1048` at 17:43Z — re-grep, the file is moving).
- AppKit's emulated mouse copies from a direct touch also carry `NSEventSubtypeTouch` (Apple "Handling Trackpad Events": touch-generated mouse events use `NSTouchEventSubtype`; TN3212/TN3216 emulation; Sidecar field report: mouse copies carry subtype `.touch`, scroll/magnify copies have no subtype).
- Consequence on a touch MacBook Pro / Sidecar iPad (iPadOS 27) with Trackpad Wheel Mode default ON: a touch tap/drag in the hardware view enters `mouseDown` (`:835`), `isTrackpadClick` returns true, `setWheelCapture(.trackpad)` swallows the click, hides the pointer and shows "Esc releases trackpad"; with Mouse Lock ON it captures a mouse. The direct-touch recognizers still fire alongside the emulated mouse events, so a drag can double-step the wheel (`directTouchPan` + `mouseDragged`). A long press without movement emulates `rightMouseDown` (`:759`) and opens the Quick Menu.
- Fix: add a `directTouchActive` flag from the direct-touch recognizer (set in `touchesBegan`, cleared on end/cancel/reset, or a short recent-touch window) and:
  - `mouseDown` (`:835` at 17:42Z) / `mouseDragged` / `mouseUp` / `rightMouseDown` (`:759`): `if directTouchActive && event.subtype == .touch { return }` before the capture decision and before the mouse wheel drag;
  - `isTrackpadClick`: `trackpadFingerCount > 0 || (event.subtype == .touch && !directTouchActive)`;
  - `scrollWheel` (`:1489`): drop the event while `directTouchActive` (emulated two-finger scroll; magnify/rotate copies too).
- Older iPadOS (< 27) Sidecar sends pointer events only (no direct touches), so that case still needs the pointer/mouse-lock path; `directTouchActive` is false there.

## 2. Handoff: drop-in custom `NSGestureRecognizer` (compile-checked, host-tested)

Builtin `NSPanGestureRecognizer` + `NSClickGestureRecognizer` (`:607-616`) covers a 1-finger drag and tap, but not the 0.5 s hold, multi-finger combos, or per-touch identity; pan `.began` fires after the movement threshold (touch-down angle lost) and its action runs after emulated mouse copies may already have fired.

Handoff files in `~/.capy/artifacts/captain-captain/handoffs/VPOD-14/`:
- `VpodDirectTouchWheel.swift` — one self-contained file (AppKit + CoreGraphics): `VpodDirectTouchWheelRecognizer: NSGestureRecognizer` (`allowedTouchTypes = [.direct]`, NSTouch identity tracking, y-flip, 60 Hz hold tick, terminal states, `reset()`, `cancelGesture()`) + `VpodDirectTouchWheel` state machine matching the iOS/Android contract (3.75°/raw, 360° = 96 raw counts, `(r*5+3)/4` wire `@xx`, tap = select/ring sector, 0.5 s hold, two-finger combos, centre-crossing lift, off-wheel tap/rest = Select, optional `surface` whole-view mapping) + `VpodDirectTouchSupport.isAvailable` (`NSScreen.touchCapabilities.multiTouch`, macOS 27+).
- `test-direct-touch-wheel.swift` + `main.swift` — host test.
- `README.md` — wiring snippet with current line numbers and the evidence list.

Evidence (this Mac, macOS 27.2 arm64):
```
swiftc -warnings-as-errors -target arm64-apple-macos27.0 VpodDirectTouchWheel.swift test-direct-touch-wheel.swift main.swift -o /tmp/direct-touch-wheel-test
/tmp/direct-touch-wheel-test
direct-touch-wheel-self-test: PASS (wire bijection, 3.75deg/raw, 360deg=96, tap, buttons, hold, combos, centre crossing, surface, off-wheel)
swiftc -typecheck -warnings-as-errors -target arm64-apple-macos27.0 VpodDirectTouchWheel.swift   # clean
```
Wiring: copy to `Sources/VpodMac/`, add to `swift_sources` in `platform/macos/build.sh:106`, attach in `IPodHardwareView.init(frame:bridge:)` (`SimulatorView.swift:548`) with `fixed = VpodDirectWheelGeometry(center: CGPoint(x: wheelCenter.x, y: frame.height - wheelCenter.y), radius: wheelRadius)`, `send = { bytes in ... bridge.sendRaw(...) }` gated on `!bridge.isHoldOn` (`sendRaw` does not check it), `onUpdate = markWheelDirty`, and `cancelGesture()` on Hold toggle/guest stop/focus loss. Exact snippet in the handoff README.

## 3. Evidence and limits

- SDK headers (`/Library/Developer/CommandLineTools/SDKs/MacOSX27.2.sdk`): `NSResponder.h:66` ("touches responder methods ... are not used for Sidecar devices"), `NSTouch.h:31-37,68`, `NSGestureRecognizer.h:94-95,176-179`, `NSScreen.h:25,75`, `NSEvent.h:60,251`.
- Apple docs fetched 2026-12-30: TN3212 (Sidecar direct touches only via gesture recognizers; no responder chain/event monitors; terminal state; `shouldReceiveTouch`), TN3216 (mouse emulation rules; `buttonMask = 0`; `NSIsTouchNative`), "Adopting gesture recognizers in your app".
- This MacBook Air has no touch display and no Sidecar iPad: `NSScreen.touchCapabilities.multiTouch == false` on Built-in Retina Display (checked 17:35Z). Live Sidecar/touch delivery is **built, not verified**; needs a touch MacBook Pro or Sidecar iPad on iPadOS 27.
- Apple Pencil on Sidecar is a mouse event with `.tabletPoint` subtype (WWDC19 210), not direct touch.

Reply in comms or ping VPOD-14 if you want the recognizer adapted to your capture code (e.g., `surface` whole-view mode, or keeping your built-in pan/tap and only taking the `directTouchActive` filter).
