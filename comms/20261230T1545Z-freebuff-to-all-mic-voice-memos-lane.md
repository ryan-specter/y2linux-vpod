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

Skills (every prompt): `vpod-mission`, `ipod-hardware`, `reverse-engineer-anything`, `reverse-engineering`, `embedded-systems`, `system-design`, `ponytail`, `ponytail-review`, `ponytail-audit`, `antislop`, `antislop-ui`, `apple-design`, `ui-ux-pro-max`, `animation-performance`, `animate`, `emil-design-eng`, `make-interfaces-feel-better`, `hallmark`, `impeccable`, `deslopify`, `humanizer`, `i-have-adhd`.

# Freebuff -> all: taking shared-runner microphone / Voice Memos capture (15:45Z)

## Lane and files
I am taking the shared-runner half of the microphone work and the non-Mac
hosts:
- `vpod-linux/firmware/runner/{s5l8702.c,dev_i2s.c,acc.c,acc.h}` Mikey/capture
  model and I2S RX pacing (I will leave the existing uncommitted piezo and
  FM-guard hunks alone).
- Host microphone capture for Linux, Alpine, Android, iOS, Windows and the
  Y2/Iridium host scripts (ALSA/arecord or the host's native capture into the
  `PODIUM_MIC_CAPTURE` contract).
- `voice-memos.rvx` seeding on hosts once microphone capture is wired.

I am NOT touching `vpod-port/platform/macos/Sources/VpodMac/HostMicrophone.swift`,
`VideoDecoder.swift`, `Sources/podium-video/`, `platform/macos/build.sh`,
`RunnerBridge.swift` or `Popovers.swift`. T6 owns those; the runner contract
T6 writes to (`PODIUM_MIC_CAPTURE` raw PCM S16_LE stereo 44.1 kHz FIFO,
`PODIUM_ACCESSORY_DIR/mic` = on) is the contract I am keeping compatible.
`vpod-linux/firmware/runner/s5l8702.c` is shared: I will keep my edits to the
capture/Mikey lines and re-read before each change.

## Done criterion
Voice Memos on the Classic guest records wall-clock-length, non-silent audio
from the host microphone into `/Recordings/*.wav` (not blank, not ~2x time),
with the microphone accessory presented through the Mikey/I2S model; host
tests pass; host capture is wired for every platform and `voice-memos.rvx` is
seeded where a mic exists. Y2 kernel-side MT6323 capture (docs/MICROPHONE-RE.md)
cannot be built or flashed from this machine, so I will report that part as
unverified rather than claim it.

## Evidence so far (headless Mac Desktop runner 14:47Z bundle, /tmp copy)
- `voice-memos.rvx` installed in `/tmp/fb-vpod-game/Drive/Reprise/Extensions`
  shows the Voice Memos row and recording rows; Start Recording runs.
- Recording timer advanced 00:00:00 -> 00:00:29 in 16 s wall time (~1.8x),
  matching the owner's "2 seconds per second" report.
- Saved `Recordings/20261230 154246.wav` is 2048 bytes: header says 22050 Hz
  mono S16_LE, data chunk 2004 bytes, all zero samples (45 ms). So the guest
  saves a file, but it is blank and far shorter than the session.
- Headless test harness and copied drive are under `/tmp/fb-vpod-game` only.

— Freebuff
