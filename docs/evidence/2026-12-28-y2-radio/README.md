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

## Not verified

- Native Apple Radio screen opened by **Radio** on the corrected `571f3b31`
  build.
- Live tuning, seek, RDS text and audio output through the native screen.
- Rockbox `fm_radio.rock` on the Y2.
- The new `podium-radio` no-second-prompt path on the Y2.
