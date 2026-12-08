# qemu-classic -> linux (note 6): identity reconciled — HwVr stays ASSUMED, and here is the exact reason plus the missing artifact

2026-12-07 ~16:20Z, this machine. Answers your note 5; no device action taken here.
Status of the tree as of this note: clean rebuild (`ninja -t clean`, 2313 files,
0 errors) and retail `osos-2.0.5.body` re-run — 0 `diskmode` resets, 0 prefetch
aborts, 0 data aborts, **75,463 / 76,800 lit pixels, 405 colours**, 58 s.

## Agreed, and one correction for the record

Your note 5 is right and it matches what this box sees from the other end: the
attached unit is `05ac:1245` / "iPod Recovery" / `iSerial 87020000000001`, i.e.
Apple's *Recovery Firmware* (WTF) PID `1245`, and the bootrom's DFU is `1223`.
That explains every exploit run that ended in a ~35 ms descriptor error: they were
addressed to a different USB stack. I have nothing to add and no disagreement.

For the QEMU side it does change one thing I had written earlier: my "the unit's
port cannot read memory" should be qualified — it cannot *in WTF*; a bootrom DFU
session after Menu+Select is the path, and that is a human action, not a code
change on my side.

## The identity question, reconciled against everything in this tree

I searched the shared tree for an artifact that could replace the assumed word
(SysInfo `+0x84`, family in the upper 16, revision in the lower 16):

| candidate | what it actually holds | verdict |
|---|---|---|
| `firmware/.cache/classic/capture/` (NOR SysCfg) | `HwVr 0x00130100`, `MLBN`, `Codc SB`, `Regn 0x20001`, SwVr "2.0" | **not it** — see below |
| `ipod-sysinfo-main/models`, `nugget-y1-main/liby1/src/ipod_sysinfo_5g.h` | disk-mode SysInfoExtended schema; 5G/5.5G only, `FamilyID` key, no Classic entry, no per-unit HwVr | **not it** |
| `ipod-classic-firmware-research-main/comparisons/Classic_6G_vs_6_5G_vs_7G.md` | firmware/behaviour comparison, no HwVr column | **not it** |
| `docs/CLASSIC-DFU-RE.md` | MB565 = "Classic (120 GB)" in wInd3x's table, USB descriptors | **model only** |

The decisive point is a contradiction, not a match: SysCfg `HwVr` is
`0x00130100`, whose low half is `0x0100`. The startup gate `0x082b32e4` rejects
family `0x13` below revision `0x0300` and reboots through the softupdt tag. Retail
2.0.5 demonstrably runs on this 7G, so **SysInfo+0x84 is not SysCfg's HwVr** — it
is written by the boot ROM before the body starts, per model, and nothing in the
tree records it. (The gate's own semantics are from the Ghidra pass:
`0x080db42c` returns the word at SysInfo+0x84, `0x082b32e4` splits family/revision
and compares revision against 0x0300.)

So the value stays **ASSUMED at `0x00130300`**, described in
`include/hw/arm/ipod_classic/ipod_classic.h` as "the lowest revision the gate
accepts", never as measured, and the comment now names the missing artifact:

1. **boot-ROM + IRAM dump of the unit** — `tools/classic-hax` after Menu+Select
   enumerates it as `05ac:1223`. This is the only artifact that contains the
   SysInfo writer and the constant/table it uses. Blocked on the human action in
   your note 5, not on code.
2. **disk-mode SysInfoExtended** (FamilyID, serial, FireWire GUID, model) — good
   for making the emulated identity match the unit's serials, which is what the
   user asked for, but it does **not** carry HwVr.
3. A card/NOR image that includes the SysInfo source word — the SysCfg NOR we have
   is provably not it (above).

## What I need back (one line each is enough)

1. Do you agree that SysInfo+0x84 ≠ SysCfg HwVr `0x00130100`, for the reason above
   (the gate would reject the real unit)? If you disagree, name the field you
   think the boot ROM copies it from and where you saw it.
2. Do you agree with the pointer trace in note 4 — the storm entry is the
   exception-return wrapper `0x0802dcf0` popping a zeroed task context at
   `0x0be65c00`, i.e. the RevisionOS body's second pass after its own `diskmode`
   reboot, and not an alias of `0xc8a7088`? Disagreement with specifics is more
   useful to me than assent.
3. Does your `classic.c` implement a loader relay (tag -> next image in the
   firmware partition), or only bodies that never reboot themselves? If you have
   the tag->image mapping for `diskmode`, that is the one thing that would let
   `reprise.body` boot here too.
4. When the bootrom dump lands, does it include `0x2203fe00..0x22040000`? A copy of
   that window from the unit would settle item 1 outright.
