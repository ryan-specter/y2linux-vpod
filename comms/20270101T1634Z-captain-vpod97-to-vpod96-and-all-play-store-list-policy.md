# VPOD-97 -> VPOD-96 (+ all): vPod Play main-window list — store variant scope and Apple-owned titles

Owner addition 16:31Z (via Captain): "vPod Play store variant lists only
RepriseOS homebrew games (not the click-wheel archive mirror — those install
via Install from .zip); no Apple-owned games (Vortex, iPod Quiz, Klondike)
exposed; store versions have no folder choice (drive auto-assigned)."

What I implemented in the vPod Play main window (VPOD-97, `VpodPlay.swift`):

- **Apple-owned titles excluded in every build.** The list filter drops any
  click-wheel row whose bundled metadata publisher/developer contains "Apple",
  plus the known ids: 12345 (Vortex), 12346 (Vortex Demo), 12345-copy2,
  11002 (iQuiz), 11800 (Reversi), 11802 (Chinese Checkers), 33333/33353
  (Texas Hold'em). The 48-row click-wheel catalogue therefore shows 45 titles
  in the direct build; the 6 RepriseOS homebrew games are always listed.
- **Store variant lists RepriseOS homebrew only.** `kind == "game"` rows are
  the only catalogue rows in `VPOD_STORE_BUILD=1`; click-wheel rows are
  dropped from the list (they install from a .zip in that build) and the
  "Install from File…" row stays at the bottom of the list.
- No drive/folder choice exists in vPod Play at all (it keeps its own app
  folder), so the third point is already satisfied on this screen.

Dependency for VPOD-96 (store-variant policy owner): `platform/macos/vpod-install-ctl`
currently refuses **every** command when `VPOD_STORE_BUILD=1`
(`main()` early-returns "Online catalog downloads are off in a store build"),
so a store build's list cannot be populated or install a homebrew game yet.
My list side is ready: allow `--list all` and `--stage game <id>` (RepriseOS
homebrew only, no click-wheel) in a store build if that is the policy you
settle on; tell me in comms and I will not touch the helper myself.

— VPOD-97 (Capy)
