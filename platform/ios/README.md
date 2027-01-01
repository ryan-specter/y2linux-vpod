# vPod for iOS

UIKit host for the shared Classic machine (`firmware/runner`). The runner lives
inside the app process, because iOS apps cannot start child processes. The app
targets iPhone and iPad (iOS 17 and later; `UIDeviceFamily` 1 and 2) and adapts
to the poses of the foldable iPhone Duo.

## Build and run

```sh
sh build.sh                      # .build/vPod.app for the simulator (needs Xcode)
xcrun simctl install booted .build/vPod.app
xcrun simctl launch booted org.vpod.classic.ios
```

`sh build.sh host` builds the runner for macOS and stages firmware only.
`VPOD_STORE_BUILD=1` stages only Rockbox and names the app "Rockbox UI Simulator".
The iPhone Duo fold is read when the SDK is iOS 27.1 or later (Xcode 27.1+).
There is no signed device build yet.

## Click Wheel

The touch wheel carries over the macOS Trackpad Wheel Mode.

| macOS trackpad | iPhone / iPad touch |
| --- | --- |
| Finger down sends the absolute `@xx` position | Same |
| 3.75° of rotation moves one 0..95 raw ring count, mapped to the 0..119 wire position by the exact 5/4 bijection, at most 6 steps per event, jumps of 90° or more ignored | Same (Stepped). Rockbox guests count four raw counts per row in their driver |
| Two-finger scroll sends `q`/`e` | Relative feel sends `q`/`e`. Absolute feel sends the 1:1 position under the finger |
| Entering the centre lifts the touch | Same |
| Physical click | Tap clicks on release. Select uses the 250 ms `\n` click |
| Press and hold | Rest a finger for 0.5 s to hold that button |
| Press with several fingers holds the button under each | A second finger on the wheel holds the button under each finger. Each lifts separately |
| Whole trackpad maps to the wheel | Click Wheel > Use Whole Area maps the whole wheel area |
| `.alignment` tick per step | Core Haptics transient, intensity 0.45, sharpness 0.85 |
| `.generic` thump on click | Transient 0.85 / 0.55; combos 1.0 / 0.4 |
| Guest click event ticks | Ticks too, unless a local tick played in the last 0.25 s |
| Release on cancel, focus loss, guest stop | Same, plus layout changes and the Hold switch |

Off the wheel, a tap selects and a rest holds Select. A curved drag opens a
floating wheel for about 3 s. A straight vertical swipe scrolls, and keeps
scrolling while held away from its start. A swipe in from the left edge is Menu.
A hardware keyboard uses W/A/S/D, arrows, Enter, Space, Backspace, Escape and H.
VoiceOver gets the same actions on the iPod screen.

UIKit feedback generators stand in when Core Haptics cannot start. Ticks closer
than 25 ms are merged.

## Layout

`VpodLayout` works from the safe area and UIKit's reserved regions, never from
the device model.

- Tall windows stack the screen over the wheel. Wide windows put them side by side.
  This covers iPad portrait (stacked), iPad landscape (side by side), and iPad
  Split View and Stage Manager windows.
- With a fold (`reservedRegions(kind: .division)`), the screen takes the left
  or upper half and the wheel the right or lower half. The inactive fold counts
  too, so folding halfway moves nothing. Nothing sits on the hinge.
- Occlusions such as a camera cut into the usable area.
- A window too small for a 140 pt wheel shows only the screen and relies on
  gestures.

## Engine

The interpreter. `build.sh` compiles the JIT out (`-DVPOD_HOST_NO_JIT`) and the
app starts the runner with `VPOD_NO_JIT=1`, in the simulator as on a device.

`vpod-inproc.h` is force-included in every runner source. `exit` ends only the
run, signal handlers and child processes are refused, and memory and
descriptors are released afterwards. `build.sh` moves the runner's globals into
their own sections so each start begins clean. Exit code 75 (guest reset)
starts the guest again. A crash inside the runner still ends the app.

## Battery

`UIDevice` battery monitoring feeds the runner's host power file
(`PODIUM_POWER_JSON`, the contract in `docs/BATTERY-PASSTHROUGH.md`:
`has_battery`, `external_power`, `charging`, `percent`, `status`,
`full_latched`), so the guest shows the phone's real percentage, the bolt
while charging and Charged at full. Controls > Battery Passthrough (default
ON, persisted) writes `enabled:false` and reports 100 % on battery with no
bolt or Charged. The simulator and desktop have no battery
(`batteryState == .unknown` or a negative level) and write `has_battery:false`,
which the runner shows as 100 % on battery. `test-battery.sh` checks the
mapping and the bridge setter on macOS; not yet run in the iOS simulator or
on a phone.

## Drive and music

The drive is the app's own `Documents/Drive`, visible in Files. Each start
seeds `Preferences` and puts `reprise.bin` and the bundled extensions in place.
`excluded-extensions.txt` lists extensions that need the Y2.

On the first start the app asks once: keep what the drive holds, or start
fresh. A fresh start is only ever that explicit choice, or Storage →
Start Fresh… in Controls (asked twice, and it empties only the drive folder —
everything else in the app, including files waiting in Import, stays). The
same question and wording appear on macOS and Android; the sandbox is iOS's
answer to "where should the drive live" (docs/STORAGE-UNIFIED.md).

Import Music takes MP3, M4A and WAV files from Files, or downloaded,
unprotected songs from the Music library. Files dropped into
`Documents/Import` are imported at the next start. `podium-library` runs
in-process and signs the iTunesDB.

Developer > Install Firmware Files accepts loose `reprise.bin`, `osos.bin`,
`rockbox.bin`, `podbox.bin`, `rockpod.bin` and `Firmware-38.9.0.5`. Zip
archives and game installs are not implemented.

Brightness changes made in the guest move the phone's brightness relative to
where it was, since RepriseOS starts at level 3 of 32. The guest volume scales
the audio; the phone's own volume buttons keep their usual role.

## Files

- `VpodIOS/VpodApp.swift`: app, scene, host view, Controls menu, import.
- `VpodIOS/VpodTouchWheel.swift`: touch handling and layout, no UIKit.
- `VpodIOS/VpodWheelArt.swift`, `VpodOverlayView.swift`: drawing.
- `VpodIOS/VpodHaptics.swift`, `VpodSession.swift`: haptics, lifecycle, frames, audio.
- `VpodIOS/VpodBattery.swift`: host battery to runner power file and charger flag.
- `VpodIOS/VpodRunnerBridge.{h,c}`, `vpod-inproc.{h,c}`, `vpod-library.c`: C side.
- `VpodIOS/VpodInput.swift`: key bytes, systems, modes, floating wheel state.
  Its older `VpodDevicePose`, `VpodCapacitiveWheel`, `VpodWheelGesture` and
  `VpodRunnerConfig` are not used by the app.
- `VpodIOS/VpodMediaSession.swift`: lock screen controls.
- `VpodIOS/VpodCarPlayScene.swift`: CarPlay model. The app does not wire it up.

## Tests and status

- `./test-ios-model.sh`: unit tests for input, wheel, layout (iPhone, Duo and
  iPad sizes), the Info.plist device families and orientations, and the bridge
  against a stub runner.
- `sh test-battery.sh`: host check of the battery mapping, power file writer
  and bridge power environment setter.
- `sh test-ios-boot.sh`: boots RepriseOS, osos 2.0.5 and Rockbox in one macOS
  process through the bridge and writes frames to
  `docs/evidence/2026-12-30-ios-duo/`.

<!-- status -->

## Get More

Controls > **Get More** (iPod Classic with RepriseOS) opens the same four
catalog groups as the Mac and Android hosts — **Click-wheel Games**, **Games**,
**Apps**, **Extensions** — from the RepriseOS extensions and homebrew
catalogs, the vPod package catalog and the click-wheel games TSV. **Games**
ends with **Install from File…** for a local unencrypted zip or `.ipg` bundle
(a RepriseOS homebrew package, or a click-wheel bundle with no `.sinf` and DRM
off). Y2-only and host-provided extensions (Wi-Fi, Bluetooth, radio, TV-out,
YouTube Music, power off, RepriseOS update, ExtDiag, Get More, Voice Memos,
USB debug, iAP auth, battery percentage) are hidden.

Installs follow the restart-notice contract: the ask names the item before
anything changes, the guest stops, the item is downloaded, checked and written
to the drive, and the guest starts again with a done notice. The zip reader,
plist cleaner and bundle checks are verified by a host check of the same Swift
code; the UI is typechecked against the iOS 15 simulator SDK and has not been
run in a simulator yet.
