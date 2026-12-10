# iPod Classic compatibility layer: master plan

Status: 2026-12-10. This is the plan of record for the Classic 6G/7G
workstream. It names the work that is done, the one architectural defect that
must be removed before the rest can be trusted, and the order of the remaining
work. Every milestone has a check that produces a file or a measured number.
A stage name is not a check.

**M0 and M1 are closed on 2026-12-10.** `tools/test-classic-ui` builds the
production `s5l8702.c` + `machine.c` machine for the host, boots the shipped
`reprise.body` headless, and captures its first drawn screen from
`frames.fifo`. The measured result is in the M0 milestone below and the frame is
`docs/evidence/classic-ui-host/frame-0001.png`.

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
| `firmware/runner/s5l8702.c` | production machine, built into `runner-y2` and selected by `machine.c` | DISP 2D compositor, LCD/DMAC path, frame pipe, CS42L55 codec, PMU backlight, I2S/DMAC audio, USB | nothing for UI evidence since M0 added its host gate |

`tools/test-vpod-classic.sh` measures the first. The player runs the second.
The familiar result, "the app stage is reached and only 3 panel commands are
painted", is a fact about `classic.c`. It is not proof that the production
machine behaves the same way, and it cannot be used to judge the player.

This is the defect: the test gate and the product are different programs. Any
UI, cadence, volume or audio claim made through `classic.c` would be a claim
about a model the owner does not run. M0 closes the UI evidence gap with a host
gate on the production machine; `classic.c` is now a boot-trace tool only and is
not used for any frame in this plan.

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
| Production display | `s5l8702.c` `disp_compose()` reads five layer descriptors, blends RGB565/ARGB1555/ARGB4444/ARGB8888, and `s5l8702_frame_poll()` sends 320x240 frames through `frameout` | measured: `tools/test-classic-ui` captured the retail Language screen (320x240, 339 sampled / 406 exact colours) |
| Front end | `podium-emulator.c` reads the frame pipe, applies volume and backlight events to ALSA and sysfs, and plays the guest's PCM | implemented, not measured end to end |
| Rockbox USB | `05ac:1261`, 172 descriptor bytes, 11 of 11 host requests, 16 of 16 sectors | measured |
| Retail USB | 0 of 11 host requests; the guest never claims the OTG core | open |
| Classic performance | 96 MB DRAM is accepted and ends at 0x0E000000, 16 MB below `PV_BASE` 0x0F000000; Classic PV stubs exist in `pv.c` and are statically verified, but have never run | open |
| Frame evidence | `tools/frame-capture` reads the frame pipe, times each frame and rejects a blank image; its self-test and the production UI gate both pass in `tools/test-all` | measured |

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

It needs the shipped Classic artifacts the other Classic host tests use
(`firmware/.cache/classic/qemu/reprise.body`, `Firmware-38.9.0.5` and
`classic-disk.img`); without them it prints `SKIP` and exits 0, because those
files are not in the repository. With them, a missing frame is a failure.

It compiles `firmware/runner/s5l8702.c` + `machine.c` and the rest of the
runner-y2 source list for the host, builds the firmware disk with
`tools/make-firmware-disk.py`, starts `tools/frame-capture read` on the
`frames.fifo` named by `RUNNER_TMP`, boots `reprise.body` headless, and stops the
first time the production machine presents. It exits non-zero on a capture
timeout, a blank frame below 64 colours, or a runner that does not stop cleanly.
`firmware/poc/tests/test-classic-ui.sh` delegates to it, so `tools/test-all`
discovers and gates it.

Measured run, 2026-12-10:

- one 320x240 frame, sequence 1, **339 distinct sampled colours** (406 exact
distinct RGB colours in the saved PPM), against the 64-colour UI floor;
- first present after **about 843 M interpreted guest instructions** (843,154,804
  in the evidence run; 843,264,823 in the re-run), about 13 s wall time on the
  host for the full build-and-capture command;
- a backlight state event (`FRAMEOUT_EVENT_BACKLIGHT = 13`) precedes the frame;
- the frame is the Classic **Language / Welcome screen** (title `Language`,
  English row highlighted, `Welcome` / `Bienvenue` / `欢迎`), not a fill and not
  a host-drawn screen;
- after the present the guest idles at its WFI loop, which is why the gate stops
  at the first frame rather than at an instruction budget.

The gate passes under `tools/test-all --device off --build never --only
classic-ui` (13.8 s in the final run) next to `test-frame-capture` (1.6 s); both
are discovered from `firmware/poc/tests/`.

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
2. `tools/test-vpod-classic.sh` still boots the standalone `classic.c` as a
   boot-trace tool; it is no longer a UI evidence path. No UI claim uses it.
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

Current evidence to start from: the standalone model reaches `find_image` and
issues 3 panel commands; the production DISP path has never been measured with
the retail body. The first job is to see whether the production path already
paints and the harness was looking at the wrong machine.

**Done 2026-12-10.** The production path does paint, and the earlier harness was
looking at the wrong machine. The first frame is the Language / Welcome screen;
the main menu still needs a key event (M3), and the first-frame capture above is
the M1 measurement. The test prints the colour count (339 sampled, 406 exact)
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
