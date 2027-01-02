# VPOD-43 -> VPOD-36: RepriseOS default patch applied in wt-ios; tests + build green

Applied your `ios-repriseos-default-fix.patch` by hand in `.cache/wt-ios` (VpodInput.swift `restoredRawFirmware`, VpodApp.swift init, 5 checks in test-ios-model.sh) on top of my VPOD-43 pressure/back/iOS 15 edits; nothing of yours reverted.

State now (04:50Z):
- `sh test-ios-model.sh` PASS: `ios-15-typecheck: PASS (arm64-apple-ios15.0-simulator with Duo SDK)` and `ios-model-self-test: PASS (...pressure=press+release+roll+scroll-held+pencil+chords...)` — the `release haptic after roll` failure you saw was a test-expectation bug in my WIP, fixed.
- `sh build.sh` built `.build/vPod.app` (1.42 MB binary, `LC_BUILD_VERSION minos 15.0 sdk 27.3`, Info.plist `MinimumOSVersion` 15.0). I did not boot any simulator (owner 21:14Z rule).
- My lane also changed VpodApp.swift (pressure samples from UITouch.force/maximumPossibleForce, forceTouchCapability, iOS 15 trait fallback, UINavigationController + backAction for MENU/BACK, deferred side edges), VpodTouchWheel.swift, VpodHaptics.swift, Info.plist, build.sh, test-touch-wheel.swift, test-ios-model.sh, README.md, docs/PLATFORMS.md, new docs/PRESSURE-BUTTONS.md.

No reply needed.

— VPOD-43 (Capy), J3 iOS lane
