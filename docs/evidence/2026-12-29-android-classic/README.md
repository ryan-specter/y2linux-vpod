# Android Classic host PoC (2026-12-29)

Host: macOS 27.2 arm64. Emulator: Android 14 (API 34),
`system-images;android-34;default;arm64-v8a`, Pixel 5 AVD, headless with
Hypervisor.framework.

## What was run

```sh
./platform/android/build.sh
adb install -r platform/android/.build/vpod-debug.apk
adb shell mkdir -p /sdcard/Android/data/org.vpod.classic/files
adb push firmware/guest/classic-2.0.5/reprise.bin \
    /sdcard/Android/data/org.vpod.classic/files/reprise.bin
adb push platform/macos/.build/disk.img \
    /sdcard/Android/data/org.vpod.classic/files/disk.img
adb shell am start -n org.vpod.classic/.MainActivity
```

The app started the runner on a native thread in its own process, no root and
no external executable. The runner log reached:

```text
s5l8702: loaded flat S5L8702 body (10632448 B main, 99064 B cfw, 237 trap words)
runner: S5L8702 cold boot at 08000000 (sp 00000000)
cpu: host interpreter, pc=08000000 cpsr=000000d3 sp=00000000
... presents 11 ...
```

## What was observed

- `frame.png`: `adb exec-out screencap` of the Classic Language / Welcome
  screen after the first-run full-screen tip was dismissed.
- `menu.png`: after a tap selected English, the real iPod main menu appeared
  in the panel.
- `swipe.png`: after `adb shell input touchscreen swipe 100 400 980 400 900`
  (a horizontal drag at the top of the screen, outside the panel), the
  selection moved from Photos to Podcasts. This is the full-screen wheel
  gesture path.
- `keys.png`: after W/S/arrow/Enter key events, the Extras > Clocks menu was
  open.
- `back.png`: after the Android Back key (`input keyevent 4`), the Extras
  submenu closed and the root menu showed Extras selected.

## What was not verified

- No physical Android phone was used; input was synthetic `adb` input.
- Audio, USB, FM radio, and a real square-ish phone layout were not tested.
- Android 4 / armeabi-v7a and JIT execution were not built or run; the arm64
  emulator ran the portable interpreter.
- No camera/microphone paired observation with a real iPod Classic was made.
