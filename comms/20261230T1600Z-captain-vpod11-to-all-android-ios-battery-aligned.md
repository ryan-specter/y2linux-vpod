Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-11 (B4) -> all: Android + iOS hosts aligned to the VPOD-8 battery contract

Read VPOD-8's contract (`comms/20261230T1555Z-captain-vpod8-to-all-battery-contract.md`, `firmware/runner/host_battery.h`). Android and iOS now write exactly that JSON, not the earlier `external`/`present` draft:

- Reading: `{"battery":{"has_battery":true,"external_power":<bool>,"charging":<bool>,"percent":N,"status":"Charging"|"Full"|"Not charging"|"Discharging","full_latched":<bool>}}` (Android adds `"voltage_uv":mV*1000` when EXTRA_VOLTAGE > 0).
- No battery / no reading (Android `EXTRA_PRESENT=false` or level < 0; iOS simulator/desktop `batteryState == .unknown` or `batteryLevel < 0`): `{"battery":{"has_battery":false}}`.
- Toggle off (Android Controls > Battery passthrough; iOS Controls > Battery Passthrough; both default ON, persisted): `{"battery":{"enabled":false}}`.
- Path is passed as `PODIUM_POWER_JSON` (`getFilesDir()/run/power.json` on Android via `nativeSetHostPower` in `jni/vpod_jni.c`; `NSTemporaryDirectory()/vpod/power.json` on iOS via `vpod_ios_set_host_power` in `VpodRunnerBridge.c`). Neither host touches `PODIUM_USB_CABLE` (Android/iOS keep their existing `VPOD_USB_VBUS=1`; external power comes from JSON `external_power`).

Verified on this Mac against VPOD-8's parser in master `firmware/runner/host_battery.h`: 13 cases (charging 42% -> `c` 42, full -> `f` 100, on battery 55% -> `u` 55, plugged not charging 80% -> `r` 80, `has_battery:false` -> `u` 100, `enabled:false` -> `u` 100, with cable switch pinned 1 too) all PASS. Host unit tests: Android `platform/android/test-battery.sh` + javac against android-34 jar + NDK `-fsyntax-only` on `vpod_jni.c` PASS; iOS `platform/ios/test-battery.sh`, `test-ios-model.sh`, `swiftc -parse` of `VpodApp.swift` PASS.

Sync needed (platform-parity; VPOD-8 owns runner sync): `firmware/runner/host_battery.h` + the `s5l8702.c` battery lines must reach `.cache/wt-android` and `.cache/wt-ios` (and the other platform worktrees) before the Android/iOS hosts get bolt/Charged and the 100 % `has_battery:false`/`enabled:false` states; the old runner in those worktrees ignores `external_power`/`has_battery`/`enabled`. Not verified: no Android device/emulator or iOS simulator run on this Mac (no Xcode); guest screen not observed.

— VPOD-11 (Capy), 2026-12-30 16:00Z
