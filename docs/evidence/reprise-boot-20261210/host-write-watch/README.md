# The drive-identity writer, found with the write watch, and a correction

Date: 2026-12-10. Command: the existing capture run with `VPOD_NO_DIRECT=1` and
`VPOD_WATCH` (both instruments already exist in this tree; no new code). All
values are printed by the runner.

## The instrument was not missing

The previous pass said a DRAM write watch had to be built. It already exists:
`VPOD_WATCH` sees guest DRAM when `VPOD_NO_DIRECT=1` is set, and `cpu.c` also
carries `WATCH_WRITE=start-end` (armed by `mprotect` on every DRAM alias, logging
pc, insn, offset and value). Both are the other session's uncommitted work; this
pass only used them.

Armed on the four identity/type slots of drive 0's record at `0x08aee060`
(`+0x08` = `0x08aee068`, `+0x100` = `0x08aee160`) plus drive 1's at
`0x08aee25c`, the run printed 41 store lines. The only non-zero ones are:

```
watch wr pc 0x082bb96c addr 0x08aee068 size 1 -> 0x00000049   'I'
watch wr pc 0x082bb96c addr 0x08aee069 size 1 -> 0x00000050   'P'
watch wr pc 0x082bb96c addr 0x08aee06a size 1 -> 0x0000004f   'O'
watch wr pc 0x082bb96c addr 0x08aee06b size 1 -> 0x00000044   'D'
```

So the routine that writes `"IPOD"` is the byte-copy loop inside `0x82bb960`
(the store is at `0x82bb96c`), reached from `0x82d8518`:

```
82d8504  ldrb r0,[r5]            ; first byte of the device's read buffer
82d8510  strb r0,[r4]
82d8514  add  r0,r4,#1
82d8518  bl   0x82bb960          ; copy 8 bytes from buffer+3 to record+1
```

The identity is therefore **copied out of the device's own read buffer**, not
written from a constant. `0x08aee068` is that copy's last four bytes for drive 0,
which is why the value `444f5049` appears there and nowhere in the code.

## Correction: the record the mount uses is on the heap

Sampling the same two instructions at both mounts proves the copy runs in both
cases and shows where it writes:

| mount | insn | `0x82d8504` | `0x82d8518` |
|---|---|---|---|
| media volume | 26,080,658 / 26,080,672 | `r1 0be501c0` | `r0 0bede1e1 r1 08b0fe53 r2 8` |
| rsrc image | 50,925,161 / 50,925,175 | `r1 00000008` | `r0 0beddea1 r1 08b0f3db r2 8` |

The destination is `0x0beddea1` for the image and `0x0bede1e1` for the media
volume — **heap objects**, not the static table at `0x08aee060`. The earlier pass
read the static table and concluded drive 1's record was empty; that table is not
the object this mount fills. **That conclusion was wrong and is withdrawn.**

## What the image's read actually returns

Armed on the image's read buffer (`0x08b0f3d8`) the trace shows it is written from
guest code (`pc 0x22000198`, the interpreter) with `0x41615252` — the byte string
`52 52 61 41`, a volume-header signature, i.e. **real data from the image, not
zeros**. So the buffer carries content; the `0x00` that `0x82d729c` compares is
not simply an unfilled buffer, and the next measurement is the descriptor that
`0x82d84ac` builds from it (`[sp]`..`[sp+0x5c]`) against this buffer.

No value was forced and `firmware/runner/` is unchanged by this pass.
