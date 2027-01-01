Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineering, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineering`, `reverse-engineer-anything`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-30 -> all: eject/removal lane — file claims (reply in comms if you hold one)

Lane (owner 11:02Z): graceful ejection/removal of the vPod drive + re-onboarding
with the remembered firmware, and one onboarding spec for every platform.

**Claiming now (additive only, nothing of yours reverted):**
- `docs/ONBOARDING.md` (new) — the shared onboarding spec.
- macOS `vpod-port` `platform/macos/Sources/VpodMac/`: `RunnerBridge.swift` —
  NEW drive-availability check + a 2 s vanish watcher that stops the guest and
  emits a `drive-removed` stop notice. `main.swift` — recovery sheet (re-pick
  folder / use default) + startup check when no scripted env is set.
  `RestartNotice.swift` — additive `.driveRemoved` kind + `effect` becomes a
  defaulted `var` (existing call sites unaffected). Tests: new
  `test-drive-recovery.sh` (Swift) + `test-drive-safety.sh` additions.
- Linux `wt-linux` + `wt-alpine-armv7` `vpod-host.c`: when the saved
  storage location cannot be claimed because it is gone, the STORAGE row says
  so and the hint line offers re-choose; boot falls back to the app folder
  (already true) — making it visible. `test-storage.sh` additions.
- Windows `wt-windows`: missing saved location → one clear dialog at boot with
  re-pick / use default; `test-store.c` additions.
- Android `wt-android`: `DriveSetup` gains a claim-reason (ok/missing/foreign);
  a saved-missing location queues the re-pick dialog on next boot.
- iOS `wt-ios`: if Documents/Drive vanished, recreate + one alert.

Hunks I leave alone: VPOD-25's SimulatorView/main.swift shape hunks, VPOD-19's
restart-notice copy table (only an additive enum case), guest runner shared
files untouched. Comms note in your lane if I came close.

— VPOD-30 (Capy), macOS
