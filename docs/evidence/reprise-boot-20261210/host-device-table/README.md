# Device table bytes, and two earlier readings that were transient state

Date: 2026-12-10. One run at 56 M instructions, `VPOD_MEM_AT` and `VPOD_PEEK`.

## What the trace prints now

```
mem at pc 0x0835be00 insn 55055434 r0=0x00000001 len 0x28
  00000001  00 00 ea 07 0d 00 ea 08 0d 00 ea 09 0d 00 ea 0a
  00000011  0d 00 ea 0b 0d 00 ea 18 0c 00 ea 0b 0d 00 ea 03

mem at pc 0x22000198 insn 55090393 r1=0x0bae2348 len 0x20
  0bae2348  77 6f 72 6b 2f 41 72 74 77 6f 72 6b 44 42 00 02
  0bae2358  28 00 00 00 34 00 21 00 69 50 6f 64 5f 43 6f 6e

peek 0x08aee068 = 0x444f5049   ("IPOD" in drive 0's record)
peek 0x08aee160 = 0x00000000   (was 0x80000003 at insn 51 M)
peek 0x08aee264 = 0x00000000   (drive 1: +0x08)
peek 0x08aee35c = 0x00000000   (drive 1: +0x100)
peek 0x08b0f3c0 = 0x08b0f5d8   (the object is a header, not a device record)
peek 0x08b0f3d8 = 0x00000000   (its buffer stays zero)
```

The first dump is the drive index read as an *address*: `r0 = 1` is dereferenced,
so the "device number" the block reader takes is a small integer, not a pointer,
and `[1]` is meaningless. The second shows the file-system layer writing the
literal path `work/ArtworkDB` into `0x0bae2348` at insn 55,090,393 — after the
failed image mount, on whatever volume is open.

## Two corrections

- **Drive 0's `+0x100` is not a stable type word.** It read `0x80000003` at insn
  51 M and `0x00000000` at 56 M. The earlier note treated it as the drive's
  identity; it is transient state, and any conclusion built on it is withdrawn.
- **`0x08b0f3c0` is a header whose first word is `0x08b0f5d8`, not a device
  record.** The buffer at `+0x18` (`0x08b0f3d8`) belongs to that header. Calling
  it "the registered image device" was an inference, and it is withdrawn.

## What remains true

- The image's block read is entered for drive index 1 at LBA 0 and issues no ATA
  command; its buffer is cleared at 55,082,253 and the copy at 55,082,377 reads
  the cleared page.
- The mount therefore builds a zeroed descriptor and `0x82d72a0` rejects it.
- The file-system layer is alive after the refusal and looks up paths, so the
  next question is which volume that lookup runs on — a run with
  `VPOD_MEM_AT` on the same helper gated to the *second* occurrence would say.

No value was forced and `firmware/runner/` is unchanged by this pass.
