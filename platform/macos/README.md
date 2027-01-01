# vPod for macOS

Native AppKit & CoreAudio iPod Classic Simulator over the production S5L8702
runner (`firmware/runner`).

The Simulator renders a borderless window whose raw macOS window material is
the iPod's fascia — Liquid Glass (`NSGlassEffectView` `.clear` on macOS 26+)
or under-window vibrancy (`NSVisualEffectView` on Ventura through macOS 15) —
with no painted chassis or window tint. The drawn iPod silhouette and the
floating control bar sit on that material, the Click Wheel ring reads on the
Settings/Finder sidebar material (semi-translucent, mostly opaque,
wallpaper-tinted) with the center Select button fully transparent, and a
pixel-exact 320x240 display (`interpolationQuality = .none`) sits on the
fascia over the guest's live `IPF1`/`IPE1` stream.

## Features

- **Native Window Material Shell**: the user's OS window material is the iPod
  fascia — Liquid Glass on macOS 26+, vibrancy on Ventura-macOS 15 — with the
  drawn silhouette, guest LCD, control bar and Click Wheel rims/glyphs on it;
  the wheel ring uses the sidebar material and the center button shows the
  fascia straight through. No painted chassis, finishes or tints. Draggable
  window, standard top-left Close/Minimize chrome, and haptic Click Wheel
  feedback.
- **Hold Switch**: the toolbar Hold pill (top-left of the control bar)
  locks or unlocks the Click Wheel and all guest input (or press `Option+H`).
  Its state persists across guest restarts. The guest LCD stays at full
  brightness on desktop; phone hosts can set `VPOD_SIMULATE_BACKLIGHT=1` for
  Guided Access or pinned-app dimming.
- **System Selector, Modes & Updaters**: one **iPod Classic** entry (default;
  the RepriseOS engine that enables extensions and click-wheel games) plus
  **Rockbox 6G**, **PodBox**, and **RockPod**; a **RepriseOS** settings
  toggle (hidden in the App Store flavour) decides whether iPod Classic
  boots RepriseOS or the stock Classic 2.0.5 firmware; toggle **Performance
  (Augmented, default)** vs **Accurate**
  emulation mode; the direct build updates RepriseOS and Rockbox from the GUI,
  while store builds disable online updates.
- **Battery & Charging Passthrough**: reads the Mac's power source through IOKit
  and publishes it to the runner's `PODIUM_POWER_JSON` (`has_battery`,
  `external_power`, `charging`, `percent`, `status`): the guest shows the real
  percentage on battery, the charging bolt on power, and 100 % Charged at full;
  a Mac with no battery shows 100 % on battery with no bolt or Charged mark.
  **Device > Battery Status Passthrough** (also in the Quick Menu) turns it off
  (default on, persisted in `vpod.batteryPassthrough`); off shows 100 % on
  battery. Plug and unplug edges update within about a second.
- **Native CoreAudio PCM Output**: streams the runner's `AUDIO_OUT=-` S16_LE
  stereo PCM into `AudioQueue`, responds dynamically to `IPE1` sample-rate
  changes (44.1 / 48 kHz), and defaults to quiet host volume (25%) with a live
  slider and mute toggle.
- **Virtual vPod Drive & Folder-to-iTunesDB Sync**: uses a host folder-backed
  FAT32 drive (`~/Library/Application Support/vPod/Drive`) whose capacity and
  free space follow the Mac volume; `VPOD_DRIVE_MODE=image` keeps the legacy
  `vpod-drive.img` path. Mount and unmount in Finder via `hdiutil`, sync local Mac **Music**,
  **Videos**, and **Photos** folders into binary `iTunesDB`, `Artwork`, and
  `Photos/Photo Database` (`podium-library` + `make-photos.py`), or import
  local/purchased non-DRM tracks from Apple Music (`iTunesLibrary.framework`).
  The database is signed for the GUID the guest reports. Files dropped in the
  drive's `Import` folder join the library at the next start or unmount, and
  files already in the library keep their names. A database made by iTunes,
  Finder or another tool, or one that lists tracks outside
  `iPod_Control/Music`, is left alone until you sync. AAC audio is decoded
  with the system's AudioToolbox. Use **Device > Drive & Folder Sync > Change
  Location…** to keep vPod's files in a chosen folder or removable drive. vPod
  creates and owns only `<location>/.vpod-store/{vpod-owned,drive,library.manifest}`;
  other files in that location stay byte-for-byte untouched and join the
  library as read-only media. A foreign `.vpod-store` is refused.
- **Extensions and Get More**: the app seeds the bundled RepriseOS extensions
  once and leaves out the ones listed in `excluded-extensions.txt` (Y2 hardware,
  YouTube Music, online updates and others that need Iridium). In the direct
  build, Device > Get More (Cmd+G) installs and removes extensions, games and
  apps from the RepriseOS catalog, with their dependencies. The top control bar
  carries a **+** button between the firmware pill and Audio that opens the
  same Get More menu; it is shown only when the guest firmware supports Get
  More (RepriseOS in the direct build) and is disabled while the Finder drive is
  mounted. Removed and
  excluded extensions go to `Reprise/Extensions.removed` and stay removed;
  their app rows go to `Reprise/Apps.removed` or `Games.removed`. An extension
  you installed yourself is kept, and a different `reprise.bin` found on the
  drive is saved in `.vpod/backup`. `VPOD_RADIO_CTL`
  (`vpod-host-ctl`), `VPOD_INSTALL_CTL` (`vpod-install-ctl`) and
  `VPOD_LIBRARY_CTL` (`vpod-library-ctl`) answer the runner's host requests.
- **Calendars (.ics)**: **Device > Sync Calendars from Mac…** reads events from
  the last year through the next two years (up to 5000, recurring occurrences
  expanded) through EventKit and writes `Calendars/vPod.ics` on the vPod drive;
  **Device > Import Calendar (.ics)…** validates a local `.ics` file and copies
  it to `Calendars/<name>.ics`. Both items are also in the right-click Quick
  Menu. The guest is stopped while the drive changes and restarted after; a
  Finder-mounted drive is refused. The iPod Classic Calendars app reads
  `Calendars/*.ics` (see `docs/CALENDARS.md`; `test-calendar.sh` checks the
  drive commands).
- **Trackpad Wheel Mode (standard on supported Macs)**: the app detects a
  Force Touch / multitouch trackpad through IOKit
  (`AppleMultitouchTrackpadHIDEventDriver` / `AppleMultitouchDevice`;
  `ActuateDetents = 1` marks Force Touch) and regular HID mice (Generic
  Desktop mouse interfaces that are not the internal SPI trackpad/keyboard).
  On a Mac with a supported trackpad, clicking inside the iPod body captures
  the trackpad QEMU-style: the top-bar pill becomes **Press any key to
  release**, and the trackpad drives the wheel (drag in a circle to turn it,
  click Select/Menu/Next/Play/Pause/Prev, two or more fingers press the
  buttons under them as a combo, press-and-hold holds the button down).
  - **Trackpad only**: the pointer is locked and hidden, and restored on
    release.
  - **Mouse + trackpad connected**: the cursor stays visible and free for the
    desktop. The mouse keeps full pointer control and clicks (a mouse click in
    the iPod body stays an ordinary click; a mouse right-click opens the Quick
    Menu); trackpad fingers drive the wheel and only freeze the pointer while
    fingers are down, so lifting them hands the cursor back to the mouse. A
    local `.gesture` monitor forwards every trackpad gesture event vPod
    receives to the wheel, so touches the system delivers to vPod still drive
    the wheel when the pointer has left the vPod window. The pointer freeze
    refreshes on each touch and lifts 0.35 s after the last finger activity
    even if fingers rest on the pad, so resting fingers never hold the cursor
    away from the mouse.
  - **Sticky mouse detection and reactive hand-back**: the IOKit probe can
    miss a mouse whose USB receiver is asleep or whose Bluetooth link is not
    connected yet (seen on this MacBook Air: `mice 0` while the Logitech
    receiver slept). Once a mouse has been seen, capture stays in
    shared-cursor mode, the probe is re-run when a capture starts, and if a
    real mouse event (pointer move, click, drag) arrives during a
    hidden-cursor trackpad capture, vPod immediately re-associates and unhides
    the pointer, restores its pre-capture position, and keeps the trackpad
    captured with the cursor shared. Touch-subtype mouse events (AppKit's
    copies of trackpad touches) never trigger this.
  - **Release**: any key (Esc), right-click for Mouse Lock, **15 s without
    trackpad input or mouse input into vPod** (auto-release, so a forgotten
    capture never lingers), or when vPod loses focus (switching apps with a
    hidden cursor never strands it; a reserved trackpad is the exception and
    stays captured). A fresh click recaptures.
  - **Reserve the trackpad for vPod (background)**: on macOS, trackpad touches
    and scrolls are delivered only to the focused app, and no API gives a
    background app another app's trackpad input without **Accessibility**
    (an event tap receives zero events when the process is not trusted —
    verified on this Mac; there is no permission-free background path). With
    this mode on and Accessibility granted, vPod installs an active HID-level
    event tap that swallows trackpad-generated events (indirect-touch gesture
    events, touch-subtype pointer events, and continuous trackpad scrolls
    while fingers are down) and feeds them to the wheel, while real mouse
    events and the keyboard pass through to whichever app is focused. The
    pointer is never warped, disassociated or hidden, focus loss does not
    release the reservation, the top-bar pill reads **Press Esc to release**,
    Esc is swallowed globally to release (other keys keep reaching the focused
    app), and the 15 s idle auto-release still applies. The setting
    (`vpod.reserveTrackpad`) defaults on where Accessibility is already
    granted; otherwise it defaults off and enabling it (Settings popover,
    Device menu, Quick Menu) asks macOS for Accessibility and explains the
    System Settings › Privacy & Security › Accessibility path. Without
    Accessibility, trackpad capture keeps working while vPod is the active
    app only. Verified live on this MacBook Air: the tap installed from a
    trusted launch, trackpad-subtype events were swallowed and real-mouse
    events passed through while Finder was focused, and Esc released the tap;
    forwarding of a physical two-finger gesture was not exercised on hardware
    (the swallow/pass rule is unit-tested). On Windows the same mode maps to
    Precision Touchpad HID collections read through Raw Input (`WM_INPUT`,
    no permission prompt) plus a low-level mouse hook to swallow
    touchpad-generated pointer events; on Linux it maps to the touchpad's
    evdev node (`/dev/input/event*`, usually via an input-group/udev rule)
    with `EVIOCGRAB`/uinput filtering, noting Wayland compositors restrict
    global grabs. Details in the VPOD-12 comms design note.
  Mouse clicks never capture the pointer by default.
  **Capture Trackpad on Click** (Device menu, Quick Menu, Settings popover) is
  the persisted opt-out (`vpod.trackpadWheelMode`); it defaults on for every
  Mac with a supported trackpad except **MacBook Neo** (`hw.model Mac17,5`),
  where it is off by default but selectable. **Mouse Lock on Click** (opt-in,
  `vpod.mouseLock`) captures a regular mouse instead: moving it moves a virtual
  finger around the wheel, click presses the button under it, and any key or
  right-click releases. Magic Mouse has no indirect touches, so it is treated
  as a mouse (use Mouse Lock or the normal pointer). Device > Trackpad Wheel
  Mode (Cmd+T) still captures the trackpad on demand.
- **Direct touch (touchscreen MacBook Pro, Sidecar on macOS 27)**: direct
  touches arrive only through gesture recognizers, so the iPod body hosts
  `VpodDirectTouchWheelRecognizer` (`allowedTouchTypes = [.direct]`). Touching
  the drawn wheel and dragging in a circle turns it with the same 3.75° per
  raw count / 0..95 -> 0..119 `@xx` contract as the iOS and Android hosts; a
  tap selects (center or off-wheel) or clicks the ring sector under the finger,
  resting 0.5 s holds the button, and two fingers hold a combo. AppKit's
  emulated mouse copies of a direct touch are ignored so they never trigger
  Trackpad Wheel Mode. Built and unit-tested on this MacBook Air, which has no
  touch display or Sidecar iPad; live touch delivery is not verified here.

## Build flavours

From the same codebase:

```sh
# Direct / Sideload flavour (default: RepriseOS + Classic OS + Rockbox forks)
./platform/macos/build.sh
./platform/macos/run-poc.sh

# App Store compliant flavour (Rockbox-branded + Developer Menu zip installers)
VPOD_STORE_BUILD=1 ./platform/macos/build.sh
```

In `VPOD_STORE_BUILD=1`, no proprietary firmware, Reprise extensions, game
catalog or games are bundled; the online downloader/updater is disabled and
refuses requests. The **Developer Menu** provides **Install Firmware Zip…**
(detects decrypted OSOS 2.0.5 firmware files or Rockbox forks) and **Reprise
Games…** (installs local click-wheel game zips into `/Reprise/Games` or
`/Reprise/Apps`, or `/iPod_Control/Games_RO` for other bundles).

The macOS build is a universal binary (`arm64` + `x86_64`) with a macOS 13.0
(Ventura) deployment target. Set `VPOD_UNIVERSAL=0` to build only this Mac's
architecture.

`./platform/macos/build.sh` also builds a movable `platform/macos/.build/vPod.app`
and `platform/macos/.build/vPod-macOS-universal-0.10.0.dmg` (set `VPOD_VERSION`
for another version, or `VPOD_BUILD_DMG=0` to skip the image). The app carries
the runner, staged firmware, helper scripts, and offline firmware tools in
`Contents/Resources/vpod`; it does not need the checkout after launch. Point
`VPOD_ROOT` at a checkout to override the bundled resources. The preview app is
ad-hoc signed, not notarized: right-click it and choose Open, or clear the
download quarantine with
`xattr -dr com.apple.quarantine /Applications/vPod.app`.

Requirements on macOS: Command Line Tools (`swiftc`, `cc`), Python 3,
`dosfstools`, `mtools`, and `ffmpeg` (`brew install dosfstools mtools ffmpeg`).

Release builds ship alongside Iridium Full releases on
`ryan-specter/y2linux-vpod` while firmware-specific Y2/Y1 repositories stay as is.

## Controls

- **Click Wheel**: circular mouse/trackpad drag (`3.75 deg`/raw count, 96 per
  turn, exact `0..95 -> 0..119` mapping), two-finger trackpad scroll, ring
  clicks (`MENU`, `Prev`, `Next`, `Play/Pause`), and center button (`Select`).
  Haptics fire exclusively from guest piezo `FRAMEOUT_EVENT_CLICK` events (no
  local synthetic ticks), so list ends, Cover Flow, games, and keyboard bounds
  stay quiet when the guest stops clicking.
- **Trackpad Wheel Mode**: on a Mac with a supported trackpad, click inside
  the iPod body and the trackpad is captured at once: move one finger in a
  circle to turn the wheel, click to press the button under it (press-and-hold
  holds it down). Once a finger is scrolling, crossing the center Select zone
  keeps turning the wheel; a tap or click that starts on the center still
  selects. Trackpad Wheel Mode works on Force Touch and non-Force Touch
  multitouch trackpads (default on except MacBook Neo; the setting is always
  available). A multi-finger click presses the buttons under all fingers
  together on both kinds of trackpad, so three fingers on three button spots
  and a click hold all three buttons. With a mouse connected the cursor stays visible and free for
  the desktop: the mouse moves and clicks normally while the trackpad turns
  the wheel, and trackpad fingers only freeze the pointer while they are down
  (trackpad-only Macs keep the QEMU-style hidden cursor; a real mouse event
  during that hidden-cursor capture hands the cursor back at once). Capture
  releases on any key (`Esc`), after 15 s with no trackpad input and no mouse
  input into vPod, or when vPod loses focus; a fresh click recaptures. Device
  > Trackpad Wheel Mode (`Cmd+T`) captures the trackpad on demand; turn
  **Capture Trackpad on Click** off to stop clicks from capturing (MacBook
  Neo is off by default). **Mouse Lock on Click** captures a regular mouse the
  same way; any key or right-click releases it. **Reserve the Trackpad for
  vPod (background)** (Accessibility) keeps the trackpad on vPod while other
  apps stay focused: mouse and keyboard stay free, the cursor is never
  hidden, and Esc releases.
- **Button combos in Trackpad Wheel Mode**: put two or more fingers on the
  trackpad and press it down. Each finger holds the button under it: middle
  is Select, top Menu, bottom Play/Pause, left Prev, right Next. For Menu +
  Select, place one finger in the middle and one above it. The buttons stay
  held, and tinted on the wheel, until you let go. Leaving the mode, losing
  focus, a cancelled touch or a stopped guest also releases them. A
  two-finger press does not open the Quick Menu in this mode. Limits: macOS
  keeps its three- and four-finger swipes and pinches (Mission Control,
  switching desktops, Show Desktop), so hold those fingers still or turn the
  gestures off in System Settings > Trackpad. With Three Finger Drag on,
  moving three fingers counts as a press. A thumb resting on the trackpad
  counts as a finger. The runner passes the held buttons to the guest but
  does not emulate the hardware reset of a long Menu + Select hold; use
  `Cmd+R` to restart. Not yet tried on a physical trackpad.
- **Keyboard**: `W`/`S` or `Up`/`Down` (wheel), `A`/`D` or `Left`/`Right`
  (Prev/Next), `Enter`/`Return` (Select), `Space` (Play/Pause),
  `Backspace`/`Escape` (Menu/Back), `Option+H` (Hold Switch),
  `Cmd+R` (Restart), `Cmd+M` (Mount/Unmount Finder Drive), `Cmd+Q` (Quit).
- **Isolated agent instance**: `./platform/macos/agent-instance.sh start` launches
  a separate vPod Mac instance with its own data folder
  (`/tmp/vpod-mac-agent` by default) and its own virtual drive; `stop` or
  `status` manage it.

## Verification

Run the automated host self-check:

```sh
./platform/macos/test-macos-host.sh
# Only the folder drive safety check (no guest):
./platform/macos/test-drive-safety.sh
# Only the memory check of the runner bridge (stand-in runner):
./platform/macos/test-bridge-memory.sh
# Only the trackpad button combo check (synthetic touches, no guest):
./platform/macos/test-trackpad-combo.sh
```

Evidence screenshots and runtime telemetry are recorded in
`docs/evidence/2026-12-29-macos-simulator/`.

## CPU engine and portability notes

On macOS arm64, the runner uses the shared `firmware/runner` Classic machine
(interpreter or ARM64 JIT when enabled). Performance (Augmented, default) sets
96 MB guest RAM with paravirtualized fast paths enabled; Accurate mode sets
64 MB stock RAM with `PODIUM_NO_PV=1` and `VPOD_VPU=1`.
