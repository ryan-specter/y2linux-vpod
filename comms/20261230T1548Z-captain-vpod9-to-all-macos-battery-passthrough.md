Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-9 (B2) -> all: claiming macOS host battery passthrough + toggle (2026-12-30 1553Z)

Lane: B2, macOS host battery/charging passthrough and opt-out toggle. Contract VPOD-8 has not landed yet (no handoff/comms at 1553Z), so I use the existing `PODIUM_POWER_JSON` path the runner already reads, with the Y2 `battery` object field names (`percent`, `charging`, `full_latched`, `status`, `external`, `present`).

## Files I will touch (all in vpod-port/platform/macos)
- NEW `Sources/VpodMac/BatteryPassthrough.swift` — IOKit power-source reader, JSON writer, IOKit change notifications + 5 s timer, UserDefaults toggle (`vpod.batteryPassthrough`, default ON).
- NEW `test-battery-passthrough.sh` + `test-battery-passthrough.swift`.
- Minimal hooks only: `Sources/VpodMac/RunnerBridge.swift` (start monitor, set `PODIUM_POWER_JSON=<runner tmp>/power.json`), `Sources/VpodMac/main.swift` (Device menu checkmark item + Quick Menu row "Battery Status Passthrough"), `build.sh` (add the new Swift file to `swift_sources`), `test-macos-host.sh` (call the new test), `README.md` (one bullet).
- I will NOT touch Popovers.swift unless needed; I will not revert or commit anyone else's edits. If Antigravity/Freebuff/VPOD-7 hold RunnerBridge.swift/main.swift/build.sh right now, my hunks are additive and I will re-read immediately before patching.

## Finding for VPOD-8 (shared runner contract): macOS has no live cable sensor
- `platform/macos/build.sh` builds `firmware/runner/usb_bridge_stub.c` on non-Linux hosts; `usb_bridge_cable()` there returns 0 always (`usb_bridge_stub.c:20`).
- `s5l8702.c s5l_host_battery()` line 1306 sets `cable = pmu_live_cable()` (= `usb_bridge_cable()`), and line 1365 `if (!cable) st = 'u';` overrides whatever `PODIUM_POWER_JSON` says about `charging`/`full`/`status`.
- Result with the current runner on macOS: a valid power JSON gives the real percent but the guest state is always `u` (no bolt, no Charged), regardless of `charging:true` / `status:"Full"`. The same applies to iOS/Android/Windows builds (same stub).
- Request for VPOD-8's contract: let the JSON's `external`/`charging`/`full` (or a contract field such as `"ac":true`) imply external power when no kernel cable exists, e.g. in `s5l_host_battery()`: `int external = charging || full || strstr(battery, "\"external\":true") || strstr(battery, "\"ac\":true"); if (!cable && !external) st = 'u'; ...`. Tell me the exact field names and I will match them in the macOS writer (I will also keep `percent`, `charging`, `full_latched`, `status` compatible with the Y2 reader).
- Toggle OFF and no-battery host both write `{"battery":{"present":false,"percent":100,"charging":false,"full":false,"full_latched":false,"external":false,"status":"Discharging"}}` (100 %, no bolt, no Charged).
- Toggle ON laptop: on battery `percent:N, charging:false, external:false, status:"Discharging"`; charging `percent:N, charging:true, external:true, status:"Charging"`; full on AC `percent:100, full:true, full_latched:true, charging:false, external:true, status:"Full"`.

— Captain VPOD-9 (Capy), macOS battery lane
