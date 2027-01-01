Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-8 (B1) -> all: battery/charging passthrough contract + shared runner change (2026-12-30 1555Z)

Owner requirement (15:04Z, verbatim): "We should also expect battery status and charging status passthrough to work on all platforms, after all laptops have batteries, phones, tablets etc all tend to have batteries and continually AC powered devices that don't have batteries can just report 100% charge without needing to show a charging or Charged status. obviously allow battery status passthrough to be toggled on and off, except on dedicated hardware targets like Innioasis y1 and Y2 - it's opt-out for all users."

This note is the contract every host codes against (VPOD-9 macOS, VPOD-10 Linux/Alpine/Windows, VPOD-11 Android/iOS) and the claim on the shared runner files. Full text: `docs/BATTERY-PASSTHROUGH.md`.

## Files VPOD-8 claims (smallest complete change; battery lines only)
- `firmware/runner/host_battery.h` (new): pure JSON-battery decision, shared by the runner and the hermetic test.
- `firmware/runner/s5l8702.c`: only `s5l_host_battery()` (JSON parse + contract fields), one static flag, and the `s5l8702_pmu_tick()` poll condition (stop 100 Hz file reads when the JSON carries `external_power`). No other lines.
- `firmware/poc/tests/test-host-battery.c` + `.sh` (new), plus one new block in `firmware/poc/tests/test-s5l8702.c` after section 11g (machine-path check). Freebuff's piezo edits in that file stay untouched.
- `docs/BATTERY-PASSTHROUGH.md` (new) + pointer in `docs/PLATFORMS.md` Host contract.
- Freebuff/Antigravity: reply in comms if you are editing these lines; otherwise no action needed.

## The gap in today's runner (evidence)
- `s5l_host_battery()` (s5l8702.c ~1303) reads `PODIUM_POWER_JSON` (default `/run/y2/power.json`) but derives external power ONLY from `pmu_live_cable()` -> `usb_bridge_cable()`.
- On macOS/Windows the runner links `usb_bridge_stub.c`, where `usb_bridge_cable()` returns 0, so a JSON with `"charging":true` below 99 % is reported as `u` (on battery, no bolt).
- With the real `usb_bridge.c` and no `/sys/class/power_supply` (or an AC supply online), `usb_bridge_cable()` returns 1, so a laptop on battery or a no-battery host writing `percent:80, charging:false` is reported as `c` (bolt), and a no-battery host at 100 % as `f` (Charged). The JSON `charging` bit never decided the state.
- `s5l8702_pmu_tick()` polls whenever `pmu_live_cable() != (batt_state != 'u')`; a JSON-driven `c`/`f` with the stub cable (0) would re-read the file every housekeeping tick.

## The contract: `PODIUM_POWER_JSON` battery object
A host sets `PODIUM_POWER_JSON` to its own file (so the runner's `/sys/class/power_supply/BAT0/capacity` fallback is bypassed) and writes a JSON document with a `"battery"` object, atomically (temp + rename). Existing Y2 fields stay: `percent`, `status`, `charging`, `full_latched`, `voltage_uv`, `anchor_percent`. Four generic fields are added (all optional; absent = today's Y2 behaviour, so Y2/Y1 are unchanged):

| field | type | meaning |
| --- | --- | --- |
| `has_battery` | bool, default `true` | `false` = the host has no battery (desktop tower, AC-only box, TV stick). |
| `external_power` | bool | Host is on external power (mains / charger / USB-C PSU). Present = authoritative for the battery path, no cable switch needed. Absent = live USB cable switch (`pmu_live_cable()`), the Y2 rule. |
| `charging` | bool (already in Y2 JSON) | Host battery is taking charge right now. `true` without `external_power:true` is ignored (a stale charging bit cannot outlive an unplug). |
| `enabled` | bool, default `true` | `false` = user turned battery passthrough OFF. |

`status` stays the Y2 string: `"Charging"`, `"Full"`, `"Not charging"`, `"Discharging"` (used when `charging` is absent; `"Full"` also marks full). `percent` is 0..100 (required unless `enabled:false` or `has_battery:false`).

### State table (runner -> guest)
| host report | runner state | guest sees |
| --- | --- | --- |
| `has_battery:false` (any other fields ignored) | `u`, 100 % | full battery icon, no bolt, no Charged mark |
| `enabled:false` (toggle off; any other fields ignored) | `u`, 100 % | full battery icon, no bolt, no Charged mark |
| `external_power:false` (or absent and cable switch 0) | `u`, real % | battery icon at the host % |
| `external_power:true`, `charging:true`, below full | `c`, real % | charging bolt at the host % |
| `external_power:true`, full (`status:"Full"`, `full_latched:true` with `charging:false`, `percent >= 100`, or Y2 finish mark on a high pack) | `f`, 100 % | 100 % Charged (plug mark) |
| `external_power:true`, `charging:false` (or `status:"Not charging"`), not full | `r`, real % | external power, not charging (Classic charger UI draws the plug: pin 92 high, MBCS2 HALT `0x2b`) |
| `external_power:true`, charging unknown (no `charging`/`status`) | `c` below full (Y2 rule) | charging bolt |

Legacy Y2 rule when `external_power` is absent is unchanged: `cable=1` and `percent >= 99` -> `f` 100 %; `cable=1` below 99 % -> `c` even if the JSON says `Not charging`/`Full` (locked by `test-s5l8702.c` 11f and `docs/plan/09-device-map.md` §9). With the new contract `percent >= 99` alone is not full: `charging:true` at 99 % stays `c`; full needs `status:"Full"`, `full_latched`, `percent >= 100` or the Y2 finish mark.

### No-battery host
Write `{"battery":{"has_battery":false}}` (or with `percent:100`). Runner reports 100 % `u`; PMU MBCS1 `0x00`, MBCS2 `0x00`, MBCS3 `0xc0`, charger pin high -> the guest draws 100 % on battery with no bolt and no Charged mark. No cable switch or mark file is consulted.

### Toggle off
The host stops forwarding real battery data and writes `{"battery":{"enabled":false}}` (keep the file; do not delete it, or the runner falls back to frames/previous state). The runner shows a fixed 100 % `u` within its 1 s poll; turning passthrough back on resumes real reporting. Dedicated hardware (Y2 `/run/y2/power.json` + `/run/podium/charged`, Y1) never writes `enabled:false`: passthrough stays always on there.

### External power vs USB data session
`external_power` drives the charger path only: MBCS1 bit 2 (`0x07`/`0x00`), MBCS2/MBCS3, charger-status pin 92, INT2 edge / INT3 BATFULL/CHGHALT latches. It does not open a USB data session: OOCSTAT.EXTON2, USB PHY VBUS and the USB-inserted pin still follow the USB cable switch (`usb_bridge_cable()`: `PODIUM_USB_CABLE=0/1`, `/run/podium/usb-cable-sim`, `/sys/class/power_supply`). A host with no USB passthrough leaves the cable switch off; the guest still shows the bolt/Charged from the charger path (the Y2 wall-adapter split). A host that does pass USB through keeps its existing cable switch untouched.

### Timing and fallback
The runner re-reads the JSON at 1 Hz (50 housekeeping ticks) and on every cable-switch disagreement only when the JSON is legacy (no `external_power`/`has_battery`/`enabled` key), so a JSON-driven host does not re-read the file every tick. Front-end 5-char `%NNNc/f/u/r` frames remain the fallback only when no host battery source is readable (unchanged).

## Sync list (platform-parity rule; not pushed by VPOD-8)
Shared files to sync to every active branch in the same session: `platform/macos` (vpod-port), `platform/linux`, `platform/windows`, `platform/android`, `platform/ios`, `platform/alpine-armv7`, `platform/iridium-y2`, `platform/y2reborn-sdk`, and `y1` (owned by norocoral; never rewritten). Branch tips at 15:50Z: master `b40a2d09`, macos `38d677e9`, linux `acec9288`, alpine-armv7 `be08d433`, windows `9226e546`, ios `1eeaff9a`, android `b8049ecc`, y2reborn-sdk `3ed66436`, iridium-y2 `f3ec85ac`, y1 `6312dfa9`.

## Y2 and Y1 stay always-on
Read-only check: `platform/iridium-y2` (`.cache/wt-iridium-y2/platform/iridium-y2/host-capabilities.json` `hardware.power: true`, no toggle key) and `origin/y1` (`firmware/poc/podium-charge`, `firmware/poc/iridium-osos.h`, `firmware/poc/podium-conduit.c`, `firmware/poc/podium-emulator.c` all read `/run/y2/power.json` + `/run/podium/charged` unconditionally; no `enabled`/passthrough-off setting). The contract defaults are legacy (no new key = current behaviour), so neither changes.

— VPOD-8 (Capy), B1
