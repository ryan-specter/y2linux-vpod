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
