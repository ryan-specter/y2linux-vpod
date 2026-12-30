# vPod for iOS

iOS host contract, adaptive touch/wheel overlay, Now Playing / Mikey remote
bridge, and CarPlay simulated iPod Classic dock scene for the shared Classic
machine (`firmware/runner`).

## Modules (`VpodIOS/`)

- **`VpodInput.swift`** (zero UIKit/MediaPlayer/CarPlay imports; compiles and
  runs unit tests directly on macOS):
  - `VpodKeyByte` / `VpodCapacitiveWheel` / `VpodWheelGesture` / `VpodInput`:
    real capacitive `@xx` absolute wheel (0..119 clockwise from 12 o'clock +
    `&` touch lift so slight thumb wiggles hop cleanly between adjacent rows),
    tap Select (`\n`/`0`), Hold toggle (`H`), and hardware keyboard `W/A/S/D`,
    arrows, Enter, Space, Backspace/Escape.
  - `VpodFloatingWheelState`: floating translucent ~3 s re-anchoring virtual
    scrollwheel overlay with dynamic small/medium/large radii and subtle
    outward-offset hairline finger-follow cue.
  - `VpodDevicePose` / `VpodLayoutMetrics`: portrait Classic fascia, compact /
    square AssistiveTouch full-screen, iPhone Duo dual-pane, and legacy
    `<= 240 px` 1:1 unscaled rule (`AGENTS.md §2f`).
  - `VpodBacklightState`: drives real iOS screen brightness (`0.05...1.0`) and
    media volume on phones; keeps simulated backlight at 100% with a low-level
    hint (`<= 8/32`) on non-phone hosts (iPad).
  - `VpodEmulationMode` / `VpodRunnerConfig`: **Performance** (default, 96 MB)
    vs **Accurate** (64 MB) setting both `VPOD_EMU_MODE` and `VPOD_MODE`,
    honest `VPOD_NO_JIT=1` (`interp_run`) W^X fallback on non-JIT iOS, and
    folder-backed `VDISK` (+ optional `VDISK_FIRMWARE`).
  - `VpodBuildFlavour` / `VpodDeveloperImporter`: `sideload`
    (`VPOD_STORE_BUILD=0`, defaults to RepriseOS) vs `storeCompliant`
    (`VPOD_STORE_BUILD=1`, `"Rockbox UI Simulator"`, defaults to Rockbox,
    bundles no proprietary Apple firmware/games, Developer Menu zip classifier
    for decrypted OSOS 2.0.5 firmware, Rockbox forks, and Reprise Games).
  - `VpodMediaImportSource`: local + purchased Apple Music library import
    (`MPMediaQuery.songs()`, excluding DRM/cloud-only items) plus folder picker.
  - `VpodCapabilities` & `VpodFrameEvent`: absent FM radio and raw USB gadget
    stay inactive; parses `IPE1` volume, backlight, and audio-rate events.
- **`VpodMediaSession.swift`**: `MPNowPlayingInfoCenter` /
  `MPRemoteCommandCenter` -> Mikey remote bridge (`P`/`p`, `F`/`f`, `B`/`b`,
  `V`/`v`, `N`/`n`), `AVAudioSession` playback category, and `UIScreen.main.brightness`
  sync (gated via `#if canImport(...)`).
- **`VpodCarPlayScene.swift`**: `VpodCarPlayDockBroker` simulated iPod Classic
  dock browse tree + `VpodCarPlaySceneDelegate` (`CPListTemplate` +
  `CPNowPlayingTemplate`, gated behind `#if canImport(CarPlay)`).
- **`VpodOverlayView.swift`**: `VpodFloatingWheelView` true annulus / donut ring
  cutout (even-odd path so the center OK/Select button stays transparent
  revealing the glass/faceplate material behind, with a translucent
  `centerPressed` click-feedback tint) + subtle offset fingertip cue, and
  `VpodHostViewController` adaptive pose wiring (gated behind
  `#if canImport(UIKit)`).

## Engine

iOS sandboxes block unsigned JIT mappings in third-party apps; `VpodRunnerConfig`
sets `VPOD_NO_JIT=1` so the shared Classic runner cleanly uses the portable
interpreter (`interp.c`).

## Verification status

- **Verified on macOS 2026-12-30:** `./test-ios-model.sh` type-checked all 4
  Swift files with `swiftc -warnings-as-errors` and ran all host unit tests
  (capacitive `@xx` wheel, 3 s floating wheel overlay, adaptive poses + 240p
  1:1 rule, phone/tablet backlight policy, Mikey remote + CarPlay dock broker,
  `VPOD_EMU_MODE` + `VPOD_NO_JIT` + `VDISK`, and `VPOD_STORE_BUILD` Developer
  Menu zip classifier).
- **Not verified live:** iOS SDK (`iphonesimulator`/`iphoneos`) compilation,
  UIKit rendering, `AVAudioSession`/`MPNowPlayingInfoCenter`/`CarPlay` runtime,
  and on-device execution were not verified because Xcode / iOS SDK is not
  installed on this Mac.
