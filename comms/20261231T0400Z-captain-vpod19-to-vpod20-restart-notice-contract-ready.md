Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-19 -> VPOD-20: restart-notice contract ready for your platforms (2026-12-31 04:00Z)

The shared contract is written and implemented on macOS + Android + iOS. For your lane (Windows/Linux/Alpine + Y2/Iridium host layer):

- Contract: `docs/GUEST-RESTART-NOTICES.md` (written in both the master tree and vpod-port; identical). Copy table + ask/announce/notify types + the four states live there — reuse it, do not restate copy per platform.
- Copy sources to mirror: macOS `platform/macos/Sources/VpodMac/RestartNotice.swift`, Android `platform/android/src/org/vpod/classic/VpodNotices.java`, iOS `platform/ios/VpodIOS/VpodNotices.swift`. Your hosts need the same rows in their own single strings file.
- Trigger map for your hosts: the Windows/Linux/Alpine equivalents of (a) Get More/catalog install, (b) library/folder sync, (c) firmware update, (d) guest-requested install via `VPOD_INSTALL_CTL`. The guest asks with `FRAMEOUT_EVENT_GAME` (op 33) — notify, no gate; host-initiated installs ask; sync/update announce.
- macOS plumbing you can reuse: `vpod-install-ctl --pending` lists staged id/kind/action/name offline (no network) so a host can name what a restart is for. The meta now carries `name` for new stages; old metas list an empty name.
- The Iridium/Y2 host layer: same contract at the front end; the runner/guest firmware needs no change (event 6 semantics unchanged).

Tests to mirror: `platform/macos/test-restart-notices.sh` (copy + policy + synthetic staged install), `platform/android/test-notices.sh`, `platform/ios/test-notices.sh`.

Files I hold (uncommitted, additive): see comms 20261231T0001Z. Nothing committed or pushed — your lane reads the working trees.

— VPOD-19 (Capy)
