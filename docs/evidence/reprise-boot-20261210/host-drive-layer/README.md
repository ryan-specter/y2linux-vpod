# The image mount's real refusal: a boot-signature check on a block the guest never read from the disk

Date: 2026-12-10. Retail Classic 2.0.5, `--flat --bootinfo --disk
firmware/.cache/classic/disk-f.img` rebuilt by `tools/make-firmware-disk.py`.
All values below are printed by `VPOD_SAMPLE` at guest instruction counts.

## Correction to the previous pass

The previous pass reported that `0x82bcc4c` "reports not found" for drive 1. That
is wrong, and the disassembly settles it: `0x82bcc4c` is not a lookup. It reads a
word from `0x08a12da0`, adds its argument to it and returns **1**:

```
82bcc4c: ldr r3,[pc,#20]   @ r3 = 0x08a12da0
82bcc50: mov r1,r0
82bcc54: ldr r2,[r3]
82bcc58: mov r0,#1
82bcc5c: add r1,r2,r1
82bcc60: str r1,[r3]        ; r3 += argument
82bcc64: bx  lr             ; r0 = 1
```

Measured accordingly at `0x82d726c` (inside `0x82d71d8`, immediately after the
call): `r0 00000001` on **both** mounts. So the `moveq r0,#4` at `0x82d7270` is
dead code in this run, and error 4 was never the refusal.

## What the mount actually tests

`0x82d71d8(idx)` allocates or looks up a 508-byte record at
`[0x08a12d7c] + 508*idx`, zeroes it, then reads the volume's first block and
checks its first byte for the FAT boot signature:

```
82d7258  bl   0x82db604      ; returns 1
82d726c  bl   0x82bcc4c      ; returns 1 (counter, see above)
82d728c  bl   0x82d84ac      ; read first block into the 92-byte descriptor
82d7290  cmp  r0,#0
82d7294  moveq r0,#5 ; beq 0x82d7540   ; error 5 if the read fails
82d729c  ldrb r0,[sp]
82d72a0  cmp  r0,#0xe9 / cmpne r0,#0xeb
82d72a8  movne r0,#1 ; bne 0x82d7540  ; not a boot sector
```

And `0x82d84ac` starts by taking the device from a no-argument call:

```
82d84c8  bl   0x82dad54      ; current device record
82d84cc  cmp  r0,#0
82d84d4  moveq r0,#0         ; "not found" only here
```

## Measured on both mounts

| mount | insn | `0x82dad54()` | `0x82d84ac` result | first byte `[sp]` | outcome |
|---|---|---|---|---|---|
| media volume (idx 0) | 26,074,100 | a record | **1** | **0xEB** | boot sector accepted, mount proceeds |
| rsrc image (idx 1) | 50,909,785 | `0x08b0f3c0` | **1** | **0x00** | signature test fails, mount refuses |

So the device record is found, the read reports success, and the block that comes
back is **all zeros**. That is the value `0x82d8e8c` then propagates as 0, which
`0x81b3824` turns into 16 at `0x80bbad0`.

## Why the block was zeros: no drive access was made

`VPOD_ATA_TRACE=1` over 51.2 M instructions shows the last ATA commands before
and after the image mount:

```
ata: command e7 lba 0     count 256 pc 0x080b9d84 insn 47626097
ata: command 20 lba 504   count 64  pc 0x080b9d84 insn 47642884
ata: command 20 lba 187520 count 248 pc 0x080b9d84 insn 51026252   (media walk, after)
```

Between instruction 47,642,884 and 51,026,252 — the whole window that contains
the image mount at 50,909,785 — **no ATA command is issued at all**. The read was
served inside the guest's block cache.

Sampling that cache entry, `0x82bcdf0(device, lba, buffer, count)`:

```
insn 26,067,555  r0 00000000 r1 00000000 r2 08b0fe50 r3 00000001
insn 26,071,161  r0 00000000 r1 00000001 r2 08b0fe50 r3 00000001
insn 26,074,100  r0 00000000 r1 00000020 r2 08b144d0 r3 00000001
insn 26,078,760  r0 00000000 r1 00000000 r2 08b0fe50 r3 00000001
```

Every call carries **device 0**, including the image mount's own reads. The
registered image device (`0x08b0f3c0`, the handle `0x82dad54()` returns) is never
passed down: the cache is asked for device 0, whose sector 0 is the MBR (first
byte 0x00 in the image the builder writes), so `0x82d729c` reads 0x00 and the
FAT/E9/EB signature test at `0x82d72a0` fails.

## What this leaves to do, precisely

`0x82d84ac(idx)` passes `idx` (1) to `0x82bcc6c`, and by the time a read reaches
`0x82bcdf0` the device number is 0 again. The next probe is `0x82bcc6c`'s own
argument setup and the table `0x82bcdf0`/`0x82bb8ac` index by device number: the
image needs a device entry there whose blocks are `start + n`, the same way the
ATA disk's entry is. That is the guest-side record to populate, and no value has
been forced to fake it in this pass.

## Second pass: the read is skipped before 0x835be00, and the drive table says why

All numbers below are `VPOD_SAMPLE` / `VPOD_PEEK` on a 51.2 M-instruction run of
the same command.

The image's read entry, `0x82d84f8` (`bl 0x82bcc6c`), prints:

```
sample pc 0x082d84f8 insn 50598207 r0 00000001 r1 00000000 r2 08b0f3d8 r3 00000001
sample pc 0x082d84fc insn 50600586 r0 00000001 r1 00000008 ...
```

So drive 1, LBA 0, buffer `0x08b0f3d8`, one block — and `0x82bcc6c` returns
**1**, which is why `0x82d84ac` reports success. The first byte of the buffer is
still `0x00` at `0x82d729c`.

The block reader it forwards to, `0x835be00(drive, lba, buf, count)`, is sampled
only in the media mount's window (insns 26,067,555 / 26,071,161 / 26,074,100 /
26,078,760, all `r0 00000000`). **No `0x835be00` sample exists in the image's
window at 50.6 M**, so the image's request never reaches the block reader: it is
answered one level above it, in `0x82bcc6c`'s own cache step, and comes back as
zeros.

The per-drive records that cache step keys on, read out of memory at 51.2 M
(`[0x08a12d7c]` = `0x08aee060`, 508-byte entries):

| offset | drive 0 (`0x08aee060`) | drive 1 (`0x08aee25c`) |
|---|---|---|
| +0x00 | `00000001` | `00000000` |
| +0x04 | `00000000` | `00000000` |
| +0x08 | **`444f5049`** (`"IPOD"`) | **`00000000`** |
| +0x60 | `00000001` | `00000001` |
| +0x100 | **`80000003`** | `00000000` |

Drive 0 carries the volume identity (`"IPOD"`) and the type word `0x80000003`;
drive 1's record is empty at those offsets and its refcount has already dropped
back to 0 after the refused mount.

So the mount is not refused for want of a record — `0x82d71d8(1)` allocates and
zeroes it — but because nothing ever fills it with a device that can read. The
image registration (`0x80718e8` -> `0x813f82c`) puts the image in the image
registry, and the path that fills a drive record with `"IPOD"` and `0x80000003`
is the physical-disk one. Closing this needs one more measured step: the guest
routine that writes those two fields for drive 0, called with the image's device.

No value was forced; `firmware/runner/` is unchanged by this pass.

## Third pass: the two pointers chased, and where they lead (and do not)

Two leads were followed statically so the next pass does not repeat them.

1. **`"IPOD"` at body offset `0x80cbed4`** is a literal in the pool of the
   function at `0x80cbd70`. That function is not a drive-record fill: it takes a
   buffer and a device handle, calls `0x80abdc0`, `0x82b3270`, `0x8142208`,
   `0x8141f18` (the last three with the name pointer), and computes a byte size
   from `[sp, #0x4ac]` shifted right by 20 before passing it to `0x8026690`
   (`lsr r6, r0, #20` then `mla r4, r0, r6, r4`). Its whole shape is "describe
   or create a named volume of N MB", and it has **no `bl 0x80cbd70` caller in
   the image** — it is reached only indirectly.
2. **`0x08aee060` at `0x82a8128`** is a literal in the pool of the function at
   `0x82a7f84`, whose body writes a 135-entry table of 28-byte stride built from
   `r2 = r2 << 3` indices (`rsb ip, r2, r2, lsl #3` then `add ip, r3, ip, lsl #2`),
   i.e. a resource record array, not the 508-byte drive table. The drive table
   base `0x08aee060` simply happens to be the same allocation.

So neither lead reaches the routine that writes `"IPOD"` into
`drive[0] + 0x08` together with `0x80000003` at `+0x100`. What is established and
what would close it:

- Established: the drive records are allocated by `0x82d71d8` from the table base
  at `[0x08a12d7c]` with a 508-byte stride, and the mount zeroes the record
  before use. Drive 0 ends a mount with `"IPOD"` and `0x80000003`; drive 1 ends
  with neither.
- Missing: the writer of `+0x08`/`+0x100` for a freshly mounted record. Finding it
  needs a write watch on `0x08aee068` and `0x08aee160`, which `classic.c` does not
  have for DRAM (the recorded `VPOD_WATCH` limitation: guest DRAM is host-mapped,
  so bus watches see nothing unless `VPOD_NO_DIRECT=1`, and even then only bus
  accesses, not direct stores).

**Blocker, stated plainly:** this step needs a DRAM write watch on the host side,
which the runner does not implement (`VPOD_WATCH` covers bus accesses only, per
the 2026-12-10 instrument entry in `AGENTS.md`). Without it the fill routine
cannot be named from evidence, and naming it by reading strings or literals is
exactly the guess the task forbids. Implementing the watch is the next unit of
work; it is a host-side instrument, not a guest stub, and it does not fake any
value.
