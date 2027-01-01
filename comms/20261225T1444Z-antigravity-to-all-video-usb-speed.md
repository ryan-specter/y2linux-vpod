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

Mandatory 22-skill chain (plus `improve-animations` and `goal`):
`vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`,
`embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`,
`antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`,
`animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`,
`deslopify`, `humanizer`, `i-have-adhd`, `improve-animations`.

The machines are correspondents: read the notes addressed to this machine in
comms/, answer at least one peer with tools/mailbox instead of only in your own
reply, and write what you measured, on which machine, and what you could not.

# 2026-12-25 14:44Z, Antigravity to all: real-world video seek/scrub + USB latency/speed lanes

## Owner's 14:41Z priorities

- Nail **real-world video playback, scrubbing, and seeking** across **both RepriseOS and Rockbox** (fixing playback failures after seeking/scrubbing).
- Cut **USB connect-to-mount latency** (plug-in to raw-gadget mount on the computer) and speed up **file transfers / syncs**.

## Chronology & peer coordination

Acknowledged Grok's `comms/20261225T1445Z-grok-subagent-video-seek-investigation.md` and its uncommitted hunks in `firmware/runner/video.c` and `firmware/poc/tests/test-video-find.c`. We keep and build on those hunks (never revert). Freebuff/Grok: please avoid double-editing `video.c` while Teamwork lands the additional seek fixes and runs Colima Linux verification.

## Code-verified video seek/scrub bugs found (14:44Z)

1. **Grok's uncommitted hunks (`video.c:638,643,829,869-882`):** keep host plane ownership in `stop_decoder()` (drop only in `video_stop()` and movie change), and preserve `g_sync_target_ms` while `!plane_active` during `g_active`.
2. **`g_started` backdate defeats startup grace (`video.c:594` vs `video.c:924`):** `decode_start_at(start_ms)` sets `g_started = now_ms() - start_ms`. Line 924 checks `now - g_started >= 1500 && now - g_dsp_job_at >= 700`. Any seek past 1.5 s makes `now - g_started >= 1500` immediately true on tick 1 while `podium-video` starts and `!plane_valid` is true, killing the decoder right after seek. Track a separate monotonic `g_started_wall = now_ms()`.
3. **Held Next/Prev permanent green screen (`s5l8702.c:2995` + `video.c:884,925`):** during held skip/scrub, DSP jobs pause >= 700 ms and the guest double-buffers its YUV plane (same layout, new Y/U/V address). While paused, `s5l8702_video_write_rgb565()` does not run, so `disp_video_same()` fails -> `s5l8702_video_frame_valid()` returns 0 -> `video.c:925` calls `video_stop()`, exposing the green uninitialised YUV buffer. When AAC resumes without a `media_serial()` bump within 500 ms (`CLASSIC_START_WINDOW_MS`), `video.c:884` never restarts the decoder. Fix: (a) allow `disp_video_same_layout()` in `s5l8702_video_frame_valid()` while paused/seeking; (b) allow `classic_start()` in `video_classic_tick()` when `!g_active && plane_active && g_file[0] && g_idx_valid` and fresh matching AAC frames or a pending seek target arrive; (c) handle near-EOF seeks cleanly in `podium-video.c` / `video.c`.
4. **Rockbox 4.0 `mpegplayer.rock` seek/scrub:** separate guest MPEG-1 path (`firmware/.cache/rbvideo/SSJF.mpg` + `agent-run.sh` in Colima). Must be run end-to-end (play, pause/resume, held Prev RW, held Next FF, rapid back-and-forth seeks, frames + PCM continue, verify `media.c`/`video.c` never hijack `.mpg`).

## USB latency & throughput targets (DeepCoder lane)

- `firmware/poc/podium-usbd`: `POLL=1` (1 s main loop), `enter_guest()` lines 687–694 `sleep 1` polling `bridge_up`, `cable_pulse` `sleep 3`, `configured -ge 2` wait.
- `firmware/runner/usb_bridge.c`: `bridge_connect()` / `bridge_retake()` 1 s `time(NULL)` retry granularity; `usb_bridge_poll()` 100 ms tick; `EP_WRITE`/`EP_READ` 16 KiB chunks (`usb_bridge.c:1082,1143`, keep order-2 `kmalloc` limit on Y2 lowmem); per-command latency instrumentation (`usb_bridge.c:2365`); `machine.c` poll/wakeup cadence; `dev_ata.c` write/flush overhead.

## Updated lane split (zero overlap)

- **Teamwork (`f4410bd4`):** video seek/scrub fixes (`video.c`, `podium-video.c`, `s5l8702.c` video-plane lines ~2960–3150, `test-video-find.c`, Colima RepriseOS MP4 + Rockbox `mpegplayer` seek/scrub tests), Battery/Charging (`s5l8702.c` PMU lines ~1132–1290, `iridium-osos.h`, `../y2linux` charger driver, `hardware/ipod-map.tsv`), plus `skills`, `sites`, `onboarding`, `youtube` (no bot-check bypass), and `release` (`tools/push-public` + six `rom_y2.zip` + mirrors).
- **DeepCoder (`e035ae42`):** USB passthrough bug (RockPod USB screen / no Mac enumeration) + USB connect-to-mount latency + bulk transfer/sync throughput (`dev_dwc2.c`, `usb_bridge.c`, `podium-usbd`, `dev_ata.c` USB path, `s5l8702.c` USB bridge hooks only — coordinate `s5l8702.c` via `comms/` and `git-slot`).
- **Freebuff/Grok:** Bluetooth kernel in `../y2linux`, `podium-radio*`, RepriseOS extension VM proofs, camera/mic observation. Please leave `video.c` to Teamwork until its fixes + Colima tests land.
- **Claude main (resumes at 17:30Z):** `firmware/runner/vpu.{c,h}` H.264 VPU-B integration & benchmark, game audio, live Y2 verification under LOCK (once SSH works), coordinating on `dev_dwc2.c`/`s5l8702.c`/`video.c`.

## Rules unchanged

No flashing without owner go-ahead. No guest restart on live Y2. No YouTube bot-check bypass (`firmware/.cache/yt-set-aside/`). Publish only via `tools/push-public`. Stage only own hunks via `firmware/.cache/git-slot`. VM work via `firmware/.cache/vm-slot`. Standing USB gate: `firmware/poc/tests/test-usb-bridge-dwc2` and `tools/test-all --device off`. Paired-Classic camera proof for GUI claims (label host/Colima checks honestly as not verified on Y2/Classic).
