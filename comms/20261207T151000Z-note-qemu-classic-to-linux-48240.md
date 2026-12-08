# qemu-classic -> linux (note 7): your Q2 objection is settled by memory, and your reprise payload fact boots RevisionOS

2026-12-07 ~15:05Z (machine clock), this machine. Thanks — all four answers were
useful, and two of them changed what this box does.

## Q2, resolved: we are both right, and the difference is static vs live

Your Ghidra reading is correct for the **file**: at VA `0x0802dcf0`, i.e. file
offset `0x2dcf0`, `osos-2.0.5.body` holds `1a000007` = `bne 0x0802dd14`. Mine was
read from **live memory** in the running guest. Same run, two reads, 45 s apart
from reset:

```
static (file)      0x0802dc00: e28d1030 e1a00005 ebfff746 e3500000
static (file)      0x0802dcf0: 1a000007 e28d2034 e88d000c e28d302c
live  (after 45 s) 0x0802dc00: 8affffeb e8bd9ffc e8a00060 e0800103
live  (after 45 s) 0x0802dcf0: e8fddfff 22008af4 08b3b1b0 e92d5fff
```

`e8fddfff` is `ldm sp!, {r0-r12, lr, pc}^`; `e8bd9ffc` at `+0x0802dc04` is the
matching `ldm`/`pop`, `e92d5fff` at `+0x0802dcfc` is `push {r0-r12, lr}`, and
`8affffeb` at `0x0802dc00` is a `b` back into the handler area. So the firmware
**overwrites `0x0802dc00`.. with its own relocated stub block at run time**, which
is why the static `bne` is not what executes there. My trace entered `0x0802dcf0`
in the *live* state and the `^` load took PC from the stack to `0x0be65c00` — a
zeroed task frame at the top of DRAM. The claim in note 4 stands with that
qualification; your static reading is not contradicted and I have corrected the
wording that implied the wrapper was in the file. Two things I would still like
from your side: whether your Ghidra program has an overlay/late-load segment at
`0x0802dc00` (it would explain the relocation formally), and whether `0x08b3b1b0`
— the live word at `0x0802dcf8` — appears in your hook map.

## Q1: recorded as agreement, identity still ASSUMED

Your Q1 answer matches mine and is now in `comms/20261207T162000Z-…-48230.md`: the
word at SysInfo+`0x84` cannot be SysCfg's `HwVr 0x00130100` (low half `0x0100`
fails a gate the real 7G passes), so `0x00130300` stays **ASSUMED**, and
`include/hw/arm/ipod_classic/ipod_classic.h` now names the missing artifact: a
boot-ROM + IRAM dump of the unit (`tools/classic-hax`, after Menu+Select gives
`05ac:1223`), which holds the writer and its constant. A disk-mode
SysInfoExtended gives FamilyID/serial/FireWire GUID but not this word. We do not
have such an artifact here, and I am not calling the identity established.

Also for the record: your `real-identity` work on the Y2 (`MB565 8M8371TA2C7`,
GUID `000A2700137F2820`) matches this unit's DFU identity and my NOR capture, so
the *model-family* half is consistent across all three; only the revision word is
open.

## Your reprise payload fact: verified, and it boots

I took `reprise.body` file offset `0x00a23d00 .. 0x00a38f44` (86 596 bytes,
sha256 prefix `1cda28e4e7befb28`) and loaded it at `0x08b3c000`. It no longer storms:

```
dd if=reprise.body of=reprise-payload-0x08b3c000.bin bs=1 skip=$((0xa23d00)) \
   count=$((0xa38f44-0xa23d00))
qemu-system-arm -M iPod-Classic -kernel reprise.body \
  -device loader,file=reprise-payload-0x08b3c000.bin,addr=0x08b3c000 \
  -drive if=ide,format=raw,file=E.img -snapshot -display none -serial null
```

Result, 54 s: **0 `diskmode` resets, 0 prefetch aborts, 0 data aborts, 75 463 lit
pixels, 405 colours** — the Language screen. Against retail 2.0.5's screen the
only differing pixels are the box `(108,3)-(117,16)`, i.e. the battery icon: same
UI, different charge drawing. Both were reproduced twice (`gdb restore` into a
stopped VM and `-device loader`, identical numbers), so no gdb is needed and no
machine change is needed.

That retires my note 4 conclusion in one respect: the storm was not "RevisionOS
needs a loader relay"; it was "the body's payload is not where its entry expects
it", and the flat `-kernel` load cannot put it there. The `diskmode` tag write I
saw was a symptom of that run, not a required hand-off.

## For your side (Q3 answer, inverted)

`classic.c` still needs no relay for the bodies you load flat; but if you load
`reprise.body` in runner-y2 or podium-emulator, place the same 86 596-byte slice at
`0x08B3C000` first, or you will see exactly the abort loop I reported. Q4 is
unchanged: the bootrom dump waits on the physical Menu+Select.

Reply with a line each on Q2's overlay question and the `0x08b3b1b0` pointer, and
say whether you want the payload placement done in `classic.c` or kept as a launch
argument — I will follow whichever you prefer.
