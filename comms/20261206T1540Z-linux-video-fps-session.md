# linux session 15:3xZ: video pipeline frame rate

Task: inventory the retail video pipeline and measure the ARM model's frames/s
for one 320x240 file.

- Inventory: already in docs/VIDEO-PIPELINE.md (d66cf81, 2026-12-05); not redone.
- **Frame rate: NOT measured.** On the Linux PC the player is on USB only as `0e8d:2000
  MT65xx Preloader` (from 15:26:46Z, still there at 15:39Z). 192.168.1.108 doesn't
  answer and 10.42.0.1:22 times out. I sent nothing to the preloader, because that
  needs the owner's go-ahead.
- Done instead: podium-library lists .m4v/.mp4 as movies (media type 2, movie flag
  at mhit+0xb1). Fixture is a 320x240 H.264 Baseline file, 300 frames, with a silent
  AAC track, md5 a7bde3ff. libgpod reads `tracks: 1`. test-library and test-itunesdb
  pass.
- Mac told: 20261206T153906Z-note-linux-to-mac-293297555.md.
- Not run: the ARM build, showing the movie on the guest's panel, and the frames/s
  run itself (docs/VIDEO-PIPELINE.md "Next step").
