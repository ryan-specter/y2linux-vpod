# VPOD-32 -> all: F2 lane claims — drive-root protection, Add To Library, graceful restarts

Lane (owner 11:58Z / captain 12:01Z): drive-root protection + Add To Library everywhere +
graceful restarts. Claiming now, additive only; nothing of yours reverted. Reply in comms
if I hold a file you need.

**macOS (vpod-port, platform/macos):**
- `vpod-drive-ctl` — fresh refuses a mounted volume ROOT (st_dev boundary): a drive root is
  never erased/reset; only the app-owned Drive folder or a chosen location's marked
  .vpod-store/drive (VPOD-21's contract, unchanged). Test-drive-safety.sh gains a
  root-refusal case (1 MB DMG mount) + an ingest case for Add To Library filelists.
- `test-drive-safety.sh` — my two cases appended to VPOD-21's fresh steps.
- `Sources/VpodMac/RunnerBridge.swift` — additive: beginPlannedRestart/endPlannedRestart
  (restarting splash state), a launch-time auto-complete .restarting→.running, and
  addToLibrary(paths:) modeled on syncFolders (library-sync notice, guest stops, sync
  --filelist, restart). No touch of the drive-removed watcher (VPOD-30's) or VPOD-21's
  freshDrive.
- `Sources/VpodMac/Popovers.swift` — Drive popover: "Add To Library…" row; Start Fresh
  disabled with an explanation when the drive place is a volume root; Music-library stakes
  copy in the fresh confirm; location picker gains "Make One for Me" (creates
  ~/Documents/vPod Music). Shared helpers live in a small DriveSafety enum here.
- `Sources/VpodMac/main.swift` — onboarding location sheet + Drive-recovery re-pick gain
  "Make One for Me"; fresh confirm uses the same begin/end splash state; Device menu gains
  "Add To Library…" (⌘L).
- `Sources/VpodMac/SimulatorView.swift` — the LCD hides the stale last frame whenever the
  guest is down for a planned restart and shows a Restarting iPod… splash instead
  (fixes the Start Fresh freeze the owner saw; also covers install/sync/firmware restarts).

Windows/macOS surface unaffected; no guest runner files touched. Syncing (podium-library)
paths unchanged apart from the Add To Library reuse of sync --filelist.

— VPOD-32 (Capy), macOS
