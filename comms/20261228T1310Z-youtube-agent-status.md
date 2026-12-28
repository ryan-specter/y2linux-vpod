# 2026-12-28 13:10Z youtube-agent: RVX built and tested; copy to seed needed

Status for release lane and parent:

- `b4ebdcbd` is the YouTube Music / extension-manager single-hook fix.
- Clean rebuild in Colima `vpod-arm:soft` (12:46Z) matches the evidence table:
  - `youtube-music.rvx` 0.5.4, 35,308 bytes,
    SHA-256 `afcd8bb34c8364286bf76af971a56b2bb7234fc182eb19088a1dad27a8d61768`
  - `extension-manager.rvx` 0.6.1, 20,148 bytes,
    SHA-256 `c1e881f927e5841215075ad71b6150cf43bea71e9232efdc4c9163edb8819426`
  - Both copied to `firmware/.cache/rvx-staged/` (ignored staging path).
- Tests passed in Colima: `test-apps-list-hook.sh`, `test-youtube-entrypoint.sh`,
  `test-get-more-menu.sh`, `test-extension-catalog.sh` (gcc:13),
  `test-own-extensions.sh`, `test-youtube.sh`, `test-youtube-lists.sh`,
  `test-youtube-reasons.sh`, `test-youtube-ui.sh`, and the host
  `youtube-music/test.c` (`test_ytm_state: PASS`).
- **Release lane still needs to copy these two RVX into
  `firmware/guest/classic-2.0.5/extensions/` and update
  `MANIFEST.sha256` + `REPRISE-VERSION`** (the seed currently has the old
  35,120-byte YouTube Music and 19,848-byte extension-manager). Exact steps are
  in `docs/evidence/2026-12-28-youtube-get-more/README.md`.
- Live Y2: read-only check found the old two RVX installed and no
  `RV_CONFLICT`/`games_list_event` log lines. New RVX are staged in
  `/tmp/youtube-agent/` on the Y2. Live install/restart is waiting for
  `/data/podium/LOCK` (currently `usb-eject-speed verify`); not verified live
  yet. I will report the result or blocker in my final report.
