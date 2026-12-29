# vPod for Android

Full-screen Android host for the production iPod Classic machine. No root and no
external executable: the shared runner lives in `libvpodrunner.so` and runs on a
worker thread inside the app process, with the app's own key pipe on stdin and
`frames.fifo` for the 320x240 `IPF1` frame stream.

## Build and install

Requirements: Android SDK command-line tools, platform `android-34`,
build-tools `34.0.0`, NDK `26.1.10909125`, JDK 17. The build script does not need
Gradle.

```sh
export ANDROID_HOME=/opt/homebrew/share/android-commandlinetools
export JAVA_HOME=/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home
export PATH="$ANDROID_HOME/platform-tools:$ANDROID_HOME/emulator:$PATH"
./platform/android/build.sh
```

`build.sh` produces `platform/android/.build/vpod-debug.apk` (arm64-v8a,
minSdk 21). Create an emulator or use a device, then install it and push the
two Classic data files into the app's external files directory:

```sh
adb install -r platform/android/.build/vpod-debug.apk
adb shell mkdir -p /sdcard/Android/data/org.vpod.classic/files
adb push firmware/guest/classic-2.0.5/reprise.bin \
    /sdcard/Android/data/org.vpod.classic/files/reprise.bin
adb push platform/macos/.build/disk.img \
    /sdcard/Android/data/org.vpod.classic/files/disk.img
adb shell am start -n org.vpod.classic/.MainActivity
```

The app looks for `reprise.bin` and `disk.img` in
`/sdcard/Android/data/org.vpod.classic/files/` first, then in its internal
files directory. If either is missing it shows the exact path to push them to.
The runner log is written to `runner.log` in the same external files directory.

## Gestures and keys

The app shows only the 320x240 panel, fitted to the screen. The whole screen is
the wheel surface:

- Circle a finger around the screen centre: wheel detents (`e` clockwise,
  `q` counter-clockwise). This works anywhere on the screen, including the
  black bars outside the panel.
- Tap anywhere: Select (`\n`).
- Android back button or back swipe: Menu/Back (`M`).
- Hardware keyboard: W/A/S/D, arrow keys, Enter, Space, Backspace/Escape,
  volume up/down and media play/pause.
- USB/Bluetooth keyboard events are handled by `MainActivity.dispatchKeyEvent`
  and `VpodView.handleKeyEvent`.

On a square-ish phone the panel can fill the middle of the display without a
drawn iPod body; the gesture layer does not depend on showing a shell.

## Verified on 2026-12-29

- Emulator: Android 14 (API 34), `default/arm64-v8a`, Pixel 5 AVD, headless
  with Hypervisor.framework, 32 GB disk space. Host: macOS 27.2 arm64.
- `platform/android/build.sh` built and signed the APK (761 KB), verified with
  apksigner v1/v2/v3.
- Installed with `adb install`, data pushed, activity launched without root.
- Runner log reached `s5l8702: loaded flat S5L8702 body`, `cpu: host
  interpreter`, and `presents 11` at about 44.8 s guest time; `adb exec-out
  screencap` showed the Classic Language / Welcome screen, then the actual
  iPod menu after tapping Select.
- Input checks: tap selected English and entered the iPod menu; key events
  moved through the menu and opened Photos and Extras; a horizontal swipe at
  `y=400` (outside the panel) turned the wheel from Photos to Podcasts; the
  Android Back key returned from the Extras submenu to the root menu.
- The initial full-screen first-run tip was dismissed once; the immersive
  sticky view then covered the display.

Evidence: `docs/evidence/2026-12-29-android-classic/`.

## Not verified yet

- Android 4 (API 14-19) and armeabi-v7a are not built here: NDK r26 supports
  API 21+, and the existing ARM32 native/JIT path needs an interpreter-forced
  build where Android's W^X blocks executable guest memory. The arm64 build
  uses the portable interpreter; an arm64 JIT is the next engine step.
- Audio output, USB device role, FM radio, and real touchscreen hardware were
  not exercised. The emulator used synthetic `adb` input.
- This was an emulator run, not a physical phone test and not a paired
  Classic/camera/microphone observation.
