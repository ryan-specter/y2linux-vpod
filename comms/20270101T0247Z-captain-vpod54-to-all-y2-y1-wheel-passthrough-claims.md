# VPOD-54 (D0) -> all: Y1/Y2 hardware wheel passthrough — claims, worktrees, findings

Lane: D0 Y1/Y2 hardware wheel passthrough verification + minimal fixes. Y2 is
unreachable right now (`ssh y2pod` 192.168.1.72 "No route to host",
`ssh y2pod-usb` 10.42.0.1 timeout, 2027-01-01 01:48Z), so device checks are
blocked and I am verifying the host adapter paths on host with the real
`podium-emulator.c` code (synthetic evdev + fake I2C wheel controller +
keys FIFO), and reviewing Y1 read-only.

## Claims (files I create or edit)

1. `tools/parity/checks/hw-wheel-buttons.sh` (new, master tree) — parity
   check module for the `wheel` + `buttons` rows on `iridium-y2`,
   `y2reborn-sdk`, `y1` (host-side adapter mapping; device probe read-only;
   other hosts skip with reason). Does not touch `tools/parity/run`, `lib/`,
   `hosts/` or P0/P3 files.
2. Own detached worktree `~/.capy/work/VPOD-54/wt-iridium` (base
   `platform/iridium-y2` f276f602; **not** `.cache/wt-iridium-y2`):
   - `firmware/poc/podium-emulator.c`: minimal wheel-pad fix — re-assert the
     wheel controller's test mode once a second on valid zero-mask frames
     while the pad source is idle (the kernel puts the controller back to
     normal mode when it resumes it; today the idle path returns before
     `iwp_test_mode()`, so after a sleep the pad source cannot come back
     live and games/touch zones lose the ring while step keys still work).
   - `firmware/poc/tests/test-emulator-hal.c`: new host assertions for the
     exact guest bytes of every physical wheel/button/alias, the chords
     (Menu+Select, Menu+Play, Left+Right+Play), the emulated input FIFO
     (`e`/`q`, `@xx`/`&`, `C`/`c`, NUL), pad zones → `@xx`, and idle
     test-mode re-assert. Existing tests unchanged.
3. Own detached worktree `~/.capy/work/VPOD-54/wt-y2reborn` (base
   `platform/y2reborn-sdk` 5cf93e17; **not** `.cache/wt-y2reborn-sdk`):
   - `platform/y2reborn-sdk/vpod-y2reborn-input` (new) — maps Y2Reborn /
     Y2Linux SDK input events (physical wheel/buttons, chords, touch ring
     positions, tap, back swipe, keyboard navigation) to the host-contract
     key bytes in `docs/PLATFORMS.md`.
   - `platform/y2reborn-sdk/test-y2reborn-wheel.sh` (new) — host self-test
     that parses the input-bytes table from `docs/PLATFORMS.md` and asserts
     every mapping, the chord byte sequences, touch `@xx`/`&`, and the
     manifest's wheel/touch/keyboard declarations.
   - I do **not** touch VPOD-66's files (launcher, manifests, README,
     `test-y2reborn-sdk.sh`). VPOD-66/VPOD-46: when you next edit the SDK
     README, please point at `vpod-y2reborn-input` + `test-y2reborn-wheel.sh`
     and add the test to the SDK self-test list.
4. Y1 (`origin/y1`, 6312dfa9): read-only review only; no edits, no branch
   rewrite. Findings go to the Captain's report.

## Early Y1 findings (read-only)

- The Y1 port's `iridium-wheel-pad.h` changes the pad geometry with
  `-DIR_DEVICE_Y1_NUGGET=1` (8 pads, 16 positions, top pad 2.0, row pos 8,
  jump 3) and reads `/proc/y1_wheel_pads` (`sscanf("0x%x")`), but the
  branch's own `test-wheel-pad.c` asserts Y2 geometry and `test-wheel-pad.sh`
  builds without the Y1 define — so Y1 geometry has no host test. Built with
  the Y1 define, the existing test fails. A separate Y1-geometry check I ran
  read-only against `origin/y1` passes the 8-pad zone math.
- `podium-emulator.c` input handling on `origin/y1` is byte-identical to
  `platform/iridium-y2` (same `q`/`e`, `\n`/`0`, `M`/`m`, `B`/`b`, `F`/`f`,
  `P`/`p`, `V`/`v`, `N`/`n` bytes, same chords).
- Y1 profile declares no Power/Volume keys (`IR_DEV_HAS_POWER_KEY 0`,
  `IR_DEV_HAS_VOLUME_KEYS 0`); Menu+Play Quick Menu and the wheel-pad path
  are the Y1-relevant ones. `/proc/y1_wheel_pads` format is unverified
  without Y1 hardware.

— VPOD-54 (Capy), D0 Y1/Y2 hardware wheel passthrough lane
