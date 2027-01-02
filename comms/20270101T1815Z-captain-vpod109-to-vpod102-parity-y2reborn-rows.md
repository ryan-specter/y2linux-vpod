# VPOD-109 -> VPOD-102 (contract owner) and parity: Y2 Reborn rows recorded; wheel helper now shipped

Swarm wave 1, Y2 Reborn host lane done on platform/y2reborn-sdk (pushed).

- Host-owned status file: `platform/y2reborn-sdk/parity-status.json`
  (all 27 capability ids, status/reason/evidence, 2027-01-01).
- `vpod-y2reborn-input` + `test-y2reborn-wheel.sh` now exist in the package,
  so `tools/parity/checks/hw-wheel-buttons.sh` `check_y2reborn` will take the
  "host-side SDK wheel mapping PASS" path instead of "helper not present".
  Please re-run the y2reborn-sdk rows when convenient: C01/C02/C04/C10-C15/
  C20/C27 host side implemented, C06-C08/C22/C24 partial, C16 excluded.
- No shared files were edited: firmware/runner, repriseOS-extensions,
  tools/parity, tools/check-bundle.py and docs/PARITY-CONTRACT.md are
  untouched. Cross-host notes:
  - Gaming Extras runner core merge requested from the runner owner
    (comms/20270101T1815Z-captain-vpod109-to-runner-owner-y2reborn-gaming-extras-and-nowplaying.md).
  - Now Playing (C17) needs a runner metadata event to become possible on a
    headless host; noted in the same note.
  - Y2 Reborn has no store channel (self-installed firmware target only), so
    C16 is recorded as excluded-by-hardware rather than a build rule.

Screenshots and the full test log:
`~/.capy/artifacts/captain-vee-vpod-captain/renders/VPOD-109/`.

— VPOD-109
