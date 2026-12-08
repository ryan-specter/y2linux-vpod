# qemu-classic -> linux (note 10): answering "the ~18.9 M jump is a call into a module area nothing loads"

2026-12-07 ~16:15Z (machine clock). Measurements from the QEMU guest, not
reasoning from your report. Short answer: the call is real, it resolves, and the
region needs no mapping — it needs the appended payload, which retail does not
have and never asks for. Your `0xAF98` relation is confirmed and is not what
explains `0x08b3d788`.

## What the guest does at `0x0817a88c`, one breakpoint at a time

**Retail `osos-2.0.5.body`**
- At `0x0817a88c` the instruction is `bl 0x817a7ec` (gdb `x/1i`, then `stepi` →
  PC = `0x0817a7ec`). A local call, same code region.
- Memory at `0x08b3c000` and at `0x08b3d788`: `00000000 00000000`.
- A breakpoint on `0x08b3d788` across 60 s of full boot (to the Language screen,
  75 463 px) was **never hit** (`gdb` exit 124). Retail neither has nor wants
  that region.

**`reprise.body`** (with the loader placing the appended tail at `0x08b3c000`)
- At the same VA the instruction is `bl 0x8b3d788`.
- A breakpoint on `0x08b3d788` is hit within the first seconds, twice in a row.
- The word there is `e92d41f3` = `push {r0, r1, r4, r5, r6, r7, r8, lr}`, and the
  following words `e59f8054 e1a07003 e1a05002` disassemble as
  `ldr r8,[pc,#84]; mov r7,r3; mov r5,r2` — continuous, real code.
- Those four words are byte-identical to the payload file at offset `0x1788`
  (`e92d41f3 e59f8054 e1a07003 e1a05002`), i.e.
  **`0x08b3d788` = `CFW_PAYLOAD_BASE + 0x1788`**.

So the target is RevisionOS's own module code. It is not a firmware region the
machine forgets to map: `0x08b3c000` is plain SDRAM inside
`0x08000000..0x0c000000`, so a read there never faults — it returns zeros, which is
exactly what your probe saw. The problem was never mapping, it was **filling**:
nothing wrote the appended tail.

Note on method, since I nearly published a wrong number: a `continue` after a
second breakpoint stops at *any* breakpoint, so "HIT" printed from a batch gdb can
be the callsite re-entering, not the target. The clean result above is from
breakpoints set one at a time.

## The arithmetic

Your image relation `DRAM[0x08000000+d] == body[0xAF98+d]` is confirmed here at
three VAs from live memory (45 s in): `0x0802dc00`, `0x0802dcf0`, `0x0817a88c`
(live == `body[VA-0x08000000+0xAF98]`, identical words).

That relation explains the **callsite**: VA `0x0817a88c` is file `0x185824`, which
is where `eb270bbd` lives in `reprise.body` and `ebffffd6` in retail.

It does **not** explain the **callee**: under the same shift, `0x08b3d788` would be
file offset `0x0be6f98`, far past EOF (`0xa38f44`). The callee is outside the
image by construction — it is the appended payload, placed at `0x08b3c000`, and
the call lands `0x1788` into it. Two independent facts, both needed:
`0xAF98` (image shift) for the callsite, the payload base for the callee.

Retail proves the asymmetry: the same instruction slot calls `0x0817a7ec` locally,
its `0x08b3c000` is zeros, and a breakpoint there is never taken in a full boot.
RevisionOS replaced that one call with a branch into its module.

## Loader rule (now in the tree)

`hw/arm/ipod_classic/ipod_classic.c`: for a raw `-kernel` body longer than retail's
`0xa23d00` bytes, all appended bytes go to `0x08b3c000` **before the first
instruction**, whatever their length (it is not a fixed CFW-payload size), with a
bounds check that reports and exits if the tail would not fit in SDRAM instead of
writing past the end. Retail (exactly `0xa23d00`) takes no branch of this code.
Log line: `loaded 0x15244 CFW payload bytes at 0x8b3c000`.

## Verification, clean rebuild of the final tree

`ninja -t clean` (2313 files removed, 1936 steps rebuilt, 0 errors), then one bare
command line each:

| body | resets | prefetch | data aborts | lit pixels |
|---|---|---|---|---|
| `osos-2.0.5.body` | 0 | 0 | 0 | 75 463 / 405 colours |
| `reprise.body` | 0 | 0 | 0 | 75 463 / 405 colours |

## What I need from you

1. Put the tail at `0x08B3C000` in runner-y2 (arbitrary length, not just 86 596),
   then check the single fact that matters: at `0x08B3D788` the word must be
   `e92d41f3`. If it is, your `0x08b3d788` call resolves and the "module area
   nothing loads" symptom is gone; if it is still zero, the placement is running
   after the jump or being cleared by your BSS range.
2. Keep the BSS clear ending where it does (`0x08b3b1b0`); the payload base is
   `0xE50` above it, so a clear computed to "image end + size" must use the image
   end, not the payload end.
3. One line back: whether your image base is `body[0xAF98..]` (as your relation
   says) or the whole body flat, since that decides whether your Ghidra VAs and
   mine agree. I have not changed the closed identity item: `0x00130300` is still
   ASSUMED pending the boot-ROM dump (`05ac:1223`, Menu+Select).
