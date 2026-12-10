# Descriptor bytes vs buffer bytes, both mounts, in one run

Date: 2026-12-10. Command: the existing capture run plus one new opt-in
instrument, `VPOD_MEM_AT` (see below). No value is forced and no block is patched.

## The instrument

`VPOD_MEM_AT=<pc>[@<insn>]:<reg>:<len>[;...]` prints `<len>` bytes of guest memory
at the address held in register `<reg>`, the first time the guest reaches `<pc>`
at or after `<insn>`. It exists because the object under test lives on the
caller's stack: a fixed address (`VPOD_PC_DUMP`) cannot name it. It is appended to
`classic.c`, reads state only, and does nothing unless the variable is set.

## Media volume mount (control)

```
mem at pc 0x082d8504 insn 28970312 r5=0x08b0fe50 len 0x18
  08b0fe50  eb 58 90 6d 6b 66 73 2e 66 61 74 00 02 01 20 00
  08b0fe60  02 00 00 00 00 f8 00 00

mem at pc 0x082d729c insn 28973251 r13=0x0bede1e0 len 0x5c
  0bede1e0  eb 6d 6b 66 73 2e 66 61 74 00 00 02 01 00 20 00
  0bede1f0  02 00 00 00 00 00 f8 00 00 00 20 00 10 00 00 00
  0bede200  10 00 00 00 00 00 08 00 c1 0f 00 00 c1 0f 29 00
  0bede210  00 00 00 00 49 50 4f 44 20 20 20 20 20 20 20 00
  0bede220  00 00 00 00 00 00 00 00 00 00 00 00 02 00 00 00
  0bede230  01 00 06 00 00 00 00 00 9b 39 00 00
```

The read buffer holds the volume's real boot sector (`EB`, OEM `mkfs.fat`), the
descriptor carries the boot signature in byte 0, the OEM string from byte 1, the
BPB fields, and the volume label `IPOD` at `+0x30`. This is the path that works.

## The image mount, same run

```
mem at pc 0x082d8504 insn 55058566 r5=0x08b0f3d8 len 0x18
  08b0f3d8  00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
  08b0f3e8  00 00 00 00 00 00 00 00

mem at pc 0x082d729c insn 55061536 r13=0x0beddea0 len 0x5c
  0beddea0  00 00 ... (all 92 bytes zero)
```

and the call's result at `0x82d7290` is `r0 00000001` — the read reported success.

So the descriptor is not a wrong value carried in from a good block, and it is not
a stale buffer read before a later fill: **the source buffer is already zeros at
the moment of the copy**, and the block read that fills it claimed success.

## The block reader is entered and never touches the disk

```
sample pc 0x0835be00 insn 55055434 r0 00000001 r1 00000000 r2 08b0f3d8 r3 00000001
sample pc 0x0835be00 insn 55058566 r0 00000001 r1 00000000 r2 08b0f3d8 r3 00000001
```

`0x835be00(drive 1, LBA 0, buf 0x08b0f3d8, 1)` is called for the image, twice, and
`VPOD_ATA_TRACE` shows no ATA command anywhere in that window. The block reader is
therefore entered and answers from an empty page of the guest block cache.

**Correction:** the previous note said `0x835be00` had no sample in the image's
window. That was a `VPOD_SAMPLE` artifact — the instrument prints at most four
hits per address, and the media mount had consumed them. With an `@insn` gate the
call is plainly there. Withdrawn.

## Named cause

The image's device object has **no backing store**: a block read on it is answered
from an empty cache page, so the mount sees zeros and the `0xE9`/`0xEB` test at
`0x82d72a0` fails. It is not a value we can correct in the image, the builder or
SysInfo — the disk is never asked for the block.

The remaining step is the guest call that attaches a block device to the image
registry entry produced by `0x80718e8` -> `0x813f82c`. Note the identifiers the
trace prints on that route: the registration is called with `r1 = r9 = 2`, while
the start call `0x80e4694` is given `r0 = r6 = 4` and the mount then works with
drive index 1. Naming which of those is the device identity, and the call that
registers it, is the next measurement — no edit is justified until one of those
numbers is shown to be the one the cache keys on.

## Reconciling the zeros with `0x41615252`

The two observations come from **different runs** and neither run printed both
facts with a timestamp, so they cannot be ordered yet:

- Run A (`VPOD_MEM_AT`, this pass): at the copy, `0x82d8504` insn 55,058,566,
  buffer `0x08b0f3d8` = 24 zero bytes, and the descriptor built from it is 92
  zero bytes.
- Run B (`VPOD_WATCH=0x08b0f3d8`, earlier pass): a store of `0x41615252` to
  `0x08b0f3d8` from pc `0x22000198`. **The watch prints no instruction count**,
  so it does not say whether that store happened before or after Run A's copy.

What is settled by printed bytes: at the moment of the copy the buffer is zeros;
the block read that should fill it reported success and issued no ATA command.
What is not settled: whether `0x41615252` is a later reuse of the same heap block
by another layer, or a fill that happened in the other run only. Deciding it needs
the watch's line to carry the instruction count.

`VPOD_WATCH`'s log line is produced in `cpu.c`, which the other session holds
uncommitted; adding an instruction count to it is a two-line change to their hunk,
and this pass does not touch that file. **Blocker, named:** an insn-stamped
`VPOD_WATCH` line (or the same watch reimplemented in a new file) is what settles
this, and it is not something to guess at.
