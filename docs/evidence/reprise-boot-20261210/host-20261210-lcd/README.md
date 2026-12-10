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
