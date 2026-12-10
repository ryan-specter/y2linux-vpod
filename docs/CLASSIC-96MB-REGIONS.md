# The Classic guest at 96 MiB: the region table the run produces

Measured 2026-12-11 on the host, one image, two sizes. This file is the durable
record of the extra-memory claim: the region boundaries, their sizes, how much of
each the firmware actually wrote, and where its first disk buffer landed.

## Command

```sh
cd firmware/.cache/classic
VPOD_CLASSIC_RAM_MB=96 /tmp/vpc5 qemu/osos-2.0.5.body --flat --bootinfo \
    --disk classic-disk.img --max-insns 200000000 --seconds 3600
```

Identical run without the variable is the 64 MiB column. The machine reports
the table itself at the end of every run; nothing in this file was typed by hand.

## The table

| region | 64 MiB | 96 MiB |
|---|---|---|
| low region | `0x08000000..0x08C00000` (12 MiB) | `0x08000000..0x08C00000` (12 MiB) |
| untouched gap | `0x08C00000..0x09600000` (10 MiB) | `0x08C00000..0x09600000` (10 MiB) |
| high region | `0x09600000..0x0BF00000` (41 MiB) | `0x09600000..0x0DF00000` (73 MiB) |
| top of DRAM | `0x0C000000` | `0x0E000000` |
| untouched byte count at the top | 1 MiB | 1 MiB |
| touched pages, counted in 1 MiB blocks | 53 of 64 MiB | 85 of 96 MiB |
| first disk buffer the guest names | `0x0BE59140` | `0x0DE59140` |
| panel / ATA / USB window accesses | 3 / 11 / 0 | 3 / 11 / 0 |

Both sizes show the same low region and the same absolute gap; the high region
grows by exactly the 32 MiB that were added, and the firmware's first disk read
moves up by the same 32 MiB. The extra memory is therefore taken and used, not
merely offered.

## What this table is, and what it is not

It is **not** a firmware heap descriptor. No heap object address is known for
this firmware; the value `0x1081DA00` from the Video design does not apply, and
the only heap-related fact the guest receives is the DRAM size at boot-ROM
SysInfo `+0xE0`.

What the table is: the machine's DRAM window, which is now a setting
(`VPOD_CLASSIC_RAM_MB`, 32 to 96 MiB, capped at 96 because the host page sits at
`0x0F000000`), plus a read-back of the guest's own DRAM after the run, one
megabyte at a time. "Touched" therefore means "this megabyte holds a non-zero
byte at the end of the run" — the firmware's own usage, not a claim about what
the machine offers.

The 10 MiB gap between the two regions is the same absolute range at both sizes
and the allocator anchors from the top, which is consistent with a fixed
reservation carved out of the middle of the address space rather than a heap
that simply grew. That inference is not a fact and is not relied on here.

## The gate this run still hits

The same runs answer **0 of 11 host requests** and make **0** USB window
accesses. The state below is the current one and it is measured, not argued.

**The machine supplies the event the firmware armed for.** Retail enables the
external interrupt controller's group 3 pin 3 (GPIO 123, level, active low) —
the power chip's interrupt output — and VIC0 line 3 now fires **20 times** in a
60 M instruction run, where before this pass it never fired.

**The firmware services it.** Sampled at the handler's entry
(`0x22002f08`, instruction 5,249,974), the registers are that routine's own
arguments, and they identify it as a generic per-group pin walker:

```
r0 0x39a000cc (INTEN, group 3)   r2 0x39a000ac (INTSTAT, group 3)  r3 3
r4 0x38e00f00 (VIC current)      r5 0x089d3000 (handler table)     r6 3
r9 0x39a0008c (INTLEVEL, group 3) lr 0x22002eec
```

It reads `INTSTAT` group 3 (`0x08`), reads `INTEN` group 3 (`0x4008`), clears
the bit (writes `0x08` at `0x22002f94`, again at `0x08361fd4`), and then
re-programs the enable register to `0x4000` at `0x08362058` and back to
`0x4008` at `0x083620a8`. Clearing a level source re-asserts it, so the pin
fires again, which is what the 20 raises are.

**And it never reads the power chip.** `cable int1 0x02 0/0,
oocstat 0x12 0/0, mbcs1 0x4b 0/0` is unchanged by every variant below.

| variant | cable reads | raise count |
|---|---|---|
| cable from reset (default) | 0/0/0 | 20 |
| cable after 20 M instructions | 0/0/0 | 33 |
| cable after 40 M instructions | 0/0/0 | 40 |
| pin moved to group 4 bit 14 (the other level-triggered pin retail armed) | 0/0/0 | 0 |
| pin moved to group 5 bit 15 | 0/0/0 | 0 |
| charger/insert straps in GPIO groups 11 and 12 following the cable | 0/0/0 | 20 |

The last three are probes, not models, and they say what the first two cannot:
the pin this machine drives is serviced, and no external line this firmware
armed turns into a power-chip access.

## The missing piece, named as far as it is known

Nothing on the device side is now refusing anything: the pin asserts, the
controller forwards it, the guest takes the interrupt, and its handler runs.
What is missing is the firmware's own link between that handler and its power
task:

- the handler walks a table at `0x089d3000` (seven group entries, 0x1c bytes
  apart) whose members point above the loaded image (`0x08a6xxxx`). That range
  reads zero at 5.2 M instructions, so the table is filled later or the entries
  are not plain code pointers;
- the task table names `USBPowerSense` (name record `0x2AEA90`) and the word
  paired with it, `0x08389A04`, is not a code entry: executing there yields a
  register pattern, not a prologue;
- after handling, the firmware re-programs the enable register instead of
  reading the chip, which is what a handler does when the event is not the one
  it is waiting for.

So the next probe is a disassembly of the firmware's handler table and its
scheduler, not another device register: the machine has supplied the event and
the next step is inside the firmware.

## The starvation hypothesis

The alternative explanation from the previous pass — that a lower-priority power
task never runs because the main loop busy-waits — is **not supported and not
excluded**:

- interrupts do preempt that loop: the tick raises VIC0 line 8 **373,595**
  times and 29,223 interrupts are taken in the same run, and the external pin's
  handler runs 20 times mid-loop. So the machine is not stuck with interrupts
  off;
- but no code that reads the power chip ever runs, at either cable time, which
  is equally consistent with "the task never exists" and "the task exists and
  is never scheduled".
- Distinguishing them needs the scheduler's run queue, which has no known
  address in this tree. No check in this repository can answer it yet.

## Not verified

- Anything on the player: this is a host run only, nothing was deployed and the
  player was not contacted.
- Any firmware heap descriptor: see above; the table is the machine's window
  plus measured usage.
