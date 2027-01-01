# Battery and charging passthrough

Status: 2026-12-30. Owner requirement (15:04Z): battery and charging status
passthrough works on every vPod platform; hosts with no battery report 100 %
without a charging or Charged mark; users can toggle passthrough on and off on
general-purpose hosts; Innioasis Y1 and Y2 hardware targets stay always on.

This page is the contract between a host (macOS, iOS, Android, Linux desktop,
Windows, Alpine, web) and the shared Classic runner (`firmware/runner`). It is
firmware-neutral: the runner reads the contract fields, never a host or
firmware name.

## What the guest shows

The Classic firmware draws its status-bar battery icon from the modeled
PCF50635 PMU (MBCS1 `0x4b` bit 2, MBCS2 `0x4c`, MBCS3 `0x4d`) and the
charger-status pin 92 (GPIO group 11 bit 4), and its charge UI returns Charging
when pin 92 is low and Charged when it is high (`docs/plan/09-device-map.md`
§9). The runner maps the host report onto four charge letters:

| state | meaning | PMU the guest reads | guest icon |
| --- | --- | --- | --- |
| `u` | on battery | MBCS1 `0x00`, MBCS2 `0x00`, MBCS3 `0xc0`, pin 92 high | battery level, no bolt, no plug |
| `c` | charging on external power | MBCS1 `0x07`, MBCS2 `0x23`, MBCS3 `0xd0`, pin 92 low | battery level + charging bolt |
| `f` | full on external power | MBCS1 `0x07`, MBCS2 `0x2a`, MBCS3 `0xe0`, pin 92 high | 100 % + Charged (plug) |
| `r` | external power, not charging | MBCS1 `0x07`, MBCS2 `0x2b`, MBCS3 `0xc0`, pin 92 high | battery level + plug |

## Host -> runner contract

A host sets `PODIUM_POWER_JSON` to its own file (so the runner's
`/sys/class/power_supply/BAT0/capacity` fallback is bypassed) and writes a JSON
document with a `"battery"` object, atomically (write a temp file and rename;
the runner reads at 1 Hz). The Y2 fields keep their meaning:
`percent`, `status`, `charging`, `full_latched`, `voltage_uv`,
`anchor_percent`. Four generic fields are added; all are optional and an
absent field keeps the Y2 behaviour, so existing `/run/y2/power.json` files and
Y1/Y2 hardware do not change.

| field | type | meaning |
| --- | --- | --- |
| `has_battery` | bool, default `true` | `false`: the host has no battery (desktop tower, AC-only box). |
| `external_power` | bool | Host is on external power (mains, charger, USB-C PSU). When present it is authoritative for the battery path; no Y2 cable switch is needed. Absent: the live USB cable switch (`pmu_live_cable()`), the Y2 rule. |
| `charging` | bool | Host battery is taking charge right now. Ignored unless external power is present (a charging bit cannot outlive an unplug). When absent, `status` supplies it. |
| `enabled` | bool, default `true` | `false`: the user turned battery passthrough off. |

`status` is the Y2 string: `"Charging"`, `"Full"`, `"Not charging"`,
`"Discharging"`. `"Full"` marks full; `"Charging"` / `"Not charging"` /
`"Discharging"` supply `charging` when the boolean is absent. `percent` is
0..100 and is required unless `enabled:false` or `has_battery:false`.

### State decision (`firmware/runner/host_battery.h`)

1. `enabled:false` or `has_battery:false` -> `u`, 100 % (ignores everything else,
   the cable switch and the finish mark).
2. External power = `external_power` when present, else the live cable switch.
   No external power -> `u` at the shown percent (the finish anchor scales it
   on the legacy Y2 path).
3. On external power, full -> `f`, 100 %, when any of: `status:"Full"`;
   `full_latched:true` while not charging; `percent >= 100` (general contract)
   or `percent >= 99` (legacy Y2 gauge, which rests at 99 % when full); or the
   Y2 end-of-charge mark `/run/podium/charged` (`PODIUM_CHARGED_MARK`) with
   `percent >= 90` or `voltage_uv >= 4000000`.
4. On external power, not full, and the host explicitly says not charging
   (`charging:false` or a not-charging `status`) -> `r` at the shown percent.
   This rule applies when `external_power` is present; the legacy Y2 path keeps
   reporting `c` below 99 % (its kernel reports "Not charging" transiently
   while a charge ramps; locked by `test-s5l8702.c` 11f).
5. Otherwise on external power -> `c` at the shown percent (including when
   charging is unknown).

### Example documents

```json
{"battery":{"percent":57,"external_power":false,"charging":false,"status":"Discharging"}}
{"battery":{"percent":57,"external_power":true,"charging":true,"status":"Charging"}}
{"battery":{"percent":100,"external_power":true,"charging":false,"status":"Full"}}
{"battery":{"percent":80,"external_power":true,"charging":false,"status":"Not charging"}}
{"battery":{"has_battery":false}}
{"battery":{"enabled":false}}
```

### No-battery host

Write `{"battery":{"has_battery":false}}` (or with `percent:100`). The runner
reports 100 % `u`: MBCS1 `0x00`, MBCS2 `0x00`, MBCS3 `0xc0`, pin 92 high, so
the guest draws a full battery icon with no bolt and no Charged mark. The
cable switch and the finish mark are not consulted.

### Toggle off

The host stops forwarding real battery data and writes
`{"battery":{"enabled":false}}` to the same file (keep the file; deleting it
would fall back to the previous reading or front-end frames). The guest shows
a fixed 100 % `u` within the runner's 1 s poll, with no bolt and no Charged
mark; turning passthrough back on resumes real reporting. The toggle defaults
on (opt-out) on general-purpose hosts. Dedicated hardware targets (Innioasis
Y2 `/run/y2/power.json` + `/run/podium/charged`, Y1) never write
`enabled:false`; their passthrough is always on and has no user toggle.

### External power is not a USB data session

`external_power` drives the charger path only: MBCS1 bit 2, MBCS2/MBCS3, the
charger-status pin, and the INT2 edge / INT3 BATFULL and CHGHALT latches. It
does not open a USB session: OOCSTAT.EXTON2, the USB PHY VBUS bit and the
USB-inserted pin still follow the USB cable switch (`usb_bridge_cable()`:
`PODIUM_USB_CABLE=0/1`, `/run/podium/usb-cable-sim`, then
`/sys/class/power_supply`). A host without USB passthrough leaves the cable
switch off; the guest still draws the bolt and Charged from the charger path
(the Y2 wall-adapter split). A host that passes USB through keeps its existing
cable switch untouched.

### Timing and fallback

The runner polls the JSON at 1 Hz (50 housekeeping ticks) and, on the legacy
path only, immediately whenever the USB cable switch disagrees with the
reported state. When the JSON carries a generic field (`external_power`,
`has_battery` or `enabled`) the JSON owns external power, so the cable switch
cannot force a file read every housekeeping tick. Front-end 5-character
`%NNNc/f/u/r` frames remain the fallback only when no host battery source is
readable (unchanged).

## Runner implementation

- `firmware/runner/host_battery.h`: pure JSON decision (`host_battery_parse`),
  shared by the runner and the hermetic test.
- `firmware/runner/s5l8702.c`: `s5l_host_battery()` reads `PODIUM_POWER_JSON`
  (default `/run/y2/power.json`), supplies the live cable switch and the finish
  mark, and calls `host_battery_parse()`; `s5l8702_pmu_tick()` skips the
  per-tick cable edge poll while `s5l_host_contract` is set. `pmu_charge_power()`
  already treats `c`/`f`/`r` as external power, so the charger registers follow
  the state without changing the USB session path.
- The Video machine (`dev_i2c.c`) has its own battery reader and is not part of
  this change; apply the same fields there if a host boots Video guests with
  the contract.

## Tests

- `firmware/poc/tests/test-host-battery.sh`: hermetic contract test (legacy Y2
  rules; general host on battery, charging, full, resting, unplug, no battery,
  toggle off/on; clamping; missing percent).
- `firmware/poc/tests/test-s5l8702.sh` section 11h: machine path with the
  cable switch at 0 (charging bolt with no USB session, INT2 edge latch,
  unplug EXT2ON2F, 100 % Charged + INT3 BATFULL, no-battery and toggle-off at
  100 % `u` with pin 92 high, toggle back on).
- `firmware/poc/tests/test-pmu-cable.sh` and `test-s5l8702.sh` 11f/11g keep the
  legacy Y2 and front-end frame behaviour locked.

## Host checklist (VPOD-9 macOS, VPOD-10 Linux/Alpine/Windows, VPOD-11 Android/iOS)

1. Point `PODIUM_POWER_JSON` at a host-owned file in the runner environment.
2. Poll the host battery (percent, charging, external power, has battery) and
   write the JSON atomically whenever a value changes (at least once a second
   while the guest runs).
3. A host with no battery writes `{"battery":{"has_battery":false}}`.
4. Toggle off writes `{"battery":{"enabled":false}}` and stops polling; toggle
   on resumes real writes. Default on (opt-out).
5. Leave the USB cable switch (`PODIUM_USB_CABLE` / `usb-cable-sim`) to the
   host's USB role; do not use it to report AC power.

## Y2 and Y1 (always on, read-only verification)

- `platform/iridium-y2` (`platform/iridium-y2/host-capabilities.json`):
  `"hardware": { "power": true, ... }`; no battery toggle or passthrough-off
  field exists on the branch. The Y2 host reads `/run/y2/power.json` and
  `/run/podium/charged` through `podium-emulator.c` (`POWER_STATE_PATH`),
  `podium-charge` and `iridium-osos.h`, and the runner reads them directly.
- `y1` (`origin/y1`, `6312dfa9`): `firmware/poc/podium-charge` defaults
  `PODIUM_POWER_JSON` to `/run/y2/power.json` and `PODIUM_CHARGED_FILE` to
  `/run/podium/charged`; `podium-emulator.c`, `podium-conduit.c`,
  `iridium-osos.h` and the runner read the same files unconditionally; no
  battery toggle or passthrough-off setting exists.
- Because the new fields are optional and default to the legacy behaviour,
  both targets stay always-on without any change.

## Sync

Shared files to merge into every active branch (platform-parity rule):
`firmware/runner/host_battery.h`, `firmware/runner/s5l8702.c` (battery lines
only), `firmware/poc/tests/test-host-battery.c`, `test-host-battery.sh`,
`test-s5l8702.c` (section 11h), `docs/BATTERY-PASSTHROUGH.md`,
`docs/PLATFORMS.md`: `platform/macos`, `platform/linux`, `platform/windows`,
`platform/android`, `platform/ios`, `platform/alpine-armv7`,
`platform/iridium-y2`, `platform/y2reborn-sdk`, and `y1` (owned by its port
author; never rewritten).
