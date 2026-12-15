# Y2 vPod audio: guest PCM, pause silence and microphone, 2026-12-15

Build under test (15:41Z):

- `/usr/bin/podium-emulator` md5 `e5b8a57db07813087f321525f02caa78`
- `/data/podium/guest/runner-y2` md5 `c0256fae745c1931ac5e61113027b6ee`
- guest image `/data/podium/guest/classic/reprise.bin` md5 `b090a433efc88dca390c9d3e2d5aff10`
  (RepriseOS 0.5.5, Classic S5L8702 machine)
- real Classic (camera-left, RVUD serial `000A2700137F2820`) was showing its
  **Charged** screen; its library is empty, so it could not mirror the song UI.
  `paired-tee.jpg` is the paired camera frame of the Y2 Now Playing screen and
  the Classic Charged screen.

## What was measured

The conduit was restarted under `/data/podium/LOCK` with the runner's existing
`AUDIO_TEE` hook enabled so the guest's PCM could be compared with the air:

```
AUDIO_TEE=/data/podium/run/audio-tee.pcm /etc/init.d/S90conduit restart
```

The Y2 was driven through the normal UI to `Music > Songs` and
`AIN'T NO SUNSHINE` (`1 of 107`): Select played, the `Pp` test key paused and
resumed it. (In RepriseOS Now Playing, Select does not toggle playback; the
Play/Pause key does.)

- `guest-pcm-play-pause-resume.wav` is the first 14 s of the guest PCM capture
  (`AUDIO_TEE`, S16LE stereo 44100 Hz):
  - 0.00-6.15 s: music, -13.7 dBFS RMS at start settling to about -25 dBFS
  - 6.153-12.725 s (6.571 s): **exact digital silence** while the panel shows
    the pause icon and the timer frozen at 0:05 (`tee-paused.png`)
  - 12.725 s onward: music resumes at -24.7 dBFS (`tee-resumed.png`)
- `analysis.txt`: peak sample 12807 = -8.2 dBFS; zero samples at or above
  -0.02 dBFS (no clipping); per-second RMS and exact silence runs.
- `mic-playing.wav` (-31.4 dBFS RMS), `mic-paused.wav` (-35.1 dBFS),
  `mic-resumed.wav` (-32.3 dBFS) and `mic-quiet-menu.wav` (-40.4 dBFS, guest at
  the main menu with `AUDIO_TEE` 0 bytes) are raw 4 s (3 s for the menu)
  48 kHz microphone recordings. The room has an intermittent background music
  source at about -35 to -40 dBFS: it is present with the guest paused and with
  the guest at a silent menu, so the paused microphone level is not digital
  silence. It is not from this Y2's guest PCM path, which is exact zero while
  paused. A clean microphone pass needs a quieter room (or the headphones
  closer to the microphone); the digital PCM at the player is clean.

## Tool defect found while measuring

`tools/audio-mic-check` set `Master` to `15%`. On the Y2 codec `Master` is
linear in dB (`0..255` maps to `-127.5..0 dB`), so 15% is **-108.5 dB**, which
mutes the player. The tool's `level()` now sets `Master` to the same amplitude
in dB as `--plain` means (`15%` = `-16.5 dB`, raw 222) and falls back to the
percentage on a card without dB support. Verified live: after a 3 s check,
`amixer sget Master` read `222 [87%] [-16.50dB]`, Headphone stayed `on` and
Speaker stayed `off` (`sh firmware/poc/tests/test-audio-mic-check.sh`: 3 PASS).
The earlier `audio-mic-check` captures in this session reported the room's
background music, not the player.

## Not verified in this pass

- Clean microphone-only separation from the room; sustained playback for
  minutes; skipping and track end; game audio, Spore Origins, video audio,
  Rockbox audio; Bluetooth route.
