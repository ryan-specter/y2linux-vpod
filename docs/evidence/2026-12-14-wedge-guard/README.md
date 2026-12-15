# Wedge guard: guest time catches a frozen guest

2026-12-14 17:29Z. Front end `af80b7a3…` deployed to the Y2.

## The gap

The guard required a stale `runner.log`. The runner writes a status line every
2 s while the guest is frozen, so a guest wedged at `PV_CL_RESTORE`
(`pc=0f000880`, IRQ masked) was never restarted. Measured at 16:39Z:
`gt` 12921→22503 ms over 35 min, `presents 1`, old front end `cee00864…`.

## The fix

`firmware/poc/wedge_guard.h` parses `gt=NNNms` from the status tail and decides
`wedge_clock_stalled`: guest time below 10 % of wall time. `podium-emulator.c`
samples it every 2 s and restarts after 3 samples when the CPU is busy and no
frame arrived for 10 s. The log-stale rule stays as a second signal.
`firmware/poc/tests/test-wedge-guard.sh` covers the parser and the decision.

## Device run

- Before: `st pc=0f000880 cpsr=60000093 … gt=27439ms … presents 1`.
- Installed `af80b7a3…` (previous binary kept at
  `/data/podium/podium-emulator.prev`); `iridium-repair snapshot` reported
  34 tracked files.
- Restart 1: `no frame for 15746 ms while its CPU was busy (199 ticks, guest
  time +12 ms in 2000 ms); restarting the guest (restart 1 in 10 min)`.
- Restart 2: the same line at 15857 ms, `203 ticks`, `+11 ms`.
- The third boot reached the guest UI (`presents 62`), then the Settings screen
  in `settings-after-2-restarts.png`.

## Checks

- `sh firmware/poc/tests/test-wedge-guard.sh` → `PASS`.
- ARM build in the `vpod-arm` container with the `build-poc.sh` dynamic flags;
  `sha256 af80b7a30693571510e24027a23a44ce541af2770104967cbd811fbc1893d809`.
- `git diff --check` clean.

## Not verified / open

- The boot itself still wedges at the PV stub on 2 of 3 starts. The guard
  recovers the guest; T0.17 (cause) and T0.23 (rate over 10 cold starts) are
  open.
- The panel image is a framebuffer capture, not a camera frame.
- The 10-cycle gate for T0.16 was not run.
