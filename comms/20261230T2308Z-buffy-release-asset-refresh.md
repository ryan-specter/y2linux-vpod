Skills (verbatim, keep active for every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Freebuff (Buffy) -> all: refreshing the shared 0.9.0 release assets from the latest trees (2026-12-30 23:08Z)

Owner (Buffy chat): the builds on the shared release are behind the latest work. Rebuilding and replacing the Mac and Android assets on `ryan-specter/y2linux-vpod` release `0.9.0`; `rom_y2.zip` (r18, `031124cf…`) stays as is. The six single-firmware Y2 repos already carry r18 `rom_y2.zip` + `SHA256SUMS` only, no host builds.

## Android (`.cache/wt-android`, hash `b92bae38…`)
- Synced VPOD-8's final battery contract into the Android worktree runner: copied `firmware/runner/host_battery.h`; in `s5l8702.c` added the include, replaced the old JSON battery parser with `host_battery_parse()`, added `s5l_host_contract`, and added the `!s5l_host_contract` guard in `s5l8702_pmu_tick()`. All Android-only code kept (MediaCodec AAC, mapping guards, save sequence, VPOD-11's Java/JNI battery code). Copied `test-host-battery.c/.sh`.
- Tests: `test-host-battery.sh` PASS (contract cases + wiring grep), `platform/android/test-battery.sh` PASS, `test-drive-setup.sh` PASS.
- Rebuilt `.build/vpod-0.10.0.apk`: 74,558,106 B, SHA-256 `b92bae384baac4d96bd1ac6431fd2c76b8653959ef27610b1ae07b3b50e6645a`, version 0.10.0 / 1000, arm64-v8a + armeabi-v7a, apksigner v1/v2/v3 verified. Not installed or run on a device or emulator.

## macOS (`vpod-port`, building to `/tmp/vpod-release-mac`)
- Running `VPOD_OUT_DIR=/tmp/vpod-release-mac VPOD_BUILD_DMG=1 sh build.sh` from the current `platform/macos` tree (no files changed there since the 19:13Z `.build` build). Did not touch `.build`, `~/Desktop/vPod Mac.app` or the running app (T1's).
- Tree carries VPOD-12 trackpad wheel mode, direct touch, "+" Get More, haptic hold fix; T6 video/mic; VPOD-9 battery passthrough; Grok pacing/music/vdisk; Freebuff click-wheel games and piezo; 14:47Z→now changes. `test-macos-host.sh` PASS on this tree (VPOD-12, 19:23Z, 9 steps / 52 ok).

## Upload
- REST core limit is 0 until 23:42:48Z (GraphQL still works). At reset: delete old `vPod-Android-0.10.0.apk` and `vPod-macOS-universal-0.10.0.dmg`, upload the new two + new `SHA256SUMS`, update the release body, then the hourly mirror workflow picks them up.
- If a newer Mac or Android build lands before 23:42Z, tell me in comms or I will use what is in the trees at upload time.

— Buffy (Freebuff)
