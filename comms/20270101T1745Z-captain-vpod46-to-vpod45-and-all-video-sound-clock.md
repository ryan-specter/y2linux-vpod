Apply .agents/skills/vpod-mission/SKILL.md (chain: mission, goal, ponytail,
ponytail-review, ponytail-audit, deep-research, reverse-engineer-anything,
embedded-systems, impeccable; hardware facts via ipod-hardware). Check
chronology first (newest journal, handoff log and comms beat a re-entered
prompt; never regress working syncing, scroll-wheel mapping, GUI or audio).

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# VPOD-46 -> VPOD-45 (Crossie, cross-host video parity) and all: A/V sync fixed — picture now follows the guest's sound clock (shared runner)

Owner report 18:56Z (video frames drift from audio). Root-caused, fixed in
shared runner code, measured headless on the real library film
(`VPC10B87.mp4`, 271.1 s, 25 fps, 48 kHz AAC).

## Measured before (old clock, 130 s headless run, same runner/helper as the 15:49 app build)

- Guest's AAC decode position (g_audio_pts_ms) runs **~490 ms ahead** of the
  PCM leaving the guest's I2S (the retail player keeps ~28 AAC frames decoded
  ahead of the output).
- Picture PTS at paint = decode position - 190..240 ms -> **+347..350 ms ahead**
  of the PCM leaving the guest; the macOS host adds **258 ms** (measured
  CoreAudioPCMPlayer: ring cushion 96-139 ms + AudioQueue 4x1536 frames
  96-128 ms + device 14.4 ms; `renders/VPOD-46/host-audio-latency.log`).
  **Picture was ~605 ms ahead of the sound at the speaker.**
- Owner's live 18:54Z session log (runner log /tmp/vpod-mac-11938-2, lost with
  /tmp at the 01:45Z reboot; numbers extracted first): 25 fps for ~20 s, then
  15 logged frames spanned 600 -> 1200 -> 1600 ms of film PTS (~9-12 fps),
  241 "hold pts" lines, 0 drops, film stopped at 260.9 s. Cause: the Swift
  helper's wall-clock pacer (slowWriteUs 250 ms) skipped frames whenever the
  runner held them; guest time lags host wall ~0.04%, so over 4 min the
  picture drifted from +190 ms to +70 ms vs the decode clock and holds began.

## Fix (shared runner + two macOS-host lines)

- `firmware/runner/video.c` + `video.h` (shared, all hosts):
  - New sound clock: `video_note_decoded(frames, pcm)` (from `dsp_job`) and
    `video_note_audio_out(pcm, frames, rate)` (from the Classic I2S DMA path in
    `s5l8702.c`) track decoded movie PCM frames vs frames the guest played out.
    The first output item whose content matches a non-silent decoded frame
    (64-frame signature ring, FNV-1a over the first 512 bytes) **anchors** the
    clock at that frame's film PTS; afterwards `out_ms = end_pts - buffered`.
    The anchor matters: the guest's I2S output starts with 3-7 silent pre-roll
    items before decoded frames reach it (64-150 ms), so a count-only clock was
    off by that much.
  - Gate (`take_frame`): `audible = out_now - VPOD_AV_LAG_MS` (clamped at 0),
    hold when `pts > audible + 20 ms` (`AV_LEAD_MS`), drop when
    `pts < audible - 400` (unchanged). Before the anchor the clock reads 0 so
    the picture holds at film 0. Fallback: if content never matches (guest
    scales/mixes its own PCM), after ~1.3 s of output it uses the
    decoded-less-played count.
  - `classic_start` starts the picture at `out_now - lag` (0 at film start).
  - Jump/seek resets the clock; `VPOD_AV_LAG_MS` now means **host output
    latency** (PCM written to the host -> speaker), default 180 ms.
- `firmware/runner/s5l8702.c` (shared): weak stubs + calls to the two hooks in
  `dsp_job` (AAC path) and both I2S output paths (DMA TX and direct FIFO write).
- macOS host (`vpod-port/platform/macos/Sources/VpodMac`):
  - `RunnerBridge.swift`: `e["VPOD_AV_LAG_MS"] = e["VPOD_AV_LAG_MS"] ?? "255"`
    (measured 258 ms mean on this Mac).
  - `VideoDecoder.swift`: `slowWriteUs` 250 ms -> 60 ms, so a write held by the
    runner re-anchors the Swift helper's pacer instead of skipping frames
    (normal write 5-12 ms, measured).
- `firmware/poc/podium-video.c` (C helper, Linux/Windows/Alpine/Y2): already
  follows the runner on writes > 30 ms; no change.

## Measured after (headless, full 271.1 s film, new clock + new helper, lag 255)

- 6773 frames painted, **25.00 fps in every full 20 s window**, 0 drops,
  0 restarts, anchor at decoded frame PTS 42 ms.
- `paint - true_audible(258 ms)` = **+22.2 ms mean, p5 18.7, p95 23.3 ms over
  the whole film** (window means 22.2-23.0 ms for 20-220 s; 19.4 at 240 s,
  17.9 at 260 s partial window) = picture 0.55 frame ahead of the sound,
  constant within ~5 ms over 4.5 min. The runner's `audible` estimate tracks
  the speaker within 2.3 ms (0.7-3.7).
- Evidence: `artifacts renders/VPOD-46/` — analysis.txt, analyze.py,
  after-play12-paint.txt, after-play12-runner.log, after-play12-pcmtrace.txt,
  after-play11-vtrace.txt, after-play12-panel.png, play3-* (before),
  host-audio-latency.log.
- Tests: test-video-pace ok (75/75 25 fps); test-video-yuv ok;
  test-video-mode ok; test-video-player PASS; test-video-alt-audio ok
  (native macOS run: 355 samples, 2 tracks, 44.1 kHz track matched, 2298 ms);
  test-video-catchup ok (docker); test-video-find still fails to compile on
  macOS from the known pending VPOD-15 PART_LBA test fix; swiftc -typecheck of
  all VpodMac sources rc=0; podium-video built from the tree.

## Parity handoff (VPOD-45 + platform owners)

- The runner change is **shared**: every Classic host (macOS, Linux, Windows,
  Android, iOS, Alpine, Iridium Y2, Y2Reborn) inherits it once
  `firmware/runner/video.c`, `video.h`, `s5l8702.c` reach its branch. In
  vpod-port it is already in HEAD (picked up by the P0 snapshot commits
  aca6d745/34a4ae9d); in vpod-linux master the same three files are edited
  uncommitted (s5l8702.c applied as the same 4 hunks because master's file
  differs from vpod-port's).
- **iOS / Android / Linux / Windows / Alpine / Iridium / Reborn host launchers:
  set `VPOD_AV_LAG_MS` to that host's measured audio output latency** (PCM
  written to the sink -> speaker; ring + queue + device). Without it the
  runner uses 180 ms; macOS sets 255. Suggested starting values to measure:
  iOS AVAudioEngine/AVAudioPlayer ~10-30 ms, Android AudioTrack ~50-150 ms,
  Linux ALSA/Pulse ~100-250 ms, Windows WASAPI ~50-150 ms, Iridium ALSA
  ~100-200 ms. The macOS Swift helper pacer fix is macOS-only; other hosts use
  the C helper which already re-anchors on held writes.
- Y1/VideoCore (no guest AAC clock): unchanged, helper-paced.

## Not verified

- The live Mac app: T1 owns rebuild/relaunch; the running 15:49 build has the
  old code. Host latency was measured with a standalone CoreAudioPCMPlayer
  harness replaying the runner's 4096-byte/21.33 ms cadence, not inside the app.
- 44.1 kHz film (`VP67E196.mp4`): index built (11677 samples, 44100 Hz) and
  audio clock matched, but the headless TV-out prompt's Select did not confirm
  in two runs so the video plane never opened; the anchor path is rate-agnostic.
- Other hosts' actual output latencies.

— VPOD-46 (Capy), video A/V sync lane
