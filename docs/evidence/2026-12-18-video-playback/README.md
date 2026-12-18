# Video playback, 48 kHz movie audio and 44.1 kHz music (2026-12-18)

## Result

All checks below were run live on the Y2 vPod with the RepriseOS Classic guest
(`/data/podium/guest/classic/reprise.bin`), `/Volumes/IPOD` connected to the Mac,
and the podium lock held for every guest stop/start.

- **DDBN.mp4 (Videos > Movies) played to the end twice** (30.528 s presentation,
  901 video frames):
  - every run switched the I2S/sink rate to **48000 Hz** at start and restored
    **44100 Hz** at end (`audio: output rate 48000 Hz (movie)`,
    `audio: output rate 44100 Hz`; `audio: sink pid ... at 48000 Hz` ->
    `... at 44100 Hz`);
  - **the DSP job count matched the audio exactly**: run 1 `dspjobs`
    1731 -> 3162 (**+1431**), run 2 3162 -> 4593 (**+1431**). 1431 is the
    presentation duration 30.528 s = 1431 AAC frames x 1024 samples @ 48 kHz
    (the MP4 holds 1433 raw packets; 2 are trimmed by the edit list). Pacing
    was real time: +~94 jobs per ~2 s status period (~48 kHz);
  - pause showed the **pause HUD** and froze video frame 420 and `dspjobs`
    at 2413 for 16 s of wall time; resume showed the **play HUD**, moved
    frames 420 -> 510 and `dspjobs` 2413 -> 2472;
  - wheel keys showed the **volume bar** (lowered and full captures) and the
    emulator logged the guest volume register changing
    `65535 -> 2408 -> 1806 -> 1704 cB` and back to `65535 cB` (runtime gain);
  - after `video: decoder ended after 901 frames` and `audio: output rate
    44100 Hz` the helper exited (`pgrep podium-video` empty) and the guest
    returned to the **Videos > Movies list** (both runs).
- **Music did not regress after the movie-rate override**: `Beat Keep Rockin_`
  (F27/LMRR.mp3) played on the restored 44.1 kHz path. Runner log
  `audio: guest now playing (first non-silent samples)` (line 4161), emulator
  sink `pid 11755 on default at 44100 Hz`, `aplay ... -r 44100 ...`, and
  `dspjobs` rose 76-77 per ~2 s status period (MP3 1152-sample frames:
  77 x 1152 / 2 s = 44.35 kHz). It was paused at `dspjobs=1731`; video played
  again afterwards (run 2 above).
- **Video synced through the supported Finder path appeared in the guest
  Videos UI and played**: a fresh H.264/AAC test clip
  (`sync-test-clip.mp4`, 257,211 B, 6.0 s, 320x240@30, 48 kHz stereo) was
  copied with Finder into `/Volumes/IPOD/TV Shows/` (SHA-256 matched on the
  volume), the volume ejected, and the guest's own **Folder Sync** (the
  `folder-sync` RepriseOS extension) added it to the signed iTunesDB and
  listed it under **Videos > TV Shows** as `sync-test-clip / 1 Episode`
  (`panel-synced-video-tv-shows.png`). It played (panels at 00:00:00.300 and
  00:00:02.600; 48 kHz sink, `dspjobs` +282, `decoder ended after 180 frames`)
  and returned to the episode list. The first decode attempts failed because
  the host read path fell back to the unmounted `/media/internal/music` rootfs
  dir; after remounting the read-only `/mnt/ipod` view the helper opened
  `/mnt/ipod/TV Shows/sync-test-clip.mp4`.
- **Final state**: `/Volumes/IPOD` mounted; the test clip, its AppleDouble, the
  `TV Shows` folder, `Import/ytest.bin` and the `Music/` copy are gone; the
  active `iTunesDB` is the guest's signed 0x75 database with the test track
  removed and re-signed (45,365 B, sha256 `c0c477db...`, 9 tracks = 4 existing
  + 4 Apple-synced + DDBN.mp4; libgpod parses 9 tracks/2 playlists; guest
  shows 1 movie and "No TV Shows"). Emulator, runner and `aplay` are running,
  the keep-awake override, `audio.tee`, `/tmp/vpod-video` and
  `/data/podium/LOCK` are gone; `/run/podium/usb-cable-sim` is absent (cable
  live) because a sim value of 0 takes the guest's USB down and unmounts
  `/Volumes/IPOD` (`usbd.log`: "the cable switch ...=0 keeps the guest's USB
  down").

## What was wrong and what changed

- **`dspjobs` lag (306 jobs at ~frame 345) was not an audio pacing bug.** The
  host was CPU-starved: `s5l8702_rgb565_to_plane` converted RGB565 to YUV with
  per-pixel 64-bit divisions and made `mach_housekeeping` burn ~1.5 s per 2 s
  wall, slowing guest time to ~55% of wall. `firmware/runner/video_yuv.h` now
  uses channel LUTs and a precomputed x map with identical output
  (`test-video-yuv.c`: `video yuv: ok`); the static armhf runner was rebuilt
  (`-O3 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard`, md5
  `30b9eef8c7874015fb8df88975b9af16`) and deployed. The movie path now runs at
  real time and drains all 1431 jobs with no stall.
- **Movie audio rate**: `podium-video` writes `audio_rate=` in its meta; the
  runner overrides I2S/DMA pacing, the FAAD rate and the emulator sink to
  48000 Hz while a movie is in the movie plane and restores 44100 Hz on stop
  (`s5l8702_set_movie_audio_rate`, `audio: output rate ... (movie)`).
- **`firmware/poc/iridium-library`**: stale-lock recovery (pid in
  `$LOCK/pid`; dead pid or pid-less lock older than 2 min is cleared), Import
  accepts `.mp4/.m4v/.mov`, and Import skips Finder `._*`/`.DS_Store`
  resource forks. Deployed md5 `e171d445b677b71cc62a4295114565a1`;
  `test-library-stamp.sh` (new tests 4 and 5) and `test-library-service.sh`
  pass in Debian bookworm arm64 Docker.
- **Root cause of "iTunesDB header not understood"**: the deployed
  `/usr/bin/podium-library` was a Dec 7 build **without** the native-DB guard
  that current source and `test-library-service.sh` already have. A library
  sync replaced Apple's signed `mhbd 0x75` database with the builder's bare
  `mhbd 0x0d` database, which the retail firmware reads but RepriseOS's
  `folder-sync` rejects. Rebuilt from current source and deployed (md5
  `3c6038ec8ee36bb7679cdf69aa34a8c4`; contains the guard).
- **Final iTunesDB**: the Apple 45,151 B backup was rotated out of
  `/data/podium/backup` by the library watcher (it backs up the unmounted
  `/media/internal/music` rootfs junk dir). The final database is therefore
  the guest's own Folder Sync signed 0x75 database with the sync-test track
  record removed from the track list and both playlist datasets (id 1502, one
  `mhit` + two `mhip`s; counts and section/header sizes updated) and re-signed
  with `firmware/poc/sign-db.py` (hash58, GUID `000A2700137F2820`, hash
  `48f41a2f...`). It parses under libgpod (version 117, 9 tracks, 2 playlists)
  and the guest accepted it (final panels).

## Limits / not verified

- Panel captures are `/dev/fb0` captures only; no camera or paired real iPod
  Classic was used. Audio output was **not recorded with a microphone**:
  audible output is evidenced by `audio: guest now playing (first non-silent
  samples)`, real-time DSP job counts, the 44.1/48 kHz sink and `aplay` rates.
- The synced test clip lands in **Videos > TV Shows**, not Movies: RepriseOS
  Folder Sync scans `/Music` for audio and `/TV Shows` for video and writes
  media type 64; the Movies list (media type 2) is driven by the database.
  The vPod `Import/` + `iridium-library` rebuild path writes the bare 0x0d
  database that RepriseOS rejects. Making `podium-library` write a signed
  modern database (or teaching the library service to add imported videos to
  a native signed database) is still open.
- Volume values are the emulator's guest-volume attenuation register (cB ->
  runtime gain); no acoustic level measurement was made.
- `/data/podium/backup` rotation and `iridium-library`'s watcher picking the
  unmounted rootfs `/media/internal/music` are pre-existing issues noticed
  during cleanup; they were not changed here.
- The final `iTunesDB` is not byte-identical to the Apple-written 45,151 B
  file (see above): all 9 original tracks remain, the guest accepts it.

## Files

| File | Shows |
| --- | --- |
| `panel-movies-list-before.png` | Videos > Movies list before the runs (DDBN.mp4 only) |
| `panel-movie-playing.png` | DDBN.mp4 playing (frame after 5 s) |
| `panel-movie-paused.png` | Pause HUD, frozen frame 420 |
| `panel-movie-resumed.png` | Play HUD after resume |
| `panel-movie-volume-lowered.png` | Wheel volume bar lowered (guest volume register changed) |
| `panel-movie-volume-restored.png` | Volume bar back at full after wheel-up |
| `panel-movie-end-movies-list.png` | Clean return to Videos > Movies after run 1 |
| `panel-movie-end-movies-list-2.png` | Clean return to Videos > Movies after run 2 |
| `panel-music-now-playing-1.png` | Music Now Playing after the movies (`Beat Keep Rockin_`, 1 of 8) |
| `panel-music-now-playing-2.png` | Music progress advancing (0:02 -> 0:06) |
| `panel-videos-submenu.png` | Videos submenu (Movies, Rentals, TV Shows, Music Videos, Video Playlists, Settings) |
| `panel-synced-video-tv-shows.png` | Finder-copied clip listed in Videos > TV Shows by Folder Sync |
| `panel-synced-video-playing-1.png` | Synced clip playing at 00:00:00.300 |
| `panel-synced-video-playing-2.png` | Synced clip playing at 00:00:02.600 |
| `panel-synced-video-end-list.png` | Clean return to the episode list after the 6 s clip |
| `panel-final-main-menu.png` | Final boot with the cleaned signed 9-track database |
| `panel-final-tv-shows-empty.png` | Final Videos > TV Shows: "No TV Shows" |
| `panel-final-movies-list.png` | Final Videos > Movies: DDBN only |
| `panel-final-usb-connected.png` | Final Connected screen with `/Volumes/IPOD` mounted |
| `movie-runner-excerpt.txt` | runner.log excerpts: clip start, DDBN starts/ends, pause/resume, helper exit, rate restore |
| `movie-dspjobs.txt` | `dspjobs` status lines: +1431 per DDBN run |
| `pause-resume.txt` | Frozen frame/jobs during pause, resume movement |
| `music-44100.txt` | Music play log lines, sink 44100 Hz, `dspjobs` increments, pause |
| `emulator-audio-lines.txt` | Emulator sink/volume log lines (48000/44100 switches, volume register changes) |
| `sync-path.txt` | Finder copy, SHA-256 match, Folder Sync database entry, clip play log |
| `final-state.txt` | Final mounts, processes, clean volume, lock/flags state |
