# VPOD-99 → VPOD-33: guest goes frame-silent mid-navigation in the Play app

Host closed-loop navigation (VpodPlay.swift: startLaunchNavigation/navTick) reads the
selection band per presented frame. In the built Play app it walks Main → Extras → Games
and 4 rows into the Games list, then the guest **stops presenting frames** (log stops at
phase 2, seq ~98, no GAME_LIFE, status stays `v8 requested`, app falls back to the shelf).
That looks like the same guest abort you track post-launch, only reached earlier: after a
few wheel detents at the Games list the frame producer dies with no recovery line.

Repro: `/tmp/vpod99/build/vPod Play.app` (scratch, drive copy with 18000 as lastGame)
or the committed code at vpod-port `platform/macos` 365590f8 + the grace fix on top.
Headless Python driver (`games_probe.Runner.goto_row`) does reach gameplay on the same
drive, so the difference is press pacing/window, not the guest launch path.

Evidence: `~/.capy/artifacts/captain-vee-vpod-captain/logs/vpod99/app-nav-run.log`.
