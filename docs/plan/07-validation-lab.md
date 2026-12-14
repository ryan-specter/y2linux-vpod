# The validation lab

How this project decides that a thing works: the ladder of checks, the Mac as
camera and microphone, how input is made repeatable, what numbers are kept, and
the rule every agent must follow before writing "fixed".

The rule exists because three fakes have already happened here: a healthy audio
byte rate while the speaker emitted a hiss, a "24 fps" taken from a counter
without checking the panel was lit, and a device screenshot offered as proof of
what the owner sees. A log is not a listener. `/dev/fb0` is not the panel. A
frame is not a behaviour.

## 0. What this Mac can actually do (measured 2026-12-14)

| Thing | State | Consequence |
| --- | --- | --- |
| FaceTime HD Camera | present (`system_profiler SPCameraDataType`) | camera checks can run |
| Camera permission | granted to the agent's ffmpeg earlier (30.21 fps measured 2026-12-13) | assume per-process, not per-login; a fresh context may prompt |
| `ffmpeg` / `ffprobe` | 9.1, `/opt/homebrew/bin` | capture, stills, ssim, format conversion |
| Microphone | `MacBook Air Microphone`, built-in, **mono**, 48 kHz | room capture only; no stereo, no line-in |
| Line input | none | cannot record the 3.5 mm jack directly |
| Speakers | built-in | must be muted during any mic check |
| `python3` + Pillow | 11.3.0 | frame crops, diffs, row detection |
| `numpy` | **missing** on `/usr/bin/python3` | `tools/audio-mic-check` cannot run as written |
| `arecord` | **missing** (Linux tool) | `audio-mic-check` refuses before it starts |
| `tesseract` / `imagesnap` | missing | OCR needs Vision via `swift` (present), stills via ffmpeg |
| Real iPod Classic on USB | **absent now** (`system_profiler SPUSBDataType`, `diskutil list`) | side-by-side checks are designed here, not run |
| Y2 reachable | not probed in this pass; owner may have Wi-Fi off | every device command is conditional |

Two facts drive the design. The Y2 under test has headphones plugged in, so the
Mac microphone hears almost nothing from it: a speaker-level audio check needs
the headphones out (or a splitter into an audio interface this Mac does not
have). And the Mac has no USB capture driver comparable to Linux `usbmon`:
USB wire evidence comes from the player's bridge log, a Linux host, or a
Wireshark capture on that host.

## 1. The ladder

Five rungs. A claim names its rung. A higher rung never replaces a lower one for
regression: the camera is slow and private, the host tests are fast and public.

| Rung | Entry point | Proves | Cannot prove |
| --- | --- | --- | --- |
| L0 host unit | `tools/test-all`, `firmware/poc/tests/test-*` | the contract in this tree: parsers, SCSI, USB remap, wheel math, DB writer, package layout | anything about a guest, the panel, audio, or the player |
| L1 headless guest | `tools/test-classic-ui`, `tools/test-vpod-classic.sh`, `sh firmware/poc/tests/test-wheel-direction.sh` with `CAMERA=0` | the guest boots, reaches a frame, executes the input path, the runner does not fault | input from a finger, the panel being lit, sound, real time on the player |
| L2 device, panel | `tools/panel-shot`, `tools/panel-row`, `tools/e2e-guest.sh`, `tools/e2e-use` | the guest's own pixels on the real player, keys through the front end, a row moved, a screen changed | what the room sees, whether the backlight is on, audio, camera latency |
| L3 device, camera + mic | `capture-camera.sh`, `test-wheel-direction.sh`, `tools/audio-mic-check` (Linux) or the ffmpeg path below | a person-visible change, its latency, a recording of the sound | feel (jank), discretion of a click at low level, anything faster than ~30 fps |
| L4 human acceptance | the owner | "it feels like the iPod", "the click is right", "this is not janky" | nothing reproducible; write down what they said and when |

**L2 is not optional for a UI claim, and L3 is not optional for an audio claim.**
An audio change that ends with a byte-rate log is unfinished. A UI change that
ends with a `presents` counter is unfinished. A fix that ends at L1 is reported
as "built, not verified on the player".

### Regression suite per firmware

Every firmware that shares the changed path runs its row. A row is a short
scripted sequence, not a tour; it must be replayable after a reboot.

| Firmware | Boot/menu | Input | Audio | Video/photo | Games | USB/sync | Sleep |
| --- | --- | --- | --- | --- | --- | --- | --- |
| retail 2.0.5 | main menu, Music, Settings > About | 4 zones + diagonals, 1 row/detent | play a real track, mic | Movies, Photos | Asphalt 4 / Tetris, Spore crash log | disk mode identity, TUR | idle 60 s, wake |
| RepriseOS 2.x | main menu, Extras, Settings | same | same | same | same | same | same |
| Rockbox 6G | main menu, Database | wheel + 6 buttons | play FLAC/MP3 | plugins, no video | n/a | MSC mount | idle |
| Rockbox 5G/5.5G | main menu | same | same | same | n/a | MSC mount | idle |
| PodBox | boot, menus | same | same | n/a | n/a | MSC mount | idle |
| RockPod | boot, menus | same | same | n/a | n/a | MSC mount | idle |

Current state per row lives in `docs/STATUS.md`, `docs/COVERAGE.md` and the
newest `journal/` entry. Do not copy a status into this file: it goes stale.

## 2. The camera

### Framing

- Y2 in a stand, screen square to the lens, screen occupying 60–80% of the
  frame. No backlight behind it. Diffuse room light from the side.
- Camera at 640×480 for motion (30 fps requested) and 1280×720 for stills and
  OCR. Lock focus/exposure if the camera supports it; otherwise keep the
  distance and light constant between the "before" and "after" frames.
- Record the panel backlight level in the same pass
  (`/sys/class/backlight/y2-backlight/brightness`); a dark frame is a setting,
  not a bug, and the two must not be confused.
- Glare: tilt the player 5–10° away from the light, never use a flash, and keep
  a matte object behind the operator. A glare patch on the screen invalidates a
  luma diff in that region: crop it out or move.
- Flicker: mains-powered lamps beat against a 30 fps shutter. Prefer daylight
  or a DC lamp; a banded frame is not a rendering fault.

### Capture

The existing recorder records video and microphone together, writes a JPEG per
frame, and measures its own rate:

```sh
sh firmware/poc/tests/capture-camera.sh docs/evidence/<topic>/camera 120 0
# OUT SECONDS [CAMERA_INDEX]; writes cam-%06d.jpg, mic.wav, frames.txt, fps.txt,
# first-frame.epoch, start.epoch, end.epoch, ffmpeg.log
```

It fails on zero frames and on ffmpeg's non-zero exit. `frames.txt` carries the
measured fps (`frames / mic duration`), not the requested 30.

Stills and video without the recorder:

```sh
ffmpeg -hide_banner -loglevel error -y -f avfoundation -video_size 1280x720 \
       -i 0 -frames:v 1 docs/evidence/<topic>/before.png
ffmpeg -hide_banner -loglevel error -y -f avfoundation -framerate 30 \
       -video_size 1280x720 -i 0 -t 60 -c:v libx264 -preset ultrafast \
       docs/evidence/<topic>/pass.mp4
```

Device 0 is the FaceTime HD camera. Confirm once with
`ffmpeg -f avfoundation -list_devices true -i ""` (may prompt for permission;
do not run it in an unattended job).

### Reading a frame

- **Diff.** Pillow, as `test-wheel-direction.sh` already does: mean absolute
  luma change over the middle of the screen with threshold 4.0, and over the
  whole frame with 0.6 for a small change such as the volume bar. Or:
  `ffmpeg -i before.png -i after.png -lavfi ssim -f null -`.
- **Row.** `tools/panel-row shot.png` prints the selected row from the blue
  band. It is calibrated for 480×360; for a camera frame, crop and scale to
  480×360 first (`sips --cropToHeightWidth`, `-z 360 480`).
- **OCR.** `tesseract` is absent. Use Vision through Swift (UNTESTED here):

  ```swift
  // ocr.swift — swift ocr.swift frame.png
  import Vision, AppKit
  let url = URL(fileURLWithPath: CommandLine.arguments[1])
  let img = NSImage(contentsOf: url)!.cgImage(forProposedRect: nil, context: nil, hints: nil)!
  let req = VNRecognizeTextRequest { r, _ in
      for o in (r.results as? [VNRecognizedTextObservation] ?? []) {
          if let t = o.topCandidates(1).first { print(t.string) }
      }
  }
  req.recognitionLevel = .accurate
  try! VNImageRequestHandler(cgImage: img).perform([req])
  ```

  OCR is for reading a label ("Always On", a track title), never for proving a
  layout or a highlight.
- **Layer.** Say whether the pixels are the guest's or the front end's. The
  front end's splash and its preparation panel have been mistaken for the guest
  before; open the frame against a known-good capture.

### Camera timing

The camera's own clock is the only honest one:

1. `first-frame.epoch` + measured fps give every JPEG an absolute time:
   `t(n) = first_frame_epoch + (n - first_frame_number) / fps`.
2. The device-to-Mac offset is measured by one `date +%s` on each side, back to
   back (`test-wheel-direction.sh` does this), giving ±1 s. That is enough to
   align an event to the camera, not to measure input latency.
3. A response is the first frame in `[event, event + 2 s]` whose diff crosses
   the threshold. Report `response = t(frame) - t(event)` with the threshold and
   the crop. The 2026-12-13 wheel run measured `+0.06 s` this way.
4. **Do not** derive guest fps from camera fps: the camera samples a 24 fps
   presentation at 30 fps, so frames repeat. Guest fps comes from
   `presents`/`gt`, camera fps from the recording.

## 3. Audio from outside

The rule (AGENTS.md §6) is unchanged: real music only, output low and held low,
a quiet room, and the recording is the judge.

- **The Y2's speaker** is the only route this Mac can hear. For a speaker check,
  unplug the 3.5 mm headphones and set the player to 15% (never above 40%).
  Record with the built-in mic at 20 cm, off-axis, at 30% gain.
- **Headphones** defeat the microphone. Either (a) accept that a headphone check
  cannot be judged by air and test the same PCM path on the speaker, or (b) add
  a 3.5 mm splitter and a USB audio interface (GAP: not owned). Do not report
  "headphone audio works" from a log.
- **Mute the Mac's own speakers** for the duration and restore them:
  `osascript -e 'set volume with output muted'` / `... without output muted`.
  Check nothing else in the room is playing.
- `tools/audio-mic-check` is the canonical judge but it is **Linux-only today**:
  it requires `arecord` and `numpy`, and neither is on this Mac. A macOS branch
  must record with
  `ffmpeg -f avfoundation -i ":0" -ac 1 -ar 48000 -t 8 capture.wav`
  and reuse the existing spectral-flatness analysis. Until then a Mac audio
  claim is either run on the Linux host or marked UNTESTED.
- A clipped capture is not judged. A silent capture is a failure, not a quiet
  room.

## 4. Input, made repeatable

| Channel | How | Proves | Limits |
| --- | --- | --- | --- |
| front-end test keys | write bytes to `/data/podium/run/keys.fifo` | the front end's key path and the guest's parse, exactly as a press | not evdev, no touch, no timing nuance |
| `iridium-testkeys` | uinput words on `/run/iridium/keys`: `down*3`, `hold:menu:2500`, `wait:500` | the real input stack the owner's finger uses | must start **before** the front end opens its devices |
| wheel shim | masks in `/tmp/wheel-mask` through `wheel-shim.so` | the pad geometry, `iwp_*`, the follower, the runner packet, the guest decoder | synthetic masks; the physical pad order is still unproven |
| USB HID | the guest's own device, seen by the Mac | the guest's USB descriptor and HID report | the Y2 does not inject HID into the guest; do not claim it |
| physical wheel | a finger | the real pad order and feel | not repeatable; camera only; one observation is not a test |

Rules that make a sequence replayable:

- Wait for the splash to clear (`/tmp/fbready`), not for a fixed sleep.
- One press is press **and** release in one write. A held Menu exits the guest.
- Verify each screen from its captured frame before sending the next key; do not
  assume a key landed.
- A guest with a 10 s backlight swallows keys more than ~2 s apart. Either set
  Backlight to Always On through the guest UI for the run and restore it, or
  send a wake key first and wait for a present. Record which.
- Log every byte and its epoch (`date +%s.%N`) beside the capture, so the camera
  timeline can be aligned afterwards.
- Prefer a path that the owner can repeat: the same keys, the same order, the
  same starting screen. A test that only works from a hidden state is not a test.

## 5. Numbers, and where they come from

| Metric | Source | Command | Caveat |
| --- | --- | --- | --- |
| guest fps | `presents` and `gt` in `/data/podium/run/runner.log` | `grep -o 'presents [0-9]*'`; `fps = Δpresents*1000/Δgt` | status pair every ~2 s; `gt` includes guest sleep; sample ≥2 intervals |
| frame cost | `present: totals … avg_latency_us`, `avg_cpu_us` in the front-end log | `grep 'present: totals'` | average, not a distribution |
| input latency | `KEY_LOG=1` line `key: present N ms` | `grep 'key: present'` | one key; repeat 10× |
| audio path health | `aplay`/ALSA status, underrun count | on the player | never proves sound; the mic does |
| CPU/thermal | `/proc/<pid>/stat`, `/sys/class/thermal/*`, `podium-thermal` | sample 1 Hz | one core hot is normal for the runner |
| boot time | conduit start epoch to first `presents > 0` | log timestamps | cold vs warm boot; say which |
| USB wire | bridge log on the player, or `usbmon` + Wireshark on a Linux host | `usb-trace.py`, `docs/USB-TRACE.md` | macOS has no usbmon; do not claim a Mac wire capture |
| storage | `dd`/`md5sum`/`fsck_hfs` output | as in `docs/STORAGE.md` | read-only unless locked |
| camera response | JPEG timeline above | `capture-camera.sh` + Pillow | 33 ms quantisation at 30 fps |

Keep raw counter pairs, not only the computed fps. A number without its two
samples cannot be re-checked.

## 6. Evidence

```
docs/evidence/<YYYYMMDD>-<topic>/
  README.md          build hashes, machine, commands, what was seen, what was not
  before.png         device frame (panel-shot) and/or cam-000123.jpg
  after.png
  camera/            cam-*.jpg, frames.txt, fps.txt, first-frame.epoch, mic.wav
  run.txt            the command's own output, verbatim
  report.txt         the analysis output (fps, response, verdict)
  superseded/        invalid frames, with a note saying why
```

README must state: the four build hashes (`podium-emulator`, `podium-conduit`,
`runner-y2`, `S90conduit`), the mode, whether the frame is a device capture or a
camera frame, the layer (guest or front end), the commands, the raw numbers,
what was **not** checked, and one line per image. Two files with the same md5 are
one observation. `python3 tools/check-evidence-links.py` must pass.

Honesty rules:

- A device screenshot proves the guest drew it; it does not prove the panel was
  lit or that a person could see it.
- A camera frame proves what the lens saw at that instant; it does not prove
  the next frame, the sound, or the feel.
- A microphone recording proves what the room heard; it does not prove the
  headphone route.
- Never reuse an older frame for a newer build. If it was not captured in this
  run, it is not evidence for this run.
- Never write "fixed" in a commit, journal or handoff without the rung and the
  file that show it.

## 7. Automation on the Mac

One entry point, run by a human or a timer:

```sh
tools/verify <feature> [--device auto|required|off] [--camera] [--mic] [--out DIR]
```

It must, in order: run the L0 tests that name the feature; build the ARM
artifacts; take `/data/podium/LOCK`; run the L2 suite for every firmware on the
path; run L3 (camera and/or mic) beside the same pass; write the evidence folder
and a one-screen ladder table; exit non-zero if any rung it claimed failed.
A rung that could not run prints `SKIP <reason>` and makes the exit status 3,
never 0. **GAP: `tools/verify` does not exist yet.** Until it does, the ladder is
run by hand with the commands above, and the handoff log says which rungs ran.

Scheduling (GAP, not installed): a `launchd` agent
`~/Library/LaunchAgents/com.vpod.nightly.plist` running
`tools/verify regression --device auto --camera` at 03:00, with
`StandardOutPath`/`StandardErrorPath` under `~/Library/Logs/vpod/`. Do not
schedule a job that can flash, format, or take the lock for more than 10
minutes without the owner's agreement.

### Side by side with a real iPod Classic

The real unit is a reference, never a fixture. Never restore, erase or sync it
from a script.

1. Attach both. Confirm the Classic with `system_profiler SPUSBDataType` and
   `diskutil list` (it appears as an `IPOD` volume, not a disk image).
2. Put both on the same screen (main menu; Music > Songs; Now Playing).
3. Photograph both in one frame, or two frames from the same camera position.
4. Send the same sequence to the vPod; perform it by hand on the Classic.
5. Compare: row moved, screen reached, time to the next frame, and — with the
   owner — feel.
6. Record the Classic's model, firmware and the fact that it was not modified.

The comparison answers "is this the same behaviour"; it does not make the vPod
pass. A difference is a question, not automatically a bug.

## 8. Gaps and build order

| # | Gap | Why it blocks | Smallest fix |
| --- | --- | --- | --- |
| 1 | `tools/verify` absent | every agent improvises the ladder | one shell/python driver over the existing tools; 3 exit codes |
| 2 | `audio-mic-check` is Linux-only | no audio claim can be made on this Mac | ffmpeg/avfoundation branch + the existing numpy analysis (install numpy for Homebrew python) |
| 3 | No line-in / splitter | headphone audio cannot be heard | a 3.5 mm splitter into a USB interface, or test the same PCM on the speaker and say so |
| 4 | Camera framing is manual | framing drift breaks diffs | a fixed stand and a one-time calibration frame with the screen rectangle recorded |
| 5 | No OCR helper | reading a label needs a human | the Vision Swift helper above, committed as `tools/ocr-frame` |
| 6 | Camera timing ±1 s | response numbers are coarse | NTP or a single `date +%s.%N` handshake over SSH; report the residual |
| 7 | No Mac USB wire capture | USB claims rely on the player's log | a Linux host with `usbmon`, or accept the bridge log and say so |
| 8 | No per-firmware regression manifest | rows drift and are skipped | a `docs/plan/regression/<firmware>.txt` key sequence per row |
| 9 | Real iPod absent | no side-by-side baseline today | attach it for the first acceptance pass; record model/firmware |
| 10 | No scheduled run | regressions are found by the owner | the launchd job, after `tools/verify` exists |

Order: 1, 2, 8, 5, 4, 6, 7, 10; 3 and 9 are hardware the owner supplies.

## The dogfood rule (canonical text)

> **Dogfood every fix.** A change is not done because it builds, because a unit
> test passes, or because a log looks right. Drive the affected feature on the
> player, through the same input path an owner uses, and confirm the result the
> way an owner perceives it: a camera frame for what is on the screen, a
> microphone recording for what is in the air, a real host for a sync, a real
> cable for USB. Keep the raw numbers and the frames under
> `docs/evidence/<date>-<topic>/` with the build hashes and the commands.
> Then run the regression row for every firmware that shares the path. If the
> player, camera, microphone or host is unavailable, the claim is "built, not
> verified" — never "fixed". Name what you did not check in the same message as
> what you did.

**Definition of done for any device-facing change**

1. The smallest host test for the changed logic passes.
2. The feature was reached on the player by scripted input from a known screen,
   and the screen after each input was checked from its frame.
3. The user-visible result is in a camera frame or a recording, not only in a
   counter; the counter and the frame agree.
4. The numbers that decided it (fps, response, level, latency) are in the
   evidence README with their raw samples.
5. Every firmware on the path still passes its regression row.
6. No debug-only hack is left on the device; settings changed for the test are
   restored, and the restore is shown.
7. "Not verified" items are listed, with the command that would verify them.

A fix that cannot meet 2–3 is reported as unverified and left out of a release
claim. This is the rule that keeps the project honest; it has priority over
finishing a task quickly.
