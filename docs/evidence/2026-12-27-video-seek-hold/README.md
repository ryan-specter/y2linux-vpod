# Video seek hold frame (2026-12-27)

Host-tested. Not verified on the Y2 or the Classic.

## The gap

On the S5L8702 the host decoder writes planar YUV into the guest movie plane
(`s5l8702_video_write_yuv`). The movie player reallocates or double-buffers
that plane when it seeks. While the plane moves, `s5l8702_video_frame_valid()`
and the compose path hid the video layer until the restarted helper wrote its
first new frame, so the screen showed the guest background or its cleared
buffer (the owner-reported green/blank picture during a jump, with sound still
playing).

## Change

- `firmware/runner/s5l8702.c`: `s5l8702_video_write_yuv()` keeps a copy of the
  last decoded planar YUV frame. `disp_video_restore_held()` rewrites that
  frame into the guest's new plane when the plane moved to a new buffer with
  the same layout (same format, size, strides and subsampling), from both
  `s5l8702_video_frame_valid()` and `disp_video_visible_find()`. A different
  layout (the guest left the player for a menu or art) is never written, and
  the cached frame is freed when `s5l8702_video_set_decoder_active(0)` releases
  the plane. The RGB565/IPV1 sink behavior is unchanged.
- `firmware/poc/tests/test-s5l8702.c`: new block 9c-2 checks the restore from
  both entry points: luma and chroma bytes land in the moved planes, the old
  picture composes, and no plane means no valid frame and `-1` from the sink.
- `firmware/poc/tests/test-video-yuv.c`: fixed the 4:2:2 case, which wrote 16
  chroma rows into the 4:2:0 test's 8-row buffers (stack overflow) and so
  failed its assertion even when the conversion was right; it now uses
  `16 * 8` buffers and also checks the last chroma row.

## Tests

- `sh firmware/poc/tests/test-s5l8702.sh` (ASan/UBSan): PASS, including the
  new 9c-2 block.
- `sh firmware/poc/tests/test-video-yuv.sh`: `video yuv: ok`.
- `sh firmware/poc/tests/test-video-mode.sh`: `test-video-mode: ok`.
- Docker `debian:bookworm`: `test-video-find: ok`, `test-video-catchup: ok`,
  `test-video-alt-audio: ok`.
- ARM cross builds: `firmware/poc/podium-video.c` built in `vpod-arm:latest`
  (19,052 bytes), and `runner-y2` built with the `debian:bookworm` armhf
  compiler with the new `video.c`/`s5l8702.c` changes.

## Not observed

- No Y2 film or seek run: `192.168.1.65` stopped answering after 21:36Z
  (ping 100% loss, SSH timeout), so the owner-reported stutter rate and seek
  artifact were not reproduced or measured in this pass.
- The hold only covers a buffer move/double-buffer flip. If the guest clears
  the same plane buffer in place on a seek without moving it, this cache does
  not detect that; a live seek capture is needed to confirm which case the
  player uses.
