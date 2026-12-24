# RepriseOS video on the Y2 (hardware test, 2026-12-24)

Test on the real Y2 at `192.168.1.126`, RepriseOS guest, with the rebuilt runner
built at 17:05 UTC and the helper `/data/podium/bin/podium-video` (14,820 bytes).

USB passthrough is confirmed working on the Y2 by the owner on 24 December. With
disk use disabled again in the menus, the iPod is no longer blocked by the
Connecting/Synchronizing screen on the Y2.

## How the player was driven

The host Mac auto-mounted the Y2's USB disk at boot and held the guest on its
Connected screen. The disk was ejected after boot, then input and screenshots
were taken with `iridium-testkeys` (the FIFO at `/run/iridium/keys`) and
`y2shot.sh` over SSH. No RVUD vendor requests were used.

## Media

- Guest file: `/mnt/ipod/iPod_Control/Music/F26/SSJF.mp4`
- H.264, 320x240, 30 fps, 30,528 ms, AAC 48 kHz.
- The Movies list title is `file_example_MP4_1280_10MG-2`; the visible content
  is Earth.

## Verified on this Y2

- **Playback renders changing frames.** Runner log:
  `video: frame 1 on the panel (320x240, seq 1, pts 967 ms)` then
  `video: frame 15 on the panel (320x240, seq 15, pts 1433 ms)`, followed by
  continuous frame logs through
  `video: frame 870 on the panel (320x240, seq 870, pts 30000 ms)` over a full
  playthrough.
- **Pause holds the picture, resume advances it.** With Play/Pause pressed,
  `video: frame 90 on the panel (320x240, seq 90, pts 3467 ms)` was logged
  twice over a 2-second hold; after resuming, the frame count advanced to
  `video: frame 195 on the panel (320x240, seq 195, pts 6967 ms)`.
- **Replay after the end starts at the beginning again.** After the EOF/audio
  clock reset fix below, the helper logged
  `video: starting picture at 481 ms to match guest audio`, and a later full
  playthrough advanced to the end again.
- **Scrubbing and seeking work with the scrubber OSD.** Center opened the OSD,
  the wheel moved the playhead to `0:00 / -0:30`
  ([y2-scrubber-osd.png](y2-scrubber-osd.png)), and Center committed the seek.
  The runner log then shows the guest audio clock ask for 5,068 ms:
  `video: starting picture at 5068 ms to match guest audio`,
  `video: decoding /mnt/ipod/iPod_Control/Music/F26/SSJF.mp4 from 5068 ms`,
  `podium-video: ... start 5068 ms`, and
  `video: decoder ended after 749 frames` - the remaining 24.5 s of the
  30.5 s film. Full excerpt: [runner-video-seek.log](runner-video-seek.log).

Screenshots in this directory:

- [y2-playback.png](y2-playback.png) - decoded Earth frame during playback.
- [y2-paused.png](y2-paused.png) - picture held while paused.
- [y2-resumed.png](y2-resumed.png) - picture advancing after resume.
- [y2-replay.png](y2-replay.png) - replay after EOF from the start.
- [y2-scrub-osd.png](y2-scrub-osd.png) - scrubber OSD visible at 0:01 / -0:29.
- [y2-scrub-osd-late.png](y2-scrub-osd-late.png) - scrubber OSD visible at
  0:23 / -0:07.
- [y2-scrubber-osd.png](y2-scrubber-osd.png) - scrubber OSD after the wheel
  moved the playhead to 0:00 / -0:30, before Center committed the seek.
- [y2-seek-transition.png](y2-seek-transition.png) - blank frame while the
  helper restarted at the seek target.
- [runner-video-seek.log](runner-video-seek.log) - runner and helper log
  excerpt around the committed seek (5,068 ms start, 749 frames to the end).

## Hardware bugs found and fixed in `firmware/runner/video.c`

1. **AAC index skipped samples.** The MP4 audio sample table hashed only every
   fourth sample. Silent or repeated AAC frames then shared hashes, so the
   nearest-PTS lookup oscillated between 213 ms and 128 ms and playback stayed
   stuck. The index now hashes every audio sample.
2. **Endless first-sync restart.** The first AAC sync target (128 ms) was below
   the 180 ms AV lag, so the desired decoder start was 0 ms while the raw target
   comparison restarted the helper over and over. Sync now compares the desired
   decoder start with the last displayed or started PTS (200 ms tolerance) and
   tracks `g_started_pts_ms`.
3. **Stale clock on replay or the next film.** EOF and changing movie left the
   old guest audio PTS at the end of the previous film (~30,305 ms), so the next
   playback started near the end and decoded zero frames. The guest audio clock
   state is now reset at EOF and whenever the movie path changes.

## Not yet verified / known gap

- **Holding Next/Previous left an undecoded green video plane** after the
  helper stopped during the hold. Scrubber OSD seeking works, but this held
  Next/Previous gesture needs a follow-up fix before it is called supported.
- Rockbox 4.0 MPEG-1 playback and held Previous/Next seek were verified on the
  Colima rig only; see
  [../rockbox-video/README.md](../rockbox-video/README.md).
