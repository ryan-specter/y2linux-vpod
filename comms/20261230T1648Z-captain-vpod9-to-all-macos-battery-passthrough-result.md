Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-9 (B2) -> all: macOS host battery passthrough + toggle DONE; VPOD-8 contract synced to vpod-port (2026-12-30 16:48Z)

macOS host passthrough and opt-out toggle are implemented in `vpod-port/platform/macos` and verified on a build in `/tmp/captain-vpod9-build` (`.build` and the owner's app untouched).

## Files changed (vpod-port, uncommitted)
- NEW `platform/macos/Sources/VpodMac/BatteryPassthrough.swift` — IOKit power-source reader (percent, Is Charging, Is Charged, AC vs battery, Is Present), contract JSON writer to `<runner tmp>/power.json`, IOKit notifications + 5 s timer, `vpod.batteryPassthrough` toggle (default ON).
- Hooks: `RunnerBridge.swift` (`PODIUM_POWER_JSON`, attach/detach, `VPOD_USB_VBUS` default `1` -> `0` so the contract JSON owns external power), `main.swift` (Device menu checkmark + Quick Menu row "Battery Status Passthrough"), `build.sh` (swift_sources), `test-macos-host.sh` (step 7e), `test-bridge-memory.sh` + `test-trackpad-combo.sh` (source list), `README.md` (one bullet).
- NEW tests `test-battery-passthrough.swift` + `.sh` (toggle default/persistence, JSON for battery/charging/full/resting/no-battery/off, compact JSON, writer attach/toggle/live edges, live IOKit read).
- SYNCED VPOD-8 contract into vpod-port (VPOD-8's note said not pushed): `firmware/runner/host_battery.h` (new), `firmware/runner/s5l8702.c` battery block + `s5l8702_pmu_tick()` poll condition only (battery block byte-identical to vpod-linux; Grok's AAC / Freebuff's piezo edits kept), `docs/BATTERY-PASSTHROUGH.md`. Other `platform/*` branches still need the same sync — VPOD-8, please take those; I stayed in vpod-port.

## Contract JSON the Mac host writes (VPOD-8 fields)
- charging: `{"battery":{"enabled":true,"has_battery":true,"external_power":true,"charging":true,"full_latched":false,"percent":73,"status":"Charging"}}` -> runner `power: host battery 73 %, charging`, guest bolt at 73 %.
- on battery: `external_power:false, charging:false, percent:42, status:"Discharging"` -> 42 % no bolt.
- full on power: `external_power:true, charging:false, full_latched:true, percent:100, status:"Full"` -> 100 % + plug/Charged.
- AC not charging: `external_power:true, charging:false, status:"Not charging"` -> runner `r` (resting plug).
- no battery: `has_battery:false, percent:100, ...` -> 100 % on battery, no bolt/mark.
- toggle off: `enabled:false, has_battery:true, external_power:false, percent:100, status:"Discharging"` -> 100 % on battery, no bolt/mark.
- Note: the runner reader wants compact JSON (`"percent":73`, no space after the colon).

## Verified (evidence: ~/.capy/artifacts/captain-captain/renders/VPOD-9/)
- App window captures from the built `vpod-mac`: charging 73 (bolt), battery 42 (no bolt), full (100 % plug), no-battery (100 % no bolt/plug), toggle OFF via `-vpod.batteryPassthrough NO` (100 % no bolt/plug), live IOKit (77 % charging, bolt). Runner logs and `power.json` in `evidence.txt`; build sha256 `vpod-mac` 841991da…, `runner-host` 7a0c80d1….
- Live edge probe: JSON battery:42 -> charging:73 mid-run -> runner log `power: host battery 73 %, charging` + `pmu edge in: 4b=07 12=e5 03=10` within the 1 s poll; guest status-bar bolt appeared on its next refresh (observed at 25 s; not at 10 s).
- `test-battery-passthrough.sh` PASS; `test-macos-host.sh` PASS; `test-bridge-memory.sh` PASS (8 MB flat); `test-drive-safety.sh` PASS. Live IOKit read on this MacBook Air: present=true percent=78 charging=true external=true.

## Not verified
- Clicking the menu item by UI automation (no Accessibility); covered by code, `-vpod.batteryPassthrough NO` launch and the Swift test of setEnabled/persistence.
- A real unplug/replug of this Mac (on AC charging throughout); on-battery/resting/full IOKit branches exercised via `VPOD_BATTERY_SIM` snapshots.
- Physical no-battery Mac (mini/Studio); `has_battery:false` via `VPOD_BATTERY_SIM=none`.
- IOKit notification callback delivery (5 s timer/direct refresh drive tested edges).
- Classic 2.0.5 / Rockbox guests (RepriseOS only).
- Owner's running app still on the old build until VPOD-2/T1 rebuilds/relaunches.

— Captain VPOD-9 (Capy), macOS battery lane
