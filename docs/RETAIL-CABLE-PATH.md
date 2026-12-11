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

## Correction: the task called USBPowerSense in earlier passes is AudioOutStateTask (2026-12-11)

The guest's task table is in DRAM and can be read from a run's own memory dump.
At 60 M instructions (`--flat --bootinfo`, `VPOD_DUMP_MEM`) it sits at
`0x08a7dab8..0x08a7dc3c`, twenty entries of `0x14` bytes:

```
{context ptr, entry pc, name ptr, id, priority}
0x08a7dab8 0x08a6e9b8 0x08389e7c 0x082a3aa0 0x09 0x1f   GraphicsManager
0x08a7dacc 0x08a6f1c0 0x08389e48 0x082a3ab8 0x0a 0x04   FirewireTask
0x08a7dae0 0x08a6f5c8 0x0805f738 0x082a3acc 0x0b 0x04   TouchwheelTask
0x08a7daf4 0x08a6fdd8 0x08389a04 0x082a3ae0 0x0c 0x04   AudioOutStateTask
0x08a7db08 0x08a7a278 0x0838a4e4 0x082a3af8 0x0d 0x05   USBPowerSense
0x08a7db1c 0x08a721e8 0x08389b1c 0x082a3b0c 0x0e 0x0a   DiskMgrTask
0x08a7db30 0x08a725f0 0x08389f14 0x082a3b1c 0x0f 0x03   HoldSwitchTask
0x08a7db44 0x08a7d2a8 0x08389f50 0x082a3b30 0x10 0x04   MikeyTask
0x08a7db58 0x08a73200 0x0838a47c 0x082a3b40 0x11 0x04   TopPlugTask
0x08a7db6c 0x08a73608 0x08389e8c 0x082a3b50 0x12 0x04   HPhoneDetTask
0x08a7db80 0x08a75e48 0x08060b60 0x089b0f57 0x13 0x04   AsyncPiezo
0x08a7db94 0x08a76e50 0x0838a328 0x082a3b6c 0x14 0x07   BotSerAccsryMgr
0x08a7dba8 0x08a78260 0x080c3394 0x082a3b7c 0x15 0x07   RsistrAccsryMgr
0x08a7dbbc 0x08a79268 0x080bed40 0x082a3b90 0x16 0x07   DeviceDiscovery
0x08a7dbd0 0x08a7ae90 0x08389a70 0x082a3ba4 0x17 0x09   PCFPowerMgr
0x08a7dbe4 0x08a75238 0x0838a2cc 0x082a3bb8 0x18 0x0a   LowBattDebounceTask
0x08a7dbf8 0x08a73a10 0x0838a1ac 0x082a3bc8 0x19 0x04   RTCTimerMgr
0x08a7dc0c 0x08a74220 0x0838a3e4 0x082a3be0 0x1a 0x04   AlarmTask
0x08a7dc20 0x08a74a28 0x083898b4 0x082a3bf0 0x1b 0x04   PowerMgmt
0x08a7dc34 0x08a7c2a0 0x22002a58 0x082a3c00 0x1c 0x04   USBAudioTask
```

**`0x08389A04` is AudioOutStateTask (id `0x0c`), not USBPowerSense.** The USB
power task is id `0x0d`, entry `0x0838a4e4`, context `0x08a7a278`. Every earlier
pass that sampled `0x08389A04` and called it the power task was reading the
audio task's code: its predicates, its cable read and its event post all belong
to `AudioOutStateTask`.

**Measured, and it confirms the correction.** `VPOD_SAMPLE=0x080cccd4` (the
event post) prints `lr 08389a20` for event 2 and `lr 08389a60` for event 4, so
the post of `(4,1)` comes from the task entered at `0x08389a04` - the audio
task. The USB power task's own entry is a different path:

```
VPOD_COUNT_PC=0x0838a4e4  ->  entries at pc 0x0838a4e4 after 0: 1
VPOD_SAMPLE=0x0838a4e4@0  ->  insn 4899014 r0 0000000d r1 1111110d r2 2222220d r3 3333330d lr eeeeee0d
```

`r0 = 0x0d` is the task id from the table, and the `1111110d`/`2222220d`/`3333330d`
registers are the RTXC task-start stub's own pattern. The stub waits and then
tail-calls the task start:

```
0838a4e4  push {lr}
0838a4e8  sub sp, #0x1c
0838a4ec  mov r0, sp
0838a4f0  bl 0x0813e798
0838a4f4  ldr r1, [pc,#28] -> 0x089d351c
0838a4f8  mov r0, #0
0838a4fc  str sp, [r1]
0838a500  bl 0x0802cfc0          ; the RTXC wait
0838a504  mov r0, sp
0838a508  bl 0x0813e7ec
0838a50c  add sp, #0x1c
0838a510  pop {lr}
0838a514  b 0x0807486c           ; the task start
```

`VPOD_EVENT_TRACE=0x0802cfc0:0x0802cfa8` shows `event W id 0x00 from 0x0838a504
x1` and no `S id 0x00` in 60 M instructions: the USB power task waits on event 0,
and no signal for it appears at the traced signal pc. That is bounded by the
instrument - a release through another primitive would not show - so the next
probe is the signal side, not a conclusion that the event is never posted. `VPOD_COUNT_PC=0x0807486c` gives **1**
entry, so the wait returned once (its timeout) and the task start ran once.

**What this changes.** The USB gate is not "the audio task's event 4 has no
subscriber" as the earlier section concluded; that post is the audio task's own
business. The USB power task is a separate task that waits on event 0, which
this boot never signals. The next probe is who signals event 0 and what the
task start at `0x0807486c` does after the timeout, not another look at
`0x089d2fa8`.

## The USB power task's wait object is never posted (2026-12-11, measured)

The premise of the previous section is wrong in one part: **event 0 is signalled
constantly in this boot.** The earlier "no signal for event 0" came from
watching the thunk at `0x0802cfa8`; the kernel signals through the IRAM primitive
it jumps to. Tracing the primitives themselves
(`VPOD_EVENT_TRACE=0x220043e0:0x22003d64`, 60 M instructions) gives:

```
event S id 0x00 from 0x083623c0 x64    frame 00000000 00000004 00000004 08a1e0f0
event S id 0x00 from 0x083625f4 x64    frame 44444418 55555518 66666618 77777718
event S id 0x00 from 0x22002dc8 x194   frame 5da35da3 00000000 5da35da3 00000000
event S id 0x00 from 0x0807c5f4 x19240 frame 00000004 00000184 089d2fac 66666618
event S id 0x00 from 0x0838a4a8 x1     frame 55555511 66666611 77777711 88888811
event S id 0x00 from 0x080c08a8 x1     frame 11111115 22222215 33333315 44444415
event S id 0x00 from 0x08362cb4 x1     frame 00000000 00000000 00000000 082b36ec
event S id 0x00 from 0x08362cc8 x1     frame 00000000 00000000 00000000 082b36ec
event S id 0x00 from 0x08362a5c x1     frame 38700000 08362ccc 00000000 00000000
event S id 0x00 from 0x081f0528 x1     frame 0bae5258 00000000 089d2bcc 081f03fc
```

So the USB power task is not waiting on "event 0" as an id. Its stub stores its
own stack pointer into the object at `0x089d351c` and waits on **that object**:

```
0838a4f4  ldr r1, [pc,#28] -> 0x089d351c
0838a4f8  mov r0, #0
0838a4fc  str sp, [r1]
0838a500  bl 0x0802cfc0          ; -> IRAM 0x220043e0
0838a504  (never reached)
```

**Measured, three ways.**

1. The call is reached: `sample pc 0x0838a500 insn 4900083 r0 00000000
   r1 089d351c r2 60000013 r3 333333c8 lr 22003dbc`.
2. It never returns: `entries at pc 0x0838a504 after 0: 0` over 60 M.
3. Nothing posts the object: `VPOD_NO_DIRECT=1 VPOD_WATCH=0x089d351c` over 40 M
   prints exactly three accesses, and only the last is the task itself:

```
watch rd pc 0x22000194 addr 0x089d351c size 4 -> 0x6b636f6c at insn 1934660   ; region init copy
watch wr pc 0x220001a0 addr 0x089d351c size 4 -> 0x00000000 at insn 1943088   ; region init copy
watch wr pc 0x0838a4fc addr 0x089d351c size 4 -> 0x08a7a620 at insn 4900661   ; the task's own store
```

**The posters are six image sites; one runs, late.** Every literal reference to
`0x089d351c` in the image is one of `0x08087aa0`, `0x080a7c9c`, `0x080aad6c`,
`0x080becd4`, `0x080c8490`, `0x0839548c`. Entry counts over 60 M:

```
0x0839548c (inside the wrapper at 0x08395414)  1   (insn ~34.8 M)
0x08087aa0                                     0
0x080a7c9c                                     0
0x080aad6c                                     0
0x080becd4                                     0
0x080c8490                                     0
```

A 40 M count reported 0 for `0x0839548c`; at 60 M the site is reached once, at
about 34.8 M, and it is `ldr r1, [pc, #...]` loading `0x089d351c` followed by
`bl 0x08258708`, a call that takes the object as its argument. The wrapper's
guard is the first instruction pair after the prologue:

```
08395414  push {r4,r5,r6,r7,r8,r9,r10,r11,lr}
08395418  sub sp, #0x38
0839541c  mov r4, r0
08395438  bl 0x08258734
0839543c  ldrb r0, [r4, #4]
08395440  cmp r0, #0
08395444  bge 0x0839545c          ; -> the body that reaches 0x0839548c
08395448  ...                     ; -> returns 0
```

The wrapper is called once, at insn 34,830,753, with `r0 09848460 r1 00000000
r2 0bede280 r3 0bede284 lr 081cdc90`, so its object is `0x09848460`; that object's
byte `+4` is `0x01` at 60 M, which takes the `bge` into the body. A watch on the
object shows the wrapper writing it (`wr pc 0x08395468 -> 0x00000000`) and the
caller reading it back, so the body does run.

**What this means for the USB gate.** The retail USB power task is blocked on the
object at `0x089d351c`. One site does call into the kernel with that object, once,
at about 34.8 M instructions, and the task's wait still never returns (`entries at
pc 0x0838a504 after 0: 0` over 60 M). So the post either lands on a field the
first-word watch does not cover, or the kernel does not release this waiter. The
gate is not a device register and not event 0; it is the kernel's handling of
that object.

**The single experiment that settles it.** Watch the whole object across the
34.8 M call (the current `VPOD_WATCH` covers one word; the kernel's wait list and
count live in the words after it), and sample the kernel's wait at `0x220043e0`
with the object in `r1` to see whether the release condition is met. That says
whether the post lands and why the waiter stays parked. Until that is measured,
no substitute is claimed: posting the semaphore from the model would be inventing
guest state, not modelling the device.
