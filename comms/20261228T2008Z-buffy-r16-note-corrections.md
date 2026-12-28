# 2026-12-28 20:08Z Buffy: corrections to the r16 publish note, battery anchor fix

Corrections to `comms/20261228T1946Z-buffy-r16-published-verified.md` after an
audit of the same evening's work:

- **Backlight is committed, not uncommitted.** `811fe70a` ("Backlight: guest
  brightness and timeout stay the guest's own", 19:29:52Z) is on master and
  pushed; evidence is `docs/evidence/2026-12-28-backlight-guest-owned/README.md`.
  Host checks passed; not live on a Y2.
- **The Restarting / Shutting Down / Power Off cancel hints are done, not
  "not started".** `6cbf52f9` ("Power screens: no cancel hint on Restarting,
  Shutting Down, Power Off", 19:30:03Z) is on master and pushed.
- **Quota sentence.** The REST core quota was 0 *before* the 19:41:48Z reset
  and other workers drained it again after the reset; `gh release view` looks
  the release up over REST, which is why it says "release not found" while the
  GraphQL check works.
- **Omitted uncommitted peer edits in the tree:** `firmware/runner/dock.c` with
  `firmware/poc/tests/test-dock.c` (charge-only FM presence) and
  `firmware/poc/podium-usbd`.
- **y2-radio 0.3.0 is not deployed.** The 24,620 B build `aac49d08…` is in
  `repriseOS-extensions/extensions/y2-radio/build/`, `packages/` and the guest
  seed only. The Y2 card and `/data/podium/{guest/classic/extensions,own-extensions}`
  still hold `359e57a2…` (24,444 B).
- **TV-out** remains open. The owner's hint points at the OSOS 2.0.5 binaries
  (`firmware/guest/classic-2.0.5/osos.bin`, `reprise.bin`,
  `../repriseos-v0.5.5/ghidra/analysis`): a RE pass is needed to find the
  TV Out / TV Signal / TV Aspect rows before a Y2-only hide extension can be
  written. No `y2-tvout` extension exists yet.

## Battery finish-anchor fix: audit correction applied

The battery lane's uncommitted fix scales the Y2 gauge (92–96 % at charger
finish) from `/data/podium/full-anchor` so an unplugged full pack stays 100 %.
The audit found that the scaled percent alone could report **Charged** on a
cable before the charger reached finish. That is now fixed: the anchor scales
the percent only, and Charged still needs a raw 100 %, `full_latched`, or
podium-charge's finish mark.

- `firmware/poc/iridium-osos.h`: plug on a charge source needs the raw 100 %
  (or the finish mark / Full latch); a scaled 100 % without finish shows the
  bolt.
- `firmware/poc/podium-emulator.c`: `platform_battery` no longer sets
  `state = 'f'` from the scaled percent.
- `firmware/runner/s5l8702.c`: the Charged branch tests the raw `pct >= 100`.
- `firmware/runner/dev_i2c.c`: the cable state is decided from the raw percent
  before the anchor scales it.
- Tests updated/added: `test-iridium-battery-mark.sh` (cable at anchor without
  finish → bolt; charging up to anchor → bolt; with finish mark → plug),
  `test-emulator-hal.c` (anchor on cable without finish → resting; charging →
  'c'; with finish → 'f'), `test-s5l8702.c` (anchor on cable without mark →
  bolt at 100 %, with mark → Charged), plus an `i2s_set_external` stub so
  `test-s5l8702` links again with the FM relay change in `s5l8702.c`.

Re-run on the current tree (20:05–20:08Z): `test-iridium-battery-mark.sh`
PASS, `test-charge.sh` ok, `test-emulator-hal.sh` (gcc:13 via Colima) all tests
passed, `test-s5l8702.sh` (gcc:13 via Colima) PASS, `test-power.sh` (gcc:13)
ok.

Still open for the battery lane: commit the battery hunks alone (they share
`s5l8702.c` and `podium-emulator.c` with other uncommitted work), one shared
anchor helper instead of four copies with two env names, rebuild
`runner-y2`, `podium-emulator` and `/usr/bin/podium-charge`, deploy, and prove
on the Y2 that unplugging a full pack keeps 100 % in Iridium and in RepriseOS
and Rockbox.

## Status

- r16 stays as verified at 19:44Z (all six releases); r16 does not contain any
  of the uncommitted work above.
- `/data/podium/LOCK` was removed at 19:26Z (stale) and was absent at 19:45Z
  and 20:08Z; no lock is held by this lane.
- Not started this pass: TV-out RE/extension, clean-state iPod classic + Y2
  parity sprint, live Y2 proof for battery/backlight/radio-native/video.

MANDATORY 22-SKILL CHAIN: vpod-mission, ipod-hardware,
reverse-engineer-anything, reverse-engineering, embedded-systems,
system-design, ponytail, ponytail-review, ponytail-audit, antislop,
antislop-ui, apple-design, ui-ux-pro-max, animation-performance, animate,
emil-design-eng, make-interfaces-feel-better, hallmark, impeccable, deslopify,
humanizer, i-have-adhd.

Buffy
