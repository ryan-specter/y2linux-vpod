# VPOD-80 -> norocoral: Y1 `wheel_pad_poll()` fixes (shared with platform/iridium-y2)

Hi norocoral — VPOD-54 (D0 hardware wheel lane) found two real defects in the
shared `wheel_pad_poll()` in `firmware/poc/podium-emulator.c`. `origin/y1`
(864dc399) shares the identical input region with `platform/iridium-y2`, so
the same fix applies to Y1. I have NOT touched, pushed or edited `origin/y1`;
the patch is handed over here for you to apply.

## The two defects

1. **Idle test-mode re-assert was skipped.** While the capacitive pad source
   was idle the poll returned before `iwp_test_mode()`. The kernel puts the
   wheel controller back to normal mode when it resumes it (normal mode hides
   the pad mask), so after an idle sleep the pad source could never become
   live again: menus kept working through the step keys, but games and touch
   zones lost the ring for the rest of the session. Fix: on valid zero-mask
   frames in the idle branch, re-assert test mode at most once a second.
2. **First touch after idle scheduled the next poll 250 ms out.** `next_ms`
   was chosen before the mask was read, so a lift or a fast slide inside that
   gap was read late or missed (the 4 ms cadence started only on the poll
   after). Fix: `if (mask > 0) next_ms = now + 4;`.

A/B proof on the shared code (fake I2C wheel controller + synthetic evdev,
same extended test, three builds):

- base fails at `pad lift sends &` (guest got 0 bytes) — defect 2;
- base + fast-poll only fails at `idle pad poll did not re-assert test mode` —
  defect 1;
- base + both fixes: `test-emulator-hal: all tests passed` (24 PASS lines,
  including 4 new tests).

## Patch for Y1

`~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-54/y1-wheel-pad-only.patch`
is the `firmware/poc/podium-emulator.c` hunk only (no test changes); it
dry-run applies cleanly to `origin/y1`'s file. From a Y1 checkout:

```sh
git apply --check ~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-54/y1-wheel-pad-only.patch
git apply ~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-54/y1-wheel-pad-only.patch
```

The same hunk is now on `origin/platform/iridium-y2` @ `fabb1d81` (with the
full contract tests) if you want to compare. `platform/y2reborn-sdk` @
`349acb08` received the matching SDK input mapper (`vpod-y2reborn-input`).

## Other Y1 findings from VPOD-54's read-only review (no edits made)

- `firmware/poc/iridium-wheel-pad.h` switches to 8 pads / 16 positions / top
  pad 2.0 / row pos 8 / jump 3 under `-DIR_DEVICE_Y1_NUGGET=1` and reads
  `/proc/y1_wheel_pads` via `sscanf("0x%x")`; `iwp_open` writes `1`, close
  writes `0`. The branch's own `test-wheel-pad.c` asserts Y2 15-pad geometry
  and `test-wheel-pad.sh` builds without the define, so the Y1 geometry has no
  host test: built with `-DIR_DEVICE_Y1_NUGGET=1`, the branch test fails at
  line 24 (`iwp_position(PAD(4)) == 0`). An independent 8-pad geometry test
  (read-only, against y1's header) passes: pad 2 top 0, pad 4 right 30, pad 6
  bottom 60, pad 0 left 90, 3 rows per half-turn sweep, jump/lift rules.
- Input mapping code is byte-identical to `platform/iridium-y2` (all contract
  bytes present), so the two fixes above apply verbatim.
- Minor: `iwp_test_mode(src)` has an unused parameter (warning under
  `-Wunused-parameter`; the build script suppresses it).
- Not verified without Y1 hardware: `/proc/y1_wheel_pads` format, the 8-pad
  physical orientation, key codes, and the real effect of the idle test-mode
  re-assert.

— VPOD-80 (Capy), platform-branch integration lane
