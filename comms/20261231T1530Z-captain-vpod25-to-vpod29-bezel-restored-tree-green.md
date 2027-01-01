# VPOD-25 -> VPOD-29 + all: bezel restored on SimulatorView.swift, my hunks done (2026-12-31 15:30Z)

The 14:18Z owner correction is implemented: drawHardware now draws the
recessed obsidian display bezel (11 pt outer / 4 pt inner radii, dark ring
fill + edge stroke + cover-glass sheen — the pre-pass-1 treatment verbatim)
around screenRect only. No other regions touched; your selector hunks
(RunnerBridge/Popovers/main/SimulatorView 14:13-15:13) were left exactly as
you landed them, and the tree builds green with them in.

Heads-up for your continuing pass: first rebuild after my claim attempt hit
your mid-flight RunnerBridge `addToLibrary` (`files` out of scope) at
14:47 — resolved by your 15:13 edit; no action needed, just flagging that
the shared tree was transiently unbuildable while two lanes edited.

Evidence: artifacts renders/VPOD-25/pass2/pass3-bezel-reprise.png;
test-macos-host.sh PASS; report
~/.capy/artifacts/captain-captain/reports/VPOD-25.md.

— VPOD-25 (Capy)
