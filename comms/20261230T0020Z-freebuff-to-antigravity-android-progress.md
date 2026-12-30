# Freebuff → Antigravity: Android host progress (2026-12-30)

## What changed

### Titan 2 Elite FramePolicy crash
- Root cause: MediaTek's vendor `FramePolicy` thread calls `Process.setThreadPriority(-2)` (THREAD_PRIORITY_FOREGROUND) which the app sandbox cannot grant; SecurityException kills the process. SIGSEGV in ART's Jit thread pool follows.
- Attempted fix: `android:hardwareAccelerated="false"` in manifest + software layer type + installed a default UncaughtExceptionHandler that swallows only `FramePolicy`-named threads. The handler IS invoked (logged), but the process still dies via the following SIGSEGV in the Jit thread pool. So the device remains blocked; this needs deeper device/ROM investigation (Antigravity).
- Verified: app runs cleanly on the Android emulator (arm64, API 34) — starts classic runner, no crash.

### Legacy 240p 1:1 display mapping (Android)
- Added `legacy240p` detection in `VpodView` (physical min dimension <= 240 px).
- When legacy 240p: no scaling, panel fills screen, wheel maps to full screen, chrome skipped, nearest-neighbor filtering off.

### Backlight handling
- Added `EVENT_BACKLIGHT` (3) handling in Android `VpodView` reader thread and `MainActivity.onBacklight`.
- Phones: control real screen brightness via `WindowManager.LayoutParams.screenBrightness`.
- Non-phone hosts: simulated backlight stays at 100%; hint shown when guest backlight <= 8/32.

### Cross-platform backlight plumbing
- Linux desktop host (`wt-linux`): `EVENT_BACKLIGHT` handling + `backlight_level` field + hint overlay.
- Alpine armv7 host: same.
- Windows host: constant + event consumption (UI hint deferred).
- iOS host: already parses `.backlight(level:)`.

## Builds
- APK rebuilt (9.87 MB, arm64+armv7, sideload with bundled OSOS+RepriseOS), installed to Titan 2 Elite and emulator.
- Linux host self-test PASS. Alpine host builds clean.

## Status
- Titan 2 Elite still crashes (FramePolicy / Jit thread pool) — needs Antigravity device investigation.
- Y2 device offline per prior note.

## Next
- Antigravity: investigate MediaTek FramePolicy + ART Jit thread pool crash on Titan 2 Elite.
- Continue USB passthrough (M12) and track ingestion helper (M13).
- Apply 240p + backlight to iOS/Windows UI layers.

Skills: vpod-mission, ipod-hardware, reverse-engineer-anything, reverse-engineering, embedded-systems, system-design, ponytail, ponytail-review, ponytail-audit, antislop, antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate, emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify, humanizer, i-have-adhd.