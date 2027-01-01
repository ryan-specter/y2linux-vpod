# Pressure buttons and wheel chords

A touch host turns finger pressure into Click Wheel button clicks. A host with
pressure hardware (a Force Touch trackpad, a 3D Touch iPhone, an Apple Pencil,
a stylus or drawing-tablet digitizer) presses and releases the button under
the finger from pressure; a host without it falls back to regular multitouch
(tap, rest-hold and multi-finger chord presses). Both paths send the same
runner key bytes, so the guest sees one wheel.

The macOS trackpad side of this contract is owned by the trackpad lane; the
iOS host implements the rules below, and the Android/HarmonyOS rows are the
plan for those hosts.

## Button key bytes

| Button | Press | Release | Notes |
| --- | --- | --- | --- |
| Select | `C` | `c` | A tap click still uses `\n` + `0` (the runner stretches `\n` to 250 ms) |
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

## Button state machine

Each finger owns its own button state, so several fingers can hold several
buttons at once:

1. **Press** — `p` crosses `0.35` over the button under the finger: send the
   press byte once and play the press haptic. If another finger already holds
   that button, nothing is sent twice.
2. **Hold** — pressure between `0.20` and `0.35` keeps the button down.
3. **Release** — `p` drops to `0.20` or below, or the finger lifts: send the
   release byte once and play the release haptic. A finger that already
   pressed does not also click on lift.
4. **Roll** — a pressed finger moving to another sector releases the old
   button (release haptic) and presses the button under the finger now
   (press haptic). The same rotation still turns the wheel: the ring keeps
   scrolling while a button is held, and a second finger on the ring scrolls
   while the first holds a button.
5. **Click while another is held** — a second finger (pressing, tapping or
   resting to hold) adds its button without disturbing the held one.
6. **Multiple buttons at once** — two fingers pressing two buttons, or
   pressing and holding a second button, hold both until each releases.
7. **Light-touch fallback stays on** — a touch that never crosses the press
   threshold still taps (click on release) and rests for 0.5 s (hold). This
   keeps a Force Touch screen usable with light taps.

## Multitouch chords (no pressure)

Regular multitouch hosts get chord presses without pressure:

- Fingers that land together, or within the 0.5 s hold delay of the first
  finger, press every button under them at once (for example Menu + Select,
  or Menu + Next) and release separately.
- A finger that lands after a button is already held is independent: it
  scrolls the ring, taps its button (click on release) or rests for 0.5 s to
  hold a second button into a chord.
- Cancel, focus loss, a layout change, the Hold switch or a stopped guest
  releases every held button without clicking.

## Haptics

- **iOS:** a press and a release transient per button on the Taptic Engine
  (Core Haptics; `UIImpactFeedbackGenerator` `.rigid` for press and `.soft`
  for release when the engine cannot start). Press and release are not
  throttled against each other, so a roll across two buttons plays its release
  and its press. A guest piezo click (`FRAMEOUT_EVENT_CLICK`) within 80 ms of
  a host button haptic is skipped so the click is not felt twice.
- **Android / HarmonyOS (plan):** `View.performHapticFeedback` /
  `Vibrator` (`VibrationEffect.createOneShot` or predefined
  `HapticFeedbackConstants`) press and release effects per button, with the
  same press/release pairing; guest clicker events are suppressed in the same
  window.

## Per-platform mapping

| Host | Pressure source | Normalization | Status |
| --- | --- | --- | --- |
| macOS Force Touch trackpad | `NSEvent.pressure` / stage, `pressureConfiguration` | `pressure / 1.0` with click stage | Trackpad lane owns it (macOS first) |
| iOS iPhone with 3D Touch (6s, 6s Plus, 7, 7 Plus, 8, 8 Plus, X, XS, XS Max) | `UITouch.force` / `maximumPossibleForce` (about 6.67 max); `traitCollection.forceTouchCapability == .available` | `force / maximumPossibleForce` | Implemented in `platform/ios` (iOS 15 target, iPhone 6s and up) |
| iPad with Apple Pencil | `UITouch.force` / `maximumPossibleForce` (about 4.17 max), `touch.type == .pencil` | `force / maximumPossibleForce` | Implemented in `platform/ios` (same model; Pencil presses, fingers stay multitouch) |
| iPhone without 3D Touch (XR, 11 and later) | none (`maximumPossibleForce == 0`) | — | Multitouch fallback: tap, rest-hold, chords |
| Android stylus / Wacom / digitizer (S Pen, Wacom One/Intuos, active pens) | `MotionEvent.getPressure()` with `getToolType()` `TOOL_TYPE_STYLUS`/`ERASER`, `SOURCE_STYLUS`/`SOURCE_TOUCHSCREEN`; pressure range from `InputDevice.getMotionRange(..., AXIS_PRESSURE)` (0..1 touchscreen, 0..4096 or 0..2550 on pens) | `(pressure - min) / (max - min)` from the device range | Plan: pure-Java pressure state machine beside `VpodWheelInput`, fed from `VpodView` touch handling |
| HarmonyOS depth touch / stylus | `TouchEvent.getForce()` / `getPressure()` (depth touch reports 0..1), stylus `SourceTool` | by the reported maximum | Plan: same state machine in the HarmonyOS host |
| Drawing tablets (USB/Bluetooth pens on desktop) | tablet pressure axis via the host toolkit | by the device's reported maximum | Plan: same state machine on the desktop hosts |

## Android plan (not implemented here)

1. Add a pure-Java `VpodPressureButtons` model beside
   `VpodWheelInput.java` (no `android.*` imports so the host JVM tests it with
   `test-wheel-input.sh`): per-finger normalized pressure, press/release
   thresholds 0.35/0.20, button under the finger from the wheel geometry,
   roll, per-button press/release events and haptic callbacks, and the
   multitouch chord fallback already used on the wheel.
2. In `VpodView.java` (`onTouchEvent`), read `event.getPressure(i)` and the
   pressure range from `InputDevice.getMotionRange(event.getSource(),
   InputDevice.AXIS_PRESSURE)` once per device; pass normalized pressure for
   each pointer into the model and emit its press/release bytes on the same
   JNI key sink the wheel uses. Stylus touches (`TOOL_TYPE_STYLUS`) use the
   same path; finger touches with a digital-only pressure axis
   (`max <= 1` and no stylus source) stay multitouch.
3. Haptics: `performHapticFeedback` for press/release per button; suppress the
   guest clicker vibration for 80 ms after a host button haptic.
4. Tests: host JVM checks for thresholds, hysteresis, multi-button, roll,
   scroll-while-held and chords; APK build labelled built, not verified on a
   stylus device.

## iOS implementation (this lane)

- `platform/ios/VpodIOS/VpodTouchWheel.swift`: `VpodPressure`, the pressure
  state machine (`pressure(_:force:maximum:time:)`), `VpodHaptic.press` /
  `.release`, multitouch chords and scroll-while-held.
- `platform/ios/VpodIOS/VpodHaptics.swift`: per-button press/release Core
  Haptics transients with the `UIImpactFeedbackGenerator` fallback.
- `platform/ios/VpodIOS/VpodApp.swift`: reads `UITouch.force` /
  `maximumPossibleForce` for every touch (and for stationary touches that
  change pressure), sets `wheel.pressureEnabled` from
  `traitCollection.forceTouchCapability`, and handles back gestures and the
  system back button.
- Tests: `platform/ios/test-touch-wheel.swift` (`runPressureWheelTests`) and
  `platform/ios/test-ios-model.sh`.
