# Mac speed, music and extensions (2026-12-30)

Base `platform/macos` `38d677e9` plus uncommitted changes. Apple M1, arm64 only, other
work loading the host (load average 8 to 50). Binary hashes are in `sha256.txt`.
Classic: not tested on real hardware. Y2: not tested. No microphone recording.

## Method

`harness.py` starts the runner with the app's environment and reads its frame FIFO
and PCM pipe. `TEST_GUID` must hold the GUID the scratch library was signed with.
`drop` counts gaps in the frame sequence numbers, `xfer` is the time in ms between
a frame's header and its last byte, `lat` is ms from key press to the first frame.
`sim_underruns` and `sim_prebuf` replay the PCM arrival times through the old and
the new buffering.

Clean run (two MP3s, no artwork): `start`, `wait`, 8 s, `lat 8`, `trans 3`, `spin 5`,
`k P`, 14 s, `stats 10`, `clock`. The artwork run used ten tracks with covers and
stopped after `spin 5`. `play.py` boots, presses Play and sums the DSP jobs.

## Results, clean run

| | Before | After |
| --- | --- | --- |
| First frame | 4.63 s | 2.92 s |
| Menu transition | 4.7-6.4 fps | 25.6-28.7 fps |
| Median frame interval | 157-173 ms | 34 ms |
| Frames dropped per transition | 4-6 | 0 |
| Frame transfer | 148-198 ms | 0.3-2.5 ms |
| Key to first transition frame | 295-435 ms | 149-171 ms |
| Wheel to frame | 17-259 ms | 50-197 ms, median 77 |
| 1 kHz timer ticks per 2 s | mostly 1350-1770 | 1811-2000 |
| Guest / wall clock | 1.0000 | 0.9998 |

The artwork run went from 6.6-7.0 to 18.0-25.4 fps, with 0-2 drops per transition.
`profile-before.txt` shows the old runner waiting in `poll` nearly all the time.

## App

`VPOD_AUTO_KEYS="wait:8,play" VPOD_CAPTURE_DELAY=40 VPOD_VOLUME=0.05` on a scratch
drive. `app-stats.json`: 4.85 MB of non-silent PCM, 0 underruns. Someone used the
window during that run: the volume ended at 1 and Trackpad Wheel Mode was on.
`app-stats-old-runner.json` is the same run with the old runner.

`uppercase-mp3-stall.*` is the same drive as `now-playing-0m13s.png` before the file
endings were changed to lower case. `aac.log` and `osos.log` are playback runs.

## Second round

`platform/macos/test-bridge-memory.sh` (stand-in runner, footprint after 40 and 190 MB
of PCM): 64 -> 231 MB before the autorelease pool, 8 -> 8 MB after.
`podium-library` now lowers the ending inside the iTunesDB, so files are no longer
renamed. `platform/macos/test-drive-safety.sh` passes. No guest was booted in this round.

## Third round

Evidence in `r3/`. Full universal `build.sh` into `platform/macos/.build/grok-mac`,
because another app was running from `.build`. `test-macos-host.sh` passed in full.
RepriseOS showed 2 songs from `.MP3` files and played them; Repeat = One survived a
restart. Rockbox browsed the drive, built its database and played from it; Shuffle = on
survived a restart. `vdisk` reported no conflict. Rockbox was driven with
`WHEEL_UNITS=4 WHEEL_SETTLE=0`, since one default detent often moves two rows.
`memtest.swift` drives the real `RunnerBridge` and runner without a window for 120 s
of playback: RepriseOS 9.4 -> 9.6 MB (runner 21.5), Rockbox 8.9 -> 8.3 MB (runner 16).
A windowed run was disturbed by outside input and is not used.
