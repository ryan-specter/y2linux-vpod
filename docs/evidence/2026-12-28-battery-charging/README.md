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

- `firmware/poc/podium-charge`: writes the gauge percent (`80..100`) to
  `/data/podium/full-anchor` on the finish transition and keeps it after the
  cable leaves (because the gauge holds at 92-96 % during top-off).
- `firmware/runner/battery_anchor.h`: shared `podium_full_anchor()` and
  `podium_full_scaled()` helpers called by `firmware/poc/iridium-osos.h`,
  `firmware/poc/podium-emulator.c` (which includes it through `iridium-osos.h`),
  `firmware/runner/dev_i2c.c`, and `firmware/runner/s5l8702.c`. Unifies
  `PODIUM_FULL_ANCHOR` / `IRIDIUM_FULL_ANCHOR` overrides and hermetic
  `PODIUM_POWER_JSON` / `IRIDIUM_POWER_JSON` isolation, skips double-scaling
  when `power.json` carries its own numeric `anchor_percent`, and scales the
  percent only while leaving Charged gating (`raw pct >= 100`, `full_latched`,
  `status:"Full"`, or `/run/podium/charged`) intact.
- `firmware/poc/iridium-osos.h`: `ir_osos_battery_state()` treats
  `full_latched:true`, `status:"Full"`, or the `podium-charge` finish mark on a
  high pack (`percent >= 90`) as **100 % + plug**. A stale finish mark on a low
  pack, or a `Discharging` sample, does not show the plug. Under 100 % on a
  cable it still shows the bolt; scaled 100 % at the anchor without finish
  keeps the bolt.
- `firmware/poc/podium-emulator.c` `platform_battery()`: the same rule for the
  frame sent to the guest: finish mark with `voltage_uv >= 4.0 V` or
  `percent >= 90`, or `full_latched`/`Full`, becomes `%100f`; a stale mark on
  a low pack stays resting, and an unplugged pack stays on battery. The
  finish mark wins over `power.json` still calling the top-off `Charging`
  (the live Y2 state at 93 %). Scaled 100 % on a cable without finish stays
  `'c'` or `'r'`.
- `firmware/runner/dev_i2c.c` `host_battery()` and
  `firmware/runner/s5l8702.c` `s5l_host_battery()`: decide cable/Charged state
  from raw percent (`pct >= 100`, non-charging `full_latched`, `status:"Full"`,
  or finish mark with `pct >= 90` / `uv >= 4000000`) and apply
  `podium_full_scaled(..., podium_full_anchor(...))` to the reported percent.
- Tests: `firmware/poc/tests/test-charge.sh`,
  `firmware/poc/tests/test-iridium-battery-mark.sh`,
  `test_platform_battery_full()` in `firmware/poc/tests/test-emulator-hal.c`,
  and anchor cases in `firmware/poc/tests/test-power.c` and
  `firmware/poc/tests/test-s5l8702.c`.
- Agent rule: `AGENTS.md` section 0b, `.agents/rules/battery.md` and
  `.agents/rules/plan.md` now require battery-drain and charging-status checks
  for every power/charging/UI/runner/USB change.

## Checks run

- `sh firmware/poc/tests/test-charge.sh` -> `test-charge: ok` (finish saves
  92 % anchor, keeps across unplug/below-4 V, updates to 95 % on new finish).
- `sh firmware/poc/tests/test-iridium-battery-mark.sh` -> PASS (including
  finish/full_latched cases, anchor scaling, unified `PODIUM_FULL_ANCHOR` /
  `IRIDIUM_FULL_ANCHOR` overrides, and cable-at-anchor bolt without finish).
- `sh firmware/poc/tests/test-scroll-slide.sh` -> `test-scroll-slide: ok`.
- `sh firmware/poc/tests/test-osos-bar.sh` -> `test-osos-bar: PASS`.
- `sh firmware/poc/tests/test-usb-bridge-dwc2.sh` -> `test-usb-bridge-dwc2: PASS`.
- Rerun after the wrapper cleanup (2026-12-29, Colima `vpod-build`,
  `python3 tools/test-all --build never` with `--only` on the battery tests):
  `test-battery-percent-map`, `test-charge-boot`, `test-charge`,
  `test-conduit-scroll-slide`, `test-host-power`, `test-iridium-240p`,
  `test-iridium-battery-mark`, `test-lowpower`, `test-osos-bar`, `test-power`,
  `test-powerlink`, `test-s5l8702`, `test-scroll-slide` all PASS.
  `test-emulator-hal` passes `platform battery maps finish and full_latched to
  Charged 100 %` and then fails on the separate in-progress power quick-menu
  checks (`power-quick-menu second short tap unlocks on release`); the
  untracked `test-power-quick-menu.sh` also fails. Both belong to peer
  power-quick-menu work in `podium-emulator.c`, not the battery anchor.

## Not verified

- ARM rebuild of `podium-emulator` and `runner-y2` after the shared
  `battery_anchor.h` deduplication and live Y2 deployment are pending.
- No unplugged battery-drain run was made in this pass; the Y2 is on USB and
  was being tested by other lanes. The 09:10-11:05Z discharge above is the
  latest real cable-out interval from the Y2's own journal.
- Iridium's panel was not yet viewed on the Y2 with the new binaries and a
  finish mark. Camera/panel proof of the plug icon, unplugged 100 % anchor
  retention, and the guest Charged screen remains to be captured after
  deployment.
- No battery-percentage check on a Rockbox-only flavour in this pass.
