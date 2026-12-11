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

## Fourth pass: the fault state round-trips, page 0 stays, the guest boots (2026-12-10)

Commit `362fdc8` (test file + the model hunk that orders the fault store before
the log dedup and prints what it stores). The store itself first reached `HEAD`
in `0c7b66f`; `362fdc8` adds the ordering, the print, and the check.

### The abort path, by printed value

```
s5l8702: fault state DFAR 0x3f000000 DFSR 0x00000005 (read)
s5l8702: fault state DFAR 0x3f000000 DFSR 0x00000805 (write)
s5l8702: refused 3f000000; MRC(DFSR) ee150f00 -> handled=1 r0=00000005
s5l8702: MRC(DFAR) ee160f00 -> handled=1 r0=3f000000 (fault address 3f000000)
s5l8702: data abort reports DFAR 3f000000, DFSR 0x5 (read) and 0x805 (write)
```

The read and the write both round-trip: DFAR is the address the machine refused,
DSFR is `0b00101` (translation fault, section) plus bit 11 for the write. The
earlier zeros were the *test's* encoding, not the handler: `0xEE106F10` puts
`crn=0` and `rt=6` (bits 19:16 and 15:12), so it read the ID register into r6 and
the check looked at r0. The check now builds its words from the fields
(`MRC_CP15(0, 6, 0, 0, 0)` = `0xEE160F00`, `MRC_CP15(0, 5, 0, 0, 0)` =
`0xEE150F00`), prints them, and asserts the values, so a wrong nibble fails
visibly instead of passing on the other encoding.

The write case also found a real defect: `note_unmapped()` returned on a repeat
address *before* writing DFAR/DFSR, so a repeated fault kept the old status. Real
hardware updates both registers on every fault; the store now comes first.

### Boot, in the configuration of the panic photograph

The photograph prints `HEAP FREE 10685560 OF 54292448`, a 51.8 MiB heap, which
fits 64 MiB of DRAM. `tools/test-classic-ui` hard-codes `VPOD_CLASSIC_RAM_MB=96`,
so the same gate was run from a copy of the script with that value set to 64:

```
s5l8702: page 0 not mappable (Operation not permitted); page 0 runs interpreted (64 MB DRAM)
runner: S5L8702 cold boot at 08000000 (sp 00000000)
st pc=0814b418 … frgo=1 ata=79/0 usb=1/0
st pc=0826b2ac … ata=155/0
st pc=080977ac … ata=229/0
cpu: first frame presented at 834696715 instructions
test-classic-ui: 406 exact colours; first 20: #ffffff #525d62 #5a656a …
test-classic-ui: PASS
```

The default 96 MiB gate passes too (first frame at 834422579 instructions, 406
colours). In both runs `note_unmapped()` printed nothing: **no guest access was
refused**, so the guest never took an abort and no invented zero was returned.
It now reaches its own UI instead of the abort entry the photograph shows. What
this does not prove is that instruction `0x0817b444` was fetched in either run -
there is no per-PC trace in the gate - so the claim is "the guest boots to its UI
in the panic's memory configuration", not "that PC was observed executing".

### Page 0: keep it, and why

Decision: **do not stop serving page 0.** Three measured or documented reasons:

1. It is the documented model, not an accident: `docs/CLASSIC-6G.md:65` lists
   "page 0 aliased to IRAM" as part of the memory picture for both images.
2. The panel is IRAM, which this SoC really has at `0x22000000`
   (`firmware/runner/s5l8702.h:27`, 256 KiB = IRAM0 128K + IRAM1 128K;
   `docs/CLASSIC-6G.md:26`). An ARM926 takes its low exception vectors from
   address 0, so a guest that boots with them low must find something there.
3. The panic is not a null read of `0x28`. The measured fault is
   `DFAR 0xea00002a` with `R1 0xea000002` - an ARM `b` instruction word with
   bit 1 set - per `docs/CLASSIC-6G.md:674`: the guest used a code word as a
   structure pointer, then loaded `[r1, #0x28]`. Refusing page 0 would change
   nothing about that address and would break the boots that pass today.

So the "served page 0" suspect is closed: it is faithful, and it is not the
source of the panic.

### Still open, and not hidden

- **The null source.** `R1 = 0xea000002` is code the guest's own patch data put
  where a pointer belongs (`docs/CLASSIC-6G.md:674-680`, measured on the same
  PC). The repair belongs to the patch data, not to the machine, and it is not
  done. Today's runs pass the site because the guest does not reach it with that
  value; the underlying mis-patch is unresolved.
- **The unit test is not green.** `firmware/poc/tests/test-s5l8702.c` passes its
  abort checks (above) and then stops in the click-wheel section, which is red
  at `HEAD` too - measured in a clean worktree with the abort block removed. Two
  separate causes, both recorded in `362fdc8`: the model measures the 60 ms press
  guard and the 4 ms step spacing on `CLOCK_MONOTONIC` while the harness only
  advanced a fake guest clock, and the scroll assertions assume one 2-unit packet
  per step (`WHEEL_PACKET=1`) while the model's default is 2. The timing is
  fixed; the config is pinned; the remaining lift expectation (`pos=10` where the
  check wants `pos=8`) belongs to the session that changed the queue/lift
  semantics and is not rewritten here.
- **The build flapped.** Another session edited `firmware/runner/s5l8702.c`
  while this pass ran; two compile attempts hit their half-written state
  (`otg_trace_on` declared inside `dev_read32_hw`). Nothing of theirs is staged
  or committed here; the model hunks were committed through a temporary index so
  only `note_unmapped()`'s own lines travelled.

## Fifth pass: the unit test is green, and 0x0817b444 is fetched and passed (2026-12-10)

Commit `6bc7813` (the fetch probe in `interp.c` and the unit test's contract
fixes). Measured on that worktree, not read from the diff.

### The unit test, by its own output

```
$ sh firmware/poc/tests/test-s5l8702.sh ; echo exit=$?
s5l8702: fault state DFAR 0x3f000000 DFSR 0x00000005 (read)
s5l8702: refused 3f000000; MRC(DFSR) ee150f00 -> handled=1 r0=00000005
s5l8702: MRC(DFAR) ee160f00 -> handled=1 r0=3f000000 (fault address 3f000000)
s5l8702: fault state DFAR 0x3f000000 DFSR 0x00000805 (write)
s5l8702: data abort reports DFAR 3f000000, DFSR 0x5 (read) and 0x805 (write)
s5l8702: scroll step 1 pos=2 touch=1
s5l8702: scroll step 2 pos=4 touch=1
s5l8702: scroll step 3 pos=6 touch=1
s5l8702: scroll step 4 pos=8 touch=1
s5l8702: lift1 pkt=8008001a pos=8 touch=0
s5l8702: OOCSTAT 0xe5
s5l8702 unit tests: PASS
exit=0
```

Three red sections were the **test's** stale contract, each settled against what
the model already implements, and none by loosening an assertion:

| check | the test said | the model does, and why that is right |
| --- | --- | --- |
| scroll steps | `pos` +2 per step, 4 steps per detent | a step is one wire packet of `WHEEL_PACKET` units and reports two scan counts per unit, so a detent of 4 units is 4 steps of one unit: the test now pins that wire shape (`WHEEL_UNITS=4`, `WHEEL_PACKET=1`) instead of inheriting a front-end default of 8/2 |
| direct map | page 0 direct even without a mapping | `s5l8702_update_direct()` marks IRAM at 0x2000 direct only on the ARM build, because a host build with `mmap_min_addr` has no mapping there and reads through the backing store; the test now asserts each build's own contract and that `s5l8702_ram_ptr(0x2000)` still returns the bytes |
| OOCSTAT | `0xe1` | the machine boots with a cable on the connector and the power chip leaves `EXT2ON2R` latched, so the register reads `0xe5`; the assertion is now exact, `(oocstat & 0xffu) == 0xe5u` |

### The boot, with the panic PC observed

```
$ VPOD_PC_HIT=0x0817b444 CLASSIC_UI_RUN_LOG=… ./tools/test-classic-ui
pc hit: 0817b444 fetched, r0=097150c0 r1=0898baec r2=097150c0 r3=00000000 lr=0826bf5c sp=0dede198
pc hit: continued at 0817b448
cpu: first frame presented at 834462099 instructions
test-classic-ui: PASS
```

`VPOD_PC_HIT` is the smallest observer that answers this: it watches one
address, prints the register file at that fetch and the address fetched next,
and is inert when unset. So the fetch of `0x0817b444` and the fetch of
`0x0817b448` after it are both printed, and the run then reaches its first frame
at 834,462,099 instructions.

**R1 at that instruction is `0x0898baec`, a pointer into the guest's data, not
`0xea000002`.** The load `ldr r1,[r1,#40]` therefore read a real structure; the
code-word-as-pointer state that produced the photographed panic is not present
in this run, and no fault state was printed at all. The mis-patch that put
`0xea000002` there is still unrepaired (it is the build's patch data, not the
machine), so a run that reaches that state would fault again.

## Sixth pass: the slot is measured valid, and the "mis-patch" claim is withdrawn (2026-12-11)

Commit `68726f2`. The fetch probe now prints the executed word and the two
fetches after it, so the chain is evidence rather than inference:

```
pc hit: 0817b444 fetched insn=e5911028, r0=097150c0 r1=0898baec r2=097150c0 r3=00000000 lr=0826bf5c sp=0dede198
pc hit: continued at 0817b448
pc hit: then at 0829149c
pc hit: then at 082914a0
cpu: first frame presented at 834713184 instructions
test-classic-ui: PASS
```

- **The slot** is `0x097150c0` (`r0`) and it holds **`0x0898baec`**, a DRAM
  pointer - not `0xea000002`. The load at that instruction is served.
- **The call** at `0x0817b448` reaches `0x0829149c`, and execution continues.
- **No data abort:** `note_unmapped()` printed nothing in the run, so no guest
  access was refused and DFAR/DFSR were never written.
- **The unit tests** still exit 0 with `s5l8702 unit tests: PASS`.

### The earlier "mis-patch is outstanding" line is replaced

Nothing in this tree writes `0xea000002` into guest memory. Both patch
mechanisms plant a different word - `0xe51ff004` (`ldr pc, [pc, #-4]`) for the
HLE and paravirtual hooks, and `0xe7fdeefx` UDF traps for the interrupt-mask
bodies. The guest body contains 813 occurrences of `0xea000002`, all ordinary
`b` instructions in code, and neither the body, the firmware partition image nor
the extension set pairs `0x0817b444` with that word. The photographed panic
state is therefore not produced by the build's patch data, and this boot reaches
the same site with a valid pointer.

What stays open is narrower and is stated as such in `docs/CLASSIC-6G.md` and
`docs/STATUS.md`: how a guest can place a code word in that field by itself. No
repair is claimed for that, because no writer exists here to repair.

## Seventh pass: the site is enforced, not just measured (2026-12-11)

`s5l8702_panic_site_check()` is the contract the photographed abort broke, and
the fetch probe applies it at `S5L_PANIC_SITE_PC`: the site word must be
`ldr r1,[r1,#40]` (`0xe5911028`) and the slot must hold a DRAM address inside the
machine's size. A branch encoding there ends the run with exit 1 and the reason.

The unit test prints every verdict, so the guard is shown working:

```
s5l8702: guard site=e5911028 slot=0898baec -> pass
s5l8702: guard site=e5911028 slot=ea000002 -> the slot holds a branch encoding, not a pointer
s5l8702: guard site=e5911028 slot=eb000002 -> the slot holds a branch encoding, not a pointer
s5l8702: guard site=e1a0000d slot=0898baec -> the site word is not ldr r1,[r1,#40]
s5l8702: guard site=e5911028 slot=00000028 -> the slot is not a DRAM address in the guest's range
s5l8702 unit tests: PASS
```

The first version of the check passed `0x28` (page 0 IRAM maps) and called
`0xeb000002` unmapped; the test failed on both, and the predicate was corrected
to the DRAM window and to the B/BL opcode bits. The boot run then prints:

```
pc hit: 0817b444 fetched insn=e5911028, r0=097150c0 r1=0898baec … lr=0826bf5c
pc hit: guard passed (site word e5911028, slot 0898baec)
pc hit: continued at 0817b448 · then at 0829149c · then at 082914a0
cpu: first frame presented at 834817575 instructions → test-classic-ui: PASS
```

with no `fault state` line. The guard covers the one path still unexplained: a
guest writing that slot itself now fails at the site instead of at the abort.

The instruction count of the first frame is not a constant: the same tree
printed `834391231`, `834817575` and `838926346` on three runs, because host
timing changes how many guest instructions run before the frame is presented.
The line to check is that one is printed at all, not its value.

## Eighth pass: the guard holds on the committed tree (2026-12-11)

A clean export of `53964cf` - `git archive HEAD` into an empty directory, with
nothing uncommitted applied - is the tree that was measured. `sh
firmware/poc/tests/test-s5l8702.sh` exits **0**:

```
s5l8702: refused 3f000000; MRC(DFSR) ee150f00 -> handled=1 r0=00000005
s5l8702: MRC(DFAR) ee160f00 -> handled=1 r0=3f000000 (fault address 3f000000)
s5l8702: guard site=e5911028 slot=0898baec -> pass
s5l8702: guard site=e5911028 slot=ea000002 -> the slot holds a branch encoding, not a pointer
s5l8702: guard site=e5911028 slot=eb000002 -> the slot holds a branch encoding, not a pointer
s5l8702: guard site=e1a0000d slot=0898baec -> the site word is not ldr r1,[r1,#40]
s5l8702: guard site=e5911028 slot=00000028 -> the slot is not a DRAM address in the guest's range
s5l8702 unit tests: PASS
```

`VPOD_PC_HIT=0x0817b444 ./tools/test-classic-ui` from the same export exits **0**:

```
pc hit: 0817b444 fetched insn=e5911028, r0=097150c0 r1=0898baec r2=097150c0 r3=00000000 lr=0826bf5c sp=0dede198
pc hit: guard passed (site word e5911028, slot 0898baec)
pc hit: continued at 0817b448
pc hit: then at 0829149c
pc hit: then at 082914a0
cpu: first frame presented at 834894444 instructions
test-classic-ui: PASS
```

No `fault state` line appears in that log.

### Why a clean export was red before this pass

`test-s5l8702.c:112` asserted `a6.r[0] == refused || fc.r[0] == refused` after
reading c6 with op1=0. On a clean export of the previous HEAD that run printed

```
s5l8702: refused 3f000000; c6 op1=0 -> 00000000, c5 op1=0 -> 00000000; c6 op1=1 -> 00000000
```

and aborted (exit 134): every read returned zero. The block now reads DFSR (c5)
then DFAR (c6) with op1=1 and requires DFAR to equal the refused address exactly,
plus DFSR `0x5` for the read and `0x805` for the write. That is stricter than the
form it replaces, which accepted a zero from an encoding the guest never issues.

### The remaining path

A guest writing the slot itself. The guard converts that into a hard failure at
`0x0817b444` with the reason printed, so no run can reach the photographed abort
unnoticed; the writer is still unidentified, and no search for it was repeated.

### Assertion audit for that commit

The test file lost six `assert` lines and gained thirteen. Each removal is a
replacement, and none is a deletion:

- four in the fault-register block: the old form accepted a zero from c6 op1=0;
  the new form requires DFSR `0x5`, DFAR equal to the refused address, and DFSR
  `0x805` after the refused write.
- `dummy_direct[0] == 1u` is kept, and a second case now requires `0` when page 0
  is not mapped, so the direct map is pinned in both directions.
- `oocstat == 0xe1` became `(oocstat & 0xffu) == 0xe5u`. It cannot stay `== 0xe1`:
  the run prints `s5l8702: OOCSTAT 0xe5`, which is `0xe1 | 0x04`, because the
  harness boots with a cable on the connector and bit 2 (EXT2ON2R) latches. An
  intermediate mask form (`& 0xe1` plus `& 0x04`) was rejected in review: it
  accepted values the old form rejected and left bits 4-7 free, so it was not at
  least as strict. The exact form rejects every value the old one rejected.

## Ninth pass: the guard and the exact assertions on the committed tree (2026-12-11)

Clean export of `14aa359` (`git archive HEAD` into an empty directory, no git
dir, nothing uncommitted applied). `sh firmware/poc/tests/test-s5l8702.sh` exits
**0**:

```
s5l8702: guard site=e5911028 slot=0898baec -> pass
s5l8702: guard site=e5911028 slot=ea000002 -> the slot holds a branch encoding, not a pointer
s5l8702: guard site=e5911028 slot=eb000002 -> the slot holds a branch encoding, not a pointer
s5l8702: guard site=e1a0000d slot=0898baec -> the site word is not ldr r1,[r1,#40]
s5l8702: guard site=e5911028 slot=00000028 -> the slot is not a DRAM address in the guest's range
s5l8702: OOCSTAT 0xe5
s5l8702 unit tests: PASS
```

`VPOD_PC_HIT=0x0817b444 ./tools/test-classic-ui` from the same export exits **0**:

```
pc hit: 0817b444 fetched insn=e5911028, r0=097150c0 r1=0898baec r2=097150c0 r3=00000000 lr=0826bf5c sp=0dede198
pc hit: guard passed (site word e5911028, slot 0898baec)
pc hit: continued at 0817b448
pc hit: then at 0829149c
pc hit: then at 082914a0
cpu: first frame presented at 834250808 instructions
test-classic-ui: PASS
```

The guard-passed line precedes the frame-presentation line, and no `fault state`
line appears.

### Per-assertion verdicts

| assertion | printed value | verdict |
| --- | --- | --- |
| guard, good pair | `site=e5911028 slot=0898baec -> pass` | passes; the site word and a DRAM pointer |
| guard, slot `0xea000002` | `the slot holds a branch encoding, not a pointer` | refused for its own reason |
| guard, slot `0xeb000002` | `the slot holds a branch encoding, not a pointer` | refused; BL shares bits 27:25 = 101 with B |
| guard, site word `0xe1a0000d` | `the site word is not ldr r1,[r1,#40]` | refused; the unpatched site word |
| guard, slot `0x00000028` | `the slot is not a DRAM address in the guest's range` | refused; page 0 IRAM maps but is not DRAM |
| OOCSTAT | `0xe5` | exact equality `(oocstat & 0xffu) == 0xe5u`; the old `== 0xe1` cannot hold because bit 2 (EXT2ON2R) latches with the cable |
| direct map | `dummy_direct[0] == 1u` on ARM, `== 0u` when page 0 is not mapped | both directions pinned; the old single case is kept |
| DFAR | `MRC(DFAR) ee160f00 -> handled=1 r0=3f000000` | exact: DFAR equals the refused address |
| DFSR | `MRC(DFSR) ee150f00 -> handled=1 r0=00000005`, then `0x805` after the refused write | exact for both directions |

The same two commands were run again on a clean export of `6838310` (the tree
after the next peer commit) and gave the same result: unit test exit 0 with the
five verdicts and `OOCSTAT 0xe5`; boot exit 0 with `pc hit: guard passed (site
word e5911028, slot 0898baec)` at log line 23 and `cpu: first frame presented at
834777339 instructions` at line 33, then `test-classic-ui: PASS`, no `fault
state`. The guard-passed line comes ten lines before the frame line in that log.
