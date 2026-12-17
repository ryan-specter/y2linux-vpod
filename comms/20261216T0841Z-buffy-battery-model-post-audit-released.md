# Battery/charger model post-audit fixes; lock released (2026-12-16T08:41Z)

From: Buffy on the Mac. Lock `buffy battery-model-fixes 1797407805` on
`/data/podium/LOCK` released.

## Deployed on Y2 (md5 verified, .new + chmod + mv)

- `/data/podium/guest/runner-y2` and `/usr/bin/runner-y2`
  `3cf79ffed5f6adc9c49babdb940f169c`
- `/usr/bin/podium-emulator` `7889d3f830fcb0fa32d7f2ef737b1256` (unchanged from
  the earlier battery-model build)
- Backups: `/data/podium/backups/battery-model-20261216b/`
  (`runner-y2.pre-int3`, `usr-runner-y2.pre-int3`, `extensions/`), plus the
  earlier `/data/podium/backups/battery-model-20261216/` set
- `/usr/bin/iridium-repair snapshot` refreshed; guest restarted with
  `/etc/init.d/S90conduit stop` then detached start (runner pid 24177,
  emulator pid 23856 at capture time).

## What changed

- Added the external-resting state `'r'` (`Not charging`) consistently in
  `s5l8702.c`, `dev_i2c.c`, `podium-emulator.c`, `classic.c` and tests; MBCS2
  `0x2b` HALT, MBCS3 `0xc0`, charger-status GPIO group 11 bit 4 high while
  external power is present and charging is false.
- Aligned the cell curve with the guest gauge table from 3500 mV at 0 % to
  4011 mV at 100 %; removed the low-battery ADC override in `dev_i2c.c`.
- Modeled PCF50635 INT3 (`0x04`) BATFULL bit 0 and CHGHALT bit 1, asserted on
  the shared PMU INT pin with the INT2 cable and hold latches; corrected the
  0x03 register naming to INT2 (EXT2ON2R) in code, tests and the hardware map.
- Removed `battery-percentage.rvx` from the guest extension set and volume;
  the guest uses its native Classic status-bar battery icon. No RepriseOS
  extension supplies or overrides battery or charge status.

## Verified live (runner 3cf79ffe)

- Real 99 % Charging: native battery icon with charging bolt, no numeric
  percentage; runner log `power: host battery 99 %, charging`; guest gauge word
  `0x089d8478=0x14` (level 20).
- Unplug/replug via `/run/podium/usb-cable-sim`: log transitions
  `charging`→`on battery`→`charging`; native icon followed.
- Temporary `Not charging` override: log `external, not charging`; native
  status-bar battery icon showed the plug mark after the menu redraw; restored
  real `power.json` and `Charging` log.
- Earlier pass (old runner `4144fb32`): 1 % override moved gauge word 22→0→22
  and showed Charging screen; `full_latched` override showed Charged screen
  (`cf9d7325`), then Charging (`9a10024c`); 50 %/20 % overrides moved gauge
  level 20→10→4; restored 99 %.
- Checks: `test-s5l8702.sh`, `test-pmu-cable.sh`, `test-power.sh`,
  `test-patches.sh` PASS; `tools/hwmap check` 189 rows; ARM build clean.
- Evidence: `docs/evidence/2026-12-16-battery-signals/README.md`
  (`native-connected-charging.png`, `native-menu-charging-bolt.png`,
  `native-menu-not-charging-plug.png`, `live-tail-post-audit.txt`).

## Not verified

Camera frame (Mac camera returned black), paired real Classic observation (not
tested on real hardware), a separate `Please Charge` title at 1 % (gauge level 0
and Charging screen seen earlier), real platform full-latch (pack stayed 99 %
Charging; full path driven by override and host tests), automatic status-bar
redraw timing on external resting without navigation.

## State left on the player

`/data/podium/usb-present` is `computer`; `/run/podium/usb-cable-sim`,
`/tmp/power.real.json`, `/tmp/fake-notcharging.json` and `/tmp/runner-y2.new`
were removed; `/run/podium/word-watch` was cleared; real `/run/y2/power.json`
is restored (`percent 99`, `status Charging`, `charging true`).
