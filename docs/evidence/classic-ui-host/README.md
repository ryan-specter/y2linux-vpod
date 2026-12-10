# The production Classic machine's first UI frame, 2026-12-10

This folder is the evidence for milestone M0/M1 of
`docs/CLASSIC-COMPATIBILITY-PLAN.md`: the production `s5l8702.c` + `machine.c`
machine, built for the host, drew a frame and published it through the same
`frameout` pipe the player uses.

Captured with:

```
CLASSIC_UI_KEEP=docs/evidence/classic-ui-host tools/test-classic-ui
```

The test compiles the runner-y2 source list for the host, builds the firmware
disk with `tools/make-firmware-disk.py --minimal-data`, starts
`tools/frame-capture read` on `frames.fifo`, and boots the tracked
`firmware/guest/classic-2.0.5/reprise.bin`. It stops at the first present.
The 95.7 MB firmware partition is the only input that is not in git; when it
is absent the command exits 1 and prints the `tools/fetch-classic-firmware`
commands. It never skips.

| File | md5 | What it is |
| --- | --- | --- |
| `frame-0001.ppm` | `a2625ccfebbadcd2f792a9f84fffab3b` | the frame as `frame-capture` wrote it: 320x240 binary P6 |
| `frame-0001.png` | `c8b7d3e64f28f07a3ee50dda574d33ed` | the same PPM converted for viewing; no pixels changed |
| `frames.json` | — | `frame-capture` summary: 1 frame, sequence 1, `min_colours` 339 |

Measured facts:

- 320x240, sequence 1, **339 distinct colours sampled by `frame-capture`;
  406 exact distinct RGB colours** in the PPM.
- First present after **843,154,804 interpreted guest instructions**.
- A backlight state event (kind 3, value 13) arrives before the frame.
- The screen is the Classic **Language / Welcome** screen: `Language` title,
  English highlighted, `Welcome` / `Bienvenue` / `欢迎` on the right.

What it proves: the production DISP compositor and `s5l8702_frame_poll()` send a
real, non-blank guest frame through `frameout`, and the frame reader accepts it
at a UI-grade floor. The production machine is the only Classic model, and no
host-drawn screen is in this path.

What it does not prove: menu navigation (this is the first screen before a key),
cadence beyond the single frame, audio, volume, brightness application, USB or
PV. Those are M2 and later in the plan.
