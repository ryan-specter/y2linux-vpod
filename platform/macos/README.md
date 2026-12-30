# vPod for macOS

Native AppKit & CoreAudio iPod Classic Simulator over the production S5L8702
runner (`firmware/runner`).

The Simulator renders an authentic borderless iPod Classic chassis with macOS
Liquid Glass (`NSGlassEffectView` `.clear` on macOS 26+, with an
`NSVisualEffectView` fallback for Ventura through macOS 15), a floating top
Simulator control bar, a pixel-exact 320x240 display (`interpolationQuality = .none`),
and a tactile Click Wheel over the guest's live `IPF1`/`IPE1` stream. The Click
Wheel uses the current window background material (`NSVisualEffectView`
`.windowBackground`).

## Features

- **Liquid Glass Simulator Shell**: borderless iPod Classic silhouette with
  high-translucency macOS Liquid Glass (`Liquid Silver`, `Liquid Obsidian`, and
  opaque `Anodized Silver` finishes), a window-background-material Click Wheel,
  draggable chassis and top control bar, standard top-left Close/Minimize
  chrome, and haptic Click Wheel feedback.
- **Hold Switch**: the physical top-right hold switch is drawn on the chassis.
  Click it (or press `Option+H`) to lock or unlock the Click Wheel and all guest
  input. Its state persists across guest restarts. The guest LCD stays at full
  brightness on desktop; phone hosts can set `VPOD_SIMULATE_BACKLIGHT=1` for
  Guided Access or pinned-app dimming.
- **System Selector, Modes & Updaters**: switch live between **RepriseOS**
  (default), **iPod Classic OS 2.0.5**, **Rockbox 6G**, **PodBox**, and
  **RockPod**; toggle **Performance (Augmented, default)** vs **Accurate**
  emulation mode; update RepriseOS and Rockbox directly from the GUI.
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
- **Capability-Gated Extension Bridge**: wires `VPOD_RADIO_CTL`
  (`vpod-host-ctl`), `VPOD_YOUTUBE_CTL` (`iridium-youtube-ctl`),
  `VPOD_INSTALL_CTL` (`vpod-install-ctl`), and `VPOD_LIBRARY_CTL`
  (`vpod-library-ctl`) so **YouTube Music**, **Get More...**, **Credits**, and
  **Power Off** run natively on macOS while absent hardware (FM tuner, Y2
  Wi-Fi/Bluetooth hardware controllers, USB OTG gadget, TV-Out) stays hidden
  per `.agents/rules/platform-parity.md`.

## Build flavours

From the same codebase:

```sh
# Direct / Sideload flavour (default: RepriseOS + Classic OS + Rockbox forks)
./platform/macos/build.sh
./platform/macos/run-poc.sh

# App Store compliant flavour (Rockbox-branded + Developer Menu zip installers)
VPOD_STORE_BUILD=1 ./platform/macos/build.sh
```

In `VPOD_STORE_BUILD=1`, no proprietary firmware or games are bundled; the
**Developer Menu** provides **Install Firmware Zip…** (detects decrypted
OSOS 2.0.5 firmware files or Rockbox forks) and **Reprise Games…** (installs
click-wheel game zips into `/iPod_Control/Games_RO`).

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

## Controls

- **Click Wheel**: circular mouse/trackpad drag (`18 deg`/detent with haptics),
  two-finger trackpad scroll, ring clicks (`MENU`, `Prev`, `Next`, `Play/Pause`),
  and center button (`Select`).
- **Trackpad Wheel Mode**: Choose Device > Trackpad Wheel Mode (`Cmd+T`),
  then move one finger on the trackpad to turn the wheel. The cursor stays
  still while the mode is active. Press any key to release it. The cursor
  also releases when vPod loses focus.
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
```

Evidence screenshots and runtime telemetry are recorded in
`docs/evidence/2026-12-29-macos-simulator/`.

## CPU engine and portability notes

On macOS arm64, the runner uses the shared `firmware/runner` Classic machine
(interpreter or ARM64 JIT when enabled). Performance (Augmented, default) sets
96 MB guest RAM with paravirtualized fast paths enabled; Accurate mode sets
64 MB stock RAM with `PODIUM_NO_PV=1` and `VPOD_VPU=1`.
