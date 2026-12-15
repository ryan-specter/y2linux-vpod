# RepriseOS recovery, 2026-12-13

The guest on the player stopped reaching a menu. The runner log ended with a
software reset and a fault, and the panel stayed on the selector's last frame.

## What the log showed

```
s5l8702: reset 1 requested (watchdog cleared, 0x3c500050 <= 0xAA5)
s5l8702: reset 1 applied: boot entry 0x08000000, RAM preserved
runner: the guest is back at its boot entry after a software reset
s5l8702: unmapped write 0xfffff
FATAL: instruction cannot execute (sig=11 addr=00000000 pc=0802dd40 insn=e92d5fff)
 r0=00000000 ... r13=00000000 r15=0802dd40
```

`e92d5fff` is a `push {r0-r4, r6-r12, lr}` and `r13` was zero, so the fault
was the stack store. The guest had asked for a reboot; the old runtime jumped
back to 0x08000000 with RAM preserved instead of restarting the machine.

## Root cause

`/data/podium/guest/runner-y2` was an old 893128-byte build, md5
`7f94437bf00851bef6ca01ef7401c7bd`. Its strings still carried
`reset %d applied: boot entry 0x%08x, RAM preserved`. The source had already
moved to `mach_request_reboot()` (exit status 75), and the front end already
handled 75 by clearing the snapshot and starting the guest cold, but the fixed
runner had never been copied to the path the front end starts.

The crash is the same one the source comment at `s5l8702.c:870` records from
2026-12-12, so the runtime fix was known; only the deployed binary was stale.

## Fix

- Backed up the three runner copies, the front end and the crash log to
  `/data/podium/backup-20261213-1218` on the player.
- Installed the current runner md5 `1d14bc03cd5a7a026bea44ea210b7d56` at
  `/data/podium/guest/runner-y2`, `/data/podium/runner-y2` and
  `/usr/share/podium/seed/podium/guest/runner-y2`.
- Installed the current front end md5 `7c93c2329cab888f1660525f84391f73` at
  `/usr/bin/podium-emulator`.
- Created `/data/podium/keep-awake`, so the front end forces the panel on for
  a capture session.
- `firmware/poc/tests/test-wheel-direction.sh` now restores the `.prev-wd`
  runner and front end on exit instead of leaving its diagnostic builds in the
  normal slots.

## Evidence

| file | what it shows |
| --- | --- |
| `menu-before.png` | the panel at the Classic main menu, Music selected |
| `menu-after.png` | one `e` (wheel step) moved the selection to Videos and the right pane followed |
| `menu-final.png` | one `q` returned the selection to Music |
| `camera-final.jpg` | the camera's view of the lit player screen at 12:17 UTC |

The guest was still running at 12:17 UTC: `podium-emulator` pid 8793,
`runner-y2` pid 9116, 201 presented frames, no `FATAL` line in the current
runner log, cpu-thermal 44.5 C and 45.6 C. The backlight reading was 3 (the
guest's own dim setting); the keep-awake force had already re-lit it from 0.

## Checks

- `test-s5l8702` PASS in the `vpod-arm` Linux container; its output includes
  `s5l8702: software reset requested (watchdog cleared, 0x3c500050 <= 0xAA5)`.
- `test-wheel-pad` ok.
- `sh -n firmware/poc/tests/test-wheel-direction.sh` ok.

Not verified: a real guest-initiated reset after the fix (none was triggered),
and the test script's restore path on the player (it needs a full wheel run,
which would stop this guest).
