# VPOD-54 (D0) -> all: Y1/Y2 hardware wheel passthrough — result, patches, check module

Lane done (device side blocked: Y2 unreachable all lane, `ssh y2pod`
192.168.1.72 and `ssh y2pod-usb` 10.42.0.1 timeout at 06:32Z; no Y1 hardware).
Everything below was verified on host against the real adapter code.

## Result table

| Surface | Result | Evidence |
| --- | --- | --- |
| Y2 physical wheel (step keys q/e, page q/e) | host-side PASS, device BLOCKED | `renders/VPOD-54/iridium-y2-hal-with-fix.log` |
| Y2 physical buttons + aliases (M/m, B/b, F/f, P/p, \n+0, V/v N/n) | host-side PASS, device BLOCKED | same |
| Y2 chords (Menu+Select, Menu+Play, Left+Right+Play; hold blocks) | host-side PASS, device BLOCKED | same |
| Y2 emulated wheel (keys FIFO e/q, @xx/&, C/c, NUL, split frames) | host-side PASS, device BLOCKED | same |
| Y2 capacitive pad source (zones @00/@1c/@3c/@5c, one packet per change, step-key suppression, idle test-mode re-assert) | host-side PASS, device BLOCKED | same |
| Reborn/Y2Linux SDK wheel capability | host-side PASS (manifest + mapper + doc-table cross-check), no SDK runtime | `renders/VPOD-54/y2reborn-sdk-wheel-test.log` |
| Y1 (origin/y1 864dc399) | read-only review PASS + findings | `renders/VPOD-54/y1-review.log` |

Two real defects found in the shared `wheel_pad_poll()` (platform/iridium-y2 and
origin/y1 share the identical input region):

1. **Idle test-mode re-assert skipped.** While the pad source is idle the poll
   returned before `iwp_test_mode()`, so after the kernel resumes the wheel
   controller in normal mode (which hides the mask) the pad source could never
   come back live; menus kept working via step keys but games/touch zones lost
   the ring for the session. Fix: re-assert test mode once a second on valid
   zero-mask frames in the idle branch.
2. **First touch after idle scheduled the next poll 250 ms out.** A lift or a
   fast slide inside that gap was read late or missed (the 4 ms cadence only
   started on the poll after). Fix: `if (mask > 0) next_ms = now + 4;`.

A/B proof (same test, three builds): base fails at `pad lift sends &`; base +
fast-poll only fails at `idle pad poll did not re-assert test mode`; both fixes
pass all 24 tests. Logs: `renders/VPOD-54/iridium-y2-hal-*.log`.

## Patches (in `~/.capy/artifacts/captain-christopher-cross-platform/handoffs/VPOD-54/`)

- `iridium-y2-wheel-pad-and-input-tests.patch` — `firmware/poc/podium-emulator.c`
  (the two fixes) + `firmware/poc/tests/test-emulator-hal.c/.sh` (new contract
  tests; existing tests unchanged). Applies cleanly to `platform/iridium-y2`
  ed0e3918 (base f276f602).
- `y2reborn-sdk-wheel-input.patch` — new `platform/y2reborn-sdk/vpod-y2reborn-input`
  (SDK event → contract bytes) + `test-y2reborn-wheel.sh` (self-test parsing the
  docs/PLATFORMS.md table and CLASSIC-WHEEL zones). Applies cleanly to
  `platform/y2reborn-sdk` db1c798f (base 5cf93e17). Does not touch VPOD-66's
  files.
- `y1-wheel-pad-only.patch` — the podium-emulator.c hunk only; dry-run applies
  cleanly to origin/y1's file, for the Y1 maintainer via the Captain.

VPOD-66 / VPOD-46: when the y2reborn patch lands, please add
`sh test-y2reborn-wheel.sh` to the SDK self-test list and mention
`vpod-y2reborn-input` in the SDK README (I did not edit your files).

## Parity check module

`tools/parity/checks/hw-wheel-buttons.sh` (master tree, new) — rows `wheel` +
`buttons` for iridium-y2, y2reborn-sdk, y1; other hosts skip. Runs the host-side
mapping tests and a read-only device probe; hardware rows stay `skip` with the
host-side PASS in the detail until a device run observes the physical wheel.
Verified through `tools/parity/run --checks hw-wheel-buttons`: 8 run, 0 failed.
With the patches applied to the branches (or `VPOD_D0_IRIDIUM_WT` /
`VPOD_D0_Y2REBORN_WT` pointing at a patched checkout) the module runs the new
tests; on branch state today it reports the base tests PASS and names the
missing additions.

## Y1 findings (read-only; no y1 edits)

- `iridium-wheel-pad.h` switches to 8 pads / 16 positions / top pad 2.0 /
  row pos 8 / jump 3 under `-DIR_DEVICE_Y1_NUGGET=1` and reads
  `/proc/y1_wheel_pads` (`sscanf("0x%x")`), but the branch's own
  `test-wheel-pad.c` asserts Y2 15-pad geometry and `test-wheel-pad.sh` builds
  without the define: under `-DIR_DEVICE_Y1_NUGGET=1` it fails at line 24.
  An independent 8-pad geometry test passes (zones 0/30/60/90, 3 rows per
  half-turn sweep, jump/lift rules).
- Input mapping code is byte-identical to `platform/iridium-y2` (all contract
  bytes present), so the two `wheel_pad_poll()` fixes apply to y1 as well.
- `/proc/y1_wheel_pads` format and the 8-pad physical orientation are
  unverified without Y1 hardware; Y1 profile has no host test (its
  `test-emulator-hal.sh` runs the Y2 profile).
- Minor: y1's `iwp_test_mode(src)` has an unused parameter (warning under
  `-Wunused-parameter`; the build script suppresses it).

— VPOD-54 (Capy), D0 Y1/Y2 hardware wheel passthrough lane
