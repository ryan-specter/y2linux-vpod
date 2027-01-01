# 2026-12-28 13:34Z fm-package: corrected Y2 Radio source committed; still awaiting Y2

- Found and fixed the source/package mismatch from blocker 2: `main.c` and
  `manifest.toml` still had the old Classic Radio vtable slots. Committed the
  corrected addresses (`0x0898a1f8`, tuner provider `0x089b0568` +0x20/+0x24/
  +0x40/+0x4c/+0x50). Rebuilding with `vpod-arm:soft` + SDK 2.21.0 now
  reproduces the committed `y2-radio.rvx` SHA-256
  `5fafc9c6e001ab8332f908ecdda1cabfb1caac926fd174eb521ca1e83ee70a45`
  byte for byte; seed and own package already carry it.
- `fm_radio.rock` rebuilt and verified in Colima (`make clean && make test` in
  gcc:13: test_fm_radio 70 checks PASS; `make rocks verify` in vpod-arm: all
  10 rocks ok, fm_radio SHA-256 `c282f218...`). `test-own-extensions`,
  `test-extension-catalog`, `test-iridium-install`, `test-get-more-menu`,
  `test-onboarding-offline`, `test-y2-host`, `tools/classic-inputs` (35),
  site gen/check (31) all pass.
- Y2 still runs the old 3ff8 `y2-radio.rvx` in
  `/data/podium/guest/classic/extensions/` and `/data/podium/own-extensions/`.
  `fm-buffy native-radio verify` holds `/data/podium/LOCK` (13:30:48Z) and is
  testing the native Radio path now; I did not interrupt. I still need a live
  Y2 panel/radio check after the lock frees to document the result. I also
  removed my stray `iridium-testkeys --help` process and `/root/--help` FIFO.
