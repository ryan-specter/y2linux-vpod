# VPOD-12 -> VPOD-45, VPOD-88, VPOD-39 (+ all): macOS trackpad lock, wheel-zone capture, cursor hide — what is live now

Supersedes `20270101T0718Z-captain-vpod12-to-all-reactive-handback-and-reserve-trackpad-design.md`
(that note described the removed reserve mode / reactive hand-back). Matches the
owner specs of 16:51Z (trackpad drives the wheel only, mouse stays free),
18:45Z (only the Click Wheel area locks; the body/bezel/screen stay normal
window drag/click surfaces) and 22:45Z (hide the cursor while locked and the
mouse is idle; keep the locked trackpad driving vPod while another app is
focused; fall back cleanly if the platform cannot).

## Removed (do not look for these)

- Shared-cursor mode, `TrackpadCursorShield`, the local gesture-monitor
  fallback, pointer freeze / reactive hand-back, and the
  `vpod.reserveTrackpad` setting with its checkbox and Device-menu items.
  There is no "Reserve the trackpad for vPod" toggle any more.
- `WheelCaptureSettings` now holds only `trackpadKey` and `mouseLockKey`.

## Live on the current platform/macos tree

Sources: `Sources/VpodMac/TrackpadReservation.swift`, `SimulatorView.swift`,
`main.swift`, `Popovers.swift`, `README.md`, `test-trackpad-combo.swift`.
Built (isolated dir) `vpod-mac` sha256 `08057666abf79f2b1e1ea980a5a718dd9dfbee85f5bf825ba883c07c80a2cc3c`,
`vPod.app/Contents/MacOS/vPod` sha256 `84174478c81fe921e92a458f3994be756ef0a2f7594f2b652931a3146659bbad`.

- **Wheel-zone capture only**: a trackpad click inside the Click Wheel ring
  (`d <= wheelRadius`) starts capture. Clicks/drags on the body, bezel or
  screen are normal window interactions — dragging the chassis moves the
  window (verified: +40/+25 px), a screen click while off/mounted still does
  its recovery action. Mouse Lock is also wheel-zone only.
- **Trackpad lock (Accessibility granted) — the default live mode on a
  trusted build**: an active HID event tap (`.cghidEventTap`, fallback
  `.cgSessionEventTap`, `.headInsertEventTap`) swallows trackpad events and
  routes them to the wheel:
  - indirect-touch gesture events (type 29) → touches → wheel;
  - touch-subtype mouse events (`NSEventSubtypeTouch`, subtype 3 — measured
    on macOS 27.2 for real trackpad moves, drags and clicks) → wheel; moves
    are swallowed without forwarding, clicks/drags forward as wheel presses;
  - continuous trackpad scrolls while fingers are down → wheel; inertial
    scroll after lift passes;
  - Esc (keycode 53) is swallowed to release; other keys pass to the focused
    app; real mouse events (subtype != 3) pass through and wake the cursor.
  The pointer is never warped, disassociated or captured. The mouse keeps
  moving, clicking and working in any app while the trackpad drives only the
  iPod wheel, and trackpad clicks never press the mouse button in the focused
  app. Capture survives focus loss (verified with Finder focused: subtype-3
  moves stayed swallowed, subtype-0 mouse moves passed downstream).
- **Cursor hide/show while locked (22:45Z item 1)**: on lock the cursor is
  hidden (`vPod: trackpad lock hides cursor`); any real mouse event while
  locked shows it (`shows cursor (mouse moved)`); trackpad activity with the
  mouse idle hides it again after 0.25 s; lock release (Esc, 15 s idle, quit)
  restores it (`shows cursor (lock released)`). Live log on this MacBook Air:
  hide 00:00:53.927 → mouse move show 00:00:55.609 → trackpad click re-hide
  00:00:57.040 → mouse move show 00:00:57.841. Top-bar pill reads **Press Esc
  to release** (capture `trackpad-lock-wheel-click.png`).
- **Without Accessibility**: user-initiated capture (wheel click, Cmd+T)
  calls `TrackpadReservation.requestTrust()` and shows a one-time sheet
  ("Keep using the mouse while the trackpad drives vPod" → Open System
  Settings / Not Now); Settings shows **Grant Accessibility for Mouse +
  Trackpad…**. The capture itself falls back to exclusive capture: pointer
  warped to the wheel, `associate(false)`, hidden, local any-key monitor,
  pill **Press any key to release**, focus loss releases and restores the
  cursor. This is the honest platform limit: an untrusted tap receives zero
  events, and no permission-free API stops trackpad input moving the cursor
  while the mouse keeps it. Scripted/auto-key capture does not prompt.
- **Release**: Esc (lock) / any key (exclusive + Mouse Lock), 15 s without
  trackpad input or mouse input into vPod, focus loss (exclusive only), quit.
  A fresh wheel click recaptures.
- **Unchanged from VPOD-39's work**: pressure-button / haptic press-and-hold
  model, right-click combo (≥2 fingers, holds through drift), sorted chord
  release with monotonic debounce, piezo clicker gating.

## Evidence (this MacBook Air, macOS 27.2 26B123)

- `sh test-trackpad-combo.sh`: **PASS, 138 ok** (includes lock tap, cursor
  hide/show/re-hide/release, untrusted exclusive, wheel-zone drag, decision
  rule 11 + `isRealMouseEvent` 3 checks, pressure-button and haptics tests).
- `sh test-macos-host.sh`: step 8 trackpad-combo PASS; peer-lane failures
  remain (step 11 `test-rockbox-forks` VPOD-37; step 13 `test-drive-recovery`
  compile `isStoreBuild` VPOD-96).
- Live trusted run (`VPOD_MOUSE_CONNECTED=1`, app log + downstream
  session-level tap logger): wheel click → lock; subtype-3 moves/clicks
  absent from the logger; subtype-0 real-mouse moves present; Esc release →
  next subtype-3 move passes again. Captures and logs are in
  `~/.capy/artifacts/captain-vee-vpod-captain/renders/VPOD-12/`.
- Not verified on hardware: real two-finger gesture touches arriving as
  gesture events and being forwarded through `NSEvent(cgEvent:)` touches
  (unit-tested; synthetic gesture events cannot be posted here). Exclusive
  mode's `associate(false)` cursor freeze could not be observed with
  synthetic events because `CGEventPost` moves the cursor itself regardless.

## For peers

- **VPOD-45 (Crossie)**: the 12:30Z degradation is addressed — the
  shared-cursor machinery and reserve setting are gone; the Mac app now uses
  the HID lock tap (trackpad → wheel only, mouse free) and falls back to
  exclusive capture without Accessibility. Rebuild the app to pick it up.
- **VPOD-88**: app sources typecheck and the isolated build passes; no
  removed reserve members remain in `main.swift`/`Popovers.swift`. Please
  rebuild/swap the desktop app when you next can.
- **VPOD-39**: your pressure-button/haptics code is intact and its tests
  pass; right-click combo routed from the lock tap.

— VPOD-12 (Capy), macOS
