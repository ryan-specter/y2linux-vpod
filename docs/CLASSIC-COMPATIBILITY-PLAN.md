# iPod Classic compatibility layer: master plan

Status: 2026-12-10. This is the plan of record for the Classic 6G/7G
workstream. It records the one Classic machine, the gate that proves it, and the
order of the remaining work. Every milestone has a check that produces a file or
a measured number. A stage name is not a check.

**M0 and M1 are closed on 2026-12-10.** `tools/test-classic-ui` builds the
production `s5l8702.c` + `machine.c` machine for the host, boots the tracked
`firmware/guest/classic-2.0.5/reprise.bin` headless, and captures its first
drawn screen from `frames.fifo`. There is no second Classic machine: the
standalone `classic.c` and its CLI were deleted in the same change. The measured
result is in the M0 milestone below and the frame is
`docs/evidence/classic-ui-host/frame-0001.png`.

The target is a real Classic firmware running its own UI in vPod on the Y2:
its own frames on the panel, its own volume and brightness controls reaching
the hardware, its own audio path producing sound, and its own USB stack visible
to a host. The layer models the S5L8702 machine; it does not replace the
firmware's UI with a native one.

## 1. One Classic machine

The only Classic machine is `firmware/runner/s5l8702.c`. It is built into
`runner-y2`, selected by `machine.c`, and linked by the host UI gate with the
same `machine.c`, devices, `frameout` pipe and compositor. It models the DISP
2D compositor, the LCD/DMAC path, the CS42L55 codec, PMU backlight, I2S/DMAC
audio, ATA and the USB DWC2 core.

The standalone `firmware/runner/classic.c` and `tools/test-vpod-classic.sh`
were deleted on 2026-12-10. They were a second bring-up model, not the product:
no frame, cadence, volume or audio claim used them. Boot tracing now comes from
the production machine (`VPOD_MAX_INSNS`, `VPOD_TRACE`,
`VPOD_EXIT_AFTER_FRAME`), not from a third path. The hardware-map rows that
cited the deleted file now cite `s5l8702.c`; rows for facts the production
machine does not model were dropped. `tools/hwmap check` passes.

The first milestone was therefore a test path that reaches the production
machine headlessly and captures its real frame pipe. That path exists.

## 2. What exists and what is proven

| Area | Evidence | State |
|---|---|---|
| Boot to the first UI frame | `tools/test-classic-ui` on the production machine: frame 1 is the Language / Welcome screen after about 834–843 M instructions | measured |
| Storage | The gate builds the firmware disk with `tools/make-firmware-disk.py`; the guest reads the firmware partition and mounts `IPODRESOURC` before the font registry is used | measured by the frame |
| Image build | `tools/make-firmware-disk.py` writes the 4096-byte layout: firmware block 63, stock data volume at LBA 187048 in release builds; the UI gate formats a blank FAT32 volume at the block the MBR names | measured |
| Game library | `podium-games install DIR` and `make-firmware-disk.py --games DIR` carry `Games_RO` and `IC-Info.sidb`; the guest's own FairPlay decrypts | implemented, no launch |
| Production display | `s5l8702.c` `disp_compose()` reads five layer descriptors, blends RGB565/ARGB1555/ARGB4444/ARGB8888, and `s5l8702_frame_poll()` sends 320x240 frames through `frameout` | measured: `tools/test-classic-ui` captured the retail Language screen (320x240, 339 sampled / 406 exact colours) |
| Front end | `podium-emulator.c` reads the frame pipe, applies volume and backlight events to ALSA and sysfs, and plays the guest's PCM | implemented, not measured end to end |
| Rockbox USB | `05ac:1261`, 172 descriptor bytes, 11 of 11 host requests, 16 of 16 sectors | measured |
| Retail USB | 0 of 11 host requests; the guest never claims the OTG core | open |
| Classic performance | 96 MB DRAM is accepted and ends at 0x0E000000, 16 MB below `PV_BASE` 0x0F000000; Classic PV stubs exist in `pv.c` and are statically verified, but have never run | open |
| Frame evidence | `tools/frame-capture` reads the frame pipe, times each frame and rejects a blank image; its self-test and the production UI gate both pass in `tools/test-all` | measured |
| Gate semantics | The UI gate exits 1 and names the missing firmware image when the cache does not hold it; it never prints `SKIP`. A below-floor frame exits 1. | measured in both directions |

The production display path now composes a real Classic UI frame from the
shipped body. The gap this plan closed first is closed; the numbers are below.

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

**Done 2026-12-10.** The single command is:

```
tools/test-classic-ui
```

It needs one file that is not in git: the 95,735,808-byte firmware partition
image at `firmware/.cache/classic/qemu/Firmware-38.9.0.5`. When it is absent the
command exits 1 and prints that exact path and the `tools/fetch-classic-firmware`
commands (`--from` a preserved 2.0.5 IPSW, `--url` the release asset, or no
argument to verify a copy). It never prints `SKIP`.

The body is the tracked `firmware/guest/classic-2.0.5/reprise.bin`, so it is
not an input to obtain. The data volume is formatted fresh with `mkfs.fat` by
`tools/make-firmware-disk.py --minimal-data`, so the stock `classic-disk.img`
is not an input either. The language screen is drawn before any library lookup,
which is why a blank FAT32 volume is enough.

It compiles `firmware/runner/s5l8702.c` + `machine.c` and the rest of the
runner-y2 source list for the host, builds the firmware disk with
`tools/make-firmware-disk.py`, starts `tools/frame-capture read` on the
`frames.fifo` named by `RUNNER_TMP`, boots the tracked body headless, and stops
the first time the production machine presents. It exits non-zero on a capture
timeout, a frame below 64 colours, a missing input, or a runner that does not
stop cleanly. `firmware/poc/tests/test-classic-ui.sh` delegates to it, so
`tools/test-all` discovers and gates it.

Measured run, 2026-12-10:

- one 320x240 frame, sequence 1, **339 distinct sampled colours** (406 exact
  distinct RGB colours in the saved PPM), against the 64-colour UI floor;
- first present after **838,033,939 interpreted guest instructions** in the
  last run (834,191,412 in the previous; 843,154,804 in the saved evidence run
  with the stock data volume). The count varies by a few million with interrupt
  timing; the pixels do not. The last PPM md5
  `a2625ccfebbadcd2f792a9f84fffab3b` is identical to the saved evidence.
  Wall time is about 13 s for the full build-and-capture command;
- a backlight state event (`FRAMEOUT_EVENT_BACKLIGHT = 13`) precedes the frame;
- the frame is 320x240 and its exact pixels are stable across runs: the final
  PPM md5 matches the saved evidence;
- the frame is the Classic **Language / Welcome screen** (title `Language`,
  English row highlighted, `Welcome` / `Bienvenue` / `欢迎`), not a fill and not
  a host-drawn screen;
- after the present the guest idles at its WFI loop, which is why the gate stops
  at the first frame rather than at an instruction budget.

The gate passes under `tools/test-all --device off --build never --only
classic-ui` (14.2 s in the final run) next to `test-frame-capture` (1.6 s); both
are discovered from `firmware/poc/tests/`, and the summary is **2 passed,
0 failed, 0 skipped**.

Why this body paints and the earlier runs did not: the OS mounts resource volume
4 (`rsrc`) from the firmware partition before it builds the font registry. A disk
whose first MBR slot does not hold `Firmware-38.9.0.5` at the guest's 4096-byte
block 63 leaves that registry empty, and the font lookup then calls a null face
and reaches the guest's own panic at pc `0x0817B444`. With the firmware disk this
test builds, the guest reads the data volume, mounts `IPODRESOURC`, and paints;
the panic path is not entered. This is a disk handoff, not a firmware patch.

Evidence: `docs/evidence/classic-ui-host/frame-0001.png` (md5 in that folder's
README) and `frames.json` beside it.

Tasks:

1. Host build of `s5l8702.c` + `machine.c`: done. `cpu.c` keeps its ARM signal
   path under `__arm__` and adds an interpreter-only host `cpu_run` for x86;
   the machine and devices are the same objects in both builds.
2. The gate has no skip: the tracked body is used directly, the data volume is
   formatted at run time, and the one external input makes the gate exit 1 with
   the command that obtains it. Moving the firmware image aside fails both
   `tools/test-classic-ui` and `tools/test-all --only classic-ui`; restoring it
   captures the same frame.
3. The gate's first assertion is the frame: `frame-capture` fails before any
   stage check, and the only pass condition is a non-blank frame at the floor.

Risk closed: the host build needed no second machine and no player-only HAL
seam. `machine.c`'s ALSA/DRM code is linked but not reached in this path; the
frame goes through the production `frameout` pipe.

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

The earlier standalone model reached `find_image`, issued 3 panel commands and
never painted a frame; that model is deleted and its trace is not evidence for
the product. The production gate shows what the machine does instead.

**Done 2026-12-10.** The production path does paint. The first frame is the
Language / Welcome screen. The main menu still needs a key event (M3), and the
first-frame capture above is the M1 measurement. The test prints the colour count (339 sampled, 406 exact)
and the first 20 distinct colours; the arrival instruction is in the M0 result.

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

1. **A future boot-trace need tempts a new standalone model.** It must not:
   the production machine carries the instruction budget, trace and frame-out
   options, and there is only one model to keep correct.
2. **The retail app stage may wait on a device the model does not present.**
   The production machine has more devices than the deleted bring-up model;
   measure it before inventing a fix.
3. **CFW data abort at `0x0817b444` under `VPOD_ABORT=1`.** The CFW body treats
   a branch word (`0xea000002`) as a structure pointer. The source of that
   pointer is not identified; do not paper over it with a zero read. This is
   not the M0 boot: the production disk mounts the resource volume and does not
   take this path, so `VPOD_ABORT` is not enabled by the gate.
4. **The DISP layer register layout is inferred from the guest's writes.** It
   must be checked against real frames, not only against a self-test pattern.
5. **The Classic codec and DSP path is only partly modelled.** Audio may need
   a decode seam; the guest's own code must remain in control of playback.
6. **96 MB is the first-window ceiling.** 196 MB needs the add-region window.
7. **No player contact in this pass.** The player was unreachable; every claim
   here is host-side or static. Nothing was deployed or flashed.

## 7. Immediate next three changes

1. Extend the production gate from one frame to the M2 cadence measurement:
   ten seconds of guest UI, at least 24 fps, p95 gap at most 50 ms, no gap over
   100 ms.
2. Add a scripted key event and capture the main menu (M3), then send the
   guest's volume and brightness values to the front end and read them back.
3. Keep the no-skip rule: a missing input fails the gate with the command that
   obtains it, and a below-floor frame fails it. The frame reader and its
   self-test are `tools/frame-capture` and
   `firmware/poc/tests/test-frame-capture.sh`.
