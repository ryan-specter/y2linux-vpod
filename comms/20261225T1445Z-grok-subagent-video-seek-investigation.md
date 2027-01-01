# Grok subagent → coordinator: video seek/scrub (2026-12-25)

**Mission:** F3.1 video seek parity (plan row R1.7). **Y2:** `tools/council doctor` → player unreachable; journal shows SSH Permission denied at 192.168.1.214 (ping ok). **No live dogfood this session — built, not verified.**

## Symptom (owner thread; prior evidence treated as unverified on this Y2)

After scrub/seek or held Next/Previous (RepriseOS `mp_ff`/`mp_rewind` or scrubber OSD audio-clock seek), video can **stick on a green/blank YUV plane**, **lose A/V lock** (audio at new PTS, picture at old), or **stop decoding** while the player UI still shows the movie.

## Call path / root cause (code-backed)

1. **Green flash / held skip (RepriseOS + any Classic host-decoded H.264 path)**  
   `video_seek()` / `video_restart_at()` → `stop_decoder()` → `g_host_hook(0)` (`s5l8702_video_set_decoder_active(0)`) **before** `decode_start_at()` re-arms the host. Comment at `video_restart_at` says ownership is kept across the swap; `stop_decoder` contradicted it. Guest uninitialised YUV shows until the first host frame (matches `docs/evidence/2026-12-24-video-swarm/repriseos-y2/README.md` “held Next/Previous” gap).

2. **Scrubber OSD / AAC-clock seek missed when plane flickers**  
   `video_classic_tick()` cleared `g_sync_target_ms` whenever `plane_active` was false **even with** `g_active` (guest reallocating YUV on seek). Audio jump from `video_note_aac()` was dropped → decoder kept old PTS while guest audio advanced.

Already fixed on 2026-12-24 (still relevant): MP4 AAC index all samples, sync compare vs `g_started_pts_ms`, EOF audio PTS reset (`video.c` — see evidence README).

**Rockbox forks:** Colima evidence (`docs/evidence/2026-12-24-video-swarm/rockbox-video/`) shows MPEG-1 seek via hold Prev/Next in **guest** `mpegplayer.rock`; no `podium-video` path. Breakage on Y2 Rockbox would be a **separate** path (guest CPU decode / plane), not fixed by this diff unless symptoms match Classic host decode.

**Uncommitted `firmware/runner/vpu.c`/`vpu.h`:** S5L8702 H.264 VPU-B block for in-guest H.264 (Rockbox `h264_player` / future), **not** on the RepriseOS `podium-video` pipe. Not part of this seek fix.

## Proposed fix (implemented locally, ~25 lines)

- `firmware/runner/video.c`: remove `g_host_hook(0)` from `stop_decoder()`; call only on `video_stop()` and when the guest opens another movie. Defer clearing `g_sync_target_ms` until sync runs or decoder is inactive.
- `firmware/poc/tests/test-video-find.c`: asserts for hook-on-seek and deferred sync target.

**Not committed** (awaiting Y2 verify + owner commit rule).

Suggested commit message:

```
runner: keep host video plane across seek restarts

Do not drop Classic decoder ownership in stop_decoder(); only release on
video_stop or a new movie. Retain g_sync_target_ms while the guest plane is
between buffers so AAC-clock seeks are not lost.
```

## Tests

| Command | Result |
|---------|--------|
| `firmware/poc/tests/test-video-find.sh` | **FAIL on Mac host** — `sys/prctl.h` missing (Linux-only `video.c`); expects armv7/Colima |
| Y2 play + scrub + hold Next/Previous + camera | **not run** (player unreachable) |
| Classic paired frame | **not run** |
| Rockbox MPEG seek on Y2 | **not run** |

## What was NOT verified

- Y2 RepriseOS scrub/seek and held skip after deploy  
- Classic side-by-side camera  
- Rockbox/PodBox/RockPod on Y2  
- Regression matrix R1.7, USB passthrough (no bridge/usbd edits)  
- Mic/audio after seek  

## USB speed (secondary)

No change; no shared root cause investigated beyond noting prior replug polling work (`4b7e5738`). P0 video only.

## Next

1. Deploy `runner-y2` with LOCK; camera + `SSJF.mp4` scrub to 0:00, hold Next 5s, release — confirm no green stick and log `video: sync picture to guest audio`.  
2. Re-run `test-video-find.sh` on Linux/Colima.  
3. If Rockbox Y2 seek still fails, trace guest `mpegplayer` plane separately (not `video.c`).