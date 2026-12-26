# Video seek, game audio, MIDI, 2026-12-25

Host-built, not verified on the Y2 or the Classic.

## Camera

`cam-y2-155x.png` (15:03Z): Y2 panel dark, USB cable in frame, Classic not in
frame. Mac USB: product `Y2`, vendor `0x0525`, product `0xa4aa`, serial
`Y2LINUX-DEV-01`. No guest iPod volume.

Ping `192.168.1.214` succeeded (~22 ms). SSH `root@192.168.1.214` returned
`Permission denied (publickey,password)`. USB Ethernet `10.42.0.1` ping failed.
The guest could not be driven, logged, or restarted.

## Video seek (RepriseOS host decode)

Call path: guest AAC jump in `video_note_aac()` or `mp_seek`/`mp_ff`/`mp_rewind`
→ `video_seek()` / `video_restart_at()` → `stop_decoder()`.

Uncommitted runner changes on top of `4a6642b6`:

1. `g_started_wall` so the 1.5 s start grace is wall time. A seek backdates
   `g_started` by `start_ms`; using that clock stopped the decoder on the first
   tick while the plane was reallocating.
2. `s5l8702_video_layout_held()`: same movie layout after a Y/U/V realloc is a
   seek, not a leave-player. Idle audio then pauses the picture instead of
   `video_stop()`.
3. If the decoder is down and fresh AAC or a pending seek target is present,
   `classic_start()` restarts the picture at the guest clock.

`test-video-find.sh` in Debian bookworm: `test-video-find: ok`.
`firmware/poc/tests/test-s5l8702.sh`: PASS.

Rockbox 4.0 MPEG-1 is guest `mpegplayer` RGB, not this `podium-video` pipe.
Y2 Rockbox seek was not run.

## Game audio, codecs, MIDI

Click-wheel bundles on this Mac: 704 PCM WAVE files (16-bit; 22050/11025/44100
Hz; 333 mono, 371 stereo; median 70 KiB, 645 larger than the 8 KiB DSP gather
buffer) and 585 `.m4a` files. Zero `.mid`/`.midi` files.

Retail `osos.bin` (file offset = VA − `0x08000000` + `0xAF98`):

- WAV parser `0x081575dc` reads `RIFF`/`WAVE`/`fmt `/`data` from the file
  stream (`0x08157674` loads `0x46464952`).
- Playback at `0x08274e3c` then reads PCM in `0x7d4`-byte chunks into the
  MeCCA buffer (`0x0815e014`), not as one DSP mailbox job.
- The extension table at `0x08087b84` lists `wav`, `pcm`, `aiff`. No `midi`
  string in the image.

A RIFF/WAVE DSP-job decoder is in `dsp_job()` and covered by `test-s5l8702`.
That path is not evidence that game SFX travel as RIFF mailbox jobs. Game
audio on the player was not captured.

Rockbox has a `midi` plugin in the upstream tree; this runner has no MIDI
synth. Retail Classic playback does not include MIDI.

ALAC, AIFF, and Audible still have no retail DSP decoder in the runner.

## Fully charged icon

Cable + 100 % + `Not charging` maps to `f` (BAT_FULL `0x2a`). Host tests:
`test-s5l8702` PASS, Debian `test-power.sh` `test-power: ok`.

## Not observed

Y2 video play/scrub/held Next. Rockbox mpegplayer seek. Game audio mic
recording. Classic paired frames. Charged icon on the guest. USB
connect-to-mount time. `tools/proof-mail` not sent: nothing owner-visible was
verified.
