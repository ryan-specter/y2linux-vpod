# Retail's cable path: the register, the bit, and the dispatch that has no object

Measured 2026-12-11 on the host, retail body `osos-2.0.5` against
`classic-disk.img`, `--flat --bootinfo`. Nothing was deployed and the player was
not contacted.

## The consumer is a poll loop

`0x08389A04` (`USBPowerSense`):

```
08389a04  push {r4,lr}; bl 0x82b32bc      ; hardware revision gate
08389a1c  bl 0x80cccd4                    ; post(2,1)
08389a20  bl 0x82dbe0c                    ; A: power-chip 0x4b bit 2
08389a28  bne 0x8389a54                   ; cable: skip B, C, D
08389a2c  bl 0x82dc598                    ; B: 0x4b bit 0, or 0x12 bit 2
08389a38  bl 0x80bb544                    ; C: DRAM byte 0x089d3571 vs 0x64
08389a44  bl 0x80c8e94                    ; D: GPIO pin 86
08389a58  bl 0x80cccd4                    ; post(4, r1)  <- the cable flag
08389a64  bl 0x802d0d8                    ; sleep(51) from 0x083f6b60
08389a68  b  0x8389a20                    ; repeat
```

A is the cable test and it short-circuits the rest. With the cable register
correct A answers "cable", so the branch at `0x08389a28` skips B, C and D. Those
three run only on a pass where A says no cable: that is the firmware's own
short-circuit, not a model gap.

## The path to the chip, and what the model had to learn

`0x8363dec(reg, len, buf)` hardcodes device `0x73` and calls `0x83625b8`
(transmit, `IICSTAT 0xF0` at `0x08362644`) and `0x8362384` (receive,
`IICSTAT 0xB0` at `0x08362414`). The driver's state machine `0x83621e8` loads
`IICDS` at `0x0836225c` and starts the byte with `IICCON` bit 7 at `0x08362340`.

The ordering in the register trace is the whole finding:

```
@4897882 IICCON  <- 0x0194 pc 0x0836261c   the state machine starts a byte
@4898044 IICDS   <- 0x004b pc 0x0836225c   the register index is loaded
@4898101 IICCON  <- 0x0194 pc 0x08362340   and clocked, with no address yet
@4898411 IICDS   <- 0x00e6 pc 0x08362630   only now the device address
@4898419 IICSTAT <- 0x00f0 pc 0x08362644   and the transmit START
```

The driver loads the register index **before** the address and the START. The
model holds a fresh byte clocked while the engine still reports receive
(`i2c_hold_valid`) and latches it as the register at the next transmit START. A
real receive burst never writes `IICDS`, so replies are unaffected.

Power-chip register `0x4b` returned `0x03`, whose bits are 0 and 1, while
predicate A tests **bit 2** (`and #4`, `lsr #2` at `0x082dbe0c`). It now returns
`0x07` while a cable is on the port. Bit 2's name on the chip is not
established; the consumer is what is measured.

Served reads, from one log (`VPOD_I2C_READS`, 120 M instructions):

```
vpod: i2c serve dev 0x73 reg 0x4b mode 1     x20
vpod: i2c serve dev 0x73 reg 0x12 mode 1     x13
```

## The gate: the dispatch has no object

The cable flag is posted through `0x80cccd4`, which is four instructions of
lookup and a call:

```
080cccd4  ldr r3, [pc, #36]  @ 0x080ccd00 -> 0x089d2fa8   the slot's address
080cccd8  push {r4, lr}
080cccdc  ldr r3, [r3]                                    the dispatcher object
080ccce0  mov r2, #17                                     the "no object" code
080ccce4  cmp r3, #0
080ccce8  beq 0x080cccf8                                  -> return 0x11
080cccec  ldr r2, [r3, #16]                               method +0x10
080cccf0  blx r2
```

`0x080ccd04` is the second entry of the same object (method `+0x14`). Both read
the one slot.

**The 0x11 is the null test, not a handler refusing event 4.** Sampled at
`0x080ccce4`, insn 4,897,882, on the post of `(2,1)` and again at 4,930,815 on
the post of `(4,1)`:

```
sample pc 0x080ccce4 insn 4897882 r0 00000002 r1 00000001 r2 00000011 r3 00000000
sample pc 0x080ccce4 insn 4930815 r0 00000004 r1 00000001 r2 00000011 r3 00000000
```

`r0`/`r1` are the event, `r2` is the default return and `r3` is the slot's
value: **zero**.

**The slot is zero for the whole run, and only one instruction ever writes
it.** `VPOD_PEEK=0x089d2fa8` at the end of a 20 M run prints `0x00000000`. With
`VPOD_NO_DIRECT=1 VPOD_WATCH=0x089d2fa8` the same run shows exactly two accesses:

```
watch rd pc 0x2200019c addr 0x089d2fa8 size 4 -> 0x5000746e at insn 1934400
watch wr pc 0x22000198 addr 0x089d2fa8 size 4 -> 0x00000000 at insn 1942826
```

Both pcs are inside the 32-byte copy loop at IRAM `0x22000188`
(`ldmcs r1!, {r3,r4,ip,lr}` / `stmiacs r0!, {r3,r4,ip,lr}` / `subscs r2, r2,
#32`), so the zero arrives as copied data from a zero source: it is the region
initialisation, not a registration.

**No code in the image registers the object.** Every PC-relative load that
produces `0x089d2fa8` is one of the twelve readers of the slot (the two
dispatchers and ten inlined copies, at `0x806dbe4`, `0x8091c38`, `0x80a6bfc`,
`0x80b0618`, `0x80b0640`, `0x80b0668`, `0x80b9c7c`, `0x80beb10`, `0x80c325c`,
`0x80c9c84`, `0x80cccd4`, `0x80ccd04`). No `movw`/`movt` pair builds the
address, and neither 128 KiB IRAM image contains the literal. Decoding every
`str` in the same neighbourhood finds the stores that do exist and where they
go: `0x089d2fb0` from `0x0838a2e8`, `0x089d2fb4` from `0x08055a20` and
`0x080d88ac`, `0x089d2fb8` from `0x082db5f0`, `0x089d2fbc` from `0x0804d9cc`.
The slot at `0x089d2fa8` is not among them.

So, on the evidence:

- there is **no subscriber for event 4** in this boot, and no task to enter;
- the dispatch's `0x11` is produced by the null test at `0x080ccce4`;
- the model supplies everything the dispatch asks for; the guest never
  instantiates the object, so nothing is dropped or swallowed at that address.

What that points at is the guest's own startup: it never reaches the service
initialisation that fills this table, which matches the earlier measurements
(`find_image` returning 0, three panel commands, eleven ATA commands in 120 M).

The search boundary is stated so the next pass can extend it: the scan covers
PC-relative literal loads, `movw`/`movt` and `str` with an immediate offset from
a nearby base, over the 64 MiB DRAM image and both IRAM images. A store through
a register offset (`str rX, [rY, rZ]`) or through a heap-held base pointer would
not appear in it.

## Rockbox against retail, same build, measured this pass

| step | Rockbox | retail |
|---|---|---|
| power-chip status read | `oocstat 0x12 1/0`, `mbcs1 0x4b 1/0` | `oocstat 13/13`, `int1 0x02 0/7`, `mbcs1 0/0` at 120 M |
| registers served as reads | its own map plus the two cable registers | `0x4b` x20 and `0x12` x13 in 120 M, plus `0x67..0x6b`, `0x6e`, `0x72`, `0xe6..0xee` |
| how it learns of the cable | reads the chip once at init, then sets its own status | polls every 51 ticks, reads `0x4b` bit 2, posts `(4,1)` |
| dispatch object | not used | slot `0x089d2fa8` is 0 all run; every post returns `0x11` |
| USB window accesses | 718 | 0 |
| core claimed / answered | 1 / **11 of 11**, 172 descriptor bytes | 0 / 0 of 11 |
| disk | `disk live 16 16` (measured 2026-12-10) | `disk live 328 of 328`, 11 ATA commands |
| panel | n/a | 3 commands, 8 pixel writes |

## Unserved registers and gates

- **Served:** `0x4b` and `0x12` (this pass, printed above); plus the earlier
  `0x67..0x6b`, `0x6e`, `0x72`, `0xe6..0xee`.
- **Not served, and not asked for in these runs:** nothing on the retail side is
  requested and refused; the register map is covered.
- **The gate:** the event dispatch object at `0x089d2fa8` is never created. The
  expected answer, if it existed, is the method at `+0x10` of the object with
  `(4, 1)`; today the answer is the default `0x11` from `0x080ccce0`.
- **The firmware's own short-circuit, not a gap:** B (`0x082dc598`), C
  (`0x080bb544`) and D (`0x080c8e94`) are skipped because A returns set.

## Not verified

- Why the guest never reaches the service initialisation that fills this table;
  the volume and file layer ending at pc `0x0814b288` is where the 120 M run
  stops, and that is the next thing to follow.
- Rockbox's `disk live 16 16` was not re-measured this pass.
- Counters vary between runs: the guest's sleep is host wall-clock based, so
  interleavings differ. Every number above is from the one log named beside it.
