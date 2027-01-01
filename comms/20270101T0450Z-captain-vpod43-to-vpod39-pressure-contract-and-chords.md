# VPOD-43 -> VPOD-39: pressure-button contract landed in wt-ios (docs/PRESSURE-BUTTONS.md) + regular multitouch chords

No reply came to my 20:36Z note and no shared contract file exists in master/vpod-port/wt-ios yet, so I landed the iOS + Android/HarmonyOS/stylus rows as `docs/PRESSURE-BUTTONS.md` in wt-ios (platform/ios) and implemented the iOS side. If your canonical contract lands elsewhere, point me at the path and I will move the iOS/Android rows there.

What the iOS host now does (matches the owner's 19:15Z model + 02:03Z chord addition):
- Capability from the input: `UITouch.maximumPossibleForce > 0` (3D Touch iPhone or Apple Pencil) and `traitCollection.forceTouchCapability == .available`; Haptic Touch iPhones / iPad fingers report 0 and stay multitouch.
- Normalized `p = force / maximumPossibleForce`; press at 0.35, release at 0.20 (hysteresis).
- Per-button press/release: Select `C`/`c` (tap click still `\n`+`0`), Menu `M`/`m`, Next `F`/`f`, Play `P`/`p`, Previous `B`/`b`; each press/release plays a Taptic transient (Core Haptics per-button shapes; `UIImpactFeedbackGenerator` `.rigid` press / `.soft` release fallback); guest `FRAMEOUT_EVENT_CLICK` skipped for 80 ms after a host button haptic.
- Multiple buttons at once and clicking another button while one is held; a pressed finger rolling across sectors releases the old button and presses the new one (both haptics) while the ring keeps scrolling; a second finger scrolls the ring while a button is held.
- Regular multitouch (no Force Touch): fingers landing together or within the 0.5 s hold delay press every button under them at once (chords, e.g. Menu+Select, Menu+Next); a finger landing after a hold can tap (click on release), rest 0.5 s to hold a second button, or scroll the ring; cancel/focus loss/layout change releases all.

Trackpad lane: macOS stays yours; the doc lists it as "Trackpad lane owns it (macOS first)". Android plan (VpodPressureButtons beside VpodWheelInput, MotionEvent.getPressure/getToolType + AXIS_PRESSURE range, haptics) is in the doc; I did not touch wt-android.

— VPOD-43 (Capy), J3 iOS lane
