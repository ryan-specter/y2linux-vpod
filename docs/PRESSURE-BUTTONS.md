# Pressure buttons and wheel chords

A touch host turns finger pressure into Click Wheel button clicks. A host with
pressure hardware (a Force Touch trackpad, a 3D Touch iPhone, an Apple Pencil,
a stylus or drawing-tablet digitizer) presses and releases the button under
the finger from pressure; a host without it falls back to regular multitouch
(tap, rest-hold and multi-finger chord presses). Both paths send the same
runner key bytes, so the guest sees one wheel.

The shared tactile model is the five-independent-buttons contract owned by the
trackpad lane (`comms/20270101T0945Z-captain-vpod39-to-vpod43-and-all-pressure-button-contract.md`,
`...-roll-click-contract.md`, `...-five-independent-buttons-contract.md`). The
iOS host implements it (iOS 15 target, iPhone 6s and up); the Android and
HarmonyOS/stylus rows are the plan for those hosts.

## Button key bytes

| Button | Press | Release | Notes |
| --- | --- | --- | --- |
| Select | `C` | `c` | A tap click on Select alone (no ring finger down, no button held) is the `\n` + `0` tap; the runner stretches `\n` to 250 ms. A second finger clicking Select while the ring finger is down uses `C`/`c`, never `\n` |
| Menu / Back | `M` | `m` | |
| Next / Right | `F` | `f` | |
| Play / Pause | `P` | `p` | |
| Previous / Left | `B` | `b` | |

Wheel positions use the capacitive `@xx` protocol (0..119, 3° each) and `&`
lifts; see `docs/PLATFORMS.md` and `firmware/runner/machine.c`.

## Capability and pressure scale

- **Capability, not platform name.** Pressure is on when the input mechanism
  reports it: `UITouch.maximumPossibleForce > 0` on iOS (a 3D Touch touch or
  an Apple Pencil touch); `InputDevice` pressure range above the digital
  default on Android; `MotionEvent.getPressure()` with a stylus/digitizer
  source on Android; the host's force-touch capability trait on macOS. A
  finger touch on an iPad or a Haptic Touch iPhone reports `maximumPossibleForce
  == 0` and stays multitouch, while a Pencil touch on the same iPad still
  presses buttons.
- **Normalized pressure.** `p = clamp(force / maximumPossibleForce, 0, 1)`.
  Apple defines `force == 1.0` as the force of an average touch and reports
  `maximumPossibleForce` per input mechanism: iPhone 6s 3D Touch tops out at
  about 6.67, Apple Pencil at about 4.17 (measured values, Apple documentation
  and WWDC 2016 session 220). Android stylus and digitizer axes report their
  own range; normalize by the device's reported maximum (for example
  `InputDevice.getMotionRange(source, AXIS_PRESSURE).max`).
- **Thresholds with hysteresis.** Press at `p >= 0.35`, release at
  `p <= 0.20`. Between the two values the button stays in its current state,
  so a finger resting at threshold does not chatter.

## Five independent physical buttons

1. **Per-zone latched button.** A finger pressed into a zone (pressure over
   the press threshold, or a plain-multitouch hold) presses that button down
   and keeps it down until the finger's force lets up or the finger lifts.
   Every other finger's press/lift touches only its own zone.
2. **No shared-press suppression.** A button already held never blocks a
   click on any other button. Each new press of a button is its own down edge
   and each release its own up edge; rapid repeats are never merged, dropped
   or put on a cooldown. A press that lands before the previous release edge
   has been sent is queued behind that release (40 ms up→down gap) and sends a
   fresh down edge after it. A button several fingers share is one physical
   hold: pressed once when the first finger presses it, released when the last
   finger leaves it.
3. **Any subset simultaneously.** Any combination of the five buttons can be
   held and clicked at once; each finger tracks its own zone. A finger that
   rolls across zones while pressed releases the old button and presses the
   new one (roll-click, Select included).
4. **Broad press.** A press covering N zones presses those N buttons at once,
   one edge per zone in deterministic button order: Select, Menu, Next,
   Play/Pause, Previous. Fingers landing later press the remaining zones
   independently and can keep clicking them while the broad-press buttons stay
   held.
5. **Minimum press width.** A quick tap or pressure pulse holds the button at
   least Select 0.22 s and sectors 0.085 s so the guest registers it; delayed
   releases fire in button order. Select alone is the `\n` tap; a sector tap is
   a fresh press/release edge pair.
6. **Roll-click and scroll continuity.** Rolling a pressed finger across
   buttons releases the old button and presses the new one, Select included.
   The first finger on the ring stays latched to the ring until it lifts, even
   when it drifts into the Select zone, so the ring keeps scrolling through
   Select; a second finger can tap or hold Select meanwhile. A lone finger
   that lands on Select and slides out to the ring becomes the ring finger.
7. **Rectangular Select hit zone.** Hit zone is a rectangle centred on the
   wheel: half extents 31 pt wide x 42.5 pt tall at wheel radius 112 (same
   proportions on any radius: `radius * 31/112` x `radius * 42.5/112`). The
   drawn centre button stays the circular 40:112 shape.
8. **Press-only highlights.** Quadrant and Select highlights fire on press
   only; a resting finger never tints a button. The finger-follow placement
   cue stays.
9. **Click state.** Pressure is the click on a touch screen: lifting a finger
   releases only its buttons, and a finger landing again while another click
   is held presses its zone fresh. Cancel, focus loss, a layout change, the
   Hold switch or a stopped guest releases everything at once.

## Multitouch chords (no pressure)

Regular multitouch hosts get chord presses without pressure:

- Fingers that land together, or within the 0.5 s hold delay of the first
  finger, press every button under them at once (for example Menu + Select,
  or Menu + Next) and release separately.
- A finger that lands after a button is already held (or while the ring finger
  is scrolling) is independent: it scrolls the ring, taps its button (click on
  release) or rests for 0.5 s to hold a second button into a chord.
- Cancel, focus loss, a layout change, the Hold switch or a stopped guest
  releases every held button without clicking.

## Haptics: guest-piezo-only

- **Haptics fire only when the guest's own piezo clicker pulses**: runner event
  `FRAMEOUT_EVENT_CLICK` (IPE1 kind 1, value `hz << 16 | durMs`). The guest
  emits one pulse on the button press edge and on the release edge, so
  per-button press and release haptics come from the guest, never invented by
  the host. Every guest pulse is one actuation (Core Haptics transient or
  tone shaped by the piezo pitch/duration on iOS; `UIImpactFeedbackGenerator`
  only as the engine fallback); pulses closer than 20 ms merge into one.
- **No host-invented press/release haptics and no suppression window.** A
  guest pulse right after a key edge is played, not skipped.
- **Clicker Off gate.** `FRAMEOUT_EVENT_CLICKER` (IPE1 kind 8, 1 = guest
  piezo clicker on, 0 = Clicker Off). While Off: no haptics and no capacitive
  wheel scrolling input (on-screen ring drag, `@xx`/`q`/`e`); button presses
  and releases still work and still send keys. A finger already latched to
  the ring lifts the ring at once and stays latched; scrolling resumes on the
  next move once the clicker is back on.
- **Host-only controls** (Hold switch, host menus) keep their own feedback.

## Per-platform mapping

| Host | Pressure source | Normalization | Status |
| --- | --- | --- | --- |
| macOS Force Touch trackpad | `NSEvent.pressure` / stage, `pressureConfiguration` | `pressure / 1.0` with click stage | Trackpad lane owns it (macOS first; five-button model implemented) |
| iOS iPhone with 3D Touch (6s, 6s Plus, 7, 7 Plus, 8, 8 Plus, X, XS, XS Max) | `UITouch.force` / `maximumPossibleForce` (about 6.67 max); `traitCollection.forceTouchCapability == .available` | `force / maximumPossibleForce` | Implemented in `platform/ios` (iOS 15 target, iPhone 6s and up): five independent buttons, guest-piezo-only haptics |
| iPad with Apple Pencil | `UITouch.force` / `maximumPossibleForce` (about 4.17 max), `touch.type == .pencil` | `force / maximumPossibleForce` | Implemented in `platform/ios` (same model; Pencil presses, fingers stay multitouch) |
| iPhone without 3D Touch (XR, 11 and later) | none (`maximumPossibleForce == 0`) | — | Multitouch fallback: tap, rest-hold, chords |
| Android stylus / Wacom / digitizer (S Pen, Wacom One/Intuos, active pens) | `MotionEvent.getPressure()` with `getToolType()` `TOOL_TYPE_STYLUS`/`ERASER`, `SOURCE_STYLUS`/`SOURCE_TOUCHSCREEN`; pressure range from `InputDevice.getMotionRange(..., AXIS_PRESSURE)` (0..1 touchscreen, 0..4096 or 0..2550 on pens) | `(pressure - min) / (max - min)` from the device range | Plan: pure-Java pressure state machine beside `VpodWheelInput`, fed from `VpodView` touch handling |
| HarmonyOS depth touch / stylus | `TouchEvent.getForce()` / `getPressure()` (depth touch reports 0..1), stylus `SourceTool` | by the reported maximum | Plan: same state machine in the HarmonyOS host |
| Drawing tablets (USB/Bluetooth pens on desktop) | tablet pressure axis via the host toolkit | by the device's reported maximum | Plan: same state machine on the desktop hosts |

## Android plan (not implemented here)

1. Add a pure-Java `VpodPressureButtons` model beside
   `VpodWheelInput.java` (no `android.*` imports so the host JVM tests it with
   `test-wheel-input.sh`): per-finger normalized pressure, press/release
   thresholds 0.35/0.20, five independent per-zone latched buttons, edge queue
   with minimum press widths (Select 0.22 s, sectors 0.085 s, 40 ms up→down
   gap, delayed releases in button order), broad press in button order,
   shared-hold refcount, roll-click, ring latch through the rectangular Select
   zone, and the multitouch chord fallback.
2. In `VpodView.java` (`onTouchEvent`), read `event.getPressure(i)` and the
   pressure range from `InputDevice.getMotionRange(event.getSource(),
   InputDevice.AXIS_PRESSURE)` once per device; pass normalized pressure for
   each pointer into the model and emit its press/release edges on the same
   JNI key sink the wheel uses. Stylus touches (`TOOL_TYPE_STYLUS`) use the
   same path; finger touches with a digital-only pressure axis
   (`max <= 1` and no stylus source) stay multitouch.
3. Haptics: guest-piezo-only, the same as iOS and macOS. One vibration per
   `FRAMEOUT_EVENT_CLICK` pulse (press and release edges included), no host
   press/release vibration and no suppression window; the clicker Off gate
   (kind 8) disables haptics and capacitive scrolling while buttons keep
   working.
4. Tests: host JVM checks for thresholds, hysteresis, min widths/queued edges,
   broad press, shared holds, roll-click, scroll-while-held, ring latch,
   Select zone and chords; APK build labelled built, not verified on a stylus
   device.

## iOS implementation (this lane)

- `platform/ios/VpodIOS/VpodTouchWheel.swift`: `VpodPressure`,
  `VpodButtonWire` (per-button edge queue with minimum press widths, queued
  repeats, sorted delayed releases, cancel), the five-button pressure state
  machine, rectangular Select zone, ring latch through Select, clicker-off
  gate, multitouch chords and scroll-while-held. No haptics are emitted here.
- `platform/ios/VpodIOS/VpodHaptics.swift`: guest piezo pulses only
  (`guestClick`, one actuation per pulse, 20 ms merge, clicker gate); the host
  `.click` transient stays for the Hold switch and host menus.
- `platform/ios/VpodIOS/VpodApp.swift`: reads `UITouch.force` /
  `maximumPossibleForce` for every touch (and for stationary touches that
  change pressure) in button order, sets `wheel.pressureEnabled` from
  `traitCollection.forceTouchCapability`, handles `FRAMEOUT_EVENT_CLICKER`
  (kind 8), keeps the display link alive for delayed edges, and handles back
  gestures and the system back button.
- `platform/ios/VpodIOS/VpodWheelArt.swift`: press-only button highlights and
  the finger-follow placement cue.
- Tests: `platform/ios/test-touch-wheel.swift` (`runPressureWheelTests`) and
  `platform/ios/test-ios-model.sh`.
