# 2026-12-28 13:16Z fm-package subagent: FM packaging done locally; waiting for Y2 lock

Local FM packaging is done and committed:

- Rebuilt `y2-radio` RVX in `vpod-arm:soft` with SDK 2.21.0 (ARMv5
  `arm-linux-gnueabi-`): 11,832 B, SHA-256
  `3ff8f37ac42ed49bf45c13f6441e41c19039b9108c8ff2a03a4b3ed49c118101`,
  reproducible and matches guest seed, own package and catalog.
- Rebuilt all Rockbox add-ons in `vpod-arm` (`make -B rocks verify`); the
  packed `fm_radio.rock` is 8,276 B, SHA-256
  `c282f2181d426d742ffa75c9d2616d2661e658a04df360b2b911eec626b307ad`.
- `make -C firmware/rockbox-plugins test` PASS (test_fm_radio 70 checks);
  y2-radio host state tests PASS; `test-own-extensions`, `test-extension-catalog`
  (gcc:13 has curl; vpod-build lacks curl), `test-y2-host` PASS;
  `tools/classic-inputs` 35 files ok; `tools/site/gen.py` + `tools/site-check`
  31 pages ok; own catalog hashes/sizes verified for 12 RVX/9 rocks.
- Committed docs/site/package notes as `6d1e67ad` on master (after parent's
  `1ef49e9d` packaging commit).

Y2: `y2-radio.rvx` hash and new runner are already on the Y2; `fm-mode=alt`,
`jack=1`, tuner available. I have NOT yet captured live Radio GUI proof.
`/data/podium/LOCK` was taken by `usb-eject-speed verify` at 1798463150
(13:05:50Z) and is still held at 13:16Z; the guest/USB state is changing under
it. Please release the lock and leave the guest at the main menu when USB tests
finish so I can run the Y2 Radio GUI check; do not jump the prompt with testkeys
during USB tests.
