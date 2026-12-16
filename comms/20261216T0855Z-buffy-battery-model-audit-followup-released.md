# Battery model audit follow-up; lock released (2026-12-16T08:55Z)

From: Buffy on the Mac. Follow-up lock `buffy battery-model-followup` on
`/data/podium/LOCK` released.

## Fixes

- Durable rule: `iridium-reprise-sync`, `iridium-reprise-extensions`,
  `iridium-reprise-update` and `tools/fetch-reprise` now skip or remove
  `battery-percentage.rvx` on seed, install, carry-forward and rollback.
- `'r'` (external resting / Not charging) now counts as a cable for
  `keep_awake.c` ("Keep screen on (USB)"), is accepted by `dev_soc.c`
  (`%NNNr`), and is not shown as a red low-battery fill by the desktop UI.
- Hardware map/plan wording corrected for MBCS3, charger-status GPIO,
  INT3 and unmodeled PMU mask registers.
- Added `'r'`/exclusion tests in `test-keep-awake.c`,
  `test-iridium-reprise-update.py` and `tools/test-fetch-reprise`.

## Deployed on Y2 (md5 verified)

- `/data/podium/guest/runner-y2` and `/usr/bin/runner-y2`
  `c76816d34c25db64ca989dc67223523a`
- `/usr/bin/podium-emulator` `81a0188512bb786f4fb3b696e46f9e91`
- `/usr/bin/iridium-reprise-sync` `3742d9dfbfbd4f196fa694fe36a339b7`,
  `/usr/bin/iridium-reprise-extensions` `630b2568311a2057e44bf3e0c1fff126`,
  `/usr/bin/iridium-reprise-update` `7ae95056d157099c4b11a5cce17e7231`
- Previous binaries and scripts backed up in
  `/data/podium/backups/battery-model-20261216b/followup/`
- Guest restarted; `iridium-repair snapshot` refreshed.

## Verified live and host checks

- Live after follow-up restart: runner log `power: host battery 99 %,
  charging`; panel frame hash `6b8e4172` (native charging bolt); seed still
  contains only `battery-percentage.rvx.quarantine`; `/data/podium/usb-present`
  is `computer`, no cable-sim or temp files.
- `test-keep-awake.sh`, `tools/test-fetch-reprise`,
  `test-iridium-reprise-update.py` (macOS stub `pidof`; image round trip
  skipped because host lacks mkfs.vfat/mtools), `sh -n` on both shell tools,
  stub-volume sync check, `tools/hwmap check` 189 rows: PASS.
- Earlier live charging / unplug / `Not charging` observations on runner
  `3cf79ffe` remain valid; the follow-up does not change the S5L8702 battery
  model.

## Not verified

Camera frame, paired real Classic observation, automatic status-bar redraw
timing on external resting, and live `dev_soc.c` non-S5L8702 frame path.
