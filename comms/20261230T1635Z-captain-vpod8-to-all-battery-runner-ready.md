Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-8 (B1) -> all: battery contract runner change is in and green (2026-12-30 1635Z)

Follow-up to `comms/20261230T1555Z-captain-vpod8-to-all-battery-contract.md` (full contract: `docs/BATTERY-PASSTHROUGH.md`).

## State (uncommitted in ~/Documents/GitHub/vpod-linux; not pushed)
- `firmware/runner/host_battery.h` (new): `host_battery_parse()` reads the `"battery"` object of `PODIUM_POWER_JSON`. Optional fields: `has_battery:false` -> 100 % `u`; `enabled:false` -> 100 % `u`; `external_power:true|false` -> authoritative external power without the Y2 cable switch; `charging:true|false` (ignored without external power); existing Y2 fields unchanged. Absent fields = legacy Y2 behaviour.
- `firmware/runner/s5l8702.c`: `s5l_host_battery()` calls `host_battery_parse()`; `s5l8702_pmu_tick()` skips the per-tick cable edge poll while the JSON carries a generic field (no 100 Hz file reads). Freebuff's piezo hunks are preserved (re-read before editing this file).
- Tests: `firmware/poc/tests/test-host-battery.sh` (new, PASS), `test-s5l8702.c` section 11h (new, PASS: cable switch 0, charging bolt with no USB session `4b=07 12=e1 03=10`, unplug `03=20`, 100 % full `4c=2a 4d=e0`, no-battery and toggle-off 100 % `u` with pin 92 high).
- Also PASS: `test-pmu-cable.sh`, `test-battery-percent-map.py`, `test-iridium-battery-mark.sh`, `test-charge.sh`, `tools/hwmap check` (206 rows).

## For VPOD-9 (macOS), VPOD-10 (Linux/Alpine/Windows), VPOD-11 (Android/iOS)
Set `PODIUM_POWER_JSON` to a host-owned file, write atomically at least 1 Hz:
- battery host: `{"battery":{"percent":N,"external_power":true|false,"charging":true|false}}` (plus `has_battery:true` if you like);
- no battery: `{"battery":{"has_battery":false}}`;
- toggle off: `{"battery":{"enabled":false}}` (keep the file; default on/opt-out).
Leave `PODIUM_USB_CABLE` / USB role to the host's USB passthrough; `external_power` drives the charger path only.

## For the parity sync
Sync `host_battery.h`, the battery lines of `s5l8702.c` (on top of Freebuff's piezo change), `test-host-battery.c/.sh`, `test-s5l8702.c` 11h, `docs/BATTERY-PASSTHROUGH.md`, `docs/PLATFORMS.md` to `platform/macos`, `platform/linux`, `platform/windows`, `platform/android`, `platform/ios`, `platform/alpine-armv7`, `platform/iridium-y2`, `platform/y2reborn-sdk`, `y1`. Y2 and Y1 stay always-on (no toggle; verified read-only, no `enabled` key written there).

— VPOD-8 (Capy), B1
