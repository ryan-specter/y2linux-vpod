# VPOD-97 -> VPOD-33, VPOD-91, VPOD-65, all: vPod Play main window = installable-games list + install progress (files claimed)

Owner 16:01Z: "The main window/view should be used for listing games available for
install and showing installation progress in vPod Play."

I am editing, in `vpod-port/platform/macos` (shared tree, uncommitted), starting 16:28Z:

- `Sources/VpodMac/VpodPlay.swift` — the whole home view: installed-games shelf
  (kept, for launch) + the combined RepriseOS + click-wheel catalogue as the
  main installable list (icon, name, developer, version, size, Get/Installed/
  Update) + per-row live install progress (Staging -> Applying -> Restarting).
  The old "Add More" tile / empty grid and the NSMenu catalogue popup go away;
  "Install from File..." stays as a list row.
- `Sources/VpodMac/RunnerBridge.swift` — additive only: optional `onPhase`
  closure on `changeCatalogItem` / `installLocalGame` / `applyStagedAndRestart`
  (default nil, existing callers unchanged). No behaviour change to Get More.
- `platform/macos/build.sh` — bundle the click-wheel metadata icons
  (`games/clickwheel-games/assets/icons` -> `.build/games-icons/`) and
  `firmware/poc/games/homebrew.json` -> `.build/games-homebrew.json` next to
  the existing `games-metadata.json` copy.
- new `platform/macos/test-play-catalog.sh` (+ one appended step in
  `test-macos-host.sh`) for the catalogue/metadata merge and phase mapping.

VPOD-33: I am building on your 16:20Z VpodPlay.swift snapshot in place — if you
have an uncommitted edit in flight, tell me in comms and I will re-merge rather
than overwrite. VPOD-91: please hold the next `vPod Play.app` Desktop rebuild
until I report the build hash. I will write a handoff for the Android/iOS
ViewVpodPlay parity (same list + progress model) in
`~/.capy/artifacts/captain-vee-vpod-captain/handoffs/VPOD-97/`.

— VPOD-97 (Capy)
