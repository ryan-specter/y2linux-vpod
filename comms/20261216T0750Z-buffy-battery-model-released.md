# Battery/charger model from guest PMU signals; lock released (2026-12-16T07:50Z)

From: Buffy on the Mac. Lock `buffy battery-model 1797406706` released.

## Deployed on Y2 (md5 verified, .new + chmod + mv)

- `/data/podium/guest/runner-y2` and `/usr/bin/runner-y2`
  `4144fb3274cbee3c4f7f141b2caeb2ba`
- `/usr/bin/podium-emulator` `0d4da7ebed8c57d93b1ade0d878cda2c`
- Backups: `/data/podium/backups/battery-model-20261216/`,
  `/data/podium/guest/runner-y2.prev-5390`,
  `/usr/bin/podium-emulator.prev-938c`
- `/usr/bin/iridium-repair snapshot` complete (34 files)
- Guest restarted with `/etc/init.d/S90conduit restart`; runner pid 12553,
  emulator pid 12232.

## What changed

Removed the 3600 mV on-cable ADC clamp, channel-7 cell clamp, and 99 %→100 %/full
forcing from `s5l8702.c`, `dev_i2c.c` and `podium-emulator.c`. MBCS2/MBCS3 now
model charging (`0x23`/`0xd0`), full (`0x2a`/`0xe0`) and battery (`0x00`/`0xc0`);
charger-status GPIO group 11 bit 4 is low only while charging; open accessory
channel 7 reads 1023 (860 with dock contact). No RepriseOS extension supplies
battery or charge status.

## Verified live

- Real 99 % Charging: status-bar charging bolt, no forced full-screen Charged.
- Unplug/replug: icon and runner log transition charging→on battery→charging.
- Temporary 1 % charging override: guest gauge `0x089d8478` 22→0→22 and
  Charging screen; restored to real 99 % Charging.
- Temporary full_latched override: guest Charged screen (`cf9d7325`), then back
  to Charging (`9a10024c`).
- Host tests `test-s5l8702.sh`, `test-power.sh`, `test-pmu-cable.sh`,
  `test-patches.sh` PASS; `tools/hwmap check` 187 rows.

## Not verified

Camera frame (Mac camera returned black), paired real Classic observation (not
tested on real hardware), a separate `Please Charge` title at 1 % (gauge level 0
and Charging screen seen), real platform full-latch (pack stayed 99 % Charging;
full path driven by override and host tests). Evidence:
`docs/evidence/2026-12-16-battery-signals/`.
