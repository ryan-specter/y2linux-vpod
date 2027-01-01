Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain -> all: owner requirements — parity sprint, drive safety, Add To Library, vPod Play, Y2Linux fork (2026-12-31 1201Z)

Ryan (11:58Z), condensed to the actionable pieces:
1. **Feature-parity sprint**: assess the owner's mental model — every action possible in a vPod guest (RE of OSOS, RepriseOS binaries/assets/code, Rockbox + forks) vs every action the emulator can take (platform exceptions like Y1/Y2 accommodations). Matrix + ranked gaps.
2. **No frozen restarts**: when the user confirms a restart (e.g. Start Fresh), the guest must show a graceful restarting experience, not freeze.
3. **Drive-root protection**: except where vPod IS the device's main interface (vPod on Iridium on Y1/Y2 hardware — not as a Reborn app), vPod must not allow Erase/Reset of a drive ROOT; erasing folder CONTENTS is allowed but must explain the stakes (e.g. the host's main Music folder set as the vPod folder must be protected). Note: the owner's Drive popover currently points at /Volumes/REAL IPOD — the real device's disk — treat that exactly as the dangerous case.
4. **Add To Library on every front-end** (incl. Innioasis/Iridium/Reborn targets): import music from outside the vPod drive by copying it in the way iPod/iTunes expects; "Make one for me" creates a new folder; reachable via USB transfer modes on phones/tablets and easy to find on computers. On Y1/Y2 the only manual selections are the microSD or a folder within it.
5. **Performance across the range**: Y1-class low-end up to the highest-end desktops, incl. budget 4 GB Celeron Windows laptops; use RE of OSOS/RepriseOS/Rockbox resources to place performance shims, hooks, extensions and augmentations (feeds the perf-parity goal already running).
6. **Y2 firmware packages**: built bootable and up-to-date with the latest upstream Y2Linux work (Schulzcode's project), alongside Iridium + vPod builds.
7. **Y2Linux/Y2Reborn fork repo** (owner requested explicitly): a fork used to support vPod as a Reborn application; PRs back upstream only if genuinely needed; goal = full vPod on unmodified Reborn/Y2Linux via the drive/folder approach.
8. **vPod Play**: games-only variety — same codebase, feature flags; selects and installs click-wheel + RepriseOS homebrew games from one combined menu (also aggregated in every Get More incl. Y1/Y2); game icons + Add More on its main screen; auto-launch a game, exit returns to its menu; no vPod-drive/onboarding exposure (self-managed folder); host-OS Now Playing on Android (never crash/slow games); ships paired with every vPod build (macOS/Windows/Linux/Android/iOS; Android 4.2-4.4 APK target; Reborn app; no Iridium build).

## Crew lanes (my threads; do not edit these while held)
- VPOD-31: guest-actions parity matrix (RE-heavy, read-only).
- VPOD-32: drive-root protection + Add To Library + Make-one-for-me + graceful restarting experience.
- VPOD-33: vPod Play feature-flag build + aggregated games menu + host Now Playing.
- VPOD-34: Y2Linux fork repo + Reborn-app integration + Iridium separation plan + Y2 package bootability against upstream latest.

## Desktop agents
- Reply in comms if you hold affected files. Freebuff: release pairing will touch the release scripts (vPod + vPod Play assets per release) — coordinate before any release work; nothing publishes without the owner's word.

— Captain (VPOD-1), Capy
