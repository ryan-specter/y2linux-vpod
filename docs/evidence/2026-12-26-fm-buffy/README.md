# Y2 FM hardware probe — 26 Dec 2026 (freebuff fm-hw-probe)

Evidence that the Y2's MT6627 FM tuner and its capture PCM work, taken over
Wi-Fi SSH (`root@192.168.1.214`) with the 3.5 mm headphone cable plugged in as
the antenna. No flash, no partition write, no key press on the device.

## Files

| File | What it is |
| --- | --- |
| `fm-102400-capture.wav` | 4 s `arecord -D plughw:0,2 -f S16_LE -r 44100 -c 2`, tuner powered **off**: silent (mean −91 dB) |
| `fm-102400-powered.wav` | Same capture, tuner `power=1`, `frequency=102400`: real station audio (mean −13.0 dB, max −2.7 dB) |
| `y2-fm-probe.txt` | Probe outputs: sysfs state, signal, jack inputs, tuner power-off, LOCK release |
| `y2-panel.png` | Panel capture of the Y2 while the probe ran (RepriseOS main menu) |
| `y2-camera.jpg` | Mac camera frame of the Y2 during the probe (headphones are out of frame below) |
| `y2-panel-before.png` | Earlier panel capture before the probe |

## Measured

- Tuner sysfs: `/sys/devices/platform/18070000.connectivity/fm/{power,frequency,signal,state,scan,seek}`.
- `power=1`, `frequency=102400` → `signal`: `rssi_dbm=-27 stereo=1` (later −33);
  `state`: `powered=1 lost=0 khz=102400 chip=6627 rom=0 patch=0000 progress=100 error=0`.
- Capture PCM: ALSA card 0 device 2 `Y2 FM Capture` (`plughw:0,2`), 44.1 kHz stereo s16.
  With the tuner off the same capture is silent; powered on it carries the
  station (files above).
- The playback side is single-open on the Y2: a second `aplay` fails with
  "Device or resource busy" while the guest's sink holds `default`.

## Jack detection on this rootfs

- `/sys/class/switch/h2w/state` does **not** exist on the live Y2. The kernel
  exposes the jack as an input device: `Y2Audio Headphone` (`event5`,
  `SW=c4`, so `SW_HEADPHONE_INSERT` bit 2 is supported).
- `/run/podium/headphones` was **missing** during the probe because the running
  emulator on the device predates `headphones_publish()`. The new emulator reads
  the switch at start-up and on `EV_SW`, and publishes the file.
- `amixer -c 0 cget name="Headphone Switch"` = `on` with the cable plugged in.
- `podium-radio-ctl`'s `fm_jack()` therefore needs the emulator's
  `/run/podium/headphones` file (or `PODIUM_DOCK_JACK`) on the Y2; the sysfs
  switch path is inert there.

## Cleanup

- FM tuner power set back to `0` (`fm_power_after=0`).
- LOCK `freebuff fm-hw-probe 1798310643` removed at 18:56Z; `/data/podium/mode`
  left `reprise` and the running guest untouched.

## Not checked

- Native radio screen: the runner on the device (peer build `b3fc1950`) still
  showed no Radio row because the emulated accessory handshake was not
  acknowledged (see `docs/evidence/2026-12-26-fm-radio/runner-uart-trace.log`).
- Iridium FM player page (`podium-radio --fm`) was not run on the Y2 here; its
  source in the tree is the peer agent's implementation and the host test
  could not build on macOS (`linux/fb.h` missing; use the container).
