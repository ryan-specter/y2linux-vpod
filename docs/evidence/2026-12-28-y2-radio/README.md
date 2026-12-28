# Y2 Radio extension live check (28 December 2026)

What was checked on the live Y2 over SSH, with the `y2-radio` extension, FM
mode `alt`, a plug in the 3.5 mm jack, and the tuner available
(`podium-radio-ctl fm-state`: `available 1`, `jack 1`, `mode alt`, `khz 87500`).
Panel images are `/usr/bin/iridium-screenshot` captures of the Y2 panel
(480x360), copied to the Mac. The Mac camera did not include the Y2 in its
frame, so there is no camera proof. No microphone recording was made: the
native Radio screen did not open in this pass, so there was no tuner audio to
record.

## What the live guest showed

- `panel-sync-do-not-disconnect.png`: after boot with the guest's own USB
  bridge connected, the guest showed Apple's blue "Synchronizing / Do not
  disconnect." screen. This is normal while the Mac holds the guest USB disk.
- I set `podium-radio-ctl present-set charge` and sent a guest restart
  (`podium-radio-ctl guest-restart`) so the guest ran with charge-only USB.
  The guest then entered the RepriseOS Main Menu and stayed responsive.
- `panel-radio-row-listen.png`: in the Main Menu, selecting **Radio** showed
  the pane text "Listen to FM Radio". **Correction:** this did not prove that
  `y2-radio.rvx` was the active row. The Y2 card's `/Reprise/Extensions`
  contained both the retired `fm-radio.rvx` and `y2-radio.rvx`. The old
  extension's Radio row shows the same pane and only calls `fm-open` (Classic
  Radio). Commit `9b5ca59d` now retires the old `fm-radio.rvx` during sync and
  `1ad72235` seeds the 571f build; the live proof with both in place is still
  open.
- `panel-old-alt-prompt.png`: pressing Select on Radio did **not** open Apple's
  Radio screen. The front end received `fm-open`; the Y2's
  `podium-radio --fm-confirm` (the older binary without commit `4d2a2e32`)
  showed "Switch to Alt mode?" with Back / Continue. Choosing Back returned to
  the menu. The emulator log recorded `fm: radio requested; asking` and
  `fm: start cancelled`.

## Package state during this check

The RVX on the Y2 during this check was `5fafc9c6...` (11,832 B, md5
`871aacfc...`), built from the briefly committed `0x0898a1f8` / `0x089b0568`
vtable addresses in `d6772fcc`. Those addresses are wrong: they came from a
stale `arm-disasm` body offset. The original `da118fcd` addresses
(`0x089899f8` and `0x089afd88..`) are correct.

Commit `f9508bfc` restores those addresses and pushes the native screen with
`rv_controller_push(ctx->controller, controller)`. Commit `1ad72235` seeds the
rebuilt 11,828 B, SHA-256 `571f3b31...` RVX in the guest and own package. It
was not deployed to the Y2 during this capture. The Alt-ready no-prompt fix
(`4d2a2e32`) was also not deployed on the Y2 yet. The live native Radio
screen check with 571f and the retired `fm-radio.rvx` removed is still open.

## Checks that passed

- Host/Colima `firmware/poc/tests/test-present.sh` passes, including the
  Alt-ready `--fm-confirm` regression.
- `firmware/rockbox-plugins` `make test` passes with 70 `test_fm_radio` checks.
- `y2-radio` host state tests, `test-y2-host`, `test-own-extensions` and
  `test-extension-catalog` pass.
- Colima `test-s5l8702.sh` compiles with no FM truncation warnings (the later
  direct-view overlay failure was fixed in `27eecd1a`).

## Later check with 3f135523 (16:37-16:41Z)

With the `571f3b31` RVX on the running Y2 the Radio row did **not** appear.
Cause found in the RepriseOS 0.5.5 source (`payload/rvx/hooks.c`,
`RVX_HOOK_SLOTS` 256, 248 named sites): all extensions share 8 raw-site
slots. Better Keyboard binds 5 and YouTube Music 1; `y2-radio` declared its
6 hooks in the descriptor, so the third bind returned NO_MEMORY and a failed
descriptor bind stops the module from loading (docs/hook-sites.md) - the row
never registered. All six site words match the 0.5.5 image at file offset
`address - 0x7ff4868`, so the addresses are correct.

Commit `49a1711d` moves the hooks out of the descriptor: `open_radio` binds
them at run time with `rv_hook_bind` (API 2.0, present in 0.5.5) after the
native controller is created, unbinds on unload, and falls back to Classic
Radio (`fm-open`) if the pool refuses. Rebuilt RVX: 11,972 B, SHA-256
`3f135523...` (seeded in the guest, MANIFEST, REPRISE-VERSION and own
catalog). The RVX was copied live to `/data/podium/guest/classic/extensions/`
and `/data/podium/own-extensions/`, the conduit restarted, `fm-mode alt`, plug
in the jack.

- `panel-radio-row-restored.png`: the Main Menu now shows **Radio** between
  Voice Memos and Settings.
- `panel-radio-selected-restored.png`: **Radio** selected; pane caption
  "Listen to FM Radio".
- Selecting Radio logged `fm: radio requested; asking` and `fm: stopping the
  guest for the radio`: with 2 free raw slots the native hook bind fails, so
  the extension took the Classic Radio fallback (the old `podium-radio --fm`
  prompt). Killing that prompt returned to the menu and the guest restarted.

Still open: the native Apple Radio screen needs at least 4 free raw sites
for its tuner hooks. On RepriseOS 0.5.5 with Better Keyboard enabled it
cannot bind them; a core named site for the Radio tuner or fewer raw sites
in Better Keyboard would be needed. Native screen, live tune, Rockbox FM and
the no-second-prompt `podium-radio` path remain unverified on the Y2.

## Not verified

- Native Apple Radio screen opened by **Radio** on the corrected `571f3b31`
  or `3f135523` build.
- Live tuning, seek, RDS text and audio output through the native screen.
- Rockbox `fm_radio.rock` on the Y2.
- The new `podium-radio` no-second-prompt path on the Y2.
