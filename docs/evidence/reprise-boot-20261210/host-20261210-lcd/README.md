# The boot reaches display init, configures the panel, and transfers no pixels

Host run, 2026-12-10, `reprise.bin` (2.0.5 body), `--flat --bootinfo`, the
corrected 364 MB disk, `--max-insns 200000000`. Reproduce:

```sh
VPOD_SP=0x22020000 VPOD_ATA_TRACE=1 VPOD_LCD_TRACE=1 VPOD_PEEK=0x089d4f2c,0x089d4f34 \
  firmware/.cache/classic/run firmware/guest/classic-2.0.5/reprise.bin \
  --flat --bootinfo --disk firmware/.cache/classic/disk-f.img \
  --max-insns 200000000 --seconds 3600
```

## What the run shows

```
vpod-classic: panel 3 commands, 8 pixel writes
vpod-classic: guest ata commands 254, usb window accesses 0, panel commands 3, pixel writes 8
vpod-classic: code coverage 628 of 4096 pages (16 MiB window), highest 0x08b3e000
vpod-classic: WFI sleeps 26544, idle cycles 1044832361
vpod-classic: peek 0x089d4f2c = 0x00000001      ; font registry flag = built
vpod-classic: peek 0x089d4f34 = 0x00000000      ; ... and its list is empty
```

The panel writes, in order (`VPOD_LCD_TRACE=1`):

```
+0x00 = 0x80000000   +0x00 = 0x80100db1   +0x88 = 0x01000000
+0x20 = 0x00000033   +0x7c = 0x00000804   +0x78 = 0x0005000a
+0x04 = 0x2a  +0x40 = 00 00 01 3f          ; columns 0..319
+0x04 = 0x2b  +0x40 = 00 00 00 ef          ; pages 0..239
+0x04 = 0x2c                                ; memory write begins
+0x00 = 0x80100db1   +0x74 = 0x014000f0   +0x70 = 0x00000001
```

So the boot sets a full 320x240 window, opens a memory write, and then sends no
pixel at all. `+0x74` packs the panel size (`0x0140` = 320, `0x00f0` = 240) and
`+0x70` is written 1 immediately after it.

No later access to the panel block exists. Watched over 130 M instructions:

```
watch range 0x3830008c..0x3830008f: 0 hits     ; frame-transfer status, never read
watch range 0x38300070..0x38300073: 1 hits     ; the one write above
watch range 0x38300074..0x38300077: 1 hits
watch range 0x38300050..0x38300053: 0 hits     ; no pixel data
watch range 0x39200000..0x39200003: 0 hits     ; the display window, never written
```

`VPOD_DISP_TRACE=1` prints nothing, so the second path to the screen is unused
too. The guest neither polls the panel nor feeds either of its two pixel paths.

## The firmware image is found, and then not used

`find_image` (`0x806ec1c`) now takes its success path. Sampled:

```
sample pc 0x0806ec7c r0 00000000                       ; first read returned 0
sample pc 0x0806ec94 r1 5b68695d r2 5b68695d           ; buffer+0x100 is ]ih[
sample pc 0x0806ecd4 r0 00000000                       ; directory read returned 0
sample pc 0x0806eda0                                  ; the success return
```

The directory read is one command, `20 lba 504 count 64` at insn 47,642,868:
32 KB from block 63, which carries the header at +0x100, the directory at
+0x5000 and the `rsrc` image at +0x6000. The found entry is
`!ATA` / `crsr` / offset `0x6000` / length 83,886,080.

After that the guest reads the media volume only:

```
insn 47642868  20 lba 504    count 64      ; the firmware directory
insn 51026236  20 lba 187520 count 248     ; media volume, 127 KB runs
insn 52190702  20 lba 187768 count 64
insn 52733735  20 lba 187776 count 248
... alternating 64 and 248 up to insn ~110 M
```

No command names LBA 552 (block 69), where the `rsrc` image begins, so the
volume that carries `Resources/Fonts` is never mounted. That is consistent with
the font registry ending `flag 1, head 0`: the scanner ran over an empty
directory.

## Where it stops

From insn ~110 M the interrupt mix is tick only (`250` per 10 M, all VIC0 line
8), the run ends on its instruction cap, and no unmapped or unmodelled access
appears in the whole run (`grep -E "unknown|unmapped|not modelled"` -> no
match). The machine answers everything the guest asks; the guest stops asking.

## What this fixes and what it does not

It moves the wall past `find_image`: that function is entered, reads the right
blocks and returns success, and the display controller is initialised for a
320x240 panel. It does **not** produce a frame, and the font registry is still
empty. Two questions remain, in this order:

1. Why the `rsrc` image is never read after `find_image` succeeds.
2. Why nothing composes a frame once the panel is configured: no write to the
   command port's data window and none to the display window, so the guest's
   own compositor never ran.

## The deciding branch, measured (2026-12-10, second pass)

`VPOD_SAMPLE` on the guest's own instructions names the chain, with no guess:

```
sample pc 0x0806ec1c r0 0be59108 r1 0000003f r2 72737263 r3 00000000   ; find_image(dev, block 63, "crsr", 0)
sample pc 0x080718e8 r0 0be59108 r1 00000002 r2 00000046 r3 00005000   ; register image: start block 70, 20480 blocks
sample pc 0x080bbac4 r0 00000000                                       ; registration returned 0
sample pc 0x080e4694 r0 00000004                                       ; start image 4
sample pc 0x080bbad0 r0 00000010                                       ; ... and the start returned 16
```

Read as code: `0x80bba64` finds the firmware partition, `0x80bba90` calls
`find_image`, `0x80bbac0` registers the image it found (`0x80718e8`, start block
`0x46` = 70, length `0x5000` = 20480 blocks), that succeeds, and `0x80e4694`
then asks the volume layer to open it. `0x80e4694` calls `0x828dbc8`, which
returns the result of `[object->vtable + 0x48]`; that call returned **16**. The
boot takes the shared failure path at `0x80bbad0` and never reads the image.

So (a) is answered: the image is located and registered, and the volume open
refuses it with error 16. Everything after that - the media-volume walk, the
empty font registry, the configured panel with no pixels - follows from the
resource volume never being open.

What is still open is which method `[vtable+0x48]` is and which check inside it
returns 16; that needs the vtable value at the call, not the caller's registers.

Ruled out by test: the resource volume's own boot sector sits at firmware offset
`0x7E00` while the registered image starts at `0x7000`. Relocating that volume
to `0x7000` (`eb 3c 90 "MTOOL399"` then `IPODRESOURC` / `FAT16`) did **not**
change the result - the open still returned 16 - so the offset is not the
cause. The scratch image was rebuilt from `tools/make-firmware-disk.py` after
the test.
