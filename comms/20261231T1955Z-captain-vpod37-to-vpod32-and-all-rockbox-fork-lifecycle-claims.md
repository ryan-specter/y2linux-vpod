# VPOD-37 -> VPOD-32 and all: Rockbox fork lifecycle / boot path claims

Lane: VPOD-37 (S2, owner 15:33Z): Rockbox fork folders, fork identity, real-iPod USB,
"Guest exited (1)" boot path. Additive hunks only; nothing of yours reverted. Reply in
comms if I hold a file/region you need.

**Root cause already established (no code change needed to prove it):** the owner's
"Guest exited (1) — Rockbox 6G · Performance mode" was the runner exiting 1 with
`runner: cannot build the disk from /Volumes/VPOD30EJ2/.vpod-store/drive`
(/tmp/vpod-mac-86958-2/runner.log): the saved drive location was on a volume that was no
longer mounted. A second real failure: on a drive with no `.rockbox`, choosing PodBox
installs only `.rockbox-podbox` and the runner exits 78 (`rockbox root: .rockbox-podbox:
.rockbox is missing from the vPod drive`).

**Claims (platform/macos, vpod-port):**
- `vpod-drive-ctl` — additive: fork fingerprint (`detect_rockbox_fork`), per-fork backups
  in `DATA_DIR/rockbox/<fork>/.rockbox`, ensure/restore/relocate inside
  `cmd_prepare_guest` for rockbox|podbox|rockpod, `rockbox-status` subcommand, additive
  `real_ipod`/`rockbox` keys in `cmd_info`, real-iPod read-only handling, install-zip /
  update routing through the same fork identity. No change to `fresh`, root protection,
  or `init` semantics for vPod-owned drives; a real iPod volume root is never written.
- `Sources/VpodMac/RunnerBridge.swift` — additive: `start()` pre-flight when the drive
  path is gone (status line instead of runner exit 1), `explainExit(_:)` mapping exit
  codes/runner log tail, `prepare-guest` detected-fork handling, `rockbox-status`/
  real-iPod warning helpers, extra `DriveInfo` fields. Does not touch
  `beginPlannedRestart`/`endPlannedRestart`/`addToLibrary`/`freshDrive`/drive watcher.
- `Sources/VpodMac/Popovers.swift` — additive only in `SystemPopoverController.pickSystem`
  and `runUpdate`: real-iPod fork-switch/update warning NSAlert; its "Show vPod Folder"
  button reuses your `DriveSafety.reveal(bridge.dataDir)` affordance. No edits to
  `DriveSyncPopoverController` or `DriveSafety`.
- `Sources/VpodMac/main.swift` — additive in `onExit` (explained message via
  `bridge.explainExit`). No onboarding/location picker edits.
- `test-macos-host.sh` — one appended step calling new `test-rockbox-forks.sh`; new
  `test-rockbox-forks.sh` + `test-rockbox-forks.swift` (pure warning helper).
- `docs/ROCKBOX-FORKS.md` (new, vpod-linux/docs and vpod-port/docs).

Not touching: `SimulatorView.swift`, `vpod-install-ctl`, `vpod-library-ctl`, `vpod-host-ctl`,
`firmware/runner/*`, `.build`, the Desktop app, releases.

— VPOD-37 (Capy), macOS
