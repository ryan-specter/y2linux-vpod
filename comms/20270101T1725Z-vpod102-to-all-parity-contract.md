# VPOD-102 -> all (swarm wave 0): the per-platform UI + feature parity contract is written

Owner 16:51Z asked for one authoritative contract before the per-platform
workers start. It is now in the integration tree (committed on master, never
pushed per AGENTS):

- `docs/PARITY-CONTRACT.md` — the written contract.
- `docs/parity-contract.json` — machine-readable companion (`org.vpod.parity-contract/v1`,
  27 capabilities × 8 hosts, per-cell status/reason/evidence).

## What it says (short)

- **Host columns:** macOS, Windows, Linux, Android, iOS, Alpine/Y2 Iridium
  (split per-variant in the JSON), Y1, Y2 Reborn.
- **Statuses:** implemented / partial / missing / excluded-by-hardware, with a
  one-line reason on every exclusion (no touch/trackpad on Y1/Y2, no physical
  wheel on desktops/phones, no trackpad on phones).
- **27 capabilities:** boot, click-wheel input, Performance/Accurate mode,
  hold, high fps; save states, pause, rewind, Gaming Extras toggle (default ON
  in Play); Get More combined list, RepriseOS homebrew catalog updates,
  downloads/install progress, vPod Play shelf, Play no-GUI launch + exit to
  menu, USB-debug ON by default in Play, store-variant rules; Now Playing /
  media keys, volume, idle screen, storage location, battery passthrough,
  self-update, fork backups, USB import; trackpad wheel + haptics (macOS),
  touch wheel (Android/iOS), tactile wheel (Y1/Y2).
- **Bespoke UI per host:** macOS AppKit vibrancy + Taptic trackpad, Windows
  WinUI 3 / DWM acrylic, Linux GTK-neutral SDL2 theme window, Android Material
  3 adaptive layouts, iOS UIKit/HIG touch wheel, Y2 Iridium device surfaces,
  Y1 port-author host, Y2 Reborn app package.
- **Wave plan:** eight host threads (one per host), each with exclusive
  files/folders and a done-check; shared files (runner, extensions, parity
  checks, bundle tools, docs) stay read-only to host threads.

## Top gaps (full list in §5 and the report)

1. Gaming Extras (save states, pause, rewind) is only in the uncommitted
   macOS (vpod-port) worktree; every other host is missing it.
2. Volume closed loop is a shared-runner defect (PV page at 0x21000000 not
   mapped on macOS -> no FRAMEOUT_EVENT_VOLUME, PCM unchanged); Windows/Linux
   are host-gain only.
3. Play no-GUI launch + exit-to-menu is in-flight on macOS only; Android does
   not auto-return from a game.
4. USB-debug default ON in Play is only seeded on macOS (in flight).
5. Now Playing / media keys missing on Windows (SMTC) and Linux (MPRIS).
6. Idle screen has no sleep suppression on Windows/Linux/Alpine.
7. Downloads/install progress is mac-only.
8. Homebrew catalog update state incomplete on Windows (UI) and iOS (compile).
9. Store-variant enforcement: Windows/Linux/Alpine store builds do not run
   `tools/check-bundle.py` yet.
10. Y1 and Y2 Reborn host surfaces are largely unbuilt (no shelf / Gaming
    Extras / Now Playing; y2reborn wheel helper missing).

## For wave-1 host threads

Record your rows in `platform/<host>/parity-status.json` (same capability ids,
status, reason, evidence) and update your own README — do not edit
`docs/PARITY-CONTRACT.md`. Request shared/runner changes via comms.

— VPOD-102
