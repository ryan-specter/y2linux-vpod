# Classic planar-YUV video plane

`frame.png` is the panel composed by `disp_compose()` in
`firmware/poc/tests/test-s5l8702.c` section 9b. The test programs the same DISP
state a guest programs for the video plane:

- layer 2 descriptor: format 8, Y stride 64 (16-wide source, padded),
  destination 160x120;
- Y/U/V at `0x08700000` / `0x08700400` / `0x08700440` (16x16 4:2:0);
- Z-order 1 (`{video, UI1..4, UI0}`), video stage opaque;
- a red 80x40 menu layer and a blue 160x20 HUD layer, both above the video.

Black and grey are the two halves of the 160x120 plane. Red and blue are the
guest layers above it. White is the controller background.

The layer-2 format-8 descriptor is a test fixture. No trace yet proves the
retail guest writes 8..10 there, so a second case clears the descriptor and
proves the plane still activates from the three plane addresses plus the
destination state. The test also proves a padded Y stride (64 bytes for a
16-wide source), a `+0x054` crop that must not rescale, and the `+0x030/+0x034`
destination rectangle.

The test fails if the plane is missing, is not scaled from 16x16 to 160x120, is
covered by either guest layer, ignores the 50% stage alpha, or survives after
the V plane is cleared.

## Guard proof

Four deliberate mutations were run against the current tree, each with a named
failure message:

| Mutation | Message |
|---|---|
| blit removed | `video plane is absent or hidden (0 px)` |
| destination shifted 8 px | `video plane is not at the guest's destination origin` |
| video drawn after the UI stage | `guest menu is not above video` |
| stage alpha forced opaque | `video plane alpha is ignored` |

The full transcript is `mutations.txt`. All four were reverted; the restored
suite passes under ASan/UBSan. The default and bare-gate frames are
byte-identical.

The red and blue layers are guest-programmed test fixtures on the firmware's
DISP path, not a capture of the retail menu. The production Classic boot
(`tools/test-classic-ui`, with and without `PODIUM_NO_PV=1`) proves the retail
UI still paints when no video plane is programmed.

Current boot gate results (Linux aarch64, gcc 12): default and bare both PASS,
each reaching one 320x240 UI frame with more than the 64 sampled-colour
threshold. The instruction count and sampled-colour count vary with host
timing and low-address mapping permissions, so they are not an acceptance
criterion.

Reproduce both video gates and their frame comparison:

```sh
env -u HLE -u IMAGE_PATCHES TEST_PPM=/tmp/frame-default.ppm \
  sh firmware/poc/tests/test-s5l8702.sh
env -u HLE -u IMAGE_PATCHES PODIUM_NO_PV=1 TEST_PPM=/tmp/frame-bare.ppm \
  sh firmware/poc/tests/test-s5l8702.sh
cmp /tmp/frame-default.ppm /tmp/frame-bare.ppm
cmp /tmp/frame-default.ppm docs/evidence/classic-video-plane/frame.ppm
```

This is a deterministic pattern, not a decoded movie. The production Classic
boot does not program a format-8/9/10 plane, so `tools/test-classic-ui` proves
the no-regression gate only. A real decoder writes its frame into the buffers
returned by `s5l8702_video_plane()`; see `docs/HAL-INTEGRATION.md` §3.
