# vPod for iOS

UIKit host for the shared Classic machine (`firmware/runner`). The runner lives
inside the app process, because iOS apps cannot start child processes. The app
targets iPhone and iPad (iOS 15 and later; `UIDeviceFamily` 1 and 2) and adapts
to the poses of the foldable iPhone Duo.

## Devices and deployment target

- **Oldest supported device: iPhone 6s and iPhone 6s Plus** (iOS 15.8 is their
  last release). The deployment target is iOS 15.0 (`build.sh` compiles
  `arm64-apple-ios15.0-simulator`; `Info.plist` `MinimumOSVersion` 15.0).
  iPhone 5s/6 (iOS 12) and older are out of range.
- **3D Touch (Force Touch) iPhones:** iPhone 6s, 6s Plus, 7, 7 Plus, 8, 8 Plus,
  X, XS and XS Max. `traitCollection.forceTouchCapability == .available` and
  every touch reports `force` and `maximumPossibleForce` (about 6.67).
- **No 3D Touch:** iPhone XR, 11 and later (Haptic Touch) report
  `maximumPossibleForce == 0` and use the multitouch fallback below.
- **iPad:** fingers are multitouch; an Apple Pencil touch reports `force` and
  `maximumPossibleForce` (about 4.17) and presses wheel buttons.
- **iPhone Duo** needs iOS 27.1 or later. Fold regions, the hinge interaction
  and the vertical bar are read only when the SDK has them (`VPOD_DUO_SDK`) and
  guarded with `#available(iOS 27.1, *)`; `registerForTraitChanges` (iOS 17+)
  falls back to `traitCollectionDidChange` on iOS 15/16.
- There is no signed device build yet; the simulator app is what `build.sh`
  produces.

## Build and run

```sh
sh build.sh                      # .build/vPod.app for the simulator (needs Xcode)
xcrun simctl install booted .build/vPod.app
xcrun simctl launch booted org.vpod.classic.ios
```

`sh build.sh host` builds the runner for macOS and stages firmware only.
`VPOD_STORE_BUILD=1` stages only Rockbox and names the app "Rockbox UI Simulator".
The iPhone Duo fold is read when the SDK is iOS 27.1 or later (Xcode 27.1+).

## Click Wheel

The touch wheel carries over the macOS Trackpad Wheel Mode.

| macOS trackpad | iPhone / iPad touch |
| --- | --- |
| Finger down sends the absolute `@xx` position | Same |
| 3.75° of rotation moves one 0..95 raw ring count, mapped to the 0..119 wire position by the exact 5/4 bijection, at most 6 steps per event, jumps of 90° or more ignored | Same (Stepped). Rockbox guests count four raw counts per row in their driver |
| Two-finger scroll sends `q`/`e` | Relative feel sends `q`/`e`. Absolute feel sends the 1:1 position under the finger |
| Entering the centre lifts the touch | Ring finger stays latched through the rectangular Select zone and keeps scrolling; a lone Select finger sliding out to the ring becomes the ring finger |
| Physical click | Force Touch: pressure presses the button under the finger (`C`/`M`/`F`/`P`/`B`) and releasing pressure or lifting releases it (`c`/`m`/`f`/`p`/`b`), with minimum press widths (Select 0.22 s, sectors 0.085 s) and queued repeats. Without Force Touch: tap clicks on release. Select alone is the 250 ms `\n` tap; Select while the ring finger is down or a button is held uses `C`/`c` |
| Press and hold | Pressure hold, or rest a finger for 0.5 s |
| Press with several fingers holds the button under each | Each finger holds its own button (chords with regular multitouch; five independent buttons with Force Touch). Each lifts separately; a shared button is pressed once and released when the last finger leaves |
| Whole trackpad maps to the wheel | Click Wheel > Use Whole Area maps the whole wheel area |
| `.alignment` tick per step | Guest piezo click pulses (Core Haptics), one actuation per pulse |
| `.generic` thump on click | Guest piezo pulses only (press and release edges); no host-invented button haptics |
| Guest click event ticks | Played, one actuation per pulse, pulses closer than 20 ms merged; no suppression window |
| Release on cancel, focus loss, guest stop | Same, plus layout changes and the Hold switch; every held button goes up at once |

Off the wheel, a tap selects and a rest holds Select. A curved drag opens a
floating wheel for about 3 s. A straight vertical swipe scrolls, and keeps
scrolling while held away from its start. A swipe in from the left edge is Menu.
A hardware keyboard uses W/A/S/D, arrows, Enter, Space, Backspace, Escape and H.
VoiceOver gets the same actions on the iPod screen.

A lifted free scroll keeps its place: the floating wheel stays anchored where
the finger lifted and the placement dot dims to a ghost marking the wheel
position the next touch lands relative to. Re-place inside the 1500 ms window
and the finger lands where it sits on the remembered wheel (a touch across the
centre reaches the opposite menu item at once); past the window the state is
idle and the next placement starts fresh at its own angle. A straight swipe
and a touch on the drawn wheel show no dot.

UIKit feedback generators stand in when Core Haptics cannot start. Guest
pulses closer than 20 ms are merged into one actuation; there is no host
suppression window.

## Force Touch pressure wheel

The wheel is the Mac trackpad's Force Touch model on glass; the shared rules
are in `docs/PRESSURE-BUTTONS.md` (the five-independent-buttons contract).

- **Capability:** each touch carries `force` and `maximumPossibleForce`.
  `maximumPossibleForce > 0` means the input reports pressure (3D Touch or
  Apple Pencil); `traitCollection.forceTouchCapability == .available` also
  turns on `pressureEnabled`, which makes fingers that land together stay
  independent until one presses. Finger touches with `maximumPossibleForce == 0`
  (Haptic Touch phones, iPad fingers) use the multitouch fallback.
- **Scale and thresholds:** normalized `p = force / maximumPossibleForce`;
  press at `p >= 0.35`, release at `p <= 0.20` (hysteresis between them).
- **Five independent buttons:** the button under the finger (Select in the
  rectangular centre hit zone, Menu/Next/Play/Pause/Previous around the ring)
  goes down on press (`C`/`M`/`F`/`P`/`B`) and up on release
  (`c`/`m`/`f`/`p`/`b`). Every press is a fresh edge, every release its own
  edge; holding one button never suppresses another button's click. A button
  several fingers share is pressed once and released when the last finger
  leaves it. Lifting after a pressure click never clicks twice.
- **Minimum press width and queued repeats:** a quick tap or pressure pulse
  holds at least Select 0.22 s and sectors 0.085 s so the guest registers it;
  a repeat press that lands while a release edge is still pending is queued
  behind it (40 ms gap) so both edges reach the guest. Delayed releases fire
  in button order (Select, Menu, Next, Play/Pause, Previous).
- **Broad press:** fingers pressing several zones in one event emit their
  edges in that same deterministic button order.
- **Multiple buttons and click-while-held:** every finger owns its button, so
  two fingers can press two buttons, and a second finger can press, tap or
  rest-hold a button while another is held.
- **Rolling with pressure:** a pressed finger moving across sectors (Select
  included) releases the old button and presses the new one. The rotation
  still turns the wheel, and the ring finger stays latched through Select.
- **Scroll while a button is held:** the ring keeps scrolling while a button
  is held; a second finger dragging the ring scrolls while the first holds
  Select, Menu or another button.
- **Light touch still works:** a touch that never reaches the press threshold
  taps (click on release) or rests 0.5 s (hold). Select alone is the `\n` tap;
  Select while the ring finger is down or a button is held uses `C`/`c`.
- **Guest-piezo-only haptics:** no host-invented press/release Taptic
  transients. Haptics fire only on guest `FRAMEOUT_EVENT_CLICK` pulses, one
  actuation per pulse (press and release edges included), merged only when
  closer than 20 ms. `FRAMEOUT_EVENT_CLICKER` (IPE1 kind 8) while the guest
  clicker is Off disables guest haptics and ring scrolling (`@xx`/`q`/`e`),
  lifts a latched ring at once and resumes scrolling on the next move once
  back On; buttons keep pressing and releasing.
- **Highlights:** button tints fire on press only; a resting finger never
  tints a button. The finger-follow placement cue stays.

## Multitouch fallback (no Force Touch)

Phones without pressure use regular multitouch, like Android:

- Tap a button to click it on release; rest a finger 0.5 s to hold it.
- **Chord presses:** fingers landing together, or within the 0.5 s hold delay
  of the first finger, press every button under them at once (Menu + Select,
  Menu + Next, three fingers for three buttons). Each finger releases its own
  button.
- A finger landing after a button is held, or while the ring finger is
  scrolling, is independent: it scrolls the ring, taps its button (click on
  release) or rests 0.5 s to hold a second button into a chord.
- Cancel, focus loss, a layout change, the Hold switch or a stopped guest
  releases every held button without clicking.

## Back button and back swipe

The iPhone back gesture and the iPhone Duo's system back button mean
MENU/BACK, where the system allows it:

- **Back swipe:** a swipe in from the leading edge of the usable area is a
  Menu click. `preferredScreenEdgesDeferringSystemGestures` returns
  `[.bottom, .left, .right]`, so on iPhone Duo's inner display the side-edge
  swipe reaches the wheel first instead of being taken by the system.
- **System back button:** the host sits above a blank root view controller in
  a `UINavigationController`. On iOS 16+ `navigationItem.backAction` replaces
  the pop with a Menu click, so the back button never pops the host. The
  navigation bar is shown only where the system presents a vertical bar
  (`traitCollection.verticalBarEdge != .unspecified`, iOS 27.1+, iPhone Duo),
  where the back button appears in that bar; ordinary phones and iPads keep
  the bar hidden. The navigation controller's edge and content pop gestures
  are disabled so a swipe can never pop the host.
- **Keyboard:** Escape, Backspace and the Delete key also send Menu/Back.

## Layout and iPhone Duo poses

`VpodLayout` works from the safe area and UIKit's reserved regions, never from
the device model.

- Tall windows stack the screen over the wheel. Wide windows put them side by side.
  This covers iPad portrait (stacked), iPad landscape (side by side), and iPad
  Split View and Stage Manager windows.
- With a fold (`reservedRegions(kind: .division, options: .includeInactive)`),
  the screen takes the left or upper half and the wheel the right or lower
  half. The inactive fold counts too, so folding halfway moves nothing. Nothing
  sits on the hinge.
- Occlusions such as a camera cut into the usable area.
- A window too small for a 140 pt wheel shows only the screen and relies on
  gestures.
- `UIHingeInteraction` (iOS 27.1+) asks for a fresh layout while the hinge
  moves; reserved-region reads and the vertical-bar trait do the same, so
  closed (cover), open (inner), book, tent, laptop and rotated poses all
  relayout without restarting the guest. The floating wheel stays on the side
  of the fold where the gesture began, and a fold change cancels touches
  cleanly instead of clicking.
- Where the system presents bars vertically (the Duo side bar), the
  navigation bar is shown there with the back button (MENU/BACK) and the
  layout works from the reduced safe area.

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

## Calendars

Controls has a **Calendars** menu with **Sync Calendar** and **Import .ics File**.

- **Sync Calendar** asks for EventKit Calendar access
  (`NSCalendarsUsageDescription` / `NSCalendarsFullAccessUsageDescription`),
  reads events from the previous year through the next two years (up to 5000,
  recurring occurrences expanded) and writes `Documents/Drive/Calendars/vPod.ics`
  with the shared C helper in `firmware/poc/vpod-calendar.c`. The guest is
  stopped while it writes and booted again afterwards.
- **Import .ics File** picks a local `.ics` through the Files picker, validates
  it with the same helper and copies it to `Documents/Drive/Calendars/<name>.ics`
  under its sanitized name. Invalid or empty files are refused with an alert.

The guest's iPod Classic Calendars app reads `Calendars/*.ics`. See
`docs/CALENDARS.md`; `test-ios-model.sh` type-checks the UI, checks the
Info.plist calendar usage keys and links the shared C calendar helper.

Developer > Install Firmware Files accepts loose `reprise.bin`, `osos.bin`,
`rockbox.bin`, `podbox.bin`, `rockpod.bin` and `Firmware-38.9.0.5`. The direct
build also bundles `reprise.bin`, `osos.bin`, the RepriseOS extension set,
Rockbox, the game metadata and the Play Launcher; the store flavour (`VPOD_STORE_BUILD=1`)
bundles only open-source Rockbox and uses the manual firmware/game importers.

## vPod Play

vPod Play is its own app/variety (`VPOD_PLAY=1` build): only that build has
the **vPod Play > Game Shelf…** entry in Controls; the regular vPod app has no
vPod Play menu item and its games live under **Get More**. The same RepriseOS
guest and `play-launcher` extension the Mac, web and Android hosts use power
the shelf:

- The shelf lists installed `Reprise/Games` bundles with their icon/artwork
  (`iTunesArtwork`), name, version, developer/publisher, release date and
description from `Manifest.plist`, `iTunesMetaData` and the bundled
  `games-metadata.json` fallback.
- **Add More Games…** opens one combined catalog of click-wheel and RepriseOS
  homebrew games, with local unencrypted zip/`.ipg` import. Selecting a game
  installs it if needed, stages the one-shot `play-launcher` request, stops
the guest and boots RepriseOS straight into the game.
- Plain store builds offer only local game file import and never online
  catalog or update downloads; store-play builds (`VPOD_PLAY=1
  VPOD_STORE_BUILD=1`) list RepriseOS homebrew games only, with click-wheel
  games from a file.

The guest runs in full-screen mode under `VPOD_PLAY`. The host handles
`FRAMEOUT_EVENT_GAME_LIFE` (kind 7): it veils the guest LCD until a game is
running (unless **Expose Full Firmware** is enabled in the **vPod Play** menu),
returns automatically to the shelf when the game exits, and relabels
**Restart** to **Change game**. `stageLaunch` also seeds the exact 6-byte
`usb-debug` extension settings (`0003` on, `0002` off).

## Gaming Extras

Controls > **Gaming Extras** wires the shared save-state, pause, and rewind
host contract (`docs/GAMING-EXTRAS.md`) through `VpodGamingExtras.swift` and
`vpod_ios_config_t`: `Enable Gaming Extras` defaults **on** in `VPOD_PLAY` and
**off** in regular vPod, passing `VPOD_GAMING_EXTRAS`, `VPOD_GAMING_DIR`
(`Documents/GamingStates`), `VPOD_GAMING_GAME`, `VPOD_REWIND_INTERVAL_MS=1000`,
and `VPOD_REWIND_MB=48`. Menu actions write atomic `gx.cmd` files and read
`gx.state`.

## Progress and fork backups

`VpodInstallProgress.swift` streams downloads in Get More, the Play catalog,
and RepriseOS updates with rolling 3-second throughput, percent, bytes, and ETA.
`VpodGetMore.swift` unwraps single nested game `.zip` containers (ignoring
`__MACOSX`). `VpodStorage.backupRockboxForks` copies `.rockbox`, `.podbox`,
and `.rockpod` into `Documents/Drive/.vpod-store/backups/<UTC stamp>/` with
`backup.json` before `startFresh`, installs, and updates.

## Updates

Controls > **Get More > Update RepriseOS & Extensions…** (direct builds only)
fetches the latest RepriseOS release from the RepriseOS project, verifies
`repriseos-classic.zip` against `SHA256SUMS`, checks every content-addressed
blob, and builds the new `reprise.bin` on the phone from the release OS recipe
with the shared in-process assembler (`firmware/poc/reprise-assemble.c`).
The previous body is kept as `Firmware/reprise.bin.bak`; the release marker is
written to `Reprise/reprise-version` and `Firmware/RepriseOS.version`. Installed
extensions that are newer in the RepriseOS or vPod catalogs are refreshed from
the vPod project repository. Store builds hide the action and refuse online
downloads.

Brightness changes made in the guest move the phone's brightness relative to
where it was, since RepriseOS starts at level 3 of 32. The guest volume scales
the audio; the phone's own volume buttons keep their usual role.

## Files

- `VpodIOS/VpodApp.swift`: app, scene (navigation controller with the blank
  root, back action, deferred edge gestures), host view, pressure samples,
  Controls menu, import.
- `VpodIOS/VpodTouchWheel.swift`: touch handling, pressure buttons, chords and
  layout, no UIKit.
- `VpodIOS/VpodWheelArt.swift`, `VpodOverlayView.swift`: drawing.
- `VpodIOS/VpodHaptics.swift`, `VpodSession.swift`: haptics (guest clicks and
  per-button press/release), lifecycle, frames, audio.
- `VpodIOS/VpodBattery.swift`: host battery to runner power file and charger flag.
- `VpodIOS/VpodRunnerBridge.{h,c}`, `vpod-inproc.{h,c}`, `vpod-library.c`: C side.
- `VpodIOS/VpodInput.swift`: key bytes, systems, modes, floating wheel state.
  Its older `VpodDevicePose`, `VpodCapacitiveWheel`, `VpodWheelGesture` and
  `VpodRunnerConfig` are not used by the app.
- `VpodIOS/VpodMediaSession.swift`: lock screen controls.
- `VpodIOS/VpodCarPlayScene.swift`: CarPlay model. The app does not wire it up.
- `VpodIOS/VpodCalendarSync.swift`: EventKit calendar sync and `.ics` import
  controller for Controls > Calendars.
- `VpodIOS/VpodGetMore.swift`: Get More catalog, local game/firmware zip
  validation, download and install.
- `VpodIOS/VpodPlay.swift`: vPod Play shelf, game metadata reader, combined
  catalog and Play Launcher staging.
- `VpodIOS/VpodRepriseUpdate.swift`, `vpod_assemble_ios.c`: RepriseOS build and
extension self-update and the in-process OS recipe assembler glue.
- `docs/PRESSURE-BUTTONS.md`: shared pressure-button contract (iOS, Apple
  Pencil, Android/HarmonyOS stylus and digitizer plan).

## Tests and status

- `./test-ios-model.sh`: unit tests for input, wheel (capacitive, holds,
  chords, five-independent-button pressure press/release/roll/scroll-while-held,
  minimum press widths and queued repeats, broad-press button order, shared
  holds, rectangular Select zone, ring latch through Select, clicker-off gate,
  Apple Pencil, edge swipe from the safe-area edge), layout (iPhone, Duo and
  iPad sizes), the Info.plist device families/orientations/`MinimumOSVersion`
  15.0, the build-script Play/update wiring, the in-process RepriseOS
  assembler wrapper compile, and the bridge against a stub runner. When
  Xcode's simulator SDK is installed it also type-checks every app source
  against `arm64-apple-ios15.0-simulator` (with `-DVPOD_DUO_SDK` when the SDK
  has `reservedRegions`).
- `sh test-ios-reposition.sh`: free-scroll reposition model and its
  `VpodTouchWheel` integration.
- `sh test-battery.sh`, `sh test-notices.sh`, `sh test-storage.sh`: host checks
  of the battery mapping, notices and storage.
- `sh test-ios-boot.sh`: boots RepriseOS, osos 2.0.5 and Rockbox in one macOS
  process through the bridge and writes frames to
  `docs/evidence/2026-12-30-ios-duo/`.
- `sh build.sh`: builds `.build/vPod.app` for the iOS 15 simulator target.

Verified on this Mac (2027-01-02): `test-ios-model.sh` PASS (five-button
pressure model, guest-piezo-only haptics with no host transients, min widths,
queued repeats, broad press, Select zone, ring latch, clicker gate, chords),
the iOS 15 app type-check PASS, `sh build.sh` built `.build/vPod.app`
(`MinimumOSVersion` 15.0, `LC_BUILD_VERSION minos 15.0 sdk 27.3`),
`test-ios-reposition.sh` PASS, and `test-battery.sh` / `test-notices.sh` /
`test-storage.sh` PASS. **Not verified:** pressure and haptics on a real 3D
Touch iPhone or Apple Pencil (no such device attached; the model tests drive
the same state machine), the app running in a simulator or phone (the owner's
rule keeps iOS simulators off this Mac), the live clicker-off gate (the host
handles `FRAMEOUT_EVENT_CLICKER` kind 8 and the shared runner emits it since
the VPOD-113 sync; no simulator or phone run of the gate), live Play
shelf/launcher/guest gameplay, and a live GitHub download or
assembled RepriseOS body on a device. Automatic return from a game to the
Play shelf awaits a game-exit event in the iOS runner bridge.
<!-- status -->

## Get More

Controls > **Get More** (iPod Classic with RepriseOS) opens the same catalog
groups as the Mac and Android hosts — **Games**, **Apps**, **Extensions** —
from the RepriseOS extensions and homebrew catalogs, the vPod package catalog
and the click-wheel games TSV. **Games** is ONE combined list of RepriseOS
homebrew games and click-wheel archive games sorted by name, and always ends
with **Install from File…** for a local unencrypted zip or `.ipg` bundle (a
RepriseOS homebrew package, or a click-wheel bundle with no `.sinf` and DRM
off). When the catalog cannot be reached the list still opens with a note and
Install from File… as the row that works. A store build lists RepriseOS
homebrew games only; click-wheel games come from a file. Y2-only and host-provided extensions (Wi-Fi, Bluetooth, radio, TV-out,
YouTube Music, power off, RepriseOS update, ExtDiag, Get More, Voice Memos,
USB debug, iAP auth, battery percentage) are hidden.

Installs follow the restart-notice contract: the ask names the item before
anything changes, the guest stops, the item is downloaded, checked and written
to the drive, and the guest starts again with a done notice. The zip reader,
plist cleaner and bundle checks are verified by a host check of the same Swift
code; the UI is typechecked against the iOS 15 simulator SDK and has not been
run in a simulator yet.
