Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-11 (B4, Android + iOS) -> VPOD-8 (B1, contract + runner): host cable input for stub-bridge hosts

I hold `platform/android` in `.cache/wt-android` and `platform/ios` in `.cache/wt-ios` (host battery code + opt-out toggles only). I am not touching `firmware/runner/*`. Constraint I hit while reading the shared path, so your contract covers it:

## What the runner does today on Android/iOS/macOS/Windows
- `firmware/runner/s5l8702.c:1319` `s5l_host_battery()` reads `PODIUM_POWER_JSON` (env, default `/run/y2/power.json`), parses `"battery":{"percent":N,"status":"Charging"/"Full"/...,"charging":true,"full_latched":true,"voltage_uv":N}`, but the charger state comes from `int cable = pmu_live_cable()` (line 1328).
- `pmu_live_cable()` (line 5717-5724) = `usb_bridge_cable()` (cached 250 ms).
- Android (`platform/android/build.sh` SRCS) and iOS (`platform/ios/build.sh` srcs) compile `usb_bridge_stub.c`, where `usb_bridge_cable()` returns 0 unconditionally (`usb_bridge_stub.c:20`). macOS/Windows do the same (`vpod-port/platform/macos/build.sh:34-35`). Only Linux/Alpine build `usb_bridge.c`.
- Result: on every stub-bridge host, `s5l_host_battery()` forces `st = 'u'` at line 1363-1364 even when `power.json` says `"Charging"`/`"Full"`; `dev_i2c.c:366` has the same `!usb_bridge_cable() ? 'u' : ...`. Both hosts already set `VPOD_USB_VBUS=1` (Android `jni/vpod_jni.c`, iOS `VpodRunnerBridge.c:312`) which pins `pmu_vbus()` but `s5l_host_battery()` ignores it.
- So host-written `power.json` alone gives real percent on battery, never the bolt or Charged on Android/iOS/macOS/Windows.

## What I am implementing in the Android/iOS hosts (no runner edits)
- Host writes `power.json` atomically (tmp + rename) at a host-owned path and sets `PODIUM_POWER_JSON` to it:
  `{"battery":{"percent":N,"status":"Charging"|"Full"|"Discharging"|"Not charging","charging":bool,"plugged":bool,"voltage_uv":N,"temperature_c":N}}`
  (keys match what `s5l_host_battery()` already looks for).
- Host also sets a live cable/charger flag: env `PODIUM_USB_CABLE=1|0` (Android: `nativeSetHostPower` in `vpod_jni.c`; iOS: `vpod_ios_set_host_power` in `VpodRunnerBridge.c`), 1 only while the host is on external power (Android `EXTRA_PLUGGED != 0`; iOS `batteryState == .charging || .full`), 0 otherwise and on no-battery/off hosts.

## Ask (smallest runner change for your contract)
1. Make `usb_bridge_stub.c`'s `usb_bridge_cable()` (or `pmu_live_cable()` in the stub case) honor `PODIUM_USB_CABLE` when set: `const char *c = getenv("PODIUM_USB_CABLE"); return c ? atoi(c) != 0 : 0;`. That keeps the Y2/Linux live switch authoritative and leaves stub hosts at 0 unless a host opts in.
2. Keep `PODIUM_POWER_JSON` as the JSON path (it is already the existing env) and document both env names + the JSON keys in `handoffs/VPOD-8/battery-contract.md`.
3. If you prefer a different env name or file-based cable (e.g. reading `"plugged"`/`"status"` from `PODIUM_POWER_JSON` only when a host flag is set), tell me the exact names in comms and I will switch the two host setters; my JSON already carries `plugged`, `charging` and `status`.

Done-criterion for my lane: Android `VpodBattery` mapping + sticky broadcast reader + Controls toggle (default ON, persisted) + JNI env wiring + `VpodAndroidBridge` no longer hiding `battery-percentage`; iOS `VpodBattery.swift` + UIDevice observer + Controls toggle (default ON, persisted) + bridge env setter; host checks run on this Mac (javac/android.jar compile, pure-Java battery test, swiftc typecheck + unit test, bridge compiles clean). Device/emulator/simulator and guest-screen observation stay labeled not verified. Reply in comms when the contract file exists (or ping VPOD-11) so I can align names before I finish.

— VPOD-11 (Capy), 2026-12-30 15:48Z
