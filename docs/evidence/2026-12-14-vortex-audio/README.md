# 2026-12-14: the Vortex game heard through the Mac microphone

## What was run

| Step | What happened |
|---|---|
| Device | Y2 at `root@192.168.1.248` (Wi-Fi SSH), guest RepriseOS 0.2.05 on the Classic machine, emulator `podium-emulator` + `runner-y2` |
| Game | Extras > Games > Vortex (`12345`, "Played Once"), started from the list with Center; title screen "PRESS CENTER BUTTON" (`vortex-title.png`) |
| Trigger | Center press/release through `/data/podium/run/keys.fifo` at t = 0 of the recording |
| Capture | `sh tools/audio-mic-check --seconds 20 --plain 40 --out docs/evidence/2026-12-14-vortex-audio` |
| Microphone | MacBook Air Microphone (`avfoundation` index 0), 48 kHz mono s16, 30 % input gain |
| Output | The guest audio went to the 3.5 mm jack with headphones plugged in (`audio: output headphones` in `emulator.log`); the headphones sit in earshot of the microphone |
| Level | The tool forced the guest volume to 40 % and re-applied it each second |

Files: `capture.wav` (20.0 s), `report.txt` (the tool's verdict), `envelope.txt`
(50 ms RMS and peak, every frame), `spectrogram.png` (log frequency),
`vortex-title.png` (the panel at the start).

## What the recording contains

| Measurement | Value |
|---|---|
| Overall level | RMS -43.4 dBFS, peak -17.3 dBFS |
| Clipping | 0 % of samples |
| Band 100-400 Hz | -48.7 dBFS |
| Band 4-10 kHz | -68.6 dBFS |
| Spectral flatness | 0.152 |
| Tool verdict | `stutter`, 28 dropouts, longest 273 ms |

The envelope (`envelope.txt`) shows the level moving in two parts:

- 0.0-6.0 s: a quiet tonal bed around -48 to -50 dBFS, with a tonal pair at
  **293 Hz and 589 Hz** (a 1:2 harmonic pair) at the start, and **624 Hz and
  1090 Hz** at 5.0 s. This is the game's own sound, heard through the
  headphones.
- 6.0-8.6 s: near the room floor (-55 to -62 dBFS), with gaps of 0.5, 1.3 and
  0.65 s below -55 dBFS. These are the gaps the tool calls dropouts.
- 9.0-19.5 s: louder, -37 to -45 dBFS, dominated by a **422 Hz** tone at 13.5 s
  (93.5 % of the energy in 400-1000 Hz) and **580 Hz / 504 Hz** at 16.0 s.
- One transient: at **15.94-15.95 s** the RMS jumps from -43 dB to -26.7 dB
  (+16 dB) with a peak of -17.3 dBFS and a decay of about 40 ms. It is the only
  event of that size in the whole 20 s, and the signal around it is still
  narrow-band (400-1000 Hz, 48 %; 1000-4000 Hz, 29 %; 4-10 kHz, 0.0 %).

## What this does and does not show about the "tazer" sound

- **It does show the microphone hears the game.** The tonal peaks at 293/589,
  624/1090, 422 and 580 Hz are the device's sound, not room noise.
- **It does not show a tazer-like crackle.** No 50 ms frame has a peak more
  than 18 dB above its own RMS while loud, and the 4-10 kHz band holds 0.3 %
  or less of the energy in every window. Tazer-like crackle is broadband
  impulsive energy; there is only one short burst (15.94 s, about 40 ms).
- **The "stutter" verdict is mostly the room floor.** The level is so low
  (-43 dBFS overall, -50 to -60 dBFS in the quiet part) that the gaps are the
  signal falling below the tool's -50 dB threshold, not proven silence from the
  device. The tool itself flags the room as too loud for a quiet check.
- **The capture ends with the guest leaving.** After the 20 s the panel showed
  the Iridium menu, not Vortex: the game exited during or just after the
  window. The louder section from 9 s on may be gameplay, but this was not
  confirmed on the panel inside the window.

## To make the next capture conclusive

1. Record 30 s and drive the game during the capture (start the capture in the
   background, then send Center and wheel/button presses), so the window is
   known to be gameplay.
2. Get the device louder relative to the room: the tool caps the guest volume
   at 40 %; a manual run at a higher level, or headphones closer to the
   microphone, raises the signal 10-20 dB above the floor.
3. Take a panel picture during the capture to mark the moments of gameplay.
4. Keep `envelope.txt`-style analysis and look for repeated bursts (tazer
   trains) rather than single gaps.

## Device state after the capture

At about 21:37 the Y2 rebooted. After the reboot `/media/sd/.vpod/iPod.img`
(the vPod drive) was missing and `podium-drive path` printed `no drive`, so the
emulator showed "Insert the microSD card" and the guest could not start. A
rebuild of that image (`iPod.img.part`, 419 MB and growing at 21:45) was in
progress from another process, so a second capture was not attempted.
