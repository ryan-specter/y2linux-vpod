# Click-wheel compass, 1-position feed and the 16 ms experiment, 2026-12-13

## Build on the player

| piece | hash |
| --- | --- |
| `/usr/bin/podium-emulator` (live) | `f16564742edaaf212195eef6b2ad3231` |
| `/usr/bin/podium-emulator` (device run) | `51c26c5eec1fd17b27a1dc64800709f1` |
| `/data/podium/guest/runner-y2` | `a44ed050175104327c93c8c71196b9d6` |
| `/usr/bin/podium-conduit` | `3409d5472f04694b7fd95da7d3c5829a` |
| `/etc/init.d/S90conduit` | `86ecbbce875b6dfe3e8bf4420f6cf2a9` |

The front end carries the change; the runner is the measured 33 ms build
(`a44ed050…`). The device run used `51c26c5e…`; the live binary `f1656474…`
adds only the touch-down sector log and drops one unused event field, so its
mapping is the same code. A 16 ms runner (`2af8d0bb…`) was tried and reverted;
see "Compose cap" below. Mode `reprise`, normal conduit boot.

## What changed

- **One compass owner** `firmware/poc/iridium-wheel-pad.h`: `iwp_compass()`
  and the `IWP_COMPASS_*` enum name the eight sectors (N, NE, E, SE, S, SW, W,
  NW). A two-pad mask that straddles a diagonal (pads 5+6 = NE, 2+3 = NW,
  9+10 = SE, 13+14 = SW) averages to that diagonal through the existing
  circular mean; no call site decides a direction. Every touch-down logs the
  sector (`wheel: touch NE (mask 030)`), so the device trace names the same
  direction the guest packet carries.
- **1-position touch feed** in `podium-emulator.c`: when the follower moves
  several positions between polls, the front end sends every intermediate
  position packet instead of only the endpoint. The guest's own decoder sees
  the same 1-position steps at slow and fast thumb speeds, so the volume bar
  creeps instead of jumping on a fast turn.
- `firmware/poc/tests/test-wheel-pad.c` asserts all eight compass sectors.
  `sh firmware/poc/tests/test-wheel-pad.sh` -> `ok`.

## Device wheel check

`test-wheel-direction.sh` drove the real pad path (wheel-shim -> iwp_* ->
front end `@`/`&` -> runner -> guest decoder) with the new front end. The four
zone touches arrived in the guest as before:

| zone | wire | guest raw |
| --- | --- | --- |
| Next | 28 | 22 |
| Previous | 92 | 73 |
| Menu | 0 | 0 |
| Play | 60 | 48 |

The clockwise sweep now sends one position per packet (`3,4,5..15`) instead of
a jump, and the Music menu selection moved **down** from row 1 (Genius Mixes,
`before.png`) to row 6 (Albums, `after.png`). The Mac camera recorded the same
pass at 30.21 fps and measured the change `+0.06 s` after the device event
(`camera-kept/cam-001482.jpg`; `run.txt`).

The four zone touches themselves are stationary touches: they open no row, so
there is no camera frame that shows each zone moving the selection. Their
guest values are the trace evidence (`first20.txt`). The eight-way blend is
proved in the host test; a diagonal sweep is not in this device run.

## Volume: blocked by playback

The volume pass never reached Now Playing. `songs` shows no visible change
(`visible.txt`: `songs 0`), the guest never printed `audio: guest now playing`
(`playback.txt` empty), and the volume readings stayed
`325 cB -> 325 cB -> 325 cB` (`result.txt`). The `volume.png` frame is still the
Music menu with Compilations highlighted: the wheel moved the list, not the
volume bar. This is the library/playback blocker, not the wheel math; the
volume direction and the 1 px step are **not verified** on the device in this
pass. The test fails loudly on this line, by design.

## Compose cap: 16 ms tried, no gain

The runner's in-place animation fallback was lowered from 33 ms to 16 ms
(`2af8d0bb…`) and the main menu was driven with six wheel steps per 2 s while
the runner printed `gt`/`presents`:

| sample | gt (ms) | presents |
| --- | --- | --- |
| t0 | 34014 | 123 |
| t2 | 36011 | 154 |
| t4 | 38019 | 181 |
| t6 | 40021 | 208 |

- t0->t2: 31 / 1.997 s = 15.5 fps
- t2->t4: 27 / 2.008 s = 13.4 fps
- t4->t6: 27 / 2.002 s = 13.5 fps

The same windows show the guest at ~1.95-2.01 s of handlers per 2 s and
0.84-0.99 s asleep, with the runner at 11% CPU. The cap is not the limit; the
guest's own menu animation is. The 16 ms runner was therefore reverted and
`a44ed050…` restored (`iridium-repair snapshot` after the restore). The
Cover Flow measurement on the same 33 ms runner is 24.4/24.4 fps
(`../reprise-acceptance-20261213/`).

## Not verified

- The physical pad order. The device run uses the shim's masks (pad 4 at 12,
  pads 7+8 Next); the reversal in the owner's report is not reproduced by
  those synthetic masks. If the thumb on the player's Next side produces the
  mirrored mask, the mirror belongs in `iwp_turns()` (one place) and the test
  masks change with it.
- The volume bar's 1 px step and direction (blocked by playback), and any
  diagonal camera frame (the compass is host-tested only).
- The physical wheel was not turned; no camera frame shows a finger.
