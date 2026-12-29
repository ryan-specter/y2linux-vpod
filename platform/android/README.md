# vPod for Android

Full-screen Android host for the shared iPod Classic machine (`firmware/runner`),
built as a dual-ABI APK (`arm64-v8a` + `armeabi-v7a`) without Gradle.

## Build and install

Requirements: Android SDK command-line tools, platform `android-34`,
build-tools `34.0.0`, NDK `26.1.10909125`, JDK 17.

```sh
export ANDROID_HOME=/opt/homebrew/share/android-commandlinetools
export JAVA_HOME=/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home
./platform/android/build.sh
```

Output: `platform/android/.build/vpod-debug.apk` containing:
- `lib/arm64-v8a/libvpodrunner.so` (portable interpreter)
- `lib/armeabi-v7a/libvpodrunner.so` (`-DVPOD_HOST_INTERP` W^X-safe interpreter)

## Controls & compact keyboard devices

Designed for both standard touchscreens and compact/keyboard phones (Clicks
Communicator, Unihertz Titan 2, Titan 2 Elite):

- Circular drag anywhere on the screen: wheel detents (`e`/`q`).
- Single tap anywhere: center Select (`\n`/`0`).
- Capacitive keyboard / trackpad / mouse omnidirectional scroll
  (`AXIS_VSCROLL`, `AXIS_HSCROLL`, `AXIS_RELATIVE_X`/`Y`): wheel detents.
- Hardware keyboard: `W/A/S/D`, arrows, Enter, Space, Backspace/Escape, volume
  up/down, media play/pause. Unassigned physical keypresses outside reserved
  system/modifier keys act as **OK/Select**.
- Android Back button or Back swipe: Menu/Back (`M`/`m`).

## Host features

- Top-right `vPod` pill opens controls:
  - System selector: **RepriseOS** (default), **Rockbox**, plus auto-detected
    `osos.bin`, `podbox.bin`, `rockpod.bin`.
  - Emulation mode toggle: **Performance** (augmented, default,
    `VPOD_CLASSIC_RAM_MB=96`) vs **Accurate** (`VPOD_CLASSIC_RAM_MB=64`).
  - Media folder / SAF sync hook (`ACTION_OPEN_DOCUMENT_TREE` on API 21+,
    `SyncDrop` directory fallback on older APIs).
  - Portable host extension bridges: **YouTube Music** (`iridium-youtube-ctl`)
    and **Get More** (`iridium-extension-catalog`). Absent hardware (FM radio,
    raw USB gadget) stays inactive via `nativeGetCapabilities()`.
- `AudioTrack` stereo 16-bit LE PCM output driven by `audio.fifo`, updating
  sample rate and gain from `IPE1` events (`EVENT_AUDIO_RATE`, `EVENT_VOLUME`).

## Minimum SDK / ABI constraints

- **Built here:** `minSdkVersion="21"` (Android 5.0+) for both `arm64-v8a` and
  `armeabi-v7a`. NDK r26 (`26.1.10909125`) dropped pre-API-21 sysroots.
- **Android 4.2 (API 17) / 4.0–4.4 (API 14–19):** requires an older NDK (r16b or
  r17c) with `armeabi-v7a` GCC/Clang sysroots and `-DVPOD_HOST_INTERP` plus
  avoiding API 19+/21+ calls (already guarded in `MainActivity.java`).
- **Legacy rooted Android 2.x (API 8–10):** requires NDK r10e (last GCC/API-8
  sysroot), Dalvik-safe Java 6 bytecode, `AudioTrack` deprecated constructor, and
  omitting `SYSTEM_UI_FLAG_*`. Not built here because those legacy toolchains are
  not installed on this host.

## Engine

Both `arm64-v8a` and `armeabi-v7a` currently use the portable interpreter
(`interp.c`, `-DVPOD_HOST_INTERP` on armv7) so untrusted Android app sandboxes
do not fail on W^X / `MAP_FIXED` low-address rules.
