# Battery and charger signals from the guest firmware (2026-12-16)

## What changed

The Classic runner, the front end and the Video power model no longer force a
charging pack to look full or 100 %. The guest firmware derives the battery
icon, Charging and Charged from the modeled PCF50635 and GPIO signals:

- `firmware/runner/s5l8702.c`: removed the 3600 mV on-cable ADC clamp and the
  channel-7 cell-value clamp (open line now reads 1023, dock contact 860);
  removed 99 %→100 % and 99 %→full forcing; MBCS2/MBCS3 now report
  `0x23`/`0xd0` while charging, `0x2a`/`0xe0` when full, `0x00`/`0xc0` on
  battery; charger-status GPIO group 11 bit 4 is low only while charging.
- `firmware/runner/dev_i2c.c`: removed 99 %→100 % and charging→full forcing in
  the JSON, cable-out and sysfs paths.
- `firmware/poc/podium-emulator.c`: removed the same forcing before sending
  `%NNNc/f/u` frames.
- No RepriseOS extension supplies battery or charge status. The upstream
  `battery-percentage.rvx` display extension still shows its own voltage-curve
  estimate (76 % charging / 98 % on battery at 4.15 V); it is not a host
  passthrough and was not changed.

## Build and deployment

- runner-y2 `4144fb3274cbee3c4f7f141b2caeb2ba` (ARM build in `vpod-arm:latest`)
- podium-emulator `0d4da7ebed8c57d93b1ade0d878cda2c`
- Deployed with `.new`, md5 check, `chmod 755`, `mv` to
  `/data/podium/guest/runner-y2`, `/usr/bin/runner-y2` and
  `/usr/bin/podium-emulator`; backups in
  `/data/podium/backups/battery-model-20261216/` and `.prev-5390` /
  `.prev-938c`; `iridium-repair snapshot` complete (34 files).
- Guest restarted with `/etc/init.d/S90conduit restart`; new runner pid 12553,
  emulator pid 12232.

## Live observations on the Y2

All panel frames were captured with `tools/panel-shot --host y2pod` (480x360
BGRA). The Mac camera returned a black frame (`camera-black.png`), so these are
`terminal only: camera returned black`; the real Classic was not paired for
this pass (`not tested on real hardware`).

1. **Real 99 % Charging gauge** (`/run/y2/power.json`: percent 99, status
   Charging, charging true, full_latched false, 4.076 V):
   - runner log: `power: host battery 99 %, charging`
   - panel `connected-charging.png` / `connected-charging-topright.png`:
     standard Connected screen, status bar battery icon with charging bolt;
     the old forced full-screen `Charged` is gone.
   - guest words: `0x089d34d8=0x02a30002` (GPIO classifier path),
     `0x089d31a4=0x00000606` (charger status 6), `0x089d8478=0x16` (gauge
     level 22), `0x089d2fcc=0`, `0x089d35b7=0`.
2. **Unplug/replug** with `/run/podium/usb-cable-sim` `0` then removed:
   - runner log: `99 %, charging` → `99 %, on battery` → `99 %, charging`
   - `unplugged.png`: battery icon without bolt; `replugged.png`: main menu
     with green battery and charging bolt.
3. **1 % on cable** (temporary `/run/y2/power.json` override held for ~10 s,
   then restored; real gauge file restored and platform daemon rewrote it):
   - runner log: `power: host battery 1 %, charging` → `99 %, charging`
   - guest gauge word `0x089d8478` changed `0x16` → `0x00` → `0x16`.
   - `low1-charging-5s.png`, `low1-charging-9s.png`, `restored-charging.png`:
     the guest's full-screen Charging screen and battery icon followed the
     gauge; no separate `Please Charge` title was observed in this test.
4. **Full latch** (temporary override percent 100, status Full, charging false,
   full_latched true, held ~8 s, then restored):
   - runner log: `power: host battery 100 %, full` → `99 %, charging`
   - `full-latched-charged.png`: guest full-screen `Charged` with plug icon,
     panel frame hash `cf9d7325` (same as the old forced-Charged frame);
   - `after-full-charging.png`: back to `Charging` with bolt, frame hash
     `9a10024c`.

Raw tail: `live-tail.txt`. The temporary files `/run/podium/usb-cable-sim`,
`/tmp/power.real.json` and `/tmp/fake*.json` were removed; `/run/podium/word-watch`
was cleared; `/data/podium/usb-present` is `computer`.

## Checks

- `sh firmware/poc/tests/test-s5l8702.sh` PASS
- `sh firmware/poc/tests/test-power.sh` PASS
- `sh firmware/poc/tests/test-pmu-cable.sh` PASS
- `sh firmware/poc/tests/test-patches.sh` PASS
- `tools/hwmap check` 187 rows, all sources agree

## Not verified

- Camera frame of the player (Mac camera returned black).
- Paired real iPod Classic observation (not tested on real hardware).
- A separate `Please Charge` screen at 0-2 % on cable; the guest gauge reached
  level 0 and showed the Charging screen, but that title was not observed.
- Real platform full-latch transition (the live pack stayed at 99 % Charging;
  the full-latch path was driven with a temporary gauge override and covered
  by host tests).
