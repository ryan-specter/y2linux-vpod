# Retail's cable path: the consumer, the register it names, and the gate left

Measured 2026-12-11 on the host, retail body `osos-2.0.5` against
`classic-disk.img`, `--flat --bootinfo`. Nothing was deployed and the player was
not contacted.

## The consumer is a poll loop

`0x08389A04` (`USBPowerSense`, the word paired with the name at `0x2AEA90`):

```
08389a04  push {r4,lr}; bl 0x82b32bc      ; hardware revision gate
08389a1c  bl 0x80cccd4                    ; set(2,1)
08389a20  bl 0x82dbe0c                    ; A: power-chip 0x4b bit 2
08389a2c  bl 0x82dc598                    ; B: power-chip 0x4b or 0x12
08389a38  bl 0x80bb544                    ; C: DRAM byte 0x089d3571 vs 0x64
08389a44  bl 0x80c8e94                    ; D: GPIO pin 86
08389a58  bl 0x80cccd4                    ; set(4, r1)  <- USB-present flag
08389a64  bl 0x802d0d8                    ; sleep(51) from 0x083f6b60
08389a68  b  0x8389a20                    ; repeat
```

Entry counts at 40 M: task 1, A 4, B 1, C 0, D 0, sleep 4. Nothing is starved;
the loop simply never learns of a cable.

## The path to the chip

`0x8363dec(reg, len, buf)` hardcodes device `0x73` and calls `0x83625b8`
(transmit, `IICSTAT 0xF0` at `0x08362644`) and `0x8362384` (receive,
`IICSTAT 0xB0` at `0x08362414`). The data bytes are sent by the driver's own
state machine, `0x83621e8`: it loads `IICDS` from the caller's buffer at
`0x0836225c` and starts the byte with `IICCON` bit 7 (`0x80`) at `0x08362340`.

Sampled at `0x0836225c` (the `IICDS` load), the guest's own register numbers:

```
insn 2893913  r1 0x67
insn 4898044  r1 0x4b     <- predicate A's register
insn 5031298  r1 0x39
insn 5031467  r1 0x18
```

So the guest does name `0x4b`. Nothing was missing on the guest side.

## What the model was told, and what changed

`VPOD_I2C_ARM_TRACE` (new, permanent, capped at 60 lines) prints every start
write with the state that decides it. Before this pass the start bit `0x80` was
ignored entirely, so a byte loaded into `IICDS` by this driver was never
clocked, and the register index it carried was lost. Three changes, each
measured:

1. **`IICCON` bit 7 starts a byte.** The start bit is now a start, like bit 4.
2. **One loaded byte is clocked once.** `i2c_ds_fresh` is set by every `IICDS`
   write and cleared when the byte is taken. Before this the driver and its
   state machine both started a byte, so the pointer advanced twice per byte
   (`0x67` served once, then `0x69`, `0x6b`, ...).
3. **A start write never pre-empts an address byte.** The driver sets the start
   bit before it loads the address, so stepping there took the previous
   transfer's last byte as the device address.

Two new self-test checks cover the contract: a register index sent before the
tick is latched, and the read after it serves that register. The suite is
**110 checks** (was 108).

A fourth change was measured and reverted: treating a fresh byte clocked
mid-receive as a direction switch cut served reads from 22 to 12 in 12 M
instructions and served no new register. It is not in the tree.

## Where it still stops

The arm trace at the `0x4b` byte:

```
arm pc 08362340 val 0194 ds 4b reg 6a busy 1 armed 0 fresh 1 ap 0
```

The byte is clocked, and it is served as a **receive reply from register 0x6a**
(`reg` goes `0x6a` to `0x6b`), because the engine still holds receive mode when
the driver's state machine continues the transfer. The guest's index is
therefore answered as data rather than latched. That is the one remaining model
defect, and it is a direction question, not a missing register.

## Rockbox against retail, same device model, measured today

| step | Rockbox | retail |
|---|---|---|
| power-chip status read | `oocstat 0x12 1/0`, `mbcs1 0x4b 1/0` | `0/0`, `0/0` |
| registers served | its own map plus the two cable registers | `0x67..0x6b`, `0x6e`, `0x72`, `0xe6..0xee`; **never `0x4b` or `0x12`** |
| how it learns of the cable | reads the chip once at init, then sets its own status | polls every 51 ticks and reads the chip |
| external pin | arms group 3 pin 3 and services it | arms pin 14 only; its own code drops bit 3 |
| USB window accesses | 718 | 0 |
| core claimed / answered | 1 / 11 of 11, 172 descriptor bytes | 0 / 0 of 11 |
| disk state | `disk live 16 16` (measured earlier this day) | `disk live 328 of 328` sectors |

Rockbox's baseline is unchanged by this pass, which is the regression check for
the three model changes.

## What the next pass starts with

1. Serve the guest's index when a fresh byte is clocked during a transfer the
   engine still holds in receive mode, without losing the replies of a real
   receive. The arm trace line above is the test: after it, the next read must
   print `reg 0x4b`.
2. Then predicate A returns bit 2 of `0x4b`, and B, C and D are reached for the
   first time.
3. Then expect a non-zero cable counter and `set(4,1)` in the same run.

## Not verified

- Whether the cable flag alone reaches USB: the core has not been claimed yet.
- Rockbox's `disk live 16 16` was not re-measured in this pass; its USB and
  counter baseline was.
- Anything on the player: host runs only, nothing deployed.
