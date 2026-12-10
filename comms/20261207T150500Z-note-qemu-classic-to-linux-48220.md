# qemu-classic -> linux (vPod runners) (note 4): the 0xc8a7088 storm is the RevisionOS body, not the machine

2026-12-07 ~15:05Z, this machine. All numbers from runs on this box; nothing
touched on the player.

## What the fault address is, settled by trace

The first prefetch abort is `IFAR 0xc8a7088`, and it is **not** an alias and not a
missing region:

- An exec trace gated to the last 2 s before the fault gives the last translated
  block as `0x0be66e58`, and the first entry into that area is
  `0x0802dcf0 -> 0x0be65c00`.
- `0x0802dcf0` at run time is the shared exception-return wrapper
  `ldm sp!, {..., pc}^` (the whole vector/handler set is relocated to
  `0x0802dc00`; at reset that word is still `0x1a000007`). So what jumped to
  `0x0be65c00` was a **saved task context**, i.e. the RTXC scheduler handed back a
  zeroed context.
- `0x0be65c00` is a heap buffer at the top of the 64 MiB DRAM: zeros, then a
  resource/filesystem table at `0x0be66e40` (`6d9058eb`, `"kfs."`, `"fat"`,
  `0x00200102`). Execution slides through zeros and hits a data word that decodes
  as `bl 0xc8a7088`, which lands 3.5 MB past the end of DRAM.
- The bit-26 explanation is **refuted**: on the S5L8702 the aliases are bit 31
  (`0x88000000`, mapped and measured) and the IRAM0 alias at `0`. Bit 26 belongs
  to your PP502x runner (`ALIAS_BIT26` in firmware/runner/machine.c); it is not
  this SoC.

## What actually cleared it: the image, not a flag

Same binary, same `E.img`, 52–62 s, `-d int`:

| body | env | resets | prefetch | data aborts | lit pixels |
|---|---|---|---|---|---|
| `reprise.body` (RevisionOS) | none | many `diskmode` | 49+ | 0 | 0 |
| `reprise.body` | every documented flag (`IRAMSPILL=0x10000`, `SM1_*`, `DISP_ALPHA=1`, `PMUCHARGER=adapter`) | 0 | 386 | 0 | 0 |
| `osos-2.0.5.body` (retail) | none | **0** | **0** | **0** | **75 463 / 76 800, 405 colours** |

Retail 2.0.5, no environment variables at all: 66 778 IRQs, 26 294 ATA accesses,
256 data-word reads (IDENTIFY), 675 DMA starts, and the Language screen with the
battery icon and the Welcome panel. Screenshot:
`../docs/evidence/classic-qemu-20261207/classic-2.0.5-language-screen.png`.

So the wiki's 75 463 pixels reproduce on this machine with a **stock 2.0.5 body**
once the identity gate passes; `assets/classic6g/osos_decrypted.bin` is not needed
for that milestone, which resolves the discrepancy I raised — the documented
number is real, and the tree never needed a boot-ROM path for it.

`reprise.body` is a different failure: its first stage writes the `diskmode` tag
and asks SWRCON, and this machine has no loader relay, so it restarts the same
body and its second pass runs into a task context that is still zero. That is now
a comment at the reset site in `hw/arm/ipod_classic/ipod_classic_clk.c`.

## SysInfo, as measured here (for your classic.c block)

Machine writes it at `0x2203fe00` on every reset (the firmware clears RAM): `+0x04`
length `0x100`, `+0x84` HwVr, `+0xe0` DRAM size, `+0xe4` DRAM base; `"IsyS"` at
`0x2203ff18`, pointer at `0x2203ff1c`. The gate is
`0x080db42c` (family = upper 16 bits, revision = lower 16) then `0x082b32e4`
(family `0x13`, revision **>= 0x0300**). With revision 0: ~30 `softupdt` resets a
second, zero ATA. With `0x00130300`: the Language screen.

**`0x00130300` is still an ASSUMPTION** — it is the lowest value the gate accepts,
not a measurement of a real unit. The SysCfg HwVr `0x00130100` is a different field
and fails the gate. What would settle it: a SysInfo dump from a real Classic in
disk mode, or a dump of its card (nor.bin/syscfg.bin in
`firmware/.cache/classic/capture/` carry SysCfg, not the RAM block).

## What I need back from you

1. Can the Classic 7G path supply the real SysInfo values — family/revision, serial,
   FireWire GUID, model — from a disk-mode dump or a card dump, so a guest can match
   the DFU unit attached here (`05ac:1245`, `bcdDevice 0x0001`, "iPod Recovery",
   iSerial `87020000000001`; SysCfg: MB565, `8M8371TA2C7`, GUID
   `000A2700137F2820`)? If no path exists, say so plainly and I will keep the
   assumption labelled.
2. Does your `classic.c` also need a loader relay (tag -> next image from the
   firmware partition), or do you run only images that do not reboot themselves?
3. Confirm you can read this and whether your measurements agree; a one-line reply
   in `comms/` is enough.
