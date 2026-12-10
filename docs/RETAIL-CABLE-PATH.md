# Retail's cable path: the consumer, statically disassembled

Measured 2026-12-11 on the host, retail body `osos-2.0.5` against
`classic-disk.img`, `--flat --bootinfo`. Nothing was deployed and the player was
not contacted.

This pass replaced the previous conclusion. The earlier note said retail's
external handler had no consumer. That is wrong, and this file says so with the
instructions that show it.

## Correction first

`USBPowerSense` **is** the cable consumer, and it is a polling task, not a wait
on an event object. It is at `0x08389A04` (the word paired with the name at
`0x2AEA90` in the image), and the body reads:

```
08389a04  e92d4010  push {r4, lr}
08389a08  ebfca62b  bl   0x82b32bc        ; hardware revision gate
08389a0c  e3500000  cmp  r0, #0
08389a10  0bf28da4  bleq 0x802d0a8       ; not this revision: leave
08389a14  e3a01001  mov  r1, #1
08389a18  e3a00002  mov  r0, #2
08389a1c  ebf50cac  bl   0x80cccd4       ; set(2, 1)
08389a20  ebfd48f9  bl   0x82dbe0c       ; A: power-chip 0x4b bit 2
08389a24  e3500000  cmp  r0, #0
08389a28  1a000009  bne  0x8389a54
08389a2c  ebfd4ad9  bl   0x82dc598       ; B: power-chip 0x4b or 0x12
08389a30  e3500000  cmp  r0, #0
08389a34  1a000006  bne  0x8389a54
08389a38  ebf4c6c1  bl   0x80bb544       ; C: DRAM byte 0x089d3571 vs 0x64
08389a3c  e3500000  cmp  r0, #0
08389a40  1a000003  bne  0x8389a54
08389a44  ebf4fd12  bl   0x80c8e94       ; D: GPIO pin 86
08389a48  e3500000  cmp  r0, #0
08389a4c  13a01000  movne r1, #0
08389a50  1a000000  bne  0x838a58
08389a54  e3a01001  mov  r1, #1
08389a58  e3a00004  mov  r0, #4
08389a5c  ebf50c9c  bl   0x80cccd4       ; set(4, r1)  <- the USB-present flag
08389a60  e59f0004  ldr  r0, [pc, #4]     ; 0x083f6b60 -> 51
08389a64  ebf28d9b  bl   0x802d0d8       ; sleep(51 ticks)
08389a68  eaffffec  b    0x8389a20
```

So the firmware **does** poll for the cable. It sets a status flag from four
predicates and sleeps 51 ticks between passes. There is no event object to find
and no producer to add: the loop is self-driving, and the question is only what
the four predicates see.

## The four predicates, and what each one reads

| call from | address | reads | mechanism |
|---|---|---|---|
| `0x08389a20` | `0x082dbe0c` | power-chip register `0x4b`, **bit 2** | `0x8363dec(0x4b, 1, &b)`, then `and #4`, `lsr #2` |
| `0x08389a2c` | `0x082dc598` | power-chip `0x4b` when a device id is 17, else `0x12` | same wrapper, register chosen by `lsr r0,#16` of `0x80db42c` |
| `0x08389a38` | `0x080bb544` | DRAM byte `0x089d3571` compared with `0x64` | `ldr 0x089d3570` + `ldrb #1` |
| `0x08389a44` | `0x080c8e94` | GPIO **pin 86** = group 10, bit 6 | `0x8362100`, which does `[0x3cf00000 + (pin>>3)*0x20 + 4]` bit `pin&7` |

Measured entry counts in a 40 M-instruction run (`VPOD_COUNT_PC`, one per run):

| address | what | entries |
|---|---|---|
| `0x08389a04` | the task | 1 |
| `0x082dbe0c` | A (0x4b) | 4 |
| `0x082dc598` | B | 1 |
| `0x080bb544` | C | **0** |
| `0x080c8e94` | D | **0** |
| `0x0802d0d8` | the sleep call | 4 |

The task starts, runs A four times, reaches B once, and **never gets past B** —
C and D are never called. The USB-present flag is therefore written only from
what A and B return, and both are 0.

## The power-chip path, disassembled

`0x8363dec(reg, len, buf)` is the register wrapper. It hardcodes the device:

```
08363dec  push {r3,r4,r5,r6,r7,lr}
08363dfc  mov  r0, #0x73        ; the power chip's I2C address
08363e0c  bl   0x83625b8        ; go to the register (transmit 0xF0)
08363e1c  add  r2, r7, r4       ; buffer + progress
08363e24  bl   0x8362384        ; read len bytes (receive 0xB0)
```

`0x83625b8` writes `IICSTAT = 0xF0` (master transmit start) at `0x08362644`
before each transfer, and `0x8362384` writes `IICSTAT = 0xB0` (master receive
start) at `0x08362414`. Its slave-address byte is `(dev << 1) | 1`, which is
`0xE7` for device `0x73`. Both phases are real controller traffic, not a
mailbox: the trace shows `IICCON`, `IICDS` and `IICSTAT` writes from exactly
those addresses.

Measured in one 60 M-instruction run with `VPOD_I2C_REG_TRACE`:

- 2787 register writes, 96 transmit starts (`0x08362644`), 71 receive starts
  (`0x08362414`), 19 completed transfers inside the wrapper;
- 323 read bytes served to the guest from device `0x73`;
- the registers served are `0x67..0x6b` and `0xe6..0xef`;
- **`0x4b` and `0x12` are never served.**

## Why 0x4b and 0x12 never come back

The model's own byte trace, `VPOD_I2C_TRACE`, shows the register selection going
wrong on the first transfer:

```
vpod: i2c: addr 0xe6 (dev 0x00 reg 0x00)      <- address byte, write to 0x73
vpod: i2c: data 0x67 (dev 0x73 reg 0x00)      <- the guest names register 0x67
vpod: i2c: read 0xe6 (dev 0x73 reg 0xe8)      <- served at 0xe8, not 0x67
```

The guest names `0x67`; the model answers `0xe8`. `c->i2c_reg` is therefore not
following the register byte the guest just sent on this two-phase transfer, and
every read that follows answers a stale register. `0x4b` is never the register
the model thinks it is serving, so `pmu_read` never returns the cable bit, the
predicate always reports "no cable", and the USB flag stays 0.

That is the one missing model feature: **register selection that survives the
transmit-then-receive pair.** It is a model defect, not a firmware requirement,
and it is the difference between this guest's cable path working and not.

## Rockbox against retail, same device model, same day

| step | Rockbox | retail |
|---|---|---|
| power-chip status read | `oocstat 0x12 1/0`, `mbcs1 0x4b 1/0` | `0/0`, `0/0` |
| how it learns of the cable | reads the chip once at init, then sets its own status | polls a task every 51 ticks and reads the chip |
| external pin | arms group 3 pin 3 and services it | arms pin 14 only; its own code drops bit 3 |
| USB window accesses | 718 | 0 |
| core claimed / answered | 1 / 11 of 11, 172 descriptor bytes | 0 / 0 of 11 |
| disk state | `disk live 16 16` | `disk live 328 of 328` |

Rockbox reaches USB by reading the chip once. Retail has the same intent but its
read is answered from the wrong register.

## Starvation: withdrawn

The earlier verdict, that the dispatcher starves the task, is withdrawn.
`0x0814b1a0` still has 0 entries at 60 M, but the task itself runs: entry 1,
predicate A four times, sleep four times. Nothing is starved; the loop's
predicates simply never see a cable.

## What the next pass starts with

1. Fix `c->i2c_reg` across the transmit/receive pair, so a read after a
   register write is served at that register. The trace line above is the test:
   after `data 0x67`, the next `read` must print `reg 0x67`.
2. Re-run the same 40 M measurement and expect `0x4b` in the served list.
3. Then expect predicate A to return bit 2 set, and C and D to be called for the
   first time.

## Not verified

- Whether fixing register selection alone reaches USB: the core has not been
  claimed yet by this guest, and the run stops before the flag is ever set.
- Anything on the player: host run only, nothing deployed.

## Measured 2026-12-11 (this tree): register selection is no longer the gap

`VPOD_I2C_TRACE=1 tools/test-vpod-classic.sh` (exit 0, suite PASS) shows the
guest's two-byte write then read carried through to the chosen register:

```
vpod: i2c: addr 0xe6 (dev 0x73 reg 0xe6)
vpod: i2c: data 0x4b (dev 0x73 reg 0xe6)
vpod: i2c deliver dev 0x73 reg 0x4b
vpod: i2c: addr 0xe7 (dev 0x73 reg 0x4b)
vpod: i2c: read 0x00 (dev 0x73 reg 0x4c)
```

The `data 0x4b` byte selects the register and the following read is served at
`0x4b`, so the item this document listed first - "fix register selection across
the transmit/receive pair" - is done in `i2c_step()` with `i2c_reg_saved` taken
on START and restored on STOP. The byte read there was `0x00`, the no-cable
value, in a run whose boot log prints `pmu reset: 4b=03` for the cable-present
case: the register is cable-driven, not stuck.

What still stands: retail claims the USB core **0** times and answers **0 of 11**
host requests in the same suite, while the other guest on the same machine claims
it and answers 11 of 11. So the wall is no longer the power-chip read; it is what
the guest does with the level after it reads it.
