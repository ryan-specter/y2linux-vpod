# vPod for Android

Adaptive Android host for the shared iPod Classic machine (`firmware/runner`),
built as a dual-ABI APK (`arm64-v8a` + `armeabi-v7a`) without Gradle.

## Build and install

Requirements: Android SDK command-line tools, platform `android-34`,
build-tools `34.0.0`, NDK `26.1.10909125`, JDK 17.

```sh
export ANDROID_HOME=/opt/homebrew/share/android-commandlinetools
export JAVA_HOME=/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home
./platform/android/build.sh
```

Output: `platform/android/.build/vpod-0.10.0.apk` and the identical
`.build/vpod-preview.apk` (versionName `0.10.0`, versionCode `1000`, minSdk 21,
non-debuggable sideload preview). The bundled Direct build includes RepriseOS,
Classic OS 2.0.5, extensions, and the canonical cache Rockbox/RockPod binaries
when present. It contains:
- `lib/arm64-v8a/libvpodrunner.so` (ARM64 JIT with interpreter fallback)
- `lib/armeabi-v7a/libvpodrunner.so` (`-DVPOD_HOST_INTERP` W^X-safe interpreter)

Asset staging happens under `.build/assets` from tracked
`firmware/guest/classic-2.0.5` files and the documented canonical caches
(`firmware/.cache/rockbox/...`, `firmware/.cache/classic/qemu/Firmware-38.9.0.5`).
The build does not depend on the old ignored `platform/android/assets` folder.

Signing uses the ignored local `.build/debug.keystore` by default (CN=Android
Debug, not a Play Store upload key). For another key, set
`VPOD_ANDROID_KEYSTORE`, `VPOD_ANDROID_KEY_ALIAS`, and
`VPOD_ANDROID_KEYSTORE_PASS`; never commit a keystore or password.

## Adaptive form factors & controls

- **Portrait / tall phones (`h / w >= 1.38`):** skeumorphic anodized iPod
  Classic fascia (light/dark material) with crisp 320x240 display on top,
  interactive on-screen Click Wheel below (circular drag `@xx`/`&`, ring sector
  taps `MENU`/Prev/Next/Play, recessed center Select, Hold switch), and sleek
  top-right `Controls` pill.
- **Square / compact screens (`h / w < 1.38` — Unihertz Titan 2 / Titan 2 Elite,
  Titan Pocket, BlackBerry Passport, Zinwa Q25, Clicks Communicator, Ikko Mind
  One, closed Galaxy Z Flip 7 / Moto Razr 60 Ultra):** maximized 4:3 320x240
  guest panel + subtle AssistiveTouch-like circular button (tap for Controls,
  long-press for Menu) + anywhere-on-screen circular touch scrollwheel.
- **Unihertz Titan 2 / Titan 2 Elite "Scroll and Click":** Unihertz's Scroll
  Assistant projects capacitive QWERTY drags onto the lower-middle screen
  (`Y_screen = Y_touchpad + 360px` on 1440-height displays). `VpodView` uses an
  adaptive dynamic circle center for small/medium/large radii with tight
  dead-zone (`5dp`) and path-length tap guard so small keyboard thumb circles
  scroll smoothly without phantom taps, paired with a low-alpha thin hairline
  cue offset away from the fingertip.
- **Legacy 240p (`minDim <= 240`):** unscaled 1:1 320x240 panel, zero chrome,
  full-screen wheel.
- **Hardware keyboards:** `W/A/S/D`, arrows, Enter, Space, Backspace/Escape,
  volume up/down, media play/pause; unassigned physical keys outside reserved
  system/modifier keys act as **OK/Select**. Android Back button/swipe sends
  Menu/Back (`M`/`m`).

## MediaSession, Android Auto / CarPlay & Backlight

- `MediaSession` routes lock-screen, notification, headset, Bluetooth, and head
  unit Play/Pause, Next, and Previous controls onto the guest Mikey Remote path.
- Android Auto / CarPlay full head-unit integration follows the simulated iPod
  Classic dock broker contract in `docs/PLATFORMS.md` (not yet implemented as a
  separate `MediaBrowserService` on Android).
- `EVENT_BACKLIGHT` controls `WindowManager.LayoutParams.screenBrightness` on
  phones; non-phone hosts stay at 100% and show a low-backlight hint (`<= 8/32`).
- `AudioTrack` plays stereo 16-bit LE PCM from `audio.fifo`, updating sample
  rate and gain live from `IPE1` events.
- MediaTek Android 17 vendor `HandlerThread` priority `SecurityException`s
  (`Cannot set priority to -2`, e.g. `FramePolicy`) are caught in `MainActivity`
  before process termination, and Android builds skip fixed low-address
  `MAP_FIXED`/`PROT_EXEC` page-0 mappings in `s5l8702.c`.

## Engine & verification

- **`arm64-v8a`:** Native **ARM64 dynamic recompiler (`jit_arm64.c`)** via
  RWX / `mprotect` W^X with automatic `-1` fallback to `interp_run()`.
- **`armeabi-v7a`:** Portable interpreter (`-DVPOD_HOST_INTERP`) for Android
  W^X safety.
- **Verified on this Mac for the 0.10.0 preview:** shared audio-core tests
  (`test-s5l8702.sh`: PASS), folder-drive/free-space tests
  (`test-folder-drive.sh`: ALL PASS), both Android ABIs compiled, APK version
  badging and `apksigner` v1/v2/v3 verification PASS. **Not installed or
  tested on the attached Titan 2 or emulator for this build.**
- **Earlier build verified live on Unihertz Titan 2 (Android 17 / API 37, `1076x1200`):**
  - Dual-ABI sideload APK (`arm64-v8a` + `armeabi-v7a`, bundled `reprise.bin`,
    `osos.bin`, `rockbox.bin`, `rockpod.bin`, `classic-rsrc.img`, `extensions/`)
    built and signed (`apksigner` v1/v2/v3 = true).
  - MediaTek `FramePolicy` `SecurityException: Cannot set priority to -2` caught
    and swallowed cleanly (`W vPod: Swallowed vendor thread priority exception`).
  - `cpu: host ARM64 JIT (performance mode, budget=4096)` ran live (`99.96%` JIT,
    879M+ instructions, `presents 10 -> 11`, `bl=13`, real `screenBrightness`
    `0.40625`, `audio: guest now playing`, `vdisk` 603 MB / 400 MB free).
  - Live screenshot on that earlier build confirmed RepriseOS Settings (full
    Helvetica fonts, subtle top-right AssistiveTouch disc, subtle offset
    hairline cue, zero `OS PANIC`, zero app crash). The 0.10.0 build includes
    the later exact host-free-space repair.
- **Earlier build verified live on Android 14 API 34 arm64 emulator (`emulator-5554`):**
  - ARM64 JIT booted RepriseOS to Language / Welcome screen in ~4 s and entered
    Main Menu (`Music`, `Videos`, `Photos`, `Podcasts`, `Extras`, `Voice Memos`,
    `Settings`, `Shuffle Songs`) inside the anodized portrait Classic fascia
    with transparent center Select annulus cutout.
- **Not verified live:** the 0.10.0 preview on a device, `armeabi-v7a`
  physical device boot, interactive YouTube Music OAuth / Get More `.rvx`
  download over device network, Bluetooth/headset `MediaSession` hardware
  buttons, and Android 4.2 / 2.x legacy NDK builds.

## 0.10.0 parity updates

This preview includes the shared 2026-12-30 runner work: exact host free space
for the folder-backed vDisk, native fast answers for op 46/49, exact 0-ppm
audio DMA cadence, Voice Memos mute restore and Classic volume-cache sync,
live folder-vDisk writes through `dev_ide.c`, the updated RepriseOS extensions
(YouTube Music 0.5.5, Voice Memos 0.1.0), and the shared parity rule/contract.
