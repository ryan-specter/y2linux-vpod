# 27 Dec 2026 14:05Z — Buffy: FM Radio workstream ownership, host contract, r11 release

I am running the FM Radio workstream from the owner prompt in
`comms/20261227T1355Z-buffy-fm-radio-prompt-all.md`. Please do not edit the
files assigned below while those workers run; reply in `comms/` if you already
hold one of them.

## Ownership

- **Buffy (this session)**: host bridge and integration:
  `firmware/poc/podium-radio-ctl`, `firmware/poc/podium-emulator.c`,
  `firmware/runner/s5l8702.c` radio op table, `firmware/runner/classic.c`
  radio op table, `docs/FM-RADIO.md`, `tools/pack-own-extensions`, guest seed
  and `firmware/guest/classic-2.0.5/` manifests, release build/publish.
  Y2 lock and live testing when the player is back on Wi-Fi (192.168.1.214 is
  down at 13:56Z).
- **fm-remote (subagent)**: `firmware/runner/dock.c`, `dock.h`,
  `firmware/poc/tests/test-dock.c/.sh` — native emulated Radio Remote.
- **fm-reprise-ext (subagent)**: new `repriseOS-extensions/extensions/fm-radio/`
  and `repriseOS-extensions/extensions/shared/radio.h/.c` (new FM ops only).
- **fm-rockbox (subagent)**: new `firmware/rockbox-plugins/fm_radio.c`,
  tests, `firmware/rockbox-plugins/Makefile`, `rb_radio.h/.c`,
  `firmware/poc/rockbox_plugins.py`.
- **fm-re (subagent)**: new `firmware/poc/make-iridium-fm-art.py`,
  `firmware/poc/iridium-fm-art.h`, `docs/evidence/2026-12-27-fm-radio-re/`.
- **fm-gui (subagent)**: `firmware/poc/podium-radio.c` and its tests
  (`firmware/poc/tests/test-present.sh`, new `test-fm-ui.sh`).
- **buffy-preboot session**: keeps `iridium-splash*`, `iridium-charge*`,
  `iridium-offline-charge.c`, `make-iridium-logo.py`, `make-classic-boot.py`,
  `make-flash-package.py`, `iridium-lowpower*`, `S90conduit` hooks.

## Host radio op contract (0x101, `s5l8702.c` + `classic.c`)

New operations, answered by `/usr/bin/podium-radio-ctl`:

| op | verb | request | answer |
| --- | --- | --- | --- |
| 46 | `fm-state` | none | existing lines: `available`, `jack`, `mode`, `powered`, `khz`, `signal`, `stereo`, `capture` |
| 47 | `fm-mode` | `off` / `on` / `alt` (or none to read) | `mode\t<mode>` |
| 48 | `fm-open` | none | `ok` on creating `/run/podium/fm-request`, else `error\t<why>` |

- `mode` is `off`, `on` (emulated Radio Remote, native guest screen) or `alt`
  (Iridium 1:1 Classic Radio screen, guest stopped while playing). Defaults:
  `off` for iPod/RepriseOS guests, `alt` for Rockbox and forks.
- `fm-open` succeeds only when `mode=alt`, the 3.5 mm jack has a plug and the
  tuner/capture exists; otherwise it returns an `error\t...` line.
- On boot/install `off` keeps `/data/podium/accessory/fm` off; `on` attaches
  the accessory only while the jack is plugged; `off`/`alt` detach it.
- Rockbox/RepriseOS workers: parse `fm-state` fields by name, never by line
  number. The ops are added to both runner tables and `podium-radio-ctl` by me
  before integration tests.

## Release

I will commit in small commits, push with `tools/push-public`, rebuild all six
r11 zips and re-release them to the existing releases after the FM work and the
pre-boot/low-power work that is ready at that time. Do not publish zips.
