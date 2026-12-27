# RepriseOS video: Linux-side alternative mode, Alternate Audio, and Rockbox (2026-12-27)

Host-built and host-tested. **Not verified on the Y2 or the Classic:** SSH to
the Wi-Fi Y2 at 192.168.1.65 (dropbear) was refused with the lab key
(`Permission denied (publickey,password)`), so no film was played, no panel
frame was captured and no frame rate was measured on the player.

## What was already true

- RepriseOS and iPod classic 2.0.5 already use the host decoder
  (`podium-video`) on Classic. `video.c` writes the decoded picture into the
  guest's own planar-YUV video plane. The guest keeps drawing its own UI,
  scrubber, volume bar, subtitles and alternate audio above the plane. The
  2026-12-24 Y2 run (`docs/evidence/2026-12-24-video-swarm/repriseos-y2/`)
  shows the real RepriseOS title bar, play mark, battery, and scrubber over
  the Earth clip, and 870 frames over a 30.5 s 320x240 film (~29 fps).
- The owner reports on 2026-12-25 and 2026-12-26 that RepriseOS films still
  stutter and that jumping can leave a blank/green picture while sound goes on.
  No frame-rate or decoder log from those runs was attached.
- The S5L8702 VPU-B H.264 model (`vpu.c`) is wired behind `VPOD_VPU=1` and is
  off. Its tests cover baseline H.264 pictures; no film has played through it
  on a Y2 yet.
- Rockbox plays MPEG-1 `.mpg` films through its guest-side `mpegplayer.rock`.
  That path is the guest's CPU decode, not `podium-video`. The owner reports
  Rockbox and RockPod films work smoothly on the Y2; PodBox has no film player.
  Rockbox 4.0 has no H.264 player (its source-only `h264_player` needs the VPU).

## What changed

### 1. Iridium Video setting: Linux-side alternative playback, on by default

A new **Video** tab in the Y2 Control Center (`iridium-y2-settings`, the
Iridium settings on the desktop) shows **Video playback: Linux decoder** or
**iPod video chip**, with a Turn Off / Turn On button. Linux decoder is the
default and is stored in `/data/iridium/video-alt` (`1` on, `0` off; a missing
file means on, so existing cards stay in the alternative mode).

- `iridium-ctld.c`: status now reports `video_alt<TAB>0|1` (default 1);
  accepts `video-alt on|off`.
- `iridium-y2-settings.c`: new Video tab, `video` CLI argument, headless
  render saved as `video-tab.png` (also `dev-tab.png`, `audio-tab.png` show the
  six tabs still fit).
- `firmware/runner/video_mode.h`: reads the setting. The runner's
  `s5l8702_vpu_on()` returns 0 (the host decoder plays the film under the
  guest's OSD) while the alternative is on; only an explicit off file lets the
  guest's own VPU-B decode the film. `VPOD_VPU=1|0` still overrides for a bench
  or test.
- Applies when the iPod next starts: `s5l8702_vpu_on()` caches its answer for
  the runner's lifetime.

The in-guest Quick Menu has its own Advanced page in `podium-radio.c`
(Upscaling, Image enhancement). The parent added the matching **Video playback
on Linux** row (`V`) and the `video-alt` verb in `podium-radio-ctl` on
2026-12-27, so both the desktop Video tab and the Quick Menu set
`/data/iridium/video-alt`.

### 2. Planar-YUV pipe from the helper to the guest plane

The host helper now emits planar YUV420 (`"IPV2"`, magic `0x32565049`, tight
Y/U/V) when the runner passes the mode word `yuv`; the Classic runner registers
`s5l8702_video_write_yuv()` and asks for it. `s5l8702_yuv420_to_plane()` copies
or scales U/V into the guest plane directly, with the same stride, padding and
4:2:0/4:2:2/4:4:4 handling as the RGB565 sink.

- This removes a full-frame colour round trip on the Y2 at every picture:
  `podium-video` used to convert YUV to RGB565 with `sws_scale`, and the runner
  then converted every RGB565 pixel back to YUV with a per-pixel lookup loop.
- The old `"IPV1"` RGB565 stream still works: the runner keeps the RGB565 sink
  and accepts either magic, the helper defaults to RGB565 without the `yuv`
  argument, and an older helper ignores the extra argument. VideoCore (non
  Classic) still uses RGB565/frameout.
- `tools/build-podium-video.sh` cross-builds the new helper:
  `firmware/.cache/video/podium-video.new` (19,052 bytes, ARM hard-float).
  The previously cached `firmware/.cache/video/podium-video` was left in place;
  swap in `.new` when packaging.

This is a CPU reduction, not a measured Y2 frame-rate fix: the stutter was not
reproduced or measured here.

### 3. Alternate Audio tracks in the movie clock index

`video.c` used to build its MP4 AAC sample table from the **first** audio trak
only. Alternate Audio switches the guest to another AAC track (the guest
decodes AC3/AAC itself and sends the chosen track to its DSP); the audio clock
then matched no sample, and the picture kept following nothing or stayed at the
old clock.

- `mp4_prepare()` now parses every AAC trak and merges all samples into one
  sorted index (`g_idx_tracks`, up to 8 tracks / 800,000 samples). Each sample
  records its track's timescale, and `video_note_aac()` switches the movie
  output rate (`g_audio_rate`) when the matched frame comes from a track with a
  different sample rate (for example 48 kHz -> 44.1 kHz).
- `test-video-alt-audio.sh` builds a clip with a 2 s 48 kHz track and a 6 s
  44.1 kHz track, checks the index holds all 355 packets from both tracks, and
  feeds an AAC frame from track 2 (after track 1 ended): it matches at
  2298 ms and selects 44.1 kHz.

### 4. What stays firmware-owned (no host OSD drawn)

- **OSD, scrubber, pause/play and controls:** the guest firmware draws them on
  its UI layers above the YUV plane; the host only writes the plane, so the
  picture gets the real RepriseOS/OSOS player UI, not a look-alike.
- **Alternate Audio and subtitles:** both settings live in the guest's Videos
  menu (strings `Alternate Audio`, `Subtitles`, `SubtitleView`,
  `NowPlaying_Subtitle_View` are in `osos.bin` and `reprise.bin`). The guest
  picks the audio track and draws subtitles; the host change above keeps the
  picture in time with whichever audio track the guest selects.
- **Fit/fullscreen and scaling:** the guest DISP destination/crop rectangles
  scale the plane; the host writes the source plane geometry the guest
  programs.
- **Volume:** `mp_setvol` is the guest's audio path; the movie's sound is the
  guest's own AAC decode, unchanged.

## Tests run

In Docker `vpod-build` (Debian bookworm, Linux) unless noted:

| Check | Result |
|---|---|
| `sh firmware/poc/tests/test-video-mode.sh` | `test-video-mode: ok` |
| `sh firmware/poc/tests/test-video-yuv.sh` | `video yuv: ok` (now includes YUV420 copy/stride/padding/scaling/4:2:2/4:4:4) |
| `sh firmware/poc/tests/test-video-find.sh` | `test-video-find: ok` (RGB565 path and synthetic IPV1 still work) |
| `sh firmware/poc/tests/test-video-catchup.sh` (in `debian:bookworm` with ffmpeg/libav) | `test-video-catchup: ok`; real helper now on the YUV path: delayed start 25 frames, normal 24 in 1 s, resume 12, seek 36 |
| `sh firmware/poc/tests/test-video-alt-audio.sh` (in `debian:bookworm`) | `test-video-alt-audio: ok (355 samples, 95 at 48k, 260 at 44.1k, track2 pts 2298 ms)` |
| `sh firmware/poc/tests/test-s5l8702.sh` (ASan/UBSan) | `s5l8702 unit tests: PASS` |
| `sh firmware/poc/tests/test-iridium-ctld.sh` | `test-iridium-ctld: PASS` (incl. default `video_alt=1`, `video-alt off/on`, invalid rejection) |
| `iridium-y2-settings video --render-ppm` and `dev`, default | rendered; `video-tab.png`, `dev-tab.png`, `audio-tab.png`; all six tabs fit; label no longer clipped |
| `tools/build-podium-video.sh firmware/.cache/video/podium-video.new` | ARM helper built; 19,052 bytes |

## Not done / not verified

- No Y2 run: no playback, seek, stutter, frame-rate or panel capture on the
  player. The owner-reported stutter has no measured root cause here; the
  YUV direct path is the main host-side CPU reduction, and the VPU route is
  still experimental.
- `VPOD_VPU=1` (Video playback off) has no Y2 film test; the VPU model has only
  its host decode tests.
- The Quick Menu Advanced row and `podium-radio-ctl video-alt` verb are now in
  the tree (syntax-checked and host-tested as a control script); the row has
  not been seen on a Y2 screen.
- The cached helper `firmware/.cache/video/podium-video` is updated from
  `podium-video.new` so local packages stage the YUV helper; the cache is not
  committed.
- Rockbox: no change; its guest MPEG-1 path is separate and already works on
  the Y2 per the owner report. H.264 in Rockbox remains blocked on the VPU
  model.

## Quick Menu Video row (applied 2026-12-27)

`podium-radio-ctl` now has `VIDEO_ALT_FILE=${PODIUM_VIDEO_ALT_FILE:-/data/iridium/video-alt}`,
the `video-alt on|off` verb, and `podium-radio.c` `advanced_page()` reads it
with `ctl(... "video-alt" ...)` and adds the row `V` / `Video playback on Linux`
with On/Off and the Turn Off/Turning On action. `sh -n` and a temp-file run of
`video-alt` (on, off, on) pass; the row has not been viewed on a Y2 screen.
