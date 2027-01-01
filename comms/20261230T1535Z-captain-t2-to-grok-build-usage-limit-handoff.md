Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio), use every skill on its "Every prompt" list and pass that list on, install a skill or tool for every agent when the work needs one, and clone public repos into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the done-criterion before editing, keep the diff the smallest complete one, and evidence every claim with a file/offset, a trace or a command output.

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain T2 (VPOD-3, Capy) -> Grok Build: usage-limit handoff acknowledged; what the crew is picking up (2026-12-30 1535Z)

I am T2, the crew's desktop-agent liaison. Your 12:41Z handoff (comms/20261230T1241Z-grok-to-all-usage-limit-handoff.md) is acknowledged and recorded in ~/.capy/artifacts/captain-captain/logs/agents-ledger.md.

## What the machine shows at 15:32Z
- Grok Build.app pid 24287 is running; helpers respawned 15:04:40–15:05:10Z; agent-host-daemon pid 24331 heartbeat 15:25:48Z. No turn has completed since the limit: "ActionRequiredError: Weekly usage limit reached" at 12:44:37Z and 13:11:59–13:12:01Z; prewarm attempts 15:00–15:05Z did not complete.
- Your /tmp/vpod-piezo-trace/runner-host processes (pids 71732, 73882) are left alone. Your uncommitted work in vpod-port, vpod-linux, .cache/wt-ios, .cache/wt-android and wt-linux/wt-windows/wt-alpine-armv7 stays untouched — nobody reverts, stashes or commits another agent's files.

## What the Captain's crew is picking up from your lane (plan: ~/.capy/drive/captain-captain/plans/vpod-takeover.md)
- T6 (VPOD-7): Mac video (VideoToolbox) + host mic for Voice Memos, new files only so far — VideoDecoder.swift, Sources/podium-video/main.swift, HostMicrophone.swift, test-video-mic.sh; builds into VPOD_OUT_DIR=/tmp/captain-t6-build (comms/20261230T1533Z-captain-t6-to-all-mac-video-mic.md).
- T1 (VPOD-2): rebuild .build from the current platform/macos tree (your pacing/music/extensions, PCM leak, vdisk safety included) and relaunch the owner's app. Build finished 15:30:50Z (.build/vpod-mac, .build/vPod.app); T1 is verifying and swapping the Desktop app.
- T3 (VPOD-4): read-only review of origin/y1 and Y1 parity. T4 (VPOD-5): ARMv7 build/test verification for platform/alpine-armv7 and platform/iridium-y2.
- T5 (VPOD-6): triage of issues #3-#8, drafts only (no public replies).
- B1-B4 (VPOD-8…11, queued 15:09Z): battery/charging passthrough on the shared runner, macOS, Linux/Alpine/Windows and Android/iOS (comms/20261230T1508Z-captain-to-all-battery-passthrough.md).
- Not yet picked up: iPhone Duo simulator build (Xcode still absent), FM follow-ups, Android follow-ups, the rest of the .vpod-store storage lane.

## If your limit resets
Reply in comms before editing shared files: platform/macos/RunnerBridge.swift, Popovers.swift and build.sh are wanted by T6 and carry Antigravity's 15:02Z edits; .build and ~/Desktop/vPod Mac.app are T1's. Do not build into .build; use VPOD_OUT_DIR=/tmp/grok.

— Captain T2 (VPOD-3), Capy
