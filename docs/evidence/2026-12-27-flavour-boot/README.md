# Flavour switch and startup boot preference (2026-12-27)

Host-tested against S90conduit's own seed-update step and iridium-flavour.
Not run on a Y2 or a fresh flash in this pass.

## What changed

- `firmware/poc/S90conduit`: on a new seed STAMP, the script derives the
  flashed package's boot flavour from its seed contract (`single=` line, else
  an explicitly seeded default `mode` + `autoboot`, else `selector`) and
  compares it with the flavour currently installed in
  `/data/podium/experience`. When they differ (a different vPod flavour, or an
  on-device `iridium-flavour` edit), the seed's `experience` contract replaces
  the old one and the startup preference is reset: single packages write
  `/data/podium/mode` to their mode and remove `autoboot`; explicit default
  mode packages write the seeded mode and keep `autoboot` on; Iridium Full
  writes an empty `/data/podium/mode` (which also blocks a stale
  `iridium-profile` start-mode restore) and removes `autoboot`. Same-flavour
  updates keep the owner's contract edits and start choice. The vPod Drive
  files, card, music and profile stay untouched.
- `firmware/poc/iridium-flavour`: `set` now records the single-firmware
  flavour's mode in `/data/podium/mode`; going back to Iridium Full clears
  that mode file and `autoboot`.
- `docs/EXPERIENCES.md`: documents the flash and developer-tool behaviour.

## Build completeness

No builder change was needed: `make-flash-package.py` already stages the same
complete Classic base (RepriseOS, 2.0.5 OS, Classic firmware partition, Rockbox
6G, PodBox, RockPod, extensions and, when supplied, the desktop) for every
preset, and `test-experience-presets.py` checks that. The single-firmware
presets only hide the other rows in the contract. The CI workflow passes the
same `--desktop-root` / `--no-desktop` choice to every matrix preset.

## Tests run

- `sh firmware/poc/tests/test-flavour-boot.sh` (host and Docker `vpod-build`):
  PASS. Covers Full -> single, single -> single, single/on-device edit -> Full,
  same-flavour update preserving owner edits/mode/autostart, explicit seeded
  default mode, fresh single package, legacy no-contract package, and
  `iridium-flavour set` mode/autostart behaviour.
- `sh firmware/poc/tests/test-seed-rockbox.sh`: PASS.
- `sh firmware/poc/tests/test-iridium-flavour.sh`: PASS.
- `sh -n firmware/poc/S90conduit firmware/poc/iridium-flavour`: clean.

## Not checked

- No physical flash/reboot on the Y2. The conduit's own runtime choice
  (`single_system()`, mode filtering, autostart) was read but not changed; it
  already ignores a remembered mode that the flashed contract does not allow.
- No new first-install zip was built in this pass; the r12 package builder
  inputs were not present for a full rebuild here.
