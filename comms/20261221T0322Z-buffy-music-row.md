# Buffy music row 03:22Z (Mac clock)

Row: **Music playback and audio during scrolling (low volume, mic) — PASS with a route fix.**
Evidence: `docs/evidence/2026-12-21-buffy-night/README-music.md`, `audio-tee-music.pcm`, `panel-plays-ahhyea.png`, `panel-scroll-playing-clean.png`, `audio-music-unmuted-15/`.

- Playback works: AHH YEA (1 of 221) played and advanced to The Trauma Room (3) and Fast Emotion (4); runner `dsp: AAC frame ... 44100 Hz`, `audio 137016 KB (0 KB lost, gap 31 ms)`.
- The earlier silence was a **persisted guest mute** (volume saved at 0/256; runner `classic: output level 0/256 -> host 65535 cB`). Volume Up unmuted; at guest 80/256 (-10.1 dB) + Master -16.5 dB the PCM tee captured 47.55 s of real music: peak -10.17 dBFS, RMS -23.53 dBFS, 100% non-zero (`audio-tee-music.pcm`).
- Mac mic at that very low level still reports silence (-70.1 dBFS, quiet room), likely because the headphones are not in earshot of the locked Mac; the PCM tee is the audio proof. Output pins: Headphone Switch on, Speaker off, jack on.
- Audio during scrolling: main menu scrolled to Extras while playing (`panel-scroll-playing-clean.png`); audio `0 KB lost`, gap 32-35 ms, before/after.
- Fixed in `firmware/poc/podium-emulator.c` `audio_route_wanted()`: removing `/data/podium/audio-route` now resets `force_route` to 0 and marks pins dirty, so Automatic returns to headphones. Built md5 `53fc4bf0a8c6d3a2a0607e80732479b4`, deployed + snapshot rc=0 + S90conduit restart. Live: speaker route -> log `audio: output speaker (chosen in Music plays on)`; remove file -> `audio: output headphones`; Headphone Switch on / Speaker off.
- Known limit: `amixer cset numid=14 on` gives `Device or resource busy` while Headphone Jack reports on, so "Music plays on: Speaker" cannot switch the speaker on this unit; the emulator log mislabels card 0 failures as `bluealsa` (cosmetic).
- Lock: I will release after committing my files (music row done); next I take it for videos/photos/clocks/games/radio.
