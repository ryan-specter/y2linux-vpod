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

## The abort path, made executable (2026-12-10, second pass)

Two model defects are now named from printed values, and a repeatable check was
added. The check cannot run yet because another session's edit left
`s5l8702.c:837` uncompilable (`‘hst’ undeclared`), so nothing here is claimed as
verified.

**Defect 1, printed.** An unmapped read logged `s5l8702: unmapped read
0x3f000000` and `s5l8702_mem_read()` still returned 0, so the guest was handed a
zero where this SoC raises a data abort. Both `s5l8702_mem_read()` and
`s5l8702_mem_write()` now return -1 after `note_unmapped()` records the fault,
which is what makes the guest's own null-pointer read abort instead of silently
continuing with 0.

**Defect 2, printed.** `cp15_fsr[2]`/`cp15_far[2]` were read by `MRC` and written
nowhere, so the panic screen printed `DFAR 00000000` and `DFSR 00000000`.
`note_unmapped()` now writes `far[0] = addr` and `fsr[0]` = `0x805` for a write or
`0x5` for a read.

**The check.** `firmware/poc/tests/test-s5l8702.c` now provokes a refused guest
access, then reads the fault state back through the guest's own `MRC` path and
asserts `DFAR` equals the refused address and `DFSR` carries the right WnR bit.
Its output line names the address, so a regression cannot pass silently.

**Where it stands.** `page 0 is served on this host`, so the panic address `0x28`
does not fault here; the first refused window the check finds is `0x3f000000`.
The last full value it printed was
`s5l8702: refused 3f000000, DFAR read 00000000, DFSR read 00000000`, which means
the CP15 read still does not return what `note_unmapped()` stored - an open
defect, either in the `MRC` encoding the check uses (`c6,c0` read as `0xee106f10`
versus `0xee060f10`) or in the handler's op1 decode. That is the next thing to
settle, and it is exactly why the check exists.

## Third pass: the store is proven, the readback is not (2026-12-10)

Measured with the new print inside `note_unmapped()`, in the unit-test binary
(commit of the test file below; `s5l8702.c` hunks are still unstaged because the
file carries another session's `VPOD_USB_HOST` work):

```
s5l8702: fault state DFAR 0x3f000000 DFSR 0x00000005 (read)
s5l8702: refused 3f000000; c6 op1=0 -> 00000000, c5 op1=0 -> 00000000; c6 op1=1 -> 00000000
main: Assertion `a6.r[0] == refused || fc.r[0] == refused' failed.
```

So the **storage half works**: the fault state holds `DFAR 0x3f000000` and
`DSFR 0x00000005` (translation fault, section, read) at the moment the machine
refuses the access. The **read half does not**: the same values read back through
the guest's `MRC` path are zero, and there is no `unhandled CP15` line, so the
handler is taking a different case than the check expects.

Worked out by hand from the handler's own decode -
`crn = (insn >> 16) & 15`, `rt = (insn >> 12) & 15`:

| word | nibbles 3:2 (bits 19:16, 15:12) | means |
| --- | --- | --- |
| `0xEE106F10` | `0`,`6` | `crn=0`, `rt=6` - the ID register into r6, not DFAR |
| `0xEE060F10` | `6`,`0` | `crn=6`, `rt=0` - the DFAR read the check wants |
| `0xEE050F10` | `5`,`0` | `crn=5`, `rt=0` - the DFSR read |

The check already tries `0xEE060F10`/`0xEE050F10` and still sees zero, so the
mismatch is in the handler's tail (how `reg` reaches `c->r[rt]` when `read` is
set), not only in the encoding. **That is the one open defect blocking the green
test**, and the check now pins it: it prints every value it reads and fails with
the address it faulted on.

## What has been proven and what is still claimed

Proven this pass: the refusal path stores the true address and status
(`fault state DFAR 0x3f000000 DFSR 0x00000005 (read)`), an unmapped read is no
longer reported as success, and `tools/test-classic-ui` still passes. Not proven:
the guest reading those values back, and therefore the boot panic itself. No
claim is made that the boot gets past `0x0817b444` - it is unchanged on this host
because page 0 is served here, so that abort cannot be reproduced by a null read.
