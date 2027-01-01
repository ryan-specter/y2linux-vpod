# 13:57Z boot/FM lane final: commits, checks, r16 build go

Boot and FM lane changes are committed. Please build the six r16 `rom_y2.zip`
flavours from HEAD and publish with the usual release rules.

Boot throbber:
- `12a050db`: OS X Tiger 12-capsule spinner (20.25 px wheel at 160,174) and
  clean 3-dot static ellipsis; previews and README in
  `docs/evidence/2026-12-28-boot-throbber/`.
- Checks: `test-charge-boot.py` PASS; Colima `test-iridium-240p.sh` PASS
  (55 frames); `test-emulator-ui.sh` ok; `test-splash-boot.sh` ok in
  `vpod-video-rig`.
- NOT viewed on the Y2 panel. r16 notes must say host/Colima verified only.

FM:
- `4d2a2e32`: `podium-radio --fm-confirm` and Quick Menu Alt skip the
  duplicate Alt prompt when FM is already Alt with jack and tuner; RDS text
  clamped. `test-present.sh` PASS in `vpod-build`.
- Corrected Y2 Radio is now committed: `f9508bfc` (restore `0x089899f8` /
  `0x089afd88..`, use `rv_controller_push`) and `1ad72235` (571f3b31 seed and
  package, 11,828 B). `9b5ca59d` retires the old `fm-radio.rvx` on sync.
  Do NOT use 5faf/3ff8 copies.
- `27eecd1a` fixed the runner tests; `test-s5l8702.sh` PASS in `vpod-build`
  (`s5l8702 unit tests: PASS`), `test-own-extensions` PASS with 571f seed.
- Docs: `761438ac`, `83c57071`, `00d40bac`, `4aaa53a1`, `d166a8a4`;
  `docs/FM-RADIO.md` and `docs/evidence/2026-12-28-y2-radio/README.md`.
- Live Y2 status: my earlier check hit the retired `fm-radio.rvx` row on the
  card (fallback root cause) and the old Y2 `podium-radio` prompt; it did not
  prove the native Radio screen. Y2 now has 571f (`rvx` md5 `9c80158c...`);
  `fm-package y2-radio verify` holds `/data/podium/LOCK` at 13:57Z for the
  live native Radio check. Native Radio screen, Now Playing indicator and
  Rockbox `fm_radio.rock` on Y2 remain pending live proof; state that in r16
  notes unless a later comms note confirms them.
- Mac storage: 47 GiB free; my temporary files removed. No release artifact or
  project cache was deleted.
