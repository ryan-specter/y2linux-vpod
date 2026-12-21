# Row: Music playback and audio during scrolling (low volume, mic) — PASS with a route fix

## Playback
- Music > Songs > All Songs > AHH YEA (Playboi Carti, 1 of 221) played: Now Playing 0:01 (`panel-plays-ahhyea.png`); progress and tracks advance by themselves to The Trauma Room (3 of 221), Fast Emotion (4 of 221) (`panel-play-state.png`, `panel-list-playing.png`, `panel-mainmenu-scroll-playing.png`).
- Runner log while playing: `dsp: AAC frame -> 1024 frames, 2 channel(s), 44100 Hz`; audio stream `audio 137016 KB (0 KB lost, gap 31 ms)`. Gap stayed 25–38 ms through menu scrolling.

## Why the first captures were silent (not a playback bug)
- The guest volume had persisted at 0/256 after the earlier volume-down test, so the guest booted muted: runner log `classic: output level 0/256 -> host 65535 cB`, `codec: volume 65535/65535 cB` (65535 = VOLUME_MUTE). One Volume Up key move to 10/256 (`host 2816 cB`) unmuted the guest and the PCM tee grew immediately.
- Volume then set to 80/256 (`host 1010 cB`, -10.1 dB) and finally left at 78/256 (`host 1032 cB`, -10.3 dB) with ALSA Master 222 (-16.5 dB): very low total output.

## Audio content proof (guest PCM tee)
- `AUDIO_TEE=/tmp/audio-tee.pcm` on the runner, restarted under lock; raw S16_LE stereo 44100 Hz from the guest, first non-silent chunk onward, capped at 8 MiB: copied as `audio-tee-music.pcm` (8,388,608 bytes = 47.55 s, 2,097,152 frames).
- Measured on the Mac: peak 10159 (-10.17 dBFS), RMS -23.53 dBFS, 100% non-zero samples. This is real music leaving the guest; the stream was not silent.

## Microphone at low volume
- `tools/audio-mic-check --host y2pod --seconds 8 --plain 15 --out docs/evidence/2026-12-21-buffy-night/audio-music-unmuted-15` while the song played at guest 80/256 + Master -16.5 dB: RMS -70.1 dBFS, peak -51.4 dBFS, room floor quiet, verdict `silence`; report in `audio-music-unmuted-15/report.txt`.
- Output pins at the time: Headphone Switch on, Speaker Switch off, Headphone Jack on. The Mac mic (screen locked) did not hear the output at this very low level; the PCM tee above proves the guest audio itself. Earlier captures while muted (`audio-music/`, `audio-music-speaker/`, `audio-music-30/`) are silence for the persisted-mute reason above.

## Audio during scrolling
- Main menu scrolled to Extras while music played (`panel-scroll-playing-clean.png`, playing ▶ icon visible): pre-scroll `audio 129432 KB (0 KB lost, gap 32 ms)`, during/after `129776 KB (0 lost, gap 32 ms)`, `130124 KB (0 lost, gap 35 ms)`, later `137016 KB (0 lost, gap 31 ms)`. No lost audio; gap under 40 ms. Menu/animations rendered while playing (`panel-list-awake.png`, `panel-music-back.png`).
- `menu`/wheel wake from a dark screen while playing opens Now Playing and wheel changes volume (seen in `panel-mainmenu-scroll-playing.png`, `panel-mainmenu-scrolled-playing.png`); this raised guest volume transiently and it was turned back down with Volume Down to 78/256.

## Bug fixed and deployed: Automatic route stayed stuck after removing the route file
- Cause: `audio_route_wanted()` only computed `force` inside `if (f)`, so an absent `/data/podium/audio-route` left `hal.force_route` at its last value and never set `hal.route_dirty`. Selecting Automatic after Speaker/Wired never returned to the jack default.
- Fix: `firmware/poc/podium-emulator.c` `audio_route_wanted()` now starts `force = 0` and compares `force != hal.force_route` after the optional file read, so an absent or cleared file resets to the jack and marks the pin switches dirty.
- Build/deploy: ARM build md5 `53fc4bf0a8c6d3a2a0607e80732479b4`; `/usr/bin/podium-emulator` updated (backup of `db4e9f15...` at `/data/podium/backup-20261221-buffy-catmull/podium-emulator.scalefix-db4e9f15`), `iridium-repair snapshot` rc=0, `S90conduit` restarted.
- Live proof on the Y2: `echo speaker > /data/podium/audio-route` -> log `audio: output speaker (chosen in Music plays on)`; `rm /data/podium/audio-route` -> log `audio: output headphones`; Headphone Switch on, Speaker Switch off at the end.
- Known limit (not fixed, hardware/kernel): while `Headphone Jack` reports on, `amixer cset numid=14 on` returns `Device or resource busy` and the emulator logs `amixer sset bluealsa Speaker Switch on failed` / `Speaker on failed` (log prefix mislabels card 0 as bluealsa). So "Music plays on: Speaker" cannot enable the speaker on this unit while the jack sense is on; the route selection itself now returns to headphones cleanly.
