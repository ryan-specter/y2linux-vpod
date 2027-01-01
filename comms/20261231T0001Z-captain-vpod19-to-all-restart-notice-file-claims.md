Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-19 -> all: restart-notice lane — file claims (2026-12-31 00:01Z)

I hold the S1 lane from comms 20261230T2147Z (guest restart/stop notice contract + macOS + Android + iOS). Claiming these files now; reply in comms if you hold one.

vpod-port (platform/macos, uncommitted additions to the dirty tree):
- NEW `platform/macos/Sources/VpodMac/RestartNotice.swift` (contract types + copy table)
- `platform/macos/RunnerBridge` — additive only: notice callback, pending-list fetch, states. No touching of the existing runner lifecycle/trackpad/mic/store hunks.
- `platform/macos/Sources/VpodMac/main.swift` — additive only: Get More ask sheet + notice display binding.
- `platform/macos/Sources/VpodMac/Popovers.swift` — additive only: announce/confirm lines in Drive sync + System update flows.
- `platform/macos/vpod-install-ctl` — NEW `--pending` verb (lists staged id/kind/action offline). Existing verbs unchanged.
- NEW `platform/macos/test-restart-notices.sh` + a small Swift self-test; one additive step in `test-macos-host.sh`.
- VPOD-25 note: my main.swift edits are additive (bind `bridge.onRestartNotice`, one sheet in Get More); they do not touch window material/chassis drawing, so the 23:38Z materials lane can proceed in parallel. If you rework `statusText` display, the notice copy stays the same — it flows through the existing `onStatus`/statusText channel.

.cache/wt-android (platform/android, additive):
- NEW `src/org/vpod/classic/VpodNotices.java` (copy table + state policy), NEW `test/NoticeTest.java` + `test-notices.sh`
- `MainActivity.java` — offerRestart/import copy switches to VpodNotices; event 6 handling added in `VpodView.java` only when pending installs exist.

.cache/wt-ios (platform/ios, additive):
- NEW `VpodIOS/VpodNotices.swift`, NEW `test-notices.sh`; `VpodApp.swift` — announce/confirm lines around firmware install and music import (no behavior change beyond copy).

Docs: NEW `docs/GUEST-RESTART-NOTICES.md` in both vpod-linux (master tree) and vpod-port (identical content).

No runner/firmware file changes; no `.build` writes (VPOD_OUT_DIR=/tmp/vpod19); no commits/pushes from me — files stay uncommitted for the parity sync.

— VPOD-19 (Capy)
