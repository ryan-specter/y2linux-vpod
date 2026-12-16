# Battery and charger signals from the guest firmware (2026-12-16)

## What changed

The Classic runner, the front end and the Video power model no longer force a
charging pack to look full or 100 %. The guest firmware derives the battery
icon, Charging and Charged from the modeled PCF50635 and GPIO signals:

- `firmware/runner/s5l8702.c`: removed the 3600 mV on-cable ADC clamp and the
  channel-7 cell-value clamp (open line now reads 1023, dock contact 860);
  removed 99 %→100 % and 99 %→full forcing; MBCS2/MBCS3 now report
  `0x23`/`0xd0` while charging, `0x2a`/`0xe0` when full, `0x00`/`0xc0` on
  battery and `0x2b`/`0xc0` for external resting (`Not charging`); the cell
  curve follows the guest gauge table from 3500 mV at 0 % to 4011 mV at 100 %;
  charger-status GPIO group 11 bit 4 is low only while charging; INT3 (`0x04`)
  latches BATFULL bit 0 on full and CHGHALT bit 1 when charging stops with
  external power present, and the shared PMU INT pin is asserted while an
  INT2/INT3/hold bit is pending (mask registers are not modeled).
- `firmware/runner/dev_i2c.c`: removed 99 %→100 % and charging→full forcing in
  the JSON, cable-out and sysfs paths; removed the low-battery ADC override;
  the 0 % cell point is 3200 mV.
- `firmware/poc/podium-emulator.c`: removed the same forcing before sending
  `%NNNc/f/u/r` frames; the low-battery UI fill is not red for external-resting
  `'r'`.
- `firmware/poc/keep_awake.c` and `dev_soc.c`: "Keep screen on (USB)" treats
  external-resting `'r'` as a cable, and `dev_soc.c` accepts `%NNNr` frames.
- `firmware/runner/classic.c`: models the same pack curve, ADC, MBCS2/MBCS3
  and charger-status pin in the host interpreter; new PMU selftest checks pass.
- **No RepriseOS extension supplies or overrides battery or charge status.**
  The upstream `battery-percentage.rvx` display extension was quarantined on
  the seed (`/data/podium/guest/classic/extensions/battery-percentage.rvx.quarantine`
  and `ext21-staging/`) and removed from the guest volume
  `/Reprise/Extensions` (backup in
  `/data/podium/backups/battery-model-20261216b/extensions/`); its entry was
  removed from the Extensions app list. The guest now draws its native Classic
  status-bar battery icon with no numeric percentage. The repository tools now
  enforce this: `iridium-reprise-sync`, `iridium-reprise-extensions`,
  `iridium-reprise-update` and `tools/fetch-reprise` skip or remove
  `battery-percentage.rvx` on seed, install, carry-forward and rollback.

## Build and deployment

- Follow-up build after the auditor pass:
  - runner-y2 `c76816d34c25db64ca989dc67223523a` (ARM build in `vpod-arm:latest`;
    includes `dev_soc.c` accepting `%NNNr`)
  - podium-emulator `81a0188512bb786f4fb3b696e46f9e91` (includes `keep_awake.c`
    treating `'r'` as cable and the non-red low-battery fill for `'r'`)
- Earlier post-audit binaries: runner-y2
  `3cf79ffed5f6adc9c49babdb940f169c` and podium-emulator
  `7889d3f830fcb0fa32d7f2ef737b1256`.
- Deployed with `.new`, md5 check, `chmod 755`, `cp` to
  `/data/podium/guest/runner-y2`, `/usr/bin/runner-y2` and
  `/usr/bin/podium-emulator`. Previous binaries are backed up in
  `/data/podium/backups/battery-model-20261216b/followup/`
  (`runner-y2.pre-followup`, `usr-runner-y2.pre-followup`,
  `podium-emulator.pre-followup`) plus the earlier `battery-model-20261216b`
  and `battery-model-20261216` sets; `iridium-repair snapshot` refreshed.
- Guest restarted with `/etc/init.d/S90conduit stop` then detached start of
  `/etc/init.d/S90conduit`; runner pid 15205, emulator pid 14909 after the
  follow-up restart.
- Deployed updated scripts to `/usr/bin/`: `iridium-reprise-sync`
  `3742d9dfbfbd4f196fa694fe36a339b7`, `iridium-reprise-extensions`
  `630b2568311a2057e44bf3e0c1fff126`, `iridium-reprise-update`
  `7ae95056d157099c4b11a5cce17e7231`; previous scripts backed up in
  `battery-model-20261216b/followup/`.

## Live observations on the Y2

All panel frames were captured with `tools/panel-shot --host y2pod` (480x360
BGRA). The Mac camera returned a black frame (`camera-black.png`), so these are
`terminal only: camera returned black`; the real Classic was not paired for
this pass (`not tested on real hardware`).

### Post-audit binaries (runner 3cf79ffe; follow-up, native battery display)

1. **Real 99 % Charging** (`/run/y2/power.json`: percent 99, status Charging,
   charging true, full_latched false, ~4.05 V):
   - runner log: `power: host battery 99 %, charging`
   - `native-connected-charging.png` and `native-menu-charging-bolt.png`: native
     Classic status-bar battery icon with the charging bolt and no numeric
     percentage (frame hashes `6b8e4172` and `09097af7`).
   - guest gauge word `0x089d8478=0x14` (level 20) with the 4011 mV table.
2. **Unplug/replug** with `/run/podium/usb-cable-sim` `0` then removed:
   - runner log: `99 %, charging` → `99 %, on battery` → `99 %, charging`
   - native status-bar battery icon followed the transition; all temporary files
     restored/removed. `/data/podium/usb-present` is `computer`.
3. **External resting (`Not charging`)** with a temporary loop rewriting
   `/run/y2/power.json` (percent 99, status `"Not charging"`, charging false,
   full_latched false) for ~20 s, then restoring the real file:
   - runner log: `power: host battery 99 %, external, not charging` → restored
     `99 %, charging`
   - `native-menu-not-charging-plug.png`: native battery icon with the plug
     mark instead of the charging bolt (frame hash `d7aa167a`) after the main
     menu was redrawn. The static screen did not redraw by itself during the
     override window; the guest reads the charger-status pin and MBCS2 when it
     updates the status bar.
   - host tests cover MBCS1 `0x03`, MBCS2 `0x2b`, MBCS3 `0xc0`, charger pin
     high, INT3.CHGHALT and its clear-on-read path.
4. **Follow-up binaries (runner c76816dd, emulator 81a01885):** after restart,
   runner log `power: host battery 99 %, charging`; panel frame hash `6b8e4172`
   (native battery + charging bolt); seed still contains only
   `battery-percentage.rvx.quarantine`. The unplug/replug and `Not charging`
   observations above were made on runner 3cf79ffe before this follow-up build;
   the follow-up changes do not alter the S5L8702 battery model.

### Earlier pass (runner 4144fb32, before the final `'r'`/curve/INT3 changes and extension removal)

These captures are retained as history; they include the old numeric
`battery-percentage.rvx` display (76 % at 4.15 V) and the old 4160 mV curve:

1. Real 99 % Charging showed the status-bar charging bolt and no forced
   full-screen Charged (`connected-charging.png`).
2. Unplug/replug changed the icon and runner log (`unplugged.png`,
   `replugged.png`).
3. Temporary 1 % charging override drove guest gauge `0x089d8478` 22→0→22 and
   the Charging screen (`low1-charging-5s.png`, `low1-charging-9s.png`).
4. Temporary `full_latched` override showed the guest full-screen Charged
   (`full-latched-charged.png`, frame `cf9d7325`), then returned to Charging
   (`after-full-charging.png`, frame `9a10024c`).
5. Temporary 50 % and 20 % host overrides moved the guest gauge level word
   0x14→0x0a and 0x14→0x04 respectively, then restored 0x14.

Raw tail from the post-audit run: `live-tail-post-audit.txt`. Temporary files
`/tmp/power.real.json`, `/tmp/fake-notcharging.json`, `/tmp/runner-y2.new`,
`/run/podium/usb-cable-sim` were removed; `/run/podium/word-watch` was cleared.

## Checks

- `sh firmware/poc/tests/test-s5l8702.sh` PASS (including INT3.BATFULL and
  INT3.CHGHALT latch/clear checks)
- `sh firmware/poc/tests/test-pmu-cable.sh` PASS
- `sh firmware/poc/tests/test-power.sh` PASS
- `sh firmware/poc/tests/test-patches.sh` PASS
- `tools/hwmap check` 189 rows, all sources agree
- `sh firmware/poc/tests/test-keep-awake.sh` PASS (adds `'r'` external-resting case)
- `tools/test-fetch-reprise` PASS (excluded `battery-percentage` not seeded or recorded)
- `python3 firmware/poc/tests/test-iridium-reprise-update.py` PASS on macOS with a
  stub `pidof` (image round trip skipped: host has no `mkfs.vfat`/mtools);
  bundle, install and rollback exclude `battery-percentage`
- `sh -n` on `iridium-reprise-sync` and `iridium-reprise-extensions`; a stub-volume
  sync check removed `battery-percentage.rvx` from seed/volume while keeping other
  extensions

## Not verified

- Camera frame of the player (Mac camera returned black).
- Paired real iPod Classic observation (not tested on real hardware).
- A separate `Please Charge` screen at 0-2 % on cable; the earlier pass reached
  gauge level 0 and the Charging screen, but that title was not observed.
- Real platform full-latch transition (the live pack stayed at 99 % Charging;
  the full-latch path was driven with a temporary gauge override and covered
  by host tests).
- Automatic status-bar redraw timing on an external-resting transition; the
  icon was confirmed after a menu redraw, not while the static screen idled.
