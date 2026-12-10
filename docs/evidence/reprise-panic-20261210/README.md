# The boot panic on the vPod guest, read from the screen

Date: 2026-12-10. Photograph of the Y2 panel while the retail body runs under the
vPod compatibility layer: `panic-20261210.webp`. The panel is 320x240 and the
photograph is a camera image, so glyph edges differ from the guest's own frame;
the digits are legible and are what is quoted here.

## What the screen says

```
OS PANIC / DATA ABORT
PC 0817B444   EXLR 0817B44C   DFAR 00000000   DFSR 00000000
CPSR 60000013 SPSR 20000013   HEAP FREE 10685560 OF 54292448
R0 00000000  R1 00000000  R2 00000000  R3 00000000
R4 0873D290  R5 0BE63D90  R6 00000080  R7 00000001
R8 0DAD0DFA  R9 087F4310  R10 0BEBE1C0 R11 0DAD0E21  R12 0E5E3A98
```

## What those bytes mean, from the guest's own code

`firmware/.cache/classic/dis.txt` at the printed PC:

```
817b440: ldr r1, [r0]
817b444: ldr r1, [r1, #40]      <- PC
817b448: blx r1
817b44c: movs r4, r0            <- EXLR = PC + 8
```

`EXLR = 0x0817B44C` is exactly the faulting PC plus 8, which is what the ARM
abort entry leaves in LR for `SUBS PC, LR, #8`. So the load at `0x0817B444` is the
one that faulted, and `R1 = 00000000` makes its address `0 + 40` = **0x28**.

## The named cause of `DFAR 00000000` and `DFSR 00000000`

Real ARM never leaves both at zero for a data abort. In this tree they are
read-only: `firmware/runner/s5l8702.c` declares `cp15_fsr[2]`/`cp15_far[2]`
(lines 202-203), exposes them to `MRC` (lines 1194-1195), and **writes them
nowhere** - so the guest reads the zeroes they are initialised with, and the one
value the panic screen exists to show, the faulting address, is thrown away.

## The fix, cited to that printed value

`note_unmapped()` in `s5l8702.c` is the single place the machine refuses a guest
access. It now records the fault there:

```c
s5l.cp15_far[0] = addr;
s5l.cp15_fsr[0] = is_write ? 0x00000805u : 0x00000005u;
```

`0b00101` is DFSR's "translation fault, section", with WnR (bit 11) set for a
write, which is what an access with no device behind it is. The demand for this
edit is the printed pair `DFAR 00000000 / DFSR 00000000` against a fault that
provably has an address (0x28 from `R1`).

## What this run shows and does not show

`tools/test-classic-ui` still passes on this host after the change: frame at
837,761,397 instructions, 339 sampled colours, 406 exact colours.

**Not exercised here:** the host run takes **zero** unmapped accesses
(`grep -c unmapped` = 0 in its log), so it never walks the path this fix
fills and it does not reproduce the panic. The player's deployed runner is also a
different build (its md5 was recorded as `91afdd75…` against this tree's
`6d416c50…`). Seeing `DFAR 00000028` on the panel therefore needs either the fix
deployed to the player, or a guest action here that dereferences null - both are
outside this pass.
