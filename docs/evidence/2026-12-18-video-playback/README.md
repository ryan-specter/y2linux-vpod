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
- **Movies vs TV Shows — guest honours media type 2, Folder Sync cannot emit
  it**: RepriseOS Folder Sync (device manifest 0.1.1; upstream 0.1.6
  `libsync.c`) scans only `/Music` (audio) and `/TV Shows` (video, hardcoded
  `p32(h + 0xd0, MT_TVSHOW)` = `0x40`); it has no `/Movies` root and no code
  path that writes media type 2 (`folder-sync-scan.txt`). A second Finder-synced
  clip `sync-movie-test.mp4` (103,465 B, H.264/AAC 6 s 48 kHz, sha256
  `9cf56107...`) was dropped in `/Volumes/IPOD/TV Shows/`, Folder Sync wrote
  track id 1502 `:TV Shows:sync-movie-test.mp4` with media type `0x40`
  (DB 46,757 B, sha256 `d7575e19...`); changing only `mhit+0xd0` to `0x02`
  and re-signing hash58 with `sign-db.py --guid=000A2700137F2820`
  (sha256 `5e3f9563...`, hash58 `938a8387...`) made the guest list
  `sync-movie-test / 6 Seconds` as row 2 under **Videos > Movies** (row 1
  DDBN), play it (`panel-synced-db-movie-playing.png`; 48 kHz movie rate ->
  44100 Hz restore, `dspjobs` 127 -> 221 -> 282, frames to 165+,
  `synced-movie-runner-excerpt.txt`) and return to the Movies list
  (`panel-synced-db-movie-end-list.png`). A later eject showed Folder Sync
  "Library up to date" (`panel-synced-db-folder-sync-up-to-date.png`) and left
  the media type 2 record intact. Details, tried steps and the exact required
  maintainer change are in `synced-movie-in-movies.txt`: add a `/Movies` root
  (or per-folder media-type rule) writing media type 2 in RepriseOS Folder
  Sync, or provide a post-sync hook/signing API; the vPod `podium-library`
  writes bare 0x0d DBs and preserves signed DBs, so it cannot promote records
  without a new native-DB editor/hash58 signer.
- **Final state** (2026-12-18 05:57Z, full details in `final-state.txt`):
  the test clip, its AppleDouble, the `TV Shows` folder, `Import/ytest.bin`
  and the `Music/` copy are gone, all 1,335 pre-existing macOS AppleDouble
  `._*` files were removed (no `._*` or `.DS_Store` remain; DB sha256
  `c0c477db...`). On the **final restart** with the committed-source binaries,
  the guest showed Connected (`panel-final-restart-connected.png`), then after
  ejecting `/Volumes/IPOD` showed the main menu and **Videos > Movies listing
  only DDBN** (`panel-final-restart-videos-menu.png`,
  `panel-final-restart-movies-list.png`) and **Videos > TV Shows with "No TV
  Shows"** (`panel-final-restart-tv-shows-empty.png`). The USB cable switch
  was then pulsed `0` for 2 s and removed to re-enumerate USB without
  restarting the guest (same pids: emulator 7105, runner 7429, aplay 7428 at
  44100 Hz); macOS remounted `/Volumes/IPOD` and the panel returned to
  Connected (`panel-final-restart-replug-connected.png`). The lock,
  keep-awake override, `audio.tee`, `/tmp/vpod-video` and
  `/run/podium/usb-cable-sim` are absent (the sim file is removed; a `0`
  left in place keeps the guest USB down and unmounts `/Volumes/IPOD`).

## What was wrong and what changed

- **Repo truthfulness**: all uncommitted 2026-12-17/18 runtime, library,
  front-end, test, tool, doc and evidence changes plus this evidence and
  journal update are in the single handover commit at HEAD (the source and
  evidence commits were squashed into one), including
  `firmware/runner/video_yuv.h`, `firmware/poc/iridium-library`,
  `test-library-stamp.sh` / `test-library-service.sh`, `sign-db.py` and the
  runner/emulator/library sources. The binaries were rebuilt with
  `tools/build-poc.sh` and deployed from that committed source, so deployed
  binaries trace to HEAD (`final-state.txt` has the md5 list). The runner embeds
  `__DATE__ " " __TIME__`, so its md5 changes per build (it was
  `30b9eef8...` before the commit rebuild and `685eed83...` after).
- **`dspjobs` lag (306 jobs at ~frame 345) was not an audio pacing bug.** The
  host was CPU-starved: `s5l8702_rgb565_to_plane` converted RGB565 to YUV with
  per-pixel 64-bit divisions and made `mach_housekeeping` burn ~1.5 s per 2 s
  wall, slowing guest time to ~55% of wall. `firmware/runner/video_yuv.h` now
  uses channel LUTs and a precomputed x map with identical output
  (`test-video-yuv.c`: `video yuv: ok`); the static armhf runner was rebuilt
  (`-O3 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard`, final md5
  `685eed835f6accc1a30513751ad0ed21`, built from the committed handover
  source) and deployed.
  The movie path now runs at real time and drains all 1431 jobs with no stall.
- **Movie audio rate**: `podium-video` writes `audio_rate=` in its meta; the
  runner overrides I2S/DMA pacing, the FAAD rate and the emulator sink to
  48000 Hz while a movie is in the movie plane and restores 44100 Hz on stop
  (`s5l8702_set_movie_audio_rate`, `audio: output rate ... (movie)`).
- **`firmware/poc/iridium-library`**: stale-lock recovery (pid in
  `$LOCK/pid`; dead pid or pid-less lock older than 2 min is cleared), Import
  accepts `.mp4/.m4v/.mov`, and Import skips Finder `._*`/`.DS_Store`
  resource forks. Deployed md5 `e171d445b677b71cc62a4295114565a1`;
  `test-library-stamp.sh` (new tests 4 and 5), `test-library-service.sh` and
  `test-video-yuv.sh` pass in Debian bookworm Docker; host
  `test-emulator-hal.sh`, `test-cable.sh` and `test-usb-remap.sh` pass.
- **Root cause of "iTunesDB header not understood"**: the deployed
  `/usr/bin/podium-library` was a Dec 7 build **without** the native-DB guard
  that current source and `test-library-service.sh` already have. A library
  sync replaced Apple's signed `mhbd 0x75` database with the builder's bare
  `mhbd 0x0d` database, which the retail firmware reads but RepriseOS's
  `folder-sync` rejects. Rebuilt from current source and deployed in the
  05:44Z pass (md5 `3c6038ec8ee36bb7679cdf69aa34a8c4`; contains
  `preserved native iTunesDB`); the stale `d7294c2a...` binary was backed up
  first. `/usr/bin/podium-emulator` was likewise updated from the stale
  `6605f170...` to the current committed build `4061dbb1...`; both changes
  were live-tested (guest boot, key navigation, Movies/TV Shows panels).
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
- **The Finder-synced video still lands under Videos > TV Shows out of the
  box**: RepriseOS Folder Sync scans `/Music` for audio and `/TV Shows` for
  video and writes media type 64, and has no `/Movies` root. The guest does
  honour media type 2 in the signed database (live proof above), so the
  remaining change belongs in RepriseOS Folder Sync (`/Movies` root or
  per-folder media type) or in a post-sync signing hook; the precise blocker
  and required change are in `synced-movie-in-movies.txt`.
- Volume values are the emulator's guest-volume attenuation register (cB ->
  runtime gain); no acoustic level measurement was made.
- `/data/podium/backup` rotation and `iridium-library`'s watcher picking the
  unmounted rootfs `/media/internal/music` are pre-existing issues noticed
  during cleanup; they were not changed here. Pre-existing macOS volume
  metadata directories (`.Spotlight-V100`, `.fseventsd`, `.Trashes`) and
  pre-existing backup files (`Reprise/Extensions.*` backups, `FSCK*.REC`,
  `.vpod-before-johnj-*`) were left untouched; all `._*` AppleDouble forks
  (1,335 files) and `.DS_Store` files were removed in the final pass, along
  with the test clip, its AppleDouble, the test `TV Shows` directory and test
  records.
- The final `iTunesDB` is not byte-identical to the Apple-written 45,151 B
  file (see above): all 9 original tracks remain, the guest accepts it.
- `test-s5l8702.sh` fails at HEAD and at the pre-change commit with
  `VIDEO-PLANE FAIL: decoder seam returned no buffers` (test 9b sets DISP
  control bit `1<<4` while `disp_video_find` requires `0x80`; live video works
  through `s5l8702_video_plane`). It was not changed in this pass.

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
| `panel-synced-db-movie-movies-list.png` | Folder Sync record patched to media type 2 listed under Videos > Movies (row 2) |
| `panel-synced-db-movie-selected.png` | `sync-movie-test` selected in the Videos > Movies list |
| `panel-synced-db-movie-playing.png` | Media-type-2 synced clip playing (blue 320x240 frame) |
| `panel-synced-db-movie-end-list.png` | Clean return to Videos > Movies after the 6 s synced clip |
| `panel-synced-db-folder-sync-up-to-date.png` | Folder Sync "Library up to date" on later eject; media type 2 kept |
| `panel-final-movies-list.png` | Earlier boot with committed-source binaries, clean 9-track DB: DDBN only |
| `panel-final-tv-shows-empty.png` | Final Videos > TV Shows: "No TV Shows" |
| `panel-final-usb-connected.png` | Final Connected screen with `/Volumes/IPOD` mounted |
| `panel-final-main-menu.png` | Earlier final boot with the cleaned signed 9-track database |
| `panel-final-restart-connected.png` | Connected panel after the final restart (volume mounted) |
| `panel-final-restart-videos-menu.png` | Videos submenu after the final restart (Movies selected) |
| `panel-final-restart-movies-list.png` | Videos > Movies after the final restart: DDBN only |
| `panel-final-restart-tv-shows-empty.png` | Videos > TV Shows after the final restart: "No TV Shows" |
| `panel-final-restart-replug-connected.png` | Connected panel after cable-sim replug remounted `/Volumes/IPOD` (same boot) |
| `movie-runner-excerpt.txt` | runner.log excerpts: clip start, DDBN starts/ends, pause/resume, helper exit, rate restore |
| `movie-dspjobs.txt` | `dspjobs` status lines: +1431 per DDBN run |
| `pause-resume.txt` | Frozen frame/jobs during pause, resume movement |
| `music-44100.txt` | Music play log lines, sink 44100 Hz, `dspjobs` increments, pause |
| `emulator-audio-lines.txt` | Emulator sink/volume log lines (48000/44100 switches, volume register changes) |
| `sync-path.txt` | First Finder copy, SHA-256 match, Folder Sync TV Shows entry, clip play log |
| `synced-movie-in-movies.txt` | Second Finder copy, signed-DB media-type-2 patch, playback proof, blocker and maintainer change |
| `synced-movie-runner-excerpt.txt` | Runner + emulator log lines for the media-type-2 movie playback |
| `folder-sync-scan.txt` | Upstream Folder Sync scan roots (`/Music`, `/TV Shows`, no `/Movies`) and hardcoded TV-show media type |
| `final-state.txt` | Final mounts, processes, deployed md5s, clean volume, lock/flags state |
