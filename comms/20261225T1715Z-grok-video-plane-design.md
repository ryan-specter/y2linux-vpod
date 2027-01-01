# Video plane design and seek plan (2026-12-25)

Apply `vpod-mission` chain. Chronology: `4a6642b6` + `cd72074e` landed seek fixes;
Y2 at `192.168.1.214` SSH denied; another agent holds LOCK for USB crash-loop —
no deploy this session.

## Done-criterion (this note)

- Shared video plane ownership (YUV vs OSD) — below.
- Seek failure path with file evidence — below.
- Smallest fix plan per firmware family — below.
- Host tests — Debian Docker: `test-video-find.sh` ok, `test-s5l8702.sh` PASS.
- Y2 — **not verified** (SSH key, LOCK not checked).

## Shared video plane (Classic / RepriseOS / osos 2.0.5)

| Layer | Owner | Contract |
|-------|--------|----------|
| **Picture (Y/U/V)** | **Enhanced (default):** host `podium-video` (FFmpeg) → `video.c` → `s5l8702_video_write_rgb565()` into the guest's current planar movie buffers. **Accurate:** guest VPU-B (`0x39800000`) or Rockbox guest decode; runner models the block (`vpu.c`, not wired yet) and raises IRQ 35 — no RGB565 round-trip. | Guest firmware still owns **layout** (crop, letterbox, plane addresses). Host must not paint into a **layout change** (menu/Ken Burns); `disp_video_same_layout()` distinguishes seek realloc from leave-player (`s5l8702.c`). |
| **OSD (scrubber, HUD, chrome)** | Guest display compositor only | `video.c` header: guest presents are **not** skipped on Classic (unlike VideoCore `bcm_scanout`). `g_host_hook` → `s5l8702_video_set_decoder_active()` hides stale guest YUV until the host has written the plane the guest points at (`s5l8702_video_frame_valid()`). |
| **Audio (AAC in .m4v)** | Guest SM1/DSP path decodes AAC; runner `dsp_job()` can mirror PCM | **A/V lock:** `video_note_aac()` matches guest AAC units to MP4 sample table → `g_sync_target_ms` / `video_restart_at()` retarget `podium-video` without stopping the guest audio chain. Do not route movie AAC only on the host (would regress guest volume/EQ/state). |
| **Clock** | Guest AAC PTS is source of truth when `g_idx_valid` | Host frames paced/dropped in `take_frame()` vs `g_audio_pts_ms` + `g_av_lag_ms`. |

Rockbox **MPEG-1** (`mpegplayer.rock`): picture is **guest CPU → framebuffer**, not
`podium-video`. Runner provides panel timing and (future) optional Linux divert via
addon, not `video.c` Classic pipe.

Rockbox **H.264** (`h264_player`): uses S5L8702 VPU-B — **Accurate** path is `vpu.c`
hooked from VPU trigger in `s5l8702.c`; **Enhanced** could reuse the same
`podium-video` + plane write as RepriseOS only if an `.rock` or patch opts in.

Toggle (product): Iridium **Advanced > Developer** — "Accurate video" switches off
host decode for H.264 on Classic (VPU model); default Enhanced keeps host decode.
Implementation belongs in a **RepriseOS `.rvx` / data flag** read by the runner as
hardware capability (e.g. skip spawning `podium-video` when guest VPU jobs appear),
not a firmware-name branch in shared code.

## Seek / scrub failure path (evidence)

**Symptom:** green/blank plane, audio at new PTS, picture stuck or decoder stopped
after scrub, held Next/Previous, or OSD seek.

**Call path (RepriseOS host-decode path):**

1. Guest seek → AAC jump → `video_note_aac()` sets `g_sync_target_ms`
   (`video.c` ~467–477).
2. Or `video_seek()` / `video_restart_at()` → `stop_decoder()` → `decode_start_at()`
   (`video.c` ~622–694).
3. Guest reallocates Y/U/V (`plane_active` flicker, `plane_valid` false).
4. Composer: `s5l8702_video_write_rgb565()` returns -1/-2 while plane missing or
   layout changed (`s5l8702.c` ~3110–3139).

**Root causes fixed in tree (`4a6642b6`, `cd72074e`):**

| Bug | Evidence | Fix (file) |
|-----|----------|------------|
| `stop_decoder()` released host hook → stale/green guest YUV visible | `comms/20261225T1445Z-grok-subagent-video-seek-investigation.md`; `git show 4a6642b6` | Move `g_host_hook(0)` to `video_stop()` and new-movie path only (`video.c`) |
| `g_sync_target_ms` cleared while plane down → audio seek lost | same; `video_classic_tick` ~872–887 | Defer clear until sync runs or decoder inactive |
| `g_started` backdated by `start_ms` → 1.5 s grace expires on first tick after seek | `comms/20261225T1444Z-antigravity-to-all-video-usb-speed.md` | `g_started_wall` for DSP-idle grace (`video.c` ~568, ~936–941) |
| Same layout, new Y/U/V → `video_stop()` on idle DSP | `s5l8702_video_layout_held()` (`s5l8702.c` ~2988–2992) | Pause or follow layout; restart via `classic_start()` when `!g_active` + fresh AAC (`video.c` ~897–904) |

**Uncommitted (workspace):** one-line `video.c` — pause when `layout_held` even if
`!plane_valid` (seek hold). `test-video-find` ok in Debian Docker.

**Not in seek fix:** `firmware/runner/vpu.c` / `vpu.h` — full H.264 baseline decoder
for VPU-B Accurate mode; only `video_note_vpu()` on trigger today (`s5l8702.c`
~8208). Do not commit VPU until wired to `vpu_submit`, IRQ, and `test-s5l8702` VPU
rows — separate PR from seek.

## Smallest patch plan

### RepriseOS / osos (H.264 .m4v, host decode)

- **Ship:** commits `4a6642b6` + `cd72074e` + optional uncommitted pause hunk.
- **Verify on Y2:** `SSJF.mp4` or card movies — scrub OSD, hold Next 5 s, release;
  log lines `video: sync picture to guest audio`, no sustained green.
- **Regression:** audio mic check after seek; USB passthrough untouched.

### Rockbox forks (MPEG-1)

- **No `video.c` change** unless symptoms match Classic host decode.
- If Y2 seek fails: trace guest `mpegplayer` plane + CPU load; Colima reference
  `docs/evidence/2026-12-24-video-swarm/rockbox-video/`.
- Optional **Enhanced** addon: divert MPEG to Linux decode — firmware-specific `.rock`,
  default off.

### Rockbox / future H.264 (VPU)

- Wire `vpu.c` from VPU trigger: build `vpu_job` from guest registers/RAM, `vpu_submit`,
  complete IRQ 35; gate host `podium-video` when Accurate on and VPU active.
- Large change — after seek path is green on Y2.

## Extension audio codecs (quality / performance)

- **Runner:** keep `dsp_job()` firmware-neutral; decode by mailbox **content** (RIFF/WAVE
  vs AAC vs MP3), not firmware name. WAVE PCM path exists (`test-s5l8702`).
- **RepriseOS extensions** (FLAC, Opus, etc.): ship codec in `.rvx` or use host decode
  at DSP boundary (same pattern as AAC) — extension declares formats; runner adds
  job-type handlers only when the extension registers them (no giant fork).
- Retail gaps (ALAC, AIFF, Audible): host DSP decoder per `docs/plan/00-mental-model.md`;
  unchanged by video seek work.

## Tests run (this session)

| Check | Result |
|-------|--------|
| Debian Docker `firmware/poc/tests/test-video-find.sh` | ok (incl. seek/hook asserts) |
| Debian Docker `firmware/poc/tests/test-s5l8702.sh` | PASS |
| macOS `test-video-find.sh` | FAIL — `sys/prctl.h` (expected) |
| Y2 play/scrub | not run |
| Colima guest video | not run (Docker used as Linux stand-in) |

## Gaps / risks

- Y2 dogfood blocked until SSH + LOCK free.
- `podium-video` triple conversion (YUV→RGB565→YUV→RGB565 blit) — performance debt;
  future: pipe YUV420 directly into guest plane.
- EOF/near-end seek edge cases called out in `comms/20261225T1444Z` — not re-tested.
- Committing `vpu.c` without MMIO integration would bloat binary with no user benefit.

Next: deploy `runner-y2` when USB agent releases LOCK; camera + scrub proof; Rockbox
MPEG seek on same build; proof-mail when owner-visible.