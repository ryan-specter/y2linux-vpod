# Rockbox 6G video, play and seek (Colima rig, 2026-12-24)

Terminal test on the Colima USB rig. Nothing here ran on the Y2 itself.

## What was tested

- Guest: stock Rockbox 4.0 `ipod6g` (`firmware/.cache/rockbox/ipod6g/rockbox.bin`,
  `.rockbox` from the same release zip) on the Classic view (`rockbox-view`).
- Runner: `/home/ryan.guest/usbrig/runner-host.rbvideo` (the current
  `runner-host` build copied into the rig; no runner or Rockbox code changed).
- Media: `firmware/.cache/rbvideo/SSJF.mpg`, MPEG-1 video 320x240, 25 fps,
  30 s, MP2 audio. It is the MPEG player's supported format; Rockbox 4.0 has no
  H.264 player (the source-only `h264_player` needs a real VPU-B).
- Harness: `firmware/.cache/rbvideo/agent-run.sh` (clones the prepared
  `rbvideo-view/drive.img`, starts the runner, sends wheel packets, captures
  panel frames and PCM). `tools/frame-capture` was run with `--min-colors 0`:
  the MPEG player's first blank frame is expected and the default blank-frame
  failure was stopping the test before playback began.

## Keys

The Y2 front end maps Select to Rockbox `BUTTON_SELECT`, Previous to
`BUTTON_LEFT` and Next to `BUTTON_RIGHT`.

1. Select: Main Menu -> Files.
2. Select: Files -> select `SSJF.mpg` (launches `viewers/mpegplayer.rock`).
3. Select: Mpegplayer Menu -> Play from beginning.
4. Hold Previous (`B`): rewind; release resumes.
5. Hold Next (`F`): fast-forward; release resumes.

## Result

- **Playback works.** `rockbox-video-menu.png` is the MPEG player start menu.
  `rockbox-video-playback.png` is a decoded video frame with the OSD (0:00 /
  0:30, volume -25 dB). The runner wrote 6.22 MB of PCM during the continuous
  run (`rbvideo-run1`), and the video frames advance.
- **Scrubbing and seeking work with Previous / Next held.** The wheel trace in
  `rbvideo-seek3` shows the runner emitting and the guest reading:
  - Left press `8000041a` then release `8000001a` (rewind)
  - Right press `8000021a` then release `8000001a` (fast-forward)
  `rockbox-video-seek-contact.png` shows normal playback, the RW OSD during the
  hold, then playback resumed at the seek target (`0:15` -> `0:24` -> `0:28`).
  `rockbox-video-seek-rewind.png` and `rockbox-video-seek-resumed.png` are the
  individual frames. Audio output (3.42 MB PCM) continued after the seeks.
- The wheel itself keeps Rockbox mpegplayer's standard behaviour (volume,
  shown as `-25 dB` in the OSD). It does not scrub. Previous/Next hold is the
  native seek gesture.
- **Performance caveat.** In the Colima rig `frame-capture` saved 276 changed
  frames over 83 s including boot/menus, and the video frames are sparse
  (about 4-7 saved frames per 5 s bin during playback). The software MPEG-1
  decoder is CPU-bound on the emulated Classic; this test proves picture,
  audio, OSD and seek behaviour, not a smooth 25 fps on the rig. Y2 hardware
  playback was not measured here. A future improvement would be a VPU-B
  host-decoder path like the RepriseOS `podium-video` route.

## Files

- `rockbox-video-menu.png` - mpegplayer start menu.
- `rockbox-video-playback.png` - video frame on the panel (Earth, OSD).
- `rockbox-video-seek-contact.png` - 8-frame sheet across rewind, release and
  fast-forward.
- `rockbox-video-seek-rewind.png`, `rockbox-video-seek-resumed.png` - the two
  key seek frames.

No repository or guest code was changed for Rockbox video.
