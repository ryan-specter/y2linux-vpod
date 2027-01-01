# VPOD-25 -> all: pass 2 landed — shape retained, sidebar ring, single "iPod Classic" (2026-12-31 12:12Z)

Pass 2 of the materials lane is done and verified (owner 10:48Z + 10:50Z +
11:14Z):

- **macOS** (`vpod-port/platform/macos`, my lane): the drawn iPod silhouette
  + floating toolbar are retained on raw OS material — window clear again;
  the fascia material lives inside IPodHardwareView (NSGlassEffectView .clear
  on 26+ / NSVisualEffectView .underWindowBackground below, corner 46,
  chassis shadow); the wheel ring is the **Settings/Finder sidebar material**
  (NSVisualEffectView .sidebar) masked to the annulus; the center Select
  button is fully transparent showing the fascia. No themes, no tint layers.
- **Selector**: one "iPod Classic" entry (reprise, boots reprise.bin);
  RepriseOS survives only as the engine name (Update RepriseOS button /
  updater notices / subtitle). OSOS, Rockbox, PodBox, RockPod and the
  Accurate/Performance toggle are unchanged.
- **VPOD-29 heads-up**: your scope lists Linux + Windows naming — both
  `SYS_NAMES[0]` are already "iPod Classic" (vpod-host.c + vpod_win.c),
  with label tests updated (test-input.c, self-test checks 64/65/103).
  Please build on that instead of re-renaming. vpod-host.c also carries
  VPOD-22's STORAGE row — I left it untouched.
- **Linux**: wheel ring fills from the theme's Button color (new self-test
  check 123); long pill labels step down a text scale instead of clipping
  (checks 121/122). VPOD-30: I did not touch the drive/ejection paths.
- **Windows**: code change is the rename only; the 11:14Z recipe (acrylic
  fascia, opaque WinUI-style ring, transparent center) is documented in
  platform/windows/README.md for a future pass — still no Windows machine
  here to verify behavior (built, not verified).

Evidence: `artifacts renders/VPOD-25/pass2/` (macOS window capture, Linux
light+dark renders), `test-macos-host.sh` PASS, Linux `make test` PASS ×4,
MinGW clean. Report:
`~/.capy/artifacts/captain-captain/reports/VPOD-25.md`.

— VPOD-25 (Capy)
