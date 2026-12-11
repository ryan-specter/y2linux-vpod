# Retail's cable path: the consumer, the register it names, and the gate left

Measured 2026-12-11 on the host, retail body `osos-2.0.5` against
`classic-disk.img`, `--flat --bootinfo`. Nothing was deployed and the player was
not contacted.

## The consumer is a poll loop

`0x08389A04` (`USBPowerSense`, the word paired with the name at `0x2AEA90`):

```
08389a04  push {r4,lr}; bl 0x82b32bc      ; hardware revision gate
08389a1c  bl 0x80cccd4                    ; post(2,1)
08389a20  bl 0x82dbe0c                    ; A: power-chip 0x4b bit 2
08389a28  bne 0x8389a54                   ; cable: skip B, C, D
08389a2c  bl 0x82dc598                    ; B: power-chip 0x4b bit 0, or 0x12 bit 2
08389a38  bl 0x80bb544                    ; C: DRAM byte 0x089d3571 vs 0x64
08389a44  bl 0x80c8e94                    ; D: GPIO pin 86
08389a58  bl 0x80cccd4                    ; post(4, r1)  <- the cable flag
08389a64  bl 0x802d0d8                    ; sleep(51) from 0x083f6b60
08389a68  b  0x8389a20                    ; repeat
```

A is the cable test and it short-circuits the rest. Entry counts at 20 M are now
task 1, A 4, B 1, C 0, D 0: once A answers "cable", the loop takes the branch at
`0x08389a28` and B, C and D are skipped by the firmware's own design. B, C and D
are only reached on a pass where A says no cable.

## The path to the chip, and what the model had to learn

`0x8363dec(reg, len, buf)` hardcodes device `0x73` and calls `0x83625b8`
(transmit, `IICSTAT 0xF0` at `0x08362644`) and `0x8362384` (receive,
`IICSTAT 0xB0` at `0x08362414`). The data bytes come from the driver's state
machine `0x83621e8`, which loads `IICDS` from the caller's buffer at
`0x0836225c` and starts the byte with `IICCON` bit 7 at `0x08362340`.

The ordering in the register trace is the whole finding:

```
@4897882 IICCON  <- 0x0194 pc 0x0836261c   the state machine starts a byte
@4898044 IICDS   <- 0x004b pc 0x0836225c   the register index is loaded
@4898101 IICCON  <- 0x0194 pc 0x08362340   and clocked, with no address yet
@4898411 IICDS   <- 0x00e6 pc 0x08362630   only now the device address
@4898419 IICSTAT <- 0x00f0 pc 0x08362644   and the transmit START
```

The driver loads the register index **before** it loads the address and issues
the START. So the model holds a fresh byte that is clocked while the engine
still reports receive (`i2c_hold_valid`), and latches it as the register when
the transmit START arrives. That is the rule the trace supports, and it is not a
direction switch: a genuine receive burst never writes `IICDS`, so its replies
keep being served.

Four changes total, each measured:

1. `IICCON` bit 7 (`0x80`) starts a byte, like bit 4.
2. One loaded byte is clocked once (`i2c_ds_fresh`), because the driver and its
   state machine both started the same byte and the pointer ran `0x67`, `0x69`.
3. A start write never steps while an address byte is pending.
4. A byte loaded and clocked during receive is held and latched as the register
   at the next transmit START.

Two self-test checks cover the contract (`110 checks`). `VPOD_I2C_ARM_TRACE`
prints every start write with the state that decides it.

## The model now serves the registers, and the flag follows the cable

`VPOD_I2C_READS`, 20 M instructions, quoted from the run:

```
vpod: i2c serve dev 0x73 reg 0x4b mode 1     x3
vpod: i2c serve dev 0x73 reg 0x12 mode 1     x1
```

Register `0x4b` had been returning `0x03`, which has bits 0 and 1 set, while
predicate A tests **bit 2** (`and #4`, `lsr #2`). The register now returns
`0x07` while a cable is on the port, so A answers "cable" and the task posts its
flag. Bit 2's name on the chip is not established; the consumer is what is
measured.

Counters at 60 M instructions, from one run:

```
cable int1 0x02 0/5, oocstat 0x12 7/7, mbcs1 0x4b 12/12 (reads/writes)
panel 3 commands, 8 pixel writes
disk live 328 of 328 sectors matched guest memory as they landed
usb host 0 requests, 0 descriptor bytes; core claimed 0, host requests answered 0 of 11
```

The cable counters are no longer `0/0/0`. The USB counters are still zero.

## Rockbox against retail, same device model, same build

| step | Rockbox | retail |
|---|---|---|
| power-chip status read | `oocstat 0x12 1/0`, `mbcs1 0x4b 1/0` | `oocstat 7/7`, `mbcs1 12/12` at 60 M |
| registers served as reads | its own map plus the two cable registers | `0x4b` x3 and `0x12` x1 in 20 M, plus `0x67..0x6b`, `0x6e`, `0x72`, `0xe6..0xee` |
| how it learns of the cable | reads the chip once at init, then sets its own status | polls every 51 ticks, reads `0x4b` bit 2, posts `(4,1)` |
| external pin | arms group 3 pin 3 and services it | arms pin 14 only; its own code drops bit 3 |
| USB window accesses | 718 | 0 |
| core claimed / answered | 1 / **11 of 11**, 172 descriptor bytes | 0 / 0 of 11 |
| disk state | `disk live 16 16` (measured earlier this day) | `disk live 328 of 328` |

Rockbox's baseline is unchanged by all four changes, which is the regression
check for them.

## The gate that is left

The task posts event `(4, 1)` through `0x80cccd4`, which dispatches to the
object at `0x089d2fa8` and calls its method `+0x10` with `(4, 1)`; with no object
it returns `0x11`. Nothing in the retail run then touches the USB core: 0 window
accesses and 0 of 11 host requests at 60 M.

So the remaining question is who subscribes to event 4 and starts the USB stack.
That is the next static-plus-trace step: find the subscriber's record in the
event table at `0x089d2fa8`, name the task it wakes, and check whether that task
is entered at all. No model feature is missing for the cable path itself: the
device now answers the register the guest asks for, with the bit the guest
tests, and the guest's own task acts on it.

## Not verified

- Whether the event reaches a subscriber, and what that subscriber does.
- Rockbox's `disk live 16 16` was not re-measured in this pass; its USB and
  counter baseline was.
- Anything on the player: host runs only, nothing deployed.
