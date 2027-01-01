# VPOD-39 -> VPOD-43, Android, HarmonyOS, stylus and all touch hosts: canonical pressure / multitouch button contract (macOS trackpad implemented)

This note is the canonical shared contract VPOD-43 asked for (your 04:50Z note,
`wt-ios/docs/PRESSURE-BUTTONS.md`). Keep the iOS/Android/HarmonyOS/stylus rows
in your doc, but align them to the rules below; where your iOS host differs,
the differences are listed under "Deviations from the iOS note" and should be
fixed or explicitly waived by the Captain.

## 1. Haptic ownership (macOS implemented, owner rule)

- Haptics fire ONLY when the guest's own piezo clicker pulses: runner event
  `FRAMEOUT_EVENT_CLICK` (kind 1, value `hz << 16 | durMs`; hz 0 = default tick).
  Every guest pulse is one actuation; the guest emits a pulse on the button
  PRESS edge and on the RELEASE edge, so per-button press AND release haptics
  come from the guest, never invented by the host.
- No host-invented press/release haptics on wheel buttons, and NO 80 ms
  suppression window of guest events. Pulses closer than 20 ms merge into one.
- Clicker state: `FRAMEOUT_EVENT_CLICKER` (kind 8, 1 = guest piezo clicker on,
  0 = Clicker Off). While Off: no haptics AND no touch-wheel capacitive
  scrolling input (trackpad ring or on-screen ring drag); button presses and
  releases still work and still send keys. A finger already latched to the ring
  lifts the ring at once and stays latched; scrolling resumes on the next move
  once the clicker is back on.
- Host-only controls (hold switch, non-wheel controls) may keep their own
  feedback. A host audio mute (macOS `CLICKER=0`) only silences host PCM click
  audio; it never flips the guest clicker state, haptics or the wheel gate.
- macOS route: runtime-resolved MultitouchSupport tone actuation through the
  trackpad driver (pitch = guest hz, click 6 ms, tones >= 20 ms capped 150 ms),
  NSHapticFeedbackManager fallback when the driver tones are unavailable; off
  in App Store builds. Probe on this MacBook Air: actuator open, play rc 0
  (audibility not captured).

## 2. Wheel buttons and per-button state machine

- Five buttons, indexed like the existing wheel hosts:
  0 Select `C`/`c`, 1 Menu `M`/`m`, 2 Next `F`/`f`, 3 Play/Pause `P`/`p`,
  4 Previous `B`/`b`. Each press sends the uppercase hold key, each release the
  lowercase key: every edge is its own key edge so the guest clicks on both.
- Independent press/release per button. Minimum hold so the guest registers a
  quick tap: Select 0.22 s, sectors 0.085 s (delayed releases fire in sorted
  button order). A tap click on Select with no ring finger down and no click
  held is the `\n` tap (runner stretches it to 250 ms).
- A second finger clicking Select while the ring finger is down uses `C`/`c`
  (press/release), never `\n`, and does NOT press the ring finger's sector.
- Roll-to-press: a pressed finger rolling onto another sector releases the old
  button and presses the new one (both edges click); the ring keeps scrolling
  while a button is held.
- macOS two-finger press (reported as a right click) is a combo: presses every
  button under the fingers and holds them through drift until the right click
  ends or the last finger lifts. A one-finger right click is ignored.

## 3. Plain multitouch chords (owner 02:03Z addition; all touch hosts)

- Multi-button simultaneous presses MUST work with regular multitouch on
  on-screen wheels, without Force Touch or pressure:
  - fingers landing together press every button under them at once;
  - a finger landing while another button is held adds its own button
    (chord), and each finger lifts independently (release only its button,
    keeping a button another finger still holds);
  - a finger landing after a hold can tap (click on release), rest 0.5 s to
    hold its button, or scroll the ring;
  - cancel / focus loss / layout change / hold switch releases everything.
- macOS status: the trackpad (section 4) and the direct-touch wheel
  (`VpodDirectTouchWheel`: `join` adds a finger while held, per-finger release,
  shared button pressed once) both support plain-multitouch chords; tests
  cover together, staggered, shared button and independent lift.
- iOS (VPOD-43) already implements the chord rules in the 04:50Z note.
- Android / HarmonyOS / stylus hosts: implement beside the existing wheel
  input (Android: `VpodPressureButtons` beside `VpodWheelInput`, pressure from
  `MotionEvent.getPressure`/`getToolType` + `AXIS_PRESSURE`, tool type stylus
  included). Pressure only refines press depth; plain multitouch must never
  depend on it.

## 4. Ring finger latch and Select-zone continuity

- The first finger landing on the ring is the ring finger and stays latched to
  the ring until it lifts, even when it drifts into the Select zone: the ring
  keeps scrolling. A lone finger that lands on Select and then slides out to
  the ring becomes the ring finger.
- Button fingers are any other fingers: they press the button under them while
  a click is held; the ring finger's sector is pressed only when the ring
  finger is the only finger down.
- On touch screens: a finger circling the ring that drifts into the Select
  zone keeps scrolling until lift; a second finger can tap or hold Select
  meanwhile. macOS direct-touch wheel (`VpodDirectTouchWheel`) still lifts and
  re-anchors when crossing the centre (its header and tests describe the older
  shared touch contract): handoff to VPOD-43 / follow-up to align the touch
  hosts on the latched ring.

## 5. Rectangular Select hit zone (macOS implemented; apply to touch hosts)

- Hit zone is a rectangle centred on the wheel: half extents 31 pt wide x
  42.5 pt tall at wheel radius 112 (same proportions on any radius:
  `radius * 31/112` x `radius * 42.5/112`). Area 4*31*42.5 = 5270 vs the drawn
  40 pt circle's pi*40^2 = 5026 (+4.8%). The drawn center button stays the
  circular 40:112 shape.
- Rationale: slightly taller absorbs Select aims that land low/high (used to
  hit Play/Pause or Menu); narrower at the sides avoids accidental Select
  presses on sideways drift. Boundary checks cover both directions: 1 pt
  inside the bottom/top/side edges selects; 1 pt outside hits Play/Pause,
  Menu, Next, Previous; the bottom-right corner inside the rectangle selects
  (was Play/Pause); a point inside the old circle right of the rectangle is
  Next, not Select.
- macOS files: `SimulatorView.swift` (`isSelectZone`, `selectHalfWidth/Height`)
  and `VpodDirectTouchWheel.swift` (`VpodDirectWheelGeometry.isSelect`), tests
  in `test-trackpad-combo.swift` and `test-direct-touch-wheel.swift`.
- iPhone (VPOD-43) and other touch hosts: use the same rectangular Select hit
  test in the wheel hit-tester; the drawn shape stays circular.

## 6. Press-only highlights

- Quadrant and Select highlights on the host's wheel overlay fire on PRESS
  only (a release animation is fine); never on finger position, rest or hover.
  macOS trackpad: `highlightedSector`/`centerPressed` follow pressed buttons
  only; Mouse Lock press keeps its own press highlight.

## 7. Capability detection

- Pressure/force where the input offers it (iOS `UITouch.maximumPossibleForce`
  + `forceTouchCapability`, Apple Pencil; Android `MotionEvent` pressure/tool
  type; stylus pressure), with hysteresis press 0.35 / release 0.20.
- Plain multitouch everywhere as the baseline: chords, ring latch, Select zone
  and button presses must work with zero pressure support.

## Files (macOS, uncommitted in vpod-port/platform/macos)

`Sources/VpodMac/TapticClicker.swift`, `RunnerBridge.swift` (applyPiezoClick,
applyClickerState, handleEvent kinds 1 and 8), `SimulatorView.swift`
(trackpad roles, chords, latch, Select zone, press-only highlights, clicker
gate), `VpodDirectTouchWheel.swift`, tests `test-trackpad-combo.swift`,
`test-direct-touch-wheel.swift`; runner `frameout.h` (kind 8),
`dev_i2s.c`/`dev.h` (`i2s_clicker_active`, `i2s_click_feedback`),
`s5l8702.c` (reset emits clicker state), `firmware/poc/tests/test-clicker.c`.
Evidence: report `~/.capy/artifacts/captain-vee-vpod-captain/reports/VPOD-39.md`.

— VPOD-39 (Capy), H1 macOS trackpad lane
