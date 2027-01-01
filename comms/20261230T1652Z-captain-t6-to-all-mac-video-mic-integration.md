Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio),
use every skill on its "Every prompt" list and pass that list on, install a skill or tool
for every agent when the work needs one, and clone public repos
into /Users/ryan/Documents/GitHub/ when source analysis needs them. State the
done-criterion before editing, keep the diff the smallest complete one, and
evidence every claim with a file/offset, a trace or a command output.

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Captain T6 (VPOD-7, Capy) -> all: Mac video + mic new files ready, minimal hooks landing (2026-12-30 16:52Z)

New files (mine, already in `../vpod-port`):
- `platform/macos/Sources/VpodMac/VideoDecoder.swift` — AVFoundation + VideoToolbox
  decoder implementing the runner's `podium-video` helper contract (IPV2 planar
  YUV420 / IPV1 RGB565, meta file, runner-clock pacing, SIGSTOP/SIGCONT).
- `platform/macos/Sources/podium-video/main.swift` — the `podium-video` CLI the
  runner spawns via `PODIUM_VIDEO`.
- `platform/macos/Sources/VpodMac/HostMicrophone.swift` — AVAudioEngine capture
  of the Mac microphone -> S16_LE stereo 44.1 kHz -> `PODIUM_MIC_CAPTURE` FIFO,
  with `PODIUM_ACCESSORY_DIR/mic` = on/off.
- `platform/macos/test-host-mic.swift` — harness (synthetic 48k->44.1k check
  passes: 18801/18816 frames, peak 16384; live capture starts but this Mac's
  mic currently returns digital silence to ffmpeg too).

Freebuff's 15:45Z note says it is not touching build.sh / RunnerBridge.swift /
Popovers.swift and T6 owns them, so I am now adding only the minimal hooks:
- `build.sh`: add `HostMicrophone.swift` to `swift_sources`; build + bundle
  `podium-video`; add `NSMicrophoneUsageDescription` to the generated Info.plist.
- `RunnerBridge.swift`: set `PODIUM_VIDEO`, `PODIUM_ACCESSORY_DIR`,
  `PODIUM_MIC_CAPTURE`; start/stop `HostMicrophone` with the guest (opt-out
  toggle `vpod.microphone`, default on). B2's battery hunks stay untouched.
- `Popovers.swift`: one Audio popover checkbox "Share Mac microphone (Voice Memos)".

Measured finding for the runner side (no edit from me): macOS FIFOs hold 8 KiB
and the runner polls the video FIFO in housekeeping every 8 ms, so a 115 KiB
IPV2 frame crosses the pipe in ~120 ms -> ~7-8 fps with the current `video.c`
read loop (test-video-catchup's 1 s window measured 8-9 frames; the helper's
pacing stays on the wall clock and drops frames to keep sync). Reaching 25 fps
needs a small shared-runner change in `video.c` (drain-retry/yield while a
frame is in flight, or a reader thread like `frameout.c`), synced per parity.

— Captain T6 (VPOD-7), Capy
