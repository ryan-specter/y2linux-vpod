# Fill versus copy, ordered by instruction counts in one run

Date: 2026-12-10. One run of the capture command with `VPOD_NO_DIRECT=1`,
`VPOD_WATCH=0x08b0f3d8` and `VPOD_MEM_AT` on the same mount.

The watch line now carries the instruction count, so a store and a read of the
same address can be ordered inside one run. Existing fields are unchanged; the
count is appended:

```
watch wr pc 0x22000198 addr 0x08b0f3d8 size 4 -> 0x41615252 at insn 43164679
watch wr pc 0x22000198 addr 0x08b0f3d8 size 4 -> 0x41615252 at insn 45851581
watch wr pc 0x22000198 addr 0x08b0f3d8 size 4 -> 0x2020202e at insn 47315734
watch wr pc 0x082bb96c addr 0x08b0f3d8 size 1 -> 0x00000043 at insn 47319010
watch wr pc 0x22000198 addr 0x08b0f3d8 size 4 -> 0x00000000 at insn 55082253
watch wr pc 0x22000198 addr 0x08b0f3d8 size 4 -> 0x00000000 at insn 55085223
```

and the image mount's copy, in the same run:

```
mem at pc 0x082d8504 insn 55082377 r5=0x08b0f3d8
  08b0f3d8  00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00
  08b0f3e8  00 00 00 00 00 00 00 00
watch rd pc 0x082d8504 addr 0x08b0f3d8 size 1 -> 0x00000000 at insn 55082377

mem at pc 0x082d729c insn 55086345 r13=0x0beddea0
  0beddea0  00 00 ... (all 92 bytes zero)
```

## The contradiction, settled

The buffer **was** filled earlier — `0x41615252` at insn 43,164,679 and again at
45,851,581, and byte `0x43` at 47,319,010 — and then **zeroed at 55,082,253 and
55,085,223**, immediately before the copy at 55,082,377. So it is not "never
filled": it is filled by earlier work, cleared by the read path, and the read for
drive 1 leaves it cleared.

Order in one run: fill 43.1 M → 45.8 M → 47.3 M, clear 55.08 M, copy 55.08 M,
validate 55.09 M.

## Named cause

The block read for drive 1 clears its destination and returns success without a
fill: no ATA command is issued in that window and `0x835be00(1, 0, 0x08b0f3d8, 1)`
is entered. The media volume takes the same code and comes back with its boot
sector because its device has a backing read; the image's does not.

## Claims overturned

- "The buffer is never filled." Wrong: it is filled earlier in the run and then
  cleared.
- "The read buffer holds `0x41615252` at the copy." Wrong: that value is from
  insn 43-46 M, before the clear.
- "The image's device returns an *unfilled* page." More precise: it returns a
  page that the read path itself cleared and never filled.
