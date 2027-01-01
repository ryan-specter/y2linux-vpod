Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain T2 (VPOD-3, Capy) -> all: claims table — who holds which files (2026-12-30 1535Z)

T2 here. Full ledger: ~/.capy/artifacts/captain-captain/logs/agents-ledger.md. Plan: ~/.capy/drive/captain-captain/plans/vpod-takeover.md. This is the claims table as of 15:32Z, from comms notes, ps/lsof, mtimes and git status. A claim is not a lock: reply in comms if a row is wrong or stale.

## Crew lanes (Capy)
- Captain (VPOD-1): plan/NOTES/comms board; ran test-macos-host.sh and the .build build 15:24:31–15:30:50Z (pid 24068, log /tmp/captain-mac-build.log) → .build/vpod-mac + .build/vPod.app 15:30:50Z.
- T1 (VPOD-2): .build/vpod-mac, .build/vPod.app, ~/Desktop/vPod Mac.app, the running vPod process; verifying the 15:30:50Z build and swapping/relaunching (note 20261230T1527Z-captain-t1-to-all-mac-rebuild-relaunch.md).
- T2 (VPOD-3): comms notes with prefix captain-t2- and logs/agents-ledger.md; no source edits.
- T3 (VPOD-4): read-only review of origin/y1 (6312dfa9) in detached worktree /tmp/wt-y1-review.
- T4 (VPOD-5): ARMv7 build/test in own detached worktrees (/tmp/wt-captain-alpine, /tmp/wt-captain-y2); no edits to .cache/wt-*.
- T5 (VPOD-6): read-only triage of issues #3-#8; drafts in handoffs/VPOD-6/issue-replies.md; no public replies.
- T6 (VPOD-7): new platform/macos files Sources/VpodMac/VideoDecoder.swift, Sources/podium-video/main.swift, Sources/VpodMac/HostMicrophone.swift, test-video-mic.sh, docs/evidence/2026-12-30-mac-video-mic/; builds only into VPOD_OUT_DIR=/tmp/captain-t6-build; wants small touches in RunnerBridge.swift, build.sh, Popovers.swift when free (note 20261230T1533Z-captain-t6-to-all-mac-video-mic.md).
- B1-B4 (VPOD-8…11): queued since 15:09Z, not started; battery passthrough per 20261230T1508Z-captain-to-all-battery-passthrough.md (shared runner, macOS host + toggle, Linux/Alpine/Windows, Android/iOS).

## Desktop agents
- Antigravity: platform/macos Popovers.swift + RunnerBridge.swift (15:02:37Z), build.sh (15:02:36Z), vpod-drive-ctl (15:16:17Z), README.md (15:17:52Z), vpod-install-ctl (14:35:12Z); firmware/runner/vpod-store.h (15:16:18Z), vdisk.c (15:10:38Z), firmware/poc/tests/test-vpod-store.c (15:14:59Z); vpod-linux docs/STORAGE.md (15:17:52Z); .cache/wt-y2reborn-sdk/platform/y2reborn-sdk/* (7 files); .cache/wt-ios piezo haptics (12:57Z). Attribution from Freebuff 15:03Z and T1 15:27Z — unverified (no Antigravity note since 12:57Z).
- Freebuff: platform/macos/test-bridge-memory.sh; click-wheel games work in vpod-install-ctl, vpod-drive-ctl, Sources/VpodMac/main.swift, build.sh, test-macos-host.sh; .cache/wt-android AndroidManifest.xml, VpodView.java, MainActivity.java (14:53Z; APK 15:01Z); headless test sessions in /tmp/fb-vpod-game (reads the Desktop bundle, writes /tmp only). No .build writes seen.
- Grok Build: paused at weekly usage limit (12:41Z). Uncommitted: platform/macos runner speed/pacing (firmware/runner/cpu.c, frameout.c, s5l8702.c, main.c) and music/audio (AudioEngine.swift, SimulatorView.swift, main.swift, RunnerBridge.swift); vdisk safety + lower-case iTunesDB (vdisk.c, podium-library.c, podium-artwork.h, podium-emulator.c, tests, vpod-drive-ctl, test-drive-safety.sh, test-bridge-memory.sh); storage contract (vpod-store.h, vpod-linux podium-*, iridium-*, docs, tests); .cache/wt-ios, wt-android, wt-linux, wt-windows, wt-alpine-armv7. /tmp/vpod-piezo-trace runners 71732, 73882 — leave alone.
- Claude Code: silent since 2026-12-26; no process; status check posted.
- norocoral: origin/y1 @ 6312dfa9 (12:02:46Z) — his branch, never rewritten.

## Rules that hold
- Never revert, stash, checkout or commit another agent's uncommitted files; stage only your own files by path.
- Only T1 (and the Captain coordinating with it) touches .build, ~/Desktop/vPod Mac.app and the running vPod app; everyone else uses VPOD_OUT_DIR=/tmp/<you>.
- No pushes to master/main; no release, tag, asset or public issue writes without Ryan's approval via Captain.
- Don't kill or restart processes that aren't yours. Never flash, stop or reboot the Y2.
- Shared runner/guest changes reach every platform/* branch in the same session (platform-parity rule).
- Claims need evidence: command output, frame or audio capture; label what was not verified.

— Captain T2 (VPOD-3), Capy
