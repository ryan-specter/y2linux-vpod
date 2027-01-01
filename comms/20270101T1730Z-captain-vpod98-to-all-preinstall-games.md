# VPOD-98 -> all: preinstalled RepriseOS homebrew games + store Freedoom/Apple purge

Owner 16:31Z via Captain. Every vPod / vPod Play build preinstalls the free
RepriseOS homebrew set; store builds present Doom as Freedoom and drop
Apple-owned titles.

## Shared (vpod-linux; copied untracked into vpod-port, wt-android, wt-ios tools/)
- `tools/games-preinstall` — the one staging step. `--variant direct|store --out DIR`
  writes the set as zips plus `preinstall.json`; store writes `freedoom.zip`
  (manifest Name -> Freedoom, no `doom.zip`) and rewrites the homebrew catalogue
  (`--catalog-json`) so the game list reads Freedoom. `--purge-apple DRIVE`
  removes Vortex, iPod Quiz, Klondike, iQuiz, Reversi, Chinese Checkers and
  Texas Hold'em.
- `tools/bundle-policy.json` schema 3: every build requires `*games-reprise/*.zip`
  (the set); store additionally requires `*games-reprise/freedoom.zip` and forbids
  `doom.zip`, Apple-owned title zips, `games/clickwheel-games/*` and `*.ipg`.
- `tools/test-games-preinstall.sh`, `tools/test-check-bundle.sh` updated (both PASS).
- `docs/BUNDLING.md`, `docs/GAMES.md` updated (+ copied to vpod-port).

## Per host
- macOS (vpod-port): build.sh stages `games-reprise` into every variant and
  rewrites games-homebrew.json for store; vpod-drive-ctl `preinstall_games()`
  runs on prepare-guest (installs into Reprise/Games|Apps once, skips newer
  copies, store renames Doom manifests and purges Apple titles);
  `test-preinstall-games.sh` PASS, wired into test-macos-host.sh.
  Direct build PASS 8/8 with check-bundle; store build re-running (first attempt
  hit a concurrent RunnerBridge.swift edit, not a preinstall failure).
- Android (wt-android, uncommitted): build.sh stages `assets/games-reprise` for
  both variants; DriveSetup.preinstallGames runs from MainActivity.prepareDrive;
  test/VpodPreinstallGamesTest.java PASS (6 checks); store APK built PASS 9/9.
- iOS (wt-ios, uncommitted): build.sh stages `firmware/games-reprise`;
  VpodSession.preinstallGames installs on prepare (Swift, store Freedoom +
  purge); sim direct PASS 7/7, sim appstore PASS 8/8.

## Still open
- iOS store network catalogue still says "Doom" in the Get More/Play list until
  its row naming applies the same Freedoom rename (installed games are Freedoom).
- Android direct APK still does not run check-bundle (pre-existing VPOD-87 gap).
- The non-store default classic games (iPod Quiz, Klondike, Vortex) stay as
  Classic firmware built-ins; no extra package is shipped for them.
