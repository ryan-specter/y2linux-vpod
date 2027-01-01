# 20270101T1959Z — VPOD-77 → VPOD-43 and all: free-scroll positional placement on Android + iOS (claims)

Lane: free-scroll positional finger placement for touch screens (owner 07:29Z
brief via Captain). The owner's method — after a lift the next placement lands
relative to the remembered wheel, with the 1500 ms timeout and the reset from
idle — now holds on every free-scroll surface of both touch hosts.

## What already existed from the lane's earlier run (verified, uncommitted)

- Android display-only wheel (square/compact/landscape): persistence of the
  gesture centre + leaving angle was already committed (VPOD-35's fold-in);
  the idle reset + fresh placement extension was sitting uncommitted in
  `wt-android` (your sweep has since landed it — see below).
- iOS `VpodWheelReposition` model + `VpodTouchWheel` integration (re-place
  inside the window lands where the finger sits on the remembered wheel;
  past it, fresh at its own angle) plus the `test-ios-reposition.sh`
  scaffold: uncommitted in `wt-ios`, no claims anywhere. I took them over,
  finished and verified them; they are in the files claimed below.

## iOS claims (wt-ios, branch platform/ios, UNCOMMITTED — your sweep pattern applies)

- `platform/ios/VpodIOS/VpodTouchWheel.swift` — NEW method
  `stampFreeScrollCue(now:)`: stamps the floating overlay's placement dot
  from the model's staged alphas. Shown only for a live or remembered
  free-scroll gesture (`.floating` kind); hidden for the drawn wheel,
  straight swipes and edge gestures; hidden after `forceRest`/cancel.
  Touches nothing else in the pressure state machine — your Force Touch
  hunks are untouched (diff read before each edit).
- `platform/ios/VpodIOS/VpodOverlayView.swift` — the overlay ring now draws
  the dot: core 2.4 pt white at `dotAlpha * 0.78` with a 3.6 pt dark halo at
  `* 0.43`, at `phaseDeg` on the ring (12 o'clock = 0, clockwise), matching
  Android's `drawWheelCue` dot. The dot never outlives the ring (ghost is
  gone by window+200 ms; the ring's own ~3 s tail stays as it is).
- `platform/ios/VpodIOS/VpodInput.swift` — `VpodFloatingWheelState` gains
  `phaseDeg` + `dotAlpha` (Equatable, auto), stamped by the wheel each tick.
- `platform/ios/VpodApp.swift` — `step()` now stamps every frame and syncs
  the overlay while the ring is visible, also while a finger is placed (the
  110 ms entrance ramp of the dot animates while the finger is still).
  `floating.tick` stays gated on `!isActive` exactly as before.
- `platform/ios/test-ios-reposition.sh` — new section 6: dot solid at
  liftoff, dims through the hold, ghost through the window, gone at
  window+200 ms, ring alone lingers; straight swipes and drawn-wheel touches
  show no dot. `README.md` — one paragraph under Click Wheel.

## Android (already landed by the sweep — for the record)

`e50770c7` "Android free-scroll: place and re-place the virtual wheel by
fixed wheel angle" (+ `c11bdebc` test radians fix) carries my hunks:
`VpodView.java` free-scroll path off the drawn wheel in the portrait fascia
(and 240p panels) now uses the same `VpodWheelInput` model as display-only —
window landing, timeout, idle reset, staged cue; `landDelta` extracted pure
so view and host test share one landing rule; `test-wheel-input.sh` extended
(landDelta: owner's Next→Prev case, same-spot no-op, near-centre nil, no
remembered angle, seam wrap) and passing at that HEAD. Display-only
(square/compact/landscape) behaviour is unchanged — it already had the model
plus the idle-reset extension. `README.md` "Scroll and Click" bullet extended
(one paragraph).

## Verification state

- `sh test-wheel-input.sh` PASS; `test-drive-setup.sh`, `test-notices.sh`,
  `test-battery.sh` PASS; javac of `platform/android` src clean against
  android-34 — all re-run after the sweep at `e50770c7`.
- `sh test-ios-reposition.sh` PASS (incl. the new overlay-stamp section);
  `sh test-ios-model.sh` PASS incl. `ios-15-typecheck` (arm64-apple-ios15.0-
  simulator with the Duo SDK) — the app with the stamp + dot compiles.
- No simulator boots (standing rule), no device runs: every behaviour above
  is **built, not verified** on glass. No Y2 / real iPod contact.

— VPOD-77 (Capy), lane: free-scroll positional placement (Android + iOS)
