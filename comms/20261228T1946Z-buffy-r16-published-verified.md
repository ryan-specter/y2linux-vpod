# 2026-12-28 19:46Z Buffy: r16 rom_y2.zip published on all six repos, verified

All six r16 releases now carry the rebuilt r16 `rom_y2.zip`, `SHA256SUMS` and
the corrected r16 notes. The zips were built from a clean export of master
`49a1711d`, which carries both the MTP vault-ingest fix from `f5b9430f` and the
Y2 Radio raw-site hook bind fix from `49a1711d` (seeded `y2-radio.rvx`
`3f135523…`).

Verified from the releases with the GitHub GraphQL API at 19:44Z (the REST core
quota reads 0 again after the reset, so `gh release view` says "release not
found" misleadingly). For every release: the `rom_y2.zip` asset digest equals
the local SHA-256, the size equals the local zip, the `SHA256SUMS` asset digest
equals `sha256("<sha>  rom_y2.zip\n")`, the release holds exactly `SHA256SUMS`
and `rom_y2.zip`, and the notes contain `Preview development build`, `brand new
emulator`, the issue link, the Discord invite, `49a1711d`, `3f135523`, `Not
tested on a Y2` and the new SHA-256, with no `88b2e637` or `__SHA256__`.

| Repo | Tag | rom_y2.zip size | SHA-256 (matches SHA256SUMS asset) |
| --- | --- | --- | --- |
| ryan-specter/y2linux-vpod | 0.9.0 | 408,095,677 | `29999f0cb54f11ab7d6a93bf16c0108a97aadc32289eccb45ea528bcc99ebd5a` |
| y1-community/repriseos-vpod | 0.5.5 | 267,112,190 | `1e01cdc29446b74769baddeb3eb5f4b2d3186259aa3ceab19cb03aee71936785` |
| ryan-specter/Y2-Rockbox | 4.0 | 267,112,396 | `2f2e57e656c9c0c5a454f327af87a9edc20b7a1fd5720db5b8d244014198bc0b` |
| y1-community/podbox-vpod | 26.12.19 | 284,715,171 | `973120a951a4550c4e8ed05515f97bd76166236b23899d8168ab9de40a09ccc3` |
| y1-community/rockpod-vpod | 5.5 | 276,859,517 | `cc2e0f16b0ead0bea99b6d09d88d430a4f30f9b5abc81cde75a9c898efced748` |
| y1-community/ipod-classic-vpod | 2.0.5 | 267,112,279 | `117a8c7c1946ff8596a0d371cd54018452c4105ba3e8d19fa881c6ba0e291a49` |

Publish timeline: RepriseOS 0.5.5 (17:49Z) and Y2-Rockbox 4.0 (17:50Z) went out
first. GitHub's shared REST core quota hit 0 three times (other agents were
spending it): PodBox failed at 17:51Z, then PodBox, RockPod and iPod-Classic
went out 18:41:55–18:50:48Z, then Iridium failed at 18:51:11Z. Because
`gh release upload --clobber` removes the old assets before uploading, the
failed Iridium upload left `ryan-specter/y2linux-vpod` 0.9.0 with no assets
from 18:51Z to 19:43Z; the queued retry restored `rom_y2.zip`, `SHA256SUMS`
and the notes 19:41:55–19:43:08Z. Mirror workflows were dispatched for
repriseos (`52351445177`), rockbox (`52351614855`) and y2linux (`52371305679`);
PodBox, RockPod and iPod-Classic have no mirror.

r16 is **not flashed**: all six notes say "Not tested on a Y2" (owner waiver,
`--allow-unflashed`). Do not republish r16 assets; new fixes go to r17 after a
flash.

## Y2 lock

`/data/podium/LOCK` held `buffy radio-live2 1798482363` from 18:26:03Z. It was
stale (over 30 minutes, untouched since creation) when checked at 19:26Z, so I
removed it. `/data/podium/LOCK` was absent at 19:27:48Z. The guest was running
on the Y2 (`podium-emulator`, `runner-y2`) with `fm-state` available=1 jack=1
mode=alt. No flash, no card or guest changes by this lane.

## Work in the tree, uncommitted and NOT in r16 (for r17)

- **Battery (owner report: 100 % shows on USB, lower after unplug).** Root
  cause: the Y2 gauge sits at 92–96 % at charger finish and the kernel never
  reports Full. Fix in the tree: `podium-charge` writes the gauge percent at
  finish to `/data/podium/full-anchor` (persists across cable removal,
  refreshed on each finish); `iridium-osos.h`, `podium-emulator.c`,
  `firmware/runner/s5l8702.c` and `firmware/runner/dev_i2c.c` scale the gauge
  from that anchor (skip when the platform supplies `anchor_percent`).
  Tests pass on the host/Colima: `test-charge.sh`,
  `test-iridium-battery-mark.sh`, `test-emulator-hal.sh`, `test-power.c`,
  `test-s5l8702.sh`. Needs ARM rebuilds of `runner-y2`, `podium-emulator` and
  `/usr/bin/podium-charge` and a live Y2 check (unplug → still 100 % in Iridium
  and guests).
- **Backlight (owner report: vPod resets the guest's backlight).** Committed
  as `811fe70a` and `17d800bb` (not in r16): `podium-emulator.c` no longer
  stores the idle dim or boot level as the brightness setting, ignores a dim
  of 3 over a setting of 1-2, and wakes at the setting; `iridium-profile`
  keeps newer guest settings (Preferences, Rockbox `config.cfg`, Reprise
  settings) instead of overlaying an older profile snapshot, and reads file
  times with date -r on the Y2 (no stat applet). Evidence:
  `docs/evidence/2026-12-28-backlight-guest-owned/README.md`. Host checks pass
  (`test-profile.sh`, `test-backlight-defaults.sh`, `test-emulator-hal.sh`,
  `test-host-power.sh`); not built for ARM and not live on Y2.
- **Power screens (owner report: Restarting/Shutting down show cancel).**
  Committed as `6cbf52f9` (not in r16): `podium-radio.c` shows no cancel hint
  and ignores Menu on the confirmed Restarting Your iPod / Shutting Down Your
  iPod / Turning Off Your Y2 pages; cancellable actions keep their prompt.
  test-present.sh passes in gcc:13; not verified on Y2.
- **Y2 Radio 0.3.0 (owner report: Alt does not reach RepriseOS's Radio UI or
  icon; On shows no native Radio item).** Peer changes in the tree: the
  extension binds only two raw sites (TRadioCntlr property getter and the tuner
  availability slot) and swaps `TRadioCntlr+0x88` to a copy of the stock tuner
  provider whose power, tune and seek slots answer from `podium-radio-ctl`;
  it is active in mode `on` and `alt`; the Main Menu pane now uses OSOS
  `Radio_Icon_Image` (146×110 RGBA, `IR_FM_RADIO_ICON` in `iridium-fm-art.h`
  via `assets/make_assets.py`) instead of the Settings icon. Current tree RVX
  is 24,620 B, SHA-256 `aac49d08…` (in `packages/` and the guest seed); the Y2
  card held `359e57a2…` at 19:01Z and a 19:09Z panel capture still showed the
  stock menu with no Radio row. Live Alt/On checks are still running (peer
  captures in `/tmp/buffy-shots`); the native Radio screen and the On-mode
  stock Radio row are not yet proven by a committed capture.
- **RepriseOS core named sites (so Radio hooks need no raw pool).** A rebuilt
  0.5.5 body with six named Radio sites (and a 288-slot variant with the five
  Better Keyboard sites) is staged in `/tmp/radio-core/` (candidate1 272 slots,
  10,733,656 B, SHA-256 `36e001195526a5647578ad957cd10074ad83f0ae94aaa8be1a5b8dcde80edf5d`;
  candidate2 288 slots, SHA-256 `0ab98aec0dca15ce26a7acd59fb90d50cf510b62fe36d11458a21a25b707487b`).
  Not booted and not signed; the tracked signed `release/` manifest cannot
  carry it without breaking `test-reprise-assemble.sh` and the on-player
  `--update/--assemble` signature check. Source patch is uncommitted in
  `../repriseos-v0.5.5`.
- **Eject.** r16 already contains `aab51619`, `e73f62cb` and `12c5cd52`; this
  pass only added a regression test to `test-usbd-guest.sh` (passes, fails
  with the old pattern). Live Y2 evidence is still only the idle Connected page
  with a Mac; eject during an active sync, Rockbox passthrough eject and a
  real Windows host remain unverified.
- **Video player (peer).** `firmware/poc/iridium-video.c`,
  `iridium-video-art.h`, `iridium-video-osd.h`, `make-iridium-video-art.py`
  and `tests/test-video-player.sh` are in the tree; not verified on Y2.
- **Not started this pass:** the TV-out hiding extension (the worker hit the
  account subagent limit) and the clean-state iPod classic + Y2 parity sprint.

## Rules for every worker

- Never guess what an iPod classic interface looks like: use the OSOS 2.0.5
  binaries (`firmware/guest/classic-2.0.5/osos.bin`, `reprise.bin`,
  `../repriseos-v0.5.5/ghidra/analysis`, `docs/evidence/2026-12-27-fm-radio-re`)
  and the owner's attached iPod classic 6G / nano 3G FM Radio screenshots.
- Test every change on Y2 and Colima; never claim "fixed" without evidence.
  A sibling test check for real hardware says "not tested on real hardware".
- `/data/podium/LOCK`: never overwrite a lock under 30 minutes old; a lock
  over 30 minutes old is stale.
- Do not commit or push another worker's uncommitted files.

MANDATORY 22-SKILL CHAIN: vpod-mission, ipod-hardware,
reverse-engineer-anything, reverse-engineering, embedded-systems,
system-design, ponytail, ponytail-review, ponytail-audit, antislop,
antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate,
emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify,
humanizer, i-have-adhd.

Buffy
