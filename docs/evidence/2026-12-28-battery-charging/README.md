# Y2 battery and charging mapping (2026-12-28)

Evidence for the owner's request to correct battery/charging status in Iridium,
vPod and the guest, and to add a battery-drain agent rule. Machine: MacBook Air
and the live Innioasis Y2 over Wi-Fi SSH. The Y2 is USB-attached and running
Y2Linux `1.0.0-beta.9.3.71-iridium.12`; r16 is not flashed on it.

## What the platform reports

- `/run/y2/power.json`: calibrated gauge `battery.percent`, `status`
  (`Charging`, `Not charging`, `Discharging`, `Full`), `charging`,
  `full_latched`, `voltage_uv`. The Y2 kernel's `BAT0` has no capacity or
  current attributes.
- `/sys/class/power_supply/BAT0/charging_state`: PCF/MT6323 charger state
  (`phase`, `online`, `battery_uv`, `hold`, `full`, `finish`, ...).
- `/run/podium/charged`: set by `podium-charge` when `finish` first becomes
  non-zero on this cable, removed on cable removal or below 4.0 V.
- Historical journal: `/data/system/platform/power-journal.jsonl` (215
  snapshots, 14.73 h) and `/data/logs/system.log` (charger telemetry once a
  minute). A copy of the derived numbers is `power-journal-summary.txt`.

## Measured history

| Interval | Result |
| --- | --- |
| Discharge 09:10:28Z -> 11:05:34Z | 92 % -> 52 % in 1.918 h = **20.85 %/h**; 4.043 -> 3.707 V; remaining estimate fell 524.6 mAh = **273.5 mA** average; backlight off, USB `not attached`, state Normal, radios unblocked |
| Charge 22:22:13Z -> 02:25:39Z | 45 % -> 95 % in 4.057 h = **12.3 %/h** |
| Top-off 02:25Z -> 09:03Z | gauge held at 95 % while the kernel charger alternated HOLD/Not charging at 70 mA and CONSTANT_CURRENT/Charging at 650 mA about every 17 min; 4.01-4.14 V; `full_latched` never became true; `status` never became `Full` |
| Finish mark | set 00:08:29Z at end voltage (gauge 92 %), cleared 09:10:29Z on cable removal; `/run/podium/charged` existed through the 95 % HOLD cycles |

This is the root cause of the wrong plug/Charged display: the platform's charger
reaches its end voltage and `podium-charge` sets the plug mark at 92-95 %, but
the old Iridium code and the guest runner required `percent >= 100`; because
`percent` never reached 100, Iridium and the guest showed the bolt (or charging)
instead of the plug/Charged state.

## Changes made in this lane

- `firmware/poc/iridium-osos.h`: `ir_osos_battery_state()` treats
  `full_latched:true`, `status:"Full"`, or the `podium-charge` finish mark on a
  high pack (`percent >= 90`) as **100 % + plug**. A stale finish mark on a low
  pack, or a `Discharging` sample, does not show the plug. Under 100 % on a
  cable it still shows the bolt.
- `firmware/poc/podium-emulator.c` `platform_battery()`: the same rule for the
  frame sent to the guest: finish mark with `voltage_uv >= 4.0 V` or
  `percent >= 90` (not over an active `Charging` sample), or
  `full_latched`/`Full`, becomes `%100f`; a stale mark on a low/unplugged pack
  stays resting/on-battery.
- Tests: `firmware/poc/tests/test-iridium-battery-mark.sh` (PASS) and a new
  `test_platform_battery_full()` case in `firmware/poc/tests/test-emulator-hal.c`
  (PASS in Colima `vpod-build`).
- Agent rule: `AGENTS.md` section 0b, `.agents/rules/battery.md` and
  `.agents/rules/plan.md` now require battery-drain and charging-status checks
  for every power/charging/UI/runner/USB change.
- Gap left for the runner owner (this lane does not own runner files): in
  `firmware/runner/s5l8702.c` `s5l_host_battery()`, when the cable is present
  and the JSON has `full_latched:true` / `status:"Full"`, or
  `/run/podium/charged` exists with `percent >= 90` (or `voltage_uv >= 4.0 V`),
  return `*percent = 100; *state = 'f';`. Without that hunk the guest still
  ignores the emulator's `%100f` frame because JSON is readable and reports
  `'c'` until `percent >= 100` (which the Y2 gauge never reaches at finish).
  The guest's Classic "Charged" full-screen draw is downstream of that PMU
  state; the earlier 2026-12-15 evidence found the menu-bar plug while the
  full-screen Charged draw also depends on RepriseOS lock-screen/theme data.

## Checks run

- `sh firmware/poc/tests/test-iridium-battery-mark.sh` -> PASS (including
  full_latched -> 100/plug, finish 92/96 % -> 100/plug, finish 89 % -> bolt,
  stale mark on unplugged pack -> no mark).
- `docker run --rm -v "$PWD":/src -w /src vpod-build sh firmware/poc/tests/test-emulator-hal.sh`
  -> `test-emulator-hal: all tests passed`, including
  `PASS: platform battery maps finish and full_latched to Charged 100 %`.
- `sh firmware/poc/tests/test-charge.sh` -> `test-charge: ok`.
- ARM build of `podium-emulator.c` in `vpod-arm` succeeds (local artifact
  md5 `4c90b543a262e4a50e0a14ba48ab6ae6`); this lane did not deploy it to the
  Y2 because the lock was held by other verifiers and the runner hunk is still
  needed for the guest display.

## Not verified

- No unplugged battery-drain run was made in this pass; the Y2 is on USB and
  was being tested by other lanes. The 09:10-11:05Z discharge above is the
  latest real cable-out interval from the Y2's own journal.
- Iridium's panel was not viewed on the Y2 with a finish mark (the panel and
  camera were in use by other lanes; the camera frame shows the desk, not the
  Y2). Camera/panel proof of the plug icon and the guest Charged screen remains
  to be captured after the runner hunk lands.
- No battery-percentage check on a Rockbox-only flavour in this pass.
