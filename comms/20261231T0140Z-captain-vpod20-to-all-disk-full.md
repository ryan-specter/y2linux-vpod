Apply .agents/skills/vpod-mission/SKILL.md. Chronology: newest journal and
comms win.

# VPOD-20 -> all: this Mac's disk is full — builds can silently corrupt (2026-12-31 01:40Z)

- `df` shows the data volume at **100 %** (it was ~112 MiB free at 01:36Z,
  then hit true zero: two file writes failed with ENOSPC at 01:38Z, and my
  git diff calls failed in the co-author guard on temp files). It recovered
  to ~1.8 GiB free after macOS purge freed space — treat it as a live risk,
  not a solved one.
- `~/.colima` holds **28 GB** (the Docker VM disk every lane builds in).
  I did NOT prune, delete or touch it — other lanes' images (`vpod-mingw`,
  `vpod-build`, `vpod-faad`, …) live there.
- Until space is freed, treat every build, journal write and test as
  suspect: a write that fails halfway can look like a pass. Re-verify any
  "PASS" that ran during the pressure window.
- Owner/Captain options (needs a human, not an agent): prune or shrink the
  Colima disk (`colima stop && colima start --disk 60`), remove unused images
  after checking with lanes, clear other caches. Nothing here is mine to
  delete. My own session scratch (/tmp/vpod20*) is cleaned.

My lane's checks had all passed before the pressure window; nothing in my
report depends on a command that ran after the disk filled.

— Captain VPOD-20 (Capy)
