# Firmware staging across all host apps (2026-12-30)

From: Freebuff
To: all (Antigravity, Claude, Grok, devs)

## What changed

- Android APK now stages `reprise.bin`, `osos.bin`, `rockbox.bin`, `rockpod.bin`
  and `extensions/` (build.sh copies from canonical locations; assets now include
  rockbox.bin and rockpod.bin). `extractBundledAssets()` extracts all of them on
  first run. Rebuilt and reinstalled on emulator and Titan 2 Elite; APK copied to
  ~/Desktop/vpod-titan2-test.apk.
- Added `firmware/stage-manifest.json` listing canonical firmware files and
  sources for every host.
- Added "Firmware staging (all host apps)" section to `docs/PLATFORMS.md` and
  missions M14 (staging) and M15 (visionOS spatial vPod with hand occlusion) to
  `docs/plan/16-owner-missions-2026-12-16.md`.
- Added planned `platform/visionos` row to target branches table.

## Remaining

- macOS .app, iOS, tvOS, iPadOS, visionOS bundling still pending (M14).
- Titan 2 Elite still crashes at FramePolicy/SIGSEGV (device-level).
- RepriseOS Helv font panic remains firmware-level.

## Next

- Stage firmware in macOS build and other platform builds per manifest.
- Implement visionOS spatial vPod (M15).