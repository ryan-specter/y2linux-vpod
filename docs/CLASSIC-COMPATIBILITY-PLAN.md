# iPod Classic compatibility layer: master plan

Status: 2026-12-10. This is the plan of record for the Classic 6G/7G
workstream. It names the work that is done, the one architectural defect that
must be removed before the rest can be trusted, and the order of the remaining
work. Every milestone has a check that produces a file or a measured number.
A stage name is not a check.

The target is a real Classic firmware running its own UI in vPod on the Y2:
its own frames on the panel, its own volume and brightness controls reaching
the hardware, its own audio path producing sound, and its own USB stack visible
to a host. The layer models the S5L8702 machine; it does not replace the
firmware's UI with a native one.

## 1. The one architectural defect

There are two Classic machines in the tree.

| Path | Role | What it has | What it lacks |
|---|---|---|---|
| `firmware/runner/classic.c` | standalone CLI, built by `tools/test-vpod-classic.sh` | ATA, panel command port, USB DWC2, PMU/I2C, wheel register file | the DISP compositor, `frameout`, the codec/backlight event path, the production task/front-end integration |
| `firmware/runner/s5l8702.c` | production machine, built into `runner-y2` and selected by `machine.c` | DISP 2D compositor, LCD/DMAC path, frame pipe, CS42L55 codec, PMU backlight, I2S/DMAC audio, USB | a host test that exercises it |

`tools/test-vpod-classic.sh` measures the first. The player runs the second.
The familiar result, "the app stage is reached and only 3 panel commands are
painted", is a fact about `classic.c`. It is not proof that the production
machine behaves the same way, and it cannot be used to judge the player.

This is the defect: the test gate and the product are different programs. Any
UI, cadence, volume or audio claim made through `classic.c` would be a claim
about a model the owner does not run.

**Decision:** the production machine is the only Classic machine. `classic.c`
either becomes a thin host front end over the same machine or it is deleted.
No feature is added to both.

The first milestone is therefore not a UI fix. It is a test path that reaches
the production machine headlessly and captures its real frame pipe.

## 2. What exists and what is proven

| Area | Evidence | State |
|---|---|---|
| Boot to the app stage | `tools/test-vpod-classic.sh`: `find_image` returns 0, panel output begins at 200 M instructions on the standalone model | measured |
| Storage | ATA sector-boundary interrupt, 328 of 328 sectors matched, partition scan and `find_image` return 0, `disk live` witness | measured |
| Image build | `tools/make-firmware-disk.py` writes the 4096-byte layout, firmware block 63, data volume LBA 187048; the LUN reports tag FAT32 | measured |
| Game library | `podium-games install DIR` and `make-firmware-disk.py --games DIR` carry `Games_RO` and `IC-Info.sidb`; the guest's own FairPlay decrypts | implemented, no launch |
| Production display | `s5l8702.c` `disp_compose()` reads five layer descriptors, blends RGB565/ARGB1555/ARGB4444/ARGB8888, and `s5l8702_frame_poll()` sends 320x240 frames through `frameout` | implemented, not measured on the retail UI |
| Front end | `podium-emulator.c` reads the frame pipe, applies volume and backlight events to ALSA and sysfs, and plays the guest's PCM | implemented, not measured end to end |
| Rockbox USB | `05ac:1261`, 172 descriptor bytes, 11 of 11 host requests, 16 of 16 sectors | measured |
| Retail USB | 0 of 11 host requests; the guest never claims the OTG core | open |
| Classic performance | 96 MB DRAM is accepted and ends at 0x0E000000, 16 MB below `PV_BASE` 0x0F000000; Classic PV stubs exist in `pv.c` and are statically verified, but have never run | open |
| Frame evidence | `tools/frame-capture` now reads the frame pipe, times each frame and rejects a blank image; self-test passes | implemented |

The production display path has never been shown to compose a real Classic UI
frame. That is the gap this plan closes first.

## 3. Target architecture

```
Iridium launcher
  -> runner-y2 (ARM, Y2)
       machine.c
         s5l8702.c  ........ S5L8702 machine: CPU, VIC, timers, I2C/PMU,
                              CS42L55, I2S/DMAC, ATA, DWC2, LCD, DISP
         frameout.c ....... 320x240 RGB565 frames + volume/backlight events
       -> /run/podium/frames.fifo
  -> podium-emulator
       -> DRM panel, 480x360 with 1.5x upscale
       -> ALSA PCM for guest audio
       -> mixer / backlight for guest events
       -> input devices for wheel and buttons
```

The host test path must use the same `s5l8702.c` machine and the same
`frameout` format. The front end can be replaced on a host by
`tools/frame-capture`: it reads the same pipe and writes the same PPM frames.

Boundaries that do not move:

- The guest firmware is never patched to make a test pass.
- A frame is not invented by the front end. It is the guest's composed output.
- Volume and brightness are proven by the front end's applied value, not by a
  log line from the model alone.
- ACFW/repair paths and flashing stay behind the owner's approval.

## 4. Milestones

### M0 — one machine, one headless test path

Done when `tools/test-classic-ui` runs the production Classic machine (on the
Y2 or a host build with the same machine files), captures at least one frame
through `frames.fifo` with `tools/frame-capture`, and reports the frame's
colour count and arrival time. It must fail on a blank frame.

Tasks:

1. Add a host build of `s5l8702.c` + `machine.c` with a null/ file HAL, or run
   the test on the Y2 over SSH inside `tools/e2e-guest`.
2. Point `tools/test-vpod-classic.sh` at that path for UI claims; keep the
   standalone `classic.c` only as a boot-trace tool until it is removed.
3. Make the test's first assertion the frame, not a stage PC.

Risk: `machine.c` carries player-only ALSA/DRM code; the host build needs a
small HAL seam, not a second machine.

### M1 — the retail firmware's own first frame

Done when a real `osos`/`reprise` image paints a 320x240 frame that is not a
single fill, and the frame is saved and inspected. The test prints the first
20 distinct colours and the colour count.

Tasks:

1. Capture the production frame pipe from the retail body.
2. If no frame arrives, name the last device access before the wait and the
   task that owns it (VIC source, PMU register, LCD/DISP register, DWC2).
3. Only then add the missing model register or event. Every new fact goes into
   `hardware/ipod-map.tsv` with its file/offset or trace and the `tools/hwmap
   check` result.

Current evidence to start from: the standalone model reaches `find_image` and
issues 3 panel commands; the production DISP path has never been measured with
the retail body. The first job is to see whether the production path already
paints and the harness was looking at the wrong machine.

### M2 — steady cadence, not bursts

Done when 10 seconds of guest UI produce at least 240 frames (24 fps), a p95
inter-frame gap of at most 50 ms, and no gap over 100 ms. `tools/frame-capture`
reports all three numbers from the pipe. A burst that delivers 240 frames in
two seconds fails the gap check.

Tasks:

1. Make the panel present path drive from the guest's own frame boundary
   (`DISP` commit or LCD `+0x70`), not from a host timer that fires late.
2. Measure the host present cost separately from the guest's draw cost.
3. Fix the largest source of jitter; re-run the same test.

The existing 64 fps compositor ceiling and the 14.6 ms present cost are the
baseline. A number below 24 fps is a failure, not a note.

### M3 — input, volume and brightness reach the hardware

Done when a scripted wheel/button sequence navigates the guest UI, the guest's
volume control produces `FRAMEOUT_EVENT_VOLUME` values and the mixer read-back
follows them, and the guest's brightness control produces
`FRAMEOUT_EVENT_BACKLIGHT` and the panel sysfs value follows it. The test saves
the before/after values and a frame from each screen.

Tasks:

1. Wire the wheel and button events into the production machine's input path.
2. Prove the codec's attenuation register reaches the event with the guest's
   values, not a host guess.
3. Prove the PMU backlight register reaches the event and the sysfs value.
4. Add a negative check: a guest that never changes volume must not change the
   mixer.

### M4 — audio for a real track

Done when the guest plays a track from its own library, the runner writes
non-silent S16_LE stereo PCM, and a microphone recording at low volume passes
`tools/audio-mic-check` with real music. A byte counter alone is not proof.

Tasks:

1. Trace the Classic codec/I2S/DMAC path from the guest's play command to the
   PCM sink.
2. Fill the missing DSP/decode seam only where the guest's own path needs it.
3. Record the output and compare it with the source; do not use a synthetic
   tone.

### M5 — USB sync for the retail firmware

Done when a Linux host and a Mac each enumerate the retail guest, read its
volume and complete a file write/read. This is the existing USB wall: the
retail body never claims the OTG core. It is independent of the UI until the
UI is the thing that starts the driver; keep it after M2 so a working UI can
exercise it.

### M6 — memory, performance and the 196 MB request

Done when the Classic guest uses more than 96 MB of guest-visible RAM without
losing boot or frames, and native execution is enabled for Classic `mrs`/`msr`
sites with a measured instruction-rate win.

The cap today is `S5L_DRAM_MAX_MB` 96: DRAM starts at 0x08000000 and ends at
0x0E000000, 16 MB below `PV_BASE` 0x0F000000. A 196 MB machine would end at
0x14400000, past the paravirtual page, and needs the add-region second window
described in `docs/MEMORY-EXTENSION.md` §4.3. The Classic paravirtual stubs
are present in `pv.c` but have never executed; enable them only after the boot
and frame checks, with an unpatched A/B run, and report the measured trap count
and instruction rate. Do not advertise 196 MB before the window exists and the
guest has used it.

### M7 — games and extensions

The disk-carry work is done. A game launch waits on M1 (a UI that can reach the
Games menu) and on the donor library and `IC-Info.sidb`; the guest's own
FairPlay does the decryption. No key extraction.

## 5. Test and evidence rules

- The acceptance command is one command. It boots the image, reads the frame
  pipe, saves frames, prints the cadence, applies volume/brightness changes and
  saves the read-backs, and plays a track for the microphone check.
- A captured frame must be non-blank by a stated threshold (at least 8 distinct
  RGB565 colours, checked by `tools/frame-capture`). The final UI gate uses a
  higher floor and a human inspection of the saved image.
- Frame cadence is measured from `frameout` arrival times, not from the model's
  counter. The summary is JSON so the test can gate p95 and max gap.
- Volume and brightness are measured at the thing that changes: `amixer`
  read-back and `/sys/class/backlight/.../brightness`. A log line from the
  machine is not enough.
- Audio is measured with a microphone, at low volume, with real music.
- No test-only screen, no stub UI, no synthetic frame accepted as a UI.
- Every new hardware fact gets a row in `hardware/ipod-map.tsv` and a
  `tools/hwmap check` pass. A fact without a source stays an open question.

## 6. Risks and open questions

1. **Two machines drift further apart while both exist.** M0 is the stop.
2. **The retail app stage may wait on a device the model does not present.**
   The standalone trace shows the app alive but painting only parameters. The
   production machine has more devices; measure it before inventing a fix.
3. **CFW data abort at `0x0817b444`.** With `VPOD_ABORT=1` the CFW body treats
   a branch word (`0xea000002`) as a structure pointer. The source of that
   pointer is not identified; do not paper over it with a zero read.
4. **The DISP layer register layout is inferred from the guest's writes.** It
   must be checked against real frames, not only against a self-test pattern.
5. **The Classic codec and DSP path is only partly modelled.** Audio may need
   a decode seam; the guest's own code must remain in control of playback.
6. **96 MB is the first-window ceiling.** 196 MB needs the add-region window.
7. **No player contact in this pass.** The player was unreachable; every claim
   here is host-side or static. Nothing was deployed or flashed.

## 7. Immediate next three changes

1. Build the production-machine host path (M0) and make
   `tools/test-classic-ui` capture one frame. This is the only way to know
   whether the UI wall is in the machine or in the harness.
2. If the frame is present, save it and inspect it; if not, trace the first
   wait after the app stage on the production machine.
3. Add the cadence gate to the same command once frames are steady.

The frame reader and its self-test are in this tree now:
`tools/frame-capture`, `firmware/poc/tests/test-frame-capture.sh`. They are the
measurement primitive for M0–M2, not a substitute for the missing frame.
