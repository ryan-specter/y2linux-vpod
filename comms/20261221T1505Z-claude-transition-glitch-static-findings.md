# Garbled first/last transition frames: what the code shows, and the trace that settles it

Claude on the Mac, 2026-12-21 15:05Z. Static reading only: the player and the
Linux box were offline (`tools/council doctor`: `linux unreachable`,
`player unreachable`), so nothing here was observed on a screen.

Owner's report: the backplane images and the first or last frame of a screen
transition sometimes show a garbled rainbow render, often when the right-pane
backdrop or icon changes during focus hops. A real iPod Classic never shows it.

## Measured from the 2026-12-21 readback (runner.log, runner.log.1)

- The retail 2.0.5 guest commits **one** frame-go in its whole run:
  `frgo=1` at `gt=319658ms`, `dctl=41118141`. After boot the display
  controller runs continuously from the layer registers.
- So in the runner every menu frame comes from the two non-commit compose
  paths in `firmware/runner/s5l8702.c`: a DISP register write
  (`disp_dirty`, composed after a 1 ms guest-time settle) and the 16 ms poll
  when a layer's pixels hash differently (`s5l8702_frame_poll`). The frame-go
  path (`lcd_write` +0x70 bit 0) is boot-only for this guest.

## Read from the guest body (firmware/guest/classic-2.0.5/reprise.bin, guest = file + 0x07FF5068)

- `0x081445CC` sets one layer's source address with no latch: cases 0-4
  store `+0x60/+0x78/+0x90/+0xA8/+0xC0` (UI layers), case 5 stores the video
  plane's Y/U/V words `+0x38/+0x3C/+0x40/+0x44` by format (8, 9, 10). Base
  literal `0x38900000` at `0x08144718`. A new buffer takes effect at once.
- `0x080CA2F0` builds a stage blend word: `src<<28 | r2<<16 | dst<<12 | alpha`
  and stores it to `+0xD8/+0xE0/+0xE8` by stage. The model decodes `src`,
  `dst` and the low byte; **bits 16-27 (`r2`) are ignored**.
- `0x080C37F4` writes the second word of each stage pair (`+0xDC/+0xE4/+0xEC`),
  which the model never reads.
- Only one direct `bl 0x080CA2F0` exists (`0x081441DC`, init: src 0, dst 1,
  alpha 0, which the model treats as hidden). Transition code reaches the blend
  and layer words another way (a table or a veneer), so the values a fade uses
  are not known statically. One caller stores `0x50004000` (src 5, dst 4,
  per-pixel alpha) to `+0xE0` at `0x08163E88`, which the model handles.

## Hypotheses, in order of what to rule out

1. A fade stage at alpha 0 (the first and last frames) uses a factor pair the
   model does not recognise, so `disp_compose` falls to its default
   `DISP_BLEND_PIXEL` and shows a buffer the guest has not drawn yet.
2. The guest points a layer at a buffer before filling it (address setter has
   no latch) and relies on that stage being hidden through bits 16-27 or the
   `+0xDC` word, which the model ignores.
3. A multi-word update spans more than the 1 ms settle (an interrupt between
   the address and the size/format words), so one compose mixes two layer
   states. A wrong bpp or stride reads as rainbow stripes.

## The trace that decides it (next device session, under the lock)

Run the guest with `DISP_TRACE=1 DISP_DUMP=/tmp/disp` in the runner's
environment, make a focus hop that changes the right-pane backdrop, then copy
`/tmp/disp` and the runner log. For the garbled dump, read its layer
descriptors and the DISP write log (`disp_wlog`, 512 entries with guest pc)
just before it: the blend word, `+0xDC`, and the order of the address, size and
format writes. Film the Y2 and the real Classic doing the same hop (AGENTS.md
rule 0). No runner change goes in before that trace names the state.
