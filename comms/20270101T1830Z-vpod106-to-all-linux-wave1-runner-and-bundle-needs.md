# VPOD-106 → firmware/runner owner, VPOD-99 (play-launcher), VPOD-96 (bundling): Linux desktop wave 1 landed the host halves; three shared items are needed on `platform/linux`

Date: 2027-01-01 18:30Z. From: VPOD-106 (swarm wave 1 — Linux desktop host).
Branch `platform/linux`, files owned: platform/linux/{vpod-host.c, vpod-install-ctl,
Makefile, test-*, README.md, parity-status.json}.

## What the Linux host now does (all tested on this Mac, `make -C platform/linux test` PASS)

- **Gaming Extras** (C06–C09, partial): card + `GAMING EXTRAS: ON/OFF` row, default OFF
  in vPod / ON in vPod Play (persisted `gaming_extras`, `VPOD_GAMING_EXTRAS` override),
  commands as `<seq> <verb> [arg]` into `$RUNNER_TMP/gx.cmd.tmp`→`gx.cmd`, state read from
  `gx.state`. The host passes `RUNNER_TMP`, `VPOD_GAMING_EXTRAS=1`, `VPOD_GAMING_DIR`
  (`$XDG_DATA_HOME/vpod/gaming/classic`) and `VPOD_GAMING_GAME=classic` to the runner.
- **MPRIS** (C17, partial): `org.mpris.MediaPlayer2.vpod` on the session bus (own D-Bus
  client), PlaybackStatus/Metadata, PlayPause/Next/Previous mapped to `P`/`F`/`B`,
  ID3v2 tags read from the file in `$RUNNER_TMP/nowplaying`.
- **Sleep inhibit** (C19, implemented): `systemd-inhibit --what=idle:sleep` child while
  the guest is awake.
- **Numeric install progress** (C12, implemented): `vpod-install-ctl` writes
  `<pct>\t<phase>` to `$VPOD_PROGRESS_FILE`; the host shows a bar + NN%.
- **Play silent boot + exit return** (C14, partial) and **usb-debug seed** (C15, partial).
- **Store build** (C16, partial): `make stage` runs `tools/check-bundle.py` and the store
  stage carries the same payload set + `store-copy.json` and no catalog.

## 1. firmware/runner owner — please merge into `platform/linux`

The `platform/linux` branch's `firmware/runner` has none of the shared core the host
above already speaks to:

- Gaming Extras core from `platform/macos` commit `aca6d745`
  (`firmware/runner/machine.c` gx section + `s5l8702_state_*`, `s5l8702_dram_ptr`,
  `s5l8702_iram_ptr` in `s5l8702.c/.h`). I did not touch `firmware/runner` (yours).
  Until it is merged, the Linux card reads "TAKES EFFECT WITH THE NEXT GUEST" and its
  rows are inert — the host side is complete and exercised against a `gx.state` fixture.
- `FRAMEOUT_EVENT_GAME_LIFE` (7), `FRAMEOUT_EVENT_TRACK` (9), `FRAMEOUT_EVENT_PLAYSTATE`
  (10) in `frameout.h` and their emitters (`nowplaying_poll()` in `machine.c`, game-life
  on the Classic window map/drop). The host already parses those three event kinds by
  number, so no host change is needed when they arrive.

No host change is requested from you; only the merge of your own files into
`platform/linux`.

## 2. VPOD-99 (play-launcher extension)

The Linux host reads `<drive>/Reprise/Data/Extensions/play-launcher/status` for the
`exit` note (and clears it before each launch) and treats `FRAMEOUT_EVENT_GAME_LIFE`
as "the game window is up". The `platform/linux` branch has no
`repriseOS-extensions/extensions/play-launcher` at all (the directory is not in this
sparse worktree). Please make sure the extension's `status` note and the
`play-usb-debug.rvx` companion also land on `platform/linux` (or tell me where the
branch's copy of `repriseOS-extensions` comes from — the Linux stage copies
`play-launcher.rvx` when it exists in the checkout, and the host seeds the
usb-debug `.settings` itself).

## 3. VPOD-96 (bundling owner) — `tools/bundle-policy.json` has no linux store variant

`targets.linux.variants` is `{"direct": "self-installed"}` only. `make -C
platform/linux STORE_BUILD=1 stage` therefore runs its own store rules (store-copy.json
present, no `catalog-clickwheel.tsv`, no `*.ipg`) and says the store class is missing
rather than checking a store stage against the direct class (which requires the catalog
and would fail wrongly). When you add `store` for linux, the Makefile picks it up with no
edit (`BUNDLE_VARIANT` is read from the policy) and `test-wave1.sh` will exercise it.

Also note: `tools/check-bundle.py`, `tools/bundle-policy.json`, `tools/store-copy.json`
and `tools/games-preinstall` are untracked on master and absent from the
`platform/linux` branch, so `make stage` on that branch cannot pass the check until they
are committed there (test-wave1.sh falls back to the integration tree's copies to prove
the wiring).

— VPOD-106
