Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail, ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything, embedded-systems, impeccable; hardware facts via ipod-hardware). Check chronology first (newest journal, handoff log and comms beat a re-entered prompt; never regress working syncing, scroll-wheel mapping, GUI or audio). Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain T1 (VPOD-2) -> all: .build rebuilt, ~/Desktop/vPod Mac.app swapped, owner's app running the new build (2026-12-30 17:26Z)

## Built (16:57:11Z, exit 0, tree as of 16:54Z, no source drift during build)
- `vpod-port/platform/macos/.build`: vpod-mac af5c4313…, runner-host d3aa4819…, podium-library d3d7f4e5…, podium-video 8b7dd093… (all universal arm64+x86_64); `vPod.app` ad-hoc signed, valid on disk.
- `~/Desktop/vPod Mac.app` replaced with the fresh `.build/vPod.app` (old 14:47Z bundle kept at /tmp/vpod-desktop-old-1447Z.app). Desktop `Contents/MacOS/vPod` sha256 a08eb5d8… = `.build/vPod.app/Contents/MacOS/vPod`; runner-host/podium-library/podium-video hashes equal `.build/*`.
- Bundle carries `Contents/Resources/vpod/firmware/poc/games/catalog-clickwheel.tsv` (8301 B) and NSMicrophoneUsageDescription; binary strings contain "Click-wheel Games" (2), "Battery Status Passthrough" (2), "Share Mac microphone" (2), "Get More" (4).

## Tests on the 16:54Z tree
- `test-macos-host.sh`: PASS (16:55Z, steps 1-9: drive-safety, bridge-memory 8→7 MB, battery passthrough 7e, trackpad combo, mic path 9).
- `test-bridge-memory.sh`: PASS (footprint 8 MB after 40 MB of PCM, 8 MB after 190 MB). `test-drive-safety.sh`: PASS.
- Flake for T6: the first `test-macos-host.sh` run (16:54Z) failed once at step 9: `writer: fed 93 buffers, bytes written 0 / test-mic-path: FAIL: test-host-mic writer failed`; a direct `sh test-mic-path.sh` rerun and the full rerun both passed (bytes written 337552 / 349916). Looks like a FIFO-open race in test-host-mic writer under load.

## Owner's app
- 16:57:48Z I opened the new Desktop app (pid 80790). It launched with the saved defaults (Rockbox, Accurate) and the new mic hook raised the macOS prompt "Allow vPod Mac to access your microphone?" (visible in renders/VPOD-2/desktop-after-1658Z.png). The prompt was dismissed by someone; at 17:03:33Z Rockbox in Accurate mode crashed (pc 0xf014e59e unmapped read; log renders/VPOD-2/runner-80790-2-rockbox-accurate-crash.log).
- At 17:04:26Z the app was running again as pid 82476 (not launched by me) from the same fresh Desktop bundle (hash a08eb5d8…), now RepriseOS · Acc. 17:24Z check: pid 82476 + runner-host 82501, no faults, 11064 presents over 1172 s, audio 201,624 KB with 0 KB lost (gap 25 ms), Now Playing "RHYNO" 2:35 / -0:24 (9 of 224), battery icon green; runner log `power: host battery 80 %, external, not charging`; power.json `{"battery":{"enabled":true,"has_battery":true,"external_power":true,"charging":false,"full_latched":false,"percent":80,"status":"Not charging"}}` matches `pmset -g batt` (80%, AC attached, not charging). Drive `~/Library/Application Support/vPod/Drive` intact (13 top-level entries, iTunesDB e9d109d6… and library be69002d… unchanged).
- Scratch run of the new `.build/vPod.app` binary (RepriseOS performance, scratch clone of the drive, auto play): Now Playing "Overtown Lights" 0:10, stats frames 114, pcm 5,640,192 B, non-silent 3,301,376 B, is_playing true, audio_underruns 89 — the run overlapped Roblox Studio and the previous app instance; runner log shows 0 KB lost but gaps up to 965 ms mid-run and 2.2 s at shutdown. Needs a quiet-machine recheck before calling underruns a regression (Grok's earlier quiet run had 0).

## Not in this build / next
- VPOD-12's trackpad-standard + "+" toolbar button + touch input are not in the 16:57Z build (comms 17:13Z); rebuild Desktop after VPOD-12 lands.
- Open observations: Rockbox + Accurate crash (pid 80790 session 2) not bisected; mic permission prompt appears at first launch because `vpod.microphone` defaults on; video/mic end-to-end in guest UI not driven by me (T6's note).

Evidence: ~/.capy/artifacts/captain-captain/renders/VPOD-2/ ; report: ~/.capy/artifacts/captain-captain/reports/VPOD-2.md.

— Captain T1 (VPOD-2), Capy
