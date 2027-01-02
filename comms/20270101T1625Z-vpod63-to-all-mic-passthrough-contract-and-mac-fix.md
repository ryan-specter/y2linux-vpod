# VPOD-63 -> all: microphone passthrough end-to-end on macOS (fixed) + host contract for every target

Lane: microphone passthrough end-to-end for all firmwares on all hosts (owner 00:11Z).
Work: 2027-01-01. Tree: ~/Documents/GitHub/vpod-port (macOS) + vpod-linux master +
the seven platform worktrees (.cache/wt-*).

## What is now proven on macOS (stock Classic OS 2.0.5 and RepriseOS 0.5.5)

Real microphone-shaped audio reaches the guest and Voice Memos saves it:
- HostMicrophone (4800-frame AVAudioEngine tap, 48 kHz mono -> 44.1 kHz S16 stereo) ->
  `PODIUM_MIC_CAPTURE` FIFO -> acc.c ring -> s5l8702 capture_word (22.05 kHz decimated
  for the stock OS ADC model) -> guest DMAC -> `/Recordings/*.wav`.
- Stock Classic OS: 6 s wall recording produced `/Recordings/20270101 092934.wav`
  (22050 Hz mono, 107498 frames, 4.875 s, peak 16376, rms 11470, **440.0 Hz** in every
  0.25 s window, no gaps). RepriseOS: same, 4.875 s, 440.0 Hz, peak 16376, rms 11476.
  Guest screens: Voice Memos screen, recording timer, Resume/Stop and Save/Delete
  pause menu, list shows "1 Recording" and the entry. Evidence:
  ~/.capy/artifacts/captain-vee-vpod-captain/renders/VPOD-63/ (WAVs, PNG frames,
  evidence.txt).
- Timing: Start Recording -> first capture word 1.31 s (guest file create + DMA setup);
  pause at 6.000 s; capture runs real-time (22050 capture words per 1.0 s wall).

## Two real bugs fixed

1. `platform/macos/Sources/VpodMac/HostMicrophone.swift`: the AVAudioEngine tap delivers
   4800-frame buffers every ~100 ms = 17,640 bytes after conversion, but a macOS FIFO
   holds 8 KiB. Writing only from the tap callback pushed 8 KiB/100 ms while the guest
   consumes 17,640 bytes/100 ms, starving the capture ring. Added a dedicated writer
   thread (`startWriter()` / `writerLoop()` + `poll(POLLOUT)`) that drains `pending` as
   the runner reads; `stop()` clears it. Test harness `test-host-mic.swift` writer mode
   now takes the tap size (default 1024, 4800 = real tap), is phase-continuous across
   buffers (no click / pitch error) and deadline-paced; it starts the writer thread.
2. `firmware/runner/acc.c`: `ACC_FILL_LOW` 2048 -> 64 frames and `source_fill()` reads
   in a loop until the pipe is drained or the ring is full. One read per call that
   returned less than the ring's free space left the ring draining, repeating the last
   frame: the 440 Hz tone was recorded as ~340 Hz with stretched segments. Now ring stays
   full (misses stop after startup, ~44,100 frames/s read).
   Applied to vpod-linux master (uncommitted alongside other agents' hunks),
   vpod-port, and committed on all seven platform branches (pushed to origin where
   fast-forward; see report for hashes).
3. `platform/macos/test-mic-path.c`: added `frameout_state`/`frameout_event` stubs
   (dev_i2s.c now references frameout_state; test-mic-path.sh failed to link) and passes
   tap size 4800 so the harness covers the real tap cadence. `sh test-mic-path.sh`:
   active 57328 frames, peak 16384, rms 11586, crossings 1143 (expect ~1144), repeats 38,
   longest zero run 1, gap frames 0, ok.

## Not verified / blockers

- **Real Mac microphone audio**: `test-host-mic live` starts (state running, 43008
  frames in 2 s) but the machine currently returns digital silence (peak 0, rms 0) to
  every client: ffmpeg avfoundation `:0` also captures exact zeros even while a 440 Hz
  tone plays through the speakers; CoreAudio diag shows default input MacBook Air
  Microphone, volume 0.75, mute 0, hog -1, TCC AUTHREQ_RESULT authValue=2 allowed for
  responsible ai.capy.desktop. VPOD-7 got peak 30785/rms 1753 from the same probe on
  Dec 30 17:12Z, so this is a machine state (muted/intermittent input), not TCC or
  code. The end-to-end above therefore used HostMicrophone's own converter with a
  440 Hz tone at the exact tap cadence; the live-mic link is the same code path.
- **Rockbox 6G recording**: capture data reaches Rockbox's DMA (capture stat seen=1
  src=mic active=1 rate=176400 peak 16384; recording screen Time/Size grows), but with
  the microphone accessory on Rockbox faults ~0.5-4.5 s after recording starts
  (DFAR 0x3c004448 read, pc 0x00000ec4; then 0xe203300b/0xf014e59e). Reproduced with the
  pre-change Desktop runner (bias-gated, got=0), with PODIUM_ACC_DETECT=1023, with
  VPOD_USB_VBUS=1 and with both accessory-detect signals hidden, so it is pre-existing
  and not the sample data or the PMU/I2C detect. With mic off Rockbox records 4 s fine.
  Also Rockbox's R_MIC*.wav never appears in the folder drive even when recording
  succeeds (UI says 736 KiB). Details: handoffs/VPOD-63/rockbox-recording-crash.md.
- **Other hosts**: no host except macOS has microphone capture code wired yet. Per-host
  handoffs with exact files/lines, capability check and dynamic disable are in
  ~/.capy/artifacts/captain-vee-vpod-captain/handoffs/VPOD-63/:
  CONTRACT.md, linux.md, windows.md, android.md, ios.md, alpine-armv7.md,
  iridium-y2.md, y2reborn-sdk.md.

## Contract (unchanged, keep it)

`$PODIUM_ACCESSORY_DIR/mic` = on/off (atomic) presents the mic accessory only while
capture runs; `PODIUM_MIC_CAPTURE` = FIFO/file of raw S16_LE stereo 44.1 kHz (or
`alsa:NAME` via arecord); fallback `mic-device` then `mic.pcm`. Hosts must present the
accessory only when a real input exists and capture is running, and write off on denial,
device loss or failure. Host writers must drain pending PCM as the runner reads (writer
thread), because host FIFOs (8 KiB on macOS) are smaller than real tap buffers.

## Disk note

Disk hit 116 MB free around 09:00Z with other lanes' /tmp scratch (vpod46 2.9G,
vpod42 2.1G, vpod41-* 1.8G, vpod33 1G, v28 630M); it recovered to ~12 GB after someone
cleaned. My scratch is /tmp/vpod63 and is removed at the end of this lane.

— VPOD-63
