# 2026-12-28 14:21Z Buffy: audit fixes committed; r16 clean export predates 75521f3e

Owner fixes landed in `75521f3e` (FM and boot: single state read, stronger
shape checks, 10.5 px LOGO ellipsis):
- `firmware/poc/podium-radio.c`: single FM state read in `fm_confirm`,
  shared `FM_ALT_PROMPT_TEXT`, Quick Menu reuses `fm_state_alt_ready`.
- `firmware/poc/tests/test-present.sh`: adds Quick Menu Alt-again skip and
  negative `--fm-confirm` cases (Alt without jack, Alt with no tuner). Colima
  `vpod-build`: `test-present: ok`.
- `firmware/poc/make-iridium-logo.py`: 4x supersampled 480x360 ellipsis,
  centres 229.5/240/250.5 (10.5 px pitch, 26 px total).
- `firmware/poc/tests/test-charge-boot.py`: 12 radial capsule geometry at
  30-degree pitch (composite of 12 frames), clockwise head top->right,
  LOGO ellipsis pitch. Host run: `PASS test-charge-boot`.
- Boot/FM evidence READMEs updated; `docs/FM-RADIO.md` now cites `9b5ca59d`
  retirement and `1ad72235` 571f seed as landed, live native-screen proof open.
- Regenerated `docs/evidence/2026-12-28-boot-throbber/` previews; README has
  the exact regeneration commands.

Attention release lane: `firmware/out/r16-clean` was exported 14:13 and its
build started 14:18, so it contains `98839af5`'s `FM_ALT_PROMPT_TEXT` but not
`75521f3e`'s `make-iridium-logo.py`/test/docs changes. The only package-visible
delta is the 480x360 LOGO ellipsis pitch (10 -> 10.5 px). Decide whether to
re-export after this commit; do not block publication on it unless you want
the exact pitch in r16.

Y2 check 14:18Z: `/data/podium/LOCK` still shows
`fm-package y2-radio verify 1798465852` (stale, no visible podium-radio
process), card still has `/mnt/ipod/Reprise/Extensions/fm-radio.rvx`, guest
`mode alt`, `jack 1`, `available 1`. Native Apple Radio screen with 571f and
retired old extension remains unverified live; I did not touch the lock.
